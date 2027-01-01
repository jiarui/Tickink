// 协调层：一轮的投影和语义结论怎么取、怎么换、怎么不被晚到的旧响应盖掉。纯逻辑，不认识 Svelte 和 DOM；
// 取数和计时器都从外面注入，测试用假的驱动。
// 轮在保存、删除、点“重新读取”时换。新结果就绪前界面保留旧结论，不闪空；旧轮的响应晚到就丢。
// 投影回来先比语义切片（声明的字段值和原始边）：没变就沿用上一轮的同一个 Semantics 对象，已算好的结论一个不重算；
// 变了才重新求值。保存响应里的 fields 只给调用处即时显示这一篇，这里不拿它推断整份缓存是新的。
// 请求带着上一轮的版本号：引擎覆盖得到就只回变化了的文档和边（增量），合进手里那份再比；合不上就再取一次整份。

import type { TypeDef } from '../api/types';
import { Semantics } from './evaluate';
import { applyDelta, type Projection, sameValue } from './projection';

export interface SemanticLoad {
  types: TypeDef[];
  projection: Projection;
}

// since 是上一轮那份投影的版本令牌：给了，接口就只回这之后变化的部分（带 delta 标记），调用方合进手里那份。
// 令牌不透明，前端只负责原样保存和回传，不比较大小；没有上一轮、或者上一轮合不上要整份时是 undefined。
export type SemanticSource = (signal: AbortSignal, since: string | undefined) => Promise<SemanticLoad>;

export type RoundState = 'idle' | 'loading' | 'ready' | 'error';

export interface SemanticRound {
  // 轮次序号：每换一轮加一。
  readonly index: number;
  readonly state: RoundState;
  // 本轮的结论。换轮后、新结果就绪前是上一轮的，界面照旧显示；从来没有过时是 null。
  readonly semantics: Semantics | null;
  readonly error: unknown;
  // 本轮的投影是沿用上一轮的（切片没变）时为 true。
  readonly reused: boolean;
}

export interface SemanticSessionOptions {
  // 保存之后多久重取投影：连续打字的自动保存合并成一次。
  debounceMs?: number;
  setTimer?: (run: () => void, ms: number) => unknown;
  clearTimer?: (handle: unknown) => void;
}

interface Waiter {
  token: number;
  resolve: (round: SemanticRound) => void;
}

const defaultDebounce = 400;

// 两份投影的语义切片是不是一样的：每篇的类型、集合、路径、请求字段的值和行号，和每条关系的边。
// 顺序照投影给的（集合、编号），不排序。
export function sameProjection(a: Projection, b: Projection): boolean {
  if (a.docs.length !== b.docs.length || a.relations.length !== b.relations.length) return false;
  for (let i = 0; i < a.docs.length; i += 1) {
    const one = a.docs[i];
    const two = b.docs[i];
    if (one.id !== two.id || one.type !== two.type || one.collection !== two.collection || one.path !== two.path) return false;
    if (!sameValue(one.fields, two.fields) || !sameValue(one.fieldLines, two.fieldLines)) return false;
  }
  for (let i = 0; i < a.relations.length; i += 1) {
    const one = a.relations[i];
    const two = b.relations[i];
    if (one.relation !== two.relation || one.edges.length !== two.edges.length) return false;
    for (let at = 0; at < one.edges.length; at += 1) {
      if (one.edges[at][0] !== two.edges[at][0] || one.edges[at][1] !== two.edges[at][1]) return false;
    }
  }
  return true;
}

export class SemanticSession {
  private round: SemanticRound = { index: 0, state: 'idle', semantics: null, error: undefined, reused: false };
  private token = 0;
  private timer: unknown = null;
  private controller: AbortController | null = null;
  private waiters: Waiter[] = [];
  private readonly listeners = new Set<(round: SemanticRound) => void>();
  private readonly source: SemanticSource;
  // 手里那份结论对应的投影版本令牌；下一轮带着它要增量。没有结论时没有。
  private version: string | undefined;
  private readonly debounceMs: number;
  private readonly setTimer: (run: () => void, ms: number) => unknown;
  private readonly clearTimer: (handle: unknown) => void;
  private disposed = false;

  constructor(source: SemanticSource, options: SemanticSessionOptions = {}) {
    this.source = source;
    this.debounceMs = options.debounceMs ?? defaultDebounce;
    this.setTimer = options.setTimer ?? ((run, ms) => setTimeout(run, ms));
    this.clearTimer = options.clearTimer ?? ((handle) => clearTimeout(handle as ReturnType<typeof setTimeout>));
  }

  get current(): SemanticRound {
    return this.round;
  }

  subscribe(listener: (round: SemanticRound) => void): () => void {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  // 第一次取，或者外部改动后点“重新读取”：立刻取。
  load(): Promise<SemanticRound> {
    return this.invalidate('now');
  }

  // 保存、删除之后：换轮，合并去抖后重取投影。saved 只给调用处即时显示这一篇用，这里不看它。
  saved(): Promise<SemanticRound> {
    return this.invalidate('debounce');
  }

  // 换一轮。now 立刻取；debounce 等一小会儿再取，期间再来一次就合并；none 只作废当前轮不重取
  // （调用处自己取过列表、知道投影不会变时用）。返回的 promise 在这一轮落定时落定：取成了、取失败了，或者被
  // 更新的一轮顶掉，都拿当时的那一轮。
  invalidate(mode: 'now' | 'debounce' | 'none' = 'now'): Promise<SemanticRound> {
    this.cancelTimer();
    this.token += 1;
    const token = this.token;
    const keeping = this.round.semantics;
    this.publish({ index: this.round.index + 1, state: mode === 'none' ? (keeping === null ? 'idle' : 'ready') : 'loading', semantics: keeping, error: undefined, reused: false });
    // 被这一轮顶掉的等待者：拿现在这一轮回去，别让人等一个不会来的结果。
    this.release((waiter) => waiter.token < token);
    if (mode === 'none') return Promise.resolve(this.round);
    const promise = new Promise<SemanticRound>((resolve) => this.waiters.push({ token, resolve }));
    if (mode === 'debounce') {
      this.timer = this.setTimer(() => {
        this.timer = null;
        void this.fetch(token);
      }, this.debounceMs);
    } else {
      void this.fetch(token);
    }
    return promise;
  }

  dispose(): void {
    this.disposed = true;
    this.cancelTimer();
    this.controller?.abort();
    this.listeners.clear();
    this.release(() => true);
  }

  private async fetch(token: number): Promise<void> {
    this.controller?.abort();
    const controller = new AbortController();
    this.controller = controller;
    try {
      const previous = this.round.semantics;
      let load = await this.source(controller.signal, previous === null ? undefined : this.version);
      // 期间又换了轮：这份是旧的，丢掉，不覆盖新轮。
      if (token !== this.token || this.disposed) return;
      let semantics: Semantics | null = null;
      let reused = false;
      // 增量只对同一份声明、同一个请求清单有意义：合进手里那份；没有手里那份、声明变了、合不上，都再取一次整份。
      if (load.projection.delta === true) {
        const merged =
          previous !== null && sameTypes(previous.decl.types, load.types) ? applyDelta(previous.projection, load.projection) : null;
        if (merged !== null) {
          reused = !merged.changed;
          semantics = reused ? previous : new Semantics(load.types, merged.projection);
        } else {
          load = await this.source(controller.signal, undefined);
          if (token !== this.token || this.disposed) return;
        }
      }
      if (semantics === null) {
        reused = previous !== null && sameTypes(previous.decl.types, load.types) && sameProjection(previous.projection, load.projection);
        semantics = reused ? previous : new Semantics(load.types, load.projection);
      }
      this.version = load.projection.version;
      this.publish({ index: this.round.index, state: 'ready', semantics, error: undefined, reused });
    } catch (error) {
      if (token !== this.token || this.disposed) return;
      // 取失败：旧结论留着，错误挂在这一轮上，界面照旧显示旧结论并提示。
      this.publish({ index: this.round.index, state: 'error', semantics: this.round.semantics, error, reused: false });
    } finally {
      if (this.controller === controller) this.controller = null;
      this.release((waiter) => waiter.token === token);
    }
  }

  private publish(round: SemanticRound): void {
    this.round = round;
    for (const listener of this.listeners) listener(round);
  }

  // 让满足条件的等待者拿当前这一轮回去。
  private release(should: (waiter: Waiter) => boolean): void {
    if (this.waiters.length === 0) return;
    const round = this.round;
    const staying: Waiter[] = [];
    for (const waiter of this.waiters) {
      if (should(waiter)) waiter.resolve(round);
      else staying.push(waiter);
    }
    this.waiters = staying;
  }

  private cancelTimer(): void {
    if (this.timer !== null) {
      this.clearTimer(this.timer);
      this.timer = null;
    }
  }
}

// 类型声明按结构比，不按序列化的文字比：键的顺序不影响结论，声明换一种键序写不该整轮重算。
function sameTypes(a: TypeDef[], b: TypeDef[]): boolean {
  return a === b || sameValue(a, b);
}

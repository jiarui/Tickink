import { ApiError } from '../api/client';
import type { DocSummary, FieldValue } from '../api/types';
import type { MovedCard } from './board';

// 一次拖动/移动的写路径（docs/m4.md 5）。纯逻辑：发送函数注入，状态用不可变对象往外抛，
// 组件只负责把它们画出来。

export interface MoveConflict {
  id: string;
  title: string;
  from: string;
  target: string;
  value: string | null;
  rev: string;
}

export interface MoverState {
  moved: Readonly<Record<string, MovedCard>>;
  busy: ReadonlySet<string>;
  conflicts: readonly MoveConflict[];
  error: unknown;
}

export type SendMove = (id: string, rev: string, fields: Record<string, FieldValue>) => Promise<DocSummary>;

export interface CardMoverOptions {
  groupBy: () => string;
  send: SendMove;
  onChange: (state: MoverState) => void;
}

export class CardMover {
  private moved: Record<string, MovedCard> = {};
  private busy = new Set<string>();
  private conflicts: MoveConflict[] = [];
  private problem: unknown = null;
  private generation = 0;
  private disposed = false;

  constructor(private readonly options: CardMoverOptions) {}

  get state(): MoverState {
    return { moved: this.moved, busy: this.busy, conflicts: this.conflicts, error: this.problem };
  }

  // 同一张卡同时只允许一次在途写：第二次会带着旧 rev 出发，换回一个假的 409。
  async move(doc: DocSummary, from: string, to: string, value: string | null): Promise<void> {
    if (this.disposed || this.busy.has(doc.id)) return;
    const previous = this.moved[doc.id];
    if (previous?.to === to) return;

    const generation = this.generation;
    const origin = previous?.from ?? from;
    this.moved = { ...this.moved, [doc.id]: { from: origin, to, doc } };
    this.busy = new Set(this.busy).add(doc.id);
    this.problem = null;
    this.emit();

    try {
      const saved = await this.options.send(doc.id, doc.rev, this.fields(value));
      if (generation !== this.generation) return;
      this.moved = { ...this.moved, [doc.id]: { from: origin, to, doc: saved } };
    } catch (problem) {
      if (generation !== this.generation) return;
      this.rollback(doc, previous, from, to, value, problem, generation);
    } finally {
      if (generation === this.generation) {
        const busy = new Set(this.busy);
        busy.delete(doc.id);
        this.busy = busy;
        this.emit();
      }
    }
  }

  // 冲突清单里每一条用它的服务端 rev 重发同一个改动。再冲突就留在清单里，用新的 rev。
  async retry(): Promise<void> {
    if (this.disposed) return;
    const generation = this.generation;
    const pending = this.conflicts;
    if (pending.length === 0) return;
    this.conflicts = [];
    this.problem = null;
    this.emit();

    for (const conflict of pending) {
      if (generation !== this.generation) return;
      await this.retryOne(conflict, generation);
    }
  }

  dismiss(): void {
    if (this.disposed) return;
    this.conflicts = [];
    this.problem = null;
    this.emit();
  }

  clearError(): void {
    if (this.disposed || this.problem === null) return;
    this.problem = null;
    this.emit();
  }

  // 重新取数之前调用：服务端快照要换了，覆盖层和冲突都跟着作废。
  reset(): void {
    if (this.disposed) return;
    this.generation += 1;
    this.moved = {};
    this.busy = new Set<string>();
    this.conflicts = [];
    this.problem = null;
    this.emit();
  }

  dispose(): void {
    this.disposed = true;
  }

  private fields(value: string | null): Record<string, FieldValue> {
    return { [this.options.groupBy()]: value };
  }

  private rollback(
    doc: DocSummary,
    previous: MovedCard | undefined,
    from: string,
    target: string,
    value: string | null,
    problem: unknown,
    generation: number,
  ): void {
    if (previous === undefined) {
      const moved = { ...this.moved };
      delete moved[doc.id];
      this.moved = moved;
    } else {
      this.moved = { ...this.moved, [doc.id]: previous };
    }

    if (problem instanceof ApiError && problem.code === 'REV_CONFLICT') {
      const rev = problem.params.rev || doc.rev;
      this.conflicts = [
        ...this.conflicts.filter((item) => item.id !== doc.id),
        { id: doc.id, title: doc.title, from: previous?.from ?? from, target, value, rev },
      ];
    } else {
      this.problem = problem;
    }
    if (generation === this.generation) this.emit();
  }

  private async retryOne(conflict: MoveConflict, generation: number): Promise<void> {
    const previous = this.moved[conflict.id];
    const origin = previous?.from ?? conflict.from;
    const doc = previous?.doc;

    this.busy = new Set(this.busy).add(conflict.id);
    if (doc !== undefined) this.moved = { ...this.moved, [conflict.id]: { from: origin, to: conflict.target, doc } };
    this.emit();

    try {
      const saved = await this.options.send(conflict.id, conflict.rev, this.fields(conflict.value));
      if (generation !== this.generation) return;
      this.moved = { ...this.moved, [conflict.id]: { from: origin, to: conflict.target, doc: saved } };
    } catch (problem) {
      if (generation !== this.generation) return;
      if (problem instanceof ApiError && problem.code === 'REV_CONFLICT') {
        this.conflicts = [
          ...this.conflicts.filter((item) => item.id !== conflict.id),
          { ...conflict, rev: problem.params.rev || conflict.rev },
        ];
      } else {
        this.problem = problem;
        this.conflicts = [...this.conflicts.filter((item) => item.id !== conflict.id), conflict];
      }
    } finally {
      if (generation === this.generation) {
        const busy = new Set(this.busy);
        busy.delete(conflict.id);
        this.busy = busy;
        this.emit();
      }
    }
  }

  private emit(): void {
    if (this.disposed) return;
    this.options.onChange(this.state);
  }
}

// 追溯视图这次挂载期间的状态：画出来的行各自的组头（判断能不能展开），展开着的行的全的组。组都由引擎算好，
// 视图只取不拼。保存过、点了“重新读取”就换一轮，之前取到的都算旧了，旧数据留到新的回来为止。
// 取数的函数由调用方注入，测试里换成假的。认识 Svelte 的状态，不认识消息表。
import type { DocumentTrace, TraceGroup } from '../api/types';
import type { NodeEntry } from './viewRows';

// 一批节点的组头：没有行的各组。顺序照请求，找不到的编号不在里面。
export type HeadsLoader = (
  ids: string[],
  refresh: boolean,
  signal: AbortSignal,
) => Promise<{ id: string; groups: TraceGroup[] }[]>;
// 一个节点的全的组，带第一页的行。
export type NodeLoader = (id: string, refresh: boolean, signal: AbortSignal) => Promise<DocumentTrace>;

interface Kept extends NodeEntry {
  // 这份数据是第几轮取的。换一轮之后它就是旧的，要重取；重取回来之前照旧读得到。
  generation: number;
}

// 一批最多要这么多节点的组头，同接口的上限。
const headsBatch = 500;

export function createTraceView(loadHeads: HeadsLoader, loadNode: NodeLoader) {
  let nodes = $state<Record<string, Kept>>({});
  // 组头那一批没取到的问题；取到了、还在取是 null。
  let error = $state<unknown>(null);
  // 这一轮里要过组头的编号：请求回来发现它不在（那一篇已经删了），也不再要第二遍。
  let asked = new Set<string>();
  // 还没发出去的组头，一批一批地发。
  let queue: string[] = [];
  // 强制重扫只给接着的第一批：之后沿用刚扫出来的那份快照。
  let forced = false;
  // 在途的请求。组头同一时间只发一个；全的组按节点，同一个节点还在取的时候不重复发。
  let headsLoading: AbortController | null = null;
  const loading = new Map<string, AbortController>();
  let generation = 0;

  // 在途的都作废。换一轮、视图关掉的时候用。
  const cancel = (): void => {
    headsLoading?.abort();
    headsLoading = null;
    for (const controller of loading.values()) controller.abort();
    loading.clear();
    queue = [];
  };

  // 发下一批组头。上一批回来了才发，同一时间只有一个在途。
  function pump(): void {
    if (headsLoading !== null || queue.length === 0) return;
    const batch = queue.slice(0, headsBatch);
    queue = queue.slice(headsBatch);
    void fetchHeads(batch);
  }

  async function fetchHeads(ids: string[]): Promise<void> {
    const mine = generation;
    const force = forced;
    forced = false;
    const controller = new AbortController();
    headsLoading = controller;
    try {
      const loaded = await loadHeads(ids, force, controller.signal);
      // 作废了的请求结果不要：它的那一轮已经过去了。
      if (controller.signal.aborted) return;
      const next = { ...nodes };
      for (const item of loaded) {
        const have = next[item.id];
        // 全的组已经在手里的、或者这一轮没取到的，留着：组头是它的一部分，盖掉了错误就画不出来。
        if (have !== undefined && have.generation === mine && (have.full || have.error !== null)) continue;
        // 换一轮时新的组头先回来、新的全的组还在路上：也不拿组头盖掉旧的全的组，免得展开着的行闪一下“载入中”。
        if (have !== undefined && have.full && loading.has(item.id)) continue;
        next[item.id] = { groups: item.groups, full: false, error: null, generation: mine };
      }
      nodes = next;
      error = null;
    } catch (problem) {
      if (controller.signal.aborted) return;
      error = problem;
      // 没取到的下一轮还要：不再算作要过了。
      for (const id of ids) asked.delete(id);
    } finally {
      if (headsLoading === controller) headsLoading = null;
      pump();
    }
  }

  async function fetchNode(id: string, force: boolean): Promise<void> {
    const mine = generation;
    const controller = new AbortController();
    loading.set(id, controller);
    try {
      const trace = await loadNode(id, force, controller.signal);
      // 作废了的请求结果不要：它的那一轮已经过去了。
      if (controller.signal.aborted) return;
      nodes = { ...nodes, [id]: { groups: trace.groups, full: true, error: null, generation: mine } };
    } catch (problem) {
      if (controller.signal.aborted) return;
      nodes = { ...nodes, [id]: { groups: [], full: false, error: problem, generation: mine } };
    } finally {
      if (loading.get(id) === controller) loading.delete(id);
    }
  }

  // 让这些节点都有这一轮的组头，那些节点都有这一轮的全的组。reload 是文档改过、点了“重新读取”：轮数加一，
  // 之前取到的都算旧了，要过的也清掉。在途的不跨轮：上一轮取回来也是旧的。
  function sync(headIds: readonly string[], fullIds: readonly string[], force: boolean, reload: boolean): void {
    if (reload) {
      cancel();
      generation += 1;
      asked = new Set();
      error = null;
    }
    const fresh = (id: string): boolean => {
      const have = nodes[id];
      return have !== undefined && have.generation === generation;
    };
    // 组头：这一轮还没有、也没要过的排进队列。
    for (const id of headIds) {
      if (fresh(id) || asked.has(id)) continue;
      asked.add(id);
      queue.push(id);
    }
    // 全的组：这一轮还没有全的、也不在途的各取一次。
    for (const id of fullIds) {
      const have = nodes[id];
      if (have !== undefined && have.generation === generation && have.full) continue;
      if (loading.has(id)) continue;
      void fetchNode(id, force);
    }
    if (queue.length > 0) forced = force;
    pump();
  }

  // 视图关掉：在途的请求都不要了。
  function close(): void {
    cancel();
  }

  return {
    // 一个节点的组：组头，或者全的组。没有的是 undefined。
    nodeOf(id: string): NodeEntry | undefined {
      const have = nodes[id];
      return have === undefined ? undefined : { groups: have.groups, full: have.full, error: have.error };
    },
    get error(): unknown {
      return error;
    },
    sync,
    close,
  };
}

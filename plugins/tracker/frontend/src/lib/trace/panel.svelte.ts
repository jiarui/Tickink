// 追溯面板这次打开期间的状态：哪些节点展开着、每个节点取回了什么。只在点一下时取数，不自动展开。
// 一个节点一个请求，取数的函数由调用方注入，测试里换成假的。认识 Svelte 的状态，不认识消息表。
import type { DocumentTrace } from '../api/types';
import type { NodeData } from './rows';

// 取一个节点的追溯。refresh 是不是强制重扫，signal 作废了就不再等结果。
export type TraceLoader = (id: string, refresh: boolean, signal: AbortSignal) => Promise<DocumentTrace>;

interface Entry extends NodeData {
  // 这份数据是第几轮取的。文档改过之后轮数加一，旧的数据留到重取回来为止，不闪一下“载入中”。
  generation: number;
}

export function createTracePanel(loader: TraceLoader) {
  let nodes = $state<Record<string, Entry>>({});
  let open = $state<Record<string, boolean>>({});
  // 在途的请求，按节点。同一个节点还在取的时候不重复发。
  const loading = new Map<string, AbortController>();
  let rootId = '';
  let generation = 0;

  // 在途的都作废。换了一篇文档、这一轮作废了、面板关掉的时候用。
  const cancel = (): void => {
    for (const controller of loading.values()) controller.abort();
    loading.clear();
  };

  async function fetchNode(id: string, force: boolean) {
    const mine = generation;
    const controller = new AbortController();
    loading.set(id, controller);
    try {
      const trace = await loader(id, force, controller.signal);
      // 作废了的请求结果不要：它的那一轮已经过去了。
      if (controller.signal.aborted) return;
      nodes = { ...nodes, [id]: { groups: trace.groups, error: null, generation: mine } };
    } catch (problem) {
      if (controller.signal.aborted) return;
      nodes = { ...nodes, [id]: { groups: [], error: problem, generation: mine } };
    } finally {
      if (loading.get(id) === controller) loading.delete(id);
    }
  }

  // 让根节点和展开着的节点都有这一轮的数据。reload 是文档改过、点了“重新读取”：
  // 轮数加一，之前取过的都算旧了；只是展开或收起时不动旧数据。
  // 在途的请求跨着重跑留着：同一个节点不重复发。
  function sync(id: string, force: boolean, reload: boolean): void {
    if (id !== rootId) {
      // 换了一篇文档：上一篇展开着的和取过的都不相干，在途的也不要了。
      rootId = id;
      nodes = {};
      if (Object.keys(open).length > 0) open = {};
      cancel();
    }
    // 上一轮在途的取回来也是旧的：不要了，这一轮重新取。
    if (reload) {
      cancel();
      generation += 1;
    }
    const ensure = (node: string): void => {
      const have = nodes[node];
      if (have !== undefined && have.generation === generation) return;
      if (loading.has(node)) return;
      void fetchNode(node, force);
    };
    ensure(id);
    for (const [openId, isOpen] of Object.entries(open)) {
      if (isOpen) ensure(openId);
    }
  }

  function toggle(id: string): void {
    open = { ...open, [id]: open[id] !== true };
  }

  // 面板关掉：在途的请求都不要了。
  function close(): void {
    cancel();
  }

  return {
    get nodes(): Readonly<Record<string, NodeData>> {
      return nodes;
    },
    // 展开着的编号拼成一个字符串：调用方的效应只依赖它，展开和收起不用逐个盯着。
    get openIds(): string {
      return Object.keys(open)
        .filter((id) => open[id])
        .join('\n');
    },
    isOpen(id: string): boolean {
      return open[id] === true;
    },
    toggle,
    sync,
    close,
  };
}

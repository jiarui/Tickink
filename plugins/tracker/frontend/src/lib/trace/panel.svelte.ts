// 追溯面板这次打开期间的状态：哪些节点展开着、每个节点取回了什么。只在点一下时取数，不自动展开。
// 取数的函数由调用方注入，测试里换成假的。认识 Svelte 的状态，不认识消息表。
import type { DocSummary, TypeDef } from '../api/types';
import type { GroupLoader } from './load';
import { traceGroups, type GroupData, type LibraryShape, type TraceNode } from './relations';
import type { NodeData } from './rows';

// 画行和取组要用到的库的形状。
export interface TraceContext {
  types: TypeDef[];
  collections: LibraryShape[];
}

interface Entry extends NodeData {
  // 这份数据是第几轮取的。文档改过之后轮数加一，旧的数据留到重取回来为止，不闪一下“载入中”。
  generation: number;
}

export function createTracePanel(loader: GroupLoader) {
  let nodes = $state<Record<string, Entry>>({});
  let open = $state<Record<string, boolean>>({});
  // 见过的每一篇的样子：展开它、重取它时要用它自己的字段值。不是响应式，只有取数读它。
  const snapshots = new Map<string, TraceNode>();
  let rootId = '';
  let generation = 0;

  const remember = (docs: DocSummary[]): void => {
    for (const doc of docs) snapshots.set(doc.id, doc);
  };

  async function fetchNode(node: TraceNode, context: TraceContext, lang: string, force: boolean, signal: AbortSignal) {
    const id = node.id;
    const mine = generation;
    const groups = traceGroups(node, context.types, context.collections);
    try {
      const list = await Promise.all(groups.map((group) => loader(node, group, lang, force, signal)));
      if (signal.aborted) return;
      const byKey: Record<string, GroupData> = {};
      for (let at = 0; at < groups.length; at += 1) byKey[groups[at].key] = list[at];
      remember(list.flatMap((data) => data.items));
      nodes = { ...nodes, [id]: { groups, byKey, error: null, generation: mine } };
    } catch (problem) {
      if (signal.aborted) return;
      nodes = { ...nodes, [id]: { groups, byKey: {}, error: problem, generation: mine } };
    }
  }

  // 让根节点和展开着的节点都有这一轮的数据。reload 是文档改过、点了“重新读取”或者根节点的引用值变了：
  // 轮数加一，之前取过的都算旧了；只是展开或收起时不动旧数据。返回的控制器作废时，在途的请求都不要了。
  function sync(
    root: TraceNode,
    context: TraceContext,
    lang: string,
    force: boolean,
    reload: boolean,
  ): AbortController {
    if (root.id !== rootId) {
      // 换了一篇文档：上一篇展开着的和取过的都不相干。
      rootId = root.id;
      nodes = {};
      open = {};
      snapshots.clear();
    }
    if (reload) generation += 1;
    snapshots.set(root.id, root);
    const controller = new AbortController();
    const ensure = (node: TraceNode): void => {
      const have = nodes[node.id];
      if (have !== undefined && have.generation === generation) return;
      void fetchNode(node, context, lang, force, controller.signal);
    };
    ensure(root);
    for (const [id, isOpen] of Object.entries(open)) {
      if (!isOpen) continue;
      const snapshot = snapshots.get(id);
      if (snapshot !== undefined) ensure(snapshot);
    }
    return controller;
  }

  function toggle(id: string): void {
    open = { ...open, [id]: open[id] !== true };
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
  };
}

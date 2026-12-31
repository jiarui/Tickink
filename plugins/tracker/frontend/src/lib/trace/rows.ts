// 把追溯面板画成行：一个节点展开来是它的各组（上游、下游、相关），组里的每一篇展开来又是各组。
// 和树形视图同一个做法：组件只管画行，不递归组件。纯逻辑，不认识 Svelte 和消息表。
import type { TraceGroup, TraceRow, TraceSide } from '../api/types';
import type { TraceNode } from './relations';

// 一个节点取回来的东西：它的各组，每组带着自己的数据。error 不是 null 时这一节点没取到。
export interface NodeData {
  groups: TraceGroup[];
  error: unknown;
}

export interface RowsModel {
  root: TraceNode;
  // 取过数的节点，按编号。没有的节点画成“载入中”。
  nodes: Readonly<Record<string, NodeData>>;
  // 哪些节点展开着。
  isOpen: (id: string) => boolean;
}

export type TraceNote = 'unset' | 'none' | 'noneChildren' | 'loading';

export type PanelRow =
  | { kind: 'side'; key: string; depth: number; side: TraceSide }
  // side 是这一行挂在哪一面的组下面：页签按它挑行。根节点自己的 loading 和 error 没有 side（null），
  // 哪一面的页签开着都要画。
  | { kind: 'group'; key: string; depth: number; node: TraceNode; group: TraceGroup; side: TraceSide }
  // cycle：这一篇已经在展开路径上（从根到这里），只列出来、不再展开，免得绕回来。
  // expandable 由引擎给：这一篇自己还有没有组。
  | { kind: 'doc'; key: string; depth: number; node: TraceRow; group: TraceGroup; side: TraceSide; expandable: boolean; expanded: boolean; cycle: boolean }
  // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级。
  | { kind: 'missing'; key: string; depth: number; id: string; group: TraceGroup; side: TraceSide }
  // unset：上游的字段还没有值；none / noneChildren：下游、子项是空的；loading：这个节点还在取。node 是这一组挂在哪一篇下。
  | { kind: 'note'; key: string; depth: number; note: TraceNote; group: TraceGroup | null; node: TraceNode; side: TraceSide | null }
  | { kind: 'error'; key: string; depth: number; error: unknown; side: TraceSide | null }
  // 一页装不下的篇数。
  | { kind: 'more'; key: string; depth: number; node: TraceNode; more: number; group: TraceGroup; side: TraceSide };

export function traceRows(model: RowsModel): PanelRow[] {
  const rows: PanelRow[] = [];

  // path 是从根到这个节点的路径（含两头），用来认出绕回来的文档。prefix 是这一条分支的地址：同一篇可以
  // 在两条分支上同时展开着，各自的行要有各自的键。own 是这个节点展开到这一层时它挂在哪一面下面：
  // 行跟着最近的组走，嵌套展开的节点不再受它自己那面标记的骗。
  const walk = (node: TraceNode, path: string[], prefix: string, depth: number, own: TraceSide | null): void => {
    const state = model.nodes[node.id];
    if (state === undefined) {
      rows.push({ kind: 'note', note: 'loading', group: null, node, key: prefix + 'loading', depth, side: own });
      return;
    }
    if (state.error !== null) {
      rows.push({ kind: 'error', key: prefix + 'error', depth, error: state.error, side: own });
      return;
    }
    let side: TraceSide | null = null;
    for (const group of state.groups) {
      if (group.side !== side) {
        side = group.side;
        rows.push({ kind: 'side', key: `${prefix}side:${side}`, depth, side });
      }
      rows.push({ kind: 'group', key: prefix + group.key, depth, node, group, side: group.side });
      if (group.items.length === 0 && group.missing.length === 0) {
        const note = group.ids !== null ? 'unset' : group.kind === 'children' ? 'noneChildren' : 'none';
        rows.push({ kind: 'note', note, group, node, key: `${prefix}${group.key}\nempty`, depth: depth + 1, side: group.side });
        continue;
      }
      for (const item of group.items) {
        const cycle = path.includes(item.id);
        const expandable = item.expandable && !cycle;
        const expanded = expandable && model.isOpen(item.id);
        rows.push({
          kind: 'doc',
          key: `${prefix}${group.key}\n${item.id}`,
          depth: depth + 1,
          node: item,
          group,
          side: group.side,
          expandable,
          expanded,
          cycle,
        });
        if (expanded) {
          walk(item, [...path, item.id], `${prefix}${group.key}\n${item.id}\n`, depth + 2, group.side);
        }
      }
      // 正文链接里同一个原始地址可能出现多次，键里带断链下标才不会撞键；id 仍保留原地址供显示。
      for (const [index, id] of group.missing.entries()) {
        rows.push({ kind: 'missing', key: `${prefix}${group.key}\nmissing\n${index}\n${id}`, depth: depth + 1, id, group, side: group.side });
      }
      if (group.total > group.items.length) {
        rows.push({
          kind: 'more',
          key: `${prefix}${group.key}\nmore`,
          depth: depth + 1,
          node,
          more: group.total - group.items.length,
          group,
          side: group.side,
        });
      }
    }
  };

  walk(model.root, [model.root.id], '', 0, null);
  return rows;
}

// 页签的角标：根节点每一面直接列出几行。按组里的总数算，一页装不下的也算进来；找不到的编号也算，
// 它们在面板里各占一行。空组是 0。
export function sideCounts(groups: TraceGroup[]): Record<TraceSide, number> {
  const counts: Record<TraceSide, number> = { upstream: 0, downstream: 0, related: 0 };
  for (const group of groups) counts[group.side] += group.total + group.missing.length;
  return counts;
}

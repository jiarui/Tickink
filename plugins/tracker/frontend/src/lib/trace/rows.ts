// 把追溯面板画成行：一个节点展开来是它的各组（上游、下游、相关），组里的每一篇展开来又是各组。
// 和树形视图同一个做法：组件只管画行，不递归组件。纯逻辑，不认识 Svelte 和消息表。
import type { TypeDef } from '../api/types';
import {
  groupPageSize,
  traceGroups,
  type GroupData,
  type LibraryShape,
  type TraceGroup,
  type TraceNode,
  type TraceSide,
} from './relations';

// 一个节点取回来的东西：它的各组，和各组的数据。error 不是 null 时这一节点没取到。
export interface NodeData {
  groups: TraceGroup[];
  byKey: Record<string, GroupData>;
  error: unknown;
}

export interface RowsModel {
  root: TraceNode;
  // 取过数的节点，按编号。没有的节点画成“载入中”。
  nodes: Readonly<Record<string, NodeData>>;
  // 哪些节点展开着。
  isOpen: (id: string) => boolean;
  types: TypeDef[];
  collections: LibraryShape[];
}

export type TraceNote = 'unset' | 'none' | 'noneChildren' | 'loading';

export type TraceRow =
  | { kind: 'side'; key: string; depth: number; side: TraceSide }
  | { kind: 'group'; key: string; depth: number; node: TraceNode; group: TraceGroup; data: GroupData }
  // cycle：这一篇已经在展开路径上（从根到这里），只列出来、不再展开，免得绕回来。
  | {
      kind: 'doc';
      key: string;
      depth: number;
      node: TraceNode;
      group: TraceGroup;
      expandable: boolean;
      expanded: boolean;
      cycle: boolean;
    }
  // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级。
  | { kind: 'missing'; key: string; depth: number; id: string; group: TraceGroup }
  // unset：上游的字段还没有值；none / noneChildren：下游、子项是空的；loading：这个节点还在取。
  | { kind: 'note'; key: string; depth: number; note: TraceNote; group: TraceGroup | null }
  | { kind: 'error'; key: string; depth: number; error: unknown }
  // 一页装不下的篇数。
  | { kind: 'more'; key: string; depth: number; node: TraceNode; more: number; group: TraceGroup; data: GroupData };

export function traceRows(model: RowsModel): TraceRow[] {
  const rows: TraceRow[] = [];
  // 还没取过数的节点也要知道能不能展开：它的组只取决于类型、集合和它自己的字段值，不用发请求。
  const known = new Map<string, TraceGroup[]>();
  const groupsOf = (node: TraceNode): TraceGroup[] => {
    const loaded = model.nodes[node.id]?.groups;
    if (loaded !== undefined) return loaded;
    let groups = known.get(node.id);
    if (groups === undefined) {
      groups = traceGroups(node, model.types, model.collections);
      known.set(node.id, groups);
    }
    return groups;
  };

  // path 是从根到这个节点的路径（含两头），用来认出绕回来的文档。prefix 是这一条分支的地址：同一篇可以
  // 在两条分支上同时展开着，各自的行要有各自的键。
  const walk = (node: TraceNode, path: string[], prefix: string, depth: number): void => {
    const state = model.nodes[node.id];
    if (state === undefined) {
      rows.push({ kind: 'note', note: 'loading', group: null, key: prefix + 'loading', depth });
      return;
    }
    if (state.error !== null) {
      rows.push({ kind: 'error', key: prefix + 'error', depth, error: state.error });
      return;
    }
    let side: TraceSide | null = null;
    for (const group of state.groups) {
      if (group.side !== side) {
        side = group.side;
        rows.push({ kind: 'side', key: `${prefix}side:${side}`, depth, side });
      }
      const data = state.byKey[group.key];
      rows.push({ kind: 'group', key: prefix + group.key, depth, node, group, data });
      if (data.items.length === 0 && data.missing.length === 0) {
        const note = group.ids !== null ? 'unset' : group.children ? 'noneChildren' : 'none';
        rows.push({ kind: 'note', note, group, key: `${prefix}${group.key}\nempty`, depth: depth + 1 });
        continue;
      }
      const shown = data.items.slice(0, groupPageSize);
      for (const item of shown) {
        const cycle = path.includes(item.id);
        const expandable = !cycle && groupsOf(item).length > 0;
        const expanded = expandable && model.isOpen(item.id);
        rows.push({
          kind: 'doc',
          key: `${prefix}${group.key}\n${item.id}`,
          depth: depth + 1,
          node: item,
          group,
          expandable,
          expanded,
          cycle,
        });
        if (expanded) {
          walk(item, [...path, item.id], `${prefix}${group.key}\n${item.id}\n`, depth + 2);
        }
      }
      for (const id of data.missing) {
        rows.push({ kind: 'missing', key: `${prefix}${group.key}\n${id}`, depth: depth + 1, id, group });
      }
      if (data.total > shown.length) {
        rows.push({
          kind: 'more',
          key: `${prefix}${group.key}\nmore`,
          depth: depth + 1,
          node,
          more: data.total - shown.length,
          group,
          data,
        });
      }
    }
  };

  walk(model.root, [model.root.id], '', 0);
  return rows;
}

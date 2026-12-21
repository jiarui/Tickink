// 把追溯视图拍平成行：列表的一页是根行，展开一根是它的各组，组里的每一篇展开来又是各组。
// 和树形视图、追溯面板同一个做法：组件只管画行，不递归。纯逻辑，不认识 Svelte 和消息表。
import type { DocSummary, TraceGroup, TraceRow, TypeDef } from '../api/types';
import { groupPageSize, type ViewGroup } from './assemble';
import { blockedOf, cycleOf, isUncovered } from './judgments';
import { definitionsOf, type TraceNode } from './relations';

// 一个节点的各组。error 不是 null 时这一节点的关系没取到。
export interface NodeGroups {
  groups: ViewGroup[];
  error: unknown;
}

export interface ViewModel {
  // 根行：列表的一页。
  roots: readonly DocSummary[];
  // 一个节点的各组。它连着的关系还没全取到时是 undefined。
  groupsOf: (node: TraceNode) => NodeGroups | undefined;
  // 哪些行展开着，按行的键。键带着分支：同一篇在两条分支上是两行，各展各的，一处展开不带着别处也展开。
  isOpen: (key: string) => boolean;
  // 行在手里，或者已经要过了：还要的行由这里报出去，不在手里的不算“装不下”。
  hasRow: (id: string) => boolean;
  // 下判断、认得出字段都要类型。
  types: TypeDef[];
}

export type ViewRow =
  | { kind: 'root'; key: string; doc: DocSummary; expandable: boolean; expanded: boolean }
  // 组头一行：方向、关系、篇数、分布和判断都在它上面。depth 是它列的文档行的深度。
  | { kind: 'group'; key: string; depth: number; node: TraceNode; group: TraceGroup; pending: boolean }
  // cycle：这一篇已经在展开路径上（从根到这里），只列出来、不再展开，免得绕回来。
  | {
      kind: 'doc';
      key: string;
      depth: number;
      node: TraceRow;
      group: TraceGroup;
      expandable: boolean;
      expanded: boolean;
      cycle: boolean;
    }
  // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级。
  | { kind: 'missing'; key: string; depth: number; id: string; group: TraceGroup }
  // 第一页装不下的篇数。
  | { kind: 'more'; key: string; depth: number; more: number; group: TraceGroup; node: TraceNode }
  // loading：这个节点的关系还在取；error：没取到。
  | { kind: 'note'; key: string; depth: number; note: 'loading' | 'error'; error?: unknown };

export interface ViewRows {
  rows: ViewRow[];
  // 还要取的行的编号。
  wantedRows: string[];
  // 画出来的文档的类型，排好序：每个类型连着的关系都要取。
  wantedTypes: string[];
}

export function viewRows(model: ViewModel): ViewRows {
  const rows: ViewRow[] = [];
  const wantedRows = new Set<string>();
  const wantedTypes = new Set<string>();

  // 这一组值不值得画：有文档、有找不到的编号，或者带着判断（未覆盖、阻塞、依赖成环）。
  // 空的组不画：视图里每一行都列全了空的组，一路展开下去全是噪音。
  const shows = (view: ViewGroup): boolean => {
    const { group } = view;
    if (group.total > 0 || group.missing.length > 0) return true;
    const defs = definitionsOf(group, model.types);
    return (
      isUncovered(group, defs.field) || (blockedOf(group, defs.field, defs.target) ?? 0) > 0 || cycleOf(group, defs.field) !== undefined
    );
  };
  // 一个节点底下有没有可画的。组还没拼出来时先当有：展开的箭头先画着，拼出来再说。
  const expandable = (node: TraceNode): boolean => {
    const state = model.groupsOf(node);
    if (state === undefined) return true;
    if (state.error !== null) return false;
    return state.groups.some(shows);
  };
  // 组里列的文档的类型：按编号取的组是关系指向的类型，按条件取的组是持有关系的类型。两头都读的相关两头同属
  // 关系指向的类型。
  const listedType = (group: TraceGroup): string => (group.ids !== null ? group.targetType : group.holderType);

  // path 是从根到这个节点的路径（含两头），用来认出绕回来的文档。prefix 是这一条分支的地址：同一篇可以在
  // 两条分支上同时展开着，各自的行要有各自的键。
  const walk = (node: TraceNode, path: readonly string[], depth: number, prefix: string): void => {
    const state = model.groupsOf(node);
    if (state === undefined) {
      rows.push({ kind: 'note', note: 'loading', key: `${prefix}loading`, depth });
      return;
    }
    if (state.error !== null) {
      rows.push({ kind: 'note', note: 'error', error: state.error, key: `${prefix}error`, depth });
      return;
    }
    for (const view of state.groups) {
      if (!shows(view)) continue;
      const { group } = view;
      wantedTypes.add(listedType(group));
      rows.push({ kind: 'group', key: `${prefix}${group.key}`, depth, node, group, pending: view.pending });
      for (const id of view.own) {
        if (!model.hasRow(id)) wantedRows.add(id);
      }
      for (const id of view.theirs.slice(0, groupPageSize)) {
        if (!model.hasRow(id)) wantedRows.add(id);
      }
      for (const item of group.items) {
        const cycle = path.includes(item.id);
        const canOpen = !cycle && expandable(item);
        const key = `${prefix}${group.key}\n${item.id}`;
        const expanded = canOpen && model.isOpen(key);
        rows.push({ kind: 'doc', key, depth, node: item, group, expandable: canOpen, expanded, cycle });
        if (expanded) walk(item, [...path, item.id], depth + 1, `${key}\n`);
      }
      for (const id of group.missing) {
        rows.push({ kind: 'missing', key: `${prefix}${group.key}\n${id}`, depth, id, group });
      }
      if (group.total > groupPageSize) {
        rows.push({ kind: 'more', key: `${prefix}${group.key}\nmore`, depth, more: group.total - groupPageSize, group, node });
      }
    }
  };

  for (const doc of model.roots) {
    wantedTypes.add(doc.type);
    const node: TraceNode = { id: doc.id, type: doc.type, collection: doc.collection, folder: doc.folder };
    const canOpen = expandable(node);
    const expanded = canOpen && model.isOpen(doc.id);
    rows.push({ kind: 'root', key: doc.id, doc, expandable: canOpen, expanded });
    if (expanded) walk(node, [doc.id], 1, `${doc.id}\n`);
  }
  return { rows, wantedRows: [...wantedRows], wantedTypes: [...wantedTypes].sort() };
}

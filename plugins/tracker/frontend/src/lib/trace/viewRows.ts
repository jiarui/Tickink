// 把追溯视图拍平成行：列表的一页是根行，展开一根是它的各组，组里的每一篇展开来又是各组。
// 组由引擎算好，这里只决定哪些行画出来、哪些节点的组还要取；组头的判断和行上的徽章从本轮的语义结论取。
// 和树形视图、追溯面板同一个做法：组件只管画行，不递归。纯逻辑，不认识 Svelte 和消息表。
import type { DocSummary, TraceGroup, TraceRow, TypeDef } from '../api/types';
import type { GroupSemantics, RowBadges, Semantics } from '../semantics/evaluate';
import { blockedOf, cycleOf, isUncovered, isUnsourced, lifecycleOfFields } from './judgments';
import type { TraceNode } from './relations';

// 一个节点的组。只有组头时 full 是 false：篇数和找不到的编号都在，行没有，够判断能不能展开。
// 展开着的行要全的组。error 不是 null 时这一节点的组没取到。
export interface NodeEntry {
  groups: TraceGroup[];
  full: boolean;
  error: unknown;
}

export interface ViewModel {
  // 根行：列表的一页。
  roots: readonly DocSummary[];
  // 一个节点的组。还没取到是 undefined。
  nodeOf: (id: string) => NodeEntry | undefined;
  // 哪些行展开着，按行的键。键带着分支：同一篇在两条分支上是两行，各展各的，一处展开不带着别处也展开。
  isOpen: (key: string) => boolean;
  // 下判断、认得出字段都要类型。
  types: TypeDef[];
  // 本轮的语义结论。还没到时是 null：空的组先不画，判断留空，行上没有徽章。
  semantics: Semantics | null;
}

export type ViewRow =
  | { kind: 'root'; key: string; doc: DocSummary; expandable: boolean; expanded: boolean; badges?: RowBadges }
  // 组头一行：方向、关系、篇数、分布和判断都在它上面。depth 是它列的文档行的深度。
  | { kind: 'group'; key: string; depth: number; node: TraceNode; group: TraceGroup; semantics: GroupSemantics | undefined }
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
      badges?: RowBadges;
    }
  // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级。
  | { kind: 'missing'; key: string; depth: number; id: string; group: TraceGroup }
  // 第一页装不下的篇数。
  | { kind: 'more'; key: string; depth: number; more: number; group: TraceGroup; node: TraceNode }
  // loading：这个节点的组还在取；error：没取到。
  | { kind: 'note'; key: string; depth: number; note: 'loading' | 'error'; error?: unknown };

export interface ViewRows {
  rows: ViewRow[];
  // 要组头的编号：画出来的、可能展开的行。在手里的不用再要，由取数的那一边筛。
  wantedHeads: string[];
  // 要全的组的编号：展开着的行。
  wantedFull: string[];
}

export function viewRows(model: ViewModel): ViewRows {
  const rows: ViewRow[] = [];
  const wantedHeads = new Set<string>();
  const wantedFull = new Set<string>();

  // 这一组值不值得画：有文档、有找不到的编号，或者带着判断（未覆盖、无来源、阻塞、依赖成环）。
  // 空的组不画：视图里每一行都列全了空的组，一路展开下去全是噪音。语义结论还没到时判不了，先不画空的。
  const shows = (nodeId: string, group: TraceGroup): boolean => {
    if (group.total > 0 || group.missing.length > 0) return true;
    const semantics = model.semantics?.groupOf(nodeId, group);
    if (semantics === undefined) return false;
    return isUncovered(semantics) || isUnsourced(semantics) || (blockedOf(semantics) ?? 0) > 0 || cycleOf(semantics) !== undefined;
  };
  // 一个节点底下有没有可画的。组头还没取到时先当有：展开的箭头先画着，取到了再说。组没取到的也当有：
  // 错误要画在它底下，箭头收了就画不出来。
  const expandable = (id: string): boolean => {
    const entry = model.nodeOf(id);
    if (entry === undefined || entry.error !== null) return true;
    return entry.groups.some((group) => shows(id, group));
  };

  // path 是从根到这个节点的路径（含两头），用来认出绕回来的文档。prefix 是这一条分支的地址：同一篇可以在
  // 两条分支上同时展开着，各自的行要有各自的键。
  const walk = (node: TraceNode, path: readonly string[], depth: number, prefix: string): void => {
    const entry = model.nodeOf(node.id);
    if (entry !== undefined && entry.error !== null) {
      rows.push({ kind: 'note', note: 'error', error: entry.error, key: `${prefix}error`, depth });
      return;
    }
    // 只有组头的：全的组还没取到，行画不出来。
    if (entry === undefined || !entry.full) {
      rows.push({ kind: 'note', note: 'loading', key: `${prefix}loading`, depth });
      return;
    }
    for (const group of entry.groups) {
      if (!shows(node.id, group)) continue;
      rows.push({ kind: 'group', key: `${prefix}${group.key}`, depth, node, group, semantics: model.semantics?.groupOf(node.id, group) });
      for (const item of group.items) {
        const cycle = path.includes(item.id);
        // 引擎说这一篇没有组可展开的（类型上就没有），不必为它要组头。
        const canOpen = !cycle && item.expandable && expandable(item.id);
        const key = `${prefix}${group.key}\n${item.id}`;
        const expanded = canOpen && model.isOpen(key);
        rows.push({ kind: 'doc', key, depth, node: item, group, expandable: canOpen, expanded, cycle });
        if (cycle || !item.expandable) continue;
        wantedHeads.add(item.id);
        if (expanded) {
          wantedFull.add(item.id);
          walk(item, [...path, item.id], depth + 1, `${key}\n`);
        }
      }
      // 正文链接里同一个原始地址可能出现多次，键里带断链下标才不会撞键；id 仍保留原地址供显示。
      for (const [index, id] of group.missing.entries()) {
        rows.push({ kind: 'missing', key: `${prefix}${group.key}\nmissing\n${index}\n${id}`, depth, id, group });
      }
      if (group.total > group.items.length) {
        rows.push({ kind: 'more', key: `${prefix}${group.key}\nmore`, depth, more: group.total - group.items.length, group, node });
      }
    }
  };

  for (const doc of model.roots) {
    wantedHeads.add(doc.id);
    // 根行的生命周期从手里的字段算：作废的一篇，它的组头上不再给它下判断。展开出来的行由徽章给。
    const node: TraceNode = {
      id: doc.id,
      type: doc.type,
      collection: doc.collection,
      folder: doc.folder,
      childFolder: doc.childFolder,
      lifecycle: lifecycleOfFields(model.types.find((item) => item.name === doc.type), doc.fields),
    };
    const canOpen = expandable(node.id);
    const expanded = canOpen && model.isOpen(doc.id);
    rows.push({ kind: 'root', key: doc.id, doc, expandable: canOpen, expanded });
    if (expanded) {
      wantedFull.add(doc.id);
      walk(node, [doc.id], 1, `${doc.id}\n`);
    }
  }

  // 行上的徽章（状态、作废、判断、到了没到）一批算完：给文档行各挂一份，找不到的不挂。
  const badges = new Map((model.semantics?.rowBadges(rows.flatMap((row) => (row.kind === 'root' ? [row.doc.id] : row.kind === 'doc' ? [row.node.id] : []))) ?? []).map((item) => [item.id, item]));
  return {
    rows: rows.map((row) => {
      if (row.kind === 'root') return { ...row, badges: badges.get(row.doc.id) };
      if (row.kind === 'doc') return { ...row, badges: badges.get(row.node.id) };
      return row;
    }),
    wantedHeads: [...wantedHeads],
    wantedFull: [...wantedFull],
  };
}

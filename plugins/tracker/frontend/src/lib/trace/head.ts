// 追溯的组头上有什么：组叫什么、方向标记、分布和判断怎么画、“在表格中查看”落到哪。文档下的面板和集合上的
// 追溯视图共用这一份。纯逻辑，不认识 Svelte。
import type { Collection, TraceGroup, TraceSide, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';
import { collectionHref } from '../router/route';
import { buildSearch, type ListState } from '../state/listState';
import { implementedViews, parseViews, tableViewOf } from '../views/config';
import {
  blockedOf,
  countOf,
  cycleOf,
  distributionOf,
  droppedOf,
  isDropped,
  isUncovered,
  isUnsourced,
  overlapOf,
  pendingOf,
  progressOf,
} from './judgments';
import {
  definitionsOf,
  groupListState,
  tableCollectionsOf,
  tableSideOf,
  typeLabelOf,
  uncoveredListState,
  unsetListState,
  type GroupDefs,
  type TraceNode,
} from './relations';

type Trace = Messages['doc']['trace'];

// 组的名字：列的文档的类型 · 关系所在的字段。文件夹里的上级和子项没有字段。指向好几个类型的组，类型那一段是
// 几个类型的名字连起来的。
export function groupTitle(group: TraceGroup, defs: GroupDefs, trace: Trace): string {
  if (group.kind === 'children') return trace.children;
  if (group.kind === 'parent') return trace.parent;
  return trace.group(typeLabelOf(defs, group, ' / '), defs.field?.label ?? group.field);
}

// 组头的方向标记：上游 ↑、相关 ↔、下游不带（它是顺着读的方向，多数行都是它）。
// 上游和下游的组常常同名（任务的依赖两头都叫“任务 · 依赖”），隔着几屏就看不出是哪一头。
export function markOf(side: TraceSide): string {
  return side === 'upstream' ? '↑' : side === 'related' ? '↔' : '';
}

export interface HeadView {
  values: { value: string; label: string; hits: number }[];
  progress: string;
  // 这一组里作废的篇数。作废的照实列在组里，提醒一声；进展的分母里没有它们。
  dropped: number;
  uncovered: boolean;
  // 这一篇没写来处（trace: derive 的上游是空的），和无来源的清单链接一起给。
  unsourced: boolean;
  blocked: number;
  // trace: affects 的下游里没做完的篇数。
  pending: number;
  cycle: string;
  // 字段声明了 independent、这一组里有重合时的提醒；没有声明或者没有重合时是空串。
  overlap: string;
}

// 组头的分布、进展和判断。nodeType 和 nodeState 是这一篇自己的类型和它在第一个枚举字段上的值：重合的文字
// 要点明这一篇上比的是哪个字段（它不在 defs 里，defs 说的是关系和列出来那一侧）；这一篇作废了就不给它
// 下判断——作废的文档不参与任何判断，组头的分布和“作废”的提醒照旧。
export function headOf(group: TraceGroup, defs: GroupDefs, trace: Trace, nodeType: TypeDef | null, nodeState = ''): HeadView {
  const dist = distributionOf(defs.target);
  const progress = progressOf(defs.target, group);
  const blocked = blockedOf(group, defs.field, defs.target);
  const pending = pendingOf(group, defs.field, defs.target);
  const cycle = cycleOf(group, defs.field);
  const judged = !isDropped(nodeState, nodeType);
  // 重合的文字要说清是哪两个字段：自己指向的比的是这一篇的 by 和列出来那篇的 from，对面指向这一篇的反过来。
  // 列出来那一侧的类型在 defs 里：自己指向的是被指向的那一头，对面指向的是持有方。
  const rule = defs.field?.independent;
  const overlap = overlapOf(group, defs.field) ?? 0;
  let overlapText = '';
  if (rule !== undefined && overlap > 0 && judged) {
    const label = (type: TypeDef | null, name: string) => type?.fields.find((item) => item.name === name)?.label ?? name;
    const own = group.ids !== null;
    const listed = own ? defs.target : defs.holder;
    const listedField = own ? rule.from : rule.by;
    const hereField = own ? rule.by : rule.from;
    overlapText = trace.overlap(overlap, label(listed, listedField), label(nodeType, hereField));
  }
  return {
    values: (dist?.values ?? []).map((value) => ({
      value,
      label: dist?.labels?.[value] ?? value,
      hits: countOf(group.distribution, value),
    })),
    // 空的组没有进展可说（0/0 只是噪音）。
    progress: !judged || progress === undefined || group.total === 0 ? '' : trace.progress(progress.done, progress.total),
    dropped: droppedOf(defs.target, group),
    uncovered: judged && isUncovered(group, defs.field),
    unsourced: judged && isUnsourced(group, defs.field),
    blocked: judged ? (blocked ?? 0) : 0,
    pending: judged ? (pending ?? 0) : 0,
    cycle: judged && cycle !== undefined ? trace.depCycle(cycle.members) : '',
    overlap: overlapText,
  };
}

// “在表格中查看”落到这几个集合里第一个有表格视图的，地址由 stateOf 按集合给。stateOf 给不出（null）就没有链接。
export function tableViewHref(
  collections: Pick<Collection, 'name' | 'views'>[],
  names: readonly string[],
  type: TypeDef | null,
  types: TypeDef[],
  lang: string,
  stateOf: (collection: string) => ListState | null,
): string | undefined {
  for (const name of names) {
    const views = collections.find((item) => item.name === name)?.views;
    const tableId = tableViewOf(parseViews(views, type, implementedViews, lang, types).views)?.id;
    if (tableId === undefined) continue;
    const state = stateOf(name);
    if (state === null) return undefined;
    return collectionHref(buildSearch({ ...state, view: tableId }));
  }
  return undefined;
}

// “在表格中查看”：落到这一组的集合里第一个有表格视图的，带上这一组的条件。两头都读的相关两头都有文档时
// 带不出条件，不给。
export function tableHref(
  group: TraceGroup,
  node: TraceNode,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const side = tableSideOf(group);
  if (side === null) return undefined;
  const defs = definitionsOf(group, types);
  // 列的文档来自好几个类型时，条件只能带进其中一个集合，其余的在那张表里看不见：不给链接。
  if (defs.target === null) return undefined;
  return tableViewHref(collections, tableCollectionsOf(group, side), defs.target, types, lang, (name) =>
    groupListState(group, node, types, name, side),
  );
}

// “未覆盖”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有没被指向的。组是空的，普通的“在表格中查看”
// 带不出东西，所以另给一条：带着“没有被指向”的条件落回这个集合的表格视图。
export function uncoveredHrefOf(
  group: TraceGroup,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field, target } = defs;
  if (holder === null || field === null || !isUncovered(group, field)) return undefined;
  return tableViewHref(collections, [node.collection], target, types, lang, (name) =>
    uncoveredListState({ holder, field }, name),
  );
}

// “无来源”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有没写这个字段的。组是空的，普通的
// “在表格中查看”带不出东西，所以另给一条：带着“字段未设置”的条件落回这个集合的表格视图。
export function unsourcedHrefOf(
  group: TraceGroup,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || !isUnsourced(group, field)) return undefined;
  return tableViewHref(collections, [node.collection], holder, types, lang, (name) =>
    unsetListState({ field }, name),
  );
}

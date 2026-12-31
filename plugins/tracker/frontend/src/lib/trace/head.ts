// 追溯的组头上有什么：组叫什么、方向标记、分布和判断怎么画、“在表格中查看”落到哪。文档下的面板和集合上的
// 追溯视图共用这一份。组是引擎给的结构，判断是 lib/semantics 给的结论（GroupSemantics），这里只把两样合起来排。
// 纯逻辑，不认识 Svelte。
import type { Collection, ReachedResult, TraceGroup, TraceSide, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';
import { collectionHref } from '../router/route';
import { buildSearch, type ListState } from '../state/listState';
import { implementedViews, parseViews, tableViewOf } from '../views/config';
import { independenceOf } from '../semantics/declare';
import type { GroupSemantics, JudgmentResult } from '../semantics/evaluate';
import {
  arrivalOf,
  blockedOf,
  countOf,
  cycleOf,
  droppedOf,
  isDropped,
  isUncovered,
  isUnsourced,
  judgedOf,
  lifecycleFieldOf,
  overlapOf,
  pendingOf,
  progressOf,
  type Verdict,
} from './judgments';
import {
  blockedListState,
  definitionsOf,
  groupListState,
  overlapListState,
  pendingListState,
  cycleListState,
  tableCollectionsOf,
  tableSideOf,
  typeLabelOf,
  unsourcedListState,
  unreachedListState,
  unreferencedListState,
  type GroupDefs,
  type TraceNode,
} from './relations';

type Trace = Messages['doc']['trace'];

// 组的名字：列的文档的类型 · 关系所在的字段。文件夹里的上级和子项没有字段。指向好几个类型的组，类型那一段是
// 几个类型的名字连起来的。
export function groupTitle(group: TraceGroup, defs: GroupDefs, trace: Trace): string {
  if (group.kind === 'links') return group.side === 'upstream' ? trace.bodyLinks : trace.bodyBacklinks;
  if (group.kind === 'children') return trace.children;
  if (group.kind === 'parent') return trace.parent;
  return trace.group(typeLabelOf(defs, group, ' / '), defs.field?.label ?? group.field);
}

// 正文链接的断链地址不是文档编号，原因按引擎给的是否删除、是否不唯一区分；认不出的原因按目标不存在说。
export function linkMissingReasonText(group: TraceGroup, ref: string, trace: Trace): string {
  const reason = group.missingInfo?.find((info) => info.ref === ref)?.reason;
  if (reason === 'deleted') return trace.linkDeleted;
  if (reason === 'ambiguous') return trace.linkAmbiguous;
  return trace.linkNotFound;
}

// 组头的方向标记：上游 ↑、相关 ↔、下游不带（它是顺着读的方向，多数行都是它）。
// 上游和下游的组常常同名（任务的依赖两头都叫“任务 · 依赖”），隔着几屏就看不出是哪一头。
export function markOf(side: TraceSide): string {
  return side === 'upstream' ? '↑' : side === 'related' ? '↔' : '';
}

export interface HeadView {
  values: { value: string; label: string; hits: number }[];
  // 进展：列的文档的类型里每个写了 done 的枚举字段各一句，按字段的顺序，比如“状态 2/3 完成”“判定 1/2 完成”。
  // 作废的文档不进分母。没有写了 done 的字段、空的组、这一篇作废时是空的。
  progress: string[];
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
  // 按条件取的组：有结论的里满足了几篇，“满足 N/M”。未判的不进 N/M；没有结论、这一篇作废，都是空串。
  satisfied: string;
  // 按条件取的组里判不了的篇数；没有求值、这一篇作废时是 0。
  unjudged: number;
  // 按条件取的组里一篇能判的都没有（比如准则全退役了）：显式显示“未判”，不留空。
  unconcluded: boolean;
  // 列的是指着这一篇的准则时：到了，或者没到和原因（一条都没有、几条不满足、几条判不了）。按此刻的库算。
  // 别的组、这一篇作废时是空串。
  arrival: string;
  arrivalReached: boolean;
}

// 组头的分布、进展和判断。semantics 是 lib/semantics 给这一组的结论，还没到（或者这一组没有结论）时是 undefined：
// 那就只有篇数，判断都留空。nodeType 和 nodeLifecycle 是这一篇自己的类型和它在生命周期字段上的值：重合的文字
// 要点明这一篇上比的是哪个字段（它不在 defs 里，defs 说的是关系和列出来那一侧）；这一篇作废了就不给它
// 下判断——作废的文档不参与任何判断，组头的分布和“作废”的提醒照旧。
export function headOf(
  group: TraceGroup,
  semantics: GroupSemantics | undefined,
  defs: GroupDefs,
  trace: Trace,
  nodeType: TypeDef | null,
  nodeLifecycle = '',
): HeadView {
  const lifecycleField = lifecycleFieldOf(defs.target);
  const blocked = blockedOf(semantics);
  const pending = pendingOf(semantics);
  const cycle = cycleOf(semantics);
  const judged = !isDropped(nodeLifecycle, nodeType);
  const label = (type: TypeDef | null | undefined, name: string): string => type?.fields.find((item) => item.name === name)?.label ?? name;
  // 重合的文字要说清是哪两个字段：自己指向的比的是这一篇的 by 和列出来那篇的 from，对面指向这一篇的反过来。
  // 列出来那一侧的类型在 defs 里：自己指向的是被指向的那一头，对面指向的是持有方。
  const rule = defs.holder === null || defs.field === null ? undefined : independenceOf(defs.holder, defs.field);
  const overlap = overlapOf(semantics) ?? 0;
  let overlapText = '';
  if (rule !== undefined && overlap > 0 && judged) {
    const own = group.ids !== null;
    const listed = own ? defs.target : defs.holder;
    const listedField = own ? rule.from : rule.by;
    const hereField = own ? rule.by : rule.from;
    overlapText = trace.overlap(overlap, label(listed, listedField), label(nodeType, hereField));
  }
  // 判断的求值。这一篇自己作废时同别的判断一样不提。
  const counts = judged ? judgedOf(group, semantics) : undefined;
  // 未判的不进 N/M，有结论的才算数；全是未判时不说 0/0，只给“未判 N”。
  const concluded = counts === undefined ? 0 : counts.met + counts.unmet;
  const satisfied = counts !== undefined && concluded > 0 ? trace.satisfied(counts.met, concluded) : '';
  const unjudged = counts?.unjudged ?? 0;
  const unconcluded = counts !== undefined && concluded === 0 && unjudged === 0 && group.total > 0;
  // 到了没到：和求值一起给；这一篇作废时不提。
  const arrival = judged ? arrivalOf(semantics?.reached) : undefined;
  const arrivalText =
    arrival === undefined
      ? ''
      : trace.arrival(typeLabelOf(defs, group, ' / '), arrival.reached, arrival.none, arrival.unmet, arrival.unjudged);
  return {
    values: (lifecycleField?.values ?? []).map((value) => ({
      value,
      label: lifecycleField?.labels?.[value] ?? value,
      hits: countOf(semantics?.lifecycleDistribution, value),
    })),
    progress: judged ? progressOf(semantics).map((entry) => trace.progress(label(defs.target, entry.field), entry.done, entry.total)) : [],
    dropped: droppedOf(defs.target, semantics),
    uncovered: judged && isUncovered(semantics),
    unsourced: judged && isUnsourced(semantics),
    blocked: judged ? (blocked ?? 0) : 0,
    pending: judged ? (pending ?? 0) : 0,
    cycle: judged && cycle !== undefined ? trace.depCycle(cycle.members) : '',
    overlap: overlapText,
    satisfied,
    unjudged,
    unconcluded,
    arrival: arrivalText,
    arrivalReached: arrival?.reached ?? false,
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
  semantics: GroupSemantics | undefined,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || !isUncovered(semantics)) return undefined;
  return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, (name) =>
    unreferencedListState({ holder, field }, name),
  );
}

// “没到”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有没到的。准则都满足时清单是空的，不给链接。
export function unreachedHrefOf(
  semantics: GroupSemantics | undefined,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null) return undefined;
  const reached = semantics?.reached;
  if (reached === undefined || reached.reached) return undefined;
  return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, (name) =>
    unreachedListState({ holder, field }, name),
  );
}

// 清单落在这一篇自己的集合里，所以视图按这一篇自己的类型认，不是按组里列出来的类型。
function nodeTypeOf(node: TraceNode, types: TypeDef[]): TypeDef | null {
  return types.find((item) => item.name === node.type) ?? null;
}

// “无来源”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有没写这个字段的。组是空的，普通的
// “在表格中查看”带不出东西，所以另给一条：带着“无来源”的语义条件落回这个集合的表格视图。
export function unsourcedHrefOf(
  semantics: GroupSemantics | undefined,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || !isUnsourced(semantics)) return undefined;
  return tableViewHref(collections, [node.collection], holder, types, lang, (name) =>
    unsourcedListState({ holder, field }, name),
  );
}

// “阻塞”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有被阻塞的。阻塞只挂在 depends 的上游组上，节点是持有方。
export function blockedHrefOf(
  semantics: GroupSemantics | undefined,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || (semantics?.blocked ?? 0) <= 0) return undefined;
  return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, (name) =>
    blockedListState({ holder, field }, name),
  );
}

// “还没做完”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有还指向没做完的。它挂在 affects 的下游组上，
// 节点是被指着的那一头，和没到、未覆盖一样落回自己的集合。
export function pendingHrefOf(
  semantics: GroupSemantics | undefined,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || (semantics?.pending ?? 0) <= 0) return undefined;
  return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, (name) =>
    pendingListState({ holder, field }, name),
  );
}

// “依赖成环”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有在环上的。节点是持有方（depends 的上游组）。
export function cycleHrefOf(
  semantics: GroupSemantics | undefined,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || semantics?.cycle === undefined) return undefined;
  return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, (name) =>
    cycleListState({ holder, field }, name),
  );
}

// “重合”的徽章旁边的“在表格中查看”：所有两头有一样值的持有方。自己指向的组里节点就是持有方，落在它自己的集合；
// 对面指过来的组里持有方是列出来的类型，落在那个类型有表格视图的集合。列出来的集合没带类型时认不出，就不给。
export function overlapHrefOf(
  semantics: GroupSemantics | undefined,
  node: TraceNode,
  group: TraceGroup,
  defs: GroupDefs,
  types: TypeDef[],
  collections: (Pick<Collection, 'name' | 'views'> & { type?: string })[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || (semantics?.overlap ?? 0) <= 0) return undefined;
  if (independenceOf(holder, field) === undefined) return undefined;
  const state = (name: string) => overlapListState({ holder, field }, name);
  if (group.ids !== null) return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, state);
  const names = collections.filter((entry) => entry.type === holder.name).map((entry) => entry.name);
  return tableViewHref(collections, names, holder, types, lang, state);
}

// 行上判断的徽章的文字：满足、不满足、未判。
export function verdictText(verdict: Verdict, trace: Trace): string {
  return verdict === 'met' ? trace.met : verdict === 'unmet' ? trace.unmet : trace.noVerdict;
}

// 徽章悬停时的解释：不满足时说查了几篇、几篇不满足；判不了时，句子和类型声明对不上的说对不上，
// 其余（没写、切不出、锚点解析不出来、要查的一篇都没有）都是没有可查的。
export function verdictDetailText(result: JudgmentResult | undefined, trace: Trace): string {
  if (result === undefined) return '';
  if (result.met === false) return trace.unsatisfied(result.total, result.total - result.hit);
  if (result.met === null && result.problem !== undefined) return trace.unfit;
  if (result.met === null) return trace.noCandidates;
  return '';
}

// 到了没到的文字：到了，或者没到和原因。subject 是指着它的那一类文档的名字：组头上有列出来的类型的显示名，
// 行上只有通称。没有这一项时是空串。
export function arrivalText(result: ReachedResult | undefined, subject: string, trace: Trace): string {
  const arrival = arrivalOf(result);
  if (arrival === undefined) return '';
  return trace.arrival(subject, arrival.reached, arrival.none, arrival.unmet, arrival.unjudged);
}

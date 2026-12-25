// 追溯的组头上有什么：组叫什么、方向标记、分布和判断怎么画、“在表格中查看”落到哪。文档下的面板和集合上的
// 追溯视图共用这一份。纯逻辑，不认识 Svelte。
import type { Collection, JudgmentResult, ReachedResult, TraceGroup, TraceSide, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';
import { collectionHref } from '../router/route';
import { buildSearch, type ListState } from '../state/listState';
import { implementedViews, parseViews, tableViewOf } from '../views/config';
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
  passedOf,
  pendingOf,
  progressOf,
  verdictFieldOf,
  type Verdict,
} from './judgments';
import {
  definitionsOf,
  groupListState,
  tableCollectionsOf,
  tableSideOf,
  typeLabelOf,
  uncoveredListState,
  unreachedListState,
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
  // 结论字段的分布（只数不作废的）：记录型类型的组头画这一排。
  outcomeValues: { value: string; label: string; hits: number }[];
  progress: string;
  // 通过率，只在结论字段声明了 passed 时有；作废的文档不进分母。
  outcome: string;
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
  // 按条件取的组：有结论的里满足了几篇，“满足 N/M”。未判的不进 N/M；没有结论、这一篇作废、旧引擎，都是空串。
  satisfied: string;
  // 按条件取的组里判不了的篇数；没有求值、这一篇作废时是 0。
  unjudged: number;
  // 按条件取的组里一篇能判的都没有（比如准则全退役了）：显式显示“未判”，不留空。
  unconcluded: boolean;
  // 这一篇的状态和它下面那一组的求值对不上时的那一句；对得上、没有结论、这一篇作废、类型没写 done 时是空串。
  mismatch: string;
  // 列的是指着这一篇的准则时：到了，或者没到和原因（一条都没有、几条不满足、几条判不了）。引擎判的，按此刻的库算。
  // 别的组、这一篇作废时是空串。
  arrival: string;
  arrivalReached: boolean;
}

// 组头的分布、进展和判断。nodeType 和 nodeLifecycle 是这一篇自己的类型和它在生命周期字段上的值：重合的文字
// 要点明这一篇上比的是哪个字段（它不在 defs 里，defs 说的是关系和列出来那一侧）；这一篇作废了就不给它
// 下判断——作废的文档不参与任何判断，组头的分布和“作废”的提醒照旧。
export function headOf(group: TraceGroup, defs: GroupDefs, trace: Trace, nodeType: TypeDef | null, nodeLifecycle = ''): HeadView {
  const lifecycleField = lifecycleFieldOf(defs.target);
  const verdictField = verdictFieldOf(defs.target);
  const progress = progressOf(defs.target, group);
  const outcome = passedOf(defs.target, group);
  const blocked = blockedOf(group, defs.field, defs.target);
  const pending = pendingOf(group, defs.field, defs.target);
  const cycle = cycleOf(group, defs.field);
  const judged = !isDropped(nodeLifecycle, nodeType);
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
  // 判断的求值：引擎数好挂在组上。这一篇自己作废时同别的判断一样不提。
  const counts = judged ? judgedOf(group) : undefined;
  // 未判的不进 N/M，有结论的才算数；全是未判时不说 0/0，只给“未判 N”。
  const concluded = counts === undefined ? 0 : counts.met + counts.unmet;
  const satisfied = counts !== undefined && concluded > 0 ? trace.satisfied(counts.met, concluded) : '';
  const unjudged = counts?.unjudged ?? 0;
  const unconcluded = counts !== undefined && concluded === 0 && unjudged === 0 && group.total > 0;
  // 和状态对不对得上：生命周期字段写了 done、至少一个取值算到达时才有得比。有判不了的不说对不上：
  // 没结论时说“都满足了”或“还有不满足的”都是猜。
  const stateField = lifecycleFieldOf(nodeType);
  const done = stateField?.done ?? [];
  let mismatch = '';
  if (counts !== undefined && stateField !== undefined && done.length > 0) {
    const label = (value: string): string => stateField.labels?.[value] ?? value;
    // 引擎已经判了到了没到的组，没到的原因说在那一枚徽章上；这里只补另一半——都满足了，人还没标。
    if (nodeLifecycle !== '' && done.includes(nodeLifecycle)) {
      if (group.reached === undefined && counts.unmet > 0) mismatch = trace.stateButUnmet(label(nodeLifecycle), counts.unmet);
    } else if (counts.unmet === 0 && counts.unjudged === 0 && counts.met > 0) {
      mismatch = trace.metButState(label(done[0]));
    }
  }
  // 到了没到：引擎算好挂在组上，和求值一起给；这一篇作废时引擎不给，这里也不提。
  const arrival = judged ? arrivalOf(group.reached) : undefined;
  const arrivalText =
    arrival === undefined
      ? ''
      : trace.arrival(typeLabelOf(defs, group, ' / '), arrival.reached, arrival.none, arrival.unmet, arrival.unjudged);
  return {
    values: (lifecycleField?.values ?? []).map((value) => ({
      value,
      label: lifecycleField?.labels?.[value] ?? value,
      hits: countOf(group.lifecycleDistribution, value),
    })),
    outcomeValues: (verdictField?.values ?? []).map((value) => ({
      value,
      label: verdictField?.labels?.[value] ?? value,
      hits: countOf(group.verdictDistribution, value),
    })),
    // 空的组没有进展可说（0/0 只是噪音）。
    progress: !judged || progress === undefined || group.total === 0 ? '' : trace.progress(progress.done, progress.total),
    outcome: !judged || outcome === undefined || group.total === 0 ? '' : trace.outcome(outcome.passed, outcome.total),
    dropped: droppedOf(defs.target, group),
    uncovered: judged && isUncovered(group, defs.field),
    unsourced: judged && isUnsourced(group, defs.field),
    blocked: judged ? (blocked ?? 0) : 0,
    pending: judged ? (pending ?? 0) : 0,
    cycle: judged && cycle !== undefined ? trace.depCycle(cycle.members) : '',
    overlap: overlapText,
    satisfied,
    unjudged,
    unconcluded,
    mismatch,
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
  group: TraceGroup,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null || !isUncovered(group, field)) return undefined;
  return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, (name) =>
    uncoveredListState({ holder, field }, name),
  );
}

// “没到”的徽章旁边的“在表格中查看”：这一篇所在的集合里所有没到的。准则都满足时清单是空的，不给链接。
export function unreachedHrefOf(
  group: TraceGroup,
  node: TraceNode,
  defs: GroupDefs,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'views'>[],
  lang: string,
): string | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null) return undefined;
  if (group.reached === undefined || group.reached.reached) return undefined;
  return tableViewHref(collections, [node.collection], nodeTypeOf(node, types), types, lang, (name) =>
    unreachedListState({ holder, field }, name),
  );
}

// 清单落在这一篇自己的集合里，所以视图按这一篇自己的类型认，不是按组里列出来的类型。
function nodeTypeOf(node: TraceNode, types: TypeDef[]): TypeDef | null {
  return types.find((item) => item.name === node.type) ?? null;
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

// 行上判断的徽章的文字：满足、不满足、未判。
export function verdictText(verdict: Verdict, trace: Trace): string {
  return verdict === 'met' ? trace.met : verdict === 'unmet' ? trace.unmet : trace.noVerdict;
}

// 徽章悬停时的解释：不满足时说查了几篇、几篇不满足；判不了时，句子和类型声明对不上的说对不上，
// 其余（没写、切不出、锚点解析不出来、要查的一篇都没有）都是没有可查的。
export function verdictDetailText(row: { judgment?: JudgmentResult }, trace: Trace): string {
  const result = row.judgment;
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

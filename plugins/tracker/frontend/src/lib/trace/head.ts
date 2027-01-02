// 追溯的组头上有什么：组叫什么、方向标记、分布和判断怎么画、“在表格中查看”落到哪。文档下的面板和集合上的
// 追溯视图共用这一份。组是引擎给的结构，判断是 lib/semantics 给的结论（GroupSemantics），这里只把两样合起来排。
// 纯逻辑，不认识 Svelte。
import type { Collection, ReachedResult, TraceGroup, TraceSide, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';
import { basePath, listHref } from '../router/route';
import type { SemanticCondition } from '../state/listState';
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
  groupListState,
  semanticListState,
  typeLabelOf,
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

// 组头上的两条链接，都走 relations.ts 的交接规则：目标只可能在一个集合里就带 col=，否则落首页的全库表格。
// “在表格中查看”是这一组的文档：关系上的展开当筛选。组是入向并了别的关系之类带不出的，没有链接。
export function groupTableHref(group: TraceGroup, node: TraceNode, base = basePath()): string | undefined {
  const state = groupListState(group, node);
  return state === null ? undefined : listHref(state, base);
}

// 组头徽章旁“在表格中查看全部”的条件：关系是 defs 里的那一条（持有方.字段）。组不是字段关系（上级、子项、
// 正文链接）时没有；重合只在有独立性声明时才有。
export function relationCondition(
  kind: 'unreferenced' | 'unreached' | 'unsourced' | 'blocked' | 'pending' | 'cycle' | 'overlap',
  defs: GroupDefs,
): SemanticCondition | undefined {
  const { holder, field } = defs;
  if (holder === null || field === null) return undefined;
  if (kind === 'overlap' && independenceOf(holder, field) === undefined) return undefined;
  return { kind, target: `${holder.name}.${field.name}` };
}

// 一条语义条件的清单在表格里看。
export function semanticListHref(
  condition: SemanticCondition,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type'>[],
  base = basePath(),
): string {
  return listHref(semanticListState(condition, types, collections), base);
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

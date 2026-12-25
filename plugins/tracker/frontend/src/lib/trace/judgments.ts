// 追溯里的东西分三类，这里只管把它们从引擎给的组和行上认出来，不按类型声明自己推规则：
// - 统计：生命周期字段的分布。作废的文档也在分布里，只是不进进展的分母。
// - 判断：进展（每个写了 done 的枚举字段各一份）、连没连上（未覆盖、无来源）、做完没有（阻塞、还没做完）、
//   两头的值（重合）、关系的形状（依赖成环），还有判断的求值（满足、不满足、判不了）和由它得出的到了没到。
//   这些都是引擎读的时候算好挂在组和行上的，这里只是取出来；“这一篇自己作废了就不提”是组头的事。
// 判断只看库此刻的内容，不看时钟也不看历史，所以读时现算、不写进文件、也不挂成文档的问题。
// 看得见不需要声明，下判断需要：只沿类型文件里声明过的关系和取值算。纯逻辑，不认识 Svelte 和消息表。
import type { FieldDef, FieldFacet, JudgmentResult, ReachedResult, TraceCycle, TraceGroup, TypeDef } from '../api/types';

// 生命周期字段。它不是声明，是引擎从 done 和 dropped 推出来、经接口下发的；一个类型至多一个，推不出来时没有。
export function lifecycleFieldOf(type: TypeDef | null | undefined): FieldDef | undefined {
  return type?.fields.find((field) => field.role === 'lifecycle');
}

// 分布里某个取值的篇数。
export function countOf(distribution: FieldFacet | null, value: string): number {
  return distribution?.values.find((item) => item.value === value)?.count ?? 0;
}

// 这一篇是不是作废了：生命周期字段的值在 dropped 列表里才算；没值的和类型没声明 dropped 的都不算。
// 引擎把行上的结果也送来了（TraceRow.dropped）；这个函数给根行、格子着色用。
export function isDropped(lifecycle: string, type: TypeDef | null): boolean {
  const field = lifecycleFieldOf(type);
  return lifecycle !== '' && (field?.dropped?.includes(lifecycle) ?? false);
}

// 这一篇带着的生命周期值：整篇的字段里生命周期字段的取值。展开出来的行由引擎送，根行手里只有字段。
export function lifecycleOfFields(type: TypeDef | null, fields: Record<string, unknown>): string {
  const field = lifecycleFieldOf(type);
  const value = field === undefined ? undefined : fields[field.name];
  return typeof value === 'string' ? value : '';
}

// 这一组里作废的篇数。作废的文档照实列在组里，组头提醒一声；类型没有声明 dropped、或者接口没给分布时是 0。
// 这一个是统计，引擎只给分布，篇数在这里数。
export function droppedOf(target: TypeDef | null, group: TraceGroup): number {
  const field = lifecycleFieldOf(target);
  if (field === undefined || field.dropped === undefined) return 0;
  const counts = group.lifecycleDistribution;
  if (counts === null || counts === undefined || counts.field !== field.name) return 0;
  return counts.values
    .filter((item) => field.dropped?.includes(item.value) === true)
    .reduce((sum, item) => sum + item.count, 0);
}

// 进展：引擎按列的文档的类型里每个写了 done 的枚举字段各给一份，按字段的顺序。done 是取值算做完的篇数，
// total 是不作废的篇数。空的组、列的文档来自好几个类型时是空的。
export function progressOf(group: TraceGroup): { field: string; done: number; total: number }[] {
  return group.progress;
}

// 未覆盖：trace: derive 的下游一个不作废的持有方都没有，比如一条任务都没挂的需求。引擎只在 derive 的下游
// 字段组上判，别的组上是 false。作废的持有方照实列在组里，但不替谁补上覆盖。
export function isUncovered(group: TraceGroup): boolean {
  return group.uncovered;
}

// 无来源：trace: derive 的上游是空的——这一篇没有写它的来处。字段里写了编号但都找不到的是断链，
// 文档问题，引擎不算在这里。
export function isUnsourced(group: TraceGroup): boolean {
  return group.unsourced;
}

// 阻塞：trace: depends 的上游里没到 done 的篇数，0 是都不阻塞。不是这种关系、或者列的类型的生命周期字段
// 没写 done 时引擎不给这一项，是 undefined：不判。作废的依赖不算没做完。
export function blockedOf(group: TraceGroup): number | undefined {
  return group.blocked;
}

// 还没做完：trace: affects 的下游里没到 done 的篇数，比如指向这一篇的问题报告还有没关闭的。和阻塞对称，
// 只是看另一头。同上，不判时是 undefined。
export function pendingOf(group: TraceGroup): number | undefined {
  return group.pending;
}

// 重合：字段声明了 independent 时，引擎数好挂在组上的篇数（评审人也是作者的）。没有声明就不判，接口上也没有
// 这一项。它取决于两篇文档此刻的值，所以不写进文件，也不挂成文档的问题，只在这里提醒。
export function overlapOf(group: TraceGroup): number | undefined {
  return group.overlap;
}

// 依赖成环：这一篇在环上时引擎挂在组上的那个环，只在 trace: depends 的上游。别的组、不在环上是 undefined。
// 作废的文档不在环上：引擎建图时就把它们摘掉了。
export function cycleOf(group: TraceGroup): TraceCycle | undefined {
  return group.cycle;
}

// 按条件取的一组里，带 judgment 字段的类型的文档的判断求值：满足、不满足、判不了的篇数。只数不作废的。
export interface Judged {
  met: number;
  unmet: number;
  unjudged: number;
}

// 一篇的判断求值的三种结果。
export type Verdict = 'met' | 'unmet' | 'unjudged';

// 这一组带不带判断的求值：只有按条件取的字段组才有（下游，以及只读了对面那一头的相关）。上游的组、子项、
// 持有方的类型里没有 judgment 字段，都是 undefined：读不到就是不下判断。
export function judgedOf(group: TraceGroup): Judged | undefined {
  return group.kind === 'field' && group.ids === null ? group.judged : undefined;
}

// 一行、一组的判断求值。这一行的类型里没有（或有多个）judgment 字段时引擎不带 judgment，是 undefined；带了就是三种结果之一。
// 追溯里的行和列表里的行都带着同样的一项。
export function verdictOf(row: { judgment?: JudgmentResult }): Verdict | undefined {
  if (row.judgment === undefined) return undefined;
  if (row.judgment.met === true) return 'met';
  if (row.judgment.met === false) return 'unmet';
  return 'unjudged';
}

// 一篇的到了没到，整理成说得出口的几个数：到了；或者没到，是因为一条准则都没有、几条不满足、几条判不了。
// 判不了的不算不满足：没到的时候两类分开说。没有这一项（这一篇不是准则指着的目标、或者它作废了）时是 undefined。
export interface Arrival {
  reached: boolean;
  none: boolean;       // 一条准则都没有
  unmet: number;       // 不满足的准则
  unjudged: number;    // 判不了的准则
}

export function arrivalOf(result: ReachedResult | undefined): Arrival | undefined {
  if (result === undefined) return undefined;
  return {
    reached: result.reached,
    none: !result.reached && result.total === 0,
    unmet: result.reached ? 0 : result.total - result.met - result.unjudged,
    unjudged: result.reached ? 0 : result.unjudged,
  };
}

// 类型里有且只有一个 judgment 字段时就是它；多个时不下判断，同引擎。
// 控件、表格的文字和矩阵靠它认字段，不看类型名和字段名。
export function judgmentFieldOf(type: TypeDef | null | undefined): FieldDef | undefined {
  const found = type?.fields.filter((field) => field.type === 'judgment');
  return found?.length === 1 ? found[0] : undefined;
}

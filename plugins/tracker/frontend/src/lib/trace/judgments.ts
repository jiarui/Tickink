// 追溯里的东西分三类，这里只管从语义结果上认出来，不按类型声明自己推规则：
// - 统计：生命周期字段的分布。作废的文档也在分布里，只是不进进展的分母。
// - 判断：进展（每个写了 done 的枚举字段各一份）、连没连上（未覆盖、无来源）、做完没有（阻塞、还没做完）、
//   两头的值（重合）、关系的形状（依赖成环），还有判断的求值（满足、不满足、判不了）和由它得出的到了没到。
//   这些都是 lib/semantics 在本轮的投影上算好、挂在组的结论（GroupSemantics）上的，这里只是取出来；
//   “这一篇自己作废了就不提”是组头的事。结论没到（undefined）就是不下判断。
// 判断只看库此刻的内容，不看时钟也不看历史，所以读时现算、不写进文件、也不挂成文档的问题。
// 看得见不需要声明，下判断需要：只沿类型文件里声明过的关系和取值算。纯逻辑，不认识 Svelte 和消息表。
import type { FieldFacet, ReachedResult, TraceGroup, TypeDef } from '../api/types';
import { droppedValuesOf, judgmentFieldOf, lifecycleFieldOf } from '../semantics/declare';
import { type GroupSemantics, type Judged, type SemanticCycle, type Verdict, verdictOf } from '../semantics/evaluate';

// 类型上的声明读取：生命周期字段、判断字段，都只认启用了 trace/v1 的类型。界面各处从这里拿，不直接读 extensions。
export { judgmentFieldOf, lifecycleFieldOf, verdictOf };
export type { Judged, Verdict };

// 分布里某个取值的篇数。
export function countOf(distribution: FieldFacet | null | undefined, value: string): number {
  return distribution?.values.find((item) => item.value === value)?.count ?? 0;
}

// 这一篇是不是作废了：生命周期字段的值在 dropped 列表里才算；没值的和类型没声明 dropped 的都不算。
// 给根行、格子着色用：手里的只有整篇的字段，行上的徽章由 rowBadges 给。
export function isDropped(lifecycle: string, type: TypeDef | null | undefined): boolean {
  const field = lifecycleFieldOf(type);
  return lifecycle !== '' && (field !== undefined && droppedValuesOf(type, field)?.includes(lifecycle) === true);
}

// 这一篇带着的生命周期值：整篇的字段里生命周期字段的取值。展开出来的行由徽章给，根行手里只有字段。
export function lifecycleOfFields(type: TypeDef | null | undefined, fields: Record<string, unknown>): string {
  const field = lifecycleFieldOf(type);
  const value = field === undefined ? undefined : fields[field.name];
  return typeof value === 'string' ? value : '';
}

// 这一组里作废的篇数。作废的文档照实列在组里，组头提醒一声；类型没有声明 dropped、或者结论还没到时是 0。
// 这一个是统计，语义层只给分布，篇数在这里数。
export function droppedOf(target: TypeDef | null | undefined, semantics: GroupSemantics | undefined): number {
  const field = lifecycleFieldOf(target);
  if (field === undefined) return 0;
  const dropped = droppedValuesOf(target, field);
  if (dropped === undefined) return 0;
  const counts = semantics?.lifecycleDistribution;
  if (counts === null || counts === undefined || counts.field !== field.name) return 0;
  return counts.values.filter((item) => dropped.includes(item.value)).reduce((sum, item) => sum + item.count, 0);
}

// 进展：列的文档的类型里每个写了 done 的枚举字段各一份，按字段的顺序。done 是取值算做完的篇数，
// total 是不作废的篇数。空的组、列的文档来自好几个类型、结论还没到时是空的。
export function progressOf(semantics: GroupSemantics | undefined): { field: string; done: number; total: number }[] {
  return semantics?.progress ?? [];
}

// 未覆盖：trace: derive 的下游一个不作废的持有方都没有，比如一条任务都没挂的需求。只在 derive 的下游字段组上判。
// 作废的持有方照实列在组里，但不替谁补上覆盖。
export function isUncovered(semantics: GroupSemantics | undefined): boolean {
  return semantics?.uncovered === true;
}

// 无来源：trace: derive 的上游是空的——这一篇没有写它的来处。字段里写了编号但都找不到的是断链，文档问题，不算。
export function isUnsourced(semantics: GroupSemantics | undefined): boolean {
  return semantics?.unsourced === true;
}

// 阻塞：trace: depends 的上游里没到 done 的篇数，0 是都不阻塞。不是这种关系、或者列的类型的生命周期字段
// 没写 done 时语义层不给这一项，是 undefined：不判。作废的依赖不算没做完。
export function blockedOf(semantics: GroupSemantics | undefined): number | undefined {
  return semantics?.blocked;
}

// 还没做完：trace: affects 的下游里没到 done 的篇数，比如指向这一篇的问题报告还有没关闭的。和阻塞对称，
// 只是看另一头。同上，不判时是 undefined。
export function pendingOf(semantics: GroupSemantics | undefined): number | undefined {
  return semantics?.pending;
}

// 重合：字段声明了 independent 时，语义层数好挂在组上的篇数（评审人也是作者的）。没有声明就不判。
// 它取决于两篇文档此刻的值，所以不写进文件，也不挂成文档的问题，只在这里提醒。
export function overlapOf(semantics: GroupSemantics | undefined): number | undefined {
  return semantics?.overlap;
}

// 依赖成环：这一篇在环上时语义层挂在组上的那个环，只在 trace: depends 的上游。别的组、不在环上是 undefined。
// 作废的文档不在环上：建图时就把它们摘掉了。
export function cycleOf(semantics: GroupSemantics | undefined): SemanticCycle | undefined {
  return semantics?.cycle;
}

// 这一组带不带判断的求值：只有按条件取的字段组才有（下游，以及只读了对面那一头的相关）。上游的组、子项、
// 持有方的类型里没有判断字段，都是 undefined：读不到就是不下判断。
export function judgedOf(group: TraceGroup, semantics: GroupSemantics | undefined): Judged | undefined {
  return group.kind === 'field' && group.ids === null ? semantics?.judged : undefined;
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

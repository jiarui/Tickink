// 追溯里的判断：进展、未覆盖、阻塞、还没做完、成环。都是显示时按接口给的分布和类型里的声明算的，不写进文件。
// 看得见不需要声明，下判断需要：只沿类型文件里声明过的关系和取值算。纯逻辑，不认识 Svelte 和消息表。
import type { FieldDef, FieldFacet, TraceCycle, TraceGroup, TypeDef } from '../api/types';

// 分布看哪个字段：类型里第一个枚举字段，比如任务的状态。没有就不画分布。
export function distributionOf(type: TypeDef | null): FieldDef | undefined {
  return type?.fields.find((field) => field.type === 'enum');
}

// 分布里某个取值的篇数。
export function countOf(distribution: FieldFacet | null, value: string): number {
  return distribution?.values.find((item) => item.value === value)?.count ?? 0;
}

// 进展：做完的篇数和总篇数，按整组算。只在第一个枚举字段声明了 done 时才有：取值是用户定义的，哪些算做完
// 只有人知道；没声明就只给各取值的分布，不算比例。
export function progressOf(target: TypeDef | null, group: TraceGroup): { done: number; total: number } | undefined {
  const field = distributionOf(target);
  const done = field?.done;
  if (field === undefined || done === undefined) return undefined;
  const counts = group.distribution;
  // 接口只给第一个枚举字段的分布；类型换过、对不上时不猜。
  if (counts === null || counts.field !== field.name) return undefined;
  const finished = counts.values
    .filter((item) => done.includes(item.value))
    .reduce((sum, item) => sum + item.count, 0);
  return { done: finished, total: group.total };
}

// 未覆盖：trace: derive 的下游是空的，比如一条任务都没有的需求。关系没有声明成 derive 时，空的下游只是空的。
export function isUncovered(group: TraceGroup, field: FieldDef | null): boolean {
  return group.side === 'downstream' && group.kind === 'field' && field?.trace === 'derive' && group.total === 0;
}

// 阻塞：trace: depends 的上游里有没到 done 的，比如依赖里有一篇还在做。返回还没做完的篇数，0 是都不阻塞；
// 不是这种关系、或者目标的第一个枚举字段没有声明 done 时是 undefined，这时不判。
export function blockedOf(group: TraceGroup, field: FieldDef | null, target: TypeDef | null): number | undefined {
  if (group.side !== 'upstream' || field?.trace !== 'depends') return undefined;
  const progress = progressOf(target, group);
  return progress === undefined ? undefined : progress.total - progress.done;
}

// 还没做完：trace: affects 的下游里有没到 done 的，比如指向这一篇的问题报告还有没关闭的。和阻塞对称，只是看
// 另一头。返回还没做完的篇数，0 是都做完了；不是这种关系、或者列的类型第一个枚举字段没有声明 done 时是 undefined。
export function pendingOf(group: TraceGroup, field: FieldDef | null, target: TypeDef | null): number | undefined {
  if (group.side !== 'downstream' || group.kind !== 'field' || field?.trace !== 'affects') return undefined;
  const progress = progressOf(target, group);
  return progress === undefined ? undefined : progress.total - progress.done;
}

// 重合：字段声明了 independent 时，引擎数好挂在组上的篇数（评审人也是作者的）。没有声明就不判，接口上也没有
// 这一项。它取决于两篇文档此刻的值，所以不写进文件，也不挂成文档的问题，只在这里提醒。
export function overlapOf(group: TraceGroup, field: FieldDef | null): number | undefined {
  return field?.independent === undefined ? undefined : group.overlap;
}

// 依赖成环：trace: depends 的上游里，这一篇在环上。环由引擎找出来挂在组上，这里只是取出来；别的组、不在环上时是 undefined。
export function cycleOf(group: TraceGroup, field: FieldDef | null): TraceCycle | undefined {
  return group.side === 'upstream' && field?.trace === 'depends' ? group.cycle : undefined;
}

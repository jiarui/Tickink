// 追溯里的东西分三类，这里的函数只管前两类，断链是文档问题、在别处报：
// - 统计：分布和进展。读类型声明和接口给的分布就行，作废的文档也在分布里，只是不进进展的分母。
// - 判断：连没连上（未覆盖、无来源）、做完没有（阻塞、还没做完）、两头的值（重合）、关系的形状（依赖成环），
//   还有条件的求值（满足、不满足、判不了）。前几样这里按接口给的分布和声明算；求值是引擎算好挂在组和行上的，这里只是认出来、取出来。
// 判断只看库此刻的内容，不看时钟也不看历史，所以读时现算、不写进文件、也不挂成文档的问题。
// 看得见不需要声明，下判断需要：只沿类型文件里声明过的关系和取值算。纯逻辑，不认识 Svelte 和消息表。
import type { FieldDef, FieldFacet, TraceCycle, TraceGroup, TraceRow, TypeDef } from '../api/types';

// 分布看哪个字段：类型里第一个枚举字段，比如任务的状态。作废、做完、没做完也都看它。没有就不画分布。
export function distributionOf(type: TypeDef | null): FieldDef | undefined {
  return type?.fields.find((field) => field.type === 'enum');
}

// 分布里某个取值的篇数。
export function countOf(distribution: FieldFacet | null, value: string): number {
  return distribution?.values.find((item) => item.value === value)?.count ?? 0;
}

// 这一篇是不是作废了。作废和行上的状态看同一个字段（类型里第一个枚举字段），值在 dropped 列表里才算；
// 没值的和类型没声明的都不算。引擎在追溯里用同一条，界面上给格子着色、从进展的分母里摘出去用它。
export function isDropped(state: string, type: TypeDef | null): boolean {
  const field = distributionOf(type);
  return state !== '' && (field?.dropped?.includes(state) ?? false);
}

// 这一篇带着的状态值：整篇的字段里第一个枚举字段的取值。展开出来的行由引擎送，根行（面板、追溯视图的
// 根和列表的一页）手里只有整篇的字段，在这里算。
export function stateOfFields(type: TypeDef | null, fields: Record<string, unknown>): string {
  const field = distributionOf(type);
  const value = field === undefined ? undefined : fields[field.name];
  return typeof value === 'string' ? value : '';
}

// 进展：做完的篇数和总篇数，按整组算。只在第一个枚举字段声明了 done 时才有：取值是用户定义的，哪些算做完
// 只有人知道；没声明就只给各取值的分布，不算比例。作废的文档不参与判断，分母是没作废的那些（引擎算好挂在
// 组上的 active；旧接口没有就当作全作数），做完的数照分布数：声明时两边都列了同一个取值的整份作废声明被当作
// 没写，所以做完的和作废的碰不到一起。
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
  return { done: finished, total: group.active ?? group.total };
}

// 这一组里作废的篇数。作废的文档照实列在组里，组头提醒一声；类型没有声明 dropped、或者接口没给分布时是 0。
export function droppedOf(target: TypeDef | null, group: TraceGroup): number {
  const field = distributionOf(target);
  if (field === undefined || field.dropped === undefined) return 0;
  const counts = group.distribution;
  if (counts === null || counts.field !== field.name) return 0;
  return counts.values
    .filter((item) => field.dropped?.includes(item.value) === true)
    .reduce((sum, item) => sum + item.count, 0);
}

// 未覆盖：trace: derive 的下游是空的，比如一条任务都没有的需求。指向它的全是指向它的作废文档时也算：
// 作废的不作数。关系没有声明成 derive 时，空的下游只是空的。
export function isUncovered(group: TraceGroup, field: FieldDef | null): boolean {
  return (
    group.side === 'downstream' && group.kind === 'field' && field?.trace === 'derive' && (group.active ?? group.total) === 0
  );
}

// 无来源：trace: derive 的上游是空的——这一篇没有写它的来处。字段里写了编号但都找不到的是断链，
// 文档问题，不是这个判断。
export function isUnsourced(group: TraceGroup, field: FieldDef | null): boolean {
  return (
    group.side === 'upstream' &&
    group.kind === 'field' &&
    field?.trace === 'derive' &&
    group.ids !== null &&
    group.ids.length === 0 &&
    group.missing.length === 0
  );
}

// 阻塞：trace: depends 的上游里有没到 done 的，比如依赖里有一篇还在做。返回还没做完的篇数，0 是都不阻塞；
// 不是这种关系、或者目标的第一个枚举字段没有声明 done 时是 undefined，这时不判。作废的依赖不算没做完。
export function blockedOf(group: TraceGroup, field: FieldDef | null, target: TypeDef | null): number | undefined {
  if (group.side !== 'upstream' || field?.trace !== 'depends') return undefined;
  const progress = progressOf(target, group);
  return progress === undefined ? undefined : progress.total - progress.done;
}

// 还没做完：trace: affects 的下游里有没到 done 的，比如指向这一篇的问题报告还有没关闭的。和阻塞对称，只是看
// 另一头。返回还没做完的篇数，0 是都做完了；不是这种关系、或者列的类型第一个枚举字段没有声明 done 时是
// undefined。作废的不算：它不参与判断。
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

// 依赖成环：trace: depends 的上游里，这一篇在环上。环由引擎找出来挂在组上，这里只是取出来；别的组、不在环上时
// 是 undefined。作废的文档不在环上：引擎建图时就把它们摘掉了。
export function cycleOf(group: TraceGroup, field: FieldDef | null): TraceCycle | undefined {
  return group.side === 'upstream' && field?.trace === 'depends' ? group.cycle : undefined;
}

// 按条件取的一组里，带 condition 字段的类型的文档的条件求值：满足、不满足、判不了的篇数。只数不作废的。
export interface Judged {
  met: number;
  unmet: number;
  unjudged: number;
}

// 一篇的条件求值的三种结果。
export type Verdict = 'met' | 'unmet' | 'unjudged';

// 这一组带不带条件的求值：只有按条件取的字段组才有（下游，以及只读了对面那一头的相关）。上游的组、子项、
// 持有方的类型里没有 condition 字段、旧引擎，都是 undefined：读不到就是不下判断。
export function judgedOf(group: TraceGroup): Judged | undefined {
  return group.kind === 'field' && group.ids === null ? group.judged : undefined;
}

// 一行的条件求值。这一行的类型里没有 condition 字段时引擎不带 met，是 undefined；带了就是三种结果之一。
export function verdictOf(row: TraceRow): Verdict | undefined {
  if (row.met === undefined) return undefined;
  if (row.met === true) return 'met';
  if (row.met === false) return 'unmet';
  return 'unjudged';
}

// 类型里第一个 type 是 condition 的字段。一个类型写了两个时只有第一个参与判断，同引擎。
// 控件、表格的文字和矩阵靠它认字段，不看类型名和字段名。
export function conditionFieldOf(type: TypeDef | null | undefined): FieldDef | undefined {
  return type?.fields.find((field) => field.type === 'condition');
}

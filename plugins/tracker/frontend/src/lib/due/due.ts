// 截止日期的逾期和临期：对着浏览器本地的当天日期、按类型声明算出来的界面提醒。纯逻辑，不认识 Svelte、DOM 和接口。
// 这是提醒，不是判断：判断只看库此刻的内容，不看时钟；逾期看的是时钟，所以只在读的时候现算，不写进文件，
// 不挂成文档的问题，也不进语义层。
// 哪个日期字段是截止由类型文件说了算（字段上写 deadline: true）：date 字段还有构建日期、评审日期、开始日期这些，
// 按类型推不出来，对所有 date 字段都标会把它们标成“逾期三百天”。

import type { FieldDef, FieldValue, TypeDef } from '../api/types';
import { droppedValuesOf, doneValuesOf, lifecycleFieldOf } from '../semantics/declare';
import { diffDays } from './calendar';
import { soonDays } from './relative';

// 字段上声明了 deadline: true，而且它确实是 date 字段。写在别的种类的字段上、或者值不是 true，当没写。
export function isDeadline(field: Pick<FieldDef, 'type' | 'extensions'>): boolean {
  return field.type === 'date' && field.extensions?.deadline === true;
}

// 类型里声明成截止的日期字段，按声明顺序。
export function deadlineFieldsOf(type: TypeDef | null | undefined): FieldDef[] {
  return (type?.fields ?? []).filter(isDeadline);
}

// 这一篇不用再提醒了没有：生命周期字段取在算做完的取值上，或者算作废的取值上。提醒是为了促成一个动作，做完、
// 作废之后没有动作可促，标着只是噪音，已完成的看板栏里会挂满红的。
// 类型没启用语义、推不出生命周期字段时一律还要提醒：不从字段的形状上猜哪一个算做完。
export function isSettled(type: TypeDef | null | undefined, fields: Record<string, FieldValue>): boolean {
  const lifecycle = lifecycleFieldOf(type);
  if (lifecycle === undefined) return false;
  const value = fields[lifecycle.name];
  if (typeof value !== 'string') return false;
  return (
    (doneValuesOf(type, lifecycle) ?? []).includes(value) || (droppedValuesOf(type, lifecycle) ?? []).includes(value)
  );
}

export type DueKind = 'overdue' | 'today' | 'soon';

export interface DueStatus {
  kind: DueKind;
  // 逾期：晚了几天；临期：还有几天。今天到期是 0。
  days: number;
}

// 一个日期离今天多近。只报值得注意的窗口：逾期多久都报，今天，7 天内；更远的只显示日期本身，每一行都有一枚
// 徽章就等于没有徽章。窗口和筛选条的“7 天内”是同一个数。
export function dueStatus(value: FieldValue | undefined, today: string): DueStatus | null {
  if (typeof value !== 'string') return null;
  const days = diffDays(today, value);
  if (days === null) return null;
  if (days < 0) return { kind: 'overdue', days: -days };
  if (days === 0) return { kind: 'today', days: 0 };
  if (days < soonDays) return { kind: 'soon', days };
  return null;
}

export interface DueBadge {
  field: string;
  status: DueStatus;
}

// 一篇文档要画的全部徽章：每个截止字段各看一眼。做完、作废的一篇一枚也不给。
export function dueBadgesOf(
  type: TypeDef | null | undefined,
  fields: Record<string, FieldValue>,
  today: string,
): DueBadge[] {
  if (isSettled(type, fields)) return [];
  const out: DueBadge[] = [];
  for (const field of deadlineFieldsOf(type)) {
    const status = dueStatus(fields[field.name], today);
    if (status !== null) out.push({ field: field.name, status });
  }
  return out;
}

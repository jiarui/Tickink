// 地址栏里的相对日期条件：逾期、今天、7 天内、本月。写在地址栏里的是关键字，发请求时才按打开那天的日期展开成区间，
// 所以链接放上几天打开还是同一个意思；写绝对日期的话，“逾期”的链接明天打开就漏掉今天新逾期的那些。
// 纯逻辑，不认识 Svelte 和接口：展开出来的区间是普通的 from./to. 条件，引擎照常处理。

import { addDays, endOfMonth, startOfMonth } from './calendar';

export type RelativeKind = 'overdue' | 'today' | 'week' | 'month';

export const relativeKinds: readonly RelativeKind[] = ['overdue', 'today', 'week', 'month'];

export interface RelativeCondition {
  kind: RelativeKind;
  field: string;
}

// 一个关键字对应的闭区间；from、to 空着的那头不设。
export interface DayRange {
  from: string;
  to: string;
}

// “7 天内”含今天：今天到 6 天之后。徽章的临期窗口也是这个数，两处报的是同一批文档。
export const soonDays = 7;

export function relativeRange(kind: RelativeKind, today: string): DayRange | null {
  switch (kind) {
    case 'overdue': {
      const to = addDays(today, -1);
      return to === null ? null : { from: '', to };
    }
    case 'today':
      return { from: today, to: today };
    case 'week': {
      const to = addDays(today, soonDays - 1);
      return to === null ? null : { from: today, to };
    }
    case 'month': {
      const from = startOfMonth(today);
      const to = endOfMonth(today);
      return from === null || to === null ? null : { from, to };
    }
  }
}

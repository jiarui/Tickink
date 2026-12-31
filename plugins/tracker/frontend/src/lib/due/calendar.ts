// 日期字段写的 YYYY-MM-DD 之间的算术：差几天、加几天、月初月末。纯逻辑，不认识 Svelte、DOM 和接口。
// 日期字段只表示日期，不涉及时区，所以一律按年月日三个数算，不经本地时间：夏令时切换的日子只有 23 或 25 小时，
// 按毫秒除以一天会差出一天来。

interface CalendarDay {
  year: number;
  month: number;
  day: number;
}

const pattern = /^(\d{4})-(\d{2})-(\d{2})$/;

// 拆开一个 YYYY-MM-DD；不是这个形状时是 null。年和日不查范围，超出的按日历滚过去（2 月 30 日落到 3 月）。
function parseDay(text: string): CalendarDay | null {
  const match = pattern.exec(text);
  if (match === null) return null;
  return { year: Number(match[1]), month: Number(match[2]), day: Number(match[3]) };
}

function formatDay(day: CalendarDay): string {
  const pad = (value: number) => String(value).padStart(2, '0');
  return `${day.year}-${pad(day.month)}-${pad(day.day)}`;
}

// 用 UTC 的年月日构造，不经本地时区。构造函数把 0 到 99 年当成 1900 起，所以先建纪元再设年份。
function utcDate(year: number, month: number, day: number): Date {
  const date = new Date(0);
  date.setUTCFullYear(year, month - 1, day);
  date.setUTCHours(0, 0, 0, 0);
  return date;
}

// b 比 a 晚几天：同一天是 0，早是负数。有一个不是日期时是 null。
export function diffDays(a: string, b: string): number | null {
  const from = parseDay(a);
  const to = parseDay(b);
  if (from === null || to === null) return null;
  return Math.round((utcDate(to.year, to.month, to.day).getTime() - utcDate(from.year, from.month, from.day).getTime()) / 86_400_000);
}

// 加上几天（负数是往前），结果仍是 YYYY-MM-DD；跨月、跨年都按日历走。
export function addDays(text: string, count: number): string | null {
  const day = parseDay(text);
  if (day === null) return null;
  const date = utcDate(day.year, day.month, day.day + count);
  return formatDay({ year: date.getUTCFullYear(), month: date.getUTCMonth() + 1, day: date.getUTCDate() });
}

export function startOfMonth(text: string): string | null {
  const day = parseDay(text);
  return day === null ? null : formatDay({ year: day.year, month: day.month, day: 1 });
}

export function endOfMonth(text: string): string | null {
  const day = parseDay(text);
  if (day === null) return null;
  // 下个月的第 0 天就是这个月的最后一天。
  const date = utcDate(day.year, day.month + 1, 0);
  return formatDay({ year: date.getUTCFullYear(), month: date.getUTCMonth() + 1, day: date.getUTCDate() });
}

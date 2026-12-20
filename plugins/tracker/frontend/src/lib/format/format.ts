// 日期和数字的显示。排序由引擎执行，这里不涉及 Intl.Collator。

export function formatDate(value: string, lang: string): string {
  const match = /^(\d{4})-(\d{2})-(\d{2})/.exec(value);
  if (!match) return value;
  const date = new Date(Number(match[1]), Number(match[2]) - 1, Number(match[3]));
  return new Intl.DateTimeFormat(lang, { dateStyle: 'medium' }).format(date);
}

// 引擎写的是 UTC（带 Z），按本地时区显示。
export function formatDateTime(value: string, lang: string): string {
  const date = new Date(value);
  if (Number.isNaN(date.getTime())) return value;
  return new Intl.DateTimeFormat(lang, { dateStyle: 'medium', timeStyle: 'short' }).format(date);
}

export function formatNumber(value: number, lang: string): string {
  return new Intl.NumberFormat(lang).format(value);
}

export function formatCount(value: number, lang: string): string {
  return new Intl.NumberFormat(lang).format(value);
}

// 一串并列的名字，只隔开不连接：中文用顿号，英文用逗号。
export function formatList(items: string[], lang: string): string {
  return new Intl.ListFormat(lang, { style: 'narrow' }).format(items);
}

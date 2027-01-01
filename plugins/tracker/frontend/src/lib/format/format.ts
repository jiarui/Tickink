// 日期和数字的显示。排序由引擎执行，这里不涉及 Intl.Collator。

// Intl 的格式器建一次要几十微秒（ListFormat 更慢），而列表一页几十行、每行几个数字和日期，渲染时现建的话
// 时间全花在建格式器上。按语言和样式各留一个：键只有几种语言乘几种样式，不清也占不了多少。
const formatters = new Map<string, object>();

export function cachedFormatter<T extends object>(key: string, build: () => T): T {
  let made = formatters.get(key) as T | undefined;
  if (made === undefined) {
    made = build();
    formatters.set(key, made);
  }
  return made;
}

export function formatDate(value: string, lang: string): string {
  const match = /^(\d{4})-(\d{2})-(\d{2})/.exec(value);
  if (!match) return value;
  const date = new Date(Number(match[1]), Number(match[2]) - 1, Number(match[3]));
  return cachedFormatter(`date:${lang}`, () => new Intl.DateTimeFormat(lang, { dateStyle: 'medium' })).format(date);
}

// 引擎写的是 UTC（带 Z），按本地时区显示。
export function formatDateTime(value: string, lang: string): string {
  const date = new Date(value);
  if (Number.isNaN(date.getTime())) return value;
  return cachedFormatter(`datetime:${lang}`, () => new Intl.DateTimeFormat(lang, { dateStyle: 'medium', timeStyle: 'short' }))
    .format(date);
}

export function formatNumber(value: number, lang: string): string {
  return cachedFormatter(`number:${lang}`, () => new Intl.NumberFormat(lang)).format(value);
}

export function formatCount(value: number, lang: string): string {
  return formatNumber(value, lang);
}

// 一串并列的名字，只隔开不连接：中文用顿号，英文用逗号。
export function formatList(items: string[], lang: string): string {
  return cachedFormatter(`list:${lang}`, () => new Intl.ListFormat(lang, { style: 'narrow' })).format(items);
}

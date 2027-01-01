import { cachedFormatter, formatNumber } from '../format/format';

// 计数句子的单复数：形式按 Intl.PluralRules 选，数字用 Intl.NumberFormat 排。
// 模板里的 # 会被替换成排好的数字。格式器按语言留着复用，见 format.ts。
export function counted(n: number, lang: string, one: string, other: string): string {
  const template = cachedFormatter(`plural:${lang}`, () => new Intl.PluralRules(lang)).select(n) === 'one' ? one : other;
  return template.replace('#', formatNumber(n, lang));
}

// 计数句子的单复数（设计文档 12.1）：形式按 Intl.PluralRules 选，数字用 Intl.NumberFormat 排。
// 模板里的 # 会被替换成排好的数字。
export function counted(n: number, lang: string, one: string, other: string): string {
  const template = new Intl.PluralRules(lang).select(n) === 'one' ? one : other;
  return template.replace('#', new Intl.NumberFormat(lang).format(n));
}

// 本地化文本：字符串，或“语言 → 文本”的表。回退顺序：当前语言、英文、标识符。
// 和库里的 LocalizedText::resolve 一致（设计文档 5.1）。
export function localized(text: unknown, lang: string): string | undefined {
  if (typeof text === 'string') return text;
  if (typeof text === 'object' && text !== null && !Array.isArray(text)) {
    const record = text as Record<string, unknown>;
    const exact = record[lang];
    if (typeof exact === 'string') return exact;
    const english = record.en;
    if (typeof english === 'string') return english;
  }
  return undefined;
}

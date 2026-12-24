// 子项：放在和文档同名的文件夹里的文档。层级在文件里，界面只把它读出来，不加 parent 字段。
// 纯逻辑，不认识 Svelte 和消息表。追溯面板里的“上级”和“子项”两组在 lib/trace/relations.ts。
import type { DocSummary } from '../api/types';

// 能不能有子项由引擎给：没有可用编号的文档给不了子项的文件夹名。
export function canHaveChildren(doc: Pick<DocSummary, 'canHaveChildren'>): boolean {
  return doc.canHaveChildren;
}

// 这一篇的上级：所在文件夹以某一篇的编号命名时，引擎把那一串编号放在 parentNumber 里。
export function parentOf(doc: Pick<DocSummary, 'parentNumber'>): string | null {
  return doc.parentNumber === '' ? null : doc.parentNumber;
}

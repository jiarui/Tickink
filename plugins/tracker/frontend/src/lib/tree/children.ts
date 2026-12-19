// 子项：放在和文档同名的文件夹里的文档。层级在文件里，界面只把它读出来，不加 parent 字段。
// 纯逻辑，不认识 Svelte 和消息表。追溯面板里的“上级”和“子项”两组在 lib/trace/relations.ts。
import type { DocSummary } from '../api/types';
import { folderName, isNumberedFolder, type Numbering } from './tree';

// 只有带编号的文档才有子项：子项的文件夹拿上级的编号命名，路径型 id 的文档给不了。
export function canHaveChildren(doc: Pick<DocSummary, 'id'>): boolean {
  return !doc.id.startsWith('~');
}

// 这一篇的上级：它所在的文件夹以那一篇的编号命名，就是树里“新建子项”建出来的样子。
// 在集合根上，或者在普通的分组文件夹里，就没有。
export function parentOf(doc: Pick<DocSummary, 'folder'>, numbering: Numbering): string | null {
  if (doc.folder === '') return null;
  const name = folderName(doc.folder);
  return isNumberedFolder(name, numbering) ? name : null;
}

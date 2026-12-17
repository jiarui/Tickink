// 子项：放在和文档同名的文件夹里的文档。层级在文件里，界面只把它读出来，不加 parent 字段。
// 纯逻辑，不认识 Svelte 和消息表。
import type { DocSummary, TypeDef } from '../api/types';
import type { CreateTarget } from '../refs/referrers';
import { buildQuery, type ListState } from '../state/listState';
import { childFolderOf, folderName, isNumberedFolder, type Numbering } from './tree';

// 面板一页最多列这么多篇，多出来的给“还有 N 篇 · 在表格中查看”。
export const childrenPageSize = 50;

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

// 子项面板查的那一页：同一个集合里、放在这篇同名文件夹里的文档，按编号排。
// 只含这一层，再往下的是子项的子项，在树里看。
export function childrenState(doc: Pick<DocSummary, 'id' | 'folder' | 'collection'>): ListState {
  return {
    collection: doc.collection,
    q: '',
    tags: [],
    conditions: [],
    folder: childFolderOf(doc),
    sort: [{ field: 'id', descending: false }],
    page: 1,
  };
}

export function childrenParams(doc: Pick<DocSummary, 'id' | 'folder' | 'collection'>): URLSearchParams {
  const params = buildQuery(childrenState(doc));
  params.set('pageSize', String(childrenPageSize));
  return params;
}

// 面板里的“新建”：开一篇放进这篇同名文件夹的草稿，保存才建文件；文件夹还不存在也到那时才建。
export function childCreateTarget(
  doc: Pick<DocSummary, 'id' | 'folder' | 'collection'>,
  type: TypeDef,
): CreateTarget {
  return { type, collection: doc.collection, folder: childFolderOf(doc), initial: {}, mkdir: true };
}

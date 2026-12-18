// 树形视图的纯逻辑。一篇文档的子项放在和它同名的文件夹里，树就是把目录树画出来，
// 再把和文档同名的文件夹折叠进那一篇的行。这里不认识 Svelte 和消息表。
import type { Collection, DocSummary, FolderInfo } from '../api/types';

// 文件夹的名字：路径的最后一段。
export function folderName(path: string): string {
  const slash = path.lastIndexOf('/');
  return slash === -1 ? path : path.slice(slash + 1);
}

// 一篇文档的子项所在的文件夹：和它同名的文件夹，放在它自己的旁边。
export function childFolderOf(doc: Pick<DocSummary, 'id' | 'folder'>): string {
  return doc.folder === '' ? doc.id : doc.folder + '/' + doc.id;
}

// 一个文件夹连同它的子文件夹里一共有多少篇文档。
export function subtreeDocCount(folder: FolderInfo): number {
  let total = folder.docCount;
  for (const child of folder.children) total += subtreeDocCount(child);
  return total;
}

// 在文件夹树里按路径找一个文件夹。集合根是空串，不在树里，返回 undefined。
export function findFolder(folders: FolderInfo[], path: string): FolderInfo | undefined {
  if (path === '') return undefined;
  let at = path.indexOf('/');
  const name = at === -1 ? path : path.slice(0, at);
  const rest = at === -1 ? '' : path.slice(at + 1);
  const found = folders.find((folder) => folderName(folder.path) === name);
  if (found === undefined || rest === '') return found;
  return findFolder(found.children, rest);
}

// 判“像不像这个集合的编号”要用到的三样：前缀、序号的位数、编号带不带文件夹。
export type Numbering = Pick<Collection, 'idPrefix' | 'idWidth' | 'idFormat'>;

// 名字像不像这个集合里一篇文档的编号。编号带文件夹的集合，前缀后面可以再接几级文件夹；
// 两种都是最后一段至少 idWidth 位数字。引擎判“缺上级”用的是同一条规则。
export function isNumberedFolder(name: string, numbering: Numbering): boolean {
  const { idPrefix, idWidth } = numbering;
  if (idPrefix === '' || !name.startsWith(idPrefix + '-')) return false;
  const folders = numbering.idFormat.includes('folder') ? '(?:[A-Z0-9]+-)*' : '';
  return new RegExp(`^${folders}\\d{${idWidth},}$`).test(name.slice(idPrefix.length + 1));
}

// 树里新建文件夹时名字行不行，不行是哪一种。编号带文件夹的集合，文件夹名要进编号，只能用大写字母和数字；
// 别的集合只挡明显不行的，细的（可移植性、设备名、重名）由引擎在建的时候报。
export type FolderNameProblem = 'empty' | 'reserved' | 'plain';

export function folderNameProblem(name: string, numbering: Numbering): FolderNameProblem | null {
  if (name.trim() === '') return 'empty';
  if (name.startsWith('.') || /[\\/]|\0/.test(name)) return 'reserved';
  if (numbering.idFormat.includes('folder') && !/^[A-Z0-9]{1,32}$/.test(name)) return 'plain';
  return null;
}

// 集合根自己不是一个文件夹，但根层的文档和顶层的文件夹都挂在它下面，合成一个根节点统一处理。
export function rootFolder(folders: FolderInfo[], rootDocCount: number): FolderInfo {
  return { path: '', docCount: rootDocCount, children: folders };
}

export type TreeRowKind = 'doc' | 'folder' | 'more';

export interface TreeRow {
  // 文档行是编号，文件夹行是“folder:”加路径，“还有 N 篇”是“more:”加路径。
  key: string;
  kind: TreeRowKind;
  depth: number;
  doc?: DocSummary;
  // 文件夹行和“还有 N 篇”所在的文件夹；集合根是空串。
  folder?: string;
  // 文件夹行的名字。
  name?: string;
  // 能展开的行展开的是哪个文件夹；不能展开的是 undefined。
  childFolder?: string;
  expanded: boolean;
  // 子树里的篇数。
  count: number;
  // 以编号命名的文件夹，旁边却没有那一篇文档：里面的文档没有上级。
  orphan: boolean;
  // 带筛选时补进来的祖先文件夹：它自己不命中，画成变淡的行。
  context: boolean;
  // “还有 N 篇”：没列出来的篇数。
  more?: number;
}

function claimedFolder(folder: FolderInfo, doc: DocSummary): FolderInfo | undefined {
  return folder.children.find((child) => folderName(child.path) === doc.id);
}

// 逐层取数时的模型。levels 是已经取回来的各个文件夹里的文档，'' 是集合根；open 是展开着的文件夹；
// orphans 是引擎判定的缺上级的文件夹（集合问题里 DOC_PARENT_MISSING 的那几个）。缺不缺上级要看全库，
// 手里只有一页，判不了，所以不在这里判。
export interface LazyModel {
  root: FolderInfo;
  levels: Record<string, { items: DocSummary[]; total: number }>;
  open: ReadonlySet<string>;
  orphans: ReadonlySet<string>;
}

// 一个文件夹里的文档先列出来，每一篇后面跟着它展开的子项；然后是“还有 N 篇”；
// 最后是旁边没有同名文档的文件夹，照常画成分组节点，展开的跟着它们的内容。
export function lazyRows(model: LazyModel): TreeRow[] {
  const rows: TreeRow[] = [];
  const walk = (folder: FolderInfo, depth: number): void => {
    const level = model.levels[folder.path];
    // 这一层还没取到文档：它下面先什么都不画。这时分不清哪些子文件夹有同名的文档，
    // 画出来会把正常的子项文件夹错当成缺上级的。
    if (level === undefined) return;
    const items = level.items;
    const claimed = new Set<string>();

    for (const doc of items) {
      const child = claimedFolder(folder, doc);
      if (child !== undefined) claimed.add(child.path);
      const expanded = child !== undefined && model.open.has(child.path);
      rows.push({
        key: doc.id,
        kind: 'doc',
        depth,
        doc,
        childFolder: child?.path,
        expanded,
        count: child !== undefined ? subtreeDocCount(child) : 0,
        orphan: false,
        context: false,
      });
      if (expanded) walk(child, depth + 1);
    }

    if (level !== undefined && level.total > items.length) {
      rows.push({
        key: 'more:' + folder.path,
        kind: 'more',
        depth,
        folder: folder.path,
        expanded: false,
        count: 0,
        orphan: false,
        context: false,
        more: level.total - items.length,
      });
    }

    for (const child of folder.children) {
      if (claimed.has(child.path)) continue;
      const name = folderName(child.path);
      const expanded = model.open.has(child.path);
      rows.push({
        key: 'folder:' + child.path,
        kind: 'folder',
        depth,
        folder: child.path,
        name,
        childFolder: child.path,
        expanded,
        count: subtreeDocCount(child),
        orphan: model.orphans.has(child.path),
        context: false,
      });
      if (expanded) walk(child, depth + 1);
    }
  };
  walk(model.root, 0);
  return rows;
}

// 带筛选时的模型：命中的文档全部取了回来，按各自的文件夹放回树里。
export interface MatchModel {
  root: FolderInfo;
  matches: DocSummary[];
  numbering: Numbering;
}

// 命中的文档一行不少；它们所在的文件夹和各级祖先补出来当上下文（context），画成变淡的行。
// 没有命中的文件夹不画。和文档同名的文件夹照样折叠进那一篇的行。
export function matchRows(model: MatchModel): TreeRow[] {
  const byFolder = new Map<string, DocSummary[]>();
  for (const doc of model.matches) {
    const path = doc.folder ?? '';
    const list = byFolder.get(path);
    if (list === undefined) byFolder.set(path, [doc]);
    else list.push(doc);
  }

  // 每个文件夹的子树里有多少篇命中。
  const counts = new Map<string, number>();
  const count = (folder: FolderInfo): number => {
    let total = (byFolder.get(folder.path) ?? []).length;
    for (const child of folder.children) total += count(child);
    counts.set(folder.path, total);
    return total;
  };
  count(model.root);

  const rows: TreeRow[] = [];
  const walk = (folder: FolderInfo, depth: number): void => {
    const items = byFolder.get(folder.path) ?? [];
    const claimed = new Set<string>();
    for (const doc of items) {
      const child = claimedFolder(folder, doc);
      if (child === undefined) {
        rows.push({ key: doc.id, kind: 'doc', depth, doc, expanded: false, count: 0, orphan: false, context: false });
        continue;
      }
      claimed.add(child.path);
      const inner = counts.get(child.path) ?? 0;
      const expanded = inner > 0;
      rows.push({
        key: doc.id,
        kind: 'doc',
        depth,
        doc,
        childFolder: expanded ? child.path : undefined,
        expanded,
        count: inner,
        orphan: false,
        context: false,
      });
      if (expanded) walk(child, depth + 1);
    }
    for (const child of folder.children) {
      if (claimed.has(child.path)) continue;
      const inner = counts.get(child.path) ?? 0;
      if (inner === 0) continue;
      const name = folderName(child.path);
      rows.push({
        key: 'folder:' + child.path,
        kind: 'folder',
        depth,
        folder: child.path,
        name,
        childFolder: child.path,
        expanded: true,
        count: inner,
        orphan: false,
        context: true,
      });
      walk(child, depth + 1);
    }
  };
  walk(model.root, 0);
  return rows;
}

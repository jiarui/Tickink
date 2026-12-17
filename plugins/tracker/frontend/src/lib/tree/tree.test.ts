import { describe, expect, it } from 'vitest';
import type { DocSummary, FolderInfo } from '../api/types';
import {
  childFolderOf,
  folderName,
  folderNameProblem,
  isNumberedFolder,
  lazyRows,
  matchRows,
  rootFolder,
  subtreeDocCount,
  type TreeRow,
} from './tree';

// requirements 集合按原来的样子编号：R 加四位序号。
const numbering = { idPrefix: 'R', idWidth: 4, idFormat: ['prefix', 'number'] };

function doc(id: string, folder = '', title = id): DocSummary {
  return {
    id,
    rev: 'r-' + id,
    collection: 'requirements',
    folder,
    path: 'requirements/' + (folder === '' ? '' : folder + '/') + id + '.md',
    type: 'requirement',
    title,
    tags: [],
    fields: {},
    editable: true,
    configError: false,
    hasErrors: false,
    issues: [],
  };
}

function folder(path: string, docCount: number, children: FolderInfo[] = []): FolderInfo {
  return { path, docCount, children };
}

// requirements/
// ├─ R-0001.md
// ├─ R-0002.md
// ├─ R-0002/
// │  ├─ R-0003.md
// │  ├─ R-0005.md
// │  ├─ R-0005/
// │  │  └─ R-0006.md
// │  └─ 归档/
// │     └─ R-0007.md
// └─ R-0009/            以编号命名，旁边却没有 R-0009.md
//    └─ R-0008.md
const folders = [
  folder('R-0002', 2, [folder('R-0002/R-0005', 1), folder('R-0002/归档', 1)]),
  folder('R-0009', 1),
];
const root = rootFolder(folders, 2);
const levels = {
  '': { items: [doc('R-0001'), doc('R-0002', '', '账号体系')], total: 2 },
  'R-0002': { items: [doc('R-0003', 'R-0002'), doc('R-0005', 'R-0002')], total: 2 },
  'R-0002/R-0005': { items: [doc('R-0006', 'R-0002/R-0005')], total: 1 },
};

// 一行里要核对的部分：缩进多深，是什么，能不能展开，子树里有几篇。
function shape(row: TreeRow): string {
  const what = row.doc !== undefined ? row.doc.id : row.name ?? '';
  const marks = [row.kind, row.expanded ? 'open' : 'closed', `count=${row.count}`];
  if (row.orphan) marks.push('orphan');
  if (row.context) marks.push('context');
  if (row.more !== undefined) marks.push(`more=${row.more}`);
  return `${'  '.repeat(row.depth)}${what} [${marks.join(' ')}]`;
}

const shapes = (rows: TreeRow[]): string[] => rows.map(shape);

describe('tree helpers', () => {
  it('finds the folder that holds the children of a document', () => {
    expect(childFolderOf(doc('R-0002'))).toBe('R-0002');
    expect(childFolderOf(doc('R-0005', 'R-0002'))).toBe('R-0002/R-0005');
    expect(folderName('R-0002/归档')).toBe('归档');
    expect(folderName('R-0002')).toBe('R-0002');
  });

  it('counts the documents of a whole subtree', () => {
    expect(subtreeDocCount(folders[0])).toBe(4);
    expect(subtreeDocCount(folders[0].children[0])).toBe(1);
    expect(root.docCount).toBe(2);
  });

  it('tells a folder named after a document number from an ordinary one', () => {
    expect(isNumberedFolder('R-0002', numbering)).toBe(true);
    expect(isNumberedFolder('R-10000', numbering)).toBe(true);
    expect(isNumberedFolder('R-123', numbering)).toBe(false);
    expect(isNumberedFolder('T-0002', numbering)).toBe(false);
    expect(isNumberedFolder('归档', numbering)).toBe(false);
    expect(isNumberedFolder('R-0002', { ...numbering, idPrefix: '' })).toBe(false);
    // 不带文件夹的集合里，前缀后面再接别的就不是编号。
    expect(isNumberedFolder('R-SYS-0002', numbering)).toBe(false);
  });

  it('follows the collection when numbers include the folder', () => {
    // REQ 加各级文件夹加三位序号。
    const req = { idPrefix: 'REQ', idWidth: 3, idFormat: ['prefix', 'folder', 'number'] };
    expect(isNumberedFolder('REQ-001', req)).toBe(true);
    expect(isNumberedFolder('REQ-SYS-SW-SECURITY-001', req)).toBe(true);
    expect(isNumberedFolder('REQ-001-001', req)).toBe(true);
    expect(isNumberedFolder('REQ-01', req)).toBe(false);
    expect(isNumberedFolder('REQ-SYS', req)).toBe(false);
    expect(isNumberedFolder('REQ-SYS-SW-', req)).toBe(false);
    expect(isNumberedFolder('REQ2-001', req)).toBe(false);
  });

  it('checks a new folder name against the numbering of the collection', () => {
    expect(folderNameProblem('SYS', numbering)).toBeNull();
    // 不带文件夹的集合只挡明显不行的。
    expect(folderNameProblem('官网改版', numbering)).toBeNull();
    expect(folderNameProblem('', numbering)).toBe('empty');
    expect(folderNameProblem('  ', numbering)).toBe('empty');
    expect(folderNameProblem('.hidden', numbering)).toBe('reserved');
    expect(folderNameProblem('a/b', numbering)).toBe('reserved');

    const req = { idPrefix: 'REQ', idWidth: 3, idFormat: ['prefix', 'folder', 'number'] };
    expect(folderNameProblem('SYS', req)).toBeNull();
    expect(folderNameProblem('2026', req)).toBeNull();
    expect(folderNameProblem('官网改版', req)).toBe('plain');
    expect(folderNameProblem('sys', req)).toBe('plain');
    expect(folderNameProblem('SW-UI', req)).toBe('plain');
    expect(folderNameProblem('A'.repeat(33), req)).toBe('plain');
    expect(folderNameProblem('A'.repeat(32), req)).toBeNull();
  });
});

describe('the tree, level by level', () => {
  it('shows the root level folded: a document with a same-named folder can be expanded', () => {
    expect(shapes(lazyRows({ root, levels: { '': levels[''] }, open: new Set(), numbering }))).toEqual([
      'R-0001 [doc closed count=0]',
      'R-0002 [doc closed count=4]',
      'R-0009 [folder closed count=1 orphan]',
    ]);
  });

  it('lists the documents of an expanded folder and folds its same-named folder into the document', () => {
    const rows = lazyRows({ root, levels, open: new Set(['R-0002']), numbering });
    expect(shapes(rows)).toEqual([
      'R-0001 [doc closed count=0]',
      'R-0002 [doc open count=4]',
      '  R-0003 [doc closed count=0]',
      '  R-0005 [doc closed count=1]',
      '  归档 [folder closed count=1]',
      'R-0009 [folder closed count=1 orphan]',
    ]);
    expect(rows[1].childFolder).toBe('R-0002');
    expect(rows[3].childFolder).toBe('R-0002/R-0005');
    // 普通名字的分组文件夹不是缺上级。
    expect(rows[4].orphan).toBe(false);
  });

  it('goes as deep as the folders go', () => {
    expect(shapes(lazyRows({ root, levels, open: new Set(['R-0002', 'R-0002/R-0005']), numbering }))).toEqual([
      'R-0001 [doc closed count=0]',
      'R-0002 [doc open count=4]',
      '  R-0003 [doc closed count=0]',
      '  R-0005 [doc open count=1]',
      '    R-0006 [doc closed count=0]',
      '  归档 [folder closed count=1]',
      'R-0009 [folder closed count=1 orphan]',
    ]);
  });

  it('expands an ordinary folder like any other', () => {
    const rows = lazyRows({
      root,
      levels: { ...levels, 'R-0009': { items: [doc('R-0008', 'R-0009')], total: 1 } },
      open: new Set(['R-0009']),
      numbering,

    });
    expect(shapes(rows.slice(-2))).toEqual(['R-0009 [folder open count=1 orphan]', '  R-0008 [doc closed count=0]']);
  });

  it('says how many documents a level left out, after its documents and before its folders', () => {
    const rows = lazyRows({
      root,
      levels: { '': { items: levels[''].items, total: 60 } },
      open: new Set(),
      numbering,

    });
    expect(shapes(rows)).toEqual([
      'R-0001 [doc closed count=0]',
      'R-0002 [doc closed count=4]',
      ' [more closed count=0 more=58]',
      'R-0009 [folder closed count=1 orphan]',
    ]);
    expect(rows[2].key).toBe('more:');
    expect(rows[2].folder).toBe('');
    expect(rows[2].depth).toBe(0);
  });

  it('draws nothing under an expanded folder whose documents have not arrived yet', () => {
    const rows = lazyRows({ root, levels: { '': levels[''] }, open: new Set(['R-0002']), numbering });
    expect(shapes(rows)).toEqual([
      'R-0001 [doc closed count=0]',
      'R-0002 [doc open count=4]',
      'R-0009 [folder closed count=1 orphan]',
    ]);
  });
});

describe('the tree under a filter', () => {
  it('keeps every match and dims the folders on the way to it', () => {
    const rows = matchRows({
      root,
      matches: [doc('R-0008', 'R-0009'), doc('R-0006', 'R-0002/R-0005')],
      numbering,
    });
    expect(shapes(rows)).toEqual([
      'R-0002 [folder open count=1 context]',
      '  R-0005 [folder open count=1 context]',
      '    R-0006 [doc closed count=0]',
      'R-0009 [folder open count=1 context]',
      '  R-0008 [doc closed count=0]',
    ]);
  });

  it('still folds a same-named folder into its document when that document matches too', () => {
    const rows = matchRows({
      root,
      matches: [doc('R-0002', '', '账号体系'), doc('R-0006', 'R-0002/R-0005')],
      numbering,
    });
    expect(shapes(rows)).toEqual([
      'R-0002 [doc open count=1]',
      '  R-0005 [folder open count=1 context]',
      '    R-0006 [doc closed count=0]',
    ]);
    expect(rows[0].context).toBe(false);
  });

  it('leaves folders without matches out and does not call them orphans', () => {
    const rows = matchRows({ root, matches: [doc('R-0007', 'R-0002/归档')], numbering });
    expect(shapes(rows)).toEqual([
      'R-0002 [folder open count=1 context]',
      '  归档 [folder open count=1 context]',
      '    R-0007 [doc closed count=0]',
    ]);
    expect(rows.every((row) => !row.orphan)).toBe(true);
    expect(matchRows({ root, matches: [], numbering })).toEqual([]);
  });
});

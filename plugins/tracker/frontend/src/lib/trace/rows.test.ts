import { describe, expect, it } from 'vitest';
import type { DocSummary, FieldDef, TypeDef } from '../api/types';
import { traceGroups, type GroupData, type TraceGroup, type TraceNode } from './relations';
import { traceRows, type TraceRow } from './rows';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const task = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    field('state', { type: 'enum', values: ['todo', 'done'] }),
    field('depends', { type: 'refs', of: 'task', trace: 'depends' }),
  ],
} as TypeDef;
const leaf = {
  name: 'leaf',
  label: 'Leaf',
  valid: true,
  issues: [],
  fields: [field('title', { required: true })],
} as TypeDef;
const collections = [
  { name: 'tasks', type: 'task', idPrefix: 'T', idWidth: 4, idFormat: ['prefix', 'number'] },
  { name: 'leaves', type: 'leaf', idPrefix: 'L', idWidth: 4, idFormat: ['prefix', 'number'] },
];

const doc = (id: string, fields: Record<string, string | string[]> = {}, type = 'task'): DocSummary => ({
  id,
  rev: '',
  collection: type + 's',
  folder: '',
  path: id + '.md',
  type,
  title: '任务 ' + id,
  tags: [],
  fields,
  editable: true,
  configError: false,
  hasErrors: false,
  issues: [],
});

const data = (items: DocSummary[], extra: Partial<GroupData> = {}): GroupData => ({
  items,
  total: items.length,
  facets: null,
  missing: [],
  ...extra,
});

// 一个取过数的节点：每个组的数据由 load 给，这里按组的键直接指定。
function loaded(groups: TraceGroup[], byKey: Record<string, GroupData>, error: unknown = null) {
  return { groups, byKey, error };
}

const types = [task, leaf];
const groupsOf = (node: TraceNode): TraceGroup[] => traceGroups(node, types, collections);
// 行里的文档行：测试里只在这一种行上读 node、expanded、cycle。
const docRows = (rows: TraceRow[]): Extract<TraceRow, { kind: 'doc' }>[] =>
  rows.filter((row): row is Extract<TraceRow, { kind: 'doc' }> => row.kind === 'doc');
const empty = (items: DocSummary[] = [], extra: Partial<GroupData> = {}): GroupData => data(items, extra);

// 取齐一个节点的所有组：没指定的给空的数据。取数成功时每组都有数据，画行时不用防着缺。
function full(node: TraceNode, byKey: Record<string, GroupData>) {
  const groups = groupsOf(node);
  const all: Record<string, GroupData> = {};
  for (const group of groups) all[group.key] = empty();
  return { groups, byKey: { ...all, ...byKey }, error: null };
}

describe('the rows of the trace panel', () => {
  const root = doc('T-0001', { depends: ['T-0002', 'T-0009'] });
  const rootGroups = groupsOf(root);
  const upstream = rootGroups.find((group) => group.key === 'up:depends')!;
  const downstream = rootGroups.find((group) => group.key === 'down:tasks:depends')!;

  it('draws a node that is still loading as one line', () => {
    const rows = traceRows({ root, nodes: {}, isOpen: () => false, types, collections });
    expect(rows).toEqual([{ kind: 'note', note: 'loading', group: null, key: expect.any(String), depth: 0 }]);
  });

  it('draws a node that failed to load as its error, without its groups', () => {
    const rows = traceRows({
      root,
      nodes: { 'T-0001': loaded(rootGroups, {}, new Error('boom')) },
      isOpen: () => false,
      types,
      collections,
    });
    expect(rows).toHaveLength(1);
    expect(rows[0].kind).toBe('error');
    expect((rows[0] as { error: unknown }).error).toEqual(new Error('boom'));
  });

  it('lists the sides as captions, each group with a header and its documents', () => {
    const rows = traceRows({
      root,
      nodes: {
        'T-0001': full(root, {
          'up:depends': data([doc('T-0002', { state: 'todo' })], { missing: ['T-0009'] }),
          'down:tasks:depends': data([doc('T-0003', { state: 'done' })]),
          'down:@children': empty(),
        }),
      },
      isOpen: () => false,
      types,
      collections,
    });
    expect(rows.map((row) => [row.kind, row.depth])).toEqual([
      ['side', 0],
      ['group', 0],
      ['doc', 1],
      ['missing', 1],
      ['side', 0],
      ['group', 0],
      ['doc', 1],
      ['group', 0],
      ['note', 1],
    ]);
    expect(rows[0]).toMatchObject({ side: 'upstream' });
    expect(rows[1]).toMatchObject({ group: upstream, node: root });
    // 找不到的编号跟在文档后面，带着它的组。
    expect(rows[3]).toMatchObject({ kind: 'missing', id: 'T-0009', group: upstream });
    expect(rows[4]).toMatchObject({ side: 'downstream' });
    expect(rows[5]).toMatchObject({ group: downstream });
    // 空的子项是“还没有子项”，不是“未设置”。
    expect(rows[8]).toMatchObject({ note: 'noneChildren' });
  });

  it('tells an upstream field that is not set from a downstream group that is empty', () => {
    const bare = doc('T-0001');
    const rows = traceRows({
      root: bare,
      nodes: { 'T-0001': full(bare, { 'up:depends': empty(), 'down:tasks:depends': empty() }) },
      isOpen: () => false,
      types,
      collections,
    });
    expect(rows.filter((row) => row.kind === 'note').map((row) => (row as { note: string }).note)).toEqual([
      'unset',
      'none',
      'noneChildren',
    ]);
  });

  it('offers expansion only for documents that have groups of their own', () => {
    const rows = traceRows({
      root,
      nodes: { 'T-0001': full(root, { 'down:tasks:depends': data([doc('~leaves/会议记录.md', {}, 'leaf')]) }) },
      isOpen: () => false,
      types,
      collections,
    });
    const row = docRows(rows)[0];
    // 没有引用字段、谁也不指向，又不是带编号的文档（没有子项）：没有可展开的。
    expect(row).toMatchObject({ expandable: false, expanded: false, cycle: false });
    const expandable = traceRows({
      root,
      nodes: { 'T-0001': full(root, { 'down:tasks:depends': data([doc('T-0003')]) }) },
      isOpen: () => false,
      types,
      collections,
    });
    expect(docRows(expandable)[0]).toMatchObject({ expandable: true, expanded: false });
  });

  it('nests an expanded document two levels deeper and walks into it', () => {
    const inner = doc('T-0003', { depends: ['T-0004'] });
    const rows = traceRows({
      root,
      nodes: {
        'T-0001': full(root, { 'down:tasks:depends': data([inner]) }),
        'T-0003': full(inner, { 'up:depends': data([doc('T-0004')]) }),
      },
      isOpen: (id) => id === 'T-0003',
      types,
      collections,
    });
    expect(docRows(rows).map((row) => [row.node.id, row.depth, row.expanded])).toEqual([
      ['T-0003', 1, true],
      ['T-0004', 3, false],
    ]);
    // 展开出来的节点的侧标题和组头比它的文档行深两层。
    const nested = rows.findIndex((row) => row.kind === 'side' && row.depth === 2);
    expect(rows[nested + 1]).toMatchObject({ kind: 'group', depth: 2 });
    expect(rows.slice(0, nested).every((row) => row.depth <= 1)).toBe(true);
  });

  it('marks a document that is already on the expansion path as a cycle and does not expand it', () => {
    // T-0003 依赖 T-0001：展开 T-0003 之后，上游里又出现 T-0001（根）。
    const inner = doc('T-0003', { depends: ['T-0001'] });
    const rows = traceRows({
      root,
      nodes: {
        'T-0001': full(root, { 'down:tasks:depends': data([inner]) }),
        'T-0003': full(inner, { 'up:depends': data([root]) }),
      },
      isOpen: (id) => id === 'T-0003' || id === 'T-0001',
      types,
      collections,
    });
    const back = docRows(rows).find((row) => row.node.id === 'T-0001');
    expect(back).toMatchObject({ cycle: true, expandable: false, expanded: false, depth: 3 });
    // 没有绕回去：根节点的行只出现在展开出来的那一层，不再往下画。
    // 根和展开出来的那一篇各三组（依赖、被依赖、子项），到此为止。
    expect(rows.filter((row) => row.kind === 'group')).toHaveLength(6);
  });

  it('lets the same document expand on two branches', () => {
    // T-0002 既在 T-0001 的依赖里，也在依赖 T-0001 的那些里。
    const both = doc('T-0002', { depends: ['T-0001'] });
    const nodes = {
      'T-0001': full(root, {
        'up:depends': data([both], { missing: ['T-0009'] }),
        'down:tasks:depends': data([both]),
      }),
      'T-0002': full(both, { 'up:depends': data([doc('T-0001')]) }),
    };
    const rows = traceRows({ root, nodes, isOpen: (id) => id === 'T-0002', types, collections });
    expect(docRows(rows).filter((row) => row.node.id === 'T-0002').map((row) => [row.depth, row.expanded])).toEqual([
      [1, true],
      [1, true],
    ]);
    // 第二个分支上的 T-0002 也在展开路径上（根 → T-0002），它的上游里又有根：两处都标循环。
    expect(docRows(rows).filter((row) => row.node.id === 'T-0001').map((row) => row.cycle)).toEqual([true, true]);
    // 两条分支上的行互不相同。
    expect(new Set(rows.map((row) => row.key)).size).toBe(rows.length);
  });

  it('says how many documents are beyond the first page', () => {
    const items = Array.from({ length: 50 }, (_, at) => doc('T-01' + String(at).padStart(2, '0')));
    const rows = traceRows({
      root,
      nodes: { 'T-0001': full(root, { 'down:tasks:depends': data(items, { total: 63 }) }) },
      isOpen: () => false,
      types,
      collections,
    });
    expect(docRows(rows)).toHaveLength(50);
    expect(rows.find((row) => row.kind === 'more')).toMatchObject({ more: 13, group: downstream, node: root, depth: 1 });
  });
});

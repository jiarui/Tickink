import { describe, expect, it } from 'vitest';
import type { TraceGroup, TraceRow } from '../api/types';
import type { TraceNode } from './relations';
import { sideCounts, traceRows, type PanelRow } from './rows';

// 照引擎送来的样子搭行和组。行是紧凑的，能不能展开由引擎给。
const row = (id: string, extra: Partial<TraceRow> = {}): TraceRow => ({
  id,
  number: id,
  canHaveChildren: true,
  childFolder: id,
  title: '任务 ' + id,
  type: 'task',
  collection: 'tasks',
  folder: '',
  hasErrors: false,
  expandable: true,
  ...extra,
});
const sideOf = (key: string): TraceGroup['side'] => (key.startsWith('up:') ? 'upstream' : 'downstream');
const group = (key: string, extra: Partial<TraceGroup> = {}): TraceGroup => ({
  key,
  side: sideOf(key),
  kind: key.endsWith('@links') ? 'links' : key.endsWith('@children') ? 'children' : key.endsWith('@parent') ? 'parent' : 'field',
  holderType: 'task',
  field: '',
  targetTypes: ['task'],
  collections: ['tasks'],
  inbound: [],
  ids: key.startsWith('up:') ? [] : null,
  total: 0,
  items: [],
  missing: [],
  ...extra,
});
const filled = (key: string, items: TraceRow[], extra: Partial<TraceGroup> = {}): TraceGroup =>
  group(key, { items, total: items.length, ...extra });

// 一个取过数的节点：每组带着自己的数据。没指定的组不在里面。
function loaded(groups: TraceGroup[], error: unknown = null) {
  return { groups, error };
}

const root: TraceNode = { id: 'T-0001', type: 'task', collection: 'tasks', folder: '', childFolder: 'T-0001' };

// 行里的文档行：测试里只在这一种行上读 node、expanded、cycle。
const docRows = (rows: PanelRow[]): Extract<PanelRow, { kind: 'doc' }>[] =>
  rows.filter((row): row is Extract<PanelRow, { kind: 'doc' }> => row.kind === 'doc');

describe('the rows of the trace panel', () => {
  const upstream = filled('up:depends', [row('T-0002')], { missing: ['T-0009'], field: 'depends' });
  const downstream = filled('down:tasks:depends', [row('T-0003')], { field: 'depends' });

  it('draws a node that is still loading as one line', () => {
    const rows = traceRows({ root, nodes: {}, isOpen: () => false });
    expect(rows).toEqual([
      { kind: 'note', note: 'loading', group: null, node: root, key: expect.any(String), depth: 0, side: null },
    ]);
  });

  it('carries the side of the nearest group on every row, so tabs can pick their own', () => {
    // 根的下游组里展开 T-0003，它的上游组也跟着展开：嵌套出来的行要挂在上游名下，
    // 不能被它自己的面标记带偏，同一支里后面的下游组更不能。
    const inner = filled('down:tasks:depends', [row('T-0003')]);
    const after = filled('down:tasks:links', [row('T-0005')], { kind: 'links', field: '' });
    const rows = traceRows({
      root,
      nodes: {
        'T-0001': loaded([inner, filled('up:depends', [row('T-0002')], { field: 'depends' }), after]),
        'T-0003': loaded([filled('up:depends', [row('T-0004')], { field: 'depends' })]),
      },
      isOpen: (id) => id === 'T-0003',
    });
    const sideOf = (row: PanelRow): string | null => (row.kind === 'side' ? null : row.side);
    // 展开的 T-0003（下游）→ 它的上游嵌套行（上游）→ 根的上游组 → 根的下游 links 组。
    expect(docRows(rows).map((doc) => [doc.node.id, sideOf(doc)])).toEqual([
      ['T-0003', 'downstream'],
      ['T-0004', 'upstream'],
      ['T-0002', 'upstream'],
      ['T-0005', 'downstream'],
    ]);
  });

  it('draws a node that failed to load as its error, without its groups', () => {
    const rows = traceRows({
      root,
      nodes: { 'T-0001': loaded([upstream, downstream], new Error('boom')) },
      isOpen: () => false,
    });
    expect(rows).toHaveLength(1);
    expect(rows[0].kind).toBe('error');
    expect((rows[0] as { error: unknown }).error).toEqual(new Error('boom'));
  });

  it('lists the sides as captions, each group with a header and its documents', () => {
    const rows = traceRows({
      root,
      nodes: {
        'T-0001': loaded([upstream, downstream, filled('down:@children', [])]),
      },
      isOpen: () => false,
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
    const rows = traceRows({
      root,
      nodes: { 'T-0001': loaded([group('up:depends'), group('down:tasks:depends'), group('down:@children')]) },
      isOpen: () => false,
    });
    expect(rows.filter((row) => row.kind === 'note').map((row) => (row as { note: string }).note)).toEqual([
      'unset',
      'none',
      'noneChildren',
    ]);
  });

  it('offers expansion exactly where the engine says a document has groups of its own', () => {
    const leaf = row('~leaves/会议记录.md', { type: 'leaf', collection: 'leaves', expandable: false });
    const flat = traceRows({
      root,
      nodes: { 'T-0001': loaded([filled('down:tasks:depends', [leaf])]) },
      isOpen: () => false,
    });
    // 没有引用字段、谁也不指向，又不是带编号的文档（没有子项）：引擎说不能展开。
    expect(docRows(flat)[0]).toMatchObject({ expandable: false, expanded: false, cycle: false });
    const deep = traceRows({
      root,
      nodes: { 'T-0001': loaded([downstream]) },
      isOpen: () => false,
    });
    expect(docRows(deep)[0]).toMatchObject({ expandable: true, expanded: false });
  });

  it('nests an expanded document two levels deeper and walks into it', () => {
    const inner = filled('down:tasks:depends', [row('T-0003')]);
    const rows = traceRows({
      root,
      nodes: {
        'T-0001': loaded([inner]),
        'T-0003': loaded([filled('up:depends', [row('T-0004')], { field: 'depends' })]),
      },
      isOpen: (id) => id === 'T-0003',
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
    const inner = filled('down:tasks:depends', [row('T-0003')]);
    const rows = traceRows({
      root,
      nodes: {
        'T-0001': loaded([inner]),
        'T-0003': loaded([filled('up:depends', [row('T-0001')], { field: 'depends' })]),
      },
      isOpen: (id) => id === 'T-0003' || id === 'T-0001',
    });
    const back = docRows(rows).find((row) => row.node.id === 'T-0001');
    expect(back).toMatchObject({ cycle: true, expandable: false, expanded: false, depth: 3 });
    // 没有绕回来：根和 T-0003 各只有一组，到此为止。
    expect(rows.filter((row) => row.kind === 'group')).toHaveLength(2);
  });

  it('lets the same document expand on two branches', () => {
    // T-0002 既在 T-0001 的依赖里，也在依赖 T-0001 的那些里。
    const both = filled('down:tasks:depends', [row('T-0002')]);
    const nodes = {
      'T-0001': loaded([filled('up:depends', [row('T-0002')], { field: 'depends' }), both]),
      'T-0002': loaded([filled('up:depends', [row('T-0001')], { field: 'depends' })]),
    };
    const rows = traceRows({ root, nodes, isOpen: (id) => id === 'T-0002' });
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
    const items = Array.from({ length: 50 }, (_, at) => row('T-01' + String(at).padStart(2, '0')));
    const pages = filled('down:tasks:depends', items, { total: 63 });
    const rows = traceRows({ root, nodes: { 'T-0001': loaded([pages]) }, isOpen: () => false });
    expect(docRows(rows)).toHaveLength(50);
    expect(rows.find((row) => row.kind === 'more')).toMatchObject({ more: 13, group: pages, node: root, depth: 1 });
  });

  it('lists body link members and duplicate raw missing refs with distinct row keys', () => {
    const upLinks = group('up:@links', {
      ids: null,
      holderType: 'task',
      field: '',
      targetTypes: ['task'],
      items: [row('T-0002')],
      total: 1,
      missing: ['T-9999.md', 'T-9999.md'],
      missingInfo: [
        { ref: 'T-9999.md', reason: 'deleted', target: '' },
        { ref: 'T-9999.md', reason: 'ambiguous', target: '' },
      ],
    });
    const downLinks = group('down:@links', {
      kind: 'links',
      holderType: '',
      field: '',
      targetTypes: ['task'],
      collections: [],
      ids: null,
      items: [row('T-0003')],
      total: 1,
    });
    const rows = traceRows({
      root,
      nodes: { 'T-0001': loaded([upLinks, downLinks]) },
      isOpen: () => false,
    });
    expect(rows.filter((row) => row.kind === 'doc').map((row) => (row.kind === 'doc' ? row.node.id : ''))).toEqual([
      'T-0002',
      'T-0003',
    ]);
    const missing = rows.filter((row) => row.kind === 'missing');
    expect(missing.map((row) => row.id)).toEqual(['T-9999.md', 'T-9999.md']);
    expect(new Set(rows.map((row) => row.key)).size).toBe(rows.length);
    expect(missing[0].key).not.toBe(missing[1].key);
  });

  it('counts for each side what it lists directly: past the first page, missing references too, empty groups not', () => {
    const pages = filled('down:tasks:depends', [row('T-0003')], { total: 63, missing: ['T-0008'] });
    const links = filled('rel:tasks:links', [row('T-0004')], { side: 'related', kind: 'links' });
    const counts = sideCounts([upstream, pages, group('down:@children'), links]);
    expect(counts).toEqual({ upstream: 2, downstream: 64, related: 1 });
  });

  it('counts nothing for a node that has no groups at all', () => {
    expect(sideCounts([])).toEqual({ upstream: 0, downstream: 0, related: 0 });
  });

  it('treats an empty links group with ids null as none rather than unset', () => {
    const emptyLinks = group('up:@links', { kind: 'links', ids: null, holderType: 'task', field: '', total: 0 });
    const rows = traceRows({
      root,
      nodes: { 'T-0001': loaded([emptyLinks]) },
      isOpen: () => false,
    });
    expect(rows.at(-1)).toMatchObject({ kind: 'note', note: 'none' });
  });
});

import { describe, expect, it } from 'vitest';
import type { DocSummary, FieldDef, TraceGroup, TraceRow, TypeDef } from '../api/types';
import { groupPageSize, type ViewGroup } from './assemble';
import { viewRows, type ViewModel, type ViewRow } from './viewRows';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const project: TypeDef = {
  name: 'project',
  label: 'Project',
  valid: true,
  issues: [],
  fields: [field('state', { type: 'enum', values: ['active'] })],
};
// 任务落实需求（derive）：空的下游是未覆盖，要画出来；指向项目的关系没有声明，空的就不画。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    field('state', { type: 'enum', values: ['todo', 'done'], done: ['done'] }),
    field('project', { type: 'ref', of: 'project' }),
    field('requirement', { type: 'ref', of: 'requirement', trace: 'derive' }),
  ],
};
const types = [project, task];

const summary = (id: string): DocSummary => ({
  id,
  rev: 'r',
  collection: 'projects',
  folder: '',
  path: `${id}.md`,
  type: 'project',
  title: id,
  tags: [],
  fields: {},
  editable: true,
  configError: false,
  hasErrors: false,
  issues: [],
});
const row = (id: string, type = 'task'): TraceRow => ({
  id,
  title: id,
  type,
  collection: 'tasks',
  folder: '',
  state: '',
  hasErrors: false,
  expandable: true,
});

// 一组：关系写在任务的 depends 上（下游）或者列的是任务（上游），列的文档由 ids 给，行都在手里。
const group = (key: string, side: TraceGroup['side'], ids: string[], extra: Partial<TraceGroup> = {}): ViewGroup => {
  const downstream = side === 'downstream';
  const whole: TraceGroup = {
    key,
    side,
    kind: 'field',
    holderType: downstream ? 'task' : 'project',
    field: 'depends',
    targetType: 'task',
    collections: ['tasks'],
    inbound: downstream ? [{ collection: 'tasks', type: 'task', field: 'depends' }] : [],
    ids: downstream ? null : [...ids],
    total: ids.length,
    items: [],
    distribution: null,
    missing: [],
    ...extra,
  };
  return {
    group: { ...whole, items: ids.map((id) => row(id, downstream ? 'task' : 'requirement')) },
    own: downstream ? [] : ids,
    theirs: downstream ? ids : [],
    pending: false,
  };
};

// 一个节点的各组，按编号给。没给的节点：它连着的关系还在取。
function modelOf(groups: Record<string, ViewGroup[]>, roots?: DocSummary[]): ViewModel {
  return {
    roots: roots ?? [summary('P-0001')],
    groupsOf: (node) => {
      if (node.type === 'project') return { groups: groups['P-0001'] ?? [], error: null };
      const own = groups[node.id];
      return own === undefined ? undefined : { groups: own, error: null };
    },
    isOpen: () => false,
    hasRow: () => true,
    types,
  };
}
type DocRow = Extract<ViewRow, { kind: 'doc' }>;
const kindsOf = (rows: ViewRow[]): string[] => rows.map((row) => row.kind);
const docIds = (rows: ViewRow[], depth: number): string[] =>
  rows.filter((row): row is DocRow => row.kind === 'doc' && row.depth === depth).map((row) => row.node.id);

describe('the rows of the trace view', () => {
  it('starts from the page of the list, and a root is expandable only when it has something to show', () => {
    const roots = [summary('P-0001'), summary('P-0002')];
    const bare = viewRows(modelOf({}, roots)).rows;
    expect(bare.map((row) => (row.kind === 'root' ? row.doc.id : '?'))).toEqual(['P-0001', 'P-0002']);
    expect(bare.every((row) => row.kind === 'root' && !row.expandable)).toBe(true);

    // 关系还在取：先当能展开。
    const waiting = viewRows({ ...modelOf({}, roots), groupsOf: () => undefined }).rows;
    expect(waiting.every((row) => row.kind === 'root' && row.expandable)).toBe(true);
  });

  it('under an open root puts a group line and its documents, each one deeper when it is open too', () => {
    const model = modelOf({
      'P-0001': [group('down:task:project', 'downstream', ['T-0001', 'T-0002'])],
      'T-0001': [group('up:project', 'upstream', ['REQ-0001'], { targetType: 'requirement' })],
    });
    const rows = viewRows({
      ...model,
      isOpen: (key) => key === 'P-0001' || key === 'P-0001\ndown:task:project\nT-0001',
    }).rows;
    expect(kindsOf(rows)).toEqual(['root', 'group', 'doc', 'group', 'doc', 'doc']);
    expect(rows[0]).toMatchObject({ expanded: true, expandable: true });
    expect(rows[1]).toMatchObject({ depth: 1, group: { key: 'down:task:project' }, pending: false });
    expect(docIds(rows, 1)).toEqual(['T-0001', 'T-0002']);
    // T-0001 展开着：它的组在深一层。
    expect(rows[3]).toMatchObject({ depth: 2, group: { key: 'up:project' } });
    expect(docIds(rows, 2)).toEqual(['REQ-0001']);
    expect(rows[2]).toMatchObject({ expanded: true, expandable: true, cycle: false });
    // 没展开的 T-0002 底下什么都没有。
    expect(rows[5]).toMatchObject({ expanded: false, expandable: true, cycle: false });
    // 键带着分支：同一篇在两处各有各的键。
    expect(new Set(rows.map((row) => row.key)).size).toBe(rows.length);
  });

  it('marks a document already on the expansion path as a cycle and does not expand it', () => {
    const back = group('up:project', 'upstream', ['P-0001'], { targetType: 'project' });
    const model = modelOf({
      'P-0001': [group('down:task:project', 'downstream', ['T-0001'])],
      'T-0001': [back, group('down:task:depends', 'downstream', ['T-0002'])],
      'T-0002': [back],
    });
    const rows = viewRows({ ...model, isOpen: () => true }).rows;
    const loops = rows.filter((row): row is DocRow => row.kind === 'doc' && row.node.id === 'P-0001');
    // 两处 P-0001：T-0001 底下那一处和 T-0002 底下那一处，都在展开路径上。
    expect(loops.map((row) => [row.depth, row.cycle, row.expandable, row.expanded])).toEqual([
      [2, true, false, false],
      [3, true, false, false],
    ]);
  });

  it('expands each branch on its own: the same document on two branches is two rows', () => {
    const model = modelOf({
      'P-0001': [
        group('down:task:project', 'downstream', ['T-0001']),
        group('down:task:requirement', 'downstream', ['T-0001'], { field: 'requirement', inbound: [{ collection: 'tasks', type: 'task', field: 'requirement' }] }),
      ],
      'T-0001': [group('up:project', 'upstream', ['P-0001'], { targetType: 'project' })],
    });
    const first = 'P-0001\ndown:task:project\nT-0001';
    const rows = viewRows({ ...model, isOpen: (key) => key === 'P-0001' || key === first }).rows;
    // 第一条分支上的 T-0001 展开着，第二条上的没有：展开的键带着分支，不按编号联动。
    expect(kindsOf(rows)).toEqual(['root', 'group', 'doc', 'group', 'doc', 'group', 'doc']);
    expect(rows[2]).toMatchObject({ key: first, expanded: true });
    expect(rows[6]).toMatchObject({ key: 'P-0001\ndown:task:requirement\nT-0001', expanded: false, expandable: true });
  });

  it('hides an empty group unless it carries a judgment', () => {
    const plain = group('down:task:project', 'downstream', [], { field: 'project', inbound: [{ collection: 'tasks', type: 'task', field: 'project' }] });
    const uncovered = group('down:task:requirement', 'downstream', [], {
      field: 'requirement',
      inbound: [{ collection: 'tasks', type: 'task', field: 'requirement' }],
    });
    const hidden = viewRows({ ...modelOf({ 'P-0001': [plain] }), isOpen: () => true }).rows;
    expect(kindsOf(hidden)).toEqual(['root']);
    expect(hidden[0]).toMatchObject({ expandable: false, expanded: false });
    // 关系写在任务的 requirement 上（derive）：空的下游要画出来，带着“未覆盖”。
    const shown = viewRows({ ...modelOf({ 'P-0001': [plain, uncovered] }), isOpen: () => true }).rows;
    expect(kindsOf(shown)).toEqual(['root', 'group']);
    expect(shown[0]).toMatchObject({ expandable: true });
    expect(shown[1]).toMatchObject({ group: { key: 'down:task:requirement', total: 0 } });
    // 找不到的编号也算有东西可画。
    const broken = viewRows({
      ...modelOf({ 'P-0001': [group('up:project', 'upstream', [], { missing: ['P-0099'], targetType: 'project' })] }),
      isOpen: () => true,
    }).rows;
    expect(kindsOf(broken)).toEqual(['root', 'group', 'missing']);
  });

  it('asks for the rows it is missing: all of what a node points at, the first page of what points at it', () => {
    const many = Array.from({ length: groupPageSize + 20 }, (_, at) => `T-${String(at + 1).padStart(4, '0')}`);
    const model = modelOf({
      'P-0001': [group('up:project', 'upstream', ['REQ-0001', 'REQ-0002'], { targetType: 'requirement' }), group('down:task:project', 'downstream', many)],
    });
    const out = viewRows({ ...model, isOpen: () => true, hasRow: (id) => id === 'T-0001' });
    expect(out.wantedRows).toEqual([
      'REQ-0001',
      'REQ-0002',
      ...many.slice(0, groupPageSize).filter((id) => id !== 'T-0001'),
    ]);
    // 列出来的文档的类型都要取它连着的关系；根的类型也要。
    expect(out.wantedTypes).toEqual(['project', 'requirement', 'task']);
    // 第一页装不下的写明还有多少篇；上游按编号取的那一头行全都要，没有“还有多少篇”。
    const more = out.rows.filter((row) => row.kind === 'more');
    expect(more).toHaveLength(1);
    expect(more[0]).toMatchObject({ depth: 1, more: 20 });
  });

  it('says so while the relations of a node are still on their way', () => {
    const rows = viewRows({ ...modelOf({}), isOpen: () => true, groupsOf: () => undefined }).rows;
    expect(kindsOf(rows)).toEqual(['root', 'note']);
    expect(rows[1]).toMatchObject({ note: 'loading', depth: 1 });
  });

  it('does not expand a node whose relations failed', () => {
    const rows = viewRows({ ...modelOf({}), isOpen: () => true, groupsOf: () => ({ groups: [], error: new Error('nope') }) }).rows;
    expect(kindsOf(rows)).toEqual(['root']);
    expect(rows[0]).toMatchObject({ expandable: false, expanded: false });
  });
});

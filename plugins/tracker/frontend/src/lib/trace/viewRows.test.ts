import { describe, expect, it } from 'vitest';
import type { DocSummary, FieldDef, TraceGroup, TraceRow, TypeDef } from '../api/types';
import type { Projection } from '../semantics/projection';
import { Semantics } from '../semantics/evaluate';
import { viewRows, type NodeEntry, type ViewModel, type ViewRow } from './viewRows';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
// 启用了 trace/v1 的类型：声明都在 extensions 里，照接口下发的样子。
const enabled = { semantics: 'trace/v1' };
const project: TypeDef = {
  name: 'project',
  label: 'Project',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [field('state', { type: 'enum', values: ['active'] })],
};
// 任务落实需求（derive）：空的下游是未覆盖，要画出来；任务依赖任务，依赖的关系上没有未覆盖这一说。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('state', { type: 'enum', values: ['todo', 'done'], extensions: { done: ['done'] } }),
    field('project', { type: 'ref', of: ['project'] }),
    field('requirement', { type: 'ref', of: ['requirement'], extensions: { trace: 'derive' } }),
    field('depends', { type: 'refs', of: ['task'], extensions: { trace: 'depends' } }),
  ],
};
const requirement: TypeDef = { name: 'requirement', label: 'Requirement', valid: true, issues: [], extensions: enabled, fields: [] };
const types = [project, task, requirement];

const summary = (id: string): DocSummary => ({
  id,
  number: id,
  canHaveChildren: true,
  childFolder: id,
  parentNumber: '',
  rev: 'r',
  collection: 'projects',
  folder: '',
  path: `${id}.md`,
  type: 'project',
  title: id,
  tags: [],
  fields: {},
  editability: 'editable',
  hasErrors: false,
  issues: [],
});
const row = (id: string, type = 'task', expandable = true): TraceRow => ({
  id,
  number: id,
  canHaveChildren: true,
  childFolder: '',
  title: id,
  type,
  collection: 'tasks',
  folder: '',
  hasErrors: false,
  expandable,
});

// 一组：指向这一篇的任务的依赖（下游），照引擎按关系分的键。
const group = (key: string, side: TraceGroup['side'], ids: string[], extra: Partial<TraceGroup> = {}): TraceGroup => {
  const downstream = side === 'downstream';
  const whole: TraceGroup = {
    key,
    side,
    kind: 'field',
    holderType: downstream ? 'task' : 'project',
    field: 'depends',
    targetTypes: ['task'],
    collections: ['tasks'],
    inbound: downstream ? [{ collection: 'tasks', type: 'task', field: 'depends' }] : [],
    ids: downstream ? null : [...ids],
    total: ids.length,
    items: [],
    missing: [],
    ...extra,
  };
  return { ...whole, items: ids.map((id) => row(id, downstream ? 'task' : 'project')) };
};
// 落实这一篇的任务：一个持有方都没有，语义层判它未覆盖，空组也要画出来。
const uncovered = (): TraceGroup =>
  group('down:task:requirement', 'downstream', [], {
    field: 'requirement',
    inbound: [{ collection: 'tasks', type: 'task', field: 'requirement' }],
  });

// 引擎给的组的两种样子：全的（带第一页的行）和组头（没有行）。
const full = (groups: TraceGroup[]): NodeEntry => ({ groups, full: true, error: null });
const heads = (groups: TraceGroup[]): NodeEntry => ({
  groups: groups.map((entry) => ({ ...entry, items: [] })),
  full: false,
  error: null,
});
const failed = (error: unknown): NodeEntry => ({ groups: [], full: false, error });

// 本轮的语义结论：库里只有两篇项目，没有任何边。未覆盖、无来源这些判断在它上面算。
const projection: Projection = {
  docs: ['P-0001', 'P-0002'].map((id) => ({ id, path: `projects/${id}.md`, number: id, type: 'project', collection: 'projects', fields: {}, fieldLines: {} })),
  relations: [],
};
// 视图的模型：每个节点的组按编号给，没给的还没取到；open 是展开着的行的键。
function modelOf(entries: Record<string, NodeEntry>, roots: DocSummary[] = [summary('P-0001')], open: string[] = [], ready = true): ViewModel {
  return {
    roots,
    nodeOf: (id) => entries[id],
    isOpen: (key) => open.includes(key),
    types,
    semantics: ready ? new Semantics(types, projection) : null,
  };
}
type DocRow = Extract<ViewRow, { kind: 'doc' }>;
const kindsOf = (rows: ViewRow[]): string[] => rows.map((row) => row.kind);
const docIds = (rows: ViewRow[], depth: number): string[] =>
  rows.filter((row): row is DocRow => row.kind === 'doc' && row.depth === depth).map((row) => row.node.id);

describe('the rows of the trace view', () => {
  it('starts from the page of the list, and a root is expandable only when it has something to show', () => {
    const roots = [summary('P-0001'), summary('P-0002')];
    // 组头还没到：箭头先画着，两个根行都要组头。
    const waiting = viewRows(modelOf({}, roots));
    expect(kindsOf(waiting.rows)).toEqual(['root', 'root']);
    expect(waiting.rows.every((row) => row.kind === 'root' && row.expandable)).toBe(true);
    expect(waiting.wantedHeads).toEqual(['P-0001', 'P-0002']);
    // 有可画的才给展开；一条都没有的不给，点过也不展开。
    const plain = group('down:task:depends', 'downstream', []);
    const known = viewRows(
      modelOf({ 'P-0001': heads([uncovered()]), 'P-0002': heads([plain]) }, roots, ['P-0002']),
    );
    expect(known.rows.map((row) => (row.kind === 'root' ? [row.doc.id, row.expandable, row.expanded] : '?'))).toEqual([
      ['P-0001', true, false],
      ['P-0002', false, false],
    ]);
    expect(known.wantedFull).toEqual([]);
  });

  it('under an open root puts a group line and its documents, each one deeper when it is open too', () => {
    const downstream = group('down:task:depends', 'downstream', ['T-0001', 'T-0002']);
    const upstream = group('up:depends', 'upstream', ['P-0001'], { holderType: 'task', targetTypes: ['task'] });
    const open = ['P-0001', 'P-0001\ndown:task:depends\nT-0001'];
    const { rows, wantedHeads, wantedFull } = viewRows(
      modelOf({ 'P-0001': full([downstream]), 'T-0001': full([upstream]) }, undefined, open),
    );
    expect(kindsOf(rows)).toEqual(['root', 'group', 'doc', 'group', 'doc', 'doc']);
    expect(docIds(rows, 1)).toEqual(['T-0001', 'T-0002']);
    // T-0001 展开着，它列的这一篇是根上已经有的：标成循环，不再展开。
    expect(docIds(rows, 2)).toEqual(['P-0001']);
    const loop = rows.find((row) => row.kind === 'doc' && row.depth === 2);
    expect(loop).toMatchObject({ cycle: true, expandable: false, expanded: false });
    // 画出来、可能展开的行都要组头；展开着的行要全的组。
    expect(wantedHeads).toEqual(['P-0001', 'T-0001', 'T-0002']);
    expect(wantedFull).toEqual(['P-0001', 'T-0001']);
  });

  it('expands each branch on its own: the same document on two branches is two rows', () => {
    const depends = group('down:task:depends', 'downstream', ['T-0001']);
    const conflict = group('rel:task:conflict', 'related', ['T-0001'], { field: 'conflict' });
    const own = group('up:depends', 'upstream', ['T-0003'], { holderType: 'task', targetTypes: ['task'] });
    const { rows, wantedFull } = viewRows(
      modelOf({ 'P-0001': full([depends, conflict]), 'T-0001': full([own]) }, undefined, [
        'P-0001',
        'P-0001\ndown:task:depends\nT-0001',
      ]),
    );
    const shown = rows.filter((row): row is DocRow => row.kind === 'doc' && row.node.id === 'T-0001');
    expect(shown.map((row) => [row.key, row.expanded])).toEqual([
      ['P-0001\ndown:task:depends\nT-0001', true],
      ['P-0001\nrel:task:conflict\nT-0001', false],
    ]);
    // 只在展开的那条分支底下画它的组；全的组按编号只要一份。
    expect(docIds(rows, 2)).toEqual(['T-0003']);
    expect(wantedFull).toEqual(['P-0001', 'T-0001']);
  });

  it('hides an empty group unless it carries a judgment', () => {
    const plain = group('down:task:depends', 'downstream', []);
    const withDocs = group('up:depends', 'upstream', ['T-0001'], { holderType: 'project', targetTypes: ['task'] });
    const { rows } = viewRows(modelOf({ 'P-0001': full([plain, uncovered(), withDocs]) }, undefined, ['P-0001']));
    expect(rows.filter((row) => row.kind === 'group').map((row) => row.group.key)).toEqual(['down:task:requirement', 'up:depends']);
    // 组头那一行带着这一组的结论：未覆盖的那组是 true。
    const head = rows.find((row) => row.kind === 'group' && row.group.key === 'down:task:requirement');
    expect(head).toMatchObject({ kind: 'group', semantics: { uncovered: true, total: 0 } });
  });

  it('draws an empty upstream derive group that only says the source is missing', () => {
    const unsourced = group('up:requirement', 'upstream', [], {
      holderType: 'task',
      field: 'requirement',
      targetTypes: ['requirement'],
    });
    const plain = group('down:task:depends', 'downstream', []);
    const { rows } = viewRows(modelOf({ 'P-0001': full([unsourced, plain]) }, undefined, ['P-0001']));
    // 语义层说没写来处的组带着“无来源”这个判断，要画出来；旁边的空组照旧不画。
    expect(rows.filter((row) => row.kind === 'group').map((row) => row.group.key)).toEqual(['up:requirement']);
  });

  it('draws no empty group and no badges until the semantic results are in', () => {
    // 结论没到：带判断的空组判不了，先不画（画了再收会闪）；行上也没有徽章。
    const { rows } = viewRows(modelOf({ 'P-0001': full([uncovered()]) }, undefined, ['P-0001'], false));
    expect(kindsOf(rows)).toEqual(['root']);
    expect(rows[0]).toMatchObject({ kind: 'root', badges: undefined });
  });

  it('asks for the heads of every row that can open, and not for one the engine says has no groups of its own', () => {
    const listed = group('down:task:depends', 'downstream', ['T-0001', 'T-0009']);
    listed.items[1] = row('T-0009', 'task', false);
    const { rows, wantedHeads } = viewRows(modelOf({ 'P-0001': full([listed]) }, undefined, ['P-0001']));
    expect(wantedHeads).toEqual(['P-0001', 'T-0001']);
    expect(rows.find((row) => row.kind === 'doc' && row.node.id === 'T-0009')).toMatchObject({ expandable: false });
  });

  it('says so while only the heads of an open node are here', () => {
    const { rows, wantedFull } = viewRows(modelOf({ 'P-0001': heads([group('down:task:depends', 'downstream', ['T-0001'])]) }, undefined, ['P-0001']));
    expect(kindsOf(rows)).toEqual(['root', 'note']);
    expect(rows[1]).toMatchObject({ note: 'loading' });
    // 箭头是照组头画的：知道它有东西可展开。
    expect(rows[0]).toMatchObject({ expandable: true, expanded: true });
    expect(wantedFull).toEqual(['P-0001']);
  });

  it('keeps the arrow on a node whose groups failed, so that its error is drawn under it', () => {
    const error = new Error('nope');
    const { rows } = viewRows(modelOf({ 'P-0001': failed(error) }, undefined, ['P-0001']));
    expect(kindsOf(rows)).toEqual(['root', 'note']);
    // 箭头收了的话行就收起，错误画不出来。
    expect(rows[0]).toMatchObject({ expandable: true, expanded: true });
    expect(rows[1]).toMatchObject({ note: 'error', error });
  });

  it('says how many documents are beyond the first page', () => {
    const paged = group('down:task:depends', 'downstream', ['T-0001', 'T-0002'], { total: 3 });
    const { rows } = viewRows(modelOf({ 'P-0001': full([paged]) }, undefined, ['P-0001']));
    expect(rows.at(-1)).toMatchObject({ kind: 'more', more: 1 });
  });

  it('shows body link groups with ids null and keeps duplicate missing refs on distinct keys', () => {
    const upLinks = group('up:@links', 'upstream', ['T-0002'], {
      kind: 'links',
      ids: null,
      holderType: 'project',
      field: '',
      targetTypes: ['task'],
      collections: [],
      inbound: [],
      missing: ['T-9999.md', 'T-9999.md'],
      missingInfo: [
        { ref: 'T-9999.md', reason: 'notFound', target: '' },
        { ref: 'T-9999.md', reason: 'deleted', target: '' },
      ],
    });
    const downLinks = group('down:@links', 'downstream', ['T-0003'], {
      kind: 'links',
      ids: null,
      holderType: '',
      field: '',
      targetTypes: ['task'],
      collections: [],
      inbound: [],
    });
    const { rows } = viewRows(modelOf({ 'P-0001': full([upLinks, downLinks]) }, undefined, ['P-0001']));
    expect(kindsOf(rows)).toEqual(['root', 'group', 'doc', 'missing', 'missing', 'group', 'doc']);
    const missing = rows.filter((row) => row.kind === 'missing');
    expect(missing.map((row) => row.id)).toEqual(['T-9999.md', 'T-9999.md']);
    expect(missing[0].key).not.toBe(missing[1].key);
    expect(new Set(rows.map((row) => row.key)).size).toBe(rows.length);
  });

  it('hides an empty body links group so it cannot make a root expandable', () => {
    const emptyLinks = group('up:@links', 'upstream', [], {
      kind: 'links',
      ids: null,
      holderType: 'project',
      field: '',
      total: 0,
    });
    const { rows, wantedFull } = viewRows(modelOf({ 'P-0001': full([emptyLinks]) }, undefined, ['P-0001']));
    expect(kindsOf(rows)).toEqual(['root']);
    expect(rows[0]).toMatchObject({ kind: 'root', expandable: false, expanded: false });
    expect(wantedFull).toEqual([]);
  });
});

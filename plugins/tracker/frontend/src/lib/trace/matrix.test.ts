import { describe, expect, it } from 'vitest';
import type { Collection, DocSummary, FieldDef, FieldValue, RelationTrace, TypeDef } from '../api/types';
import { buildSearch, type SemanticKind } from '../state/listState';
import type { MatrixView } from '../views/config';
import type { Projection } from '../semantics/projection';
import { Semantics } from '../semantics/evaluate';
import { indexRelation } from './graph';
import {
  buildMatrix,
  columnLabels,
  columnLimit,
  legendOf,
  linkOf,
  mergedHref,
  toneOf,
  unlinkedHref,
  unmetHref,
  uncoveredHref,
  verdictLegend,
  verdictTone,
  type MatrixLink,
} from './matrix';
import { unreferencedListState, unmetListState } from './relations';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const enabled = { semantics: 'trace/v1' };

// 同种子的形状（新格式，声明写在 extensions 里）：任务落实需求（单个引用）、依赖任务（列表、自指）、和需求互相相关（两头都写了）。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('state', {
      type: 'enum',
      values: ['todo', 'doing', 'done'],
      extensions: { done: ['done'] },
      labels: { todo: 'To do', doing: 'Doing', done: 'Done' },
    }),
    field('requirement', { type: 'ref', of: ['requirement'], extensions: { trace: 'derive' } }),
    field('depends', { type: 'refs', extensions: { trace: 'depends' } }),
    field('conflict', { type: 'refs', symmetric: true }),
    field('linked', { type: 'ref', of: ['requirement'], symmetric: true }),
  ],
};
const requirement: TypeDef = {
  name: 'requirement',
  label: 'Requirement',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('state', { type: 'enum', values: ['draft', 'released'], extensions: { done: ['released'] } }),
    field('tasks', { type: 'refs', of: ['task'], symmetric: true }),
  ],
};
const types = [task, requirement];

const view = (holder: string, name: string, columns: string, extra: Partial<MatrixView> = {}): MatrixView => ({
  type: 'matrix',
  id: 'matrix',
  name: 'Matrix',
  sort: [],
  columns,
  link: { holder, field: name },
  status: 'state',
  colors: {},
  show: [],
  ...extra,
});

const doc = (id: string, type: string, fields: Record<string, FieldValue> = {}): DocSummary => ({
  id,
  number: id,
  canHaveChildren: true,
  childFolder: id,
  parentNumber: '',
  rev: 'r',
  collection: type === 'task' ? 'tasks' : 'requirements',
  folder: '',
  path: `${id}.md`,
  type,
  title: `Title ${id}`,
  tags: [],
  fields,
  editability: 'editable',
  hasErrors: false,
  issues: [],
});

// 一条关系的响应：按“被指向的 → 持有方”给，其余照接口的形状。响应里只有邻接和断链，名单由语义层算。
const relation = (holder: string, name: string, target: string, groups: Record<string, string[]>, missing: { id: string; ref: string }[] = []): ReturnType<typeof indexRelation> => {
  const trace: RelationTrace = {
    relation: { type: holder, field: name, list: false, targetTypes: [target] },
    groups: Object.entries(groups).map(([id, holders]) => ({ id, total: holders.length, holders })),
    missing,
  };
  return indexRelation(trace);
};

// 本轮的投影：文档和各条关系的边。语义层在它上面算未覆盖、无来源、不满足。
type Entry = [id: string, type: string, fields?: Record<string, FieldValue>];
const semanticsOf = (docs: Entry[], edges: Record<string, [string, string][]>, decls: TypeDef[] = types): Semantics => {
  const projection: Projection = {
    docs: docs.map(([id, type, fields = {}]) => ({ id, path: `${type}s/${id}.md`, number: id, type, collection: `${type}s`, fields, fieldLines: {} })),
    relations: Object.entries(edges).map(([name, list]) => ({ relation: name, edges: list })),
  };
  return new Semantics(decls, projection);
};

const tableViews = [{ view: 'table', id: 'list', name: 'List', columns: ['id'] }];
const collections: Pick<Collection, 'name' | 'type' | 'views'>[] = [
  { name: 'tasks', type: 'task', views: tableViews },
  { name: 'requirements', type: 'requirement', views: tableViews },
];
const cellsOf = (row: { cells: ReadonlyMap<string, readonly string[]> }): Record<string, readonly string[]> =>
  Object.fromEntries(row.cells);

describe('the relation a matrix is built on', () => {
  it('is read from the view configuration: which side the rows are, and the field the cells are coloured by', () => {
    // 行是需求：关系写在任务上，行是被指向的一头。
    const ofTargets = linkOf(view('task', 'requirement', 'task'), requirement, types);
    expect(ofTargets).toMatchObject({ rowsHold: false, status: { name: 'state' } });
    expect(ofTargets?.relations.map((def) => def.key)).toEqual(['task.requirement']);
    // 行是任务：行是持有方。
    const ofHolders = linkOf(view('task', 'requirement', 'requirement'), task, types);
    expect(ofHolders).toMatchObject({ rowsHold: true, holder: { name: 'task' }, target: { name: 'requirement' } });
    // 类型读不到时拼不出矩阵。
    expect(linkOf(view('task', 'requirement', 'task'), null, types)).toBeNull();
    expect(linkOf(view('task', 'nope', 'task'), requirement, types)).toBeNull();
  });

  it('reads a related relation from both ends, merged like the trace panel does', () => {
    // 任务指向需求的相关只有一个，需求那边指回来的并进来：两条关系。
    const both = linkOf(view('task', 'linked', 'requirement'), task, types);
    expect(both?.relations.map((def) => def.key)).toEqual(['task.linked', 'requirement.tasks']);
    // 自指的相关两头读的是同一个字段：只要一条，两头都在它的响应里。
    const itself = linkOf(view('task', 'conflict', 'task'), task, types);
    expect(itself?.relations.map((def) => def.key)).toEqual(['task.conflict']);
    // 有向的关系只读自己这一条。
    const directed = linkOf(view('task', 'depends', 'task'), task, types);
    expect(directed?.relations.map((def) => def.key)).toEqual(['task.depends']);
  });

  it('does not merge when there is more than one related field towards that type', () => {
    const two: TypeDef = { ...task, fields: [...task.fields, field('also', { type: 'ref', of: ['requirement'], symmetric: true })] };
    const link = linkOf(view('task', 'linked', 'requirement'), two, [two, requirement]);
    expect(link?.relations.map((def) => def.key)).toEqual(['task.linked']);
  });

  it('takes a relation that points at several types with the rows on the pointed-at side only', () => {
    // 任务的事项指向需求和任务两个类型。
    const wide: TypeDef = {
      ...task,
      fields: [...task.fields, field('subject', { type: 'refs', of: ['requirement', 'task'], extensions: { trace: 'affects' } })],
    };
    const all = [wide, requirement];
    // 行是被指向的一头：列是持有方；指向的不止一个，没有“那一个”目标。
    const ofTargets = linkOf(view('task', 'subject', 'task'), requirement, all);
    expect(ofTargets).toMatchObject({ rowsHold: false, target: null, holder: { name: 'task' } });
    expect(ofTargets?.targets.map((item) => item.name)).toEqual(['requirement', 'task']);
    // 行是持有方而关系指向好几个类型：列的类型混杂，拼不出矩阵。持有的类型自己也在指向的那几个里，也一样。
    expect(linkOf(view('task', 'subject', 'requirement'), wide, all)).toBeNull();
    // 行所在的类型不在关系指向的那几个里。
    const note: TypeDef = { name: 'note', label: 'Note', valid: true, issues: [], fields: [] };
    expect(linkOf(view('task', 'subject', 'task'), note, [...all, note])).toBeNull();
    // 指向的类型读不到也拼不出。
    expect(linkOf(view('task', 'subject', 'task'), requirement, [wide])).toBeNull();

    // 格子照常读：指向这一行的持有方落在格子里。
    const link = ofTargets as MatrixLink;
    const index = relation('task', 'subject', 'requirement', { 'REQ-0001': ['T-0001', 'T-0002'] });
    const model = buildMatrix([doc('REQ-0001', 'requirement')], link, [index], collections, semanticsOf([], {}));
    expect(cellsOf(model.rows[0]!)).toEqual({ 'T-0001': ['T-0001'], 'T-0002': ['T-0002'] });
  });
});

describe('a matrix with the rows on the pointed-at side', () => {
  const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
  const index = relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001', 'T-0002'], 'REQ-0002': ['T-0001'] }, [
    { id: 'T-0004', ref: 'REQ-0099' },
  ]);
  // T-0003 没写需求（无来源）；REQ-0003 没有被任何任务指着（未覆盖）；REQ-0004 只在页面上，指着它的任务都作废了或者不在投影里。
  const semantics = semanticsOf(
    [
      ['REQ-0001', 'requirement'],
      ['REQ-0002', 'requirement'],
      ['REQ-0003', 'requirement'],
      ['T-0001', 'task', { requirement: 'REQ-0001' }],
      ['T-0002', 'task', { requirement: 'REQ-0001' }],
      ['T-0003', 'task'],
      ['T-0004', 'task', { requirement: 'REQ-0099' }],
    ],
    { 'task.requirement': [['T-0001', 'REQ-0001'], ['T-0002', 'REQ-0001'], ['T-0001', 'REQ-0002']] },
  );
  const model = buildMatrix(
    [
      doc('REQ-0001', 'requirement'),
      doc('REQ-0002', 'requirement'),
      doc('REQ-0003', 'requirement'),
      doc('REQ-0004', 'requirement'),
    ],
    link,
    [index],
    collections,
    semantics,
  );

  it('puts the holder in the cell: a task for each requirement it implements', () => {
    expect(model.rows.map(cellsOf)).toEqual([
      { 'T-0001': ['T-0001'], 'T-0002': ['T-0002'] },
      { 'T-0001': ['T-0001'] },
      {},
      {},
    ]);
    expect(model.rows.every((row) => row.overflow.size === 0)).toBe(true);
  });

  it('orders the columns by the cells on this page', () => {
    expect(model.columns).toEqual([
      { id: 'T-0001', count: 2 },
      { id: 'T-0002', count: 1 },
    ]);
    expect(model.merged).toBe(0);
  });

  it('counts the uncovered, the unlinked and the broken links of the whole relation', () => {
    expect(model.derive).toBe(true);
    expect(model.uncovered).toEqual(['REQ-0003']);
    expect(model.unlinked).toEqual(['T-0003']);
    expect(model.broken).toEqual([{ holder: 'T-0004', ref: 'REQ-0099' }]);
  });

  it('marks the rows the semantics call uncovered, and nothing else', () => {
    // REQ-0004 的格子在页面上是空的，但它不在未覆盖的清单里：行旗标跟着清单走，不按格子重算。
    expect(model.rows.map((row) => [row.uncovered, row.unlinked])).toEqual([
      [false, false],
      [false, false],
      [true, false],
      [false, false],
    ]);
  });

  it('builds a downstream group for the merged cells: the condition is on the holder’s field', () => {
    expect(model.mergedGroup).toMatchObject({ side: 'downstream', holderType: 'task', field: 'requirement', ids: null });
    expect(model.mergedGroup.inbound).toEqual([{ collection: 'tasks', type: 'task', field: 'requirement' }]);
  });
});

describe('a matrix with the rows on the holder side', () => {
  const link = linkOf(view('task', 'requirement', 'requirement'), task, types) as MatrixLink;
  const index = relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001'] }, [{ id: 'T-0004', ref: 'REQ-0099' }]);
  const semantics = semanticsOf(
    [['REQ-0001', 'requirement'], ['REQ-0003', 'requirement'], ['T-0001', 'task', { requirement: 'REQ-0001' }], ['T-0003', 'task'], ['T-0004', 'task', { requirement: 'REQ-0099' }]],
    { 'task.requirement': [['T-0001', 'REQ-0001']] },
  );
  const model = buildMatrix(
    [doc('T-0001', 'task', { requirement: 'REQ-0001' }), doc('T-0003', 'task'), doc('T-0004', 'task')],
    link,
    [index],
    collections,
    semantics,
  );

  it('puts the row itself in the cell: a task in the column of its requirement', () => {
    expect(model.rows.map(cellsOf)).toEqual([{ 'REQ-0001': ['T-0001'] }, {}, {}]);
    expect(model.columns).toEqual([{ id: 'REQ-0001', count: 1 }]);
  });

  it('marks a row whose field is not set as unlinked; a broken link is not that', () => {
    expect(model.rows.map((row) => [row.uncovered, row.unlinked])).toEqual([
      [false, false],
      [false, true],
      [false, false],
    ]);
  });

  it('builds an upstream group for the merged cells: the condition is by id', () => {
    expect(model.mergedGroup).toMatchObject({
      side: 'upstream',
      holderType: 'task',
      field: 'requirement',
      targetTypes: ['requirement'],
      inbound: [],
    });
    expect(model.mergedGroup.collections).toEqual(['requirements']);
  });
});

describe('a matrix over a relation a type points at itself', () => {
  const points = { 'T-0001': ['T-0002', 'T-0003'], 'T-0002': ['T-0001'] };
  const edgesOf = (name: string): Record<string, [string, string][]> => ({
    [name]: Object.entries(points).flatMap(([target, holders]) => holders.map((holder) => [holder, target] as [string, string])),
  });
  const docs: Entry[] = [['T-0001', 'task'], ['T-0002', 'task'], ['T-0003', 'task']];

  it('lists what the row points at for a directed relation', () => {
    const link = linkOf(view('task', 'depends', 'task'), task, types) as MatrixLink;
    const index = relation('task', 'depends', 'task', points);
    const model = buildMatrix(docs.map(([id, type]) => doc(id, type)), link, [index], collections, semanticsOf(docs, edgesOf('task.depends')));
    // T-0001 指向 T-0002；指向 T-0001 的 T-0002、T-0003 不在 T-0001 这一行里，各在自己那一行。
    expect(model.rows.map(cellsOf)).toEqual([{ 'T-0002': ['T-0001'] }, { 'T-0001': ['T-0002'] }, { 'T-0001': ['T-0003'] }]);
    // T-0002 和 T-0003 都依赖 T-0001：这一列在本页有两个格子，排前面。
    expect(model.columns).toEqual([
      { id: 'T-0001', count: 2 },
      { id: 'T-0002', count: 1 },
    ]);
    // 依赖不是 derive：不判未覆盖和无来源。
    expect(model.derive).toBe(false);
    expect(model.uncovered).toEqual([]);
    expect(model.unlinked).toEqual([]);
  });

  it('is symmetric for a related relation', () => {
    const link = linkOf(view('task', 'conflict', 'task'), task, types) as MatrixLink;
    // T-0002 写了指向 T-0001。
    const index = relation('task', 'conflict', 'task', { 'T-0001': ['T-0002'] });
    const model = buildMatrix([doc('T-0001', 'task'), doc('T-0002', 'task')], link, [index], collections, semanticsOf(docs, edgesOf('task.conflict')));
    // 两行互相指向：格子里是写关系的那一篇。
    expect(model.rows.map(cellsOf)).toEqual([{ 'T-0002': ['T-0002'] }, { 'T-0001': ['T-0002'] }]);
  });
});

describe('a matrix over a related relation written on both ends', () => {
  it('reads the cells from both responses', () => {
    const link = linkOf(view('task', 'linked', 'requirement'), task, types) as MatrixLink;
    const own = relation('task', 'linked', 'requirement', { 'REQ-0001': ['T-0001'] }, [{ id: 'T-0005', ref: 'REQ-0098' }]);
    const theirs = relation('requirement', 'tasks', 'task', { 'T-0002': ['REQ-0002'] }, [{ id: 'REQ-0003', ref: 'T-0099' }]);
    const model = buildMatrix(
      [doc('T-0001', 'task'), doc('T-0002', 'task')],
      link,
      [own, theirs],
      collections,
      semanticsOf([['T-0001', 'task'], ['T-0002', 'task'], ['REQ-0001', 'requirement'], ['REQ-0002', 'requirement']], {
        'task.linked': [['T-0001', 'REQ-0001']],
        'requirement.tasks': [['REQ-0002', 'T-0002']],
      }),
    );
    // T-0001 指向 REQ-0001，格子是 T-0001；REQ-0002 指向 T-0002，格子是 REQ-0002。
    expect(model.rows.map(cellsOf)).toEqual([{ 'REQ-0001': ['T-0001'] }, { 'REQ-0002': ['REQ-0002'] }]);
    expect(model.columns).toEqual([
      { id: 'REQ-0001', count: 1 },
      { id: 'REQ-0002', count: 1 },
    ]);
    // 断链两头的都算。
    expect(model.broken).toEqual([
      { holder: 'T-0005', ref: 'REQ-0098' },
      { holder: 'REQ-0003', ref: 'T-0099' },
    ]);
  });
});

describe('too many columns', () => {
  it('merges the columns beyond the limit into one, keeping the most linked', () => {
    const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
    const many = Array.from({ length: columnLimit + 50 }, (_, at) => `T-${String(at + 1).padStart(4, '0')}`);
    const groups = {
      'REQ-0001': [...many],
      // REQ-0002 只被最后那一篇指向：它在本页有两个格子，并不掉。
      'REQ-0002': [many[many.length - 1]!],
    };
    const index = relation('task', 'requirement', 'requirement', groups);
    const edges = Object.entries(groups).flatMap(([target, holders]) => holders.map((holder) => [holder, target] as [string, string]));
    const model = buildMatrix(
      [doc('REQ-0001', 'requirement'), doc('REQ-0002', 'requirement')],
      link,
      [index],
      collections,
      semanticsOf([['REQ-0001', 'requirement'], ['REQ-0002', 'requirement'], ...many.map((id) => [id, 'task'] as Entry)], { 'task.requirement': edges }),
    );
    expect(model.columns).toHaveLength(columnLimit);
    expect(model.merged).toBe(50);
    expect(model.columns[0]).toEqual({ id: many[many.length - 1], count: 2 });
    // 其余按编号排，再占 99 列；最后那 50 篇并进“其余”那一列。
    expect(model.columns[1]?.id).toBe('T-0001');
    expect(model.columns.at(-1)?.id).toBe('T-0099');
    expect(model.rows[0]?.overflow.size).toBe(50);
    expect(model.rows[1]?.overflow.size).toBe(0);
  });
});

describe('the tones of the cells', () => {
  const status = task.fields[0]!;
  const priority = field('priority', { type: 'enum', values: ['low', 'high'] });
  // 照着需求的样子：发布算做完，作废的不参与判断。done 和 dropped 是字段上的声明，按持有方的类型读。
  const withdrawnType: TypeDef = {
    ...task,
    fields: [
      field('state', { type: 'enum', values: ['draft', 'released', 'withdrawn'], extensions: { done: ['released'], dropped: ['withdrawn'] } }),
      priority,
    ],
  };
  const withdrawn = withdrawnType.fields[0]!;

  it('are ok for the values declared done, neutral for the rest, danger outside the value list, hollow without a value', () => {
    expect(toneOf(status, {}, 'done', task)).toBe('ok');
    expect(toneOf(status, {}, 'todo', task)).toBe('neutral');
    expect(toneOf(status, {}, 'weird', task)).toBe('danger');
    expect(toneOf(status, {}, '', task)).toBe('none');
    // 没有声明 done 的枚举字段都是 neutral。
    expect(toneOf(priority, {}, 'low', withdrawnType)).toBe('neutral');
    // 类型没有枚举字段：格子的状态总是空的。
    expect(toneOf(undefined, {}, '', null)).toBe('none');
    // 没启用 trace/v1 的类型：done 和 dropped 都不算，只剩 neutral。
    expect(toneOf(status, {}, 'done', { ...task, extensions: {} })).toBe('neutral');
  });

  it('dim the values declared dropped: they take no part in the judgments', () => {
    expect(toneOf(withdrawn, {}, 'withdrawn', withdrawnType)).toBe('dropped');
    expect(toneOf(withdrawn, {}, 'released', withdrawnType)).toBe('ok');
    expect(toneOf(withdrawn, {}, 'draft', withdrawnType)).toBe('neutral');
    // 视图配置的颜色仍然优先。
    expect(toneOf(withdrawn, { withdrawn: 'warn' }, 'withdrawn', withdrawnType)).toBe('warn');
  });

  it('take the colours of the view first', () => {
    expect(toneOf(status, { todo: 'warn' }, 'todo', task)).toBe('warn');
    expect(toneOf(status, { todo: 'warn' }, 'done', task)).toBe('ok');
    expect(toneOf(status, { '': 'accent' }, '', task)).toBe('accent');
  });

  it('is listed in the legend: every value, and the empty or unknown ones only when they occur', () => {
    expect(legendOf(status, {}, new Set(['todo']), task)).toEqual([
      { kind: 'value', value: 'todo', tone: 'neutral' },
      { kind: 'value', value: 'doing', tone: 'neutral' },
      { kind: 'value', value: 'done', tone: 'ok' },
    ]);
    expect(legendOf(status, { todo: 'warn' }, new Set(['todo', '', 'weird']), task)).toEqual([
      { kind: 'value', value: 'todo', tone: 'warn' },
      { kind: 'value', value: 'doing', tone: 'neutral' },
      { kind: 'value', value: 'done', tone: 'ok' },
      { kind: 'none', value: '', tone: 'none' },
      { kind: 'outside', value: '', tone: 'danger' },
    ]);
    // 类型没有枚举字段就没有图例。
    expect(legendOf(undefined, {}, new Set(['x']), task)).toEqual([]);
  });
});

describe('the links into the table view', () => {
  const search = (href: string | undefined): string | undefined =>
    href === undefined ? undefined : href.slice(href.indexOf('/c'));
  const state = (collection: string, condition: { field: string; values: string[]; unset?: boolean }): string =>
    '/c' +
    buildSearch({
      collection,
      q: '',
      tags: [],
      conditions: [{ field: condition.field, values: condition.values, unset: condition.unset === true, other: false, from: '', to: '' }],
      semantic: [],
      relative: [],
      folder: undefined,
      sort: [],
      page: 1,
      view: 'list',
    });
  const semanticState = (collection: string, kind: SemanticKind, target: string): string =>
    '/c' +
    buildSearch({
      collection,
      q: '',
      tags: [],
      conditions: [],
      semantic: [{ kind, target }],
      relative: [],
      folder: undefined,
      sort: [],
      page: 1,
      view: 'list',
    });

  it('from a merged cell: by the field when the rows are pointed at, by id when the rows hold the field', () => {
    const ofTargets = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
    const many = Array.from({ length: columnLimit + 2 }, (_, at) => `T-${String(at + 1).padStart(4, '0')}`);
    const index = relation('task', 'requirement', 'requirement', { 'REQ-0001': many });
    const model = buildMatrix([doc('REQ-0001', 'requirement')], ofTargets, [index], collections, semanticsOf([], {}));
    expect(model.merged).toBe(2);
    // 指向这一行的全在表格里，其中就有并进去的。
    expect(search(mergedHref(model, model.rows[0]!, ofTargets, types, collections, 'en'))).toBe(
      state('tasks', { field: 'requirement', values: ['REQ-0001'] }),
    );

    const ofHolders = linkOf(view('task', 'requirement', 'requirement'), task, types) as MatrixLink;
    const targets = Array.from({ length: columnLimit + 3 }, (_, at) => `REQ-${String(at + 1).padStart(4, '0')}`);
    const wide = relation(
      'task',
      'requirement',
      'requirement',
      Object.fromEntries(targets.map((id) => [id, ['T-0001']])),
    );
    const byIds = buildMatrix([doc('T-0001', 'task')], ofHolders, [wide], collections, semanticsOf([], {}));
    expect(byIds.merged).toBe(3);
    expect(byIds.rows[0]?.overflow.size).toBe(3);
    // 只带并进去的那三篇。
    const href = search(mergedHref(byIds, byIds.rows[0]!, ofHolders, types, collections, 'en')) ?? '';
    expect(href).toContain(`in.id=${targets[100]}`);
    expect(href).toContain(`in.id=${targets[102]}`);
    expect(href).not.toContain(`in.id=${targets[0]}`);
    // 没有并的就不用给。
    const narrow = relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001'] });
    const none = buildMatrix([doc('T-0001', 'task')], ofHolders, [narrow], collections, semanticsOf([], {}));
    expect(mergedHref(none, none.rows[0]!, ofHolders, types, collections, 'en')).toBeUndefined();
  });

  it('from the list of the unlinked: the unsourced condition, in the first collection of the holder type with a table', () => {
    const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
    // 不再用“字段未设置”的结构条件：那个把作废的也带进来。
    expect(search(unlinkedHref(link, types, collections, 'en'))).toBe(semanticState('tasks', 'unsourced', 'task.requirement'));
    // 持有方的集合没有表格视图就没有链接。
    expect(unlinkedHref(link, types, [{ name: 'tasks', type: 'task', views: [] }], 'en')).toBeUndefined();
  });

  it('from the list of the uncovered: the relation as the condition, in the first collection of the pointed-to type with a table', () => {
    const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
    const href = search(uncoveredHref(link, requirement, types, collections, 'en')) ?? '';
    expect(href).toContain('/c?col=requirements');
    expect(href).toContain('unreferenced.task.requirement=1');
    expect(buildSearch(unreferencedListState(link, 'requirements'))).toBe('?col=requirements&unreferenced.task.requirement=1');
    // 被指向的类型的集合没有表格视图就没有链接。
    expect(uncoveredHref(link, requirement, types, [{ name: 'requirements', type: 'requirement', views: [] }], 'en')).toBeUndefined();
  });
});

// 同 DO-178C 种子的形状：准则带着判断（字符串字段上标 judgment），用 milestone 指向里程碑；里程碑有状态，准则没有。
const criterion: TypeDef = {
  name: 'criterion',
  label: 'Criterion',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [field('condition', { extensions: { judgment: true } }), field('milestone', { type: 'ref', of: ['milestone'] })],
};
const milestone: TypeDef = {
  name: 'milestone',
  label: 'Milestone',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [field('state', { type: 'enum', values: ['planned', 'reached', 'cancelled'], extensions: { done: ['reached'] } })],
};
const gateTypes = [criterion, milestone];

describe('a matrix over a relation on a type with a judgment field', () => {
  const link = linkOf(view('criterion', 'milestone', 'criterion'), milestone, gateTypes) as MatrixLink;
  // 里程碑都是计划中：CRT-001 查的是计划中（满足），另两条查的是已到达（any 一篇都没有：不满足）。
  const semantics = semanticsOf(
    [
      ['MS-0001', 'milestone', { state: 'planned' }],
      ['CRT-001', 'criterion', { condition: 'all milestone state in planned', milestone: 'MS-0001' }],
      ['CRT-004', 'criterion', { condition: 'any milestone state in reached' }],
      ['CRT-011', 'criterion', { condition: 'any milestone state in reached' }],
    ],
    { 'criterion.milestone': [['CRT-001', 'MS-0001']] },
    gateTypes,
  );

  it('knows the judgment field of the holder, and colours by the verdict with the unmet list from the semantics', () => {
    expect(link.condition).toMatchObject({ name: 'condition', type: 'string' });
    const withList = buildMatrix(
      [doc('MS-0001', 'milestone')],
      link,
      [relation('criterion', 'milestone', 'milestone', { 'MS-0001': ['CRT-001'] })],
      collections,
      semantics,
    );
    expect(withList.judged).toBe(true);
    expect(withList.unmet).toEqual(['CRT-004', 'CRT-011']);
    // 持有方的类型里没有判断字段的关系：按状态着色，顶上没有“不满足”。
    const plain = linkOf(view('task', 'requirement', 'requirement'), task, types) as MatrixLink;
    expect(plain.condition).toBeUndefined();
    expect(
      buildMatrix(
        [doc('T-0001', 'task', { requirement: 'REQ-0001' })],
        plain,
        [relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001'] })],
        collections,
        semanticsOf([['T-0001', 'task', { requirement: 'REQ-0001' }]], { 'task.requirement': [['T-0001', 'REQ-0001']] }),
      ),
    ).toMatchObject({ judged: false, unmet: [] });
  });

  it('colours a cell by the verdict and lists the three in the legend', () => {
    expect(verdictTone('met')).toBe('ok');
    expect(verdictTone('unmet')).toBe('danger');
    expect(verdictTone('unjudged')).toBe('none');
    // 读不到求值的也画成空心。
    expect(verdictTone(undefined)).toBe('none');
    expect(verdictLegend()).toEqual([
      { kind: 'verdict', value: 'met', tone: 'ok' },
      { kind: 'verdict', value: 'unmet', tone: 'danger' },
      { kind: 'verdict', value: 'unjudged', tone: 'none' },
    ]);
  });

  it("lands the list of the unmet in the holder's first collection with a table, the type alone as the condition", () => {
    // 不满足的是持有方自己的判断：条件只写类型，清单落在持有方的集合里，不按行的类型落。
    const tables = [
      { name: 'milestones', type: 'milestone', views: [{ view: 'table', id: 'list', name: 'List', columns: ['id'] }] },
      { name: 'criteria', type: 'criterion', views: [{ view: 'table', id: 'list', name: 'List', columns: ['id'] }] },
    ];
    const href = unmetHref(link, gateTypes, tables, 'en') ?? '';
    expect(href).toContain('/c?col=criteria');
    expect(href).toContain('unmet.criterion=1');
    expect(buildSearch(unmetListState(criterion, 'criteria'))).toBe('?col=criteria&unmet.criterion=1');
    // 持有方的集合没有表格视图就没有链接。
    expect(unmetHref(link, gateTypes, [tables[0]!], 'en')).toBeUndefined();
  });
});

describe('coverage on a matrix', () => {
  const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;

  it('has one meaning: the top number and the row mark read the semantics’ list of what nothing points at', () => {
    // 草稿的任务也算指着它：覆盖只看有没有未作废的文档指过来。
    const index = indexRelation({
      relation: { type: 'task', field: 'requirement', list: false, targetTypes: ['requirement'] },
      groups: [{ id: 'REQ-0001', total: 1, holders: ['T-0001'] }],
      missing: [],
    });
    const model = buildMatrix(
      [doc('REQ-0001', 'requirement'), doc('REQ-0003', 'requirement')],
      link,
      [index],
      collections,
      semanticsOf([['REQ-0001', 'requirement'], ['REQ-0003', 'requirement'], ['T-0001', 'task', { requirement: 'REQ-0001' }]], {
        'task.requirement': [['T-0001', 'REQ-0001']],
      }),
    );
    expect(model.derive).toBe(true);
    expect(model.uncovered).toEqual(['REQ-0003']);
    expect(model.rows.map((row) => row.uncovered)).toEqual([false, true]);
  });

  it('names nothing uncovered on a relation that is not derive', () => {
    // 清单语义层对每条关系都算；界面上只在 trace: derive 的关系上把它叫“未覆盖”。
    const depends = view('task', 'depends', 'task');
    const depLink = linkOf(depends, task, types) as MatrixLink;
    const model = buildMatrix(
      [doc('T-0001', 'task')],
      depLink,
      [relation('task', 'depends', 'task', { 'T-0001': ['T-0002'] })],
      collections,
      semanticsOf([['T-0001', 'task'], ['T-0002', 'task']], { 'task.depends': [['T-0002', 'T-0001']] }),
    );
    expect(model.derive).toBe(false);
    expect(model.uncovered).toEqual([]);
  });
});

describe('the labels of the column heads', () => {
  it('write the common prefix once and only the last segment in each head', () => {
    expect(columnLabels(['TASK-0001', 'TASK-0002', 'TASK-0049'])).toEqual({
      prefix: 'TASK-',
      labels: ['0001', '0002', '0049'],
    });
  });

  it('cut at the last hyphen, so an id with several segments keeps all but the last in the prefix', () => {
    expect(columnLabels(['HLR-SRS-0012', 'HLR-SRS-0003'])).toEqual({
      prefix: 'HLR-SRS-',
      labels: ['0012', '0003'],
    });
  });

  it('write the whole id when the prefixes differ, or there is nothing to cut', () => {
    expect(columnLabels(['HLR-SRS-0001', 'HLR-IF-0002'])).toEqual({ prefix: '', labels: ['HLR-SRS-0001', 'HLR-IF-0002'] });
    expect(columnLabels(['REQ-1', 'T-2'])).toEqual({ prefix: '', labels: ['REQ-1', 'T-2'] });
    expect(columnLabels(['T2', 'T3'])).toEqual({ prefix: '', labels: ['T2', 'T3'] });
    expect(columnLabels(['TASK-', 'TASK-'])).toEqual({ prefix: '', labels: ['TASK-', 'TASK-'] });
    expect(columnLabels([])).toEqual({ prefix: '', labels: [] });
  });
});

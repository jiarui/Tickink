import { describe, expect, it } from 'vitest';
import type { Collection, DocSummary, FieldDef, FieldValue, RelationTrace, TypeDef } from '../api/types';
import { buildSearch } from '../state/listState';
import type { MatrixView } from '../views/config';
import { indexRelation } from './graph';
import {
  buildMatrix,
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
import { uncoveredListState, unmetListState } from './relations';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});

// 同种子的形状：任务落实需求（单个引用）、依赖任务（列表、自指）、和需求互相相关（两头都写了）。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    field('state', {
      type: 'enum',
      values: ['todo', 'doing', 'done'],
      done: ['done'],
      labels: { todo: 'To do', doing: 'Doing', done: 'Done' },
    }),
    field('requirement', { type: 'ref', of: ['requirement'], trace: 'derive' }),
    field('depends', { type: 'refs', trace: 'depends' }),
    field('conflict', { type: 'refs', trace: 'related' }),
    field('linked', { type: 'ref', of: ['requirement'], trace: 'related' }),
  ],
};
const requirement: TypeDef = {
  name: 'requirement',
  label: 'Requirement',
  valid: true,
  issues: [],
  fields: [
    field('state', { type: 'enum', values: ['draft', 'released'], done: ['released'] }),
    field('tasks', { type: 'refs', of: ['task'], trace: 'related' }),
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

// 一条关系的响应：按“被指向的 → 持有方”给，其余照接口的形状。响应里给了 unmet 才带上它。
const relation = (
  holder: string,
  name: string,
  target: string,
  groups: Record<string, string[]>,
  rest: Partial<Pick<RelationTrace, 'unset' | 'uncovered' | 'missing' | 'unmet'>> = {},
): ReturnType<typeof indexRelation> => {
  const trace: RelationTrace = {
    relation: { type: holder, field: name, list: false, targetTypes: [target] },
    groups: Object.entries(groups).map(([id, holders]) => ({ id, total: holders.length, holders })),
    unset: rest.unset ?? [],
    uncovered: rest.uncovered ?? [],
    missing: rest.missing ?? [],
    cycles: [],
  };
  if (rest.unmet !== undefined) trace.unmet = rest.unmet;
  return indexRelation(trace);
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
    const two: TypeDef = { ...task, fields: [...task.fields, field('also', { type: 'ref', of: ['requirement'], trace: 'related' })] };
    const link = linkOf(view('task', 'linked', 'requirement'), two, [two, requirement]);
    expect(link?.relations.map((def) => def.key)).toEqual(['task.linked']);
  });

  it('takes a relation that points at several types with the rows on the pointed-at side only', () => {
    // 任务的事项指向需求和任务两个类型。
    const wide: TypeDef = {
      ...task,
      fields: [...task.fields, field('subject', { type: 'refs', of: ['requirement', 'task'], trace: 'affects' })],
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
    const model = buildMatrix([doc('REQ-0001', 'requirement')], link, [index], collections);
    expect(cellsOf(model.rows[0]!)).toEqual({ 'T-0001': ['T-0001'], 'T-0002': ['T-0002'] });
  });
});

describe('a matrix with the rows on the pointed-at side', () => {
  const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
  const index = relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001', 'T-0002'], 'REQ-0002': ['T-0001'] }, {
    unset: ['T-0003'],
    uncovered: ['REQ-0003'],
    missing: [{ id: 'T-0004', ref: 'REQ-0099' }],
  });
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

  it('marks the rows the engine calls uncovered, and nothing else', () => {
    // REQ-0004 的格子在页面上是空的（指着它的全是作废的任务），但引擎没有把它算进未覆盖：行旗标跟着引擎走。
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
  const index = relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001'] }, {
    unset: ['T-0003'],
    uncovered: ['REQ-0003'],
    missing: [{ id: 'T-0004', ref: 'REQ-0099' }],
  });
  const model = buildMatrix(
    [doc('T-0001', 'task', { requirement: 'REQ-0001' }), doc('T-0003', 'task'), doc('T-0004', 'task')],
    link,
    [index],
    collections,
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
  it('lists what the row points at for a directed relation', () => {
    const link = linkOf(view('task', 'depends', 'task'), task, types) as MatrixLink;
    const index = relation('task', 'depends', 'task', { 'T-0001': ['T-0002', 'T-0003'], 'T-0002': ['T-0001'] });
    const model = buildMatrix([doc('T-0001', 'task'), doc('T-0002', 'task'), doc('T-0003', 'task')], link, [index], collections);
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
    const model = buildMatrix([doc('T-0001', 'task'), doc('T-0002', 'task')], link, [index], collections);
    // 两行互相指向：格子里是写关系的那一篇。
    expect(model.rows.map(cellsOf)).toEqual([{ 'T-0002': ['T-0002'] }, { 'T-0001': ['T-0002'] }]);
  });
});

describe('a matrix over a related relation written on both ends', () => {
  it('reads the cells from both responses', () => {
    const link = linkOf(view('task', 'linked', 'requirement'), task, types) as MatrixLink;
    const own = relation('task', 'linked', 'requirement', { 'REQ-0001': ['T-0001'] }, { missing: [{ id: 'T-0005', ref: 'REQ-0098' }] });
    const theirs = relation('requirement', 'tasks', 'task', { 'T-0002': ['REQ-0002'] }, {
      missing: [{ id: 'REQ-0003', ref: 'T-0099' }],
    });
    const model = buildMatrix([doc('T-0001', 'task'), doc('T-0002', 'task')], link, [own, theirs], collections);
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
    const index = relation('task', 'requirement', 'requirement', {
      'REQ-0001': [...many],
      // REQ-0002 只被最后那一篇指向：它在本页有两个格子，并不掉。
      'REQ-0002': [many[many.length - 1]!],
    });
    const model = buildMatrix([doc('REQ-0001', 'requirement'), doc('REQ-0002', 'requirement')], link, [index], collections);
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
  // 照着需求的样子：发布算做完，作废的不参与判断。
  const withdrawn = field('state', {
    type: 'enum',
    values: ['draft', 'released', 'withdrawn'],
    done: ['released'],
    dropped: ['withdrawn'],
  });

  it('are ok for the values declared done, neutral for the rest, danger outside the value list, hollow without a value', () => {
    expect(toneOf(status, {}, 'done')).toBe('ok');
    expect(toneOf(status, {}, 'todo')).toBe('neutral');
    expect(toneOf(status, {}, 'weird')).toBe('danger');
    expect(toneOf(status, {}, '')).toBe('none');
    // 没有声明 done 的枚举字段都是 neutral。
    expect(toneOf(priority, {}, 'low')).toBe('neutral');
    // 类型没有枚举字段：格子的状态总是空的。
    expect(toneOf(undefined, {}, '')).toBe('none');
  });

  it('dim the values declared dropped: they take no part in the judgments', () => {
    expect(toneOf(withdrawn, {}, 'withdrawn')).toBe('dropped');
    expect(toneOf(withdrawn, {}, 'released')).toBe('ok');
    expect(toneOf(withdrawn, {}, 'draft')).toBe('neutral');
    // 视图配置的颜色仍然优先。
    expect(toneOf(withdrawn, { withdrawn: 'warn' }, 'withdrawn')).toBe('warn');
  });

  it('take the colours of the view first', () => {
    expect(toneOf(status, { todo: 'warn' }, 'todo')).toBe('warn');
    expect(toneOf(status, { todo: 'warn' }, 'done')).toBe('ok');
    expect(toneOf(status, { '': 'accent' }, '')).toBe('accent');
  });

  it('is listed in the legend: every value, and the empty or unknown ones only when they occur', () => {
    expect(legendOf(status, {}, new Set(['todo']))).toEqual([
      { kind: 'value', value: 'todo', tone: 'neutral' },
      { kind: 'value', value: 'doing', tone: 'neutral' },
      { kind: 'value', value: 'done', tone: 'ok' },
    ]);
    expect(legendOf(status, { todo: 'warn' }, new Set(['todo', '', 'weird']))).toEqual([
      { kind: 'value', value: 'todo', tone: 'warn' },
      { kind: 'value', value: 'doing', tone: 'neutral' },
      { kind: 'value', value: 'done', tone: 'ok' },
      { kind: 'none', value: '', tone: 'none' },
      { kind: 'outside', value: '', tone: 'danger' },
    ]);
    // 类型没有枚举字段就没有图例。
    expect(legendOf(undefined, {}, new Set(['x']))).toEqual([]);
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
      folder: undefined,
      sort: [],
      page: 1,
      view: 'list',
    });

  it('from a merged cell: by the field when the rows are pointed at, by id when the rows hold the field', () => {
    const ofTargets = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
    const many = Array.from({ length: columnLimit + 2 }, (_, at) => `T-${String(at + 1).padStart(4, '0')}`);
    const index = relation('task', 'requirement', 'requirement', { 'REQ-0001': many });
    const model = buildMatrix([doc('REQ-0001', 'requirement')], ofTargets, [index], collections);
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
    const byIds = buildMatrix([doc('T-0001', 'task')], ofHolders, [wide], collections);
    expect(byIds.merged).toBe(3);
    expect(byIds.rows[0]?.overflow.size).toBe(3);
    // 只带并进去的那三篇。
    const href = search(mergedHref(byIds, byIds.rows[0]!, ofHolders, types, collections, 'en')) ?? '';
    expect(href).toContain(`in.id=${targets[100]}`);
    expect(href).toContain(`in.id=${targets[102]}`);
    expect(href).not.toContain(`in.id=${targets[0]}`);
    // 没有并的就不用给。
    const narrow = relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001'] });
    const none = buildMatrix([doc('T-0001', 'task')], ofHolders, [narrow], collections);
    expect(mergedHref(none, none.rows[0]!, ofHolders, types, collections, 'en')).toBeUndefined();
  });

  it('from the list of the unlinked: the field unset, in the first collection of the holder type with a table', () => {
    const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
    expect(search(unlinkedHref(link, types, collections, 'en'))).toBe(
      state('tasks', { field: 'requirement', values: [], unset: true }),
    );
    // 持有方的集合没有表格视图就没有链接。
    expect(unlinkedHref(link, types, [{ name: 'tasks', type: 'task', views: [] }], 'en')).toBeUndefined();
  });

  it('from the list of the uncovered: the relation as the condition, in the first collection of the pointed-to type with a table', () => {
    const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;
    const href = search(uncoveredHref(link, requirement, types, collections, 'en')) ?? '';
    expect(href).toContain('/c?col=requirements');
    expect(href).toContain('uncovered.task.requirement=1');
    expect(buildSearch(uncoveredListState(link, 'requirements'))).toBe('?col=requirements&uncovered.task.requirement=1');
    // 被指向的类型的集合没有表格视图就没有链接。
    expect(uncoveredHref(link, requirement, types, [{ name: 'requirements', type: 'requirement', views: [] }], 'en')).toBeUndefined();
  });
});

// 同 DO-178C 种子的形状：准则带着条件，用 milestone 指向里程碑；里程碑有状态，准则没有。
const criterion: TypeDef = {
  name: 'criterion',
  label: 'Criterion',
  valid: true,
  issues: [],
  fields: [field('condition', { type: 'judgment' }), field('milestone', { type: 'ref', of: ['milestone'] })],
};
const milestone: TypeDef = {
  name: 'milestone',
  label: 'Milestone',
  valid: true,
  issues: [],
  fields: [field('state', { type: 'enum', values: ['planned', 'reached', 'cancelled'], done: ['reached'] })],
};

describe('a matrix over a relation on a type with a condition field', () => {
  const link = linkOf(view('criterion', 'milestone', 'criterion'), milestone, [criterion, milestone]) as MatrixLink;

  it('knows the condition field of the holder, and colours by the verdict only when the engine sent unmet', () => {
    expect(link.condition).toMatchObject({ name: 'condition', type: 'judgment' });
    // 响应带了 unmet：按求值着色，顶上的数读它。
    const withList = buildMatrix(
      [doc('MS-0001', 'milestone')],
      link,
      [relation('criterion', 'milestone', 'milestone', { 'MS-0001': ['CRT-001'] }, { unmet: ['CRT-004', 'CRT-011'] })],
      collections,
    );
    expect(withList.judged).toBe(true);
    expect(withList.unmet).toEqual(['CRT-004', 'CRT-011']);
    // 旧引擎不带 unmet：不下判断，照旧按状态着色，顶上没有“不满足”。
    const without = buildMatrix(
      [doc('MS-0001', 'milestone')],
      link,
      [relation('criterion', 'milestone', 'milestone', { 'MS-0001': ['CRT-001'] })],
      collections,
    );
    expect(without.judged).toBe(false);
    expect(without.unmet).toEqual([]);
    // 持有方的类型里没有 condition 字段的关系：响应里有也不读。
    const plain = linkOf(view('task', 'requirement', 'requirement'), task, types) as MatrixLink;
    expect(plain.condition).toBeUndefined();
    expect(
      buildMatrix(
        [doc('T-0001', 'task', { requirement: 'REQ-0001' })],
        plain,
        [relation('task', 'requirement', 'requirement', { 'REQ-0001': ['T-0001'] }, { unmet: ['T-0009'] })],
        collections,
      ).unmet,
    ).toEqual([]);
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
    const href = unmetHref(link, [criterion, milestone], tables, 'en') ?? '';
    expect(href).toContain('/c?col=criteria');
    expect(href).toContain('unmet.criterion=1');
    expect(buildSearch(unmetListState(criterion, 'criteria'))).toBe('?col=criteria&unmet.criterion=1');
    // 持有方的集合没有表格视图就没有链接。
    expect(unmetHref(link, [criterion, milestone], [tables[0]!], 'en')).toBeUndefined();
  });
});

describe('a relation whose edges need qualified holders', () => {
  const trace = (qualified: string[] | undefined, uncoveredValid = true): RelationTrace => {
    const group: RelationTrace['groups'][number] = { id: 'REQ-0001', total: 1, holders: ['T-0001'] };
    if (qualified !== undefined) group.qualified = qualified;
    return {
      relation: { type: 'task', field: 'requirement', list: false, targetTypes: ['requirement'], trace: 'derive' },
      groups: [group],
      unset: [],
      uncovered: uncoveredValid ? ['REQ-0001'] : [],
      uncoveredValid,
      missing: [],
      cycles: [],
    };
  };
  const link = linkOf(view('task', 'requirement', 'task'), requirement, types) as MatrixLink;

  it('marks unqualified holders in cells and remembers the qualified set', () => {
    const model = buildMatrix(
      [doc('REQ-0001', 'requirement')],
      link,
      [indexRelation(trace([]))],
      collections,
    );
    expect(model.covered).toBe(true);
    expect(model.unqualified).toBe(true);
    expect(model.qualified?.size).toBe(0);
    expect(model.uncovered).toEqual(['REQ-0001']);
    expect(model.rows[0]?.uncovered).toBe(true);

    const qualified = buildMatrix(
      [doc('REQ-0001', 'requirement')],
      link,
      [indexRelation(trace(['T-0001']))],
      collections,
    );
    expect(qualified.unqualified).toBe(false);
    expect(qualified.qualified?.has('T-0001')).toBe(true);
    const any = buildMatrix(
      [doc('REQ-0001', 'requirement')],
      link,
      [indexRelation(trace(undefined))],
      collections,
    );
    expect(any.qualified).toBeNull();
    expect(any.unqualified).toBe(false);
  });

  it('hides the coverage judgment when the evidence declaration is invalid', () => {
    const model = buildMatrix(
      [doc('REQ-0001', 'requirement')],
      link,
      [indexRelation(trace(undefined, false))],
      collections,
    );
    expect(model.derive).toBe(true);
    expect(model.covered).toBe(false);
    expect(model.uncovered).toEqual([]);
    expect(model.rows[0]?.uncovered).toBe(false);
  });
});

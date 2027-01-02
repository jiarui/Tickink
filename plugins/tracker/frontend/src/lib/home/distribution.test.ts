import { describe, expect, it } from 'vitest';
import type { Facets, FieldDef, TypeDef } from '../api/types';
import { buildSearch, expandRelative, filterParams } from '../state/listState';
import { cardDistribution, cardDue, homeListState } from './distribution';

// 照种子里带状态的文档的样子：类型启用了 trace/v1，生命周期字段从 done 和 dropped 推出来；到达算做完，取消算作废。
const state: FieldDef = {
  name: 'state',
  type: 'enum',
  required: false,
  label: '状态',
  values: ['planned', 'reached', 'cancelled'],
  labels: { planned: '计划中', reached: '已到达', cancelled: '已取消' },
  extensions: { done: ['reached'], dropped: ['cancelled'] },
};
const stateType: TypeDef = {
  name: 'sample',
  label: '示例',
  valid: true,
  issues: [],
  extensions: { semantics: 'trace/v1' },
  fields: [state, { name: 'title', type: 'string', required: true, label: '标题' }],
};

const tableViews = [
  { view: 'table', id: 'list', name: '列表', columns: ['id', 'title', 'state'] },
];
const sample = { name: 'samples', views: tableViews };

// 照引擎送来的样子（GET /api/collection/facets）：取值按声明顺序，没出现的也在，取值表之外的排在最后。
function facetsOf(field: FieldDef, counts: Record<string, number>, unset = 0): Facets {
  const declared = field.values ?? [];
  const outside = Object.keys(counts).filter((value) => !declared.includes(value));
  return {
    total: unset + Object.values(counts).reduce((sum, n) => sum + n, 0),
    tags: [],
    fields: [
      {
        field: field.name,
        values: [...declared, ...outside].map((value) => ({ value, count: counts[value] ?? 0 })),
        unset,
      },
    ],
  };
}

describe('cardDistribution', () => {
  it('gives nothing without an enum field, a type or the facets', () => {
    const plain: TypeDef = { ...stateType, fields: [stateType.fields[1]] };
    expect(cardDistribution(sample, plain, facetsOf(plain.fields[0], {}), [plain], 'zh-CN')).toBeNull();
    expect(cardDistribution(sample, null, facetsOf(state, { planned: 3 }), [], 'zh-CN')).toBeNull();
    expect(cardDistribution(sample, stateType, null, [stateType], 'zh-CN')).toBeNull();
    expect(cardDistribution(sample, stateType, undefined, [stateType], 'zh-CN')).toBeNull();
  });

  it('gives nothing when the facets carry no distribution of the first enum field', () => {
    // 类型刚改过：这一份聚合还是按旧类型算的，对不上就不猜。
    const stale: Facets = { total: 3, tags: [], fields: [] };
    expect(cardDistribution(sample, stateType, stale, [stateType], 'zh-CN')).toBeNull();
  });

  it('lists the values that occur, in declaration order, with their display names', () => {
    const out = cardDistribution(sample, stateType, facetsOf(state, { reached: 1, planned: 2 }), [stateType], 'zh-CN');
    expect(out?.field).toBe('state');
    expect(out?.values.map((hit) => [hit.value, hit.label, hit.hits])).toEqual([
      ['planned', '计划中', 2],
      ['reached', '已到达', 1],
    ]);
  });

  it('falls back to the value itself when it has no display name', () => {
    const bare: TypeDef = { ...stateType, fields: [{ ...state, labels: undefined }, stateType.fields[1]] };
    const out = cardDistribution(sample, bare, facetsOf(bare.fields[0], { planned: 1 }), [bare], 'zh-CN');
    expect(out?.values[0]?.label).toBe('planned');
  });

  it('leaves out the values outside the value table and the ones that are not set', () => {
    const out = cardDistribution(sample, stateType, facetsOf(state, { planned: 2, weird: 5 }, 4), [stateType], 'zh-CN');
    expect(out?.values.map((hit) => hit.value)).toEqual(['planned']);
    expect(out?.values[0]?.hits).toBe(2);
    expect(out?.dropped).toBeNull();
  });

  it('adds the dropped values up into one hit and lists them no longer on their own', () => {
    const out = cardDistribution(sample, stateType, facetsOf(state, { planned: 2, cancelled: 3 }), [stateType], 'zh-CN');
    expect(out?.values.map((hit) => hit.value)).toEqual(['planned']);
    expect(out?.dropped).toMatchObject({ hits: 3, label: '已取消' });
  });

  it('counts only the dropped values that occur, and names them all when there are several', () => {
    const wide: FieldDef = {
      ...state,
      values: ['open', 'done', 'withdrawn', 'rejected'],
      labels: { open: '打开', done: '完成', withdrawn: '已撤销', rejected: '已拒绝' },
      extensions: { done: ['done'], dropped: ['withdrawn', 'rejected'] },
    };
    const type: TypeDef = { ...stateType, fields: [wide] };
    const out = cardDistribution(sample, type, facetsOf(wide, { open: 1, withdrawn: 2, rejected: 5 }), [type], 'zh-CN');
    expect(out?.dropped).toMatchObject({ hits: 7, label: '已撤销 / 已拒绝' });
    const only = cardDistribution(sample, type, facetsOf(wide, { open: 1, rejected: 4 }), [type], 'zh-CN');
    expect(only?.dropped).toMatchObject({ hits: 4, label: '已拒绝' });
  });

  it('gives no dropped hit when nothing is dropped or the field declares none', () => {
    expect(cardDistribution(sample, stateType, facetsOf(state, { planned: 4 }), [stateType], 'zh-CN')?.dropped).toBeNull();
    const kept: TypeDef = { ...stateType, fields: [{ ...state, extensions: { done: ['reached'] } }, stateType.fields[1]] };
    // 没写 dropped 的类型：作废是个判断，看的是声明，声明了才算。
    expect(cardDistribution(sample, kept, facetsOf(kept.fields[0], { cancelled: 2 }), [kept], 'zh-CN')).toEqual({
      field: 'state',
      values: [{ value: 'cancelled', label: '已取消', hits: 2, href: '/c?col=samples&view=list&in.state=cancelled' }],
      dropped: null,
    });
  });

  it('links every value to the first usable table view with the condition "the field equals it"', () => {
    const views = [
      { view: 'kanban', id: 'board', groupBy: 'state' },
      // 列都不认识：这个表格视图不可用，落到下一个。
      { view: 'table', id: 'broken', columns: ['nope'] },
      { view: 'table', id: 'grid', columns: ['id', 'title'] },
      { view: 'table', id: 'second', columns: ['id'] },
    ];
    const out = cardDistribution({ name: 'samples', views }, stateType, facetsOf(state, { planned: 2, reached: 1 }), [stateType], 'zh-CN');
    expect(out?.values.map((hit) => hit.href)).toEqual([
      '/c?col=samples&view=grid&in.state=planned',
      '/c?col=samples&view=grid&in.state=reached',
    ]);
  });

  it('links the dropped hit with one condition per dropped value that occurs', () => {
    const wide: FieldDef = {
      ...state,
      values: ['open', 'done', 'withdrawn', 'rejected'],
      extensions: { done: ['done'], dropped: ['withdrawn', 'rejected'] },
    };
    const type: TypeDef = { ...stateType, fields: [wide] };
    const out = cardDistribution(sample, type, facetsOf(wide, { open: 1, withdrawn: 2, rejected: 5 }), [type], 'zh-CN');
    expect(out?.dropped?.href).toBe('/c?col=samples&view=list&in.state=withdrawn&in.state=rejected');
    const only = cardDistribution(sample, type, facetsOf(wide, { open: 1, rejected: 4 }), [type], 'zh-CN');
    expect(only?.dropped?.href).toBe('/c?col=samples&view=list&in.state=rejected');
  });

  it('links to the derived table when the configured views have no table, and gives nothing to link when they took its id', () => {
    // 表格对任何范围都在：配置里只有看板时追加一个推出来的表格视图，id 是 table。
    const board = { name: 'samples', views: [{ view: 'kanban', id: 'board', groupBy: 'state' }] };
    const out = cardDistribution(board, stateType, facetsOf(state, { planned: 2, cancelled: 1 }), [stateType], 'zh-CN');
    expect(out?.values.map((hit) => [hit.value, hit.href])).toEqual([['planned', '/c?col=samples&view=table&in.state=planned']]);
    expect(out?.dropped?.href).toBe('/c?col=samples&view=table&in.state=cancelled');
    // 配置里一个可用视图都没有：推出来的表格就是唯一的视图。
    expect(cardDistribution({ name: 'samples', views: [] }, stateType, facetsOf(state, { planned: 2 }), [stateType], 'zh-CN')?.values[0]?.href).toBe(
      '/c?col=samples&view=table&in.state=planned',
    );
    // 配置占了 table 这个 id 又没有表格视图：不追加推出来的那一个，徽章没有链接。
    const taken = { name: 'samples', views: [{ view: 'kanban', id: 'table', groupBy: 'state' }] };
    expect(cardDistribution(taken, stateType, facetsOf(state, { planned: 2 }), [stateType], 'zh-CN')?.values[0]?.href).toBeUndefined();
  });
});

describe('homeListState', () => {
  it('is an empty list state: the facets request carries nothing but the collection', () => {
    const state = homeListState('samples');
    expect(state).toEqual({
      collection: 'samples',
      q: '',
      tags: [],
      conditions: [],
      semantic: [],
      relative: [],
      folder: undefined,
      sort: [],
      page: 1,
    });
    expect(filterParams(state).toString()).toBe('');
    expect(buildSearch(state)).toBe('?col=samples');
  });

  it('carries relative date keywords as keywords, so a link keeps its meaning', () => {
    const state = homeListState('samples', [], [{ kind: 'overdue', field: 'due' }]);
    expect(buildSearch(state)).toBe('?col=samples&overdue.due=1');
    // 发给引擎的查询要按当天的日期展开，这一步不在地址栏上。
    const query = filterParams(expandRelative(state, '2026-12-31'));
    expect(query.get('to.due')).toBe('2026-12-30');
    expect(query.has('overdue.due')).toBe(false);
  });
});

describe('cardDue', () => {
  // 照种子里任务的样子：截止日期上声明了 deadline，状态字段的 done 是 done。
  const due: FieldDef = { name: 'due', type: 'date', required: false, label: '截止日期', extensions: { deadline: true } };
  const taskState: FieldDef = {
    ...state,
    values: ['todo', 'doing', 'done', 'cancelled'],
    labels: { todo: '待办', doing: '进行中', done: '已完成', cancelled: '已取消' },
    extensions: { done: ['done'], dropped: ['cancelled'] },
  };
  const taskType: TypeDef = { ...stateType, fields: [due, taskState, stateType.fields[1]] };

  it('gives nothing without a deadline field or a lifecycle field', () => {
    expect(cardDue(sample, stateType, facetsOf(state, {}), facetsOf(state, {}), [stateType], 'zh-CN')).toEqual([]);
    const noLifecycle: TypeDef = { ...taskType, extensions: {} };
    expect(cardDue(sample, noLifecycle, facetsOf(taskState, {}), facetsOf(taskState, {}), [noLifecycle], 'zh-CN')).toEqual([]);
  });

  it('counts only the documents that are not done or dropped', () => {
    // 逾期的 10 篇里已完成 3、已取消 2：要处理的是 5 篇。没设置状态的也算要处理。
    const overdue: Facets = { total: 10, tags: [], fields: [{ field: 'state', values: [{ value: 'todo', count: 4 }, { value: 'done', count: 3 }, { value: 'cancelled', count: 2 }, { value: 'doing', count: 1 }], unset: 0 }] };
    const week: Facets = { ...facetsOf(taskState, { todo: 2, done: 1 }) };
    const out = cardDue(sample, taskType, overdue, week, [taskType], 'zh-CN');
    expect(out.map((item) => [item.kind, item.hits])).toEqual([
      ['overdue', 5],
      ['week', 2],
    ]);
  });

  it('leaves out whichever facets have not arrived', () => {
    const facets = facetsOf(taskState, { todo: 3 });
    expect(cardDue(sample, taskType, facets, undefined, [taskType], 'zh-CN').map((item) => item.kind)).toEqual(['overdue']);
    expect(cardDue(sample, taskType, null, facets, [taskType], 'zh-CN').map((item) => item.kind)).toEqual(['week']);
    expect(cardDue(sample, taskType, undefined, undefined, [taskType], 'zh-CN')).toEqual([]);
  });

  it('gives nothing for a facets response that does not carry the lifecycle field', () => {
    const stale: Facets = { total: 3, tags: [], fields: [] };
    expect(cardDue(sample, taskType, stale, stale, [taskType], 'zh-CN')).toEqual([]);
  });

  it('links each hit to the first table view with the keyword, not with expanded dates', () => {
    const facets = facetsOf(taskState, { todo: 3 });
    const out = cardDue(sample, taskType, facets, facets, [taskType], 'zh-CN');
    expect(out.map((item) => [item.kind, item.href])).toEqual([
      ['overdue', '/c?col=samples&view=list&overdue.due=1'],
      ['week', '/c?col=samples&view=list&week.due=1'],
    ]);
  });

  it('links to the derived table when the configured views have no table', () => {
    const board = { name: 'samples', views: [{ view: 'kanban', id: 'board', groupBy: 'state' }] };
    const facets = facetsOf(taskState, { todo: 3 });
    expect(cardDue(board, taskType, facets, facets, [taskType], 'zh-CN').map((item) => item.href)).toEqual([
      '/c?col=samples&view=table&overdue.due=1',
      '/c?col=samples&view=table&week.due=1',
    ]);
  });
});

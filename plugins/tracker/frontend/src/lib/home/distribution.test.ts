import { describe, expect, it } from 'vitest';
import type { Facets, FieldDef, TypeDef } from '../api/types';
import { buildQuery, buildSearch } from '../state/listState';
import { cardDistribution, homeListState } from './distribution';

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

  it('gives the badges without links when the collection has no usable table view', () => {
    const board = { name: 'samples', views: [{ view: 'kanban', id: 'board', groupBy: 'state' }] };
    const out = cardDistribution(board, stateType, facetsOf(state, { planned: 2, cancelled: 1 }), [stateType], 'zh-CN');
    expect(out?.values.map((hit) => [hit.value, hit.href])).toEqual([['planned', undefined]]);
    expect(out?.dropped?.href).toBeUndefined();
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
      folder: undefined,
      sort: [],
      page: 1,
    });
    expect(buildQuery(state).toString()).toBe('name=samples');
    expect(buildSearch(state)).toBe('?col=samples');
  });
});

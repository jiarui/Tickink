import { describe, expect, it } from 'vitest';
import type { DocSummary, Facets, FieldDef, TypeDef } from '../api/types';
import {
  blockedOf,
  countOf,
  distributionOf,
  facetsOf,
  isUncovered,
  mergeFacets,
  progressOf,
} from './judgments';
import type { GroupData, TraceGroup } from './relations';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const type = (name: string, fields: FieldDef[]): TypeDef => ({ name, label: name, valid: true, issues: [], fields });

// 形状照着种子：任务的状态里只有“已完成”算做完。
const task = type('task', [
  field('state', { type: 'enum', values: ['todo', 'doing', 'done'], done: ['done'] }),
  field('priority', { type: 'enum', values: ['low', 'high'] }),
]);
const milestone = type('milestone', [field('title', { required: true })]);
// 声明了 done 但一个取值都不算做完。
const never = type('never', [field('state', { type: 'enum', values: ['open'], done: [] })]);

const doc = (id: string, fields: Record<string, string>): DocSummary => ({
  id,
  rev: '',
  collection: 'tasks',
  folder: '',
  path: id + '.md',
  type: 'task',
  title: id,
  tags: [],
  fields,
  editable: true,
  configError: false,
  hasErrors: false,
  issues: [],
});

const facet = (field: string, values: [string, number][], unset = 0): Facets => ({
  total: values.reduce((sum, [, count]) => sum + count, 0) + unset,
  tags: [],
  fields: [{ field, values: values.map(([value, count]) => ({ value, count })), unset }],
});

const data = (items: DocSummary[], total = items.length, facets: Facets | null = null): GroupData => ({
  items,
  total,
  facets,
  missing: [],
});

const group = (partial: Partial<TraceGroup>): TraceGroup => ({
  key: 'g',
  side: 'downstream',
  field: null,
  holderType: null,
  targetType: task,
  ids: null,
  collections: [],
  queries: null,
  children: false,
  create: 'none',
  ...partial,
});
const depends = field('depends', { type: 'refs', trace: 'depends' });
const implements_ = field('requirement', { type: 'ref', trace: 'derive' });

describe('progress', () => {
  it('counts the documents in a done value over the whole group, from the facets', () => {
    expect(progressOf(task, data([], 3, facet('state', [['todo', 1], ['doing', 1], ['done', 1]])))).toEqual({
      done: 1,
      total: 3,
    });
    // 没有设置状态的也算在总数里。
    expect(progressOf(task, data([], 3, facet('state', [['done', 2]], 1)))).toEqual({ done: 2, total: 3 });
  });

  it('is computed from the fetched documents when there are no facets and they all fit on one page', () => {
    const items = [doc('T-0001', { state: 'done' }), doc('T-0002', { state: 'doing' }), doc('T-0003', {})];
    expect(progressOf(task, data(items))).toEqual({ done: 1, total: 3 });
  });

  it('is unknown when the page does not hold the whole group and there are no facets', () => {
    expect(progressOf(task, data([doc('T-0001', { state: 'done' })], 60))).toBeUndefined();
  });

  it('needs done on the first enum field: values are the user\'s, nobody can tell which ones count', () => {
    // 没有枚举字段。
    expect(progressOf(milestone, data([doc('M-0001', {})]))).toBeUndefined();
    // 第一个枚举字段没有声明 done：第二个声明了也不算，分布看的是第一个。
    const secondOnly = type('x', [
      field('state', { type: 'enum', values: ['a', 'b'] }),
      field('kind', { type: 'enum', values: ['u', 'v'], done: ['u'] }),
    ]);
    expect(progressOf(secondOnly, data([doc('X-1', { state: 'a' })]))).toBeUndefined();
    // 类型读不到。
    expect(progressOf(null, data([]))).toBeUndefined();
  });

  it('is zero over everything when done is declared but empty', () => {
    expect(progressOf(never, data([doc('N-1', { state: 'open' })]))).toEqual({ done: 0, total: 1 });
  });

  it('only counts values that are done, not ones that merely look finished', () => {
    // 取值表之外的取值（手写进去的）不算做完。
    const items = [doc('T-0001', { state: 'Done' }), doc('T-0002', { state: 'done' })];
    expect(progressOf(task, data(items))).toEqual({ done: 1, total: 2 });
  });
});

describe('uncovered', () => {
  it('is an empty downstream of a derive relation', () => {
    expect(isUncovered(group({ side: 'downstream', field: implements_ }), data([]))).toBe(true);
  });

  it('is not judged for any other relation, or for a group that has documents', () => {
    // 有任务的就不是未覆盖。
    expect(isUncovered(group({ side: 'downstream', field: implements_ }), data([doc('T-0001', {})]))).toBe(false);
    // 没有声明成 derive 的关系：空的下游只是空的。
    expect(isUncovered(group({ side: 'downstream', field: field('project', { type: 'ref' }) }), data([]))).toBe(false);
    // 上游为空不是未覆盖。
    expect(isUncovered(group({ side: 'upstream', field: implements_ }), data([]))).toBe(false);
    // 子项和文件夹里的上级没有字段。
    expect(isUncovered(group({ children: true }), data([]))).toBe(false);
  });
});

describe('blocked', () => {
  it('counts the upstream documents of a depends relation that are not done', () => {
    const upstream = group({ side: 'upstream', field: depends });
    expect(blockedOf(upstream, task, data([], 2, facet('state', [['todo', 1], ['doing', 1]])))).toBe(2);
    expect(blockedOf(upstream, task, data([doc('T-0001', { state: 'done' })]))).toBe(0);
    // 没有设置状态的依赖也算没做完。
    expect(blockedOf(upstream, task, data([doc('T-0001', {})]))).toBe(1);
  });

  it('is not judged without the declaration or outside a depends upstream', () => {
    // 目标的第一个枚举字段没有声明 done：只给分布。
    const milestoneGroup = group({ side: 'upstream', field: depends, targetType: milestone });
    expect(blockedOf(milestoneGroup, milestone, data([]))).toBeUndefined();
    // 下游的 depends（被依赖）不是阻塞。
    expect(
      blockedOf(group({ side: 'downstream', field: depends }), task, data([doc('T-0001', { state: 'todo' })])),
    ).toBeUndefined();
    // 别种关系的上游。
    expect(blockedOf(group({ side: 'upstream', field: implements_ }), task, data([doc('T-0001', {})]))).toBeUndefined();
  });
});

describe('the shape of the counts', () => {
  it('reads the count of one value', () => {
    const facets = facet('state', [['todo', 2]]);
    expect(countOf(facets, 'state', 'todo')).toBe(2);
    expect(countOf(facets, 'state', 'done')).toBe(0);
    expect(countOf(null, 'state', 'todo')).toBe(0);
    expect(distributionOf(task)?.name).toBe('state');
    expect(distributionOf(milestone)).toBeUndefined();
  });

  it('builds the same facets from documents that the engine would: declared order, extras last, unset counted', () => {
    const items = [doc('T-0001', { state: 'done' }), doc('T-0002', { state: 'doing' }), doc('T-0003', { state: 'weird' }), doc('T-0004', {})];
    expect(facetsOf(items, task)).toEqual({
      total: 4,
      tags: [],
      fields: [
        { field: 'state', values: [{ value: 'todo', count: 0 }, { value: 'doing', count: 1 }, { value: 'done', count: 1 }, { value: 'weird', count: 1 }], unset: 1 },
        { field: 'priority', values: [{ value: 'low', count: 0 }, { value: 'high', count: 0 }], unset: 4 },
      ],
    });
    expect(facetsOf(items, null)).toBeNull();
  });

  it('merges facets from several batches or collections', () => {
    expect(mergeFacets([null, null])).toBeNull();
    expect(mergeFacets([null, facet('state', [['done', 1]])])).toEqual(facet('state', [['done', 1]]));
    expect(
      mergeFacets([facet('state', [['todo', 1], ['done', 1]], 1), facet('state', [['done', 2]], 2)]),
    ).toEqual({
      total: 7,
      tags: [],
      fields: [{ field: 'state', values: [{ value: 'todo', count: 1 }, { value: 'done', count: 3 }], unset: 3 }],
    });
  });
});

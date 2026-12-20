import { describe, expect, it } from 'vitest';
import type { FieldDef, FieldFacet, TraceGroup, TypeDef } from '../api/types';
import { blockedOf, countOf, cycleOf, distributionOf, isUncovered, progressOf } from './judgments';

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

const facet = (name: string, values: [string, number][], unset = 0): FieldFacet => ({
  field: name,
  values: values.map(([value, count]) => ({ value, count })),
  unset,
});

// 照引擎送来的样子搭一组：默认是任务这个类型的下游。
const group = (partial: Partial<TraceGroup> = {}): TraceGroup => ({
  key: 'g',
  side: 'downstream',
  kind: 'field',
  holderType: 'task',
  field: 'x',
  targetType: 'task',
  collections: [],
  inbound: [],
  ids: null,
  total: 0,
  items: [],
  distribution: null,
  missing: [],
  ...partial,
});
// 一组有三篇，分布给了。
const full = (partial: Partial<TraceGroup> = {}): TraceGroup =>
  group({ total: 3, distribution: facet('state', [['todo', 1], ['doing', 1], ['done', 1]]), ...partial });
const depends = field('depends', { type: 'refs', trace: 'depends' });
const implements_ = field('requirement', { type: 'ref', trace: 'derive' });

describe('progress', () => {
  it('counts the documents in a done value over the whole group, from the distribution', () => {
    expect(progressOf(task, full())).toEqual({ done: 1, total: 3 });
    // 没有设置状态的也算在总数里。
    expect(progressOf(task, full({ distribution: facet('state', [['done', 2]], 1) }))).toEqual({ done: 2, total: 3 });
    // 分布是引擎按整组算的：组大到要翻页，比例照样是对的。
    expect(progressOf(task, full({ total: 60 }))).toEqual({ done: 1, total: 60 });
  });

  it('needs done on the first enum field: values are the user\'s, nobody can tell which ones count', () => {
    // 没有枚举字段。
    expect(progressOf(milestone, group())).toBeUndefined();
    // 第一个枚举字段没有声明 done：第二个声明了也不算，分布看的是第一个。
    const secondOnly = type('x', [
      field('state', { type: 'enum', values: ['a', 'b'] }),
      field('kind', { type: 'enum', values: ['u', 'v'], done: ['u'] }),
    ]);
    expect(progressOf(secondOnly, group({ distribution: facet('state', [['a', 1]]) }))).toBeUndefined();
    // 类型读不到。
    expect(progressOf(null, full())).toBeUndefined();
    // 接口没有给分布（列的类型没有枚举字段），或者给的分布不是这个字段的：不猜。
    expect(progressOf(task, group({ total: 3 }))).toBeUndefined();
    expect(progressOf(task, group({ total: 3, distribution: facet('priority', [['low', 3]]) }))).toBeUndefined();
  });

  it('is zero over everything when done is declared but empty', () => {
    expect(progressOf(never, group({ total: 1, distribution: facet('state', [['open', 1]]) }))).toEqual({ done: 0, total: 1 });
  });

  it('only counts values that are done, not ones that merely look finished', () => {
    // 取值表之外的取值（手写进去的）不算做完。
    expect(progressOf(task, group({ total: 2, distribution: facet('state', [['Done', 1], ['done', 1]]) }))).toEqual({
      done: 1,
      total: 2,
    });
  });
});

describe('uncovered', () => {
  it('is an empty downstream of a derive relation', () => {
    expect(isUncovered(group({ field: 'requirement' }), implements_)).toBe(true);
  });

  it('is not judged for any other relation, or for a group that has documents', () => {
    // 有任务的就不是未覆盖。
    expect(isUncovered(group({ field: 'requirement', total: 1 }), implements_)).toBe(false);
    // 没有声明成 derive 的关系：空的下游只是空的。
    expect(isUncovered(group(), field('project', { type: 'ref' }))).toBe(false);
    // 上游为空不是未覆盖。
    expect(isUncovered(group({ side: 'upstream', field: 'requirement' }), implements_)).toBe(false);
    // 子项和文件夹里的上级没有字段。
    expect(isUncovered(group({ kind: 'children', field: '' }), null)).toBe(false);
  });
});

describe('blocked', () => {
  // 任务依赖任务的上游；extra 给篇数和分布。
  const upstream = (target: TypeDef, extra: Partial<TraceGroup> = {}): TraceGroup =>
    group({ ...extra, side: 'upstream', field: 'depends', targetType: target.name });

  it('counts the upstream documents of a depends relation that are not done', () => {
    expect(blockedOf(upstream(task, full()), depends, task)).toBe(2);
    expect(blockedOf(upstream(task, { total: 1, distribution: facet('state', [['done', 1]]) }), depends, task)).toBe(0);
    // 没有设置状态的依赖也算没做完。
    expect(blockedOf(upstream(task, { total: 1, distribution: facet('state', [], 1) }), depends, task)).toBe(1);
    // 接口没有给分布时不判。
    expect(blockedOf(upstream(task, { total: 1 }), depends, task)).toBeUndefined();
  });

  it('is not judged without the declaration or outside a depends upstream', () => {
    // 目标的第一个枚举字段没有声明 done：只给分布。
    expect(blockedOf(upstream(milestone, { total: 3 }), depends, milestone)).toBeUndefined();
    // 下游的 depends（被依赖）不是阻塞。
    expect(blockedOf(group({ side: 'downstream', field: 'depends' }), depends, task)).toBeUndefined();
    // 别的关系的上游。
    expect(blockedOf(group({ side: 'upstream', field: 'requirement' }), implements_, task)).toBeUndefined();
  });
});

describe('the dependency cycle', () => {
  const cycle = { members: ['T-0001', 'T-0004'], path: ['T-0001', 'T-0004', 'T-0001'] };

  it('is the one the engine hung on a depends upstream, and nothing elsewhere', () => {
    expect(cycleOf(group({ side: 'upstream', field: 'depends', cycle }), depends)).toEqual(cycle);
    // 不在环上。
    expect(cycleOf(group({ side: 'upstream', field: 'depends' }), depends)).toBeUndefined();
    // 别的关系、别的方向，哪怕接口带着环也不读。
    expect(cycleOf(group({ side: 'upstream', field: 'requirement', cycle }), implements_)).toBeUndefined();
    expect(cycleOf(group({ side: 'downstream', field: 'depends', cycle }), depends)).toBeUndefined();
  });
});

describe('the shape of the counts', () => {
  it('reads the count of one value', () => {
    const state = facet('state', [['todo', 2]]);
    expect(countOf(state, 'todo')).toBe(2);
    expect(countOf(state, 'done')).toBe(0);
    expect(countOf(null, 'todo')).toBe(0);
    expect(distributionOf(task)?.name).toBe('state');
    expect(distributionOf(milestone)).toBeUndefined();
  });
});

import { describe, expect, it } from 'vitest';
import type { FieldDef, FieldFacet, TraceGroup, TypeDef } from '../api/types';
import type { GroupSemantics } from '../semantics/evaluate';
import {
  arrivalOf,
  blockedOf,
  judgmentFieldOf,
  countOf,
  cycleOf,
  droppedOf,
  isDropped,
  isUncovered,
  isUnsourced,
  judgedOf,
  lifecycleFieldOf,
  lifecycleOfFields,
  overlapOf,
  pendingOf,
  progressOf,
  verdictOf,
} from './judgments';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
// 启用了 trace/v1 的类型：声明都写在 extensions 里，照接口下发的样子。
const type = (name: string, fields: FieldDef[], extensions: { semantics?: string } = { semantics: 'trace/v1' }): TypeDef => ({
  name,
  label: name,
  valid: true,
  issues: [],
  fields,
  extensions,
});

// 形状照着种子：任务的状态里只有“已完成”算做完。生命周期字段是语义层从 done 和 dropped 推出来的，不是声明。
const task = type('task', [
  field('state', { type: 'enum', values: ['todo', 'doing', 'done'], extensions: { done: ['done'] } }),
  field('priority', { type: 'enum', values: ['low', 'high'] }),
]);
const milestone = type('milestone', [field('title', { required: true })]);
// 照着种子里需求的样子：发布算做完，作废的需求不参与判断。
const withdrawn = type('req', [
  field('state', { type: 'enum', values: ['draft', 'released', 'withdrawn'], extensions: { done: ['released'], dropped: ['withdrawn'] } }),
]);

const facet = (name: string, values: [string, number][], unset = 0): FieldFacet => ({
  field: name,
  values: values.map(([value, count]) => ({ value, count })),
  unset,
});

// 语义层给一组的结论：默认是什么判断都没有的空组。
const semantics = (partial: Partial<GroupSemantics> = {}): GroupSemantics => ({
  total: 0,
  nonDropped: 0,
  lifecycleDistribution: null,
  progress: [],
  uncovered: false,
  unsourced: false,
  ...partial,
});

// 引擎给的一组的结构，默认是任务这个类型的、按条件取的下游组。
const group = (partial: Partial<TraceGroup> = {}): TraceGroup => ({
  key: 'g',
  side: 'downstream',
  kind: 'field',
  holderType: 'task',
  field: 'x',
  targetTypes: ['task'],
  collections: [],
  inbound: [],
  ids: null,
  total: 0,
  items: [],
  missing: [],
  ...partial,
});

describe('the lifecycle field', () => {
  it('is derived from done and dropped, never one picked here by order or by name', () => {
    expect(lifecycleFieldOf(task)?.name).toBe('state');
    // 没有生命周期字段的类型：一个枚举字段都没有。
    expect(lifecycleFieldOf(milestone)).toBeUndefined();
    expect(lifecycleFieldOf(null)).toBeUndefined();
    // 位置不说明任何事：写了 done 的那个枚举字段就是它，哪怕它声明在后面。
    const late = type('late', [
      field('kind', { type: 'enum', values: ['a'] }),
      field('state', { type: 'enum', values: ['x', 'y'], extensions: { done: ['y'] } }),
    ]);
    expect(lifecycleFieldOf(late)?.name).toBe('state');
    // 没启用 trace/v1 的类型什么都不推：哪怕字段上写着 done。
    const plain = type('plain', [field('state', { type: 'enum', values: ['x'], extensions: { done: ['x'] } })], {});
    expect(lifecycleFieldOf(plain)).toBeUndefined();
  });

  it('takes the lifecycle value of the whole document’s fields', () => {
    expect(lifecycleOfFields(withdrawn, { state: 'withdrawn' })).toBe('withdrawn');
    // 没写、写的不是字符串、类型没有生命周期字段，都是没有状态。
    expect(lifecycleOfFields(withdrawn, {})).toBe('');
    expect(lifecycleOfFields(withdrawn, { state: 3 })).toBe('');
    expect(lifecycleOfFields(milestone, { title: 'x' })).toBe('');
  });
});

describe('dropped', () => {
  it('reads the value against the lifecycle field’s dropped declaration', () => {
    expect(isDropped('withdrawn', withdrawn)).toBe(true);
    expect(isDropped('draft', withdrawn)).toBe(false);
    // 没有值的和类型没声明 dropped 的都不算。
    expect(isDropped('', withdrawn)).toBe(false);
    expect(isDropped('withdrawn', task)).toBe(false);
    expect(isDropped('withdrawn', null)).toBe(false);
  });

  it('counts the dropped documents of a group from the distribution', () => {
    // 这一个是统计：语义层只给分布，篇数在这里数。
    expect(droppedOf(withdrawn, semantics({ total: 3, lifecycleDistribution: facet('state', [['withdrawn', 1], ['draft', 2]]) }))).toBe(1);
    expect(droppedOf(withdrawn, semantics({ total: 2, lifecycleDistribution: facet('state', [['draft', 2]]) }))).toBe(0);
    // 类型没有声明 dropped。
    expect(droppedOf(task, semantics({ lifecycleDistribution: facet('state', [['todo', 1]]) }))).toBe(0);
    // 分布对不上时不猜。
    expect(droppedOf(withdrawn, semantics({ lifecycleDistribution: facet('priority', [['low', 1]]) }))).toBe(0);
    // 结论还没到。
    expect(droppedOf(withdrawn, undefined)).toBe(0);
  });
});

describe('the shape of the counts', () => {
  it('reads the count of one value', () => {
    const state = facet('state', [['todo', 2]]);
    expect(countOf(state, 'todo')).toBe(2);
    expect(countOf(state, 'done')).toBe(0);
    expect(countOf(null, 'todo')).toBe(0);
  });
});

// 下面几样判断都是语义层算好挂在组的结论上的：这里只读，不再按类型声明和分布自己推一遍。
describe('the judgments the semantics hung on a group', () => {
  it('progress: one line per enum field that declares done, in the order the fields are declared', () => {
    const progress = [
      { field: 'result', done: 1, total: 2 },
      { field: 'state', done: 0, total: 2 },
    ];
    expect(progressOf(semantics({ total: 2, progress }))).toEqual(progress);
    // 空的组、列的文档来自好几个类型时语义层给空的；结论没到也是空的。
    expect(progressOf(semantics())).toEqual([]);
    expect(progressOf(undefined)).toEqual([]);
  });

  it('uncovered and unsourced: read what the semantics decided, nothing is re-derived from the counts', () => {
    expect(isUncovered(semantics({ uncovered: true }))).toBe(true);
    // 语义层没说就是没有：哪怕组是空的、或者总数对得上，这里也不替它下判断。
    expect(isUncovered(semantics({ total: 0, nonDropped: 0 }))).toBe(false);
    expect(isUncovered(semantics({ total: 2, nonDropped: 0 }))).toBe(false);
    expect(isUncovered(undefined)).toBe(false);
    expect(isUnsourced(semantics({ unsourced: true }))).toBe(true);
    expect(isUnsourced(undefined)).toBe(false);
  });

  it('blocked and pending: the count the semantics hung, and nothing where it did not judge', () => {
    expect(blockedOf(semantics({ blocked: 2 }))).toBe(2);
    expect(blockedOf(semantics({ blocked: 0 }))).toBe(0);
    // 不是 depends 的上游、或者列的类型没有写 done：语义层不给这一项，不判。
    expect(blockedOf(semantics())).toBeUndefined();
    expect(blockedOf(undefined)).toBeUndefined();
    expect(pendingOf(semantics({ pending: 1 }))).toBe(1);
    expect(pendingOf(semantics())).toBeUndefined();
  });

  it('overlap: only where the semantics counted, wherever the field declares independence', () => {
    expect(overlapOf(semantics({ overlap: 2 }))).toBe(2);
    expect(overlapOf(semantics({ overlap: 0 }))).toBe(0);
    // 字段没有声明 independent：结论上没有这一项。
    expect(overlapOf(semantics())).toBeUndefined();
  });

  it('the dependency cycle: the one the semantics hung on the group, and nothing elsewhere', () => {
    const cycle = { members: ['T-0001', 'T-0004'], path: ['T-0001', 'T-0004', 'T-0001'], file: 'tasks/T-0001.md', line: 4 };
    expect(cycleOf(semantics({ cycle }))).toEqual(cycle);
    expect(cycleOf(semantics())).toBeUndefined();
  });
});

describe('the verdict of a judgment', () => {
  it('reads the three results, and nothing from a document that carries none', () => {
    const judgment = (met: boolean | null) => ({ met, total: 2, hit: met === true ? 2 : met === false ? 1 : 0 });
    expect(verdictOf(judgment(true))).toBe('met');
    expect(verdictOf(judgment(false))).toBe('unmet');
    expect(verdictOf(judgment(null))).toBe('unjudged');
    // 类型里没有（或有多个）判断字段的文档没有这一项。
    expect(verdictOf(undefined)).toBeUndefined();
  });

  it('takes the judged counts only from a field group listed by condition', () => {
    const judged = { met: 1, unmet: 2, unjudged: 3 };
    expect(judgedOf(group(), semantics({ judged }))).toEqual(judged);
    // 按编号取的组（上游、相关自己这一头）没有。
    expect(judgedOf(group({ ids: ['CRT-0001'] }), semantics({ judged }))).toBeUndefined();
    // 文件夹里的子项没有。
    expect(judgedOf(group({ kind: 'children', field: '' }), semantics({ judged }))).toBeUndefined();
    // 持有方的类型里没有判断字段、或者结论还没到。
    expect(judgedOf(group(), semantics())).toBeUndefined();
    expect(judgedOf(group(), undefined)).toBeUndefined();
  });

  it('takes the single judgment field of a type, and fails closed on more than one', () => {
    const one = type('gate', [
      field('cond', { extensions: { judgment: true } }),
      field('state', { type: 'enum', values: ['a'] }),
    ]);
    const two = type('double', [field('cond', { extensions: { judgment: true } }), field('also', { extensions: { judgment: true } })]);
    expect(judgmentFieldOf(one)?.name).toBe('cond');
    expect(judgmentFieldOf(two)).toBeUndefined();
    expect(judgmentFieldOf(task)).toBeUndefined();
    expect(judgmentFieldOf(null)).toBeUndefined();
    expect(judgmentFieldOf(undefined)).toBeUndefined();
    // 没启用 trace/v1 的类型上标了 judgment 也不算。
    const plain = type('plain', [field('cond', { extensions: { judgment: true } })], {});
    expect(judgmentFieldOf(plain)).toBeUndefined();
  });
});

describe('the arrival of a document', () => {
  it('reads the reason out of the three counts, and keeps what cannot be judged apart from what is unmet', () => {
    // 没有这一项：这一篇不是准则指着的目标，或者它作废了。
    expect(arrivalOf(undefined)).toBeUndefined();
    expect(arrivalOf({ reached: true, total: 3, met: 3, unjudged: 0 })).toEqual({ reached: true, none: false, unmet: 0, unjudged: 0 });
    // 一条准则都没有。
    expect(arrivalOf({ reached: false, total: 0, met: 0, unjudged: 0 })).toEqual({ reached: false, none: true, unmet: 0, unjudged: 0 });
    // 四条里满足一条、判不了一篇，其余两条不满足：判不了的不算进不满足里。
    expect(arrivalOf({ reached: false, total: 4, met: 1, unjudged: 1 })).toEqual({ reached: false, none: false, unmet: 2, unjudged: 1 });
  });
});

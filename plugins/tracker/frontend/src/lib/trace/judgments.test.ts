import { describe, expect, it } from 'vitest';
import type { FieldDef, FieldFacet, TraceGroup, TraceRow, TypeDef } from '../api/types';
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
const type = (name: string, fields: FieldDef[]): TypeDef => ({ name, label: name, valid: true, issues: [], fields });

// 形状照着种子：任务的状态里只有“已完成”算做完。role 是引擎推出来、经接口下发的，不是声明。
const task = type('task', [
  field('state', { type: 'enum', role: 'lifecycle', values: ['todo', 'doing', 'done'], done: ['done'] }),
  field('priority', { type: 'enum', values: ['low', 'high'] }),
]);
const milestone = type('milestone', [field('title', { required: true })]);
// 照着种子里需求的样子：发布算做完，作废的需求不参与判断。
const withdrawn = type('req', [
  field('state', {
    type: 'enum',
    role: 'lifecycle',
    values: ['draft', 'released', 'withdrawn'],
    done: ['released'],
    dropped: ['withdrawn'],
  }),
]);

const facet = (name: string, values: [string, number][], unset = 0): FieldFacet => ({
  field: name,
  values: values.map(([value, count]) => ({ value, count })),
  unset,
});

// 照引擎送来的样子搭一组：默认是任务这个类型的下游。判断那几样引擎没算的都是零值。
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
  nonDropped: 0,
  items: [],
  lifecycleDistribution: null,
  missing: [],
  progress: [],
  uncovered: false,
  unsourced: false,
  ...partial,
});

describe('the lifecycle field', () => {
  it('is the field the engine marked, never one picked here by order or by name', () => {
    expect(lifecycleFieldOf(task)?.name).toBe('state');
    // 没有生命周期字段的类型。
    expect(lifecycleFieldOf(milestone)).toBeUndefined();
    expect(lifecycleFieldOf(null)).toBeUndefined();
    // 位置不说明任何事：标在后声明的字段上就是它。
    const late = type('late', [
      field('kind', { type: 'enum', values: ['a'] }),
      field('state', { type: 'enum', role: 'lifecycle', values: ['x', 'y'] }),
    ]);
    expect(lifecycleFieldOf(late)?.name).toBe('state');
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
    // 这一个是统计：引擎只给分布，篇数在这里数。
    expect(
      droppedOf(withdrawn, group({ total: 3, lifecycleDistribution: facet('state', [['withdrawn', 1], ['draft', 2]]) })),
    ).toBe(1);
    expect(droppedOf(withdrawn, group({ total: 2, lifecycleDistribution: facet('state', [['draft', 2]]) }))).toBe(0);
    // 类型没有声明 dropped。
    expect(droppedOf(task, group({ lifecycleDistribution: facet('state', [['todo', 1]]) }))).toBe(0);
    // 分布对不上时不猜。
    expect(droppedOf(withdrawn, group({ lifecycleDistribution: facet('priority', [['low', 1]]) }))).toBe(0);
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

// 下面几样判断都是引擎读的时候算好挂在组上的：这里只读，不再按类型声明和分布自己推一遍。
describe('the judgments the engine hung on a group', () => {
  it('progress: one line per enum field that declares done, in the order the fields are declared', () => {
    const progress = [
      { field: 'result', done: 1, total: 2 },
      { field: 'state', done: 0, total: 2 },
    ];
    expect(progressOf(group({ total: 2, progress }))).toEqual(progress);
    // 空的组、列的文档来自好几个类型时引擎给空的。
    expect(progressOf(group())).toEqual([]);
  });

  it('uncovered and unsourced: read what the engine decided, nothing is re-derived from the counts', () => {
    expect(isUncovered(group({ uncovered: true }))).toBe(true);
    // 引擎没说就是没有：哪怕组是空的、或者总数对得上，这里也不替它下判断。
    expect(isUncovered(group({ total: 0, nonDropped: 0 }))).toBe(false);
    expect(isUncovered(group({ total: 2, nonDropped: 0 }))).toBe(false);
    expect(isUnsourced(group({ side: 'upstream', ids: [], unsourced: true }))).toBe(true);
    // 写了编号但找不到是断链，引擎不算无来源。
    expect(isUnsourced(group({ side: 'upstream', ids: ['X-0001'], missing: ['X-0001'] }))).toBe(false);
  });

  it('blocked and pending: the count the engine hung, and nothing where it did not judge', () => {
    expect(blockedOf(group({ side: 'upstream', blocked: 2 }))).toBe(2);
    expect(blockedOf(group({ side: 'upstream', blocked: 0 }))).toBe(0);
    // 不是 depends 的上游、或者列的类型没有写 done：引擎不带这一项，不判。
    expect(blockedOf(group({ side: 'upstream' }))).toBeUndefined();
    expect(pendingOf(group({ pending: 1 }))).toBe(1);
    expect(pendingOf(group())).toBeUndefined();
  });

  it('overlap: only where the engine counted, wherever the field declares independence', () => {
    expect(overlapOf(group({ overlap: 2 }))).toBe(2);
    expect(overlapOf(group({ overlap: 0 }))).toBe(0);
    // 字段没有声明 independent：接口上没有这一项。
    expect(overlapOf(group())).toBeUndefined();
  });

  it('the dependency cycle: the one the engine hung on the group, and nothing elsewhere', () => {
    const cycle = { members: ['T-0001', 'T-0004'], path: ['T-0001', 'T-0004', 'T-0001'] };
    expect(cycleOf(group({ cycle }))).toEqual(cycle);
    expect(cycleOf(group())).toBeUndefined();
  });
});

describe('the verdict of a judgment', () => {
  const row = (partial: Partial<TraceRow> = {}): TraceRow => ({
    id: 'CRT-0001',
    number: 'CRT-0001',
    canHaveChildren: true,
    childFolder: 'CRT-0001',
    title: 'x',
    type: 'criterion',
    collection: 'criteria',
    folder: '',
    lifecycle: '',
    dropped: false,
    hasErrors: false,
    expandable: false,
    ...partial,
  });

  it('reads the three results of a row, and nothing from a row that carries none', () => {
    const judgment = (met: boolean | null) => ({ met, total: 2, hit: met === true ? 2 : met === false ? 1 : 0 });
    expect(verdictOf(row({ judgment: judgment(true) }))).toBe('met');
    expect(verdictOf(row({ judgment: judgment(false) }))).toBe('unmet');
    expect(verdictOf(row({ judgment: judgment(null) }))).toBe('unjudged');
    // 类型里没有（或有多个）judgment 字段的行没有这一项。
    expect(verdictOf(row())).toBeUndefined();
    // 追溯里的行和列表里的行带着同样的一项。
    expect(verdictOf({ judgment: judgment(false) })).toBe('unmet');
    expect(verdictOf({})).toBeUndefined();
  });

  it('takes the judged counts only from a field group listed by condition', () => {
    const judged = { met: 1, unmet: 2, unjudged: 3 };
    expect(judgedOf(group({ judged }))).toEqual(judged);
    // 按编号取的组（上游、相关自己这一头）没有。
    expect(judgedOf(group({ ids: ['CRT-0001'], judged }))).toBeUndefined();
    // 文件夹里的子项没有。
    expect(judgedOf(group({ kind: 'children', field: '', judged }))).toBeUndefined();
    // 持有方的类型里没有 judgment 字段。
    expect(judgedOf(group())).toBeUndefined();
  });

  it('takes the single judgment field of a type, and fails closed on more than one', () => {
    const one = type('gate', [
      field('cond', { type: 'judgment' }),
      field('state', { type: 'enum', values: ['a'] }),
    ]);
    const two = type('double', [field('cond', { type: 'judgment' }), field('also', { type: 'judgment' })]);
    expect(judgmentFieldOf(one)?.name).toBe('cond');
    expect(judgmentFieldOf(two)).toBeUndefined();
    expect(judgmentFieldOf(task)).toBeUndefined();
    expect(judgmentFieldOf(null)).toBeUndefined();
    expect(judgmentFieldOf(undefined)).toBeUndefined();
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

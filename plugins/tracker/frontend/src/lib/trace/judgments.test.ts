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
  passedOf,
  pendingOf,
  progressOf,
  verdictFieldOf,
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

// 形状照着种子：任务的状态里只有“已完成”算做完。
const task = type('task', [
  field('state', { type: 'enum', role: 'lifecycle', values: ['todo', 'doing', 'done'], done: ['done'] }),
  field('priority', { type: 'enum', values: ['low', 'high'] }),
]);
const milestone = type('milestone', [field('title', { required: true })]);
// 声明了 done 但一个取值都不算做完。
const never = type('never', [field('state', { type: 'enum', role: 'lifecycle', values: ['open'], done: [] })]);
// 照着种子里需求的样子：发布算做完，作废的需求不参与判断。
const withdrawn = type('req', [
  field('state', { type: 'enum', role: 'lifecycle', values: ['draft', 'released', 'withdrawn'], done: ['released'], dropped: ['withdrawn'] }),
]);

const facet = (name: string, values: [string, number][], unset = 0): FieldFacet => ({
  field: name,
  values: values.map(([value, count]) => ({ value, count })),
  unset,
});

// 照引擎送来的样子搭一组：默认是任务这个类型的下游。
const group = (partial: Partial<TraceGroup> = {}): TraceGroup => {
  const base: TraceGroup = {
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
    verdictDistribution: null,
    missing: [],
  };
  const merged = { ...base, ...partial };
  if (partial.nonDropped === undefined) merged.nonDropped = merged.total;
  return merged;
};
// 一组有三篇，分布给了。
const full = (partial: Partial<TraceGroup> = {}): TraceGroup =>
  group({ total: 3, lifecycleDistribution: facet('state', [['todo', 1], ['doing', 1], ['done', 1]]), ...partial });
const depends = field('depends', { type: 'refs', trace: 'depends' });
const implements_ = field('requirement', { type: 'ref', trace: 'derive' });

describe('progress', () => {
  it('counts the documents in a done value over the whole group, from the distribution', () => {
    expect(progressOf(task, full())).toEqual({ done: 1, total: 3 });
    // 没有设置状态的也算在总数里。
    expect(progressOf(task, full({ lifecycleDistribution: facet('state', [['done', 2]], 1) }))).toEqual({ done: 2, total: 3 });
    // 分布是引擎按整组算的：组大到要翻页，比例照样是对的。
    expect(progressOf(task, full({ total: 60 }))).toEqual({ done: 1, total: 60 });
  });

  it('needs done on the explicitly declared lifecycle field: values are the user\'s, nobody can tell which ones count', () => {
    // 没有枚举字段，也没有生命周期字段。
    expect(progressOf(milestone, group())).toBeUndefined();
    // 生命周期字段没有声明 done：别的枚举字段上写 done 不算，位置也不说明任何事。
    const secondOnly = type('x', [
      field('state', { type: 'enum', role: 'lifecycle', values: ['a', 'b'] }),
      field('kind', { type: 'enum', values: ['u', 'v'], done: ['u'] }),
    ]);
    expect(progressOf(secondOnly, group({ lifecycleDistribution: facet('state', [['a', 1]]) }))).toBeUndefined();
    // 类型读不到。
    expect(progressOf(null, full())).toBeUndefined();
    // 接口没有给分布（列的类型没有枚举字段），或者给的分布不是这个字段的：不猜。
    expect(progressOf(task, group({ total: 3 }))).toBeUndefined();
    expect(progressOf(task, group({ total: 3, lifecycleDistribution: facet('priority', [['low', 3]]) }))).toBeUndefined();
  });

  it('is zero over everything when done is declared but empty', () => {
    expect(progressOf(never, group({ total: 1, lifecycleDistribution: facet('state', [['open', 1]]) }))).toEqual({ done: 0, total: 1 });
  });

  it('only counts values that are done, not ones that merely look finished', () => {
    // 取值表之外的取值（手写进去的）不算做完。
    expect(progressOf(task, group({ total: 2, lifecycleDistribution: facet('state', [['Done', 1], ['done', 1]]) }))).toEqual({
      done: 1,
      total: 2,
    });
  });

  it('leaves the dropped documents out of the denominator', () => {
    // 三篇里一篇作废：分母是没作废的 2。
    expect(
      progressOf(
        withdrawn,
        group({
          total: 3,
          nonDropped: 2,
          lifecycleDistribution: facet('state', [['released', 1], ['withdrawn', 1], ['draft', 1]]),
        }),
      ),
    ).toEqual({ done: 1, total: 2 });
    // 旧接口没有 active：当作全作数。
    expect(
      progressOf(
        withdrawn,
        group({ total: 3, lifecycleDistribution: facet('state', [['released', 1], ['withdrawn', 1], ['draft', 1]]) }),
      ),
    ).toEqual({ done: 1, total: 3 });
  });
});

describe('dropped', () => {
  it('reads the value against the first enum field\'s dropped declaration', () => {
    expect(isDropped('withdrawn', withdrawn)).toBe(true);
    expect(isDropped('draft', withdrawn)).toBe(false);
    // 没有值的和类型没声明 dropped 的都不算。
    expect(isDropped('', withdrawn)).toBe(false);
    expect(isDropped('withdrawn', task)).toBe(false);
    expect(isDropped('withdrawn', null)).toBe(false);
  });

  it('counts the dropped documents of a group from the distribution', () => {
    expect(
      droppedOf(withdrawn, group({ total: 3, lifecycleDistribution: facet('state', [['withdrawn', 1], ['draft', 2]]) })),
    ).toBe(1);
    expect(droppedOf(withdrawn, group({ total: 2, lifecycleDistribution: facet('state', [['draft', 2]]) }))).toBe(0);
    // 类型没有声明 dropped。
    expect(droppedOf(task, full())).toBe(0);
    // 分布对不上时不猜。
    expect(droppedOf(withdrawn, group({ lifecycleDistribution: facet('priority', [['low', 1]]) }))).toBe(0);
  });
});

describe('uncovered', () => {
  it('reads the engine qualified count: no qualified holder in a derive downstream', () => {
    expect(isUncovered(group({ field: 'requirement', qualified: 0 }), implements_)).toBe(true);
    // 有关系的草稿、不通过的评审列在组里，但合格数是 0，仍然未覆盖。
    expect(isUncovered(group({ field: 'requirement', total: 2, nonDropped: 2, qualified: 0 }), implements_)).toBe(true);
  });

  it('is not judged for any other relation, or when a qualified holder exists', () => {
    expect(isUncovered(group({ field: 'requirement', total: 1, nonDropped: 1, qualified: 1 }), implements_)).toBe(false);
    // 旧引擎或者 evidence 声明写错时没有 qualified：不下判断。
    expect(isUncovered(group({ field: 'requirement', total: 0, nonDropped: 0 }), implements_)).toBe(false);
    expect(isUncovered(group({ field: 'requirement', qualified: 0 }), { ...implements_, evidenceInvalid: true })).toBe(false);
    // 没有声明成 derive 的关系：空的下游只是空的。
    expect(isUncovered(group({ field: 'requirement', qualified: 0 }), field('project', { type: 'ref' }))).toBe(false);
    // 上游为空不是未覆盖。
    expect(isUncovered(group({ side: 'upstream', field: 'requirement', qualified: 0 }), implements_)).toBe(false);
    // 子项和文件夹里的上级没有字段。
    expect(isUncovered(group({ kind: 'children', field: '', qualified: 0 }), null)).toBe(false);
  });

  it('still counts as uncovered when only withdrawn documents point at it', () => {
    // 引擎送的组里作废的照实列着（total 是 2），但没有不作废的、也没有合格的指向它。
    expect(isUncovered(group({ field: 'requirement', total: 2, nonDropped: 0, qualified: 0 }), implements_)).toBe(true);
  });
});

describe('unsourced', () => {
  it('is an empty upstream of a derive relation: the source was never written', () => {
    expect(isUnsourced(group({ side: 'upstream', field: 'requirement', ids: [] }), implements_)).toBe(true);
  });

  it('is not judged when the field has ids, on other sides, or without the declaration', () => {
    // 写了编号：哪怕都找不到，那是断链，文档的问题。
    expect(
      isUnsourced(group({ side: 'upstream', field: 'requirement', ids: ['X-0001'], missing: ['X-0001'] }), implements_),
    ).toBe(false);
    // 下游是未覆盖那一头。
    expect(isUnsourced(group({ field: 'requirement', ids: [] }), implements_)).toBe(false);
    // 没有声明成 derive 的关系。
    expect(isUnsourced(group({ side: 'upstream', ids: [] }), field('project', { type: 'ref' }))).toBe(false);
    // 子项和文件夹里的上级没有字段。
    expect(isUnsourced(group({ side: 'upstream', kind: 'parent', field: '', ids: [] }), null)).toBe(false);
  });
});

describe('blocked', () => {
  // 任务依赖任务的上游；extra 给篇数和分布。
  const upstream = (target: TypeDef, extra: Partial<TraceGroup> = {}): TraceGroup =>
    group({ ...extra, side: 'upstream', field: 'depends', targetTypes: [target.name] });

  it('counts the upstream documents of a depends relation that are not done', () => {
    expect(blockedOf(upstream(task, full()), depends, task)).toBe(2);
    expect(blockedOf(upstream(task, { total: 1, lifecycleDistribution: facet('state', [['done', 1]]) }), depends, task)).toBe(0);
    // 没有设置状态的依赖也算没做完。
    expect(blockedOf(upstream(task, { total: 1, lifecycleDistribution: facet('state', [], 1) }), depends, task)).toBe(1);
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

describe('pending', () => {
  // 问题报告指向需求；extra 给篇数和分布。
  const affects = field('items', { type: 'refs', trace: 'affects' });
  const report = type('report', [field('state', { type: 'enum', role: 'lifecycle', values: ['open', 'closed'], done: ['closed'] })]);
  const downstream = (listed: TypeDef, extra: Partial<TraceGroup> = {}): TraceGroup =>
    group({ ...extra, side: 'downstream', field: 'items', holderType: 'report', targetTypes: [listed.name] });

  it('counts the downstream documents of an affects relation that are not done', () => {
    // 三篇报告：一篇关闭，两篇还开着。
    const mixed = { total: 3, lifecycleDistribution: facet('state', [['open', 2], ['closed', 1]]) };
    expect(pendingOf(downstream(report, mixed), affects, report)).toBe(2);
    expect(pendingOf(downstream(report, { total: 1, lifecycleDistribution: facet('state', [['closed', 1]]) }), affects, report)).toBe(0);
    // 没有设置状态的也算没做完。
    expect(pendingOf(downstream(report, { total: 1, lifecycleDistribution: facet('state', [], 1) }), affects, report)).toBe(1);
    // 作废的不算：它不参与判断，三篇里一篇作废、一篇开着，没做完的只有开着那篇。
    expect(
      pendingOf(
        downstream(withdrawn, { total: 3, nonDropped: 2, lifecycleDistribution: facet('state', [['withdrawn', 1], ['draft', 2]]) }),
        affects,
        withdrawn,
      ),
    ).toBe(2);
    // 接口没有给分布时不判。
    expect(pendingOf(downstream(report, { total: 1 }), affects, report)).toBeUndefined();
  });

  it('is not judged without the declaration or outside an affects downstream', () => {
    // 列的类型第一个枚举字段没有声明 done：只给分布。
    expect(pendingOf(downstream(task, { total: 3 }), affects, task)).toBeUndefined();
    // 别的关系的下游：derive 的进展已经在画，不写 trace 的下游只是空的。
    expect(pendingOf(group({ field: 'requirement' }), implements_, task)).toBeUndefined();
    expect(pendingOf(group(), field('project', { type: 'ref' }), task)).toBeUndefined();
    // 持有方那一头的上游是它自己指向的，不是指向它的。
    expect(pendingOf(group({ side: 'upstream', field: 'items' }), affects, report)).toBeUndefined();
  });
});

describe('overlap', () => {
  // 评审记录指向被评审的东西；声明说评审人不该是作者。
  const independent = field('reviewed', {
    type: 'refs',
    independent: { by: 'reviewer', from: 'author' },
  });

  it('is the count the engine hung on the group, wherever the field declares independence', () => {
    expect(overlapOf(group({ overlap: 2 }), independent)).toBe(2);
    expect(overlapOf(group({ overlap: 0 }), independent)).toBe(0);
    // 声明了但接口没带这一项（类型刚改过）：不判。
    expect(overlapOf(group(), independent)).toBeUndefined();
  });

  it('is not judged without the declaration, whatever the engine sends', () => {
    expect(overlapOf(group({ overlap: 2 }), field('mentioned', { type: 'refs' }))).toBeUndefined();
    expect(overlapOf(group({ overlap: 2 }), null)).toBeUndefined();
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
    expect(lifecycleFieldOf(task)?.name).toBe('state');
    expect(lifecycleFieldOf(milestone)).toBeUndefined();
    const decided = type('decided', [
      field('state', { type: 'enum', role: 'lifecycle', values: ['active', 'voided'], dropped: ['voided'] }),
      field('result', { type: 'enum', role: 'verdict', values: ['pass', 'fail'], passed: ['pass'] }),
    ]);
    expect(lifecycleFieldOf(decided)?.name).toBe('state');
    expect(verdictFieldOf(decided)?.name).toBe('result');
    expect(passedOf(decided, group({ total: 2, nonDropped: 2, verdictDistribution: facet('result', [['pass', 1], ['fail', 1]]) }))).toEqual({ passed: 1, total: 2 });
  });

  it('takes the lifecycle value of the whole document\'s fields', () => {
    expect(lifecycleOfFields(withdrawn, { state: 'withdrawn' })).toBe('withdrawn');
    // 没写、写的不是字符串、类型没有生命周期字段，都是没有状态。
    expect(lifecycleOfFields(withdrawn, {})).toBe('');
    expect(lifecycleOfFields(withdrawn, { state: 3 })).toBe('');
    expect(lifecycleOfFields(milestone, { title: 'x' })).toBe('');
  });
});

describe('the verdict of a condition', () => {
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
    verdict: '',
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
    // 类型里没有（或有多个）judgment 字段的行没有这一项；旧引擎送的行也都没有。
    expect(verdictOf(row())).toBeUndefined();
  });

  it('takes the judged counts only from a field group listed by condition', () => {
    const judged = { met: 1, unmet: 2, unjudged: 3 };
    expect(judgedOf(group({ judged }))).toEqual(judged);
    // 按编号取的组（上游、相关自己这一头）没有。
    expect(judgedOf(group({ ids: ['CRT-0001'], judged }))).toBeUndefined();
    // 文件夹里的子项没有。
    expect(judgedOf(group({ kind: 'children', field: '', judged }))).toBeUndefined();
    // 旧引擎，或者持有方的类型里没有 condition 字段。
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

  it('reads the verdict off anything that carries a judgment, a trace row or a summary alike', () => {
    expect(verdictOf({ judgment: { met: true, total: 1, hit: 1 } })).toBe('met');
    expect(verdictOf({ judgment: { met: null, total: 0, hit: 0 } })).toBe('unjudged');
    expect(verdictOf({})).toBeUndefined();
  });
});

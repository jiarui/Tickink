import { describe, expect, it } from 'vitest';
import type { FieldDef, TraceGroup, TypeDef } from '../api/types';
import { zhCN } from '../i18n/messages/zh-CN';
import { headOf, type HeadView } from './head';
import { definitionsOf } from './relations';

const field = (name: string, label: string, extra: Partial<FieldDef> = {}): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label,
  ...extra,
});
const type = (name: string, label: string, fields: FieldDef[]): TypeDef => ({
  name,
  label,
  valid: true,
  issues: [],
  fields,
});

// 形状照着 DO-178C 的种子：评审记录的独立性提醒比的是评审人和被评审那一篇的作者，两个字段在两个类型里，
// 显示名也不一样。字段名原样露出来，就说明取错了那一侧的类型。
const review = type('review', '评审记录', [
  field('reviewer', '评审人', { type: 'strings' }),
  field('target', '被评审对象', {
    type: 'refs',
    of: ['hlr'],
    trace: 'derive',
    independent: { by: 'reviewer', from: 'author' },
  }),
]);
const hlr = type('hlr', '高层需求', [field('author', '作者', { type: 'strings' })]);
const facetOf = (name: string, values: [string, number][], unset = 0) => ({
  field: name,
  values: values.map(([value, count]) => ({ value, count })),
  unset,
});
const types = [review, hlr];

// 照引擎送来的样子搭评审记录指向高层需求的那条关系上的一组，默认是对面指向这一篇的（入向），重合一篇。
const group = (partial: Partial<TraceGroup> = {}): TraceGroup => ({
  key: 'g',
  side: 'downstream',
  kind: 'field',
  holderType: 'review',
  field: 'target',
  targetTypes: ['review'],
  collections: [],
  inbound: [{ collection: 'reviews', type: 'review', field: 'target' }],
  ids: null,
  total: 1,
  nonDropped: 1,
  items: [],
  lifecycleDistribution: null,
  verdictDistribution: null,
  missing: [],
  overlap: 1,
  ...partial,
});

describe('the overlap text on a group head', () => {
  // 打开一条高层需求：列出来的是评审记录，比的是它的评审人和这一篇的作者。
  it("names the holder's field and the node's field for an inbound group", () => {
    const inbound = group();
    expect(headOf(inbound, definitionsOf(inbound, types), zhCN.doc.trace, hlr).overlap).toBe(
      '重合：1 篇的评审人和作者有一样的值',
    );
  });

  // 打开一篇评审记录：列出来的是被评审的高层需求，比的是它的作者和这一篇的评审人。
  it('swaps the two for a group listed by ids', () => {
    const own = group({ side: 'upstream', targetTypes: ['hlr'], collections: ['hlrs'], inbound: [], ids: ['HLR-FPA-001'] });
    expect(headOf(own, definitionsOf(own, types), zhCN.doc.trace, review).overlap).toBe(
      '重合：1 篇的作者和评审人有一样的值',
    );
  });

  it('is empty when nothing overlaps or the field declares nothing', () => {
    expect(headOf(group({ overlap: 0 }), definitionsOf(group(), types), zhCN.doc.trace, hlr).overlap).toBe('');
    const plain = [type('review', '评审记录', [field('target', '被评审对象', { type: 'refs', of: ['hlr'] })]), hlr];
    expect(headOf(group(), definitionsOf(group(), plain), zhCN.doc.trace, hlr).overlap).toBe('');
  });
});

// 照着种子里需求的样子：发布算做完，作废的需求不参与判断。
const requirement = type('requirement', '需求', [
  field('state', '状态', {
    type: 'enum',
    role: 'lifecycle',
    values: ['draft', 'released', 'withdrawn'],
    done: ['released'],
    dropped: ['withdrawn'],
  }),
]);

// 一组列出两篇需求：一篇草稿一篇作废。引擎给的 active 是不作废的那一篇。
const listed = group({
  side: 'upstream',
  holderType: 'requirement',
  field: 'up',
  targetTypes: ['requirement'],
  ids: ['REQ-0001', 'REQ-0002'],
  total: 2,
  nonDropped: 1,
  lifecycleDistribution: { field: 'state', values: [{ value: 'draft', count: 1 }, { value: 'withdrawn', count: 1 }], unset: 0 },
});

describe('the dropped documents of a group', () => {
  it('are reminded about, but left out of the progress denominator', () => {
    const view = headOf(listed, definitionsOf(listed, [requirement]), zhCN.doc.trace, review);
    expect(view.dropped).toBe(1);
    // 两篇里作废的不算：分母是 1，做完的是 0。
    expect(view.progress).toBe('0/1 完成');
  });

  it('give a withdrawn document no judgments of its own, but the reminders stay', () => {
    // 这一篇是需求（组的 holderType 那一头），它的状态是作废的那个取值。
    const view = headOf(listed, definitionsOf(listed, [requirement]), zhCN.doc.trace, requirement, 'withdrawn');
    expect(view.progress).toBe('');
    expect(view.uncovered).toBe(false);
    expect(view.unsourced).toBe(false);
    expect(view.blocked).toBe(0);
    expect(view.pending).toBe(0);
    expect(view.overlap).toBe('');
    expect(view.cycle).toBe('');
    // “作废”的提醒是照实说的，照旧。
    expect(view.dropped).toBe(1);
  });
});

describe('the unsourced badge', () => {
  const deriveUp = type('hlr', '高层需求', [field('up', '来处', { type: 'ref', of: ['hlr'], trace: 'derive' })]);

  it('marks an upstream derive group whose field is empty', () => {
    const g = group({ side: 'upstream', holderType: 'hlr', field: 'up', targetTypes: ['hlr'], ids: [], total: 0 });
    expect(headOf(g, definitionsOf(g, [deriveUp]), zhCN.doc.trace, deriveUp).unsourced).toBe(true);
  });

  it('does not mark a group that has ids, even when they are broken', () => {
    const g = group({ side: 'upstream', holderType: 'hlr', field: 'up', targetTypes: ['hlr'], ids: ['X-0001'], missing: ['X-0001'] });
    expect(headOf(g, definitionsOf(g, [deriveUp]), zhCN.doc.trace, deriveUp).unsourced).toBe(false);
  });
});

// 照种子里里程碑的样子：到达算做完，取消作废；指向它的是按条件取的准则，引擎数好三个数挂在组上。
const gate = type('milestone', '里程碑', [
  field('state', '状态', {
    type: 'enum',
    role: 'lifecycle',
    values: ['planned', 'reached', 'cancelled'],
    done: ['reached'],
    dropped: ['cancelled'],
    labels: { planned: '计划中', reached: '已到达', cancelled: '已取消' },
  }),
]);
const criteria = (judged: { met: number; unmet: number; unjudged: number }): TraceGroup =>
  group({
    holderType: 'criterion',
    field: 'milestone',
    targetTypes: ['criterion'],
    inbound: [{ collection: 'criteria', type: 'criterion', field: 'milestone' }],
    ids: null,
    total: 0,
    nonDropped: 0,
    judged,
  });
const head = (g: TraceGroup, nodeType: TypeDef | null, state = ''): HeadView =>
  headOf(g, definitionsOf(g, types), zhCN.doc.trace, nodeType, state);

describe('the satisfied count on a group head', () => {
  it('counts only the rows with a result: the unjudged ones stay out of the fraction', () => {
    const view = head(criteria({ met: 5, unmet: 2, unjudged: 1 }), gate, 'planned');
    expect(view.satisfied).toBe('满足 5/7');
    expect(view.unjudged).toBe(1);
  });

  it('shows no fraction when every row is unjudged, or when the group is empty', () => {
    expect(head(criteria({ met: 0, unmet: 0, unjudged: 3 }), gate, 'planned')).toMatchObject({
      satisfied: '',
      unjudged: 3,
      mismatch: '',
    });
    expect(head(criteria({ met: 0, unmet: 0, unjudged: 0 }), gate, 'planned')).toMatchObject({
      satisfied: '',
      unjudged: 0,
      mismatch: '',
    });
  });

  it('says so when the state is the done one but some rows are not met', () => {
    const view = head(criteria({ met: 2, unmet: 1, unjudged: 0 }), gate, 'reached');
    expect(view.satisfied).toBe('满足 2/3');
    expect(view.mismatch).toBe('状态已是“已到达”，但还有 1 条不满足');
  });

  it('says so when every condition is met but the state is not the done one', () => {
    expect(head(criteria({ met: 3, unmet: 0, unjudged: 0 }), gate, 'planned').mismatch).toBe('条件都满足了，还没标成“已到达”');
    // 状态和求值对得上，或者还有没满足的：都不提。
    expect(head(criteria({ met: 3, unmet: 0, unjudged: 0 }), gate, 'reached').mismatch).toBe('');
    expect(head(criteria({ met: 0, unmet: 2, unjudged: 0 }), gate, 'planned').mismatch).toBe('');
  });

  it('stays silent while anything is unjudged', () => {
    // 状态还没到、没有不满足的、但有判不了的：不说“都满足了”。
    expect(head(criteria({ met: 2, unmet: 0, unjudged: 1 }), gate, 'planned').mismatch).toBe('');
    // 状态到了、有判不了的但没有不满足的：不说“还有不满足的”。
    expect(head(criteria({ met: 2, unmet: 0, unjudged: 1 }), gate, 'reached').mismatch).toBe('');
  });

  it('says unjudged when every criterion was retired and nothing is left to judge', () => {
    const retired = group({
      holderType: 'criterion',
      targetTypes: ['criterion'],
      inbound: [{ collection: 'criteria', type: 'criterion', field: 'milestone' }],
      ids: null,
      total: 3,
      nonDropped: 0,
      judged: { met: 0, unmet: 0, unjudged: 0 },
    });
    const view = head(retired, gate, 'planned');
    expect(view.unconcluded).toBe(true);
    expect(view.satisfied).toBe('');
    expect(view.unjudged).toBe(0);
    // 空组不画“未判”。
    expect(head(criteria({ met: 0, unmet: 0, unjudged: 0 }), gate, 'planned').unconcluded).toBe(false);
  });

  it('shows the verdict distribution and pass rate separately from progress', () => {
    const record = type('record', '记录', [
      field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['active', 'superseded'], dropped: ['superseded'] }),
      field('verdict', '判定', { type: 'enum', role: 'verdict', values: ['pass', 'fail'], passed: ['pass'], labels: { pass: '通过', fail: '不通过' } }),
    ]);
    const listed = group({
      side: 'upstream',
      holderType: 'record',
      field: 'x',
      targetTypes: ['record'],
      total: 3,
      nonDropped: 2,
      lifecycleDistribution: facetOf('state', [['active', 2], ['superseded', 1]]),
      verdictDistribution: facetOf('verdict', [['pass', 1], ['fail', 1]]),
    });
    const view = headOf(listed, definitionsOf(listed, [record]), zhCN.doc.trace, record);
    expect(view.progress).toBe('');
    expect(view.outcome).toBe('通过 1/2');
    expect(view.outcomeValues).toEqual([
      { value: 'pass', label: '通过', hits: 1 },
      { value: 'fail', label: '不通过', hits: 1 },
    ]);
  });

  it('compares nothing without a done value, on a dropped document, or when the engine sent no counts', () => {
    // 第一个枚举字段没写 done；写了但是空的（没有一个取值算到达，第二句提醒点不出名字来）。
    const plain = type('plain', 'x', [field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['a'] })]);
    const never = type('never', 'x', [field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['a'], done: [] })]);
    expect(head(criteria({ met: 1, unmet: 0, unjudged: 0 }), plain, 'a').mismatch).toBe('');
    expect(head(criteria({ met: 1, unmet: 0, unjudged: 0 }), never, 'a').mismatch).toBe('');
    // 这一篇自己作废：满足、未判和提醒都不出。
    expect(head(criteria({ met: 2, unmet: 1, unjudged: 1 }), gate, 'cancelled')).toMatchObject({
      satisfied: '',
      unjudged: 0,
      mismatch: '',
    });
    // 旧引擎没有 judged。
    const old = group({ holderType: 'criterion', targetTypes: ['criterion'], inbound: [], ids: null });
    expect(head(old, gate, 'planned')).toMatchObject({ satisfied: '', unjudged: 0, mismatch: '' });
    // 枚举没有显示名时用取值本身。
    const bare = type('bare', 'x', [field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['a', 'b'], done: ['a'] })]);
    expect(head(criteria({ met: 1, unmet: 1, unjudged: 0 }), bare, 'a').mismatch).toBe('状态已是“a”，但还有 1 条不满足');
    expect(head(criteria({ met: 1, unmet: 0, unjudged: 0 }), bare, 'b').mismatch).toBe('条件都满足了，还没标成“a”');
  });
});

// 指着里程碑的准则。它的类型得在 types 里，组头的原因里才点得出“准则”这个名字。
const criterionType = type('criterion', '准则', [field('milestone', '里程碑', { type: 'ref', of: ['milestone'] })]);
const arrived = (
  judged: { met: number; unmet: number; unjudged: number },
  reached: { reached: boolean; total: number; met: number; unjudged: number } | undefined,
): TraceGroup => ({ ...criteria(judged), ...(reached === undefined ? {} : { reached }) });
const arrivalHead = (g: TraceGroup, state = 'planned'): HeadView =>
  headOf(g, definitionsOf(g, [criterionType, gate]), zhCN.doc.trace, gate, state);

describe('the arrival on a group head', () => {
  it('says reached when at least one criterion points here and they are all met', () => {
    const view = arrivalHead(arrived({ met: 2, unmet: 0, unjudged: 0 }, { reached: true, total: 2, met: 2, unjudged: 0 }));
    expect(view.arrival).toBe('到了：准则都满足');
    expect(view.arrivalReached).toBe(true);
  });

  it('says why when it is not reached: none, some unmet, some that cannot be judged', () => {
    // 一条准则都没有。
    expect(arrivalHead(arrived({ met: 0, unmet: 0, unjudged: 0 }, { reached: false, total: 0, met: 0, unjudged: 0 })).arrival).toBe(
      '没到：还没有准则指着它',
    );
    // 不满足几条、判不了几条分开说；两类都有时都说。
    expect(arrivalHead(arrived({ met: 1, unmet: 2, unjudged: 0 }, { reached: false, total: 3, met: 1, unjudged: 0 })).arrival).toBe(
      '没到：2 条准则不满足',
    );
    expect(arrivalHead(arrived({ met: 0, unmet: 0, unjudged: 1 }, { reached: false, total: 1, met: 0, unjudged: 1 })).arrival).toBe(
      '没到：1 条准则判不了',
    );
    const both = arrivalHead(arrived({ met: 1, unmet: 2, unjudged: 1 }, { reached: false, total: 4, met: 1, unjudged: 1 }));
    expect(both.arrival).toBe('没到：2 条准则不满足、1 条准则判不了');
    expect(both.arrivalReached).toBe(false);
  });

  it('is silent when the engine sent no verdict, when the group lists something else, or on a dropped document', () => {
    // 这一篇作废时引擎不给 reached；旧引擎也不给。
    expect(arrivalHead(arrived({ met: 1, unmet: 0, unjudged: 0 }, undefined)).arrival).toBe('');
    expect(arrivalHead(arrived({ met: 1, unmet: 0, unjudged: 0 }, { reached: true, total: 1, met: 1, unjudged: 0 }), 'cancelled').arrival).toBe('');
    // 列的不是准则：类型里没有 judgment 字段，引擎不给 judged 和 reached。
    const tasks = group({ holderType: 'task', targetTypes: ['task'], inbound: [], ids: null });
    expect(arrivalHead(tasks).arrival).toBe('');
    expect(arrivalHead(tasks).arrivalReached).toBe(false);
  });

  it('leaves the state-versus-verdict reminder to the badge once the engine judges the arrival', () => {
    // 状态写的是“已到达”，引擎说没到：原因已经在徽章上，不再重复一句“状态已是……”。
    expect(arrivalHead(arrived({ met: 1, unmet: 2, unjudged: 0 }, { reached: false, total: 3, met: 1, unjudged: 0 }), 'reached').mismatch).toBe('');
    // 都满足了还没标的那句照旧：引擎说到了，人那边还没改。
    expect(arrivalHead(arrived({ met: 3, unmet: 0, unjudged: 0 }, { reached: true, total: 3, met: 3, unjudged: 0 }), 'planned').mismatch).toBe(
      '条件都满足了，还没标成“已到达”',
    );
    // 引擎没判到了没到时（旧引擎），那一句提醒照旧。
    expect(arrivalHead(arrived({ met: 1, unmet: 2, unjudged: 0 }, undefined), 'reached').mismatch).toBe('状态已是“已到达”，但还有 2 条不满足');
  });
});

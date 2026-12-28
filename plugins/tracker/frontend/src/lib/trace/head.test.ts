import { describe, expect, it } from 'vitest';
import type { FieldDef, TraceGroup, TypeDef } from '../api/types';
import { zhCN } from '../i18n/messages/zh-CN';
import { groupTitle, headOf, linkMissingReasonText, tableHref, type HeadView } from './head';
import { definitionsOf, type TraceNode } from './relations';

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
// 判断那几样引擎没算的都是零值。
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
  missing: [],
  progress: [],
  uncovered: false,
  unsourced: false,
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

// 照着种子里需求的样子：发布算做完，作废的需求不参与判断。role 是引擎推出来经接口下发的。
const requirement = type('requirement', '需求', [
  field('state', '状态', {
    type: 'enum',
    role: 'lifecycle',
    values: ['draft', 'released', 'withdrawn'],
    done: ['released'],
    dropped: ['withdrawn'],
  }),
]);

// 一组列出两篇需求：一篇草稿一篇作废。引擎给的进展分母是不作废的那一篇。
const listed = group({
  side: 'upstream',
  holderType: 'requirement',
  field: 'up',
  targetTypes: ['requirement'],
  ids: ['REQ-0001', 'REQ-0002'],
  total: 2,
  nonDropped: 1,
  lifecycleDistribution: { field: 'state', values: [{ value: 'draft', count: 1 }, { value: 'withdrawn', count: 1 }], unset: 0 },
  progress: [{ field: 'state', done: 0, total: 1 }],
});

describe('the progress on a group head', () => {
  it('names the field the engine counted, and leaves the dropped documents out of the denominator', () => {
    const view = headOf(listed, definitionsOf(listed, [requirement]), zhCN.doc.trace, review);
    expect(view.dropped).toBe(1);
    // 两篇里作废的不算：分母是 1，做完的是 0。前面是字段的显示名。
    expect(view.progress).toEqual(['状态 0/1 完成']);
  });

  it('has one line for every enum field that declares done, in the order of the fields', () => {
    // 照种子里测试结果的样子：状态没有 done（只有作废出口），判定里 pass 算做完。
    const record = type('record', '记录', [
      field('title', '标题'),
      field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['active', 'superseded'], dropped: ['superseded'] }),
      field('verdict', '判定', { type: 'enum', values: ['pass', 'fail'], done: ['pass'] }),
    ]);
    const results = group({
      holderType: 'record',
      field: 'x',
      targetTypes: ['record'],
      total: 3,
      nonDropped: 2,
      lifecycleDistribution: facetOf('state', [['active', 2], ['superseded', 1]]),
      progress: [{ field: 'verdict', done: 1, total: 2 }],
    });
    const view = headOf(results, definitionsOf(results, [record]), zhCN.doc.trace, record);
    expect(view.progress).toEqual(['判定 1/2 完成']);
    // 字段读不到显示名时用字段名。
    const renamed = group({ progress: [{ field: 'gone', done: 1, total: 1 }] });
    expect(headOf(renamed, definitionsOf(renamed, [record]), zhCN.doc.trace, record).progress).toEqual(['gone 1/1 完成']);
  });

  it('gives a withdrawn document no judgments of its own, but the reminders stay', () => {
    // 这一篇是需求（组的 holderType 那一头），它的状态是作废的那个取值。
    const view = headOf(listed, definitionsOf(listed, [requirement]), zhCN.doc.trace, requirement, 'withdrawn');
    expect(view.progress).toEqual([]);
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

describe('the badges the engine decided', () => {
  const deriveUp = type('hlr', '高层需求', [field('up', '来处', { type: 'ref', of: ['hlr'], trace: 'derive' })]);

  it('unsourced: an upstream derive group the engine says is empty', () => {
    const empty = group({ side: 'upstream', holderType: 'hlr', field: 'up', targetTypes: ['hlr'], ids: [], total: 0, unsourced: true });
    expect(headOf(empty, definitionsOf(empty, [deriveUp]), zhCN.doc.trace, deriveUp).unsourced).toBe(true);
    // 写了编号但找不到是断链，引擎不说它无来源。
    const broken = group({ side: 'upstream', holderType: 'hlr', field: 'up', targetTypes: ['hlr'], ids: ['X-0001'], missing: ['X-0001'] });
    expect(headOf(broken, definitionsOf(broken, [deriveUp]), zhCN.doc.trace, deriveUp).unsourced).toBe(false);
  });

  it('uncovered, blocked and pending: the numbers the engine hung on the group', () => {
    const none = group({ side: 'downstream', total: 2, nonDropped: 0, uncovered: true });
    const view = headOf(none, definitionsOf(none, types), zhCN.doc.trace, hlr);
    expect(view.uncovered).toBe(true);
    const waits = group({ side: 'upstream', blocked: 2, pending: 1 });
    expect(headOf(waits, definitionsOf(waits, types), zhCN.doc.trace, hlr)).toMatchObject({ blocked: 2, pending: 1 });
    // 引擎没挂这几样就是 0，不从篇数和分布里推。
    expect(headOf(group({ total: 0 }), definitionsOf(group(), types), zhCN.doc.trace, hlr)).toMatchObject({
      uncovered: false,
      unsourced: false,
      blocked: 0,
      pending: 0,
    });
  });
});

// 照种子里里程碑的样子：取消作废；到了没到不用人标。指向它的是按条件取的准则，引擎数好三个数挂在组上。
const gate = type('milestone', '里程碑', [
  field('state', '状态', {
    type: 'enum',
    role: 'lifecycle',
    values: ['planned', 'cancelled'],
    dropped: ['cancelled'],
    labels: { planned: '计划中', cancelled: '已取消' },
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
    expect(head(criteria({ met: 0, unmet: 0, unjudged: 3 }), gate, 'planned')).toMatchObject({ satisfied: '', unjudged: 3 });
    expect(head(criteria({ met: 0, unmet: 0, unjudged: 0 }), gate, 'planned')).toMatchObject({ satisfied: '', unjudged: 0 });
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

  it('gives a withdrawn document none of it', () => {
    // 这一篇自己作废：满足、未判和进展都不出。
    expect(head(criteria({ met: 2, unmet: 1, unjudged: 1 }), gate, 'cancelled')).toMatchObject({ satisfied: '', unjudged: 0 });
    // 类型里没有 judgment 字段的组没有求值。
    const old = group({ holderType: 'criterion', targetTypes: ['criterion'], inbound: [], ids: null });
    expect(head(old, gate, 'planned')).toMatchObject({ satisfied: '', unjudged: 0 });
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
    // 这一篇作废时引擎不给 reached。
    expect(arrivalHead(arrived({ met: 1, unmet: 0, unjudged: 0 }, undefined)).arrival).toBe('');
    expect(arrivalHead(arrived({ met: 1, unmet: 0, unjudged: 0 }, { reached: true, total: 1, met: 1, unjudged: 0 }), 'cancelled').arrival).toBe('');
    // 列的不是准则：类型里没有 judgment 字段，引擎不给 judged 和 reached。
    const tasks = group({ holderType: 'task', targetTypes: ['task'], inbound: [], ids: null });
    expect(arrivalHead(tasks).arrival).toBe('');
    expect(arrivalHead(tasks).arrivalReached).toBe(false);
  });
});

describe('body link groups', () => {
  // 测试自带的正文链接文案；消息表补齐对应键之后展开合并的类型不变。
  const traceText = {
    ...zhCN.doc.trace,
    bodyLinks: '正文链接',
    bodyBacklinks: '正文引用',
    linkNotFound: '链接目标不存在',
    linkDeleted: '链接目标已删除',
    linkAmbiguous: '链接地址不唯一',
  };
  const taskType = type('task', '任务', [field('title', '标题')]);
  const allTypes = [...types, taskType];
  const node: TraceNode = { id: 'T-0001', type: 'task', collection: 'tasks', folder: '', childFolder: 'T-0001' };
  const tables = [{ name: 'tasks', type: 'task', views: [{ view: 'table', id: 'list', name: 'List', columns: ['id'] }] }];

  it('titles upstream body links and downstream body backlinks separately, and keeps other titles', () => {
    const upLinks = group({ key: 'up:@links', kind: 'links', side: 'upstream', holderType: 'task', field: '', ids: null });
    const downLinks = group({ key: 'down:@links', kind: 'links', side: 'downstream', holderType: '', field: '', ids: null });
    expect(groupTitle(upLinks, definitionsOf(upLinks, allTypes), traceText)).toBe('正文链接');
    expect(groupTitle(downLinks, definitionsOf(downLinks, allTypes), traceText)).toBe('正文引用');

    const fieldGroup = group({ kind: 'field' });
    expect(groupTitle(fieldGroup, definitionsOf(fieldGroup, types), traceText)).toBe('评审记录 · 被评审对象');
    const parentGroup = group({ kind: 'parent', side: 'upstream', field: '' });
    expect(groupTitle(parentGroup, definitionsOf(parentGroup, types), traceText)).toBe(traceText.parent);
    const childGroup = group({ kind: 'children', field: '' });
    expect(groupTitle(childGroup, definitionsOf(childGroup, types), traceText)).toBe(traceText.children);
  });

  it('gives links groups no table href even when they have ids, collections and a table view', () => {
    const forIds = group({
      key: 'up:@links',
      kind: 'links',
      side: 'upstream',
      holderType: 'task',
      field: '',
      targetTypes: ['task'],
      collections: ['tasks'],
      inbound: [],
      ids: ['T-0002'],
      total: 1,
    });
    const forQuery = group({
      key: 'down:@links',
      kind: 'links',
      side: 'downstream',
      holderType: '',
      field: '',
      targetTypes: ['task'],
      collections: ['tasks'],
      inbound: [],
      ids: null,
      total: 2,
    });
    expect(tableHref(forIds, node, allTypes, tables, 'zh-CN')).toBeUndefined();
    expect(tableHref(forQuery, node, allTypes, tables, 'zh-CN')).toBeUndefined();
  });

  it('maps broken body link reasons and falls back to not found', () => {
    const links = group({
      kind: 'links',
      missingInfo: [
        { ref: 'a.md', reason: 'deleted', target: '' },
        { ref: 'b.md', reason: 'ambiguous', target: '' },
        { ref: 'c.md', reason: 'notFound', target: '' },
      ],
    });
    expect(linkMissingReasonText(links, 'a.md', traceText)).toBe('链接目标已删除');
    expect(linkMissingReasonText(links, 'b.md', traceText)).toBe('链接地址不唯一');
    expect(linkMissingReasonText(links, 'c.md', traceText)).toBe('链接目标不存在');
    expect(linkMissingReasonText(links, 'd.md', traceText)).toBe('链接目标不存在');
    expect(linkMissingReasonText(group({ kind: 'links', missingInfo: undefined }), 'a.md', traceText)).toBe('链接目标不存在');
  });
});

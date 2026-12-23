import { describe, expect, it } from 'vitest';
import type { FieldDef, TraceGroup, TypeDef } from '../api/types';
import { zhCN } from '../i18n/messages/zh-CN';
import { headOf } from './head';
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
  items: [],
  distribution: null,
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
  active: 1,
  distribution: { field: 'state', values: [{ value: 'draft', count: 1 }, { value: 'withdrawn', count: 1 }], unset: 0 },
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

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

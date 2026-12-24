import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import { en } from '../i18n/messages/en';
import { zhCN } from '../i18n/messages/zh-CN';
import { conditionLabel, conditionObjects, formatCondition, judgmentKinds, parseCondition, type JudgmentKind } from './condition';

const field = (name: string, label: string, extra: Partial<FieldDef> = {}): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label,
  ...extra,
});
const type = (name: string, label: string, fields: FieldDef[]): TypeDef => ({ name, label, valid: true, issues: [], fields });

const plan = type('plan', '计划', [
  field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['draft', 'approved'], done: ['approved'] }),
]);
// 第一个枚举字段没有写 done：判不了没做完。
const procedure = type('procedure', '测试规程', [
  field('state', '状态', { type: 'enum', values: ['draft', 'released'] }),
  field('cases', '测试用例', { type: 'refs', of: ['case'], trace: 'derive' }),
]);
const work = type('work', '工作项', [
  field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['todo', 'done'], done: ['done'] }),
  field('depends', '依赖', { type: 'refs', of: ['work'], trace: 'depends' }),
  field('target', '被评审对象', { type: 'refs', of: ['plan'], trace: 'derive', independent: { by: 'reviewer', from: 'author' } }),
  // 不是引用字段：进不了候选。
  field('note', '说明', { type: 'string' }),
]);
const record = type('record', '记录', [
  field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['active', 'voided'], dropped: ['voided'] }),
  field('result', '结论', { type: 'enum', role: 'verdict', values: ['pass', 'fail'], passed: ['pass'] }),
]);
// 有结论但没有作废出口：没有 unpassed 候选，否则历史失败永远留在有效集合里。
const pinned = type('pinned', '固定', [
  field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['active'] }),
  field('result', '结论', { type: 'enum', role: 'verdict', values: ['pass', 'fail'], passed: ['pass'] }),
]);
const types = [plan, procedure, work, record, pinned];

describe('a condition', () => {
  it('lists the seven kinds in a fixed order', () => {
    expect(judgmentKinds).toEqual(['undone', 'unpassed', 'uncovered', 'unset', 'unreferenced', 'overlap', 'cycle']);
  });

  it('accepts the seven kinds with an object of the matching shape', () => {
    expect(parseCondition('undone plan')).toEqual({ kind: 'undone', object: 'plan' });
    expect(parseCondition('unpassed record')).toEqual({ kind: 'unpassed', object: 'record' });
    expect(parseCondition('uncovered procedure.cases')).toEqual({ kind: 'uncovered', object: 'procedure.cases' });
    expect(parseCondition('unset work.note')).toEqual({ kind: 'unset', object: 'work.note' });
    expect(parseCondition('unreferenced procedure.cases')).toEqual({ kind: 'unreferenced', object: 'procedure.cases' });
    expect(parseCondition('overlap work.target')).toEqual({ kind: 'overlap', object: 'work.target' });
    expect(parseCondition('cycle work.depends')).toEqual({ kind: 'cycle', object: 'work.depends' });
    // 下划线和数字也是标识符的一部分。
    expect(parseCondition('undone test_result')).toEqual({ kind: 'undone', object: 'test_result' });
    expect(parseCondition('unset code_unit.component')).toEqual({ kind: 'unset', object: 'code_unit.component' });
  });

  it('rejects everything that is not exactly "<kind> <object>"', () => {
    const bad = [
      '',
      'undone',
      'undone ',
      ' undone plan',
      'undone plan ',
      'undone  plan',
      'undone\tplan',
      'Undone plan',
      'undone Plan',
      'foo plan',
      'undone undone plan',
      'undone work.depends',
      'unpassed work.depends',
      'uncovered plan',
      'uncovered a.b.c',
      'uncovered .b',
      'uncovered a.',
      'undone _plan',
    ];
    for (const text of bad) expect(parseCondition(text), JSON.stringify(text)).toBeNull();
  });

  it('joins kind and object with exactly one space, and parseCondition reads it back', () => {
    expect(formatCondition('undone', 'plan')).toBe('undone plan');
    const samples: [JudgmentKind, string][] = [
      ['undone', 'plan'],
      ['unpassed', 'record'],
      ['uncovered', 'procedure.cases'],
      ['unset', 'work.note'],
      ['unreferenced', 'procedure.cases'],
      ['overlap', 'work.target'],
      ['cycle', 'work.depends'],
    ];
    for (const [kind, object] of samples) {
      expect(parseCondition(formatCondition(kind, object))).toEqual({ kind, object });
    }
  });

  it('offers undone only the types whose lifecycle field declares done, an empty done included', () => {
    expect(conditionObjects('undone', types)).toEqual([
      { value: 'plan', label: '计划' },
      { value: 'work', label: '工作项' },
    ]);
    // done 是空列表也是写了。
    const never = type('never', '从不', [field('state', '状态', { type: 'enum', role: 'lifecycle', values: ['open'], done: [] })]);
    expect(conditionObjects('undone', [...types, never]).map((option) => option.value)).toEqual(['plan', 'work', 'never']);
  });

  it('offers unpassed only types with a verdict passed and a lifecycle dropped', () => {
    expect(conditionObjects('unpassed', types)).toEqual([{ value: 'record', label: '记录' }]);
  });

  it('offers uncovered only on trace: derive fields and unreferenced/unset on every reference field', () => {
    const all = [
      { value: 'procedure.cases', label: '测试规程 · 测试用例' },
      { value: 'work.depends', label: '工作项 · 依赖' },
      { value: 'work.target', label: '工作项 · 被评审对象' },
    ];
    const derive = [
      { value: 'procedure.cases', label: '测试规程 · 测试用例' },
      { value: 'work.target', label: '工作项 · 被评审对象' },
    ];
    expect(conditionObjects('uncovered', types).filter((option) => ['procedure.cases','work.depends','work.target'].includes(option.value))).toEqual(derive);
    expect(conditionObjects('unreferenced', types).filter((option) => ['procedure.cases','work.depends','work.target'].includes(option.value))).toEqual(all);
    expect(conditionObjects('unset', types).filter((option) => ['procedure.cases','work.depends','work.target'].includes(option.value))).toEqual(all);
    // evidence 声明写错的字段不下覆盖判断，不进 uncovered 候选，但仍可问有没有被指向。
    const broken = type('broken', '坏声明', [
      field('items', '事项', { type: 'refs', of: ['work'], trace: 'derive', evidenceInvalid: true }),
    ]);
    expect(conditionObjects('uncovered', [...types, broken]).map((option) => option.value)).not.toContain('broken.items');
    expect(conditionObjects('unreferenced', [...types, broken]).map((option) => option.value)).toContain('broken.items');
  });

  it('keeps only the fields with independent for overlap, and only depends relations for cycle', () => {
    expect(conditionObjects('overlap', types).map((option) => option.value)).toEqual(['work.target']);
    expect(conditionObjects('cycle', types).map((option) => option.value)).toEqual(['work.depends']);
  });

  it('offers nothing when no type fits', () => {
    expect(conditionObjects('cycle', [plan])).toEqual([]);
    expect(conditionObjects('undone', [])).toEqual([]);
  });

  it('names the kind and the object with the labels of the types', () => {
    expect(conditionLabel('undone plan', types, zhCN.doc.trace)).toBe('没做完 计划');
    expect(conditionLabel('uncovered procedure.cases', types, zhCN.doc.trace)).toBe('未覆盖 测试规程 · 测试用例');
    expect(conditionLabel('unreferenced work.depends', types, zhCN.doc.trace)).toBe('未被指向 工作项 · 依赖');
    expect(conditionLabel('cycle work.depends', types, en.doc.trace)).toBe('Dependency cycle 工作项 · 依赖');
  });

  it('falls back to the raw names when the type or the field cannot be read', () => {
    const trace = zhCN.doc.trace;
    expect(conditionLabel('undone nosuchtype', types, trace)).toBe('没做完 nosuchtype');
    expect(conditionLabel('uncovered plan.nope', types, trace)).toBe('未覆盖 计划 · nope');
    expect(conditionLabel('uncovered nosuchtype.field', types, trace)).toBe('未覆盖 nosuchtype · field');
  });

  it('shows the raw value when it does not parse', () => {
    expect(conditionLabel('foo bar', types, zhCN.doc.trace)).toBe('foo bar');
    expect(conditionLabel('undone', types, zhCN.doc.trace)).toBe('undone');
  });
});

import { describe, expect, it } from 'vitest';
import type { JudgmentOption, TypeDef } from '../api/types';
import { en } from '../i18n/messages/en';
import { zhCN } from '../i18n/messages/zh-CN';
import { formatJudgment, judgmentKinds, judgmentLabel, optionsFor, parseJudgment, type JudgmentKind } from './condition';

const options: JudgmentOption[] = [
  { kind: 'undone', value: 'plan', label: '计划' },
  { kind: 'undone', value: 'work', label: '工作项' },
  { kind: 'uncovered', value: 'procedure.cases', label: '测试规程 · 测试用例' },
  { kind: 'unreferenced', value: 'work.depends', label: '工作项 · 依赖' },
  { kind: 'overlap', value: 'work.target', label: '工作项 · 被评审对象' },
  { kind: 'cycle', value: 'work.depends', label: '工作项 · 依赖' },
];

describe('a judgment', () => {
  it('lists the seven kinds in a fixed order', () => {
    expect(judgmentKinds).toEqual(['undone', 'unpassed', 'uncovered', 'unset', 'unreferenced', 'overlap', 'cycle']);
  });

  it('accepts the seven kinds with an object of the matching shape', () => {
    expect(parseJudgment('undone plan')).toEqual({ kind: 'undone', object: 'plan' });
    expect(parseJudgment('unpassed record')).toEqual({ kind: 'unpassed', object: 'record' });
    expect(parseJudgment('uncovered procedure.cases')).toEqual({ kind: 'uncovered', object: 'procedure.cases' });
    expect(parseJudgment('unset work.note')).toEqual({ kind: 'unset', object: 'work.note' });
    expect(parseJudgment('unreferenced procedure.cases')).toEqual({ kind: 'unreferenced', object: 'procedure.cases' });
    expect(parseJudgment('overlap work.target')).toEqual({ kind: 'overlap', object: 'work.target' });
    expect(parseJudgment('cycle work.depends')).toEqual({ kind: 'cycle', object: 'work.depends' });
    expect(parseJudgment('undone test_result')).toEqual({ kind: 'undone', object: 'test_result' });
    expect(parseJudgment('unset code_unit.component')).toEqual({ kind: 'unset', object: 'code_unit.component' });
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
    for (const text of bad) expect(parseJudgment(text), JSON.stringify(text)).toBeNull();
  });

  it('joins kind and object with exactly one space, and parseJudgment reads it back', () => {
    expect(formatJudgment('undone', 'plan')).toBe('undone plan');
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
      expect(parseJudgment(formatJudgment(kind, object))).toEqual({ kind, object });
    }
  });

  it('picks only the options of the chosen kind, in the order from the engine', () => {
    expect(optionsFor(options, 'undone')).toEqual([
      { kind: 'undone', value: 'plan', label: '计划' },
      { kind: 'undone', value: 'work', label: '工作项' },
    ]);
    expect(optionsFor(options, 'cycle')).toEqual([{ kind: 'cycle', value: 'work.depends', label: '工作项 · 依赖' }]);
    expect(optionsFor(options, 'unpassed')).toEqual([]);
  });

  it('accepts an optional scope after the object, spelled " in <anchor>" with exactly one field name', () => {
    expect(parseJudgment('undone task in milestone')).toEqual({ kind: 'undone', object: 'task', scope: 'milestone' });
    expect(parseJudgment('uncovered test_case.objectives in level')).toEqual({
      kind: 'uncovered',
      object: 'test_case.objectives',
      scope: 'level',
    });
    expect(parseJudgment('cycle work.depends in milestone')).toEqual({
      kind: 'cycle',
      object: 'work.depends',
      scope: 'milestone',
    });
  });

  it('rejects a scope that is missing, doubled, or not a field name', () => {
    const bad = [
      'undone task in',
      'undone task in ',
      'undone in milestone',
      'undone task in a.b',
      'undone task in milestone in level',
      'undone task  in milestone',
      'undone task in  milestone',
      'undone task In milestone',
      'undone task in _x',
      'undone work.depends in milestone',
      'uncovered plan in level',
    ];
    for (const text of bad) expect(parseJudgment(text), JSON.stringify(text)).toBeNull();
  });

  it('joins kind, object and scope with the separator, and adds nothing without a scope', () => {
    expect(formatJudgment('undone', 'task', 'milestone')).toBe('undone task in milestone');
    expect(formatJudgment('undone', 'task')).toBe('undone task');
    expect(formatJudgment('undone', 'task', '')).toBe('undone task');
    expect(parseJudgment(formatJudgment('undone', 'task', 'milestone'))).toEqual({
      kind: 'undone',
      object: 'task',
      scope: 'milestone',
    });
  });

  it('names the kind and the object with the labels from the engine', () => {
    expect(judgmentLabel('undone plan', options, zhCN.doc.trace)).toBe('没做完 计划');
    expect(judgmentLabel('uncovered procedure.cases', options, zhCN.doc.trace)).toBe('未覆盖 测试规程 · 测试用例');
    expect(judgmentLabel('unreferenced work.depends', options, zhCN.doc.trace)).toBe('未被指向 工作项 · 依赖');
    expect(judgmentLabel('cycle work.depends', options, en.doc.trace)).toBe('Dependency cycle 工作项 · 依赖');
  });

  it('falls back to the raw names when the engine did not offer the object', () => {
    const trace = zhCN.doc.trace;
    expect(judgmentLabel('undone nosuchtype', options, trace)).toBe('没做完 nosuchtype');
    expect(judgmentLabel('uncovered plan.nope', options, trace)).toBe('未覆盖 plan.nope');
  });

  it('says which field limits a scoped judgment, named by the holder type or by its raw name', () => {
    const holder: TypeDef = {
      name: 'criterion',
      label: 'Criterion',
      valid: true,
      issues: [],
      fields: [
        { name: 'title', type: 'string', required: true, label: 'Title' },
        { name: 'milestone', type: 'ref', required: false, label: '里程碑', of: ['milestone'] },
      ],
    };
    expect(judgmentLabel('undone work in milestone', options, zhCN.doc.trace, holder)).toBe('没做完 工作项（按里程碑限定）');
    expect(judgmentLabel('undone work in milestone', options, zhCN.doc.trace)).toBe('没做完 工作项（按milestone限定）');
    expect(judgmentLabel('undone work in milestone', options, en.doc.trace, holder)).toBe('Not done 工作项 (limited by 里程碑)');
    expect(judgmentLabel('undone work in nosuchfield', options, zhCN.doc.trace, holder)).toBe('没做完 工作项（按nosuchfield限定）');
  });

  it('shows the raw value when it does not parse', () => {
    expect(judgmentLabel('foo bar', options, zhCN.doc.trace)).toBe('foo bar');
    expect(judgmentLabel('undone', options, zhCN.doc.trace)).toBe('undone');
  });
});

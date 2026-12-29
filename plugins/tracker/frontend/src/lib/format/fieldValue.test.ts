import { describe, expect, it } from 'vitest';
import type { DocSummary, TypeDef } from '../api/types';
import { en } from '../i18n/messages/en';
import { zhCN } from '../i18n/messages/zh-CN';
import { fieldText } from './fieldValue';

// 启用了 trace/v1 的类型；判断句是字符串字段上标了 judgment 的那一个。
const type: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  extensions: { semantics: 'trace/v1' },
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo'], labels: { todo: 'To do' } },
    { name: 'milestone', type: 'ref', required: false, label: 'Milestone', of: ['milestone'] },
    { name: 'depends', type: 'refs', required: false, label: 'Depends', of: ['task'] },
    { name: 'assignee', type: 'strings', required: false, label: 'Assignee' },
    { name: 'condition', type: 'string', required: false, label: 'Condition', extensions: { judgment: true } },
  ],
};

const doc: DocSummary = {
  id: 'T-0001',
  number: 'T-0001',
  canHaveChildren: true,
  childFolder: 'T-0001',
  parentNumber: '',
  rev: 'r',
  collection: 'tasks',
  folder: '',
  path: 'tasks/T-0001.md',
  type: 'task',
  title: 'x',
  tags: [],
  fields: { title: 'x', state: 'todo', milestone: 'M-0002', depends: ['T-0003'] },
  editability: 'editable',
  hasErrors: false,
  issues: [],
};

describe('field text', () => {
  it('shows the title of a single reference when there is one, and the number otherwise', () => {
    const titles: Record<string, string> = { 'M-0002': 'Release 1.0' };
    expect(fieldText(doc, 'milestone', type, 'en')).toBe('M-0002');
    expect(fieldText(doc, 'milestone', type, 'en', (id) => titles[id])).toBe('Release 1.0');
    expect(fieldText({ ...doc, fields: { milestone: 'M-9999' } }, 'milestone', type, 'en', (id) => titles[id])).toBe(
      'M-9999',
    );
  });

  it('leaves reference lists as numbers and uses the labels of enums', () => {
    expect(fieldText(doc, 'depends', type, 'en', () => 'ignored')).toBe('T-0003');
    expect(fieldText(doc, 'state', type, 'en')).toBe('To do');
  });

  it('joins the people in a string list and shows nothing when there is none', () => {
    const people = (assignee: string[] | null): DocSummary => ({ ...doc, fields: { ...doc.fields, assignee } });
    expect(fieldText(people(['ZL', 'JR']), 'assignee', type, 'en')).toBe('ZL, JR');
    expect(fieldText(people(['ZL']), 'assignee', type, 'en')).toBe('ZL');
    expect(fieldText(people([]), 'assignee', type, 'en')).toBe('');
    expect(fieldText(people(null), 'assignee', type, 'zh-CN')).toBe('');
  });
});

describe('a judgment', () => {
  it('is spelled out with the names of the types, fields and values when told the types, and shown raw otherwise', () => {
    const withJudgment = (condition: string): DocSummary => ({ ...doc, fields: { ...doc.fields, condition } });
    const milestone: TypeDef = {
      name: 'milestone',
      label: 'Milestone',
      valid: true,
      issues: [],
      fields: [{ name: 'state', type: 'enum', required: false, label: 'State', values: ['planned', 'reached'], labels: { planned: 'Planned' } }],
    };
    const context = { types: [type, milestone], trace: en.doc.trace };
    // 不给 context：原值。
    expect(fieldText(withJudgment('all task state in todo'), 'condition', type, 'en')).toBe('all task state in todo');
    expect(fieldText(withJudgment('all task state in todo'), 'condition', type, 'en', undefined, context)).toBe('Every Task State is To do');
    expect(fieldText(withJudgment('any task state in todo,doing'), 'condition', type, 'en', undefined, context)).toBe('Any Task State is To do, doing');
    // has <字段>：附加条件的字段在对面那一篇上，名字取自它指向的类型。
    expect(fieldText(withJudgment('all task has milestone where state in planned'), 'condition', type, 'en', undefined, context)).toBe(
      'Every Task has Milestone, where State is Planned',
    );
    // has <类型>.<字段>
    expect(
      fieldText(withJudgment('all task has task.depends'), 'condition', type, 'zh-CN', undefined, {
        ...context,
        trace: zhCN.doc.trace,
      }),
    ).toBe('全部Task 有Task的Depends指向');
    // 限定了范围的接一句按哪个字段限定：锚点的名字取自写这个字段的类型（这里的类型自己就有 milestone 字段）。
    expect(fieldText(withJudgment('all task of milestone if state in todo'), 'condition', type, 'en', undefined, context)).toBe(
      'Every Task (limited by Milestone), if any State is To do',
    );
    // 找不到名字的退回原名；切不开的照原值显示。
    expect(fieldText(withJudgment('all nosuchtype state in todo'), 'condition', type, 'en', undefined, context)).toBe(
      'Every nosuchtype state is todo',
    );
    expect(fieldText(withJudgment('foo bar'), 'condition', type, 'en', undefined, context)).toBe('foo bar');
  });
});

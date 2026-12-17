import { describe, expect, it } from 'vitest';
import type { DocSummary, TypeDef } from '../api/types';
import { fieldText } from './fieldValue';

const type: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo'], labels: { todo: 'To do' } },
    { name: 'milestone', type: 'ref', required: false, label: 'Milestone', of: 'milestone' },
    { name: 'depends', type: 'refs', required: false, label: 'Depends', of: 'task' },
    { name: 'assignee', type: 'strings', required: false, label: 'Assignee' },
  ],
};

const doc: DocSummary = {
  id: 'T-0001',
  rev: 'r',
  collection: 'tasks',
  folder: '',
  path: 'tasks/T-0001.md',
  type: 'task',
  title: 'x',
  tags: [],
  fields: { title: 'x', state: 'todo', milestone: 'M-0002', depends: ['T-0003'] },
  editable: true,
  configError: false,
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

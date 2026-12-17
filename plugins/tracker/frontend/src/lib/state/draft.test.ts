import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import { draftId } from '../router/route';
import { draftChanged, draftDoc, draftFields, draftValues, missingRequired } from './draft';
import { requestDraft, takeDraft, waitingForAnother } from './draftRequest';

const field = (name: string, extra: Partial<FieldDef> = {}): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});

// 种子里的任务：标题必填，状态有默认值，负责人是列表。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    field('title', { required: true, focus: true }),
    field('state', { type: 'enum', values: ['todo', 'done'], default: 'todo' }),
    field('assignee', { type: 'strings' }),
    field('created', { type: 'datetime', managed: 'created' }),
  ],
};

const names = (fields: FieldDef[]) => fields.map((item) => item.name);

describe('how a draft opens', () => {
  it('starts from the defaults of the type plus whatever was carried in', () => {
    expect(draftFields(task, {})).toEqual({ state: 'todo' });
    expect(draftFields(task, { state: 'doing', assignee: ['bob'] })).toEqual({ state: 'doing', assignee: ['bob'] });
  });

  it('leaves a required field blank instead of filling a placeholder', () => {
    expect('title' in draftFields(task, {})).toBe(false);
    expect(draftFields(null, { state: 'doing' })).toEqual({ state: 'doing' });
  });

  it('stands in for the file with a document the property panel can work with', () => {
    const doc = draftDoc('tasks', 'task', 'SYS', { state: 'todo' });
    expect(doc.id).toBe(draftId);
    expect(doc.rev).toBe('');
    expect(doc.path).toBe('');
    expect(doc.collection).toBe('tasks');
    expect(doc.folder).toBe('SYS');
    expect(doc.type).toBe('task');
    expect(doc.editable).toBe(true);
    expect(doc.hasErrors).toBe(false);
    expect(doc.fields).toEqual({ state: 'todo' });
  });
});

describe('whether a draft was changed', () => {
  const start = { fields: { state: 'todo' }, tags: [], body: '' };

  it('is untouched when nothing moved', () => {
    expect(draftChanged(start, { state: 'todo' }, [], '')).toBe(false);
  });

  it('does not care about the order of the keys', () => {
    expect(draftChanged({ fields: { state: 'todo', assignee: ['a'] }, tags: [], body: '' }, { assignee: ['a'], state: 'todo' }, [], '')).toBe(
      false,
    );
  });

  it('notices a typed title, another value in a field, a tag and text in the body', () => {
    expect(draftChanged(start, { state: 'todo', title: '登录' }, [], '')).toBe(true);
    expect(draftChanged(start, { state: 'done' }, [], '')).toBe(true);
    expect(draftChanged(start, { state: 'todo' }, ['web'], '')).toBe(true);
    expect(draftChanged(start, { state: 'todo' }, [], '## 描述\n\n第一行\n')).toBe(true);
  });

  it('counts clearing a value as a change, even though nothing is sent for it', () => {
    expect(draftChanged(start, { state: null }, [], '')).toBe(true);
    expect(draftChanged({ fields: { assignee: ['a'] }, tags: [], body: '' }, { assignee: [] }, [], '')).toBe(true);
  });
});

describe('saving a draft', () => {
  it('sends only the values that are filled', () => {
    expect(draftValues({ title: '登录', state: null, assignee: [], due: '' })).toEqual({ title: '登录' });
    expect(draftValues({ assignee: ['bob', 'carol'] })).toEqual({ assignee: ['bob', 'carol'] });
  });

  it('names the required fields that are still blank, ignoring managed ones', () => {
    expect(names(missingRequired(task, { state: 'todo' }))).toEqual(['title']);
    expect(names(missingRequired(task, { state: 'todo', assignee: [] }))).toEqual(['title']);
    expect(missingRequired(task, { state: 'todo', title: '登录' })).toEqual([]);
    expect(missingRequired(null, {})).toEqual([]);
  });
});

describe('handing a draft to the dialog', () => {
  it('is taken once, and only by the collection it was meant for', () => {
    requestDraft({ collection: 'tasks', folder: 'SYS', initial: { state: 'doing' }, mkdir: true });
    // 页面还在别的集合上：这时不能先开一篇。
    expect(waitingForAnother('milestones')).toBe(true);
    expect(takeDraft('milestones')).toBeNull();
    expect(waitingForAnother('tasks')).toBe(false);
    expect(takeDraft('tasks')).toEqual({ collection: 'tasks', folder: 'SYS', initial: { state: 'doing' }, mkdir: true });
    // 用一次就取走：之后刷新页面，地址上留着草稿的记号，取到的是空的。
    expect(takeDraft('tasks')).toBeNull();
    expect(waitingForAnother('milestones')).toBe(false);
  });
});

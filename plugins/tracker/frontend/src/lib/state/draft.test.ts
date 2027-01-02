import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import { draftChanged, draftDoc, draftFields, draftValues, initialForCreate, initialFromSingleRefFilters, missingRequired } from './draft';
import { clearFilters, parseListState, toBoardState, toTreeState } from './listState';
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
    field('title', { required: true, extensions: { focus: true } }),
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
    expect(doc.id).toBe('');
    expect(doc.rev).toBe('');
    expect(doc.path).toBe('');
    expect(doc.collection).toBe('tasks');
    expect(doc.folder).toBe('SYS');
    expect(doc.type).toBe('task');
    expect(doc.editability).toBe('editable');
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

describe('what a draft starts with when the list is filtered', () => {
  const linked: TypeDef = {
    ...task,
    fields: [...task.fields, field('project', { type: 'ref', of: ['project'] }), field('requirement', { type: 'ref', of: ['requirement'] })],
  };
  const filtered = (search: string) => parseListState('?col=tasks&' + search.replace(/^\?/, ''));

  it('carries the one reference value the list is filtered by', () => {
    expect(initialFromSingleRefFilters(linked, filtered('?in.project=P-0001'))).toEqual({ project: 'P-0001' });
    expect(initialFromSingleRefFilters(linked, filtered('?in.project=P-0001&in.requirement=REQ-001'))).toEqual({
      project: 'P-0001',
      requirement: 'REQ-001',
    });
    // 关键字和标签不影响。
    expect(initialFromSingleRefFilters(linked, filtered('?q=登录&tag=web&in.project=P-0001'))).toEqual({ project: 'P-0001' });
  });

  it('carries nothing when the filter does not name exactly one value', () => {
    expect(initialFromSingleRefFilters(linked, filtered('?in.project=P-0001&in.project=P-0002'))).toEqual({});
    expect(initialFromSingleRefFilters(linked, filtered('?unset.project=1'))).toEqual({});
    // 筛选条上取值片和“未设置”片可以同时开着。
    expect(initialFromSingleRefFilters(linked, filtered('?in.project=P-0001&unset.project=1'))).toEqual({});
    expect(initialFromSingleRefFilters(linked, filtered('?in.project=P-0001&other.project=1'))).toEqual({});
    expect(initialFromSingleRefFilters(linked, filtered('?in.project=P-0001&from.project=2026-01-01'))).toEqual({});
    expect(initialFromSingleRefFilters(linked, filtered('?in.project='))).toEqual({});
  });

  // 语义条件的目标写成“类型.字段”：不是本集合的列，更不是初值。
  it('ignores the semantic conditions: their target is a relation, never a field to carry', () => {
    expect(initialFromSingleRefFilters(linked, filtered('?unreferenced.task.requirement=1&in.project=P-0001'))).toEqual({ project: 'P-0001' });
    expect(initialFromSingleRefFilters(linked, filtered('?unsourced.task.requirement=1&unreached.criterion.milestone=1&unmet.task=1'))).toEqual({});
  });

  it('only looks at reference fields the type declares', () => {
    expect(initialFromSingleRefFilters(linked, filtered('?in.assignee=bob'))).toEqual({});
    expect(initialFromSingleRefFilters(linked, filtered('?in.state=todo'))).toEqual({});
    expect(initialFromSingleRefFilters(task, filtered('?in.project=P-0001'))).toEqual({});
    expect(initialFromSingleRefFilters(null, filtered('?in.project=P-0001'))).toEqual({});
    // 清掉筛选之后，新建不再带着项目。
    expect(initialFromSingleRefFilters(linked, clearFilters(filtered('?in.project=P-0001')))).toEqual({});
  });

  it('keeps carrying it on the board and in the tree, which only drop their own dimension', () => {
    const list = filtered('?in.project=P-0001&in.state=todo');
    expect(initialFromSingleRefFilters(linked, toBoardState(list, 'state'))).toEqual({ project: 'P-0001' });
    expect(initialFromSingleRefFilters(linked, toTreeState(list))).toEqual({ project: 'P-0001' });
  });

  it('puts what the caller gives over the filter', () => {
    const list = filtered('?in.project=P-0001');
    // 看板某一列的取值、树里“新建子项”带过来的上下文引用更具体。
    expect(initialForCreate(linked, list, { state: 'doing' })).toEqual({ project: 'P-0001', state: 'doing' });
    expect(initialForCreate(linked, list, { project: 'P-0002' })).toEqual({ project: 'P-0002' });
    expect(initialForCreate(linked, clearFilters(list), { state: 'doing' })).toEqual({ state: 'doing' });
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

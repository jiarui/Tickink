import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import { focusFieldOf, formFields, placeholderFields } from './create';

const field = (name: string, extra: Partial<FieldDef> = {}): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});

// 种子里的任务：标题有占位值，新建的草稿打开之后焦点落在标题上。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    field('title', { required: true, placeholder: '无标题', focus: true }),
    field('state', { type: 'enum', values: ['todo', 'done'], default: 'todo' }),
    field('due', { type: 'date' }),
    field('assignee', { type: 'strings' }),
    field('milestone', { type: 'ref', of: ['milestone'] }),
    field('created', { type: 'datetime', managed: 'created' }),
  ],
};

// 种子里的里程碑：多半是在任务里就地新建的，标题和目标日期都要问。
const milestone: TypeDef = {
  ...task,
  name: 'milestone',
  label: 'Milestone',
  fields: [
    field('title', { required: true, placeholder: '无标题', focus: true, ask: true }),
    field('due', { type: 'date', ask: true }),
    field('created', { type: 'datetime', managed: 'created' }),
  ],
};

const names = (fields: FieldDef[]) => fields.map((item) => item.name);

describe('values filled without asking', () => {
  it('fills the declared placeholder of a required field the form does not ask', () => {
    expect(placeholderFields(task, {})).toEqual({ title: '无标题' });
  });

  it('leaves values it was given alone', () => {
    expect(placeholderFields(task, { state: 'doing' })).toEqual({ title: '无标题' });
    expect(placeholderFields(task, { title: '写好了' })).toEqual({});
  });

  it('never invents a placeholder', () => {
    const bare: TypeDef = { ...task, fields: [field('title', { required: true })] };
    expect(placeholderFields(bare, {})).toEqual({});
    expect(names(formFields(bare, {}))).toEqual(['title']);
  });

  it('ignores defaults and managed fields', () => {
    const defaulted: TypeDef = {
      ...task,
      fields: [field('size', { type: 'enum', values: ['s', 'l'], required: true, default: 's' })],
    };
    expect(formFields(defaulted, {})).toEqual([]);

    const managed: TypeDef = { ...task, fields: [{ ...task.fields[5], required: true }] };
    expect(formFields(managed, {})).toEqual([]);
  });

  it('does nothing when the type is unknown', () => {
    expect(placeholderFields(null, {})).toEqual({});
    expect(formFields(null, {})).toEqual([]);
    expect(focusFieldOf(null)).toBeNull();
  });
});

describe('the form for new documents', () => {
  it('asks the declared ask fields, plus the required fields that still lack a value', () => {
    expect(names(formFields(milestone, {}))).toEqual(['title', 'due']);

    const picky: TypeDef = { ...milestone, fields: [...milestone.fields, field('owner', { type: 'ref', required: true })] };
    expect(names(formFields(picky, {}))).toEqual(['title', 'due', 'owner']);
    expect(names(formFields(picky, { owner: 'T-0001' }))).toEqual(['title', 'due']);
  });

  it('keeps asking an ask field even when a value was given, so the form shows it pre-filled', () => {
    expect(names(formFields(milestone, { due: '2026-12-20' }))).toEqual(['title', 'due']);
  });

  it('asks nothing that the type did not declare', () => {
    expect(formFields(task, {})).toEqual([]);
  });
});

describe('the focus when a draft opens', () => {
  it('goes to the one field that declared focus', () => {
    expect(focusFieldOf(task)).toBe('title');
    expect(focusFieldOf(milestone)).toBe('title');
  });

  it('stays put when no field declared it', () => {
    expect(focusFieldOf({ ...task, fields: [field('title', { required: true })] })).toBeNull();
  });
});

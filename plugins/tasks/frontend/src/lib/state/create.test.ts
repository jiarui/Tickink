import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import { needsPrompt, placeholderFields } from './create';

const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'done'], default: 'todo' },
    { name: 'due', type: 'date', required: false, label: 'Due' },
    { name: 'assignee', type: 'strings', required: false, label: 'Assignee' },
    { name: 'milestone', type: 'ref', required: false, label: 'Milestone', of: 'milestone' },
    { name: 'created', type: 'datetime', required: false, label: 'Created', managed: 'created' },
  ],
};

describe('creating without the prompt', () => {
  it('asks nothing when only the title is missing, and gives it the placeholder', () => {
    expect(needsPrompt(task, {})).toBe(false);
    expect(placeholderFields(task, {}, '无标题')).toEqual({ title: '无标题' });
  });

  it('leaves values it was given alone', () => {
    const fromColumn = { state: 'doing' };
    expect(needsPrompt(task, fromColumn)).toBe(false);
    expect(placeholderFields(task, fromColumn, '无标题')).toEqual({ title: '无标题' });
    expect(placeholderFields(task, { title: '写好了' }, '无标题')).toEqual({});
  });

  it('asks when a missing required field is not a string', () => {
    const picky: TypeDef = {
      ...task,
      fields: [...task.fields, { name: 'size', type: 'enum', required: true, label: 'Size', values: ['s', 'l'] }],
    };
    expect(needsPrompt(picky, {})).toBe(true);
    expect(needsPrompt(picky, { size: 'l' })).toBe(false);

    const dated: TypeDef = { ...task, fields: [...task.fields, { name: 'due', type: 'date', required: true, label: 'Due' }] };
    expect(needsPrompt(dated, {})).toBe(true);
    // 小窗照旧弹出，但缺的字符串仍然有占位值可用。
    expect(placeholderFields(dated, {}, '无标题')).toEqual({ title: '无标题' });
  });

  it('never offers placeholders for list fields, even when they are required', () => {
    const owned: TypeDef = { ...task, fields: [{ name: 'assignee', type: 'strings', required: true, label: 'Assignee' }] };
    expect(needsPrompt(owned, {})).toBe(true);
    expect(placeholderFields(owned, {}, '无标题')).toEqual({});
  });

  it('ignores defaults and managed fields', () => {
    const defaulted: TypeDef = {
      ...task,
      fields: [{ name: 'size', type: 'enum', required: true, label: 'Size', values: ['s', 'l'], default: 's' }],
    };
    expect(needsPrompt(defaulted, {})).toBe(false);

    const managed: TypeDef = { ...task, fields: [{ ...task.fields[5], required: true }] };
    expect(needsPrompt(managed, {})).toBe(false);
  });

  it('creates nothing to ask for when the type is unknown', () => {
    expect(needsPrompt(null, {})).toBe(false);
    expect(placeholderFields(null, {}, '无标题')).toEqual({});
  });
});

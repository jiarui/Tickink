import { describe, expect, it } from 'vitest';
import type { FieldDef, TypeDef } from '../api/types';
import { deadlineFieldsOf, dueBadgesOf, dueStatus, isDeadline, isSettled } from './due';

// 照种子里任务的样子：类型启用了 trace/v1，状态字段写了 done；截止日期上声明了 deadline。
const due: FieldDef = { name: 'due', type: 'date', required: false, label: '截止日期', extensions: { deadline: true } };
const built: FieldDef = { name: 'built', type: 'date', required: false, label: '构建日期' };
const state: FieldDef = {
  name: 'state',
  type: 'enum',
  required: false,
  label: '状态',
  values: ['todo', 'doing', 'done', 'dropped'],
  extensions: { done: ['done'], dropped: ['dropped'] },
};
const taskType: TypeDef = {
  name: 'sample',
  label: '示例',
  valid: true,
  issues: [],
  extensions: { semantics: 'trace/v1' },
  fields: [due, built, state, { name: 'title', type: 'string', required: true, label: '标题' }],
};

describe('deadline fields', () => {
  it('are the date fields that declare deadline: true, in declaration order', () => {
    expect(deadlineFieldsOf(taskType).map((field) => field.name)).toEqual(['due']);
    expect(deadlineFieldsOf(null)).toEqual([]);
    expect(deadlineFieldsOf(undefined)).toEqual([]);
  });

  it('ignore the declaration on other field types, or with a value other than true', () => {
    expect(isDeadline({ type: 'datetime', extensions: { deadline: true } })).toBe(false);
    expect(isDeadline({ type: 'date', extensions: { deadline: 'yes' } })).toBe(false);
    expect(isDeadline({ type: 'date', extensions: { deadline: false } })).toBe(false);
    expect(isDeadline({ type: 'date', extensions: {} })).toBe(false);
    expect(isDeadline({ type: 'date' })).toBe(false);
  });
});

describe('dueStatus', () => {
  const today = '2026-12-31';

  it('reports how many days overdue, however far back', () => {
    expect(dueStatus('2026-12-30', today)).toEqual({ kind: 'overdue', days: 1 });
    expect(dueStatus('2026-11-30', today)).toEqual({ kind: 'overdue', days: 31 });
    expect(dueStatus('2026-01-01', today)).toEqual({ kind: 'overdue', days: 364 });
  });

  it('reports today', () => {
    expect(dueStatus(today, today)).toEqual({ kind: 'today', days: 0 });
  });

  it('reports the next six days as due soon, and nothing from the seventh day on', () => {
    expect(dueStatus('2027-01-01', today)).toEqual({ kind: 'soon', days: 1 });
    expect(dueStatus('2027-01-06', today)).toEqual({ kind: 'soon', days: 6 });
    expect(dueStatus('2027-01-07', today)).toBeNull();
    expect(dueStatus('2027-06-01', today)).toBeNull();
  });

  it('gives nothing without a value, or with text that is not a date', () => {
    expect(dueStatus(undefined, today)).toBeNull();
    expect(dueStatus(null, today)).toBeNull();
    expect(dueStatus(20261231, today)).toBeNull();
    expect(dueStatus('next monday', today)).toBeNull();
  });
});

describe('isSettled', () => {
  it('is true on a done value and on a dropped value of the lifecycle field', () => {
    expect(isSettled(taskType, { state: 'done' })).toBe(true);
    expect(isSettled(taskType, { state: 'dropped' })).toBe(true);
  });

  it('is false on other values, without a value, or with a value that is not text', () => {
    expect(isSettled(taskType, { state: 'todo' })).toBe(false);
    expect(isSettled(taskType, { state: 'doing' })).toBe(false);
    expect(isSettled(taskType, {})).toBe(false);
    expect(isSettled(taskType, { state: ['done'] })).toBe(false);
  });

  it('is false for a type that has no lifecycle field to read', () => {
    const plain: TypeDef = { ...taskType, extensions: {} };
    expect(isSettled(plain, { state: 'done' })).toBe(false);
    expect(isSettled(null, { state: 'done' })).toBe(false);
  });
});

describe('dueBadgesOf', () => {
  const today = '2026-12-31';

  it('gives one badge per deadline field that is in the window', () => {
    expect(dueBadgesOf(taskType, { due: '2026-12-29', built: '2020-01-01' }, today)).toEqual([
      { field: 'due', status: { kind: 'overdue', days: 2 } },
    ]);
    expect(dueBadgesOf(taskType, { due: '2027-01-03' }, today)).toEqual([
      { field: 'due', status: { kind: 'soon', days: 3 } },
    ]);
    expect(dueBadgesOf(taskType, { due: '2027-06-01' }, today)).toEqual([]);
    expect(dueBadgesOf(taskType, {}, today)).toEqual([]);
  });

  it('gives nothing once the document is done or dropped', () => {
    expect(dueBadgesOf(taskType, { due: '2026-12-01', state: 'done' }, today)).toEqual([]);
    expect(dueBadgesOf(taskType, { due: '2026-12-01', state: 'dropped' }, today)).toEqual([]);
    expect(dueBadgesOf(taskType, { due: '2026-12-01', state: 'todo' }, today)).toHaveLength(1);
  });

  it('still reminds for types that have no lifecycle field', () => {
    const plain: TypeDef = { ...taskType, extensions: {} };
    expect(dueBadgesOf(plain, { due: '2026-12-01', state: 'done' }, today)).toEqual([
      { field: 'due', status: { kind: 'overdue', days: 30 } },
    ]);
  });
});

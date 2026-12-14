import { describe, expect, it } from 'vitest';
import type { Collection, TypeDef } from '../api/types';
import { quickCreateFields, quickCreateTarget } from './quickCreate';

const milestone: TypeDef = {
  name: 'milestone',
  label: 'Milestone',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'due', type: 'date', required: false, label: 'Target date' },
    { name: 'notes', type: 'string', required: false, label: 'Notes' },
    { name: 'owner', type: 'strings', required: false, label: 'Owner' },
    { name: 'created', type: 'datetime', required: false, label: 'Created', managed: 'created' },
  ],
};

const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'done'], default: 'todo' },
    { name: 'milestone', type: 'ref', required: false, label: 'Milestone', of: 'milestone' },
    { name: 'parent', type: 'ref', required: false, label: 'Parent' },
  ],
};

const collection = (name: string, type: string): Collection => ({
  name,
  type,
  idPrefix: '',
  storage: '',
  defaultView: 'list',
  views: [],
  render: { rawHtml: false },
  configError: false,
  docCount: 0,
  folders: [],
  issues: [],
});

const collections = [collection('tasks', 'task'), collection('milestones', 'milestone')];

const doc = { collection: 'tasks', folder: '官网改版', type: task };
const field = (name: string) => task.fields.find((item) => item.name === name)!;

describe('creating a referenced document in place', () => {
  it('asks for the required simple fields and every date field', () => {
    expect(quickCreateFields(milestone).map((item) => item.name)).toEqual(['title', 'due']);
  });

  it('builds into the first collection of the target type, at its root', () => {
    const target = quickCreateTarget(field('milestone'), doc, [task, milestone], collections);
    expect(target).not.toBeNull();
    expect(target?.collection).toBe('milestones');
    expect(target?.folder).toBe('');
    expect(target?.type).toBe(milestone);
  });

  it("stays in the document's own collection and folder when the type is the same", () => {
    const target = quickCreateTarget(field('parent'), doc, [task, milestone], collections);
    expect(target?.collection).toBe('tasks');
    expect(target?.folder).toBe('官网改版');
  });

  it('offers nothing without a collection, a type or a dropdown', () => {
    expect(quickCreateTarget(field('milestone'), doc, [task], collections)).toBeNull();
    expect(quickCreateTarget(field('milestone'), doc, [task, milestone], [collections[0]])).toBeNull();
    expect(quickCreateTarget(task.fields[1], doc, [task, milestone], collections)).toBeNull();
  });

  it('offers nothing when a required field cannot be asked in the small dialog', () => {
    const picky: TypeDef = { ...milestone, fields: [...milestone.fields, { name: 'owner', type: 'ref', required: true, label: 'Owner' }] };
    expect(quickCreateTarget(field('milestone'), doc, [task, picky], collections)).toBeNull();
    const managedOnly: TypeDef = { ...milestone, fields: [{ ...milestone.fields[4], required: true }] };
    expect(quickCreateTarget(field('milestone'), doc, [task, managedOnly], collections)).not.toBeNull();
  });
});

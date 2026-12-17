import { describe, expect, it } from 'vitest';
import type { Collection, Facets, TypeDef } from '../api/types';
import { countOf, distributionOf, referrerCreateTarget, referrerGroups, referrerParams } from './referrers';

const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'done'] },
    { name: 'requirement', type: 'ref', required: false, label: 'Requirement', of: 'requirement' },
    { name: 'depends', type: 'refs', required: false, label: 'Depends on', of: 'task' },
    { name: 'parent', type: 'ref', required: false, label: 'Parent' },
    { name: 'estimate', type: 'number', required: false, label: 'Estimate' },
  ],
};
const requirement: TypeDef = {
  name: 'requirement',
  label: 'Requirement',
  valid: true,
  issues: [],
  fields: [{ name: 'title', type: 'string', required: true, label: 'Title' }],
};
const testcase: TypeDef = {
  name: 'testcase',
  label: 'Test case',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'covers', type: 'refs', required: false, label: 'Covers', of: 'requirement' },
  ],
};

const collection = (name: string, type: string): Collection => ({
  name,
  type,
  idPrefix: '',
  idWidth: 4,
  idFormat: ['prefix', 'number'],
  storage: '',
  defaultView: 'list',
  views: [],
  render: { rawHtml: false },
  configError: false,
  docCount: 0,
  folders: [],
  issues: [],
});
const collections = [
  collection('tasks', 'task'),
  collection('tasks/archive', 'task'),
  collection('requirements', 'requirement'),
  collection('testcases', 'testcase'),
];
const names = (groups: { collection: string; field: { name: string } }[]): string[] =>
  groups.map((group) => `${group.collection}.${group.field.name}`);

describe('who refers to a document', () => {
  it('finds every field that points at the document type, in every collection of that type', () => {
    const groups = referrerGroups('requirement', 'requirements', [task, requirement, testcase], collections);
    expect(names(groups)).toEqual(['tasks.requirement', 'tasks/archive.requirement', 'testcases.covers']);
  });

  it('reads a field without of as pointing at its own collection only', () => {
    // depends 写了 of: task：任务的两个集合都要找。parent 没写 of：只认文档自己所在的集合。
    const groups = referrerGroups('task', 'tasks/archive', [task, requirement], collections);
    expect(names(groups)).toEqual(['tasks.depends', 'tasks/archive.depends', 'tasks/archive.parent']);
    // 字符串、数字字段不是引用；指向别的类型的字段不算。
    expect(names(referrerGroups('milestone', 'milestones', [task, requirement], collections))).toEqual([]);
    expect(referrerGroups('requirement', 'requirements', [requirement], collections)).toEqual([]);
  });

  it('queries a single reference by equality and a reference list by containment', () => {
    const groups = referrerGroups('requirement', 'requirements', [task, testcase], collections);
    const single = groups.find((group) => group.field.name === 'requirement');
    const list = groups.find((group) => group.field.name === 'covers');
    expect([...referrerParams(single!, 'R-0001')]).toEqual([
      ['name', 'tasks'],
      ['in.requirement', 'R-0001'],
    ]);
    expect([...referrerParams(list!, 'R-0001')]).toEqual([
      ['name', 'testcases'],
      ['has.covers', 'R-0001'],
    ]);
  });
});

describe('what a referrer group shows', () => {
  it('spreads the matches over the first enum field of the type', () => {
    expect(distributionOf(task)?.name).toBe('state');
    expect(distributionOf(requirement)).toBeUndefined();
    const facets: Facets = {
      total: 3,
      tags: [],
      fields: [
        { field: 'state', values: [{ value: 'todo', count: 1 }, { value: 'done', count: 2 }], unset: 0 },
        { field: 'estimate', values: [{ value: '3', count: 1 }], unset: 2 },
      ],
    };
    expect(countOf(facets, 'state', 'done')).toBe(2);
    expect(countOf(facets, 'state', 'doing')).toBe(0);
    expect(countOf(null, 'state', 'todo')).toBe(0);
  });

  it('builds the new document beside the current one when the type is the same', () => {
    const groups = referrerGroups('task', 'tasks/archive', [task], collections);
    const group = groups.find((item) => item.collection === 'tasks/archive' && item.field.name === 'depends');
    const target = referrerCreateTarget(group!, { id: 'T-0004', collection: 'tasks/archive', folder: 'Q1' }, collections);
    expect(target).toMatchObject({ collection: 'tasks/archive', folder: 'Q1', initial: { depends: ['T-0004'] } });
  });

  it('builds into the only collection of the other type, carrying the reference', () => {
    const [group] = referrerGroups('requirement', 'requirements', [task, requirement], collections);
    // 任务有两个集合，当前文档不在其中：分不清该建在哪个。
    expect(referrerCreateTarget(group, { id: 'R-0001', collection: 'requirements', folder: '' }, collections)).toBeNull();

    const single = [collection('tasks', 'task'), collection('requirements', 'requirement')];
    const [only] = referrerGroups('requirement', 'requirements', [task, requirement], single);
    expect(referrerCreateTarget(only, { id: 'R-0001', collection: 'requirements', folder: 'x' }, single)).toEqual({
      type: task,
      collection: 'tasks',
      folder: '',
      initial: { requirement: 'R-0001' },
    });
  });
});

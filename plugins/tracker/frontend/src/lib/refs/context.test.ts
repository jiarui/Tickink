import { describe, expect, it } from 'vitest';
import type { FieldDef, FieldValue, TypeDef } from '../api/types';
import { buildContextInitial, contextInitial } from './context';

const field = (name: string, extra: Partial<FieldDef> = {}): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const ref = (name: string, of?: string): FieldDef =>
  field(name, of === undefined ? { type: 'ref' } : { type: 'ref', of: [of] });
const type = (name: string, fields: FieldDef[]): TypeDef => ({ name, label: name, valid: true, issues: [], fields });

// 种子里和上下文有关的字段。parent 是指向自己这个类型的引用，任务和项目上各放一个。
const project = type('project', [field('title', { required: true }), field('state', { type: 'enum', values: ['active'] }), ref('parent', 'project')]);
const milestone = type('milestone', [field('title', { required: true }), ref('project', 'project')]);
const requirement = type('requirement', [
  field('title', { required: true }),
  field('state', { type: 'enum', values: ['draft', 'accepted'] }),
  field('requester', { type: 'strings' }),
  ref('project', 'project'),
  ref('milestone', 'milestone'),
]);
const task = type('task', [
  field('title', { required: true }),
  field('state', { type: 'enum', values: ['todo'] }),
  field('assignee', { type: 'strings' }),
  ref('project', 'project'),
  ref('milestone', 'milestone'),
  ref('requirement', 'requirement'),
  field('depends', { type: 'refs', of: ['task'] }),
  ref('parent', 'task'),
]);

const carried = (from: TypeDef | null, fields: Record<string, FieldValue>, to: TypeDef | null): Record<string, FieldValue> =>
  contextInitial({ type: from, fields }, to);

describe('references carried from the document a new one is created from', () => {
  it('carries the references both types declare with the same name and target', () => {
    // 从需求新建任务：需求和任务都有项目和里程碑，状态、提出人是需求自己的，不带。
    expect(carried(requirement, { project: 'P-0001', milestone: 'M-0001', state: 'accepted', requester: ['bob'] }, task)).toEqual({
      project: 'P-0001',
      milestone: 'M-0001',
    });
    // 从里程碑新建任务：只有项目是两边都有的。
    expect(carried(milestone, { project: 'P-0001', title: '上线' }, task)).toEqual({ project: 'P-0001' });
    // 从里程碑新建需求，项目也跟着走。
    expect(carried(milestone, { project: 'P-0001' }, requirement)).toEqual({ project: 'P-0001' });
  });

  it('carries them into a child of the same type, and nothing else', () => {
    const parent = { project: 'P-0001', milestone: 'M-0001', requirement: 'REQ-001', state: 'doing', assignee: ['bob'], depends: ['T-0009'], parent: 'T-0000' };
    expect(carried(task, parent, task)).toEqual({ project: 'P-0001', milestone: 'M-0001', requirement: 'REQ-001' });
  });

  it('gives nothing when the source type has no reference the target shares', () => {
    // 项目自己没有引用字段：从项目新建需求、任务、里程碑时，指向项目的那一个由追溯面板显式给。
    expect(carried(project, { title: '官网改版' }, task)).toEqual({});
  });

  it('only writes fields the target type declares', () => {
    // 只补了项目字段的需求，遇上还没补这个字段的任务类型：什么都不写，引擎不接受没声明的键。
    const oldTask = type('task', task.fields.filter((item) => item.name !== 'project'));
    expect(carried(requirement, { project: 'P-0001', milestone: 'M-0001' }, oldTask)).toEqual({ milestone: 'M-0001' });
    expect(carried(requirement, { project: 'P-0001' }, null)).toEqual({});
    expect(carried(null, { project: 'P-0001' }, task)).toEqual({});
  });

  it('skips values that are not set', () => {
    expect(carried(requirement, { project: '', milestone: null }, task)).toEqual({});
    expect(carried(requirement, { project: '  ' }, task)).toEqual({});
  });

  it('needs the same target type on both sides', () => {
    // 一边没写 of，或者两边指向不同的类型：名字一样也不是同一个归属。
    const loose = type('requirement', [field('title'), ref('project')]);
    expect(carried(loose, { project: 'P-0001' }, task)).toEqual({});
    const other = type('requirement', [field('title'), ref('project', 'program')]);
    expect(carried(other, { project: 'PR-0001' }, task)).toEqual({});
    expect(carried(task, { parent: 'T-0000' }, type('other', [ref('parent')]))).toEqual({});
  });

  it('does not carry a reference that points at the source type itself', () => {
    // parent 指向任务自己：子任务的上级是眼前这一篇，不是它的上级。
    expect(carried(task, { parent: 'T-0000', project: 'P-0001' }, task)).toEqual({ project: 'P-0001' });
    expect(carried(project, { parent: 'P-0000' }, project)).toEqual({});
  });

  it('does not carry reference lists', () => {
    expect(carried(task, { depends: ['T-0009'] }, task)).toEqual({});
  });

  it('does not carry a reference that points at several types', () => {
    // 两边都指向项目和里程碑：分不清带过去算哪一种归属。
    const of = ['project', 'milestone'];
    const wideSource = type('requirement', [field('title'), field('project', { type: 'ref', of })]);
    const wideTarget = type('task', [field('title'), field('project', { type: 'ref', of })]);
    expect(carried(wideSource, { project: 'P-0001' }, wideTarget)).toEqual({});
    // 一边指向好几个类型，另一边只指向其中一个：也不是同一个归属。
    expect(carried(wideSource, { project: 'P-0001' }, task)).toEqual({});
    expect(carried(requirement, { project: 'P-0001' }, wideTarget)).toEqual({});
  });
});

describe('what a draft starts with when it is created from another document', () => {
  it('puts the explicit reference over the carried ones', () => {
    const source = { type: task, fields: { project: 'P-0001', milestone: 'M-0001' } };
    // 追溯面板指向当前文档的那个引用是明确要建的关联，同名时盖过上下文。
    expect(buildContextInitial(source, task, { milestone: 'M-0009' })).toEqual({ project: 'P-0001', milestone: 'M-0009' });
    expect(buildContextInitial({ type: milestone, fields: { project: 'P-0001' } }, task, { milestone: 'M-0002' })).toEqual({
      project: 'P-0001',
      milestone: 'M-0002',
    });
    expect(buildContextInitial(source, null, { milestone: 'M-0009' })).toEqual({ milestone: 'M-0009' });
  });
});

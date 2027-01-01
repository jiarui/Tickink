import { describe, expect, it } from 'vitest';
import type { Collection, TypeDef } from '../api/types';
import { quickCreateTarget } from './quickCreate';

const localizedTitle = { 'zh-CN': '无标题', en: 'Untitled' };

// 种子里的里程碑：标题和目标日期都在新建的表单里问。
const milestone: TypeDef = {
  name: 'milestone',
  label: 'Milestone',
  valid: true,
  issues: [],
  fields: [
    {
      name: 'title',
      type: 'string',
      required: true,
      label: 'Title',
      extensions: { placeholder: localizedTitle, focus: true, ask: true },
    },
    { name: 'due', type: 'date', required: false, label: 'Target date', extensions: { ask: true } },
    { name: 'notes', type: 'string', required: false, label: 'Notes' },
    { name: 'created', type: 'datetime', required: false, label: 'Created', managed: 'created' },
  ],
};

const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title', extensions: { placeholder: localizedTitle, focus: true } },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'done'], default: 'todo' },
    { name: 'milestone', type: 'ref', required: false, label: 'Milestone', of: ['milestone'] },
    { name: 'parent', type: 'ref', required: false, label: 'Parent', of: ['task'] },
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
  docErrors: 0,
  docWarnings: 0,
  folders: [],
  issues: [],
});

const collections = [collection('tasks', 'task'), collection('milestones', 'milestone')];

const doc = { collection: 'tasks', folder: '官网改版', type: task };
const field = (name: string) => task.fields.find((item) => item.name === name)!;
const asked = (target: { fields: { name: string }[] } | null) => target?.fields.map((item) => item.name);

describe('creating a referenced document in place', () => {
  it('asks what the type declares, the same fields the collection page would', () => {
    const target = quickCreateTarget(field('milestone'), doc, [task, milestone], collections, 'en');
    expect(asked(target)).toEqual(['title', 'due']);
    // 备注、创建时间没有声明 ask：不问。
    expect(target?.type).toBe(milestone);
  });

  it('asks a required field that has nothing to fill it, or the engine would refuse the document', () => {
    const picky: TypeDef = {
      ...milestone,
      fields: [...milestone.fields, { name: 'owner', type: 'ref', required: true, label: 'Owner' }],
    };
    expect(asked(quickCreateTarget(field('milestone'), doc, [task, picky], collections, 'en'))).toEqual([
      'title',
      'due',
      'owner',
    ]);
  });

  it('builds into the only collection of the target type, at its root', () => {
    const target = quickCreateTarget(field('milestone'), doc, [task, milestone], collections, 'en');
    expect(target?.collection).toBe('milestones');
    expect(target?.folder).toBe('');
  });

  it("stays in the document's own collection and folder when the type is the same", () => {
    const inside = { collection: 'milestones', folder: 'Q1', type: milestone };
    const reference = { name: 'parent', type: 'ref' as const, required: false, label: 'Parent', of: ['milestone'] };
    const target = quickCreateTarget(reference, inside, [task, milestone], collections, 'en');
    expect(target?.collection).toBe('milestones');
    expect(target?.folder).toBe('Q1');
  });

  it('offers nothing without a collection, a type or a dropdown', () => {
    expect(quickCreateTarget(field('milestone'), doc, [task], collections, 'en')).toBeNull();
    expect(quickCreateTarget(field('milestone'), doc, [task, milestone], [collections[0]], 'en')).toBeNull();
    expect(quickCreateTarget(task.fields[1], doc, [task, milestone], collections, 'en')).toBeNull();
  });

  it('offers nothing when the field points at several types', () => {
    // 指向任务和里程碑：分不清该建成哪一个，不猜。
    const wide = { name: 'target', type: 'ref' as const, required: false, label: 'Target', of: ['task', 'milestone'] };
    expect(quickCreateTarget(wide, doc, [task, milestone], collections, 'en')).toBeNull();
  });

  it('offers nothing when several collections share the type and the document sits in none of them', () => {
    const split = [collection('tasks', 'task'), collection('milestones', 'milestone'), collection('drafts/milestones', 'milestone')];
    expect(quickCreateTarget(field('milestone'), doc, [task, milestone], split, 'en')).toBeNull();
    // 文档自己就在其中一个里时不另猜：建在它里面。
    const inside = { collection: 'drafts/milestones', folder: '', type: milestone };
    expect(quickCreateTarget({ ...field('milestone'), of: ['milestone'] }, inside, [task, milestone], split, 'en')?.collection).toBe(
      'drafts/milestones',
    );
  });

  it('carries the placeholders of the required fields the form does not ask', () => {
    // 需求的类型：标题有占位值但不问，优先级问。表单里只填了优先级，标题得靠占位值，否则引擎拒绝这篇文档。
    const requirement: TypeDef = {
      name: 'requirement',
      label: 'Requirement',
      valid: true,
      issues: [],
      fields: [
        { name: 'title', type: 'string', required: true, label: 'Title', extensions: { placeholder: localizedTitle, focus: true } },
        {
          name: 'priority',
          type: 'enum',
          required: false,
          label: 'Priority',
          values: ['low', 'high'],
          default: 'low',
          extensions: { ask: true },
        },
        { name: 'owner', type: 'string', required: true, label: 'Owner' },
      ],
    };
    const reference = { name: 'requirement', type: 'ref' as const, required: false, label: 'Requirement', of: ['requirement'] };
    const own = [collection('tasks', 'task'), collection('requirements', 'requirement')];
    const target = quickCreateTarget(reference, doc, [task, requirement], own, 'en');
    // 标题不问（有占位值）；负责人必填又没有占位值，要问，不然建不出来。
    expect(asked(target)).toEqual(['priority', 'owner']);
    expect(target?.placeholders).toEqual({ title: 'Untitled' });

    // 里程碑的标题既问又有占位值：占位值照样给，表单里填的值盖过它。
    const milestoneTarget = quickCreateTarget(field('milestone'), doc, [task, milestone], collections, 'en');
    expect(milestoneTarget?.placeholders).toEqual({ title: 'Untitled' });
  });

  it('resolves placeholders and form emptiness in the requested language', () => {
    const reference = field('milestone');
    // 中文下标题有中文占位值；英文下也有英文占位值，表单由 due 撑起来。
    expect(quickCreateTarget(reference, doc, [task, milestone], collections, 'zh-CN')?.placeholders).toEqual({ title: '无标题' });
    expect(quickCreateTarget(reference, doc, [task, milestone], collections, 'fr')?.placeholders).toEqual({ title: 'Untitled' });

    // 只有中文占位值时，英文界面解析不出占位值，必填标题要进表单问。
    const zhOnly: TypeDef = {
      ...task,
      fields: [
        { name: 'title', type: 'string', required: true, label: 'Title', extensions: { placeholder: { 'zh-CN': '无标题' } } },
      ],
    };
    const ownRef = { name: 'child', type: 'ref' as const, required: false, label: 'Child', of: ['task'] };
    expect(quickCreateTarget(ownRef, doc, [zhOnly], [collection('tasks', 'task')], 'zh-CN')).toBeNull();
    expect(asked(quickCreateTarget(ownRef, doc, [zhOnly], [collection('tasks', 'task')], 'en'))).toEqual(['title']);
  });

  it('offers nothing when the form has nothing to ask', () => {
    // 任务没有声明 ask，必填的标题又有占位值：表单是空的，建出来只会是一篇“无标题”，而它建好之后并不打开它。
    expect(quickCreateTarget(field('parent'), doc, [task, milestone], collections, 'zh-CN')).toBeNull();
  });
});

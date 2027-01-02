import { describe, expect, it } from 'vitest';
import type { ExtensionValue, FieldDef, TypeDef } from '../api/types';
import { judgedFiltersOf } from './filters';

function field(name: string, type: FieldDef['type'], extra: Partial<FieldDef> = {}, extensions: Record<string, ExtensionValue> = {}): FieldDef {
  return { name, label: name, required: false, symmetric: false, type, ...extra, extensions, extensionLines: {} };
}

const enabled = { semantics: 'trace/v1' };

// 一个小库：任务落实需求、依赖任务；问题报告影响需求；准则带判断、指着需求；评审记录的独立性比评审人和作者。
// 另外有一个没启用的类型 party，任务指向它的关系不算数。
const task: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('state', 'enum', { values: ['todo', 'done'] }, { done: ['done'] }),
    field('author', 'strings'),
    field('requirement', 'ref', { of: ['requirement'] }, { trace: 'derive' }),
    field('depends', 'refs', { of: ['task'] }, { trace: 'depends' }),
    field('party', 'ref', { of: ['party'] }, { trace: 'derive' }),
  ],
};
const requirement: TypeDef = {
  name: 'requirement',
  label: 'Requirement',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [field('state', 'enum', { values: ['draft', 'released', 'voided'] }, { done: ['released'], dropped: ['voided'] })],
};
const issue: TypeDef = {
  name: 'issue',
  label: 'Issue',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('state', 'enum', { values: ['open', 'closed'] }, { done: ['closed'] }),
    field('affects', 'refs', { of: ['requirement'] }, { trace: 'affects' }),
  ],
};
const criterion: TypeDef = {
  name: 'criterion',
  label: 'Criterion',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('condition', 'string', {}, { judgment: true }),
    field('milestone', 'ref', { of: ['requirement'] }),
  ],
};
const review: TypeDef = {
  name: 'review',
  label: 'Review',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('reviewer', 'strings'),
    field('target', 'ref', { of: ['task'] }, { independent: { by: 'reviewer', from: 'author' } }),
  ],
};
const mix: TypeDef = {
  name: 'mix',
  label: 'Mix',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    // 依赖同时指向两个类型：混杂的组不下判断，阻塞不列出来。
    field('depends', 'refs', { of: ['task', 'requirement'] }, { trace: 'depends' }),
  ],
};
const party: TypeDef = {
  name: 'party',
  label: 'Party',
  valid: true,
  issues: [],
  extensions: {},
  fields: [field('name', 'string')],
};
const types = [task, requirement, issue, criterion, review, mix, party];

describe('judgment filters offered for one collection type', () => {
  it('lists what lands on the documents of that type, own side first and relations pointing here after', () => {
    // 任务这一头：字段自己身上的无来源、阻塞、成环；指向没启用的 party 那条关系不算。
    expect(judgedFiltersOf(types, 'task')).toEqual([
      { kind: 'unsourced', target: 'task.requirement' },
      { kind: 'blocked', target: 'task.depends' },
      { kind: 'cycle', target: 'task.depends' },
    ]);
    // 需求是被指的那一头：未覆盖、还没做完、没到，按持有方的类型声明顺序。
    expect(judgedFiltersOf(types, 'requirement')).toEqual([
      { kind: 'unreferenced', target: 'task.requirement' },
      { kind: 'pending', target: 'issue.affects' },
      { kind: 'unreached', target: 'criterion.milestone' },
    ]);
    // 准则自己有判断：只看不满足的。
    expect(judgedFiltersOf(types, 'criterion')).toEqual([{ kind: 'unmet', target: 'criterion' }]);
    // 评审记录有独立性声明：只看重合的。
    expect(judgedFiltersOf(types, 'review')).toEqual([{ kind: 'overlap', target: 'review.target' }]);
    // 问题报告身上和指过来的都没有可加的判断（affects 的入向落在了需求那一头）。
    expect(judgedFiltersOf(types, 'issue')).toEqual([]);
    // 依赖同时指向两种类型：成不了环，混杂的组也不下“阻塞”的判断，一样都不列。
    expect(judgedFiltersOf(types, 'mix')).toEqual([]);
  });

  it('offers nothing for a type that is not enabled or not in the library', () => {
    expect(judgedFiltersOf(types, 'party')).toEqual([]);
    expect(judgedFiltersOf(types, 'ghost')).toEqual([]);
    expect(judgedFiltersOf([], 'task')).toEqual([]);
  });
});

// 全库的范围：每个启用了 trace/v1 的类型的都列出来，按类型的声明顺序各走一遍“自己这一头在前、指过来的在后”，合起来去重。
describe('judgment filters offered for the whole library', () => {
  it('is the union over every enabled type, deduplicated, in type order', () => {
    expect(judgedFiltersOf(types, null)).toEqual([
      { kind: 'unsourced', target: 'task.requirement' },
      { kind: 'blocked', target: 'task.depends' },
      { kind: 'cycle', target: 'task.depends' },
      { kind: 'unreferenced', target: 'task.requirement' },
      { kind: 'pending', target: 'issue.affects' },
      { kind: 'unreached', target: 'criterion.milestone' },
      { kind: 'unmet', target: 'criterion' },
      { kind: 'overlap', target: 'review.target' },
    ]);
    expect(judgedFiltersOf([], null)).toEqual([]);
  });
});

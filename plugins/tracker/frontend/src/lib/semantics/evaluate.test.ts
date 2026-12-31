import { describe, expect, it } from 'vitest';
import type { ExtensionValue, FieldDef, TraceGroup, TypeDef } from '../api/types';
import { Semantics } from './evaluate';
import type { Projection, ProjectionDoc } from './projection';
import { projectionRequestOf } from './request';

// 一个小库：任务、里程碑、准则启用了 trace/v1；人和需求没启用。用来验 4.1 的 fail-closed：
// 判断的范围只有启用的类型，关系两头有一头没启用就只列成员不下判断。
function field(name: string, type: FieldDef['type'], extra: Partial<FieldDef> = {}, extensions: Record<string, ExtensionValue> = {}): FieldDef {
  return { name, label: name, required: false, symmetric: false, type, ...extra, extensions, extensionLines: {} };
}

const task: TypeDef = {
  name: 'task',
  label: 'task',
  valid: true,
  file: 'types/task.yaml',
  issues: [],
  extensions: { semantics: 'trace/v1' },
  extensionLines: {},
  fields: [
    field('title', 'string'),
    field('state', 'enum', { values: ['todo', 'done'] }, { done: ['done'] }),
    field('milestone', 'ref', { of: ['milestone'] }),
    field('depends', 'refs', { of: ['task'] }, { trace: 'depends' }),
    field('requirement', 'ref', { of: ['requirement'] }, { trace: 'derive' }),
    field('owner', 'ref', { of: ['person'] }),
  ],
};
const milestone: TypeDef = { ...task, name: 'milestone', label: 'milestone', file: 'types/milestone.yaml', fields: [field('title', 'string')] };
const criterion: TypeDef = {
  ...task,
  name: 'criterion',
  file: 'types/criterion.yaml',
  fields: [
    field('title', 'string'),
    field('state', 'enum', { values: ['active', 'retired'] }, { dropped: ['retired'] }),
    field('condition', 'string', {}, { judgment: true }),
    field('milestone', 'ref', { of: ['milestone'] }),
  ],
};
// 没启用：语义键写了也不算。
const person: TypeDef = { ...task, name: 'person', file: 'types/person.yaml', extensions: {}, fields: [field('name', 'string'), field('role', 'enum', { values: ['admin', 'user'] })] };
const requirement: TypeDef = {
  ...task,
  name: 'requirement',
  file: 'types/requirement.yaml',
  extensions: {},
  fields: [field('title', 'string'), field('state', 'enum', { values: ['draft', 'released', 'voided'] }, { done: ['released'], dropped: ['voided'] })],
};
const types = [task, milestone, criterion, person, requirement];

function doc(id: string, type: string, fields: ProjectionDoc['fields'], fieldLines: Record<string, number> = {}): ProjectionDoc {
  return { id, path: `${type}s/${id}.md`, number: id, type, collection: `${type}s`, fields, fieldLines };
}

const projection: Projection = {
  docs: [
    doc('M-1', 'milestone', { title: 'M-1' }),
    doc('C-1', 'criterion', { title: 'C-1', state: 'active', condition: 'all task of milestone state in done', milestone: 'M-1' }, { condition: 5 }),
    doc('C-2', 'criterion', { title: 'C-2', state: 'active', condition: 'all person role in admin', milestone: 'M-1' }, { condition: 5 }),
    doc('C-3', 'criterion', { title: 'C-3', state: 'active', condition: 'all ghost state in done' }, { condition: 4 }),
    doc('C-4', 'criterion', { title: 'C-4', state: 'active', condition: 'all task has owner where role in admin' }, { condition: 4 }),
    doc('C-5', 'criterion', { title: 'C-5', state: 'active', condition: 'all  task state in done' }, { condition: 4 }),
    doc('C-6', 'criterion', { title: 'C-6', state: 'active' }),
    doc('C-7', 'criterion', { title: 'C-7', state: 'retired', condition: 'all task of milestone state in todo', milestone: 'M-1' }, { condition: 5 }),
    doc('P-1', 'person', { name: 'P-1', role: 'admin' }),
    doc('P-2', 'person', { name: 'P-2', role: 'user' }),
    doc('R-1', 'requirement', { title: 'R-1', state: 'voided' }),
    doc('T-1', 'task', { title: 'T-1', state: 'done', milestone: 'M-1', owner: 'P-1' }),
    doc('T-2', 'task', { title: 'T-2', state: 'todo', milestone: 'M-1', requirement: 'R-1', owner: 'P-2', depends: ['T-3'] }),
    doc('T-3', 'task', { title: 'T-3', depends: ['T-2'] }),
    doc('T-4', 'task', { title: 'T-4', state: 'todo', requirement: 'R-9999' }),
  ],
  relations: [
    { relation: 'task.milestone', edges: [['T-1', 'M-1'], ['T-2', 'M-1']] },
    { relation: 'task.depends', edges: [['T-2', 'T-3'], ['T-3', 'T-2']] },
    { relation: 'task.requirement', edges: [['T-2', 'R-1']] },
    { relation: 'task.owner', edges: [['T-1', 'P-1'], ['T-2', 'P-2']] },
    { relation: 'criterion.milestone', edges: [['C-1', 'M-1'], ['C-2', 'M-1'], ['C-7', 'M-1']] },
  ],
};

describe('judgments stay inside the enabled types', () => {
  const semantics = new Semantics(types, projection);

  it('a sentence naming a type that is not enabled cannot be judged: met is null, never satisfied by an empty set', () => {
    expect(semantics.judgmentOf('C-2')).toEqual({ met: null, total: 0, hit: 0, problem: 'semantics' });
    expect(semantics.judgmentOf('C-3')).toEqual({ met: null, total: 0, hit: 0, problem: 'semantics' });
    expect(semantics.judgmentOf('C-1')).toEqual({ met: false, total: 2, hit: 1 });
  });

  it('a target outside the enabled types does not count as a hit for has <field>', () => {
    // P-1 是 admin，但 person 没启用：不算满足。四篇任务都查了，一篇都没满足。
    expect(semantics.judgmentOf('C-4')).toEqual({ met: false, total: 4, hit: 0 });
  });

  it('a sentence that does not parse is a syntax warning; a missing sentence is simply unjudged', () => {
    expect(semantics.judgmentOf('C-5')).toEqual({ met: null, total: 0, hit: 0, problem: 'syntax' });
    expect(semantics.judgmentOf('C-6')).toEqual({ met: null, total: 0, hit: 0 });
  });

  it('every judgment sentence problem is listed with the document path and the line of the field', () => {
    const issues = semantics.issues().filter((issue) => issue.code === 'DOC_CONDITION_INVALID');
    expect(issues.map((issue) => [issue.file, issue.line, issue.params.reason, issue.params.name, issue.params.missing])).toEqual([
      ['criterions/C-2.md', 5, 'semantics', 'person', undefined],
      ['criterions/C-3.md', 4, 'semantics', 'ghost', '1'],
      ['criterions/C-5.md', 4, 'syntax', '', undefined],
    ]);
    expect(issues[0]).toMatchObject({ severity: 'warning', params: { field: 'condition', value: 'all person role in admin' } });
  });

  it('declaration problems are listed too: a type with semantic keys but no semantics, and a relation pointing at it', () => {
    const issues = semantics.issues().filter((issue) => issue.code === 'TYPE_SEMANTICS_MISSING').map((issue) => [issue.file, issue.params]);
    expect(issues).toEqual([
      ['types/requirement.yaml', { type: 'requirement', fields: 'state' }],
      ['types/task.yaml', { field: 'requirement', targetType: 'requirement', reason: 'target' }],
    ]);
  });
});

describe('judgment plans are keyed on the sentence structure, not its wording', () => {
  const wording: Projection = {
    ...projection,
    docs: [
      ...projection.docs,
      doc('C-20', 'criterion', { title: 'C-20', state: 'active', condition: 'all task state in done' }, { condition: 4 }),
      doc('C-21', 'criterion', { title: 'C-21', state: 'active', condition: 'any task state in done' }, { condition: 4 }),
      doc('C-22', 'criterion', { title: 'C-22', state: 'active', condition: 'all task if state in done' }, { condition: 4 }),
    ],
  };
  const semantics = new Semantics(types, wording);

  it('sentences that differ only in quantifier or the empty-set marker share one plan and read the same buckets', () => {
    // 同一个结构：total 和 hit 一样，量词和 if 只改 met 的读法。
    expect(semantics.judgmentOf('C-20')).toEqual({ met: false, total: 4, hit: 1 });
    expect(semantics.judgmentOf('C-21')).toEqual({ met: true, total: 4, hit: 1 });
    expect(semantics.judgmentOf('C-22')).toEqual({ met: false, total: 4, hit: 1 });
    // 三句话共用一个计划：一个计划就是候选类型的一次扫描，看的是计划缓存的大小。
    expect((semantics as unknown as { plans: Map<string, unknown> }).plans.size).toBe(1);
  });
});

describe('the subject filter narrows the documents that are checked', () => {
  // 任务多一个没人填过的枚举字段：拿它筛出一篇都不剩的空集。
  const prioTask: TypeDef = { ...task, fields: [...task.fields, field('priority', 'enum', { values: ['low', 'high'] })] };
  const filtered: Projection = {
    ...projection,
    docs: [
      ...projection.docs,
      doc('C-8', 'criterion', { title: 'C-8', state: 'active', condition: 'all task where state in done and has milestone' }),
      doc('C-9', 'criterion', { title: 'C-9', state: 'active', condition: 'all task where state in todo and has milestone' }),
      doc('C-10', 'criterion', { title: 'C-10', state: 'active', condition: 'any task where state in todo and has milestone' }),
      doc('C-11', 'criterion', { title: 'C-11', state: 'active', condition: 'all task where priority in low and state in done' }),
      doc('C-12', 'criterion', { title: 'C-12', state: 'active', condition: 'any task where priority in low and state in done' }),
      doc('C-13', 'criterion', { title: 'C-13', state: 'active', condition: 'all task where priority in low and if state in done' }),
      doc('C-14', 'criterion', { title: 'C-14', state: 'active', condition: 'all task where nosuch in low and state in done' }),
    ],
  };
  const semantics = new Semantics([prioTask, milestone, criterion, person, requirement], filtered);

  it('documents outside the filter are neither checked nor counted; unset ones are out too', () => {
    // 已完成的任务只有 T-1，它有里程碑。
    expect(semantics.judgmentOf('C-8')).toEqual({ met: true, total: 1, hit: 1 });
    // 待办的是 T-2 和 T-4；T-3 没有状态，不进分母；T-4 没有里程碑。
    expect(semantics.judgmentOf('C-9')).toEqual({ met: false, total: 2, hit: 1 });
    expect(semantics.judgmentOf('C-10')).toEqual({ met: true, total: 2, hit: 1 });
  });

  it('an empty filter set is judged like any empty set: all unjudged, any not met, with if met', () => {
    expect(semantics.judgmentOf('C-11')).toEqual({ met: null, total: 0, hit: 0 });
    expect(semantics.judgmentOf('C-12')).toEqual({ met: false, total: 0, hit: 0 });
    expect(semantics.judgmentOf('C-13')).toEqual({ met: true, total: 0, hit: 0 });
  });

  it('a filter that does not fit the type is a sentence problem, never a pass', () => {
    expect(semantics.judgmentOf('C-14')).toEqual({ met: null, total: 0, hit: 0, problem: 'target' });
    const issues = semantics.issues().filter((issue) => issue.params.value === 'all task where nosuch in low and state in done');
    expect(issues.map((issue) => [issue.code, issue.params.reason, issue.params.name])).toEqual([['DOC_CONDITION_INVALID', 'target', 'nosuch']]);
  });
});

describe('relation conclusions need both ends enabled', () => {
  const semantics = new Semantics(types, projection);

  it('a relation whose target is not enabled lists members only: no unreferenced, no reached, no group judgments', () => {
    const relation = semantics.relationOf('task.requirement');
    expect(relation.unreferenced).toEqual([]);
    expect(relation.cycles).toEqual([]);
    // 无来源只看持有方这一头：字段原始值没设置的、未作废的任务。写了断链编号的 T-4 不算。
    expect(relation.unsourced).toEqual(['T-1', 'T-3']);
    const upstream: TraceGroup = {
      key: 'up:requirement',
      side: 'upstream',
      kind: 'field',
      holderType: 'task',
      field: 'requirement',
      targetTypes: ['requirement'],
      collections: [],
      inbound: [],
      ids: ['R-1'],
      total: 1,
      missing: [],
      items: [],
    };
    expect(semantics.groupOf('T-2', upstream)).toMatchObject({ total: 1, nonDropped: 1, lifecycleDistribution: null, progress: [], unsourced: false });
    expect(semantics.groupOf('T-1', { ...upstream, ids: [], total: 0 })).toMatchObject({ unsourced: false, uncovered: false });
    const downstream: TraceGroup = {
      ...upstream,
      key: 'down:tasks:requirement',
      side: 'downstream',
      targetTypes: ['task'],
      ids: null,
      inbound: [{ collection: 'tasks', type: 'task', field: 'requirement' }],
      total: 1,
    };
    // 两头都启用才有判断：requirement 没启用，进展和未覆盖都不给；篇数和分布照给。
    expect(semantics.groupOf('R-1', downstream)).toMatchObject({ total: 1, nonDropped: 1, uncovered: false, progress: [] });
    expect(semantics.groupOf('R-1', downstream)?.lifecycleDistribution).toEqual({ field: 'state', values: [{ value: 'todo', count: 1 }, { value: 'done', count: 0 }], unset: 0 });
  });

  it('reached is judged only on enabled targets: criteria pointing at an unenabled type give nothing', () => {
    // C-1 不满足、C-2 判不了、C-7 作废不数：没到。
    expect(semantics.reachedOf('M-1')).toEqual({ reached: false, total: 2, met: 0, unjudged: 1 });
    expect(semantics.reachedOf('P-1')).toBeUndefined();
    expect(semantics.reachedOf('R-1')).toBeUndefined();
  });

  it('unmet lists only met === false among non-dropped criteria; unreached lists targets whose criteria are not all met', () => {
    const relation = semantics.relationOf('criterion.milestone');
    expect(relation.unmet).toEqual(['C-1', 'C-4']);
    expect(relation.unreached).toEqual(['M-1']);
    expect(semantics.relationOf('task.milestone').unmet).toBeUndefined();
  });

  it('cycles are found on depends after dropping, with the entry document path and field line', () => {
    const cycles = semantics.cyclesOf('task.depends');
    expect(cycles).toEqual([{ file: 'tasks/T-2.md', line: 0, members: ['T-2', 'T-3'], path: ['T-2', 'T-3', 'T-2'] }]);
    expect(semantics.cyclesOf('task.milestone')).toEqual([]);
    const group: TraceGroup = {
      key: 'up:depends',
      side: 'upstream',
      kind: 'field',
      holderType: 'task',
      field: 'depends',
      targetTypes: ['task'],
      collections: [],
      inbound: [],
      ids: ['T-2'],
      total: 1,
      missing: [],
      items: [],
    };
    // T-2 自己在环上：从它起的那个环。
    expect(semantics.groupOf('T-2', group)?.cycle).toMatchObject({ members: ['T-2', 'T-3'], path: ['T-2', 'T-3', 'T-2'] });
    // T-3 不在 depends 的持有方位置上时没有环：这里它在，所以也有；M-1 没有 depends 字段，组不算。
    expect(semantics.groupOf('T-1', group)?.cycle).toBeUndefined();
  });
});

describe('a component made of two edge-disjoint cycles sharing one node', () => {
  // T-1→T-2→T-1 和 T-1→T-3→T-1：三篇一个分量。走法把每个没到过的成员都走到，中间要重复经过 T-1。
  const doubled: Projection = {
    docs: [
      doc('T-1', 'task', { state: 'todo', depends: ['T-2', 'T-3'] }, { depends: 4 }),
      doc('T-2', 'task', { state: 'todo', depends: ['T-1'] }, { depends: 4 }),
      doc('T-3', 'task', { state: 'todo', depends: ['T-1'] }, { depends: 4 }),
    ],
    relations: [{ relation: 'task.depends', edges: [['T-1', 'T-2'], ['T-1', 'T-3'], ['T-2', 'T-1'], ['T-3', 'T-1']] }],
  };
  const semantics = new Semantics(types, doubled);
  const group: TraceGroup = {
    key: 'up:depends',
    side: 'upstream',
    kind: 'field',
    holderType: 'task',
    field: 'depends',
    targetTypes: ['task'],
    collections: [],
    inbound: [],
    ids: ['T-3'],
    total: 1,
    missing: [],
    items: [],
  };

  it('members are listed once each, and the closed walk repeats the shared node', () => {
    expect(semantics.cyclesOf('task.depends')).toEqual([
      { file: 'tasks/T-1.md', line: 4, members: ['T-1', 'T-2', 'T-3'], path: ['T-1', 'T-2', 'T-1', 'T-3', 'T-1'] },
    ]);
    // 入口换成 T-3：同一个分量，走法从它出发，回头路上再过一次 T-1。
    expect(semantics.groupOf('T-3', group)?.cycle).toEqual({
      file: 'tasks/T-3.md',
      line: 4,
      members: ['T-3', 'T-1', 'T-2'],
      path: ['T-3', 'T-1', 'T-2', 'T-1', 'T-3'],
    });
  });
});

describe('group headers are computed from the whole relation', () => {
  const semantics = new Semantics(types, projection);
  const downstream: TraceGroup = {
    key: 'down:tasks:milestone',
    side: 'downstream',
    kind: 'field',
    holderType: 'task',
    field: 'milestone',
    targetTypes: ['task'],
    collections: [],
    ids: null,
    inbound: [{ collection: 'tasks', type: 'task', field: 'milestone' }],
    total: 0,
    missing: [],
    items: [],
  };

  it('progress, distribution and counts cover every member, not the first page', () => {
    const group = semantics.groupOf('M-1', downstream);
    expect(group).toMatchObject({
      total: 2,
      lifecycleDistribution: { field: 'state', values: [{ value: 'todo', count: 1 }, { value: 'done', count: 1 }], unset: 0 },
      progress: [{ field: 'state', done: 1, total: 2 }],
    });
  });

  it('a criterion group carries judged and reached; a dropped node gets no judgments', () => {
    const criteria: TraceGroup = {
      ...downstream,
      key: 'down:criteria:milestone',
      holderType: 'criterion',
      field: 'milestone',
      targetTypes: ['criterion'],
      inbound: [{ collection: 'criterions', type: 'criterion', field: 'milestone' }],
    };
    expect(semantics.groupOf('M-1', criteria)).toMatchObject({
      total: 3,
      judged: { met: 0, unmet: 1, unjudged: 1 },
      reached: { reached: false, total: 2, met: 0, unjudged: 1 },
    });
    expect(semantics.groupOf('M-1', criteria)?.lifecycleDistribution).toEqual({
      field: 'state',
      values: [
        { value: 'active', count: 2 },
        { value: 'retired', count: 1 },
      ],
      unset: 0,
    });
    // 作废的这一篇：计数照给（空的组是三个 0），到了没到和进展不判。
    const dropped = semantics.groupOf('C-7', { ...criteria, inbound: [] });
    expect(dropped).toMatchObject({ judged: { met: 0, unmet: 0, unjudged: 0 }, progress: [] });
    expect(dropped?.reached).toBeUndefined();
  });

  it('the parent and body-link groups carry no conclusions; the children group counts and distributes but judges nothing', () => {
    const parent: TraceGroup = { ...downstream, kind: 'parent', key: 'up:@parent', side: 'upstream', field: '', holderType: 'milestone', targetTypes: ['milestone'], ids: ['M-0'] };
    expect(semantics.groupOf('M-1', parent)).toBeUndefined();
    const links: TraceGroup = { ...downstream, kind: 'links', key: 'down:@links', field: '', holderType: '', targetTypes: [] };
    expect(semantics.groupOf('M-1', links)).toBeUndefined();
    // 子项：同一集合里、所在文件夹的最后一段是这一篇编号的文档，只含这一层。T-5 在分组文件夹 backlog 下的同名文件夹里，
    // 也算；T-6 在 T-10 的文件夹里，不算。
    const children: TraceGroup = { ...downstream, kind: 'children', key: 'down:@children', field: '', holderType: 'task', targetTypes: ['task'], inbound: [{ collection: 'tasks', type: 'task', field: '' }], ids: null };
    const hierarchy = new Semantics(
      types,
      {
        docs: [
          { id: 'T-1', path: 'tasks/T-1.md', number: 'T-1', type: 'task', collection: 'tasks', fields: {}, fieldLines: {} },
          { id: 'T-3', path: 'tasks/T-1/T-3.md', number: 'T-3', type: 'task', collection: 'tasks', fields: { state: 'done' }, fieldLines: {} },
          { id: 'T-4', path: 'tasks/T-1/T-4.md', number: 'T-4', type: 'task', collection: 'tasks', fields: { state: 'todo' }, fieldLines: {} },
          { id: 'T-5', path: 'tasks/backlog/T-1/T-5.md', number: 'T-5', type: 'task', collection: 'tasks', fields: { state: 'done' }, fieldLines: {} },
          { id: 'T-6', path: 'tasks/T-10/T-6.md', number: 'T-6', type: 'task', collection: 'tasks', fields: { state: 'done' }, fieldLines: {} },
        ],
        relations: [],
      },
    );
    expect(hierarchy.groupOf('T-1', children)).toEqual({
      total: 3,
      nonDropped: 3,
      lifecycleDistribution: { field: 'state', values: [{ value: 'todo', count: 1 }, { value: 'done', count: 2 }], unset: 0 },
      progress: [{ field: 'state', done: 2, total: 3 }],
      uncovered: false,
      unsourced: false,
    });
    // 没有子项的：空的，进展也是空的（0/0 只是噪音）。
    expect(hierarchy.groupOf('T-6', children)).toMatchObject({ total: 0, nonDropped: 0, progress: [] });
  });
});

describe('list filters and row badges', () => {
  const semantics = new Semantics(types, projection);

  it('the four filters share the relation conclusions and give empty sets for inapplicable input', () => {
    expect(semantics.filterSet('unreached', 'criterion.milestone')).toEqual(['M-1']);
    expect(semantics.filterSet('unmet', 'criterion')).toEqual(['C-1', 'C-4']);
    expect(semantics.filterSet('unsourced', 'task.requirement')).toEqual(['T-1', 'T-3']);
    expect(semantics.filterSet('unreferenced', 'task.requirement')).toEqual([]);
    expect(semantics.filterSet('unreferenced', 'task.milestone')).toEqual([]);
    expect(semantics.filterSet('unreferenced', 'task.title')).toEqual([]);
    expect(semantics.filterSet('unmet', 'person')).toEqual([]);
    expect(semantics.filterSet('unmet', 'ghost')).toEqual([]);
  });

  it('row badges follow each row: lifecycle, dropped, judgment when the type has one, reached when criteria point at it', () => {
    const badges = semantics.rowBadges(['T-1', 'C-7', 'P-1', 'M-1', 'X']);
    expect(badges.map((badge) => badge.id)).toEqual(['T-1', 'C-7', 'P-1', 'M-1']);
    expect(badges[0]).toMatchObject({ lifecycle: 'done', dropped: false, judgment: undefined, reached: undefined });
    expect(badges[1]).toMatchObject({ lifecycle: 'retired', dropped: true, judgment: { met: false } });
    expect(badges[2]).toEqual({ id: 'P-1', lifecycle: '', dropped: false, judgment: undefined, reached: undefined });
    expect(badges[3]).toMatchObject({ lifecycle: '', dropped: false, reached: { reached: false, total: 2 } });
  });

  it('warming every cache changes nothing in the conclusions', () => {
    semantics.warm();
    expect(semantics.judgmentOf('C-1')).toEqual({ met: false, total: 2, hit: 1 });
    expect(semantics.relationOf('criterion.milestone').unreached).toEqual(['M-1']);
  });
});

describe('the remaining four list filters', () => {
  const work: TypeDef = {
    ...task,
    name: 'work',
    label: 'work',
    file: 'types/work.yaml',
    fields: [
      field('state', 'enum', { values: ['todo', 'done', 'voided'] }, { done: ['done'], dropped: ['voided'] }),
      field('depends', 'refs', { of: ['work'] }, { trace: 'depends' }),
    ],
  };
  const req: TypeDef = {
    ...task,
    name: 'req',
    label: 'req',
    file: 'types/req.yaml',
    fields: [field('state', 'enum', { values: ['draft', 'released'] }, { done: ['released'] })],
  };
  const issue: TypeDef = {
    ...task,
    name: 'issue',
    label: 'issue',
    file: 'types/issue.yaml',
    fields: [
      field('state', 'enum', { values: ['open', 'closed', 'dropped'] }, { done: ['closed'], dropped: ['dropped'] }),
      field('affects', 'refs', { of: ['req'] }, { trace: 'affects' }),
    ],
  };
  const page: TypeDef = {
    ...task,
    name: 'page',
    label: 'page',
    file: 'types/page.yaml',
    fields: [
      field('state', 'enum', { values: ['draft', 'approved', 'gone'] }, { dropped: ['gone'] }),
      field('author', 'strings'),
    ],
  };
  const review: TypeDef = {
    ...task,
    name: 'review',
    label: 'review',
    file: 'types/review.yaml',
    fields: [
      field('state', 'enum', { values: ['open', 'closed', 'gone'] }, { dropped: ['gone'] }),
      field('reviewer', 'strings'),
      field('target', 'ref', { of: ['page'] }, { independent: { by: 'reviewer', from: 'author' } }),
    ],
  };
  const all = [work, req, issue, page, review];
  // 阻塞、成环、还没做完、重合各有一组会被挑出来的、一组不该被挑出来的，外加作废的不算。
  const projection: Projection = {
    docs: [
      // 依赖：W-2 和 W-3 互相等，而且都没做完 → 两篇都被阻塞、都在环上。W-4 等的是作废的 W-5 → 不算阻塞。
      // W-7 等着作废的 W-6 → 不作废的那一边成不了环，也不算阻塞。W-13 等没做完的 W-14 → 只被阻塞，不在环上。
      doc('W-1', 'work', { state: 'done' }),
      doc('W-2', 'work', { state: 'todo', depends: ['W-3'] }),
      doc('W-3', 'work', { depends: ['W-2'] }),
      doc('W-4', 'work', { state: 'todo', depends: ['W-5'] }),
      doc('W-5', 'work', { state: 'voided' }),
      doc('W-6', 'work', { state: 'voided' }),
      doc('W-7', 'work', { state: 'todo', depends: ['W-6'] }),
      doc('W-13', 'work', { state: 'todo', depends: ['W-14'] }),
      doc('W-14', 'work', { state: 'todo' }),
      // 问题报告指向需求：Q-1 还有一篇没关闭的问题报告 → 还没做完；Q-2 的那篇已关闭、Q-3 的没关闭那篇作废了 → 都不算。
      doc('Q-1', 'req', { state: 'draft' }),
      doc('Q-2', 'req', { state: 'released' }),
      doc('Q-3', 'req', { state: 'draft' }),
      doc('Q-4', 'req', { state: 'draft' }),
      doc('I-1', 'issue', { state: 'open', affects: ['Q-1'] }),
      doc('I-2', 'issue', { state: 'closed', affects: ['Q-1'] }),
      doc('I-3', 'issue', { state: 'closed', affects: ['Q-2'] }),
      doc('I-4', 'issue', { state: 'closed', affects: ['Q-3'] }),
      doc('I-5', 'issue', { state: 'dropped', affects: ['Q-3'] }),
      // 评审记录和被评审的页面：R-1、R-3、R-6 的评审人也是作者 → 重合；R-2 不是，R-4 自己作废，R-5 的目标作废。
      doc('P-1', 'page', { state: 'draft', author: ['ann'] }),
      doc('P-2', 'page', { state: 'draft', author: ['bob'] }),
      doc('P-3', 'page', { state: 'gone', author: ['ann'] }),
      doc('P-4', 'page', { state: 'draft', author: ['ann'] }),
      doc('R-1', 'review', { state: 'open', reviewer: ['ann'], target: 'P-1' }),
      doc('R-2', 'review', { state: 'open', reviewer: ['bob'], target: 'P-1' }),
      doc('R-3', 'review', { state: 'open', reviewer: ['bob'], target: 'P-2' }),
      doc('R-4', 'review', { state: 'gone', reviewer: ['ann'], target: 'P-4' }),
      doc('R-5', 'review', { state: 'open', reviewer: ['ann'], target: 'P-3' }),
      doc('R-6', 'review', { state: 'open', reviewer: ['ann', 'bob'], target: 'P-2' }),
    ],
    relations: [
      {
        relation: 'work.depends',
        edges: [
          ['W-2', 'W-3'],
          ['W-3', 'W-2'],
          ['W-4', 'W-5'],
          ['W-7', 'W-6'],
          ['W-13', 'W-14'],
        ],
      },
      {
        relation: 'issue.affects',
        edges: [
          ['I-1', 'Q-1'],
          ['I-2', 'Q-1'],
          ['I-3', 'Q-2'],
          ['I-4', 'Q-3'],
          ['I-5', 'Q-3'],
        ],
      },
      {
        relation: 'review.target',
        edges: [
          ['R-1', 'P-1'],
          ['R-2', 'P-1'],
          ['R-3', 'P-2'],
          ['R-4', 'P-4'],
          ['R-5', 'P-3'],
          ['R-6', 'P-2'],
        ],
      },
    ],
  };
  const semantics = new Semantics(all, projection);

  it('blocked and cycle pick the same documents the group badges count, on depends only', () => {
    expect(semantics.filterSet('blocked', 'work.depends')).toEqual(['W-2', 'W-3', 'W-13']);
    expect(semantics.filterSet('cycle', 'work.depends')).toEqual(['W-2', 'W-3']);
    // 落在持有方自己的集合里；前提不对（不是引用、不是 depends、类型不存在）是空集。
    expect(semantics.filterTargets('blocked', 'work.depends')).toEqual(['work']);
    expect(semantics.filterTargets('cycle', 'work.depends')).toEqual(['work']);
    expect(semantics.filterSet('blocked', 'issue.affects')).toEqual([]);
    expect(semantics.filterSet('cycle', 'issue.affects')).toEqual([]);
    expect(semantics.filterSet('blocked', 'work.state')).toEqual([]);
    expect(semantics.filterSet('blocked', 'ghost.depends')).toEqual([]);
    expect(semantics.filterTargets('blocked', 'issue.affects')).toEqual([]);
    expect(semantics.filterTargets('cycle', 'work.state')).toEqual([]);
  });

  it('pending picks the documents still pointed at by an unfinished affects holder, on the target side', () => {
    expect(semantics.filterSet('pending', 'issue.affects')).toEqual(['Q-1']);
    // 落在被指向的那一头：这个条件的 target 写的是关系，落点类型是需求。
    expect(semantics.filterTargets('pending', 'issue.affects')).toEqual(['req']);
    expect(semantics.filterSet('pending', 'work.depends')).toEqual([]);
    expect(semantics.filterTargets('pending', 'work.depends')).toEqual([]);
  });

  it('overlap picks the holders whose by value matches a live target from value, on the holder side', () => {
    expect(semantics.filterSet('overlap', 'review.target')).toEqual(['R-1', 'R-3', 'R-6']);
    expect(semantics.filterTargets('overlap', 'review.target')).toEqual(['review']);
    // 没写 independent 的关系没有重合可言。
    expect(semantics.filterSet('overlap', 'work.depends')).toEqual([]);
    expect(semantics.filterTargets('overlap', 'work.depends')).toEqual([]);
  });
});

describe('the projection request is collected from the declarations', () => {
  it('asks for enum, reference, judgment and independence fields of enabled types, and every reference relation', () => {
    // 独立性比的 by 在本类型上，from 在被指向的类型上：评审人是评审记录的字段，作者是被评审那一篇的字段。
    // 引擎对类型上没有的字段直接报 BAD_REQUEST，要错一个类型整份投影都取不回来。
    const authored: TypeDef = { ...task, fields: [...task.fields, field('author', 'strings')] };
    const review: TypeDef = {
      ...task,
      name: 'review',
      file: 'types/review.yaml',
      fields: [
        field('title', 'string'),
        field('reviewer', 'strings'),
        field('reviewed', 'refs', { of: ['task'] }, { independent: { by: 'reviewer', from: 'author' } }),
      ],
    };
    const request = projectionRequestOf([authored, ...types.filter((item) => item.name !== 'task'), review]);
    expect(request.types).toEqual({
      task: ['state', 'milestone', 'depends', 'requirement', 'owner', 'author'],
      milestone: [],
      criterion: ['state', 'condition', 'milestone'],
      review: ['reviewed', 'reviewer'],
    });
    expect(request.relations).toEqual(['task.milestone', 'task.depends', 'task.requirement', 'task.owner', 'criterion.milestone', 'review.reviewed']);
  });

  it('names only fields each asked type has, so the engine never rejects the request', () => {
    // 被指向的类型没启用（人）时它的文档不在投影里：不向它要 from，也不把它捎进请求。
    const review: TypeDef = {
      ...task,
      name: 'review',
      file: 'types/review.yaml',
      fields: [field('reviewer', 'strings'), field('audited', 'refs', { of: ['person'] }, { independent: { by: 'reviewer', from: 'name' } })],
    };
    const request = projectionRequestOf([...types, review]);
    expect(request.types.review).toEqual(['audited', 'reviewer']);
    expect(Object.keys(request.types).sort()).toEqual(['criterion', 'milestone', 'review', 'task']);
    // 自指的关系：by 和 from 都落在同一个类型上，只列一次（引用字段先收，by 的字段排在它后面）。
    const own: TypeDef = { ...task, name: 'handover', file: 'types/handover.yaml', fields: [field('owner', 'strings'), field('successor', 'refs', { of: ['handover'] }, { independent: { by: 'owner', from: 'owner' } })] };
    expect(projectionRequestOf([own]).types).toEqual({ handover: ['successor', 'owner'] });
  });
});

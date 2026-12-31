import { describe, expect, it } from 'vitest';
import type { ExtensionValue, FieldDef, FieldValue, TypeDef } from '../api/types';
import { queryBodyOf } from '../api/queries';
import { parseListState, withDefaultSort } from '../state/listState';
import { Semantics } from './evaluate';
import type { Projection } from './projection';
import { semanticQuery } from './query';

// 一个小库：任务落实需求（derive）、依赖任务（depends）；准则用 milestone 指着里程碑，自己带一句判断。四个类型都启用了 trace/v1。
function field(name: string, type: FieldDef['type'], extra: Partial<FieldDef> = {}, extensions: Record<string, ExtensionValue> = {}): FieldDef {
  return { name, label: name, required: false, symmetric: false, type, ...extra, extensions, extensionLines: {} };
}
const enabled = { semantics: 'trace/v1' };
const task: TypeDef = {
  name: 'task',
  label: 'task',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [
    field('state', 'enum', { values: ['todo', 'done'] }, { done: ['done'] }),
    field('requirement', 'ref', { of: ['requirement'] }, { trace: 'derive' }),
    field('depends', 'refs', { of: ['task'] }, { trace: 'depends' }),
  ],
};
const requirement: TypeDef = {
  name: 'requirement',
  label: 'requirement',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [field('state', 'enum', { values: ['draft', 'released', 'voided'] }, { done: ['released'], dropped: ['voided'] })],
};
const criterion: TypeDef = {
  name: 'criterion',
  label: 'criterion',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [field('condition', 'string', {}, { judgment: true }), field('milestone', 'ref', { of: ['milestone'] })],
};
const milestone: TypeDef = {
  name: 'milestone',
  label: 'milestone',
  valid: true,
  issues: [],
  extensions: enabled,
  fields: [field('state', 'enum', { values: ['planned', 'cancelled'] }, { dropped: ['cancelled'] })],
};
const types = [task, requirement, criterion, milestone];

function doc(id: string, type: string, path: string, fields: Record<string, FieldValue>): Projection['docs'][number] {
  return { id, path, number: id, type, collection: `${type}s`, fields, fieldLines: {} };
}

// 任务：T-1、T-2 落实 R-1，T-3 没写需求（无来源）。需求 R-3 作废：没有任务指向它，但作废的不算未覆盖。
const projection: Projection = {
  docs: [
    doc('R-1', 'requirement', 'requirements/R-1.md', { state: 'draft' }),
    doc('R-2', 'requirement', 'requirements/R-2.md', { state: 'draft' }),
    doc('R-3', 'requirement', 'requirements/R-3.md', { state: 'voided' }),
    doc('T-1', 'task', 'tasks/T-1.md', { state: 'todo', requirement: 'R-1' }),
    doc('T-2', 'task', 'tasks/T-2.md', { state: 'done', requirement: 'R-1' }),
    doc('T-3', 'task', 'tasks/T-3.md', { state: 'todo' }),
    doc('M-1', 'milestone', 'milestones/M-1.md', { state: 'planned' }),
    doc('M-2', 'milestone', 'milestones/M-2.md', { state: 'cancelled' }),
    // C-1 查的任务都做完了吗：T-1 没做完，不满足；C-2 查的里程碑已取消：一篇都没有，any 不满足；C-3 满足；C-4 判不了（句子切不开）。
    doc('C-1', 'criterion', 'criteria/C-1.md', { condition: 'all task state in done', milestone: 'M-1' }),
    doc('C-2', 'criterion', 'criteria/C-2.md', { condition: 'any milestone state in cancelled' }),
    doc('C-3', 'criterion', 'criteria/C-3.md', { condition: 'all milestone state in planned' }),
    doc('C-4', 'criterion', 'criteria/C-4.md', { condition: 'nonsense' }),
  ],
  relations: [
    { relation: 'task.requirement', edges: [['T-1', 'R-1'], ['T-2', 'R-1']] },
    // T-2 已完成，T-3 还没做：T-2 等的是没做完的 T-3，T-3 等的 T-2 已经做完；两篇互相等，在同一个环上。
    { relation: 'task.depends', edges: [['T-2', 'T-3'], ['T-3', 'T-2']] },
    { relation: 'criterion.milestone', edges: [['C-1', 'M-1']] },
  ],
};
const semantics = new Semantics(types, projection);

const conditionsOf = (search: string) => parseListState(search, 'requirements').semantic;

describe('semantic conditions on a list', () => {
  it('means no ids at all when the address carries none: the list goes on as before', () => {
    expect(semanticQuery(semantics, [], 'requirement')).toEqual({ ids: undefined, elsewhere: [] });
    expect(semanticQuery(null, [], 'requirement')).toEqual({ ids: undefined, elsewhere: [] });
  });

  it('waits for the semantic results: null, and an empty set rather than the whole collection if someone queries anyway', () => {
    const query = semanticQuery(null, conditionsOf('?unreferenced.task.requirement=1'), 'requirement');
    expect(query.ids).toBeNull();
    expect(query.elsewhere).toEqual([]);
  });

  it('turns each condition into the ids of the documents it keeps, on the same sets the badges and the matrix read', () => {
    // 没被任务指向的需求：R-2。R-3 作废，不算未覆盖。
    expect(semanticQuery(semantics, conditionsOf('?unreferenced.task.requirement=1'), 'requirement').ids).toEqual(['R-2']);
    // 没写来源的任务：T-3。
    expect(semanticQuery(semantics, conditionsOf('?unsourced.task.requirement=1'), 'task').ids).toEqual(['T-3']);
    // 判断不满足的准则：C-1、C-2；判不了的 C-4 不算。
    expect(semanticQuery(semantics, conditionsOf('?unmet.criterion=1'), 'criterion').ids).toEqual(['C-1', 'C-2']);
    // 没到的里程碑：C-1 指着 M-1 但不满足，M-1 没到；作废的 M-2 不算。
    expect(semanticQuery(semantics, conditionsOf('?unreached.criterion.milestone=1'), 'milestone').ids).toEqual(['M-1']);
  });

  it('turns the remaining judgments into sets as well: blocked, cycle, pending, overlap', () => {
    // 被阻塞的只有 T-2：它依赖的 T-3 还没做完。T-3 依赖的 T-2 已经做完，不算被阻塞。
    expect(semanticQuery(semantics, conditionsOf('?blocked.task.depends=1'), 'task').ids).toEqual(['T-2']);
    // 在环上的 T-2、T-3 两篇都在。
    expect(semanticQuery(semantics, conditionsOf('?cycle.task.depends=1'), 'task').ids).toEqual(['T-2', 'T-3']);
    // 这两个条件落在持有方（任务）身上：贴到需求集合上就是冲着别的类型去的，本地给空页。
    const elsewhere = semanticQuery(semantics, conditionsOf('?cycle.task.depends=1'), 'requirement');
    expect(elsewhere.ids).toEqual([]);
    expect(elsewhere.elsewhere).toEqual([{ condition: { kind: 'cycle', target: 'task.depends' }, types: ['task'] }]);
    // 前提不满足的条件（关系不是 affects、没声明 independent）是空集，也不算冲着别处去。
    expect(semanticQuery(semantics, conditionsOf('?pending.task.depends=1'), 'task')).toEqual({ ids: [], elsewhere: [] });
    expect(semanticQuery(semantics, conditionsOf('?overlap.task.depends=1'), 'task')).toEqual({ ids: [], elsewhere: [] });
  });

  it('intersects several conditions into one ids array, and keeps the empty array when nothing survives', () => {
    const both = conditionsOf('?unreferenced.task.requirement=1&unreached.criterion.milestone=1');
    // 两个条件各落在不同类型上：同一个集合里求交当然是空的。
    expect(semanticQuery(semantics, both, 'requirement').ids).toEqual([]);
    // 同一个类型上的两个条件求交：不满足的 C-1、C-2 里，没写里程碑的只剩 C-2。
    const same = conditionsOf('?unmet.criterion=1&unsourced.criterion.milestone=1');
    expect(semanticQuery(semantics, same, 'criterion').ids).toEqual(['C-2']);
  });

  it('gives an empty set, never an error, when the target does not exist or the declaration does not allow the judgement', () => {
    // 类型不存在、字段不是引用、类型没有判断字段、关系的那一头没启用（这里四个都启用了，拿不存在的字段当例子）。
    expect(semanticQuery(semantics, conditionsOf('?unreferenced.note.title=1'), 'note').ids).toEqual([]);
    expect(semanticQuery(semantics, conditionsOf('?unsourced.task.state=1'), 'task').ids).toEqual([]);
    expect(semanticQuery(semantics, conditionsOf('?unmet.task=1'), 'task').ids).toEqual([]);
    expect(semanticQuery(semantics, conditionsOf('?unreached.task.requirement=1'), 'requirement').ids).toEqual([]);
  });

  it('names the conditions aimed at another type, so the list can say so instead of querying', () => {
    // 准则指着里程碑的“没到”贴到了任务集合上：筛的是里程碑，不是任务。
    const query = semanticQuery(semantics, conditionsOf('?unreached.criterion.milestone=1'), 'task');
    expect(query.ids).toEqual([]);
    expect(query.elsewhere).toEqual([{ condition: { kind: 'unreached', target: 'criterion.milestone' }, types: ['milestone'] }]);
    // 多目标的关系落在几个类型上：行所在的类型是其中之一就不算冲着别处去。
    const wide: TypeDef = { ...task, fields: [...task.fields, field('subject', 'refs', { of: ['requirement', 'task'] }, { trace: 'affects' })] };
    const wideSemantics = new Semantics([wide, requirement, criterion, milestone], projection);
    expect(semanticQuery(wideSemantics, conditionsOf('?unreferenced.task.subject=1'), 'task').elsewhere).toEqual([]);
    // 前提不满足的条件哪里都落不了：不在“别处”里，只是空集。
    expect(semanticQuery(semantics, conditionsOf('?unmet.task=1'), 'task').elsewhere).toEqual([]);
  });
});

describe('the body of a query', () => {
  it('carries the same conditions as the address, with lists as arrays, and the ids only when given', () => {
    const state = withDefaultSort(
      parseListState('?col=tasks&q=x&tag=a&tag=b&in.state=todo&in.state=doing&unset.due=1&other.priority=1&from.due=2026-01-01&folder=sub&page=2&unreferenced.task.requirement=1', 'tasks'),
      [{ field: 'id', descending: true }],
    );
    expect(queryBodyOf(state)).toEqual({
      collection: 'tasks',
      q: 'x',
      tag: ['a', 'b'],
      // 条件按字段归在一起，字段按地址栏里的顺序。
      conditions: [
        { op: 'in', field: 'state', values: ['todo', 'doing'] },
        { op: 'unset', field: 'due' },
        { op: 'range', field: 'due', from: '2026-01-01', to: '' },
        { op: 'other', field: 'priority' },
      ],
      folder: 'sub',
      sort: ['-id'],
      page: 2,
    });
    // 语义条件不在请求体的条件里；它算出的编号集是 ids，空数组也带上这个键。
    const narrowed = queryBodyOf(state, []);
    expect(narrowed.ids).toEqual([]);
    expect(narrowed.conditions?.some((item) => item.op === 'in' && item.field === 'state')).toBe(true);
    expect(queryBodyOf(state, ['T-1'], 50)).toMatchObject({ ids: ['T-1'], pageSize: 50 });
    expect('ids' in queryBodyOf(state)).toBe(false);
  });
});

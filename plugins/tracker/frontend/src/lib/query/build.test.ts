import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import type { Semantics } from '../semantics/evaluate';
import { parseListState, withDefaultSort } from '../state/listState';
import { facetsQuery, headsQuery, listQuery, pointingQuery, projectionQuery, relationQuery, rowsQuery, scopeOf, titlesQuery, traceQuery } from './build';

// 查询的构造函数：界面上的几样东西拼成一条 Query。形状之间只差几个键有没有，构造函数要把该带的键带上、
// 不该带的一个不带（多了就成别的形状，引擎按 400 拒）。
describe('a list query', () => {
  it('carries the same conditions as the address, with lists as arrays, and the ids only when given', () => {
    const state = withDefaultSort(
      parseListState(
        '?col=tasks&q=x&tag=a&tag=b&in.state=todo&in.state=doing&unset.due=1&other.priority=1&from.due=2026-01-01&folder=sub&page=2&unreferenced.task.requirement=1',
      ),
      [{ field: 'id', descending: true }],
    );
    expect(listQuery(state)).toEqual({
      scope: { collection: 'tasks' },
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
    // 语义条件不在条件的里；它算出的编号集是 ids，空数组也带上这个键。
    const narrowed = listQuery(state, []);
    expect(narrowed.ids).toEqual([]);
    expect(narrowed.conditions?.some((item) => item.op === 'in' && item.field === 'state')).toBe(true);
    expect(listQuery(state, ['T-1'], 50)).toMatchObject({ ids: ['T-1'], pageSize: 50 });
    expect('ids' in listQuery(state)).toBe(false);
  });

  it('is bare when nothing is set: the scope alone is a query', () => {
    expect(listQuery(parseListState('?col=tasks'))).toEqual({ scope: { collection: 'tasks' } });
  });

  // 没有集合是全库：展开和语义条件隐含的类型写进 scope，引擎按它们核对排序列、挑聚合的维度；什么都隐含不了就是 all。
  it('takes the whole library without a collection, narrowed to the types the expansion implies', () => {
    const types = [
      { name: 'task', fields: [{ name: 'project', type: 'ref', of: ['project'] }, { name: 'depends', type: 'refs', of: ['task'] }] },
      { name: 'project', fields: [] },
    ] as unknown as TypeDef[];
    expect(listQuery(parseListState('?q=x'))).toEqual({ scope: { all: true }, q: 'x' });
    expect(scopeOf(parseListState('?pointing.task.project=P-0001'), { types, semantics: null })).toEqual({ types: ['task'] });
    expect(scopeOf(parseListState('?points.task.project=P-0001'), { types, semantics: null })).toEqual({ types: ['project'] });
    // 语义条件的目标由本轮的语义结论给；结论还没到时什么都不隐含。
    const semantics = { filterTargets: () => ['task'] } as unknown as Semantics;
    expect(scopeOf(parseListState('?unmet.task=1'), { types, semantics })).toEqual({ types: ['task'] });
    expect(scopeOf(parseListState('?unmet.task=1'), { types, semantics: null })).toEqual({ all: true });
  });

  it('carries the expansion as one expand: both sides when the address has both', () => {
    expect(listQuery(parseListState('?points.task.depends=T-0001'))).toEqual({
      scope: { all: true },
      expand: [{ relation: 'task.depends', direction: 'forward', target: ['T-0001'] }],
    });
    expect(listQuery(parseListState('?col=tasks&points.task.depends=T-0001&pointing.task.depends=T-0002'))).toEqual({
      scope: { collection: 'tasks' },
      expand: [{ relation: 'task.depends', direction: 'both', target: ['T-0001', 'T-0002'] }],
    });
  });
});

describe('the other shapes', () => {
  const state = parseListState('?col=tasks&q=x&in.state=todo&sort=-id&page=3');

  it('an aggregation shares the filters but takes neither sort nor page', () => {
    expect(facetsQuery(state)).toEqual({
      scope: { collection: 'tasks' },
      q: 'x',
      conditions: [{ op: 'in', field: 'state', values: ['todo'] }],
      groupBy: [],
    });
    expect(facetsQuery(state, ['T-1'])).toMatchObject({ ids: ['T-1'] });
  });

  it('a neighbourhood asks for one node or a batch of heads, grouped the way the caller reads', () => {
    expect(traceQuery('T-0001', 'collection')).toEqual({
      scope: { all: true },
      expand: [{ relation: '*', direction: 'both', target: ['T-0001'] }],
      groupBy: ['relation', 'collection'],
      fields: 'compact',
      pageSize: 50,
    });
    expect(traceQuery('T-0001', 'relation', 10)).toMatchObject({ groupBy: ['relation'], pageSize: 10 });
    expect(headsQuery(['T-0001', 'T-0002'], 'relation')).toMatchObject({
      expand: [{ target: ['T-0001', 'T-0002'] }],
      pageSize: 0,
    });
  });

  it('a whole relation groups by target and lists ids', () => {
    expect(relationQuery('task.depends')).toEqual({
      scope: { all: true },
      expand: [{ relation: 'task.depends' }],
      groupBy: ['target'],
      fields: 'ids',
    });
    expect(relationQuery('task.@links', { missingOnly: true }).expand).toEqual([{ relation: 'task.@links', missingOnly: true }]);
    expect(relationQuery('task.depends', { by: 'state' }).expand).toEqual([{ relation: 'task.depends', by: 'state' }]);
  });

  it('rows by id are a compact list; titles are their own shape', () => {
    expect(rowsQuery(['T-0002', 'T-0001'], 'state')).toEqual({
      scope: { all: true },
      ids: ['T-0002', 'T-0001'],
      fields: 'compact',
      pageSize: 500,
      by: 'state',
    });
    expect(titlesQuery({ collection: 'tasks' })).toEqual({ scope: { collection: 'tasks' }, fields: 'titles' });
    expect(titlesQuery({ type: 'task' }).scope).toEqual({ type: 'task' });
  });

  it('a projection takes its types as the scope and expands every relation', () => {
    const request = { types: { task: ['state', 'depends'], milestone: [] as string[] }, relations: ['task.depends'] };
    expect(projectionQuery(request)).toEqual({
      scope: { types: ['task', 'milestone'] },
      fields: { task: ['state', 'depends'], milestone: [] },
      expand: [{ relation: 'task.depends' }],
    });
    expect(projectionQuery(request, 'abc:7').since).toBe('abc:7');
  });

  it('an expansion used as a filter names the other side of a relation', () => {
    expect(pointingQuery('task.milestone', 'reverse', ['M-0001'])).toEqual({
      scope: { all: true },
      expand: [{ relation: 'task.milestone', direction: 'reverse', target: ['M-0001'] }],
    });
    expect(pointingQuery('@links', 'reverse', ['T-0001'], { collection: 'tasks' }).scope).toEqual({ collection: 'tasks' });
  });
});

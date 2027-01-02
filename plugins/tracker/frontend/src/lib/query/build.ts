// 查询的构造函数：把界面上的几样东西（列表状态、一个编号、一条关系、投影清单）拼成一条 Query。
// 纯逻辑，不认识 Svelte、DOM 和接口。交接用的变换也放这里：追溯组交给列表，就是一条带展开的列表。
import type { TraceGrouping } from '../api/types';
import type { ProjectionRequest } from '../semantics/projection';
import type { ListState } from '../state/listState';
import type { FacetsQuery, ListQuery, ProjectionQuery, QueryCondition, RelationQuery, Scope, TitlesQuery, TraceQuery } from './shapes';

const conditionsOf = (state: ListState): QueryCondition[] | undefined => {
  const out: QueryCondition[] = [];
  for (const item of state.conditions) {
    if (item.values.length > 0) out.push({ op: 'in', field: item.field, values: [...item.values] });
    if (item.unset) out.push({ op: 'unset', field: item.field });
    if (item.other) out.push({ op: 'other', field: item.field });
    if (item.from !== '' || item.to !== '') out.push({ op: 'range', field: item.field, from: item.from, to: item.to });
  }
  return out.length > 0 ? out : undefined;
};

const sortOf = (state: ListState): string[] | undefined => {
  const out = state.sort.map((key) => (key.descending ? '-' : '') + key.field);
  return out.length > 0 ? out : undefined;
};

// 筛选的四样：关键字、标签、条件、子文件夹。聚合和列表共用。
const filterOf = (state: ListState) => {
  const filter: Pick<ListQuery, 'q' | 'tag' | 'conditions' | 'folder'> = {};
  if (state.q !== '') filter.q = state.q;
  if (state.tags.length > 0) filter.tag = [...state.tags];
  const conditions = conditionsOf(state);
  if (conditions) filter.conditions = conditions;
  if (state.folder) filter.folder = state.folder;
  return filter;
};

// 列表：范围是列表状态里的那个集合。ids 是语义条件算出来的编号集：给了就带上这个键（空数组也带，
// 引擎见到它就一篇都不列），不给就不按编号过滤。
export function listQuery(state: ListState, ids?: string[], pageSize?: number): ListQuery {
  const query: ListQuery = { scope: { collection: state.collection }, ...filterOf(state) };
  const sort = sortOf(state);
  if (sort) query.sort = sort;
  if (state.page > 1) query.page = state.page;
  if (pageSize !== undefined) query.pageSize = pageSize;
  if (ids !== undefined) query.ids = ids;
  return query;
}

// 聚合：同样的筛选，维度用引擎的默认一套（标签、每个枚举字段、取值有限的几种字段）。
export function facetsQuery(state: ListState, ids?: string[]): FacetsQuery {
  return { scope: { collection: state.collection }, ...filterOf(state), groupBy: [], ...(ids !== undefined ? { ids } : {}) };
}

const groupingKeys = (grouping: TraceGrouping): ('relation' | 'collection')[] =>
  grouping === 'collection' ? ['relation', 'collection'] : ['relation'];

// 一篇文档的邻域：面板按集合分组，追溯视图按关系分组。
export function traceQuery(id: string, grouping: TraceGrouping, pageSize = 50): TraceQuery {
  return {
    scope: { all: true },
    expand: [{ relation: '*', direction: 'both', target: [id] }],
    groupBy: groupingKeys(grouping),
    fields: 'compact',
    pageSize,
  };
}

// 一批节点的组头：只要组，不要行。追溯视图进来时一次把根行的都要回来。
export function headsQuery(ids: string[], grouping: TraceGrouping): TraceQuery {
  return {
    scope: { all: true },
    expand: [{ relation: '*', direction: 'both', target: [...ids] }],
    groupBy: groupingKeys(grouping),
    fields: 'compact',
    pageSize: 0,
  };
}

// 按编号取紧凑行：编号集加紧凑行的列表。列表是快照顺序，顺序照请求由调用处排回去。
export function rowsQuery(ids: string[], by?: string): ListQuery & { fields: 'compact' } {
  return {
    scope: { all: true },
    ids: [...ids],
    fields: 'compact',
    pageSize: 500,
    ...(by !== undefined ? { by } : {}),
  };
}

// 整条关系：谁指向谁。relation 写“<类型>.<字段>”，字段也可以是 @children 或 @links。
export function relationQuery(relation: string, options: { by?: string; missingOnly?: boolean } = {}): RelationQuery {
  const expand: RelationQuery['expand'][number] = { relation };
  if (options.by !== undefined) expand.by = options.by;
  if (options.missingOnly) expand.missingOnly = true;
  return { scope: { all: true }, expand: [expand], groupBy: ['target'], fields: 'ids' };
}

// 投影：清单里的类型就是范围，每条关系展开成整条关系的边。
export function projectionQuery(request: ProjectionRequest, since?: string): ProjectionQuery {
  const query: ProjectionQuery = {
    scope: { types: Object.keys(request.types) },
    fields: request.types,
    expand: request.relations.map((relation) => ({ relation })),
  };
  if (since !== undefined) query.since = since;
  return query;
}

// 引用字段的候选值：一个集合或一个类型的全部集合里编号正常的文档，只有编号和标题。
export function titlesQuery(scope: TitlesQuery['scope']): TitlesQuery {
  return { scope, fields: 'titles' };
}

// 展开当筛选：沿一条关系和这些编号相连的另一侧。追溯组头的“在表格中查看”和反向链接用它。
export function pointingQuery(relation: string, direction: 'forward' | 'reverse', target: string[], scope: Scope = { all: true }): ListQuery {
  return { scope, expand: [{ relation, direction, target: [...target] }] };
}

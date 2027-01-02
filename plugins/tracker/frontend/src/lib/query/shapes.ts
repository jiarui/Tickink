// 一条查询的线上形状：POST /api/query 的请求体。扁平的、字段固定的结构——参数的组合推得出形状，
// 不是几种形状之一引擎报 400。这里按形状分成几种类型：非法的组合在编译期就拼不出来。
// 形状之间的差别就是几个键有没有：groupBy 有值是聚合；expand 带 target 是列表上的筛选，带 * 和 groupBy 是追溯；
// fields 是对象是投影、是 titles 是标题清单；expand 不带 target 而 groupBy 是 target 是整条关系。

export type Scope = { collection: string } | { type: string } | { types: string[] } | { all: true };

export type ConditionOp = 'in' | 'has' | 'unset' | 'other' | 'range' | 'under';

export interface QueryCondition {
  op: ConditionOp;
  field: string;
  values?: string[];
  from?: string;
  to?: string;
}

export type Direction = 'forward' | 'reverse' | 'both';

// relation 写“类型.字段”、“类型.@children”、“类型.@links”、“@links”（不限来源类型的正文链接），或 *
// （目录里和 target 有关的全部关系）。
export interface Expansion {
  relation: string;
  direction?: Direction;
  target?: string[];
  by?: string;
  missingOnly?: boolean;
}

// 筛选：每一样都是单篇文档自己的结构判断。
interface Filter {
  q?: string;
  tag?: string[];
  conditions?: QueryCondition[];
  // 键在就按它过滤，空数组是空集：语义条件算出来的编号集从这里走。
  ids?: string[];
  hasIssues?: boolean;
  folder?: string;
}

export interface ListQuery extends Filter {
  scope: Scope;
  // 带了就是展开当筛选，每一项必带 target：列表是关系的另一侧。
  expand?: Expansion[];
  // all 是全字段（默认），compact 是紧凑行（编号、标题、类型、集合、文件夹和几个标志）。
  fields?: 'all' | 'compact';
  // - 开头的是降序。
  sort?: string[];
  page?: number;
  pageSize?: number;
  // 紧凑行另带的一个枚举列。
  by?: string;
}

// 按一个集合的列表：设置页翻问题文档用的那种，范围恒有一个集合名。
export type PageListQuery = Omit<ListQuery, 'scope'> & { scope: { collection: string } };

export interface FacetsQuery extends Filter {
  scope: Scope;
  // 有值就是聚合：空数组是默认的维度，非空只聚这几维。
  groupBy: string[];
}

// 追溯：一批节点的邻域，按关系分组（分组键里有 collection 就是持有方的每个集合各一组）。
export interface TraceQuery {
  scope: Scope;
  expand: { relation: '*'; direction: Direction; target: string[] }[];
  groupBy: ('relation' | 'collection')[];
  fields: 'compact';
  // 每组第一页的行数，0 是只要组头。
  pageSize?: number;
}

// 整条关系：按目标分组，成员是编号。
export interface RelationQuery {
  scope: Scope;
  expand: { relation: string; direction?: 'forward'; by?: string; missingOnly?: boolean }[];
  groupBy: ['target'];
  fields: 'ids';
}

// 投影：每个类型选字段的文档清单加若干条整条关系的边，带版本令牌。
export interface ProjectionQuery {
  scope: Scope;
  fields: Record<string, string[]>;
  expand?: { relation: string }[];
  since?: string;
}

export interface TitlesQuery {
  scope: { collection: string } | { type: string };
  fields: 'titles';
}

export type Query = ListQuery | FacetsQuery | TraceQuery | RelationQuery | ProjectionQuery | TitlesQuery;

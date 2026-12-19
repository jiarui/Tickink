// 追溯的统一模型：一篇文档的追溯等于若干组，每组是一条关系加一串文档，每篇都能这样再展开。
// 一条关系声明一次、存一处（就是那个引用字段），读成两个方向：引用指向上游，持有字段的那一侧是下游。
// 纯逻辑，不认识 Svelte 和消息表。
import type { Collection, DocSummary, Facets, FieldDef, FieldValue, TypeDef } from '../api/types';
import { quickCreateTarget, type QuickTarget } from '../refs/quickCreate';
import { collectionsOfType } from '../refs/titles';
import type { CreateTarget } from '../state/draft';
import { buildQuery, type ListState } from '../state/listState';
import { canHaveChildren, parentOf } from '../tree/children';
import { childFolderOf, type Numbering } from '../tree/tree';

// 追溯只用到集合的这几样：名字、类型和编号方式（判一篇文档所在的文件夹是不是以编号命名的）。
export type LibraryShape = Pick<Collection, 'name' | 'type'> & Numbering;

// 一篇文档在追溯里的样子。根节点带着界面上当前的值（含还没存完的改动），展开出来的节点是取回的摘要。
export interface TraceNode {
  id: string;
  type: string;
  collection: string;
  folder: string;
  title: string;
  fields: Record<string, FieldValue>;
  hasErrors: boolean;
}

export type TraceSide = 'upstream' | 'downstream' | 'related';

// 一组取回来的数据。
export interface GroupData {
  // 组里的文档，最多一页。按编号取时顺序照请求的编号，找不到的编号不在里面。
  items: DocSummary[];
  // 组里一共有几篇，不含找不到的编号。
  total: number;
  // 列的文档的类型里各个枚举字段的分布。按编号取且一页装得下时由取回的文档算出来；取不到时是 null。
  facets: Facets | null;
  // 按编号取时找不到的编号：引用指向不存在的文档（断链）、指向别的类型的文档、缺上级。
  missing: string[];
}

// 一条查询：发到哪个集合、带什么参数。列表和聚合共用它。
export interface TraceQuery {
  collection: string;
  params: URLSearchParams;
}

export interface TraceGroup {
  // 节点内唯一。
  key: string;
  side: TraceSide;
  // 关系落在哪个字段上。文件夹里的上级和子项不是字段表达的关系，是 null。
  field: FieldDef | null;
  // 关系写在哪个类型的文档上；没有字段时是节点自己的类型。类型读不到时是 null。
  holderType: TypeDef | null;
  // 组里列的文档的类型：分布、进展、阻塞看它的第一个枚举字段和它声明的 done。读不到时是 null。
  targetType: TypeDef | null;
  // 按编号取：这个节点的字段里写着哪些编号，这些就是要列的文档，顺序照字段里的；上级是那一篇的编号。
  // 发到目标类型的各个集合（collections）；目标类型读不到时退回节点自己的集合。
  ids: string[] | null;
  collections: string[];
  // 按条件取：下游、相关的对面那一头和子项。
  queries: TraceQuery[] | null;
  // 子项那一组：新建的草稿放进和节点同名的文件夹，文件夹到保存才建。
  children: boolean;
  // “新建”走哪条路。draft：开一篇引用这个节点的草稿，关系写在列出来的那一侧；quick：引用字段下拉框
  // 底部那条路，建好把新编号写回这个节点的字段并立即保存，关系写在这个节点上；child：新建子项；
  // none：文件夹里的上级，没有可写回的字段。
  create: 'draft' | 'quick' | 'child' | 'none';
}

// 面板一页最多列这么多篇，多出来的给“还有 N 篇 · 在表格中查看”。
export const groupPageSize = 50;

// 地址栏里“在表格中查看”最多带上这么多编号：地址有长度上限。
const tableIdLimit = 300;

// 引用字段指向哪个类型：写了 of 就是它，没写的是字段所在的类型（只在文档自己所在的集合里找）。
function targetOf(field: FieldDef, holder: TypeDef | null, types: TypeDef[]): TypeDef | null {
  if (field.of === undefined) return holder;
  return types.find((item) => item.name === field.of) ?? null;
}

// 引用字段是不是指向这个类型的文档。
function pointsAt(field: FieldDef, holder: TypeDef, docType: string): boolean {
  return field.of === undefined ? holder.name === docType : field.of === docType;
}

// 一个引用字段的查询发到哪些集合：写了 of 的，是它指向的类型的各个集合；没写的只认文档自己所在的集合
// （它和文档同一个类型）。目标类型读不到、没有集合时也退回节点自己的集合。
function collectionsFor(field: FieldDef, target: TypeDef | null, node: TraceNode, collections: LibraryShape[]): string[] {
  if (field.of === undefined || target === null) return [node.collection];
  const names = collectionsOfType(collections, target.name);
  return names.length > 0 ? names : [node.collection];
}

// 一个引用字段里写的编号：单个值算一个，列表逐个算；空白的和重复的去掉。
export function idsOf(value: FieldValue | undefined): string[] {
  const list = typeof value === 'string' ? [value] : Array.isArray(value) ? value : [];
  const out: string[] = [];
  for (const item of list) {
    const id = item.trim();
    if (id !== '' && !out.includes(id)) out.push(id);
  }
  return out;
}

// 哪些文档的这个字段指向这一篇：单个引用是“等于”，引用列表是“含有”。
export function referrerQuery(collection: string, field: FieldDef, id: string): TraceQuery {
  const params = new URLSearchParams({ name: collection });
  params.set((field.type === 'refs' ? 'has.' : 'in.') + field.name, id);
  params.set('pageSize', String(groupPageSize));
  return { collection, params };
}

// 子项那一页：同一个集合里、放在这篇同名文件夹里的文档，按编号排。只含这一层。
export function childrenListState(node: Pick<TraceNode, 'id' | 'folder' | 'collection'>): ListState {
  return {
    collection: node.collection,
    q: '',
    tags: [],
    conditions: [],
    folder: childFolderOf(node),
    sort: [{ field: 'id', descending: false }],
    page: 1,
  };
}

function childrenQuery(node: TraceNode): TraceQuery {
  const params = buildQuery(childrenListState(node));
  params.set('pageSize', String(groupPageSize));
  return { collection: node.collection, params };
}

// 一篇文档的追溯有哪些组：上游（本类型的每个引用字段，加上文件夹里的上级）、下游（别的类型里每个指向
// 本类型的字段，每个持有它的集合各一组，加上同名文件夹里的子项）、相关（trace: related 的字段，两头都读）。
export function traceGroups(node: TraceNode, types: TypeDef[], collections: LibraryShape[]): TraceGroup[] {
  const type = types.find((item) => item.name === node.type) ?? null;
  const numbering = collections.find((item) => item.name === node.collection);
  const out: TraceGroup[] = [];
  const relatedOwn: FieldDef[] = [];

  for (const field of type?.fields ?? []) {
    if (field.type !== 'ref' && field.type !== 'refs') continue;
    // 双向的关系不分上下游，单独收到相关里。
    if (field.trace === 'related') {
      relatedOwn.push(field);
      continue;
    }
    const target = targetOf(field, type, types);
    out.push({
      key: 'up:' + field.name,
      side: 'upstream',
      field,
      holderType: type,
      targetType: target,
      ids: idsOf(node.fields[field.name]),
      collections: collectionsFor(field, target, node, collections),
      queries: null,
      children: false,
      create: 'quick',
    });
  }

  // 文件夹里的上级：它所在的文件夹以那一篇的编号命名。在集合根上、或者在普通的分组文件夹里的文档没有。
  const parent = type !== null && numbering !== undefined ? parentOf(node, numbering) : null;
  if (type !== null && parent !== null) {
    out.push({
      key: 'up:@parent',
      side: 'upstream',
      field: null,
      holderType: type,
      targetType: type,
      ids: [parent],
      collections: [node.collection],
      queries: null,
      children: false,
      create: 'none',
    });
  }

  // 指向这个类型的字段，写在各个类型里。没写 of 的只认文档自己所在的集合：它和文档同一个类型。
  const relatedInbound: { holder: TypeDef; field: FieldDef }[] = [];
  for (const holder of types) {
    for (const field of holder.fields) {
      if (field.type !== 'ref' && field.type !== 'refs') continue;
      if (!pointsAt(field, holder, node.type)) continue;
      if (field.trace === 'related') {
        relatedInbound.push({ holder, field });
        continue;
      }
      for (const name of collectionsFor(field, holder, node, collections)) {
        out.push({
          key: `down:${name}:${field.name}`,
          side: 'downstream',
          field,
          holderType: holder,
          targetType: holder,
          ids: null,
          collections: [name],
          queries: [referrerQuery(name, field, node.id)],
          children: false,
          create: 'draft',
        });
      }
    }
  }

  // 子项只给带编号的文档：路径型 id 的文档没有可以拿来命名文件夹的编号。
  if (type !== null && canHaveChildren(node)) {
    out.push({
      key: 'down:@children',
      side: 'downstream',
      field: null,
      holderType: type,
      targetType: type,
      ids: null,
      collections: [node.collection],
      queries: [childrenQuery(node)],
      children: true,
      create: 'child',
    });
  }

  if (type !== null) relatedGroups(node, type, types, collections, relatedOwn, relatedInbound, out);
  return out;
}

// 相关：写一头就够，读的时候两头都看。这个节点的类型声明了相关字段，就从它读出它指向的文档；对面那一头
// 写了相关字段指向这个类型，也从这里看得到。两头都写了只算一条：自己这一头指向那个类型的相关字段恰好
// 一个时才并进来；多于一个就分不清该并给谁，各成一组，不猜。自指的相关字段（需求的“冲突”）两头读的
// 是同一个字段：它指向的，和指向它的。
function relatedGroups(
  node: TraceNode,
  type: TypeDef,
  types: TypeDef[],
  collections: LibraryShape[],
  relatedOwn: FieldDef[],
  relatedInbound: { holder: TypeDef; field: FieldDef }[],
  out: TraceGroup[],
): void {
  const own = relatedOwn.map((field) => ({ field, target: targetOf(field, type, types) }));
  const merged = new Set<FieldDef>();
  for (const { field, target } of own) {
    const inbound = relatedInbound.filter(({ holder, field: theirs }) => {
      if (target === null || holder.name !== target.name) return false;
      if (target.name === type.name) return theirs === field;
      return own.filter((item) => item.target?.name === target.name).length === 1;
    });
    for (const entry of inbound) merged.add(entry.field);
    out.push({
      key: 'rel:' + field.name,
      side: 'related',
      field,
      holderType: type,
      targetType: target,
      ids: idsOf(node.fields[field.name]),
      collections: collectionsFor(field, target, node, collections),
      queries: inbound.map(({ holder, field: theirs }) =>
        referrerQuery(collectionsFor(theirs, holder, node, collections)[0], theirs, node.id),
      ),
      children: false,
      create: 'quick',
    });
  }

  // 没有并进去的对面那一头：各成一组，和下游一样读。
  for (const { holder, field } of relatedInbound) {
    if (merged.has(field)) continue;
    for (const name of collectionsFor(field, holder, node, collections)) {
      out.push({
        key: `rel:${name}:${field.name}`,
        side: 'related',
        field,
        holderType: holder,
        targetType: holder,
        ids: null,
        collections: [name],
        queries: [referrerQuery(name, field, node.id)],
        children: false,
        create: 'draft',
      });
    }
  }
}

// 下游和相关（对面那一头）的“新建”：开一篇引用这个节点的草稿，保存才建。建在哪个集合沿用引用字段下拉框
// 底部那条路的规则：节点所在的集合属于列出来的类型时建在它里面、同一个子文件夹；否则那个类型只有一个
// 集合时建在它的根目录，有好几个又分不清该建在哪个时不给。子项放进节点的同名文件夹。
export function draftTargetOf(group: TraceGroup, node: TraceNode, collections: LibraryShape[]): CreateTarget | null {
  if (group.targetType === null) return null;
  if (group.children) {
    return { type: group.targetType, collection: node.collection, folder: childFolderOf(node), initial: {}, mkdir: true };
  }
  if (group.create !== 'draft' || group.field === null) return null;
  const names = collectionsOfType(collections, group.targetType.name);
  const same = names.includes(node.collection);
  if (!same && names.length !== 1) return null;
  return {
    type: group.targetType,
    collection: same ? node.collection : names[0],
    folder: same ? node.folder : '',
    initial: { [group.field.name]: group.field.type === 'refs' ? [node.id] : node.id },
  };
}

// 上游和相关（自己这一头）的“新建…”：引用字段下拉框底部那条路。建好之后由调用方把新编号写回这个节点的
// 字段并保存，所以只给正在打开的那一篇用。目标类型不存在、没有集合，或者表单里没有要问的字段时不给。
export function quickTargetOf(
  group: TraceGroup,
  node: TraceNode,
  types: TypeDef[],
  collections: LibraryShape[],
): QuickTarget | null {
  if (group.create !== 'quick' || group.field === null || group.holderType === null) return null;
  return quickCreateTarget(
    group.field,
    { collection: node.collection, folder: node.folder, type: group.holderType },
    types,
    collections,
  );
}

// “在表格中查看”按哪一头带条件：按编号取的组是 ids，按条件取的组是 query。两头都读的相关放不进一张表
// （地址栏里的条件只有“并且”）：哪一头有文档就按哪一头带，两头都有就不给。没有可带的是 null。
export type TableSide = 'ids' | 'query';
export function tableSideOf(group: TraceGroup, data: GroupData): TableSide | null {
  if (group.ids === null) return 'query';
  if (group.queries === null || group.queries.length === 0) return 'ids';
  const own = group.ids.filter((id) => !data.missing.includes(id)).length;
  const theirs = data.total - own;
  if (own > 0 && theirs === 0) return 'ids';
  return own === 0 && theirs > 0 ? 'query' : null;
}

// “在表格中查看”可以落到哪些集合，按带条件的那一头算。调用方挑第一个有表格视图的。
export function tableCollectionsOf(group: TraceGroup, side: TableSide = group.ids !== null ? 'ids' : 'query'): string[] {
  return side === 'ids' ? group.collections : (group.queries ?? []).map((query) => query.collection);
}

// “在表格中查看”带的列表状态：这一组的文档在它的集合里看。按编号取的组带 in.id；按条件取的单个引用带 in.<字段>；
// 子项只看那个文件夹。引用列表的条件是 has.<字段>，地址栏的列表状态里没有这种写法，给不出。
export function groupListState(
  group: TraceGroup,
  node: TraceNode,
  collection: string,
  side: TableSide = group.ids !== null ? 'ids' : 'query',
): ListState | null {
  const rest = (): Omit<ListState, 'collection' | 'conditions'> => ({ q: '', tags: [], folder: undefined, sort: [], page: 1 });
  const condition = (field: string, values: string[]) => ({ field, values, unset: false, other: false, from: '', to: '' });
  if (group.children) return { ...childrenListState(node) };
  if (side === 'ids') {
    return { collection, ...rest(), conditions: [condition('id', group.ids?.slice(0, tableIdLimit) ?? [])] };
  }
  if (group.field === null || group.field.type !== 'ref') return null;
  return { collection, ...rest(), conditions: [condition(group.field.name, [node.id])] };
}

// 追溯面板上对一组能做的事：组头怎么称呼、“新建”建到哪儿、“在表格中查看”带什么条件。
// 组的构成由引擎算好送来（GET /api/doc/trace），这里不重复那套规则。纯逻辑，不认识 Svelte 和消息表。
import type { Collection, FieldDef, TraceGroup, TypeDef } from '../api/types';
import { quickCreateTarget, type QuickTarget } from '../refs/quickCreate';
import { collectionsOfType } from '../refs/titles';
import type { CreateTarget } from '../state/draft';
import type { ConditionState, ListState } from '../state/listState';
import type { Numbering } from '../tree/tree';

// 追溯只用到集合的这几样：名字、类型和编号方式。
export type LibraryShape = Pick<Collection, 'name' | 'type'> & Numbering;

// 面板上的一个节点：正在打开的那一篇，或者展开出来的紧凑的行。操作只认这几样。
// lifecycle 是这一篇在显式生命周期字段上的值：作废的判断看它，这一篇作废了组头上就不再给它下判断。
// 引擎送的行里有它（TraceRow.lifecycle）；根行由调用方从整篇的字段算。
export interface TraceNode {
  id: string;
  type: string;
  collection: string;
  folder: string;
  childFolder: string;
  lifecycle?: string;
}

// 一组里关系和目标的定义，从类型里按名字找出来。类型读不到的那几项是 null。
export interface GroupDefs {
  holder: TypeDef | null;
  field: FieldDef | null;
  // 组里列的文档的类型，读得到的那些。引用字段的 of 可以写好几个，所以是一个列表。
  targets: TypeDef[];
  // 只指向一个类型时它是什么；指向好几个时是 null：分布、进展、就地新建这些要选定一个类型的事看它。
  target: TypeDef | null;
}

export function definitionsOf(group: TraceGroup, types: TypeDef[]): GroupDefs {
  const holder = types.find((item) => item.name === group.holderType) ?? null;
  const targets = group.targetTypes.flatMap((name) => {
    const found = types.find((item) => item.name === name);
    return found === undefined ? [] : [found];
  });
  return {
    holder,
    field: holder?.fields.find((item) => item.name === group.field) ?? null,
    targets,
    target: group.targetTypes.length === 1 ? (targets[0] ?? null) : null,
  };
}

// 组里列的文档的类型的名字，给组头的标题用：几个就用“、”连起来。类型读不到时退回类型的名字。
export function typeLabelOf(defs: GroupDefs, group: TraceGroup, separator: string): string {
  if (defs.targets.length > 0) return defs.targets.map((item) => item.label).join(separator);
  return group.targetTypes.join(separator);
}

// 按判断的清单条件，落在被指向的那一头的集合里。字段写的是关系“<类型>.<字段>”。矩阵顶上的清单和追溯面板里的
// 徽章都从这里进表格。
function judgedListState(
  relation: { holder: { name: string }; field: { name: string } },
  collection: string,
  judged: 'unreferenced' | 'unreached',
): ListState {
  const condition: ConditionState = { field: `${relation.holder.name}.${relation.field.name}`, values: [], unset: false, other: false, from: '', to: '' };
  if (judged === 'unreferenced') condition.unreferenced = true;
  else condition.unreached = true;
  return {
    collection,
    q: '',
    tags: [],
    conditions: [condition],
    folder: undefined,
    sort: [],
    page: 1,
  };
}

// “没被指向”的清单条件：没有任何未作废的文档沿这条关系指向它。界面上在 trace: derive 的关系上叫它“未覆盖”。
export function unreferencedListState(
  relation: { holder: { name: string }; field: { name: string } },
  collection: string,
): ListState {
  return judgedListState(relation, collection, 'unreferenced');
}

// “没到”的清单条件：指着它的准则没有全部满足，或者一条都没有。
export function unreachedListState(
  relation: { holder: { name: string }; field: { name: string } },
  collection: string,
): ListState {
  return judgedListState(relation, collection, 'unreached');
}

// “不满足”的清单条件：这类文档里自己的判断不满足的。只写类型，落在它们自己的集合里。
export function unmetListState(holder: { name: string }, collection: string): ListState {
  const condition: ConditionState = { field: holder.name, values: [], unset: false, other: false, from: '', to: '' };
  condition.unmet = true;
  return {
    collection,
    q: '',
    tags: [],
    conditions: [condition],
    folder: undefined,
    sort: [],
    page: 1,
  };
}

// “无来源”的清单条件：这个字段没有设置的。条件落在持有方的集合里。矩阵顶上的清单和追溯面板里的
// “无来源”徽章都从这里进表格。
export function unsetListState(
  relation: { field: { name: string } },
  collection: string,
): ListState {
  return {
    collection,
    q: '',
    tags: [],
    conditions: [{ field: relation.field.name, values: [], unset: true, other: false, from: '', to: '' }],
    folder: undefined,
    sort: [],
    page: 1,
  };
}

// 子项那一页：同一个集合里、放在这篇同名文件夹里的文档，按编号排。只含这一层。
export function childrenListState(node: Pick<TraceNode, 'childFolder' | 'collection'>): ListState {
  return {
    collection: node.collection,
    q: '',
    tags: [],
    conditions: [],
    folder: node.childFolder,
    sort: [{ field: 'id', descending: false }],
    page: 1,
  };
}

// “新建”有两条路，看关系写在谁的身上。按编号取的那一头（上游、相关自己这一头）关系写在这个节点上，走引用字段
// 下拉框底部那条路；按条件取的那一头（下游、相关的对面那一头）关系写在列出来的那一侧，开一篇引用这个节点的草稿，
// 保存才建。两头都读了的相关归自己这一头。子项的草稿放进和节点同名的文件夹；文件夹里的上级没有可写回的字段，
// 两条路都不开。
export function draftTargetOf(
  group: TraceGroup,
  defs: GroupDefs,
  node: TraceNode,
  collections: LibraryShape[],
): CreateTarget | null {
  if (defs.target === null) return null;
  if (group.kind === 'children') {
    if (node.childFolder === '') return null;
    return { type: defs.target, collection: node.collection, folder: node.childFolder, initial: {}, mkdir: true };
  }
  if (group.kind !== 'field' || group.ids !== null || defs.field === null) return null;
  // 建在哪个集合沿用引用字段下拉框底部那条路的规则：节点所在的集合属于列出来的类型时建在它里面、同一个子文件夹；
  // 否则那个类型只有一个集合时建在它的根目录，有好几个又分不清该建在哪个时不给。
  const names = collectionsOfType(collections, defs.target.name);
  const same = names.includes(node.collection);
  if (!same && names.length !== 1) return null;
  return {
    type: defs.target,
    collection: same ? node.collection : names[0],
    folder: same ? node.folder : '',
    initial: { [defs.field.name]: defs.field.type === 'refs' ? [node.id] : node.id },
  };
}

// 上游和相关自己这一头的“新建…”：引用字段下拉框底部那条路。建好之后由调用方把新编号写回这个节点的字段并保存，
// 所以只给正在打开的那一篇用。目标类型不存在、没有集合，或者表单里没有要问的字段时不给。
export function quickTargetOf(
  group: TraceGroup,
  defs: GroupDefs,
  node: TraceNode,
  types: TypeDef[],
  collections: LibraryShape[],
  lang: string,
): QuickTarget | null {
  if (group.kind !== 'field' || group.ids === null || defs.field === null || defs.holder === null) return null;
  return quickCreateTarget(
    defs.field,
    { collection: node.collection, folder: node.folder, type: defs.holder },
    types,
    collections,
    lang,
  );
}

// “在表格中查看”按哪一头带条件：按编号取的组是 ids，按条件取的组是 query。两头都读的相关放不进一张表
// （地址栏里的条件只有“并且”）：哪一头有文档就按哪一头带，两头都有就不给。没有可带的是 null。
export type TableSide = 'ids' | 'query';
export function tableSideOf(group: TraceGroup): TableSide | null {
  // 正文链接的地址不是编号，进不了按编号或字段筛选的表格。
  if (group.kind === 'links') return null;
  if (group.ids === null) return 'query';
  if (group.inbound.length === 0) return 'ids';
  // 引用指向的编号找不到不算有文档。
  const own = group.ids.length - group.missing.length;
  const theirs = group.total - own;
  if (own > 0 && theirs === 0) return 'ids';
  return own === 0 && theirs > 0 ? 'query' : null;
}

// “在表格中查看”可以落到哪些集合，按带条件的那一头算。调用方挑第一个有表格视图的。
export function tableCollectionsOf(group: TraceGroup, side: TableSide = group.ids !== null ? 'ids' : 'query'): string[] {
  if (group.kind === 'links') return [];
  return side === 'ids' ? group.collections : group.inbound.map((entry) => entry.collection);
}

// 地址栏里“在表格中查看”最多带上这么多编号：地址有长度上限。
const tableIdLimit = 300;

// “在表格中查看”带的列表状态：这一组的文档在它的集合里看。按编号取的组带 in.id；子项只看那个文件夹；按条件取的
// 单个引用带 in.<字段>。引用列表的条件是 has.<字段>，地址栏的列表状态里没有这种写法，给不出；相关两头都读的
// 组有好几个入向项，同样给不出。
export function groupListState(
  group: TraceGroup,
  node: TraceNode,
  types: TypeDef[],
  collection: string,
  side: TableSide = group.ids !== null ? 'ids' : 'query',
): ListState | null {
  if (group.kind === 'links') return null;
  const rest = (): Omit<ListState, 'collection' | 'conditions'> => ({ q: '', tags: [], folder: undefined, sort: [], page: 1 });
  const condition = (field: string, values: string[]) => ({ field, values, unset: false, other: false, from: '', to: '' });
  if (group.kind === 'children') return childrenListState(node);
  if (side === 'ids') {
    return { collection, ...rest(), conditions: [condition('id', group.ids?.slice(0, tableIdLimit) ?? [])] };
  }
  // 入向的各项说的是同一条关系时（追溯视图里一个关系一组，同一个类型有好几个集合时入向就有好几项），落在
  // 调用方要的那个集合上；说的是好几条关系（两头都读的相关并了好几个字段）就带不出条件。
  const first = group.inbound[0];
  const sameRelation =
    first !== undefined && group.inbound.every((entry) => entry.type === first.type && entry.field === first.field);
  const single = sameRelation ? group.inbound.find((entry) => entry.collection === collection) : undefined;
  if (single === undefined || single.field === '') return null;
  const field = types.find((item) => item.name === single.type)?.fields.find((item) => item.name === single.field);
  if (field?.type !== 'ref') return null;
  return { collection, ...rest(), conditions: [condition(single.field, [node.id])] };
}

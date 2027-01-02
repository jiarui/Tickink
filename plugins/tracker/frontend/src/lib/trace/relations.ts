// 追溯面板上对一组能做的事：组头怎么称呼、“新建”建到哪儿、“在表格中查看”带什么条件。
// 组的构成由引擎算好送来，这里不重复那套规则。纯逻辑，不认识 Svelte 和消息表。
import type { Collection, FieldDef, TraceGroup, TypeDef } from '../api/types';
import { quickCreateTarget, type QuickTarget } from '../refs/quickCreate';
import { collectionsOfType } from '../refs/titles';
import { semanticTargetsOf } from '../semantics/filters';
import type { CreateTarget } from '../state/draft';
import { withExpansion, type ListState, type SemanticCondition } from '../state/listState';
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

const emptyList = (): ListState => ({ q: '', tags: [], conditions: [], semantic: [], relative: [], folder: undefined, sort: [], page: 1 });

// 交接落在哪里：目标只可能在一个集合里就带上那个集合（进它配置好的视图），否则不带，落首页的全库表格。
// 这一条对追溯组、徽章旁的清单、矩阵顶上的清单和条件冲着别的集合去时的去处都一样。
function scopeOf(names: readonly string[]): Pick<ListState, 'collection'> {
  const unique = [...new Set(names)];
  return { collection: unique.length === 1 ? unique[0] : undefined };
}

// 一条语义条件的清单：由 lib/semantics 在本轮的结论上算出编号集再查，不发给引擎当查询参数。入口是矩阵顶上的
// 清单、追溯里的徽章和筛选条的分组。落在哪些类型上由类型声明推，再换成集合。
export function semanticListState(condition: SemanticCondition, types: TypeDef[], collections: Pick<Collection, 'name' | 'type'>[]): ListState {
  const names = semanticTargetsOf(condition.kind, condition.target, types).flatMap((name) => collectionsOfType(collections, name));
  return { ...emptyList(), ...scopeOf(names), semantic: [condition] };
}

// 子项那一页：同一个集合里、放在这篇同名文件夹里的文档，按编号排。只含这一层。
export function childrenListState(node: Pick<TraceNode, 'childFolder' | 'collection'>): ListState {
  return {
    ...emptyList(),
    collection: node.collection,
    folder: node.childFolder,
    sort: [{ field: 'id', descending: false }],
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

// “在表格中查看”带的列表状态：这一组的文档就是一条关系上的展开当筛选，精确、不限篇数。
// - 上游和相关自己这一头：这篇沿关系指向的（points）；下游和相关的对面那一头：沿关系指向这篇的（pointing）；
//   同一个关系两头都有文档时两头都要。
// - 上级是这篇沿 @children 指向的，正文链接是 @links 上的两头（正文链接不限类型，落全库的表格）；
//   子项本来就在这篇的集合里，照旧按文件夹看。
// - 相关的两头是两条不同的关系（并了别的字段）而且两头都有文档时，一条展开只能带出一头，不给。
// 落在哪个集合看这一组有文档的几头只可能在几个集合里：一个就带上它（进它配置的视图），否则全库。
export function groupListState(group: TraceGroup, node: TraceNode): ListState | null {
  if (group.kind === 'children') return childrenListState(node);
  if (group.kind === 'parent') {
    return withExpansion({ ...emptyList(), ...scopeOf(group.collections) }, `${node.type}.@children`, { forward: [node.id] });
  }
  if (group.kind === 'links') {
    return group.side === 'downstream'
      ? withExpansion(emptyList(), '@links', { reverse: [node.id] })
      : withExpansion(emptyList(), '@links', { forward: [node.id] });
  }
  // 两头各有没有文档：只有两头都读了的组才要分（相关的、对称的关系）。自己这一头看编号里找得到的，对面那一头
  // 看总数减去它。引用指向的编号找不到不算有文档。
  const own = group.ids !== null ? group.ids.length - group.missing.length : 0;
  const twoSided = group.ids !== null && group.inbound.length > 0;
  const forward = group.ids !== null && (!twoSided || own > 0);
  const reverse = group.inbound.length > 0 && (!twoSided || group.total - own > 0);
  const first = group.inbound[0];
  if (group.inbound.length > 0 && (first === undefined || !group.inbound.every((entry) => entry.type === first.type && entry.field === first.field))) return null;
  if (forward && reverse && first !== undefined && (first.type !== group.holderType || first.field !== group.field)) return null;
  const names = [...(forward ? group.collections : []), ...(reverse ? group.inbound.map((entry) => entry.collection) : [])];
  return withExpansion({ ...emptyList(), ...scopeOf(names) }, `${group.holderType}.${group.field}`, {
    forward: forward ? [node.id] : [],
    reverse: reverse ? [node.id] : [],
  });
}

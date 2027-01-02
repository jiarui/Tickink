// 范围跨几个类型时，列表页上和类型有关的几样怎么推：哪些类型还有文档可能命中、一个字段在这些类型里是不是同一种字段、
// 推出来的表格视图有哪些列、关系上的展开和语义条件把范围隐含在哪些类型上。口径和引擎一致（条件把范围收窄到声明了
// 它的类型；排序列要在每个还有文档可能命中的类型里同一种字段、枚举同取值表），这里只管显示：列、筛选行、能不能排。
// 纯逻辑，不认识 Svelte、DOM 和接口。

import type { Collection, TypeDef } from '../api/types';
import type { Semantics } from '../semantics/evaluate';
import type { ListState } from '../state/listState';
import type { TableView, ViewConfig } from '../views/config';
import { relationParts, targetsOf } from '../refs/targets';

// 推出来的表格视图的 id。配置里的视图 id 只认小写字母、数字、下划线和连字符，不会和它撞；真有配置用了这个名字，
// 就不追加推出来的那一个，退回只有配置视图。
export const derivedTableId = 'table';

// 条件写在这三个上的不收窄范围：每个类型都有。
const systemFields = ['id', 'folder', 'tags'];

// 范围里的类型：一个集合就是它那一个类型；全库是有集合的类型，按集合名的顺序，和引擎走范围的顺序一致。
export function scopeTypes(state: ListState, collections: Pick<Collection, 'name' | 'type'>[], types: TypeDef[]): TypeDef[] {
  if (state.collection !== undefined) {
    const collection = collections.find((item) => item.name === state.collection);
    const type = types.find((item) => item.name === collection?.type);
    return type === undefined ? [] : [type];
  }
  const out: TypeDef[] = [];
  for (const collection of [...collections].sort((a, b) => (a.name < b.name ? -1 : a.name > b.name ? 1 : 0))) {
    const type = types.find((item) => item.name === collection.type);
    if (type !== undefined && !out.includes(type)) out.push(type);
  }
  return out;
}

// 关系上的展开和语义条件把范围隐含在哪些类型上：调用方比引擎多知道的那一点，拼查询时写进 scope。
// 展开的正向出来的是被指向的那一侧（字段写了 of 就是它们，没写是持有方自己），反向是持有方；@children 两头都是这个
// 类型的文档；正文链接不限类型，隐含不了什么。语义条件落在哪些类型上由 lib/semantics 给，结论还没到时什么都不隐含。
export function impliedTypes(state: ListState, types: TypeDef[], semantics: Semantics | null): string[] {
  const out: string[] = [];
  const add = (name: string): void => {
    if (!out.includes(name)) out.push(name);
  };
  const expansion = state.expansion;
  if (expansion !== undefined) {
    const parts = relationParts(expansion.relation);
    const holder = parts === undefined ? undefined : types.find((item) => item.name === parts.holder);
    if (parts !== undefined && holder !== undefined) {
      if (parts.field === '@children') {
        add(holder.name);
      } else if (parts.field !== '@links') {
        const field = holder.fields.find((item) => item.name === parts.field);
        if (field !== undefined) {
          if (expansion.forward.length > 0) for (const name of targetsOf(field, holder.name)) add(name);
          if (expansion.reverse.length > 0) add(holder.name);
        }
      }
    }
  }
  if (semantics !== null) {
    for (const item of state.semantic) {
      for (const name of semantics.filterTargets(item.kind, item.target)) add(name);
    }
  }
  return out;
}

// 还有文档可能命中的类型：范围的类型，去掉展开和语义条件隐含不到的，再去掉缺了任一条件字段的。显示上的列、筛选行、
// 能不能排都看它；拼查询时引擎自己也做同样的收窄，这里错了只影响显示。
export function effectiveTypes(
  state: ListState,
  collections: Pick<Collection, 'name' | 'type'>[],
  types: TypeDef[],
  semantics: Semantics | null,
): TypeDef[] {
  let out = scopeTypes(state, collections, types);
  const implied = impliedTypes(state, types, semantics);
  if (implied.length > 0) out = out.filter((type) => implied.includes(type.name));
  for (const condition of state.conditions) {
    if (systemFields.includes(condition.field)) continue;
    out = out.filter((type) => type.fields.some((field) => field.name === condition.field));
  }
  return out;
}

export type FieldAgreement =
  | 'absent' // 没有类型声明它
  | 'partial' // 有的类型没有：稀疏的列，只在有些行有值
  | 'conflict' // 同名不同种字段：值对不上，不显示
  | 'display' // 同一种字段，枚举的取值表不同：能显示，没有共同的顺序
  | 'ordered'; // 处处一样：能显示、能排序、能当聚合的维度

const sameTable = (a: readonly string[], b: readonly string[]): boolean => a.length === b.length && a.every((value, at) => value === b[at]);

// 一个字段在范围里的每个类型里是不是同一种字段，口径同引擎：同名、同 FieldType，枚举还要取值表一样。
export function fieldAgreement(name: string, types: readonly TypeDef[]): FieldAgreement {
  const fields = types.map((type) => type.fields.find((field) => field.name === name)).filter((field) => field !== undefined);
  if (fields.length === 0) return 'absent';
  if (fields.length < types.length) return 'partial';
  const kind = fields[0].type;
  if (fields.some((field) => field.type !== kind)) return 'conflict';
  if (kind === 'enum' && fields.some((field) => !sameTable(field.values ?? [], fields[0].values ?? []))) return 'display';
  return 'ordered';
}

// 推出来的表格视图的列：编号、类型（范围跨多个类型时才有）、标题，然后是稠密字段——每个类型都有的同一种字段，按
// 首次出现的声明顺序。稀疏的字段随范围收窄自己长出来；同名不同种的不列；取值表不同的枚举照常显示，只是不能排。
export function derivedColumns(types: readonly TypeDef[]): string[] {
  const out: string[] = ['id'];
  if (types.length > 1) out.push('type');
  out.push('title');
  const seen = new Set<string>(['id', 'title']);
  for (const type of types) {
    for (const field of type.fields) {
      if (seen.has(field.name)) continue;
      seen.add(field.name);
      const agreement = fieldAgreement(field.name, types);
      if (agreement === 'display' || agreement === 'ordered') out.push(field.name);
    }
  }
  return out;
}

export function derivedTableView(types: readonly TypeDef[], name: string): TableView {
  return { type: 'table', id: derivedTableId, name, columns: derivedColumns(types), sort: [] };
}

// 一个范围的可用视图：表格对任何范围都在。配置里一个可用视图都没有，推出来的表格就是唯一的视图；有配置视图却没有
// 表格视图，追加一个推出来的，id 被占就不追加。
export function withDerivedTable(views: ViewConfig[], type: TypeDef | null, name: string): ViewConfig[] {
  if (views.length === 0) return [derivedTableView(type === null ? [] : [type], name)];
  if (views.some((view) => view.type === 'table') || views.some((view) => view.id === derivedTableId)) return views;
  return [...views, derivedTableView(type === null ? [] : [type], name)];
}

// 一列能不能排，口径同引擎：编号和文件夹恒能排；标签和类型不能；别的字段要在每个还有文档可能命中的类型里同一种字段、
// 枚举同取值表，引用列表和字符串列表不能排。
export function isSortableAcross(name: string, types: readonly TypeDef[]): boolean {
  if (name === 'id' || name === 'folder') return true;
  if (name === 'tags' || name === 'type') return false;
  const field = types[0]?.fields.find((item) => item.name === name);
  if (field === undefined || field.type === 'refs' || field.type === 'strings') return false;
  return fieldAgreement(name, types) === 'ordered';
}

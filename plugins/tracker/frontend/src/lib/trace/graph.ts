// 矩阵视图的关系索引。整条关系（GET /api/trace）一条关系一个请求，这里把一份响应排成查得动的表。
// 纯逻辑，不认识 Svelte 和消息表。
import type { FieldDef, FieldFacet, RelationTrace, TraceCycle, TraceKind, TypeDef } from '../api/types';
import { targetsOf } from '../refs/targets';

export interface RelationDef {
  // 请求里 relation 的写法：“类型.字段”。
  key: string;
  holder: string;
  field: string;
  // 指向哪些类型：写了 of 是它们，没写是字段所在的类型。
  targets: string[];
  list: boolean;
  trace?: TraceKind;
}

// 一次取这条关系要带的参数：by 是持有方类型显式声明的生命周期字段（有才带），cycles 只对 depends 的关系有用。
export interface RelationRequest {
  by?: string;
  cycles?: boolean;
}

function isRef(field: FieldDef): boolean {
  return field.type === 'ref' || field.type === 'refs';
}

function defOf(holder: TypeDef, field: FieldDef): RelationDef {
  const def: RelationDef = {
    key: `${holder.name}.${field.name}`,
    holder: holder.name,
    field: field.name,
    targets: targetsOf(field, holder.name),
    list: field.type === 'refs',
  };
    if (field.trace !== undefined) def.trace = field.trace;
    return def;
}

export function requestOf(def: RelationDef, types: TypeDef[]): RelationRequest {
  const state = types.find((item) => item.name === def.holder)?.fields.find((field) => field.role === 'lifecycle');
  const request: RelationRequest = {};
  if (state !== undefined) request.by = state.name;
  if (def.trace === 'depends') request.cycles = true;
  return request;
}

export interface RelationIndex {
  // 被指向的文档 → 持有方的编号，按编号排。
  byTarget: ReadonlyMap<string, readonly string[]>;
  // 持有方 → 它指向的文档。按被指向的编号排：响应里没有字段里的顺序。
  byHolder: ReadonlyMap<string, readonly string[]>;
  // 持有方 → 它指向的、找不到的编号。
  missing: ReadonlyMap<string, readonly string[]>;
  // 被指向的文档 → 持有方的分布。带了 by 才有。
  distributions: ReadonlyMap<string, FieldFacet>;
  // 只在 depends 的关系、带了 cycles 时有。
  cycles: readonly TraceCycle[];
  // 字段没设置的持有方，和被指向的类型里没有任何文档指向的。文件夹里的层级两样都是空的。
  unset: readonly string[];
  uncovered: readonly string[];
  // 覆盖判断是否有效（有效 derive 且 evidence 声明没写错）；旧引擎不带当作有效。
  uncoveredValid: boolean;
  // 关系带 evidence 约束时，合格的持有方编号；没有约束或者判断无效时是 null。
  qualified: ReadonlySet<string> | null;
  // 关系写在带 condition 字段的类型上时才有：持有方里条件不满足的编号，按编号排。响应里没有就没有（旧引擎）。
  unmet?: readonly string[];
}

function push(into: Map<string, string[]>, key: string, value: string): void {
  const list = into.get(key);
  if (list === undefined) into.set(key, [value]);
  else list.push(value);
}

export function indexRelation(relation: RelationTrace): RelationIndex {
  const byTarget = new Map<string, readonly string[]>();
  const byHolder = new Map<string, string[]>();
  const missing = new Map<string, string[]>();
  const distributions = new Map<string, FieldFacet>();
  const qualified = new Set<string>();
  let hasQualified = false;
  for (const group of relation.groups) {
    byTarget.set(group.id, group.holders);
    if (group.distribution !== undefined) distributions.set(group.id, group.distribution);
    for (const holder of group.holders) push(byHolder, holder, group.id);
    if (group.qualified !== undefined) {
      hasQualified = true;
      for (const holder of group.qualified) qualified.add(holder);
    }
  }
  for (const entry of relation.missing) push(missing, entry.id, entry.ref);
  const uncoveredValid = relation.uncoveredValid !== false;
  const index: RelationIndex = {
    byTarget,
    byHolder,
    missing,
    distributions,
    cycles: relation.cycles,
    unset: relation.unset,
    uncovered: relation.uncovered,
    uncoveredValid,
    qualified: uncoveredValid && hasQualified ? qualified : null,
  };
  if (relation.unmet !== undefined) index.unmet = relation.unmet;
  return index;
}

// “类型.字段”写的那条关系。类型或字段读不到、字段不是引用字段时是 undefined。
export function relationNamed(key: string, types: TypeDef[]): RelationDef | undefined {
  const dot = key.indexOf('.');
  if (dot <= 0 || dot === key.length - 1) return undefined;
  const holder = types.find((item) => item.name === key.slice(0, dot));
  const field = holder?.fields.find((item) => item.name === key.slice(dot + 1));
  return holder !== undefined && field !== undefined && isRef(field) ? defOf(holder, field) : undefined;
}

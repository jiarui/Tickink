// 追溯视图的关系索引。整条关系（GET /api/trace）一条关系一个请求，这里把一份响应排成查得动的表，
// 并从类型声明里列出连着某个类型的每条关系。纯逻辑，不认识 Svelte 和消息表。
import type { FieldDef, FieldFacet, RelationTrace, TraceCycle, TraceKind, TypeDef } from '../api/types';

// 文件夹里的层级在整条关系的接口里也是一条关系：子项放在和上级同名的文件夹里。它不落在字段上，
// 请求里关系的那一半写这个记号。
export const childrenField = '@children';

export interface RelationDef {
  // 请求里 relation 的写法：“类型.字段”。
  key: string;
  holder: string;
  field: string;
  // 指向哪个类型：写了 of 是它，没写是字段所在的类型。
  target: string;
  list: boolean;
  trace?: TraceKind;
}

// 一次取这条关系要带的参数：by 是持有方类型里第一个枚举字段（有才带），cycles 只对 depends 的关系有用。
export interface RelationRequest {
  by?: string;
  cycles?: boolean;
}

function isRef(field: FieldDef): boolean {
  return field.type === 'ref' || field.type === 'refs';
}

// 引用字段指向哪个类型：写了 of 是它，没写的是字段所在的类型。
function targetOf(holder: TypeDef, field: FieldDef): string {
  return field.of ?? holder.name;
}

function defOf(holder: TypeDef, field: FieldDef): RelationDef {
  const def: RelationDef = {
    key: `${holder.name}.${field.name}`,
    holder: holder.name,
    field: field.name,
    target: targetOf(holder, field),
    list: field.type === 'refs',
  };
  if (field.trace !== undefined) def.trace = field.trace;
  return def;
}

// 连着这个类型的每条关系：它自己的每个引用字段一条，别的类型（含它自己）上指向它的每个引用字段一条，
// 再加上文件夹里的层级。同一条只列一次；自己的字段排最前，后面按类型、字段的顺序。
export function relationsOf(typeName: string, types: TypeDef[]): RelationDef[] {
  const type = types.find((item) => item.name === typeName);
  if (type === undefined) return [];
  const out: RelationDef[] = [];
  const add = (def: RelationDef): void => {
    if (out.some((item) => item.key === def.key)) return;
    out.push(def);
  };
  for (const field of type.fields) {
    if (isRef(field)) add(defOf(type, field));
  }
  for (const holder of types) {
    for (const field of holder.fields) {
      if (isRef(field) && targetOf(holder, field) === typeName) add(defOf(holder, field));
    }
  }
  add({ key: `${typeName}.${childrenField}`, holder: typeName, field: childrenField, target: typeName, list: true });
  return out;
}

export function requestOf(def: RelationDef, types: TypeDef[]): RelationRequest {
  const state = types.find((item) => item.name === def.holder)?.fields.find((field) => field.type === 'enum');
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
  for (const group of relation.groups) {
    byTarget.set(group.id, group.holders);
    if (group.distribution !== undefined) distributions.set(group.id, group.distribution);
    for (const holder of group.holders) push(byHolder, holder, group.id);
  }
  for (const entry of relation.missing) push(missing, entry.id, entry.ref);
  return {
    byTarget,
    byHolder,
    missing,
    distributions,
    cycles: relation.cycles,
    unset: relation.unset,
    uncovered: relation.uncovered,
  };
}

// “类型.字段”写的那条关系。类型或字段读不到、字段不是引用字段时是 undefined。
export function relationNamed(key: string, types: TypeDef[]): RelationDef | undefined {
  const dot = key.indexOf('.');
  if (dot <= 0 || dot === key.length - 1) return undefined;
  const holder = types.find((item) => item.name === key.slice(0, dot));
  const field = holder?.fields.find((item) => item.name === key.slice(dot + 1));
  return holder !== undefined && field !== undefined && isRef(field) ? defOf(holder, field) : undefined;
}

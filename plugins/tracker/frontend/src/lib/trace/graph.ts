// 矩阵视图的关系索引。整条关系（GET /api/trace）一条关系一个请求，这里把一份响应排成查得动的表。
// 响应里只有原始的邻接和断链；未覆盖、无来源、不满足这些名单由 lib/semantics 按投影算，不在索引里。
// 纯逻辑，不认识 Svelte 和消息表。
import type { FieldDef, RelationTrace, TypeDef } from '../api/types';
import { type TraceKind, traceKindOf } from '../semantics/declare';
import { targetsOf } from '../refs/targets';

export interface RelationDef {
  // 请求里 relation 的写法：“类型.字段”。
  key: string;
  holder: string;
  field: string;
  // 指向哪些类型：写了 of 是它们，没写是字段所在的类型。
  targets: string[];
  list: boolean;
  // 两头互相看得见的相关字段（symmetric: true）：读的时候两头的文档都算。
  symmetric: boolean;
  trace?: TraceKind;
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
    symmetric: field.symmetric === true,
  };
  const trace = traceKindOf(holder, field);
  if (trace !== undefined) def.trace = trace;
  return def;
}

export interface RelationIndex {
  // 被指向的文档 → 持有方的编号，按编号排。
  byTarget: ReadonlyMap<string, readonly string[]>;
  // 持有方 → 它指向的文档。按被指向的编号排：响应里没有字段里的顺序。
  byHolder: ReadonlyMap<string, readonly string[]>;
  // 持有方 → 它指向的、找不到的编号。
  missing: ReadonlyMap<string, readonly string[]>;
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
  for (const group of relation.groups) {
    byTarget.set(group.id, group.holders);
    for (const holder of group.holders) push(byHolder, holder, group.id);
  }
  for (const entry of relation.missing) push(missing, entry.id, entry.ref);
  return { byTarget, byHolder, missing };
}

// “类型.字段”写的那条关系。类型或字段读不到、字段不是引用字段时是 undefined。
export function relationNamed(key: string, types: TypeDef[]): RelationDef | undefined {
  const dot = key.indexOf('.');
  if (dot <= 0 || dot === key.length - 1) return undefined;
  const holder = types.find((item) => item.name === key.slice(0, dot));
  const field = holder?.fields.find((item) => item.name === key.slice(dot + 1));
  return holder !== undefined && field !== undefined && isRef(field) ? defOf(holder, field) : undefined;
}

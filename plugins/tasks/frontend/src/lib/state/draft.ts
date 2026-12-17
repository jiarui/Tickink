// 草稿：点“新建”先打开一篇不落盘的文档，点“保存”才分配编号、建文件。纯逻辑，不认识 Svelte 和消息表。
import type { Doc, FieldDef, FieldValue, TypeDef } from '../api/types';
import { draftId } from '../router/route';

// 草稿刚打开时的样子，用来判断动过没有。
export interface DraftSnapshot {
  fields: Record<string, FieldValue>;
  tags: string[];
  body: string;
}

// 值算不算填了：空串、空列表和没有值都算没填。
export function isBlank(value: FieldValue | undefined): boolean {
  return value === undefined || value === null || value === '' || (Array.isArray(value) && value.length === 0);
}

// 草稿一打开时的字段：类型的默认值，加上带进来的初值（看板某一列的取值、“被引用”里带来的那个引用）。
// 必填字段不填占位值：草稿里它是空的，缺了由保存时的校验拦住。
export function draftFields(type: TypeDef | null, initial: Record<string, FieldValue>): Record<string, FieldValue> {
  const out: Record<string, FieldValue> = {};
  for (const field of type?.fields ?? []) {
    if (field.managed === undefined && field.default !== undefined) out[field.name] = field.default as FieldValue;
  }
  return { ...out, ...initial };
}

// 撑起弹窗布局的一篇虚拟文档：除了没有文件，别的和真文档一样，属性面板照常按它工作。
export function draftDoc(
  collection: string,
  typeName: string,
  folder: string,
  fields: Record<string, FieldValue>,
): Doc {
  return {
    id: draftId,
    rev: '',
    collection,
    folder,
    path: '',
    type: typeName,
    title: '',
    tags: [],
    fields,
    editable: true,
    configError: false,
    hasErrors: false,
    issues: [],
    body: '',
    raw: null,
  };
}

function sameValue(a: unknown, b: unknown): boolean {
  if (Array.isArray(a) || Array.isArray(b)) {
    return Array.isArray(a) && Array.isArray(b) && a.length === b.length && a.every((item, at) => sameValue(item, b[at]));
  }
  return a === b;
}

// 草稿动过没有：和刚打开时逐项比，不看键的顺序。
export function draftChanged(start: DraftSnapshot, fields: Record<string, FieldValue>, tags: string[], body: string): boolean {
  if (body !== start.body) return true;
  if (tags.length !== start.tags.length || tags.some((tag, at) => tag !== start.tags[at])) return true;
  const names = Object.keys(fields);
  const before = Object.keys(start.fields);
  return names.length !== before.length || names.some((name) => !(name in start.fields) || !sameValue(fields[name], start.fields[name]));
}

// 保存时发出去的字段：填了的才发。清空的字段不发，引擎按没有这个键处理。
export function draftValues(fields: Record<string, FieldValue>): Record<string, FieldValue> {
  const out: Record<string, FieldValue> = {};
  for (const [name, value] of Object.entries(fields)) {
    if (!isBlank(value)) out[name] = value;
  }
  return out;
}

// 保存之前先在前端查一遍必填字段。缺了就不发请求：给一篇文档新建子项时要先建文件夹，
// 请求发出去被引擎拒绝，就会留下一层空文件夹。引擎还会再校验一次，它才是准的。
export function missingRequired(type: TypeDef | null, fields: Record<string, FieldValue>): FieldDef[] {
  return (type?.fields ?? []).filter((field) => field.required && field.managed === undefined && isBlank(fields[field.name]));
}

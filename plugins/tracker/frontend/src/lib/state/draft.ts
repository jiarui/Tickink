// 草稿：点“新建”先打开一篇不落盘的文档，点“保存”才分配编号、建文件。纯逻辑，不认识 Svelte 和消息表。
import type { Doc, FieldDef, FieldValue, TypeDef } from '../api/types';
import type { ListState } from './listState';

// 草稿刚打开时的样子，用来判断动过没有。
export interface DraftSnapshot {
  fields: Record<string, FieldValue>;
  tags: string[];
  body: string;
}

// 追溯面板里的“新建”要开的那篇草稿：哪个类型、建到哪个集合和文件夹、一打开带着的引用。
// 它由发起的地方交给集合页（draftRequest.ts 的 requestDraft），弹窗自己不认识面板。
export interface CreateTarget {
  type: TypeDef;
  collection: string;
  folder: string;
  // 草稿一打开就带着的字段值。
  initial: Record<string, FieldValue>;
  // 文件夹还不存在、保存时才建：子项的“新建”用，它的文件夹以那一篇文档的编号命名。
  mkdir?: boolean;
}

// 值算不算填了：空串、空列表和没有值都算没填。
export function isBlank(value: FieldValue | undefined): boolean {
  return value === undefined || value === null || value === '' || (Array.isArray(value) && value.length === 0);
}

// 草稿一打开时的字段：类型的默认值，加上带进来的初值（看板某一列的取值、追溯面板里带来的那个引用）。
// 必填字段不填占位值：草稿里它是空的，缺了由保存时的校验拦住。
export function draftFields(type: TypeDef | null, initial: Record<string, FieldValue>): Record<string, FieldValue> {
  const out: Record<string, FieldValue> = {};
  for (const field of type?.fields ?? []) {
    if (field.managed === undefined && field.default !== undefined) out[field.name] = field.default as FieldValue;
  }
  return { ...out, ...initial };
}

// 列表上正好按一个引用值筛着时，新建的草稿带着它：从项目的“在表格中查看”进了任务列表再点“新建”，
// 建出来的任务还在这个项目里。只认类型的引用字段上恰好一个取值的条件：多选、“未设置”和区间都分不清
// 该带哪一个，不带。按判断的语义条件也不看：它的目标写成“类型.字段”，不是本集合的列，更不是初值。
export function initialFromSingleRefFilters(type: TypeDef | null, state: ListState): Record<string, FieldValue> {
  const out: Record<string, FieldValue> = {};
  for (const condition of state.conditions) {
    const field = type?.fields.find((item) => item.name === condition.field);
    if (field === undefined || field.type !== 'ref') continue;
    if (condition.values.length !== 1 || condition.unset || condition.other || condition.from !== '' || condition.to !== '') {
      continue;
    }
    const value = condition.values[0];
    if (value.trim() !== '') out[condition.field] = value;
  }
  return out;
}

// 集合页上的新建带着的字段：筛选值，加上发起的地方显式给的（看板某一列的取值、树里“新建子项”带过来的
// 上下文引用）。显式的更具体，同名时盖过筛选值。
export function initialForCreate(
  type: TypeDef | null,
  state: ListState,
  explicit: Record<string, FieldValue>,
): Record<string, FieldValue> {
  return { ...initialFromSingleRefFilters(type, state), ...explicit };
}

// 撑起弹窗布局的一篇虚拟文档：除了没有文件，别的和真文档一样，属性面板照常按它工作。
export function draftDoc(
  collection: string,
  typeName: string,
  folder: string,
  fields: Record<string, FieldValue>,
): Doc {
  return {
    id: '',
    number: '',
    canHaveChildren: false,
    childFolder: '',
    parentNumber: '',
    rev: '',
    collection,
    folder,
    path: '',
    type: typeName,
    title: '',
    tags: [],
    fields,
    editability: 'editable',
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

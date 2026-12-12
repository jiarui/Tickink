import type { TypeDef } from '../api/types';
import { localized } from '../i18n/localized';

export interface ViewSort {
  field: string;
  descending: boolean;
}

interface ViewBase {
  id: string;
  name: string;
  sort: ViewSort[];
}

export interface TableView extends ViewBase {
  type: 'table';
  columns: string[];
}

export interface KanbanView extends ViewBase {
  type: 'kanban';
  groupBy: string;
  // 已完成补全：order 里没写到的取值按取值表顺序接在后面，未设置列若不写 null 就排在最后。
  order: (string | null)[];
  show: string[];
}

export type ViewConfig = TableView | KanbanView;

export interface ViewIssue {
  code: string;
  params: Record<string, string>;
}

export interface ParsedViews {
  views: ViewConfig[];
  issues: ViewIssue[];
}

const idPattern = /^[a-z0-9_-]+$/;
const systemColumns = ['id', 'folder', 'tags', 'created', 'updated'];

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

export function isKnownColumn(name: string, type: TypeDef | null): boolean {
  if (systemColumns.includes(name)) return true;
  return type !== null && type.fields.some((field) => field.name === name);
}

export function isSortableColumn(name: string, type: TypeDef | null): boolean {
  if (name === 'tags') return false;
  if (systemColumns.includes(name)) return true;
  const field = type?.fields.find((item) => item.name === name);
  return field !== undefined && field.type !== 'refs';
}

function parseSort(raw: unknown): ViewSort[] | null {
  const items = Array.isArray(raw) ? raw : [raw];
  const keys: ViewSort[] = [];
  for (const item of items) {
    if (!isRecord(item) || typeof item.by !== 'string') return null;
    if (item.dir !== undefined && item.dir !== 'asc' && item.dir !== 'desc') return null;
    keys.push({ field: item.by, descending: item.dir === 'desc' });
  }
  return keys;
}

interface ViewHead {
  id: string;
  name: string;
  sort: ViewSort[];
}

// 一块视图配置的公共部分。返回 null 表示已经记了错误，这个视图不能用。
function parseHead(
  item: Record<string, unknown>,
  position: string,
  views: ViewConfig[],
  issues: ViewIssue[],
  lang: string,
  type: TypeDef | null,
): ViewHead | null {
  if (typeof item.id !== 'string' || !idPattern.test(item.id)) {
    issues.push({ code: 'VIEW_ID_INVALID', params: { id: typeof item.id === 'string' ? item.id : position } });
    return null;
  }
  const id = item.id;
  if (views.some((view) => view.id === id)) {
    issues.push({ code: 'VIEW_ID_DUPLICATE', params: { id } });
    return null;
  }

  let name = id;
  if (item.name !== undefined) {
    const resolved = localized(item.name, lang);
    if (resolved === undefined) {
      issues.push({ code: 'VIEW_NAME_INVALID', params: { id } });
    } else {
      name = resolved;
    }
  }

  let sort: ViewSort[] = [];
  if (item.sort !== undefined) {
    const parsed = parseSort(item.sort);
    if (parsed === null || parsed.some((key) => !isSortableColumn(key.field, type))) {
      issues.push({ code: 'VIEW_SORT_INVALID', params: { id } });
    } else {
      sort = parsed;
    }
  }

  return { id, name, sort };
}

function parseTable(
  item: Record<string, unknown>,
  head: ViewHead,
  type: TypeDef | null,
  issues: ViewIssue[],
): TableView | null {
  if (!Array.isArray(item.columns) || item.columns.length === 0) {
    issues.push({ code: 'VIEW_COLUMNS_INVALID', params: { id: head.id } });
    return null;
  }
  const columns: string[] = [];
  for (const column of item.columns) {
    if (typeof column !== 'string' || !isKnownColumn(column, type)) {
      issues.push({ code: 'VIEW_COLUMN_UNKNOWN', params: { id: head.id, column: String(column) } });
      continue;
    }
    if (!columns.includes(column)) columns.push(column);
  }
  if (columns.length === 0) {
    issues.push({ code: 'VIEW_COLUMNS_INVALID', params: { id: head.id } });
    return null;
  }
  return { type: 'table', ...head, columns };
}

// order 可以是全部取值，也可以只写一部分：没写到的按取值表顺序补在后面。
// 未知取值和重复都会让这个视图不可用——分不清是本意还是笔误时，报出来比悄悄改顺序好。
function parseOrder(
  raw: unknown,
  head: ViewHead,
  field: { values: string[] },
  issues: ViewIssue[],
): (string | null)[] | null {
  const order: (string | null)[] = [];
  let ok = true;

  if (raw !== undefined) {
    if (!Array.isArray(raw)) {
      issues.push({ code: 'VIEW_ORDER_INVALID', params: { id: head.id } });
      return null;
    }
    for (const entry of raw) {
      if (entry === null) {
        if (order.includes(null)) {
          issues.push({ code: 'VIEW_ORDER_DUPLICATE', params: { id: head.id, value: 'null' } });
          ok = false;
          continue;
        }
        order.push(null);
        continue;
      }
      if (typeof entry !== 'string') {
        issues.push({ code: 'VIEW_ORDER_INVALID', params: { id: head.id } });
        return null;
      }
      if (!field.values.includes(entry)) {
        issues.push({ code: 'VIEW_ORDER_UNKNOWN', params: { id: head.id, value: entry } });
        ok = false;
        continue;
      }
      if (order.includes(entry)) {
        issues.push({ code: 'VIEW_ORDER_DUPLICATE', params: { id: head.id, value: entry } });
        ok = false;
        continue;
      }
      order.push(entry);
    }
  }

  for (const value of field.values) {
    if (!order.includes(value)) order.push(value);
  }
  if (!order.includes(null)) order.push(null);

  return ok ? order : null;
}

function parseKanban(
  item: Record<string, unknown>,
  head: ViewHead,
  type: TypeDef | null,
  issues: ViewIssue[],
): KanbanView | null {
  if (typeof item.groupBy !== 'string' || item.groupBy === '') {
    issues.push({ code: 'VIEW_GROUPBY_REQUIRED', params: { id: head.id } });
    return null;
  }
  const groupBy = item.groupBy;
  const field = type?.fields.find((candidate) => candidate.name === groupBy);
  if (field === undefined || field.type !== 'enum') {
    issues.push({ code: 'VIEW_GROUPBY_NOT_ENUM', params: { id: head.id, field: groupBy } });
    return null;
  }

  const order = parseOrder(item.order, head, { values: field.values ?? [] }, issues);
  if (order === null) return null;

  const show: string[] = [];
  if (item.show !== undefined) {
    if (!Array.isArray(item.show)) {
      issues.push({ code: 'VIEW_SHOW_INVALID', params: { id: head.id } });
    } else {
      for (const entry of item.show) {
        if (typeof entry !== 'string' || !isKnownColumn(entry, type)) {
          issues.push({ code: 'VIEW_SHOW_UNKNOWN', params: { id: head.id, field: String(entry) } });
          continue;
        }
        if (!show.includes(entry)) show.push(entry);
      }
    }
  }

  return { type: 'kanban', ...head, groupBy, order, show };
}

// 集合配置里的 views 归呈现管：库只保证它是合法 YAML（设计文档 6）。
export function parseViews(
  raw: unknown,
  type: TypeDef | null,
  implemented: ReadonlySet<string>,
  lang: string,
): ParsedViews {
  const issues: ViewIssue[] = [];
  const views: ViewConfig[] = [];

  if (!Array.isArray(raw) || raw.length === 0) {
    issues.push({ code: 'VIEW_LIST_INVALID', params: {} });
    return { views, issues };
  }

  for (const [index, item] of raw.entries()) {
    const position = String(index + 1);
    if (!isRecord(item) || typeof item.view !== 'string' || item.view === '') {
      issues.push({ code: 'VIEW_INVALID', params: { view: position } });
      continue;
    }
    const viewType = item.view;
    if (!implemented.has(viewType)) {
      issues.push({ code: 'VIEW_UNKNOWN_TYPE', params: { type: viewType } });
      continue;
    }

    const head = parseHead(item, position, views, issues, lang, type);
    if (head === null) continue;

    if (viewType === 'kanban') {
      const kanban = parseKanban(item, head, type, issues);
      if (kanban !== null) views.push(kanban);
    } else {
      const table = parseTable(item, head, type, issues);
      if (table !== null) views.push(table);
    }
  }

  return { views, issues };
}

// defaultView 不存在时回落到第一个视图（设计文档 6）。
export function pickView(views: ViewConfig[], defaultView: string, requested?: string): ViewConfig | undefined {
  return (
    views.find((view) => view.id === requested) ??
    views.find((view) => view.id === defaultView) ??
    views[0]
  );
}

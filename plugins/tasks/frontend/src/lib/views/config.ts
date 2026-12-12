import type { TypeDef } from '../api/types';
import { localized } from '../i18n/localized';

export interface ViewSort {
  field: string;
  descending: boolean;
}

export interface ViewConfig {
  id: string;
  type: string;
  name: string;
  columns: string[];
  sort: ViewSort[];
}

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
    if (typeof item.id !== 'string' || !idPattern.test(item.id)) {
      issues.push({ code: 'VIEW_ID_INVALID', params: { id: typeof item.id === 'string' ? item.id : position } });
      continue;
    }
    const id = item.id;
    if (views.some((view) => view.id === id)) {
      issues.push({ code: 'VIEW_ID_DUPLICATE', params: { id } });
      continue;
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

    if (!Array.isArray(item.columns) || item.columns.length === 0) {
      issues.push({ code: 'VIEW_COLUMNS_INVALID', params: { id } });
      continue;
    }
    const columns: string[] = [];
    for (const column of item.columns) {
      if (typeof column !== 'string' || !isKnownColumn(column, type)) {
        issues.push({ code: 'VIEW_COLUMN_UNKNOWN', params: { id, column: String(column) } });
        continue;
      }
      if (!columns.includes(column)) columns.push(column);
    }
    if (columns.length === 0) {
      issues.push({ code: 'VIEW_COLUMNS_INVALID', params: { id } });
      continue;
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

    views.push({ id, type: viewType, name, columns, sort });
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

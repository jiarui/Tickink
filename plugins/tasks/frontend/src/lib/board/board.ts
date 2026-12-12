import type { DocSummary, Facets, FieldDef, FieldValue, TypeDef } from '../api/types';
import { clone, type ListState } from '../state/listState';
import type { KanbanView } from '../views/config';

// 未设置列在内部分配一个不可能和取值撞车的键：取值是 YAML 标量，不会含 NUL。
export const unsetKey = '\u0000unset';

export const columnLimit = 50;

export function columnKey(value: string | null): string {
  return value === null ? unsetKey : value;
}

export function isUnsetKey(key: string): boolean {
  return key === unsetKey;
}

export interface ColumnSpec {
  key: string;
  value: string | null;
}

// 列的顺序在解析视图配置时已经补全过（config.ts 的 parseOrder）。
export function columnSpecs(view: KanbanView): ColumnSpec[] {
  return view.order.map((value) => ({ key: columnKey(value), value }));
}

export function columnTitle(view: KanbanView, value: string | null, type: TypeDef | null, unsetLabel: string): string {
  if (value === null) return unsetLabel;
  const field = type?.fields.find((item) => item.name === view.groupBy);
  return field?.labels?.[value] ?? value;
}

// 一列的查询状态：在基础筛选上再加一个条件。未设置列是“这个键没有值”，不是“等于空串”。
export function columnState(base: ListState, groupBy: string, value: string | null): ListState {
  const next = clone(base);
  next.conditions = next.conditions.filter((item) => item.field !== groupBy);
  next.conditions.push({
    field: groupBy,
    values: value === null ? [] : [value],
    unset: value === null,
    from: '',
    to: '',
  });
  next.page = 1;
  return next;
}

// 拖到某一列要写的字段。拖到当前所在的列返回 null：不发请求，也不产生一次 diff。
export function planMove(
  view: KanbanView,
  doc: DocSummary,
  target: string | null,
): Record<string, FieldValue> | null {
  const raw = doc.fields[view.groupBy];
  const current = raw === undefined || raw === null || raw === '' ? null : String(raw);
  if (current === target) return null;
  return { [view.groupBy]: target };
}

// 一次移动。from 是这张卡在服务端快照里的列，to 是它现在该在的列。
export interface MovedCard {
  from: string;
  to: string;
  doc: DocSummary;
}

export interface ColumnData {
  items: DocSummary[];
  total: number;
  loading: boolean;
  error: unknown;
}

export type Snapshot = Record<string, ColumnData>;

export interface ColumnView extends ColumnSpec {
  title: string;
  items: DocSummary[];
  total: number;
  more: boolean;
  loading: boolean;
  error: unknown;
}

const emptyColumn: ColumnData = { items: [], total: 0, loading: true, error: null };

// 快照加覆盖层：快照只被“服务端响应”和“重新读取”改写，移动中的卡片在这里搬。
// 失败时丢掉覆盖层就回到原样，不需要记住原位置再搬回去（docs/m4.md 5.3）。
export function boardColumns(
  view: KanbanView,
  type: TypeDef | null,
  snapshot: Snapshot,
  moved: Readonly<Record<string, MovedCard>>,
  unsetLabel: string,
  limit = columnLimit,
): ColumnView[] {
  const entries = Object.values(moved);

  return columnSpecs(view).map((spec) => {
    const base = snapshot[spec.key] ?? emptyColumn;
    const incoming = entries.filter((entry) => entry.to === spec.key);
    const outgoing = entries.filter((entry) => entry.from === spec.key && entry.to !== spec.key);

    const items = base.items.filter((doc) => moved[doc.id] === undefined || moved[doc.id].to === spec.key);
    for (const entry of incoming) {
      if (!items.some((doc) => doc.id === entry.doc.id)) items.push(entry.doc);
    }

    const total = base.total + incoming.length - outgoing.length;
    return {
      ...spec,
      title: columnTitle(view, spec.value, type, unsetLabel),
      items,
      total,
      more: total > limit,
      loading: base.loading,
      error: base.error,
    };
  });
}

// 数据还没到时，列头的数用聚合里的计数顶上。
export function facetCount(facets: Facets | null, field: string, value: string | null): number {
  const entry = facets?.fields.find((item) => item.field === field);
  if (entry === undefined) return 0;
  if (value === null) return entry.unset;
  return entry.values.find((item) => item.value === value)?.count ?? 0;
}

// 取值表之外的值：这些文档在看板上没有列，只在顶部提示里计数（docs/m4.md 4.5）。
export interface OutOfRange {
  count: number;
  values: string[];
}

export function outOfRange(facets: Facets | null, field: FieldDef | undefined): OutOfRange {
  const entry = facets?.fields.find((item) => item.field === field?.name);
  if (entry === undefined || field === undefined) return { count: 0, values: [] };
  const known = field.values ?? [];
  const values: string[] = [];
  let count = 0;
  for (const item of entry.values) {
    if (known.includes(item.value) || item.count === 0) continue;
    values.push(item.value);
    count += item.count;
  }
  return { count, values };
}

// 可拖判据：只读、结构或字段有错、路径型 id 都不能拖（设计文档 7.2、7.3）。
export function canDrag(doc: DocSummary): boolean {
  return doc.editable && !doc.hasErrors && !doc.configError && !doc.id.startsWith('~');
}

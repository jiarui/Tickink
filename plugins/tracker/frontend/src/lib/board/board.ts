import type { DocSummary, Facets, FieldDef, FieldValue, TypeDef } from '../api/types';
import type { TitleResolver } from '../format/fieldValue';
import { clone, type ListState } from '../state/listState';
import { boardTones, type BoardTone, type KanbanView, type LaneDisplay } from '../views/config';

// 兜底条目“其他”在内部分配一个不可能和取值撞车的键：取值是 YAML 标量，不会含 NUL。
export const otherKey = '\u0000other';

export const columnLimit = 50;

export function columnKey(value: string | null): string {
  return value === null ? otherKey : value;
}

export interface ColumnSpec {
  key: string;
  value: string | null;
}

// 条目的清单。枚举看板的顺序在解析视图配置时已经补全过（config.ts 的 parseOrder）：每个取值一个，加上兜底的 null。
// 引用看板的 order 只有点名的编号：点了名却不存在的编号不成条目（missingOrder 报给界面），没点名的在 extra 里
// （候选值，加上聚合里出现过的编号），按编号排在点名的之后、兜底的 null 之前。
export function columnSpecs(view: KanbanView, extra: readonly string[] = []): ColumnSpec[] {
  const specs: ColumnSpec[] = view.order.map((value) => ({ key: columnKey(value), value }));
  if (view.groupKind !== 'ref') return specs;
  const known = new Set(extra);
  const kept = specs.filter((spec) => spec.value === null || known.has(spec.value));
  const named = new Set(kept.map((spec) => spec.value));
  const rest = [...new Set(extra)].filter((value) => !named.has(value)).sort();
  const at = kept.findIndex((spec) => spec.value === null);
  const insert = at === -1 ? kept.length : at;
  return [...kept.slice(0, insert), ...rest.map((value) => ({ key: value, value })), ...kept.slice(insert)];
}

export function columnTitle(
  view: KanbanView,
  value: string | null,
  type: TypeDef | null,
  otherLabel: string,
  resolve?: TitleResolver,
): string {
  if (value === null) return view.other.label ?? otherLabel;
  const own = view.lanes[value]?.label;
  if (own !== undefined) return own;
  const field = type?.fields.find((item) => item.name === view.groupBy);
  // 引用看板的条目是被指向的文档：名字是它的标题，拿不到就显示编号。
  if (view.groupKind === 'ref') return resolve?.(value) ?? value;
  return field?.labels?.[value] ?? value;
}

// 列头的色调：视图配置的 colors 里写了就用它，没写的取值和兜底条目都是中性。
export function columnTone(view: KanbanView, value: string | null): BoardTone {
  if (value === null) return 'neutral';
  const tone = view.colors[value];
  return tone !== undefined && (boardTones as readonly string[]).includes(tone) ? tone : 'neutral';
}

// 一个条目的显示方式。没写时取值条目一直画；兜底条目是“其他”，平时应该是空的，有卡片才画。
export function laneDisplay(view: KanbanView, value: string | null): LaneDisplay {
  if (value === null) return view.other.display ?? 'auto';
  return view.lanes[value]?.display ?? 'show';
}

// 一栏的查询状态：在基础筛选上再加一个条件。取值条目是“等于这个值”；兜底条目用 other 条件
// （没有值，或者值不在取值表里），这样几个条目合起来正好把文档分完。
// 按引用字段分组时没有取值表，兜底只剩“没有值”：引擎的 other 只对枚举合法，这时改用 unset。
export function columnState(base: ListState, groupBy: string, value: string | null, unsetOnly = false): ListState {
  const next = clone(base);
  next.conditions = next.conditions.filter((item) => item.field !== groupBy);
  next.conditions.push({
    field: groupBy,
    values: value === null ? [] : [value],
    unset: value === null && unsetOnly,
    other: value === null && !unsetOnly,
    from: '',
    to: '',
  });
  next.page = 1;
  return next;
}

// 拖到某一栏要写的字段。拖到当前所在的栏返回 null：不发请求，也不产生一次 diff。
// 拖到“其他”是 null，等于删掉这个键。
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

// 一次移动。from 是这张卡在服务端快照里的栏，to 是它现在该在的栏。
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
  tone: BoardTone;
  display: LaneDisplay;
  items: DocSummary[];
  total: number;
  more: boolean;
  loading: boolean;
  error: unknown;
}

const emptyColumn: ColumnData = { items: [], total: 0, loading: true, error: null };

export interface ColumnContext {
  // 条目的清单。引用看板的清单跟着文档走，由 planLanes 算好传进来；不传时按配置里的 order。
  specs?: ColumnSpec[];
  // 引用看板的列头要拿被指向文档的标题。
  resolve?: TitleResolver;
}

// 快照加覆盖层：快照只被“服务端响应”和“重新读取”改写，移动中的卡片在这里搬。
// 失败时丢掉覆盖层就回到原样，不需要记住原位置再搬回去。
export function boardColumns(
  view: KanbanView,
  type: TypeDef | null,
  snapshot: Snapshot,
  moved: Readonly<Record<string, MovedCard>>,
  otherLabel: string,
  limit = columnLimit,
  context: ColumnContext = {},
): ColumnView[] {
  const entries = Object.values(moved);
  const specs = context.specs ?? columnSpecs(view);

  return specs.map((spec) => {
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
      title: columnTitle(view, spec.value, type, otherLabel, context.resolve),
      tone: columnTone(view, spec.value),
      display: laneDisplay(view, spec.value),
      items,
      total,
      more: total > limit,
      loading: base.loading,
      error: base.error,
    };
  });
}

export interface LanePlan {
  specs: ColumnSpec[];
  // 不用发查询的条目：聚合已经说了这一栏是空的。
  skip: ReadonlySet<string>;
  // 全部条目查或不查，压成一个字符串。看板拿它当取数的依赖：它没变就不重取。
  key: string;
}

// 还没有清单时用：候选值没到、一条都取不了的时候。
export const emptyPlan: LanePlan = { specs: [], skip: new Set(), key: '' };

// 看板要取哪些条目。候选值多半没有卡片（做完的里程碑、还没排任务的项目），每栏一次查询太浪费：
// 聚合说这一栏是 0 篇的就不查，直接画空的。聚合里没有这个字段时（不同取值超过引擎的上限）每一栏都查。
// 枚举看板的条目是配置的一部分，没有可跳过的，给一份固定的清单。
export function planLanes(view: KanbanView, facets: Facets | null, extra: readonly string[]): LanePlan {
  const specs = columnSpecs(view, extra);
  const entry = view.groupKind === 'ref' ? facets?.fields.find((item) => item.field === view.groupBy) : undefined;
  const skip = new Set<string>();
  if (entry !== undefined) {
    for (const spec of specs) {
      const count = spec.value === null ? entry.unset : (entry.values.find((item) => item.value === spec.value)?.count ?? 0);
      if (count === 0) skip.add(spec.key);
    }
  }
  const key = specs.map((spec) => (skip.has(spec.key) ? '-' : '+') + spec.key).join('\u0001');
  return { specs, skip, key };
}

// order 里点了名、库里却没有的编号：文档删了，或者写错了。枚举看板在解析时就拒了这种配置（取值表里没有），
// 引用看板的编号存不存在只有画的时候才知道，由调用方忽略它们并提一句。
export function missingOrder(view: KanbanView, extra: readonly string[]): string[] {
  if (view.groupKind !== 'ref') return [];
  const known = new Set(extra);
  return view.order.filter((value): value is string => value !== null && !known.has(value));
}

// 要画的条目（每栏的 display 已由 boardColumns 算好）：show 的一直画，空着也占一整栏；auto 的有卡片才画，
// 这一栏的查询出错时也画，不然错误看不见；hidden 的不画。拖动时也不临时出现：藏起来的栏用卡片上的“移到…”菜单。
export function visibleLanes(columns: ColumnView[]): ColumnView[] {
  return columns.filter((column) => {
    if (column.display === 'show') return true;
    return column.display === 'auto' && (column.total > 0 || column.error !== null);
  });
}

export interface SortOption {
  field: string;
  label: string;
}

// 列菜单里能选的排序：编号，加上类型里能排序的字段。列表字段引擎不让排，子文件夹对卡片没有意义。
export function boardSortOptions(type: TypeDef | null, system: Record<string, string>): SortOption[] {
  const out: SortOption[] = [{ field: 'id', label: system.id ?? 'id' }];
  for (const field of type?.fields ?? []) {
    if (field.type !== 'refs' && field.type !== 'strings') out.push({ field: field.name, label: field.label });
  }
  return out;
}

// 取值表之外的值。它们属于兜底条目“其他”，这里单独数出来，是为了给筛选条上“其他”那一片计数。
export interface OutOfRange {
  count: number;
  values: string[];
}

export function outOfRange(facets: Facets | null, field: FieldDef | undefined): OutOfRange {
  // 只有枚举有取值表。引用字段的每个编号都是合法取值：指向已删文档的那些各成一栏，不算进“其他”。
  if (field?.type !== 'enum') return { count: 0, values: [] };
  const entry = facets?.fields.find((item) => item.field === field.name);
  if (entry === undefined) return { count: 0, values: [] };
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

// 兜底条目“其他”在聚合里有几篇：没有值的，加上取值不在取值表里的。
export function otherCount(facets: Facets | null, field: FieldDef | undefined): number {
  const entry = facets?.fields.find((item) => item.field === field?.name);
  return (entry?.unset ?? 0) + outOfRange(facets, field).count;
}

// 数据还没到时，列头的数用聚合里的计数顶上。兜底条目的数是“没有值”加上取值表之外的取值，
// 所以要知道类型的取值表。
export function facetCount(facets: Facets | null, field: string, value: string | null, type: TypeDef | null = null): number {
  const entry = facets?.fields.find((item) => item.field === field);
  if (entry === undefined) return 0;
  if (value === null) return otherCount(facets, type?.fields.find((item) => item.name === field));
  return entry.values.find((item) => item.value === value)?.count ?? 0;
}

// 可拖判据：只读、结构或字段有错、路径型 id 都不能拖。
export function canDrag(doc: DocSummary): boolean {
  return doc.editability === 'editable' && !doc.hasErrors && doc.canHaveChildren;
}

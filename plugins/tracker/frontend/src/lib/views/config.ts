import type { FieldDef, TypeDef } from '../api/types';
import { localized } from '../i18n/localized';
import { lifecycleFieldOf } from '../semantics/declare';
import { targetsOf } from '../refs/targets';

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

// 列头的配色只认这几个色调：每一个都对应一套现成的 CSS 变量，深浅两种模式都有。
export const boardTones = ['neutral', 'accent', 'ok', 'warn', 'danger'] as const;
export type BoardTone = (typeof boardTones)[number];

// 条目的显示方式：show 一直画；auto 有卡片才画；hidden 不画。
export const laneDisplays = ['show', 'auto', 'hidden'] as const;
export type LaneDisplay = (typeof laneDisplays)[number];

// 看板上一个条目的呈现。两项都可以不写：display 的默认值按条目的种类定（见 board.ts 的 laneDisplay），
// label 不写时取值条目用枚举的 labels，兜底条目用消息表里的“其他”。
export interface LaneConfig {
  display?: LaneDisplay;
  label?: string;
}

export interface KanbanView extends ViewBase {
  type: 'kanban';
  groupBy: string;
  // 按枚举字段分组，还是按单个引用字段分组。条目从哪来、兜底栏用哪个条件，都看它（见 board.ts）。
  groupKind: 'enum' | 'ref';
  // 枚举看板已经补全：order 里没写到的取值按取值表顺序接在后面，兜底条目“其他”（null）若不写就排在最后。
  // 引用看板的 order 只有点名的编号和 null：其余条目跟着被引用的文档走，画的时候才拼进来。
  order: (string | null)[];
  show: string[];
  // 取值 → 色调，用在列头的计数上。没写的取值是中性。引用看板的键是编号。
  colors: Record<string, BoardTone>;
  // 每个取值条目的呈现，按取值查。没写的取值用默认。
  lanes: Record<string, LaneConfig>;
  // 兜底条目“其他”的呈现。
  other: LaneConfig;
}

// 树形视图按文件夹分层，不需要额外的配置：一篇文档的子项放在和它同名的文件夹里，
// 普通的文件夹画成分组节点。show 是行上除编号、标题之外要显示的字段。
export interface TreeView extends ViewBase {
  type: 'tree';
  show: string[];
}

// 追溯视图：行是集合里的文档，展开一行是它的各组（上游、下游、相关），每一篇都能再展开。声明的关系
// 全部可展开，不需要额外的配置；show 同树形视图。
export interface TraceView extends ViewBase {
  type: 'trace';
  show: string[];
}

// 矩阵视图：行是集合里的文档（列表的一页），列是另一个类型的文档，格子是连接它们的持有方。link 是关系，配置里写成
// “类型.字段”；columns 是列的类型，只能是关系的另一头。status 是格子按持有方的哪个枚举字段着色：写了的是持有方
// 类型的枚举字段，没写取它推出来的生命周期字段（类型启用了 trace/v1 才有）；没有生命周期字段也没写时是空串并报配置问题。
// colors 同看板，按 status 的取值配色。
export interface MatrixView extends ViewBase {
  type: 'matrix';
  columns: string;
  link: { holder: string; field: string };
  status: string;
  colors: Record<string, BoardTone>;
  show: string[];
}

export type ViewConfig = TableView | KanbanView | TreeView | TraceView | MatrixView;

// 这个呈现已经实现的视图类型。集合页解析视图配置、设置页检查配置、别处要在某个集合里找表格视图时都用它；
// 清单里声明的也是这一份。
export const implementedViews: ReadonlySet<string> = new Set(['table', 'kanban', 'tree', 'trace', 'matrix']);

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
  // 列表字段引擎不让排。
  return field !== undefined && field.type !== 'refs' && field.type !== 'strings';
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
// 按引用字段分组时没有取值表（values 是 null）：编号存不存在要画的时候对着文档才知道，这里不查，也不补。
function parseOrder(
  raw: unknown,
  head: ViewHead,
  values: readonly string[] | null,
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
      if (values !== null && !values.includes(entry)) {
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

  for (const value of values ?? []) {
    if (!order.includes(value)) order.push(value);
  }
  if (!order.includes(null)) order.push(null);

  return ok ? order : null;
}

// 一个条目的呈现。认得的键留下，认不得的只报不丢整个视图（和 colors 一样）：条目怎么画是装饰性的问题。
function parseLane(raw: unknown, id: string, lane: string, lang: string, issues: ViewIssue[]): LaneConfig {
  const config: LaneConfig = {};
  if (!isRecord(raw)) {
    issues.push({ code: 'VIEW_LANE_INVALID', params: { id, lane, entry: String(raw) } });
    return config;
  }
  if (raw.display !== undefined) {
    if (typeof raw.display === 'string' && (laneDisplays as readonly string[]).includes(raw.display)) {
      config.display = raw.display as LaneDisplay;
    } else {
      issues.push({ code: 'VIEW_LANE_INVALID', params: { id, lane, entry: `display: ${String(raw.display)}` } });
    }
  }
  if (raw.label !== undefined) {
    const label = localized(raw.label, lang);
    if (label === undefined) issues.push({ code: 'VIEW_LANE_INVALID', params: { id, lane, entry: `label: ${String(raw.label)}` } });
    else config.label = label;
  }
  for (const key of Object.keys(raw)) {
    if (key !== 'display' && key !== 'label') {
      issues.push({ code: 'VIEW_LANE_INVALID', params: { id, lane, entry: key } });
    }
  }
  return config;
}

// show 是行或卡片上除编号、标题之外要显示的字段。认得的留下，认不得的只报不丢整个视图。
function parseShow(item: Record<string, unknown>, head: ViewHead, type: TypeDef | null, issues: ViewIssue[]): string[] {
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
  return show;
}

function parseTree(item: Record<string, unknown>, head: ViewHead, type: TypeDef | null, issues: ViewIssue[]): TreeView {
  return { type: 'tree', ...head, show: parseShow(item, head, type, issues) };
}

// 追溯视图的配置和树形视图的一样：只有 show 和 sort，认不得的 show 字段也只报不丢视图。
function parseTrace(item: Record<string, unknown>, head: ViewHead, type: TypeDef | null, issues: ViewIssue[]): TraceView {
  return { type: 'trace', ...head, show: parseShow(item, head, type, issues) };
}

// colors 给取值配色：看板用来看板列头的计数，矩阵看来矩阵的格子。和 show 一样，认得的留着，认不得的只报不丢整个视图。
// values 是 null 时是引用看板：键是编号，存不存在要画的时候才知道，这里只查色调。
function parseColors(
  raw: unknown,
  values: readonly string[] | null,
  id: string,
  issues: ViewIssue[],
): Record<string, BoardTone> {
  const colors: Record<string, BoardTone> = {};
  if (raw === undefined) return colors;
  if (!isRecord(raw)) {
    issues.push({ code: 'VIEW_COLOR_INVALID', params: { id, entry: '' } });
    return colors;
  }
  for (const [value, tone] of Object.entries(raw)) {
    const known =
      (values === null || values.includes(value)) &&
      typeof tone === 'string' &&
      (boardTones as readonly string[]).includes(tone);
    if (known) colors[value] = tone as BoardTone;
    else issues.push({ code: 'VIEW_COLOR_INVALID', params: { id, entry: `${value}: ${String(tone)}` } });
  }
  return colors;
}

// 矩阵视图：link、行是哪一头和 columns 要对得上，对不上就画不出矩阵，视图不可用。status 写错了只报，回落到生命周期
// 枚举字段：格子的颜色是装饰性的问题。
function parseMatrix(
  item: Record<string, unknown>,
  head: ViewHead,
  type: TypeDef | null,
  types: TypeDef[],
  issues: ViewIssue[],
): MatrixView | null {
  const raw = item.link;
  const dot = typeof raw === 'string' ? raw.indexOf('.') : -1;
  if (typeof raw !== 'string' || dot <= 0 || dot === raw.length - 1) {
    issues.push({ code: 'VIEW_LINK_REQUIRED', params: { id: head.id } });
    return null;
  }
  const link = raw as string;
  const holder = types.find((entry) => entry.name === link.slice(0, dot));
  const field = holder?.fields.find((entry) => entry.name === link.slice(dot + 1));
  if (holder === undefined || field === undefined || !isRef(field)) {
    issues.push({ code: 'VIEW_LINK_INVALID', params: { id: head.id, link } });
    return null;
  }
  // 行是集合自己的类型，它得是关系的两头之一；列是另一头。自指的关系两头都是它，行按持有方算。
  // 关系指向好几个类型时，行只能是被指向的那一头（列是持有方）：行是持有方的话列的类型混杂，画不成矩阵。
  const targets = targetsOf(field, holder.name);
  const rowsHold = type !== null && type.name === holder.name;
  if (type === null || (type !== null && !rowsHold && !targets.includes(type.name)) || (rowsHold && targets.length !== 1)) {
    issues.push({ code: 'VIEW_LINK_SIDE', params: { id: head.id, link, type: type?.name ?? '' } });
    return null;
  }
  const columns = rowsHold ? (targets[0] ?? '') : holder.name;
  if (item.columns !== columns) {
    issues.push({
      code: 'VIEW_MATRIX_COLUMNS',
      params: { id: head.id, columns: String(item.columns ?? ''), expected: columns },
    });
    return null;
  }

  let status = lifecycleFieldOf(holder);
  if (item.status !== undefined) {
    const wanted = holder.fields.find((entry) => entry.name === item.status);
    if (wanted?.type === 'enum') status = wanted;
    else issues.push({ code: 'VIEW_STATUS_NOT_ENUM', params: { id: head.id, field: String(item.status) } });
  } else if (status === undefined) {
    issues.push({ code: 'VIEW_STATUS_REQUIRED', params: { id: head.id } });
  }

  return {
    type: 'matrix',
    ...head,
    columns,
    link: { holder: holder.name, field: field.name },
    status: status?.name ?? '',
    colors: parseColors(item.colors, status?.values ?? [], head.id, issues),
    show: parseShow(item, head, type, issues),
  };
}

function parseKanban(
  item: Record<string, unknown>,
  head: ViewHead,
  type: TypeDef | null,
  lang: string,
  issues: ViewIssue[],
): KanbanView | null {
  if (typeof item.groupBy !== 'string' || item.groupBy === '') {
    issues.push({ code: 'VIEW_GROUPBY_REQUIRED', params: { id: head.id } });
    return null;
  }
  const groupBy = item.groupBy;
  const field = type?.fields.find((candidate) => candidate.name === groupBy);
  // 单个引用字段也能分组：条目跟着被引用的文档走。引用列表做不成一栏一个值，不行。
  if (field === undefined || (field.type !== 'enum' && field.type !== 'ref')) {
    issues.push({ code: 'VIEW_GROUPBY_FIELD_INVALID', params: { id: head.id, field: groupBy } });
    return null;
  }
  const groupKind: KanbanView['groupKind'] = field.type === 'ref' ? 'ref' : 'enum';
  const values = groupKind === 'enum' ? (field.values ?? []) : null;

  const order = parseOrder(item.order, head, values, issues);
  if (order === null) return null;

  const show = parseShow(item, head, type, issues);

  // 和 show 一样，认得的留着，认不得的只报不丢整个视图。
  const colors = parseColors(item.colors, values, head.id, issues);

  // 条目的呈现：lanes 按取值写，other 是兜底条目。键不是 groupBy 的取值时只报，它不是任何一个条目。
  const lanes: Record<string, LaneConfig> = {};
  if (item.lanes !== undefined) {
    if (!isRecord(item.lanes)) {
      issues.push({ code: 'VIEW_LANE_INVALID', params: { id: head.id, lane: '', entry: String(item.lanes) } });
    } else {
      for (const [value, raw] of Object.entries(item.lanes)) {
        if (values !== null && !values.includes(value)) {
          issues.push({ code: 'VIEW_LANE_INVALID', params: { id: head.id, lane: value, entry: '' } });
          continue;
        }
        lanes[value] = parseLane(raw, head.id, value, lang, issues);
      }
    }
  }
  const other = item.other === undefined ? {} : parseLane(item.other, head.id, 'other', lang, issues);

  return { type: 'kanban', ...head, groupBy, groupKind, order, show, colors, lanes, other };
}

function isRef(field: FieldDef): boolean {
  return field.type === 'ref' || field.type === 'refs';
}

// 集合配置里的 views 归呈现管：库只保证它是合法 YAML。
// types 是库里的全部类型：矩阵视图的 link 可以写在别的类型上，校验它要看全部。不传时只认得集合自己的类型。
interface ParsedCache {
  type: TypeDef | null;
  implemented: ReadonlySet<string>;
  lang: string;
  types: TypeDef[];
  result: ParsedViews;
}

// 解析过的配置按配置数组的身份记着，其余参数按身份比：追溯视图里每个组头都要问一次“这个集合的表格视图是哪个”，
// 一屏几十个组头不该各解析一遍。配置和类型都来自库信息，换了一份就是另一个对象，旧的留给 WeakMap 回收。
const parsedConfigs = new WeakMap<object, ParsedCache>();

export function parseViews(
  raw: unknown,
  type: TypeDef | null,
  implemented: ReadonlySet<string>,
  lang: string,
  types: TypeDef[] = [],
): ParsedViews {
  const cached = typeof raw === 'object' && raw !== null ? parsedConfigs.get(raw) : undefined;
  if (cached !== undefined && cached.type === type && cached.implemented === implemented && cached.lang === lang && cached.types === types) {
    return cached.result;
  }
  const result = parseViewsUncached(raw, type, implemented, lang, types);
  if (typeof raw === 'object' && raw !== null) parsedConfigs.set(raw, { type, implemented, lang, types, result });
  return result;
}

function parseViewsUncached(
  raw: unknown,
  type: TypeDef | null,
  implemented: ReadonlySet<string>,
  lang: string,
  types: TypeDef[],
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
      const kanban = parseKanban(item, head, type, lang, issues);
      if (kanban !== null) views.push(kanban);
    } else if (viewType === 'tree') {
      views.push(parseTree(item, head, type, issues));
    } else if (viewType === 'trace') {
      views.push(parseTrace(item, head, type, issues));
    } else if (viewType === 'matrix') {
      const matrix = parseMatrix(item, head, type, types, issues);
      if (matrix !== null) views.push(matrix);
    } else {
      const table = parseTable(item, head, type, issues);
      if (table !== null) views.push(table);
    }
  }

  return { views, issues };
}

// defaultView 不存在时回落到第一个视图。
export function pickView(views: ViewConfig[], defaultView: string, requested?: string): ViewConfig | undefined {
  return (
    views.find((view) => view.id === requested) ??
    views.find((view) => view.id === defaultView) ??
    views[0]
  );
}

// 看板的“在表格中查看”落到哪个视图：配置顺序里的第一个表格视图，不假设它叫什么名字。
// 没有表格视图时返回 undefined，这个链接不画。
export function tableViewOf(views: ViewConfig[]): TableView | undefined {
  return views.find((view): view is TableView => view.type === 'table');
}

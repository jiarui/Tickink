// 列表状态就是地址栏。这里只有纯函数：解析、拼装、改一个维度。
// 查询串的参数和接口的查询参数一一对应，不做中间映射；只有两样例外，它们写在地址栏里，但不发给引擎：
// 按判断的语义条件由 lib/semantics/query 在本轮的语义结果上算成编号集再查；相对日期条件（逾期、今天、7 天内、本月）
// 在发请求时按当天的日期展开成区间（expandRelative），地址栏里留着关键字，链接放上几天还是同一个意思。
// 集合不是页面的默认值而是范围的一个取值：col 不写就是全库。一条关系上的展开当筛选写成 points.<关系>=<编号>（这篇指向谁）
// 和 pointing.<关系>=<编号>（谁指向这篇），同一关系两边都写就是两头都要；一次只能有一条展开。

import { relativeKinds, relativeRange, type RelativeKind } from '../due/relative';

export interface ConditionState {
  field: string;
  values: string[];
  unset: boolean;
  // 兜底：没有值，或者值不在枚举的取值表里。只对枚举字段有意义，看板的“其他”一栏和筛选条上同名的片用它。
  other: boolean;
  from: string;
  to: string;
}

// 一条关系当筛选：列的是关系的另一侧。forward 是这些编号沿关系指向的，reverse 是沿关系指向这些编号的；
// 两边都有就是两头都要。relation 写“类型.字段”、“类型.@children”、“类型.@links”或“@links”。
export interface ExpansionState {
  relation: string;
  forward: string[];
  reverse: string[];
}

// 语义条件的八种，地址栏里的前缀就是它的名字。前四种是连没连上、做完了没有和判断求值；后四种是其余四种提醒：
// 阻塞、还没做完、成环、重合。同一种判断的集合和组头、矩阵、清单读的是 lib/semantics 里的同一份。
export type SemanticKind = 'unreferenced' | 'unsourced' | 'unreached' | 'unmet' | 'blocked' | 'pending' | 'cycle' | 'overlap';

export interface SemanticCondition {
  kind: SemanticKind;
  // 除 unmet 外都是关系“<类型>.<字段>”，类型是持有方：unreferenced、unsourced、unreached、blocked、pending、cycle、overlap。
  // unmet 只写类型。
  target: string;
}

export const semanticKinds: readonly SemanticKind[] = [
  'unreferenced',
  'unsourced',
  'unreached',
  'unmet',
  'blocked',
  'pending',
  'cycle',
  'overlap',
];

// 相对日期条件，写法和语义条件同形：地址栏里是“<关键字>.<字段>”，值不看。关键字到区间的规则在 lib/due/relative。
export type { RelativeKind };

export interface RelativeCondition {
  kind: RelativeKind;
  field: string;
}

export interface SortKeyState {
  field: string;
  descending: boolean;
}

export interface ListState {
  // 范围：一个集合，不写是全库。
  collection?: string;
  view?: string;
  q: string;
  tags: string[];
  conditions: ConditionState[];
  // 按判断的条件。入口是矩阵顶上的清单、追溯里的徽章，和筛选条的“按判断筛选”分组；常驻成片，点一下去掉。
  semantic: SemanticCondition[];
  // 相对日期的条件。入口是筛选条日期行上的快捷片和首页的集合卡片；常驻成片，点一下去掉。
  relative: RelativeCondition[];
  // 一条关系上的展开当筛选。入口是追溯组的“在表格中查看”和反向链接；常驻成片，点一下去掉。
  expansion?: ExpansionState;
  folder?: string;
  sort: SortKeyState[];
  page: number;
}

const prefixes = ['in.', 'unset.', 'other.', 'from.', 'to.'];
const forwardPrefix = 'points.';
const reversePrefix = 'pointing.';

function conditionFor(state: ListState, field: string): ConditionState {
  let condition = state.conditions.find((item) => item.field === field);
  if (!condition) {
    condition = { field, values: [], unset: false, other: false, from: '', to: '' };
    state.conditions.push(condition);
  }
  return condition;
}

// 五种条件都没有的字段，等于没有条件。
function isEmpty(item: ConditionState): boolean {
  return item.values.length === 0 && !item.unset && !item.other && item.from === '' && item.to === '';
}

// 地址栏里的一条展开：先出现的关系说了算，后面别的关系不看；同一关系的两边都写就是两头都要。
function addExpansion(state: ListState, side: 'forward' | 'reverse', relation: string, target: string): void {
  if (state.expansion === undefined) state.expansion = { relation, forward: [], reverse: [] };
  if (state.expansion.relation !== relation) return;
  const list = side === 'forward' ? state.expansion.forward : state.expansion.reverse;
  if (!list.includes(target)) list.push(target);
}

export function parseListState(search: string): ListState {
  const params = new URLSearchParams(search);
  const collection = params.get('col');
  const state: ListState = {
    collection: collection === null || collection === '' ? undefined : collection,
    view: params.get('view') ?? undefined,
    q: params.get('q') ?? '',
    tags: params.getAll('tag'),
    conditions: [],
    semantic: [],
    relative: [],
    folder: params.get('folder') ?? undefined,
    sort: [],
    page: 1,
  };

  const page = Number(params.get('page') ?? '1');
  if (Number.isInteger(page) && page >= 1) state.page = page;

  for (const [key, value] of params) {
    if (key.startsWith(forwardPrefix) && key.length > forwardPrefix.length) {
      addExpansion(state, 'forward', key.slice(forwardPrefix.length), value);
      continue;
    }
    if (key.startsWith(reversePrefix) && key.length > reversePrefix.length) {
      addExpansion(state, 'reverse', key.slice(reversePrefix.length), value);
      continue;
    }
    const prefix = prefixes.find((item) => key.startsWith(item) && key.length > item.length);
    if (prefix === undefined) {
      if (key === 'sort' && value !== '') {
        const descending = value.startsWith('-');
        const field = descending ? value.slice(1) : value;
        if (field !== '') state.sort.push({ field, descending });
      } else {
        // 语义条件：键是“<前缀>.<目标>”，值不看（写 1 就行）。目标里还有点（类型.字段），所以整个键去掉前缀就是它。
        const kind = semanticKinds.find((item) => key.startsWith(item + '.') && key.length > item.length + 1);
        if (kind !== undefined) {
          const target = key.slice(kind.length + 1);
          if (!state.semantic.some((item) => item.kind === kind && item.target === target)) state.semantic.push({ kind, target });
          continue;
        }
        // 相对日期条件同一个写法，目标是字段名。同一个字段写了两条的只留第一条。
        const relative = relativeKinds.find((item) => key.startsWith(item + '.') && key.length > item.length + 1);
        if (relative !== undefined) {
          const field = key.slice(relative.length + 1);
          if (!state.relative.some((item) => item.field === field)) state.relative.push({ kind: relative, field });
        }
      }
      continue;
    }
    const field = key.slice(prefix.length);
    const condition = conditionFor(state, field);
    if (prefix === 'in.') condition.values.push(value);
    else if (prefix === 'unset.') condition.unset = true;
    else if (prefix === 'other.') condition.other = true;
    else if (prefix === 'from.') condition.from = value;
    else condition.to = value;
  }

  state.conditions = state.conditions.filter((item) => !isEmpty(item));
  return state;
}

// 筛选参数：地址栏里除集合和视图之外的那一部分，只有普通结构条件和关系上的展开。语义条件和相对日期条件不在其中（它们各占
// 一个键，由 buildSearch 另写）；发给引擎的请求体由 lib/query/build.ts 从同一个状态拼，不再有查询串。
export function filterParams(state: ListState): URLSearchParams {
  const params = new URLSearchParams();
  if (state.q !== '') params.set('q', state.q);
  for (const tag of state.tags) params.append('tag', tag);
  for (const condition of state.conditions) {
    for (const value of condition.values) params.append('in.' + condition.field, value);
    if (condition.unset) params.set('unset.' + condition.field, '1');
    if (condition.other) params.set('other.' + condition.field, '1');
    if (condition.from !== '') params.set('from.' + condition.field, condition.from);
    if (condition.to !== '') params.set('to.' + condition.field, condition.to);
  }
  if (state.expansion !== undefined) {
    // 先指向的、后被指向的：同一个地址拼回去总是这个顺序。
    for (const target of state.expansion.forward) params.append(forwardPrefix + state.expansion.relation, target);
    for (const target of state.expansion.reverse) params.append(reversePrefix + state.expansion.relation, target);
  }
  if (state.folder) params.set('folder', state.folder);
  for (const key of state.sort) params.append('sort', (key.descending ? '-' : '') + key.field);
  if (state.page > 1) params.set('page', String(state.page));
  return params;
}

// 地址栏：集合和视图也在里面，刷新、后退、分享都能回到同一屏。语义条件和相对日期条件也写在这里，都是关键字。
// 全库的范围不写 col：没有集合就是全部。
export function buildSearch(state: ListState): string {
  const params = filterParams(state);
  for (const item of state.semantic) params.set(`${item.kind}.${item.target}`, '1');
  for (const item of state.relative) params.set(`${item.kind}.${item.field}`, '1');
  const search = new URLSearchParams();
  if (state.collection !== undefined) search.set('col', state.collection);
  if (state.view) search.set('view', state.view);
  for (const [key, value] of params) search.append(key, value);
  const text = search.toString();
  return text === '' ? '' : '?' + text;
}

// 把相对日期条件按当天的日期换成区间，发给引擎的查询用这个；地址栏里照旧写关键字（buildSearch 用展开之前的状态）。
// 没有相对条件时原样返回，各处派生的值不换对象。
// 同一个字段上地址栏里既有相对条件又有手填的区间时（只可能是手写的地址）相对的说了算：点快捷片和手填区间在界面上
// 互相替换（toggleRelative、setCondition），两条并存说明后写的那条是相对条件。
export function expandRelative(state: ListState, today: string): ListState {
  if (state.relative.length === 0) return state;
  const next = clone(state);
  next.relative = [];
  for (const item of state.relative) {
    const range = relativeRange(item.kind, today);
    if (range === null) continue;
    const condition = conditionFor(next, item.field);
    condition.from = range.from;
    condition.to = range.to;
  }
  return next;
}

export function hasFilters(state: ListState): boolean {
  return (
    state.q !== '' ||
    state.tags.length > 0 ||
    state.conditions.length > 0 ||
    state.semantic.length > 0 ||
    state.relative.length > 0 ||
    state.expansion !== undefined ||
    state.folder !== undefined
  );
}

export interface ActiveFilter {
  key: string;
  text: string;
}

// 文字由调用方给：这里不认识消息表和类型。
export interface FilterNaming {
  group: (field: string) => string;
  value: (field: string, value: string) => string;
  unset: string;
  other: string;
  pair: (label: string, value: string) => string;
  range: (field: string, from: string, to: string) => string;
  // 语义条件的文字，按种类给。target 是关系“<类型>.<字段>”（unmet 只是类型）：文字要说清是被哪个类型的哪个字段
  // 指向的、或者哪个字段没有来源。
  semantic: Record<SemanticKind, (target: string) => string>;
  // 相对日期条件的文字，按关键字给：逾期、今天、7 天内、本月。字段名由 pair 配在前面。
  relative: Record<RelativeKind, string>;
  // 关系上展开的文字：列的是 relation 这条关系上 target 指向的（forward），还是指向 target 的（reverse）。
  expansion: (relation: string, direction: 'forward' | 'reverse', target: string) => string;
}

const semanticKey = 'semantic:';
const relativeKey = 'relative:';
const forwardKey = 'points:';
const reverseKey = 'pointing:';

// 语义条件在 activeFilters 里的键：种类加目标，点一下就去掉（见 removeFilter）。
function semanticFilterKey(item: SemanticCondition): string {
  return `${semanticKey}${item.kind}:${item.target}`;
}

// 相对日期条件的键：关键字加字段。
function relativeFilterKey(item: RelativeCondition): string {
  return `${relativeKey}${item.kind}:${item.field}`;
}

// 收起时筛选条上列出的条件，一条一个，点一下就去掉（见 removeFilter）。关键字不在这里：搜索框一直在。
export function activeFilters(state: ListState, naming: FilterNaming): ActiveFilter[] {
  const out: ActiveFilter[] = [];
  for (const tag of state.tags) {
    out.push({ key: 'tag:' + encodeURIComponent(tag), text: naming.pair(naming.group('tags'), tag) });
  }
  for (const condition of state.conditions) {
    const group = naming.group(condition.field);
    for (const value of condition.values) {
      const key = `in:${condition.field}=${encodeURIComponent(value)}`;
      out.push({ key, text: naming.pair(group, naming.value(condition.field, value)) });
    }
    if (condition.unset) out.push({ key: 'unset:' + condition.field, text: naming.pair(group, naming.unset) });
    if (condition.other) out.push({ key: 'other:' + condition.field, text: naming.pair(group, naming.other) });
    if (condition.from !== '' || condition.to !== '') {
      out.push({ key: 'range:' + condition.field, text: naming.range(group, condition.from, condition.to) });
    }
  }
  for (const item of state.semantic) out.push({ key: semanticFilterKey(item), text: naming.semantic[item.kind](item.target) });
  for (const item of state.relative) {
    out.push({ key: relativeFilterKey(item), text: naming.pair(naming.group(item.field), naming.relative[item.kind]) });
  }
  if (state.expansion !== undefined) {
    const { relation } = state.expansion;
    for (const target of state.expansion.forward) {
      out.push({ key: `${forwardKey}${relation}=${encodeURIComponent(target)}`, text: naming.expansion(relation, 'forward', target) });
    }
    for (const target of state.expansion.reverse) {
      out.push({ key: `${reverseKey}${relation}=${encodeURIComponent(target)}`, text: naming.expansion(relation, 'reverse', target) });
    }
  }
  if (state.folder !== undefined) out.push({ key: 'folder', text: naming.pair(naming.group('folder'), state.folder) });
  return out;
}

// 去掉 activeFilters 列出的某一个条件，其余原样保留。
export function removeFilter(state: ListState, key: string): ListState {
  const next = clone(state);
  const condition = (field: string) => next.conditions.find((item) => item.field === field);
  // 关系上展开的一片：去掉那一头的那个编号；两头都空了整条展开就没有了。
  const dropTarget = (prefix: string, side: 'forward' | 'reverse'): void => {
    const at = key.indexOf('=', prefix.length);
    const expansion = next.expansion;
    if (expansion === undefined || expansion.relation !== key.slice(prefix.length, at)) return;
    const target = decodeURIComponent(key.slice(at + 1));
    const list = side === 'forward' ? expansion.forward : expansion.reverse;
    const index = list.indexOf(target);
    if (index >= 0) list.splice(index, 1);
    if (expansion.forward.length === 0 && expansion.reverse.length === 0) next.expansion = undefined;
  };
  if (key === 'folder') {
    next.folder = undefined;
  } else if (key.startsWith('tag:')) {
    const tag = decodeURIComponent(key.slice(4));
    next.tags = next.tags.filter((item) => item !== tag);
  } else if (key.startsWith(semanticKey)) {
    const [kind, target] = key.slice(semanticKey.length).split(':', 2) as [SemanticKind, string];
    next.semantic = next.semantic.filter((item) => item.kind !== kind || item.target !== target);
  } else if (key.startsWith(relativeKey)) {
    const [kind, field] = key.slice(relativeKey.length).split(':', 2) as [RelativeKind, string];
    next.relative = next.relative.filter((item) => item.kind !== kind || item.field !== field);
  } else if (key.startsWith(forwardKey)) {
    dropTarget(forwardKey, 'forward');
  } else if (key.startsWith(reverseKey)) {
    dropTarget(reverseKey, 'reverse');
  } else if (key.startsWith('in:')) {
    const at = key.indexOf('=', 3);
    const current = condition(key.slice(3, at));
    if (current) {
      const value = decodeURIComponent(key.slice(at + 1));
      current.values = current.values.filter((item) => item !== value);
    }
  } else if (key.startsWith('unset:')) {
    const current = condition(key.slice(6));
    if (current) current.unset = false;
  } else if (key.startsWith('other:')) {
    const current = condition(key.slice(6));
    if (current) current.other = false;
  } else if (key.startsWith('range:')) {
    const current = condition(key.slice(6));
    if (current) {
      current.from = '';
      current.to = '';
    }
  }
  next.page = 1;
  return dropEmpty(next);
}

// 地址栏里没有 sort 时用视图配置里的默认排序。默认值只进查询，不写进地址栏。
export function withDefaultSort(state: ListState, fallback: SortKeyState[]): ListState {
  if (state.sort.length > 0 || fallback.length === 0) return state;
  const next = clone(state);
  next.sort = fallback.map((item) => ({ field: item.field, descending: item.descending }));
  return next;
}

export function toggleValue(state: ListState, field: string, value: string): ListState {
  const next = clone(state);
  const condition = conditionFor(next, field);
  const at = condition.values.indexOf(value);
  if (at >= 0) condition.values.splice(at, 1);
  else condition.values.push(value);
  return dropEmpty(next);
}

// 加上或去掉一条按判断的条件。和别的筛选片一样，点一下切换；去掉走 removeFilter，两条路改的是同一个数组。
export function toggleSemantic(state: ListState, condition: SemanticCondition): ListState {
  const next = clone(state);
  const at = next.semantic.findIndex((item) => item.kind === condition.kind && item.target === condition.target);
  if (at >= 0) next.semantic.splice(at, 1);
  else next.semantic.push({ kind: condition.kind, target: condition.target });
  return next;
}

// 加上或去掉一条相对日期条件。同一个字段同时只留一条：点另一个关键字就是换过去。
// 关键字和手填的区间说的是同一个区间的两样写法，点关键字时去掉手填的那一份，地址栏里不留看不见的条件。
export function toggleRelative(state: ListState, condition: RelativeCondition): ListState {
  const next = clone(state);
  const current = next.relative.find((item) => item.field === condition.field);
  if (current !== undefined && current.kind === condition.kind) {
    next.relative = next.relative.filter((item) => item !== current);
  } else {
    next.relative = next.relative.filter((item) => item.field !== condition.field);
    next.relative.push({ kind: condition.kind, field: condition.field });
  }
  const manual = next.conditions.find((item) => item.field === condition.field);
  if (manual !== undefined) {
    manual.from = '';
    manual.to = '';
  }
  next.page = 1;
  return dropEmpty(next);
}

export function setCondition(state: ListState, field: string, patch: Partial<Omit<ConditionState, 'field'>>): ListState {
  const next = clone(state);
  Object.assign(conditionFor(next, field), patch);
  // 手填了这个字段的区间：同一个字段上的相对日期条件说的也是这个区间，只留看得见的那一份。
  if (patch.from !== undefined || patch.to !== undefined) {
    next.relative = next.relative.filter((item) => item.field !== field);
  }
  return dropEmpty(next);
}

export function clearFilters(state: ListState): ListState {
  const next = clone(state);
  next.q = '';
  next.tags = [];
  next.conditions = [];
  next.semantic = [];
  next.relative = [];
  next.expansion = undefined;
  next.folder = undefined;
  next.page = 1;
  return next;
}

// 一条关系上的展开当筛选：换掉原有的那一条（一次只能有一条），两头各给各的编号。页码只对表格有意义，回到第一页。
export function withExpansion(
  state: ListState,
  relation: string,
  sides: { forward?: string[]; reverse?: string[] },
): ListState {
  const next = clone(state);
  const forward = [...(sides.forward ?? [])];
  const reverse = [...(sides.reverse ?? [])];
  next.expansion = forward.length > 0 || reverse.length > 0 ? { relation, forward, reverse } : undefined;
  next.page = 1;
  return next;
}

export function withPage(state: ListState, page: number): ListState {
  const next = clone(state);
  next.page = Math.max(1, page);
  return next;
}

// 去掉某个字段上的所有条件，其余原样保留。看板把 groupBy 这个维度交给列，不再重复筛。
export function withoutCondition(state: ListState, field: string): ListState {
  if (!state.conditions.some((item) => item.field === field)) return state;
  const next = clone(state);
  next.conditions = next.conditions.filter((item) => item.field !== field);
  return next;
}

// 切到看板时的状态：列就是 groupBy 这个维度，页码也只对表格有意义。
// 排序留着：卡片在列里的上下顺序就是它，列菜单改的也是它。
// 地址栏里不能留着看不见的条件。
export function toBoardState(state: ListState, groupBy: string): ListState {
  const next = clone(withoutCondition(state, groupBy));
  next.page = 1;
  return next;
}

// 切到树形视图时的状态：树按文件夹分层，展开就是选文件夹，页码也只对表格有意义。
// 其余的筛选和排序照旧生效。地址栏里不能留着看不见的条件。
export function toTreeState(state: ListState): ListState {
  const next = clone(state);
  next.folder = undefined;
  next.conditions = next.conditions.filter((item) => item.field !== 'folder');
  next.page = 1;
  return next;
}

// 树里一层的查询状态：folder 是这一层的文件夹路径；null 是集合根，也就是没有子文件夹的文档。
// 引擎用 folder= 指定一个文件夹、unset.folder 选出集合根上的文档，两者都只含这一层。
export function folderState(base: ListState, folder: string | null): ListState {
  const next = clone(withoutCondition(base, 'folder'));
  next.folder = folder === null ? undefined : folder;
  if (folder === null) {
    next.conditions.push({ field: 'folder', values: [], unset: true, other: false, from: '', to: '' });
  }
  next.page = 1;
  return next;
}

export function withView(state: ListState, view: string | undefined): ListState {
  const next = clone(state);
  next.view = view;
  return next;
}

// 点表头：单列排序，再点一次反向。引擎会自己补 id 作次级键。
export function withSort(state: ListState, field: string): ListState {
  const next = clone(state);
  const current = next.sort[0];
  if (current && current.field === field) {
    next.sort = [{ field, descending: !current.descending }];
  } else {
    next.sort = [{ field, descending: false }];
  }
  next.page = 1;
  return next;
}

// 回到视图配置的默认排序：把地址栏里的 sort 去掉。
export function withoutSort(state: ListState): ListState {
  if (state.sort.length === 0) return state;
  const next = clone(state);
  next.sort = [];
  next.page = 1;
  return next;
}

export function clone(state: ListState): ListState {
  const expansion = state.expansion;
  return {
    ...state,
    tags: [...state.tags],
    conditions: state.conditions.map((item) => ({ ...item, values: [...item.values] })),
    semantic: state.semantic.map((item) => ({ ...item })),
    relative: state.relative.map((item) => ({ ...item })),
    expansion: expansion === undefined ? undefined : { relation: expansion.relation, forward: [...expansion.forward], reverse: [...expansion.reverse] },
    sort: state.sort.map((item) => ({ ...item })),
  };
}

function dropEmpty(state: ListState): ListState {
  state.conditions = state.conditions.filter((item) => !isEmpty(item));
  return state;
}

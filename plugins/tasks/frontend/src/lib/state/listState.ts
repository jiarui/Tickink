// 列表状态就是地址栏。这里只有纯函数：解析、拼装、改一个维度。
// 查询串的参数和 docs/design.md 8.7 一一对应，不做中间映射。

export interface ConditionState {
  field: string;
  values: string[];
  unset: boolean;
  from: string;
  to: string;
}

export interface SortKeyState {
  field: string;
  descending: boolean;
}

export interface ListState {
  collection: string;
  view?: string;
  q: string;
  tags: string[];
  conditions: ConditionState[];
  folder?: string;
  sort: SortKeyState[];
  page: number;
}

const prefixes = ['in.', 'unset.', 'from.', 'to.'];

function conditionFor(state: ListState, field: string): ConditionState {
  let condition = state.conditions.find((item) => item.field === field);
  if (!condition) {
    condition = { field, values: [], unset: false, from: '', to: '' };
    state.conditions.push(condition);
  }
  return condition;
}

export function parseListState(search: string, collection = ''): ListState {
  const params = new URLSearchParams(search);
  const state: ListState = {
    collection: params.get('col') ?? collection,
    view: params.get('view') ?? undefined,
    q: params.get('q') ?? '',
    tags: params.getAll('tag'),
    conditions: [],
    folder: params.get('folder') ?? undefined,
    sort: [],
    page: 1,
  };

  const page = Number(params.get('page') ?? '1');
  if (Number.isInteger(page) && page >= 1) state.page = page;

  for (const [key, value] of params) {
    const prefix = prefixes.find((item) => key.startsWith(item) && key.length > item.length);
    if (prefix === undefined) {
      if (key === 'sort' && value !== '') {
        const descending = value.startsWith('-');
        const field = descending ? value.slice(1) : value;
        if (field !== '') state.sort.push({ field, descending });
      }
      continue;
    }
    const field = key.slice(prefix.length);
    const condition = conditionFor(state, field);
    if (prefix === 'in.') condition.values.push(value);
    else if (prefix === 'unset.') condition.unset = true;
    else if (prefix === 'from.') condition.from = value;
    else condition.to = value;
  }

  state.conditions = state.conditions.filter(
    (item) => item.values.length > 0 || item.unset || item.from !== '' || item.to !== '',
  );
  return state;
}

export function filterParams(state: ListState): URLSearchParams {
  const params = new URLSearchParams();
  if (state.q !== '') params.set('q', state.q);
  for (const tag of state.tags) params.append('tag', tag);
  for (const condition of state.conditions) {
    for (const value of condition.values) params.append('in.' + condition.field, value);
    if (condition.unset) params.set('unset.' + condition.field, '1');
    if (condition.from !== '') params.set('from.' + condition.field, condition.from);
    if (condition.to !== '') params.set('to.' + condition.field, condition.to);
  }
  if (state.folder) params.set('folder', state.folder);
  for (const key of state.sort) params.append('sort', (key.descending ? '-' : '') + key.field);
  if (state.page > 1) params.set('page', String(state.page));
  return params;
}

// 地址栏：集合和视图也在里面，刷新、后退、分享都能回到同一屏。
export function buildSearch(state: ListState): string {
  const params = filterParams(state);
  const search = new URLSearchParams();
  search.set('col', state.collection);
  if (state.view) search.set('view', state.view);
  for (const [key, value] of params) search.append(key, value);
  const text = search.toString();
  return text === '' ? '' : '?' + text;
}

// 接口查询：集合名是 name，筛选参数和地址栏相同。
export function buildQuery(state: ListState): URLSearchParams {
  const params = filterParams(state);
  params.set('name', state.collection);
  return params;
}

export function hasFilters(state: ListState): boolean {
  return state.q !== '' || state.tags.length > 0 || state.conditions.length > 0 || state.folder !== undefined;
}

export function toggleValue(state: ListState, field: string, value: string): ListState {
  const next = clone(state);
  const condition = conditionFor(next, field);
  const at = condition.values.indexOf(value);
  if (at >= 0) condition.values.splice(at, 1);
  else condition.values.push(value);
  return dropEmpty(next);
}

export function setCondition(state: ListState, field: string, patch: Partial<Omit<ConditionState, 'field'>>): ListState {
  const next = clone(state);
  Object.assign(conditionFor(next, field), patch);
  return dropEmpty(next);
}

export function clearFilters(state: ListState): ListState {
  const next = clone(state);
  next.q = '';
  next.tags = [];
  next.conditions = [];
  next.folder = undefined;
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

// 切到看板时的状态：列就是 groupBy 这个维度，排序和页码也只对表格有意义。
// 地址栏里不能留着看不见的条件（docs/m4.md 2.3）。
export function toBoardState(state: ListState, groupBy: string): ListState {
  const next = clone(withoutCondition(state, groupBy));
  next.sort = [];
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

export function clone(state: ListState): ListState {
  return {
    ...state,
    tags: [...state.tags],
    conditions: state.conditions.map((item) => ({ ...item, values: [...item.values] })),
    sort: state.sort.map((item) => ({ ...item })),
  };
}

function dropEmpty(state: ListState): ListState {
  state.conditions = state.conditions.filter(
    (item) => item.values.length > 0 || item.unset || item.from !== '' || item.to !== '',
  );
  return state;
}

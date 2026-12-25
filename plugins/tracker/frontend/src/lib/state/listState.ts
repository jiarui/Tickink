// 列表状态就是地址栏。这里只有纯函数：解析、拼装、改一个维度。
// 查询串的参数和接口的查询参数一一对应，不做中间映射。

export interface ConditionState {
  field: string;
  values: string[];
  unset: boolean;
  // 兜底：没有值，或者值不在枚举的取值表里。只对枚举字段有意义，看板的“其他”一栏和筛选条上同名的片用它。
  other: boolean;
  from: string;
  to: string;
  // 按判断的条件：没有任何文档在这一条关系上指向它。这时 field 写的是关系“<类型>.<字段>”，不是本集合的列。
  // 只在有这种条件时才写这一项。入口是矩阵和追溯里的“未覆盖”，不在筛选条上现加。
  uncovered?: boolean;
  // 纯拓扑的“没有任何未作废引用指向它”，不看 trace 和 evidence。field 同样写关系。
  unreferenced?: boolean;
  // 没到：沿着这条关系指着它的准则没有全部满足，或者一条都没有。field 同样写关系。入口是追溯里准则那一组的“没到”。
  unreached?: boolean;
  // 这一篇自己的判断不满足。field 只写类型，不是关系；入口是各处的“不满足”。
  unmet?: boolean;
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

const prefixes = ['in.', 'unset.', 'other.', 'from.', 'to.', 'uncovered.', 'unreferenced.', 'unreached.', 'unmet.'];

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
  return (
    item.values.length === 0 &&
    !item.unset &&
    !item.other &&
    item.from === '' &&
    item.to === '' &&
    !item.uncovered &&
    !item.unreferenced &&
    !item.unreached &&
    !item.unmet
  );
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
    else if (prefix === 'other.') condition.other = true;
    else if (prefix === 'from.') condition.from = value;
    else if (prefix === 'to.') condition.to = value;
    else if (prefix === 'uncovered.') condition.uncovered = true;  // 值不看：写 1 就行
    else if (prefix === 'unreached.') condition.unreached = true;
    else if (prefix === 'unmet.') condition.unmet = true;
    else condition.unreferenced = true;
  }

  state.conditions = state.conditions.filter((item) => !isEmpty(item));
  return state;
}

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
    if (condition.uncovered) params.set('uncovered.' + condition.field, '1');
    if (condition.unreferenced) params.set('unreferenced.' + condition.field, '1');
    if (condition.unreached) params.set('unreached.' + condition.field, '1');
    if (condition.unmet) params.set('unmet.' + condition.field, '1');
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
  // 按判断的条件，field 是关系“<类型>.<字段>”：文字要说清是被谁、沿哪个字段指向的。unmet 的 field 只是类型。
  uncovered: (relation: string) => string;
  unreferenced: (relation: string) => string;
  unreached: (relation: string) => string;
  unmet: (type: string) => string;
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
    if (condition.uncovered) out.push({ key: 'uncovered:' + condition.field, text: naming.uncovered(condition.field) });
    if (condition.unreferenced) {
      out.push({ key: 'unreferenced:' + condition.field, text: naming.unreferenced(condition.field) });
    }
    if (condition.unreached) {
      out.push({ key: 'unreached:' + condition.field, text: naming.unreached(condition.field) });
    }
    if (condition.unmet) out.push({ key: 'unmet:' + condition.field, text: naming.unmet(condition.field) });
  }
  if (state.folder !== undefined) out.push({ key: 'folder', text: naming.pair(naming.group('folder'), state.folder) });
  return out;
}

// 去掉 activeFilters 列出的某一个条件，其余原样保留。
export function removeFilter(state: ListState, key: string): ListState {
  const next = clone(state);
  const condition = (field: string) => next.conditions.find((item) => item.field === field);
  if (key === 'folder') {
    next.folder = undefined;
  } else if (key.startsWith('tag:')) {
    const tag = decodeURIComponent(key.slice(4));
    next.tags = next.tags.filter((item) => item !== tag);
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
  } else if (key.startsWith('uncovered:')) {
    const current = condition(key.slice(10));
    if (current) current.uncovered = false;
  } else if (key.startsWith('unreferenced:')) {
    const current = condition(key.slice(13));
    if (current) current.unreferenced = false;
  } else if (key.startsWith('unreached:')) {
    const current = condition(key.slice(10));
    if (current) current.unreached = false;
  } else if (key.startsWith('unmet:')) {
    const current = condition(key.slice(6));
    if (current) current.unmet = false;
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
  return {
    ...state,
    tags: [...state.tags],
    conditions: state.conditions.map((item) => ({ ...item, values: [...item.values] })),
    sort: state.sort.map((item) => ({ ...item })),
  };
}

function dropEmpty(state: ListState): ListState {
  state.conditions = state.conditions.filter((item) => !isEmpty(item));
  return state;
}

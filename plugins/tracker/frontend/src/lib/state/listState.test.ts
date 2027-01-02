import { describe, expect, it } from 'vitest';
import {
  activeFilters,
  filterParams,
  buildSearch,
  clearFilters,
  clone,
  expandRelative,
  hasFilters,
  parseListState,
  removeFilter,
  setCondition,
  toBoardState,
  toTreeState,
  folderState,
  toggleRelative,
  toggleSemantic,
  toggleValue,
  withDefaultSort,
  withPage,
  withSort,
  withView,
  withExpansion,
  withoutCondition,
  withoutSort,
  type FilterNaming,
} from './listState';

describe('list state and the address bar', () => {
  it('round-trips a full state', () => {
    const search =
      '?col=tasks&view=list&q=%E7%99%BB%E5%BD%95&tag=a&tag=b' +
      '&in.state=todo&in.state=doing&unset.due=1&from.due=2026-01-01&to.due=2026-12-31&other.priority=1' +
      '&folder=%E5%AE%98%E7%BD%91%E6%94%B9%E7%89%88&sort=-updated&sort=id&page=3';
    const state = parseListState(search);
    expect(state.collection).toBe('tasks');
    expect(state.q).toBe('登录');
    expect(state.tags).toEqual(['a', 'b']);
    expect(state.conditions).toEqual([
      { field: 'state', values: ['todo', 'doing'], unset: false, other: false, from: '', to: '' },
      { field: 'due', values: [], unset: true, other: false, from: '2026-01-01', to: '2026-12-31' },
      { field: 'priority', values: [], unset: false, other: true, from: '', to: '' },
    ]);
    expect(state.folder).toBe('官网改版');
    expect(state.sort).toEqual([
      { field: 'updated', descending: true },
      { field: 'id', descending: false },
    ]);
    expect(state.page).toBe(3);
    expect(buildSearch(state)).toBe(search);
  });

  it('leaves defaults out of the address bar', () => {
    const state = parseListState('?col=tasks');
    expect(buildSearch(state)).toBe('?col=tasks');
  });

  it('builds the filter parameters without the collection', () => {
    const state = parseListState('?col=tasks&tag=x&page=2');
    const query = filterParams(state);
    expect(query.getAll('tag')).toEqual(['x']);
    expect(query.get('page')).toBe('2');
    expect(query.has('col')).toBe(false);
    expect(query.has('name')).toBe(false);
  });

  it('toggles a value and drops an empty condition', () => {
    const state = parseListState('?col=tasks');
    const on = toggleValue(state, 'state', 'todo');
    expect(on.conditions).toHaveLength(1);
    const off = toggleValue(on, 'state', 'todo');
    expect(off.conditions).toHaveLength(0);
  });

  it('sets a range and clears filters', () => {
    const state = parseListState('?col=tasks&tag=x&page=4');
    const ranged = setCondition(state, 'due', { from: '2026-01-01', to: '' });
    expect(hasFilters(ranged)).toBe(true);
    const cleared = clearFilters(ranged);
    expect(cleared.tags).toEqual([]);
    expect(cleared.page).toBe(1);
    expect(hasFilters(cleared)).toBe(false);
  });

  it('sorts by one column at a time', () => {
    const state = parseListState('?col=tasks&sort=-updated&sort=id');
    expect(withSort(state, 'updated').sort).toEqual([{ field: 'updated', descending: false }]);
    expect(withSort(state, 'title').sort).toEqual([{ field: 'title', descending: false }]);
  });

  it('keeps the page at one or more', () => {
    const state = parseListState('?col=tasks&page=2');
    expect(withPage(state, 0).page).toBe(1);
  });

  it('falls back to the default sort only when the address bar has none', () => {
    const fallback = [{ field: 'updated', descending: true }];
    const plain = parseListState('?col=tasks');
    expect(withDefaultSort(plain, fallback).sort).toEqual(fallback);
    expect(plain.sort).toEqual([]);
    const own = parseListState('?col=tasks&sort=id');
    expect(withDefaultSort(own, fallback)).toBe(own);
    expect(withDefaultSort(plain, [])).toBe(plain);
  });

  it('drops the sort to get back to the default order', () => {
    const sorted = parseListState('?col=tasks&sort=-updated&page=2');
    const plain = withoutSort(sorted);
    expect(plain.sort).toEqual([]);
    expect(plain.page).toBe(1);
    expect(withoutSort(plain)).toBe(plain);
  });
});

describe('active filters', () => {
  const naming: FilterNaming = {
    group: (field) => (field === 'tags' ? '标签' : field === 'folder' ? '子文件夹' : field.toUpperCase()),
    value: (field, value) => `${field}=${value}`,
    unset: '未设置',
    other: '其他',
    pair: (label, value) => `${label}：${value}`,
    range: (field, from, to) => `${field}：${from || '…'} 至 ${to || '…'}`,
    semantic: {
      unreferenced: (target) => `没有被${target}指向`,
      unsourced: (target) => `${target}没有来源`,
      unreached: (target) => `没到：${target}`,
      unmet: (target) => `不满足：${target}`,
      blocked: (target) => `阻塞：${target}`,
      pending: (target) => `还没做完：${target}`,
      cycle: (target) => `成环：${target}`,
      overlap: (target) => `重合：${target}`,
    },
    relative: { overdue: '逾期', today: '今天', week: '7 天内', month: '本月' },
    expansion: (relation, direction, target) => `${relation}：${direction === 'forward' ? `${target} 指向的` : `指向 ${target} 的`}`,
  };

  it('lists every condition except the keyword', () => {
    const state = parseListState(
      '?col=tasks&q=x&tag=a&tag=b&in.state=todo&in.state=doing&unset.due=1&from.due=2026-01-01&other.priority=1&folder=sub',
    );
    expect(activeFilters(state, naming)).toEqual([
      { key: 'tag:a', text: '标签：a' },
      { key: 'tag:b', text: '标签：b' },
      { key: 'in:state=todo', text: 'STATE：state=todo' },
      { key: 'in:state=doing', text: 'STATE：state=doing' },
      { key: 'unset:due', text: 'DUE：未设置' },
      { key: 'range:due', text: 'DUE：2026-01-01 至 …' },
      { key: 'other:priority', text: 'PRIORITY：其他' },
      { key: 'folder', text: '子文件夹：sub' },
    ]);
    expect(activeFilters(parseListState('?col=tasks&q=only'), naming)).toEqual([]);
  });

  it('encodes values that would clash with the separators', () => {
    const state = parseListState('?col=tasks&tag=' + encodeURIComponent('a:b=c'));
    const [filter] = activeFilters(state, naming);
    expect(filter.key).toBe('tag:a%3Ab%3Dc');
    expect(removeFilter(state, filter.key).tags).toEqual([]);
  });

  // 语义条件：地址栏里是“<种类>.<目标>=1”，前三种的目标是关系“<类型>.<字段>”，unmet 只写类型。
  // 它们和普通结构条件分开存：结构条件照常发给引擎，语义条件由协调层算成编号集。
  it('round-trips every semantic condition apart from the structural ones, the value not looked at', () => {
    const state = parseListState('?col=requirements&unreferenced.task.requirement=1&unsourced.task.requirement=1&in.state=draft');
    expect(state.semantic).toEqual([
      { kind: 'unreferenced', target: 'task.requirement' },
      { kind: 'unsourced', target: 'task.requirement' },
    ]);
    expect(state.conditions).toEqual([{ field: 'state', values: ['draft'], unset: false, other: false, from: '', to: '' }]);
    // 拼回去：结构条件在前，语义条件按写的顺序排在后面。
    expect(buildSearch(state)).toBe('?col=requirements&in.state=draft&unreferenced.task.requirement=1&unsourced.task.requirement=1');
    // 写两次只算一个；值不是 1 也算。
    expect(parseListState('?col=x&unreferenced.task.requirement=1&unreferenced.task.requirement=0').semantic).toHaveLength(1);
    // 筛选参数里没有它们：引擎不解释判断，列表状态换成 Query 时它们不进条件。
    const query = filterParams(state);
    expect(query.has('unreferenced.task.requirement')).toBe(false);
    expect(query.has('unsourced.task.requirement')).toBe(false);
    expect(query.has('in.state')).toBe(true);
    // unreached 写在关系上，unmet 只写类型。
    const judged = parseListState('?col=milestones&unreached.criterion.milestone=1&unmet.criterion=1');
    expect(judged.semantic).toEqual([
      { kind: 'unreached', target: 'criterion.milestone' },
      { kind: 'unmet', target: 'criterion' },
    ]);
    expect(buildSearch(judged)).toBe('?col=milestones&unreached.criterion.milestone=1&unmet.criterion=1');
    // 剩下的四种也走同一条路：阻塞、成环、重合落在持有方，还没做完落在被指向的那一头；地址栏里都写关系。
    const more = parseListState('?col=tasks&blocked.task.depends=1&pending.report.affects=1&cycle.task.depends=1&overlap.review.target=1&uncovered.task.requirement=1');
    expect(more.semantic).toEqual([
      { kind: 'blocked', target: 'task.depends' },
      { kind: 'pending', target: 'report.affects' },
      { kind: 'cycle', target: 'task.depends' },
      { kind: 'overlap', target: 'review.target' },
    ]);
    expect(buildSearch(more)).toBe('?col=tasks&blocked.task.depends=1&pending.report.affects=1&cycle.task.depends=1&overlap.review.target=1');
    // 没有目标的前缀不算；旧的 uncovered 也不认。
    expect(parseListState('?col=x&unmet.=1').semantic).toEqual([]);
    expect(parseListState('?col=x&uncovered.task.requirement=1').semantic).toEqual([]);
  });

  it('toggles a judgment filter from the panel on and off, and removes it with the chip key', () => {
    const plain = parseListState('?col=tasks&in.state=todo');
    const added = toggleSemantic(plain, { kind: 'blocked', target: 'task.depends' });
    expect(added.semantic).toEqual([{ kind: 'blocked', target: 'task.depends' }]);
    expect(buildSearch(added)).toBe('?col=tasks&in.state=todo&blocked.task.depends=1');
    // 点一下去掉；原来的状态对象不动。
    expect(toggleSemantic(added, { kind: 'blocked', target: 'task.depends' }).semantic).toEqual([]);
    expect(plain.semantic).toEqual([]);
    // 片上的键和 removeFilter 是同一套：筛选条收着的时候点掉那枚片，走的也是它。
    const chip = activeFilters(added, naming).find((item) => item.key.startsWith('semantic:'))!;
    expect(chip).toEqual({ key: 'semantic:blocked:task.depends', text: '阻塞：task.depends' });
    expect(removeFilter(added, chip.key).semantic).toEqual([]);
    // 同一条关系的两个不同种类各是一枚片。
    const both = toggleSemantic(added, { kind: 'cycle', target: 'task.depends' });
    expect(buildSearch(both)).toBe('?col=tasks&in.state=todo&blocked.task.depends=1&cycle.task.depends=1');
  });

  it('counts a semantic condition as a filter and clears it with the rest', () => {
    const state = parseListState('?col=x&unmet.criterion=1');
    expect(hasFilters(state)).toBe(true);
    expect(hasFilters(parseListState('?col=x'))).toBe(false);
    expect(clearFilters(state).semantic).toEqual([]);
    // 克隆带上一份，改动原件不影响副本。
    const copy = clone(state);
    copy.semantic.push({ kind: 'unreferenced', target: 'task.requirement' });
    expect(state.semantic).toHaveLength(1);
  });

  it('lists each semantic condition as one chip and removes it alone', () => {
    const state = parseListState('?col=requirements&unreferenced.task.requirement=1&in.state=draft&page=2');
    const chips = activeFilters(state, naming);
    const chip = chips.find((item) => item.key.startsWith('semantic:'))!;
    expect(chip).toEqual({ key: 'semantic:unreferenced:task.requirement', text: '没有被task.requirement指向' });
    expect(chips.map((item) => item.key)).toEqual(['in:state=draft', chip.key]);
    const removed = removeFilter(state, chip.key);
    expect(removed.semantic).toEqual([]);
    expect(removed.conditions.map((item) => item.field)).toEqual(['state']);
    expect(removed.page).toBe(1);
    expect(buildSearch(removed)).toBe('?col=requirements&in.state=draft');
    // 同一条关系上既看没被指向又看没到：两枚标签，各去各的。
    const both = parseListState('?col=milestones&unreferenced.criterion.milestone=1&unreached.criterion.milestone=1');
    expect(activeFilters(both, naming)).toEqual([
      { key: 'semantic:unreferenced:criterion.milestone', text: '没有被criterion.milestone指向' },
      { key: 'semantic:unreached:criterion.milestone', text: '没到：criterion.milestone' },
    ]);
    const kept = removeFilter(both, 'semantic:unreached:criterion.milestone');
    expect(kept.semantic).toEqual([{ kind: 'unreferenced', target: 'criterion.milestone' }]);
    expect(buildSearch(kept)).toBe('?col=milestones&unreferenced.criterion.milestone=1');
    // 无来源的标签说清是哪个类型的哪个字段。
    const unsourced = parseListState('?col=tasks&unsourced.task.requirement=1');
    expect(activeFilters(unsourced, naming)).toEqual([{ key: 'semantic:unsourced:task.requirement', text: 'task.requirement没有来源' }]);
    const unmet = parseListState('?col=criteria&unmet.criterion=1&page=2');
    expect(activeFilters(unmet, naming)).toEqual([{ key: 'semantic:unmet:criterion', text: '不满足：criterion' }]);
    expect(buildSearch(removeFilter(unmet, 'semantic:unmet:criterion'))).toBe('?col=criteria');
  });

  // 相对日期条件：地址栏里是“<关键字>.<字段>=1”，和语义条件同形。发给引擎之前按当天的日期展开成区间。
  it('round-trips relative date keywords as keywords, and never sends them to the engine', () => {
    const state = parseListState('?col=tasks&overdue.due=1&in.state=todo&month.start=1');
    expect(state.relative).toEqual([
      { kind: 'overdue', field: 'due' },
      { kind: 'month', field: 'start' },
    ]);
    expect(buildSearch(state)).toBe('?col=tasks&in.state=todo&overdue.due=1&month.start=1');
    // 同一个字段写了两条只留第一条；没有字段的前缀不算。
    expect(parseListState('?col=x&week.due=1&today.due=1').relative).toEqual([{ kind: 'week', field: 'due' }]);
    expect(parseListState('?col=x&week.=1').relative).toEqual([]);
    const query = filterParams(state);
    expect(query.has('overdue.due')).toBe(false);
    expect(query.has('to.due')).toBe(false);
    expect(query.get('in.state')).toBe('todo');
  });

  it('expands each keyword into the range it means on the given day', () => {
    const state = parseListState('?col=tasks&overdue.due=1&week.start=1&month.end=1&today.built=1&in.state=todo');
    const expanded = expandRelative(state, '2026-12-31');
    expect(expanded.conditions).toEqual([
      { field: 'state', values: ['todo'], unset: false, other: false, from: '', to: '' },
      { field: 'due', values: [], unset: false, other: false, from: '', to: '2026-12-30' },
      { field: 'start', values: [], unset: false, other: false, from: '2026-12-31', to: '2027-01-06' },
      { field: 'end', values: [], unset: false, other: false, from: '2026-12-01', to: '2026-12-31' },
      { field: 'built', values: [], unset: false, other: false, from: '2026-12-31', to: '2026-12-31' },
    ]);
    expect(expanded.relative).toEqual([]);
    const query = filterParams(expanded);
    expect(query.get('to.due')).toBe('2026-12-30');
    expect(query.has('from.due')).toBe(false);
    expect(query.get('from.start')).toBe('2026-12-31');
    expect(query.get('to.start')).toBe('2027-01-06');
    expect(query.get('from.end')).toBe('2026-12-01');
    expect(query.get('to.end')).toBe('2026-12-31');
    // 过了一天再展开，区间跟着走；原状态不动，地址栏照旧写关键字。
    const tomorrow = expandRelative(state, '2027-01-01');
    expect(filterParams(tomorrow).get('to.due')).toBe('2026-12-31');
    expect(filterParams(tomorrow).get('to.start')).toBe('2027-01-07');
    expect(state.relative).toHaveLength(4);
    expect(buildSearch(state)).toBe(
      '?col=tasks&in.state=todo&overdue.due=1&week.start=1&month.end=1&today.built=1',
    );
    // 没有相对条件时就是原来的那个对象。
    const plain = parseListState('?col=tasks&in.state=todo');
    expect(expandRelative(plain, '2026-12-31')).toBe(plain);
  });

  it('lets the keyword win over a typed range on the same field when the address carries both', () => {
    // 界面上点和手填互相替换（下面两个用例），两条并存只可能是手写的地址。
    const state = parseListState('?col=tasks&overdue.due=1&from.due=2026-01-01&in.state=todo&in.state=doing');
    const expanded = expandRelative(state, '2026-12-31');
    expect(expanded.conditions).toEqual([
      { field: 'due', values: [], unset: false, other: false, from: '', to: '2026-12-30' },
      // 别的字段上的条件原样留着。
      { field: 'state', values: ['todo', 'doing'], unset: false, other: false, from: '', to: '' },
    ]);
  });

  it('toggles a keyword chip on and off, one keyword per field, replacing the typed range', () => {
    const plain = parseListState('?col=tasks&in.state=todo&from.due=2026-01-01&page=3');
    const added = toggleRelative(plain, { kind: 'overdue', field: 'due' });
    // 点关键字：手填的区间去掉，同一个区间的两样写法只留看得见的那一份。
    expect(added.conditions.map((item) => item.field)).toEqual(['state']);
    expect(added.relative).toEqual([{ kind: 'overdue', field: 'due' }]);
    expect(added.page).toBe(1);
    expect(buildSearch(added)).toBe('?col=tasks&in.state=todo&overdue.due=1');
    // 原来的状态对象不动。
    expect(plain.relative).toEqual([]);
    expect(plain.conditions).toHaveLength(2);
    // 同一个字段再点另一个关键字是换过去，不是叠加。
    const switched = toggleRelative(added, { kind: 'week', field: 'due' });
    expect(switched.relative).toEqual([{ kind: 'week', field: 'due' }]);
    // 再点同一个关键字是去掉。
    expect(toggleRelative(switched, { kind: 'week', field: 'due' }).relative).toEqual([]);
    expect(toggleRelative(switched, { kind: 'week', field: 'due' }).conditions.map((item) => item.field)).toEqual(['state']);
    // 别的字段上的关键字各管各的。
    const two = toggleRelative(added, { kind: 'month', field: 'start' });
    expect(two.relative).toEqual([
      { kind: 'overdue', field: 'due' },
      { kind: 'month', field: 'start' },
    ]);
  });

  it('drops the keyword when a range is typed on the same field', () => {
    const state = parseListState('?col=tasks&overdue.due=1&month.start=1&in.state=todo');
    const typed = setCondition(state, 'due', { to: '2027-02-01' });
    expect(typed.relative).toEqual([{ kind: 'month', field: 'start' }]);
    expect(typed.conditions.map((item) => [item.field, item.to])).toEqual([
      ['state', ''],
      ['due', '2027-02-01'],
    ]);
    expect(buildSearch(typed)).toBe('?col=tasks&in.state=todo&to.due=2027-02-01&month.start=1');
    // 改同一个字段上别的条件不动关键字：区间才是关键字说的那件事。
    const unset = setCondition(state, 'due', { unset: true });
    expect(unset.relative).toEqual(state.relative);
    expect(buildSearch(unset)).toBe('?col=tasks&in.state=todo&unset.due=1&overdue.due=1&month.start=1');
    // 把区间清空也算手填：关键字已经去掉，区间也是空的，这个字段上就什么条件都不剩了。
    expect(setCondition(state, 'due', { from: '' }).conditions.map((item) => item.field)).toEqual(['state']);
  });

  it('lists each keyword as one chip and removes it alone', () => {
    const state = parseListState('?col=tasks&overdue.due=1&in.state=todo&week.start=1&page=2');
    const chips = activeFilters(state, naming);
    expect(chips).toEqual([
      { key: 'in:state=todo', text: 'STATE：state=todo' },
      { key: 'relative:overdue:due', text: 'DUE：逾期' },
      { key: 'relative:week:start', text: 'START：7 天内' },
    ]);
    const removed = removeFilter(state, 'relative:overdue:due');
    expect(removed.relative).toEqual([{ kind: 'week', field: 'start' }]);
    expect(removed.conditions.map((item) => item.field)).toEqual(['state']);
    expect(removed.page).toBe(1);
    expect(buildSearch(removed)).toBe('?col=tasks&in.state=todo&week.start=1');
  });

  it('counts a keyword as a filter, clears it with the rest, and copies it on clone', () => {
    const state = parseListState('?col=x&today.due=1');
    expect(hasFilters(state)).toBe(true);
    expect(clearFilters(state).relative).toEqual([]);
    const copy = clone(state);
    copy.relative.push({ kind: 'month', field: 'due' });
    expect(state.relative).toHaveLength(1);
  });

  it('removes one condition and keeps the rest', () => {
    const search = '?col=tasks&tag=a&tag=b&in.state=todo&in.state=doing&unset.due=1&from.due=2026-01-01&folder=sub&page=3';
    const state = parseListState(search);
    expect(removeFilter(state, 'tag:a').tags).toEqual(['b']);
    expect(removeFilter(state, 'in:state=doing').conditions).toEqual([
      { field: 'state', values: ['todo'], unset: false, other: false, from: '', to: '' },
      { field: 'due', values: [], unset: true, other: false, from: '2026-01-01', to: '' },
    ]);
    // 只去掉那一种条件，同一个字段上的别的条件留着。
    expect(removeFilter(state, 'unset:due').conditions[1]).toMatchObject({ field: 'due', unset: false, from: '2026-01-01' });
    expect(removeFilter(state, 'range:due').conditions[1]).toMatchObject({ field: 'due', unset: true, from: '', to: '' });
    // 去掉之后字段上什么条件都不剩了，整条消失。
    const onlyUnset = parseListState('?col=tasks&unset.due=1&in.state=todo');
    expect(removeFilter(onlyUnset, 'unset:due').conditions.map((item) => item.field)).toEqual(['state']);
    const onlyOther = parseListState('?col=tasks&other.state=1&tag=a');
    expect(removeFilter(onlyOther, 'other:state').conditions).toEqual([]);
    expect(removeFilter(onlyOther, 'other:state').tags).toEqual(['a']);
    const noFolder = removeFilter(state, 'folder');
    expect(noFolder.folder).toBeUndefined();
    expect(noFolder.page).toBe(1);
    expect(removeFilter(state, 'tag:a').conditions).toEqual(state.conditions);
  });
});

describe('view switching', () => {
  it('drops the condition on the board field only', () => {
    const state = parseListState('?col=tasks&q=x&in.state=todo&in.priority=high&tag=a');
    const without = withoutCondition(state, 'state');
    expect(without.conditions.map((item) => item.field)).toEqual(['priority']);
    expect(without.tags).toEqual(['a']);
    expect(without.q).toBe('x');
    expect(withoutCondition(without, 'state')).toBe(without);
  });

  it('keeps the sort but clears the page and the grouped condition when entering a board', () => {
    const state = parseListState('?col=tasks&view=board&in.state=todo&unset.state=1&other.state=1&sort=-due&page=4');
    const board = toBoardState(state, 'state');
    expect(board.conditions).toEqual([]);
    expect(board.sort).toEqual([{ field: 'due', descending: true }]);
    expect(board.page).toBe(1);
    expect(board.view).toBe('board');
  });

  it('clears the folder and the page when entering a tree, and keeps the rest', () => {
    const state = parseListState('?col=tasks&view=tree&q=x&in.state=todo&folder=a&page=3');
    const tree = toTreeState(state);
    expect(tree.folder).toBeUndefined();
    expect(tree.conditions).toEqual([{ field: 'state', values: ['todo'], unset: false, other: false, from: '', to: '' }]);
    expect(tree.q).toBe('x');
    expect(tree.page).toBe(1);
    expect(tree.view).toBe('tree');
  });

  it('asks for one level of the tree at a time', () => {
    const base = parseListState('?col=tasks&q=x&in.state=todo&folder=stale');
    const nested = folderState(base, 'R-0002/R-0005');
    expect(nested.folder).toBe('R-0002/R-0005');
    expect(filterParams(nested).get('folder')).toBe('R-0002/R-0005');
    expect(filterParams(nested).has('unset.folder')).toBe(false);

    // 集合根：没有子文件夹的文档。关键字和其余条件都带着。
    const root = folderState(base, null);
    expect(root.folder).toBeUndefined();
    const query = filterParams(root);
    expect(query.get('unset.folder')).toBe('1');
    expect(query.has('folder')).toBe(false);
    expect(query.get('q')).toBe('x');
    expect(query.get('in.state')).toBe('todo');

    // 换一层时，上一层的根条件不留着。
    expect(folderState(root, 'R-0002').conditions.map((item) => item.field)).toEqual(['state']);
  });

  it('sets the requested view without touching anything else', () => {
    const state = parseListState('?col=tasks&in.state=todo&page=2');
    const next = withView(state, 'board');
    expect(next.view).toBe('board');
    expect(next.page).toBe(2);
    expect(withView(state, undefined).view).toBeUndefined();
  });
});

// 集合是范围的取值之一，不是页面的默认值：地址里不写 col 就是全库。
describe('a scope without a collection', () => {
  it('leaves the collection out of the state and of the address', () => {
    const state = parseListState('?view=table&q=x&in.state=todo');
    expect(state.collection).toBeUndefined();
    expect(state.view).toBe('table');
    expect(buildSearch(state)).toBe('?view=table&q=x&in.state=todo');
    // 空的 col 当没写。
    expect(parseListState('?col=&q=x').collection).toBeUndefined();
    expect(buildSearch(parseListState('?col=&q=x'))).toBe('?q=x');
  });
});

// 关系上的展开当筛选：地址栏里是 points.<关系>=<编号>（这篇指向谁）和 pointing.<关系>=<编号>（谁指向这篇）。
describe('an expansion as a filter', () => {
  const naming: FilterNaming = {
    group: (field) => field,
    value: (field, value) => `${field}=${value}`,
    unset: '未设置',
    other: '其他',
    pair: (label, value) => `${label}：${value}`,
    range: (field, from, to) => `${field}：${from || '…'} 至 ${to || '…'}`,
    semantic: {
      unreferenced: () => '',
      unsourced: () => '',
      unreached: () => '',
      unmet: () => '',
      blocked: () => '',
      pending: () => '',
      cycle: () => '',
      overlap: () => '',
    },
    relative: { overdue: '', today: '', week: '', month: '' },
    expansion: (relation, direction, target) => `${relation}：${direction === 'forward' ? `${target} 指向的` : `指向 ${target} 的`}`,
  };

  it('round-trips both sides of one relation, pointed first', () => {
    const search = '?col=tasks&points.task.depends=T-0001&pointing.task.depends=T-0002';
    const state = parseListState(search);
    expect(state.expansion).toEqual({ relation: 'task.depends', forward: ['T-0001'], reverse: ['T-0002'] });
    expect(buildSearch(state)).toBe(search);
    // 同一个编号写两遍只算一个；值里有分隔符也照样编解码。
    const dup = parseListState('?points.a.b=X&points.a.b=X');
    expect(dup.expansion).toEqual({ relation: 'a.b', forward: ['X'], reverse: [] });
    expect(buildSearch(dup)).toBe('?points.a.b=X');
  });

  it('keeps the first relation and ignores a different one; the prefixes do not clash with the range keys', () => {
    // from.<字段> 仍是区间的起点：c.d 不是一个关系，是一条普通条件。
    const state = parseListState('?points.a.b=X&from.c.d=Y&points.e.f=Z&from.due=2026-01-01');
    expect(state.expansion).toEqual({ relation: 'a.b', forward: ['X'], reverse: [] });
    expect(state.conditions).toEqual([
      { field: 'c.d', values: [], unset: false, other: false, from: 'Y', to: '' },
      { field: 'due', values: [], unset: false, other: false, from: '2026-01-01', to: '' },
    ]);
    // 拼回去按固定的顺序：条件在前，展开在后。
    expect(buildSearch(state)).toBe('?from.c.d=Y&from.due=2026-01-01&points.a.b=X');
  });

  it('counts as a filter, clears with the rest, and is copied on clone', () => {
    const state = parseListState('?pointing.task.project=P-0001');
    expect(hasFilters(state)).toBe(true);
    expect(clearFilters(state).expansion).toBeUndefined();
    const copy = clone(state);
    copy.expansion!.forward.push('P-0002');
    expect(state.expansion!.forward).toEqual([]);
  });

  it('lists each side as chips and removes one side alone', () => {
    const state = parseListState('?points.task.depends=T-0001&pointing.task.depends=T-0002&pointing.task.depends=T-0003');
    expect(activeFilters(state, naming).map((item) => item.key)).toEqual([
      'points:task.depends=T-0001',
      'pointing:task.depends=T-0002',
      'pointing:task.depends=T-0003',
    ]);
    expect(activeFilters(state, naming)[1].text).toBe('task.depends：指向 T-0002 的');
    // 去掉一片：那一头的那个编号没了，别的照旧；两头都空了整条展开就没有了。
    const one = removeFilter(state, 'pointing:task.depends=T-0002');
    expect(one.expansion).toEqual({ relation: 'task.depends', forward: ['T-0001'], reverse: ['T-0003'] });
    const two = removeFilter(one, 'points:task.depends=T-0001');
    expect(two.expansion).toEqual({ relation: 'task.depends', forward: [], reverse: ['T-0003'] });
    expect(removeFilter(two, 'pointing:task.depends=T-0003').expansion).toBeUndefined();
    expect(removeFilter(state, 'pointing:task.other=T-0002').expansion).toEqual(state.expansion);
  });

  it('is replaced whole by withExpansion, which resets the page', () => {
    const base = parseListState('?col=tasks&page=3&points.a.b=X');
    const next = withExpansion(base, 'c.d', { forward: ['Y'], reverse: ['Z'] });
    expect(next.expansion).toEqual({ relation: 'c.d', forward: ['Y'], reverse: ['Z'] });
    expect(next.page).toBe(1);
    expect(base.expansion).toEqual({ relation: 'a.b', forward: ['X'], reverse: [] });
    expect(withExpansion(base, 'c.d', {}).expansion).toBeUndefined();
  });
});

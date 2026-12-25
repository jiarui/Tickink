import { describe, expect, it } from 'vitest';
import {
  activeFilters,
  buildQuery,
  buildSearch,
  clearFilters,
  hasFilters,
  parseListState,
  removeFilter,
  setCondition,
  toBoardState,
  toTreeState,
  folderState,
  toggleValue,
  withDefaultSort,
  withPage,
  withSort,
  withView,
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

  it('builds the API query with the collection name', () => {
    const state = parseListState('?col=tasks&tag=x&page=2');
    const query = buildQuery(state);
    expect(query.get('name')).toBe('tasks');
    expect(query.getAll('tag')).toEqual(['x']);
    expect(query.get('page')).toBe('2');
    expect(query.has('col')).toBe(false);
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
    unreferenced: (relation) => `没有被${relation}指向`,
    unreached: (relation) => `没到：${relation}`,
    unmet: (type) => `不满足：${type}`,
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

  it('round-trips an unreferenced relation: the field is the relation, the value is not looked at', () => {
    const search = '?col=requirements&unreferenced.task.requirement=1&in.state=draft';
    const state = parseListState(search);
    expect(state.conditions).toEqual([
      { field: 'task.requirement', values: [], unset: false, other: false, from: '', to: '', unreferenced: true },
      { field: 'state', values: ['draft'], unset: false, other: false, from: '', to: '' },
    ]);
    expect(buildSearch(state)).toBe(search);
    // 写两次只算一个；值不是 1 也算。
    expect(parseListState('?col=x&unreferenced.task.requirement=1&unreferenced.task.requirement=0').conditions).toHaveLength(1);
    // 没有这种条件的字段上不写这一项，地址栏和接口查询里也就没有这个参数。
    expect(buildQuery(parseListState('?col=x&in.state=draft')).has('unreferenced.state')).toBe(false);
    // 旧的 uncovered 条件没有了：地址栏里留着它也不再筛掉任何文档，和引擎认不认这个参数一样。
    expect(parseListState('?col=x&uncovered.task.requirement=1').conditions).toEqual([]);
  });

  it('lists an unreferenced condition as one chip and removes it alone', () => {
    const state = parseListState('?col=requirements&unreferenced.task.requirement=1&in.state=draft&page=2');
    const [chip, other] = activeFilters(state, naming);
    expect(chip).toEqual({ key: 'unreferenced:task.requirement', text: '没有被task.requirement指向' });
    expect(other.key).toBe('in:state=draft');
    const removed = removeFilter(state, chip.key);
    expect(removed.conditions.map((item) => item.field)).toEqual(['state']);
    expect(removed.page).toBe(1);
    expect(buildSearch(removed)).toBe('?col=requirements&in.state=draft');
  });

  it('round-trips the two judgment conditions: unreached is written on a relation, unmet on a type alone', () => {
    const search = '?col=milestones&unreached.criterion.milestone=1';
    const state = parseListState(search);
    expect(state.conditions).toEqual([
      { field: 'criterion.milestone', values: [], unset: false, other: false, from: '', to: '', unreached: true },
    ]);
    expect(buildSearch(state)).toBe(search);
    expect(buildQuery(state).get('unreached.criterion.milestone')).toBe('1');
    const unmet = parseListState('?col=criteria&unmet.criterion=1&in.state=active');
    expect(unmet.conditions).toEqual([
      { field: 'criterion', values: [], unset: false, other: false, from: '', to: '', unmet: true },
      { field: 'state', values: ['active'], unset: false, other: false, from: '', to: '' },
    ]);
    expect(buildSearch(unmet)).toBe('?col=criteria&unmet.criterion=1&in.state=active');
    // 别的条件上不写这两项。
    expect(buildQuery(parseListState('?col=x&in.state=draft')).has('unmet.state')).toBe(false);
  });

  it('lists each of them as one chip and removes it alone', () => {
    // 同一条关系上既看没被指向又看没到：落在同一条上，各是一枚标签。
    const both = parseListState('?col=milestones&unreferenced.criterion.milestone=1&unreached.criterion.milestone=1');
    expect(both.conditions).toHaveLength(1);
    expect(activeFilters(both, naming).map((item) => item.key)).toEqual([
      'unreferenced:criterion.milestone',
      'unreached:criterion.milestone',
    ]);
    const kept = removeFilter(both, 'unreached:criterion.milestone');
    expect(kept.conditions[0]).toMatchObject({ field: 'criterion.milestone', unreferenced: true, unreached: false });
    expect(buildSearch(kept)).toBe('?col=milestones&unreferenced.criterion.milestone=1');

    const unmet = parseListState('?col=criteria&unmet.criterion=1&page=2');
    expect(activeFilters(unmet, naming)).toEqual([{ key: 'unmet:criterion', text: '不满足：criterion' }]);
    const removed = removeFilter(unmet, 'unmet:criterion');
    expect(removed.conditions).toEqual([]);
    expect(buildSearch(removed)).toBe('?col=criteria');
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
    expect(buildQuery(nested).get('folder')).toBe('R-0002/R-0005');
    expect(buildQuery(nested).has('unset.folder')).toBe(false);

    // 集合根：没有子文件夹的文档。关键字和其余条件都带着。
    const root = folderState(base, null);
    expect(root.folder).toBeUndefined();
    const query = buildQuery(root);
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

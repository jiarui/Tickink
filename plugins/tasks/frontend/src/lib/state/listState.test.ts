import { describe, expect, it } from 'vitest';
import {
  buildQuery,
  buildSearch,
  clearFilters,
  hasFilters,
  parseListState,
  setCondition,
  toggleValue,
  toBoardState,
  withPage,
  withSort,
  withView,
  withoutCondition,
} from './listState';

describe('list state and the address bar', () => {
  it('round-trips a full state', () => {
    const search =
      '?col=tasks&view=list&q=%E7%99%BB%E5%BD%95&tag=a&tag=b' +
      '&in.state=todo&in.state=doing&unset.due=1&from.due=2026-01-01&to.due=2026-12-31' +
      '&folder=%E5%AE%98%E7%BD%91%E6%94%B9%E7%89%88&sort=-updated&sort=id&page=3';
    const state = parseListState(search);
    expect(state.collection).toBe('tasks');
    expect(state.q).toBe('登录');
    expect(state.tags).toEqual(['a', 'b']);
    expect(state.conditions).toEqual([
      { field: 'state', values: ['todo', 'doing'], unset: false, from: '', to: '' },
      { field: 'due', values: [], unset: true, from: '2026-01-01', to: '2026-12-31' },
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

  it('clears sort, page and the grouped condition when entering a board', () => {
    const state = parseListState('?col=tasks&col=x&view=board&in.state=todo&unset.state=1&sort=-due&page=4');
    const board = toBoardState(state, 'state');
    expect(board.conditions).toEqual([]);
    expect(board.sort).toEqual([]);
    expect(board.page).toBe(1);
    expect(board.view).toBe('board');
  });

  it('sets the requested view without touching anything else', () => {
    const state = parseListState('?col=tasks&in.state=todo&page=2');
    const next = withView(state, 'board');
    expect(next.view).toBe('board');
    expect(next.page).toBe(2);
    expect(withView(state, undefined).view).toBeUndefined();
  });
});

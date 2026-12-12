import { describe, expect, it } from 'vitest';
import type { DocSummary, Facets, FieldValue, TypeDef } from '../api/types';
import type { KanbanView } from '../views/config';
import { parseListState } from '../state/listState';
import {
  boardColumns,
  canDrag,
  columnSpecs,
  columnState,
  columnTitle,
  facetCount,
  outOfRange,
  planMove,
  unsetKey,
} from './board';

function doc(id: string, fields: Record<string, FieldValue> = {}, patch: Partial<DocSummary> = {}): DocSummary {
  return {
    id,
    rev: 'r-' + id,
    collection: 'tasks',
    folder: '',
    path: 'tasks/' + id + '.md',
    type: 'task',
    title: id,
    tags: [],
    fields,
    editable: true,
    configError: false,
    hasErrors: false,
    issues: [],
    ...patch,
  };
}

const view: KanbanView = {
  type: 'kanban',
  id: 'board',
  name: 'Board',
  groupBy: 'state',
  order: ['todo', 'doing', null],
  show: [],
  sort: [],
};

const type: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    {
      name: 'state',
      type: 'enum',
      required: false,
      label: 'State',
      values: ['todo', 'doing'],
      labels: { todo: '待办', doing: '进行中' },
    },
  ],
};

function column(items: DocSummary[], total = items.length) {
  return { items, total, loading: false, error: null };
}

describe('board columns', () => {
  it('uses the normalized order and the unset key', () => {
    expect(columnSpecs(view)).toEqual([
      { key: 'todo', value: 'todo' },
      { key: 'doing', value: 'doing' },
      { key: unsetKey, value: null },
    ]);
  });

  it('titles a column with the label, the raw value, or the unset text', () => {
    expect(columnTitle(view, 'doing', type, '未设置')).toBe('进行中');
    expect(columnTitle(view, 'other', type, '未设置')).toBe('other');
    expect(columnTitle(view, null, type, '未设置')).toBe('未设置');
  });

  it('asks for one value per column and replaces a stale condition on the same field', () => {
    const base = parseListState('?col=tasks&tag=x&in.state=done&sort=-due&page=3');
    const state = columnState(base, 'state', 'todo');
    expect(state.page).toBe(1);
    expect(state.conditions).toEqual([{ field: 'state', values: ['todo'], unset: false, from: '', to: '' }]);
    expect(state.tags).toEqual(['x']);
    expect(state.sort).toEqual([{ field: 'due', descending: true }]);
  });

  it('uses unset instead of an empty value for the unset column', () => {
    const state = columnState(parseListState('?col=tasks'), 'state', null);
    expect(state.conditions[0]).toMatchObject({ field: 'state', values: [], unset: true });
  });
});

describe('planning a move', () => {
  it('writes the target value, or null for the unset column', () => {
    expect(planMove(view, doc('T-1', { state: 'todo' }), 'doing')).toEqual({ state: 'doing' });
    expect(planMove(view, doc('T-1', { state: 'todo' }), null)).toEqual({ state: null });
  });

  it('does nothing when the card is already in that column', () => {
    expect(planMove(view, doc('T-1', { state: 'todo' }), 'todo')).toBeNull();
    expect(planMove(view, doc('T-1', {}), null)).toBeNull();
  });

  it('treats a missing key and the unset column as the same place', () => {
    expect(planMove(view, doc('T-1', {}), 'todo')).toEqual({ state: 'todo' });
  });
});

describe('snapshot with pending moves', () => {
  const snapshot = {
    todo: column([doc('T-1', { state: 'todo' }), doc('T-2', { state: 'todo' })], 2),
    doing: column([doc('T-3', { state: 'doing' })], 1),
    [unsetKey]: column([], 0),
  };

  it('moves the card and both counts without touching the snapshot', () => {
    const moved = { 'T-1': { from: 'todo', to: 'doing', doc: doc('T-1', { state: 'doing' }) } };
    const columns = boardColumns(view, type, snapshot, moved, '未设置');

    expect(columns[0]).toMatchObject({ key: 'todo', total: 1, more: false });
    expect(columns[0].items.map((item) => item.id)).toEqual(['T-2']);
    expect(columns[1]).toMatchObject({ key: 'doing', total: 2 });
    expect(columns[1].items.map((item) => item.id)).toEqual(['T-3', 'T-1']);
    expect(snapshot.todo.items.map((item) => item.id)).toEqual(['T-1', 'T-2']);
  });

  it('counts each card once across all columns', () => {
    const moved = {
      'T-1': { from: 'todo', to: unsetKey, doc: doc('T-1', {}) },
      'T-2': { from: 'todo', to: 'doing', doc: doc('T-2', { state: 'doing' }) },
    };
    const columns = boardColumns(view, type, snapshot, moved, '未设置');
    expect(columns[0].total).toBe(0);
    expect(columns[1].total).toBe(2);
    expect(columns[2].total).toBe(1);
    expect(columns[2].items.map((item) => item.id)).toEqual(['T-1']);
  });

  it('does not list a card twice when the snapshot already has it', () => {
    const snapshotWithBoth = {
      ...snapshot,
      doing: column([doc('T-3', { state: 'doing' }), doc('T-1', { state: 'doing' })], 2),
    };
    const moved = { 'T-1': { from: 'todo', to: 'doing', doc: doc('T-1', { state: 'doing' }) } };
    const columns = boardColumns(view, type, snapshotWithBoth, moved, '未设置');
    expect(columns[1].items.map((item) => item.id)).toEqual(['T-3', 'T-1']);
  });

  it('marks a column with more cards than the limit', () => {
    const big = { todo: { items: [doc('T-1', { state: 'todo' })], total: 51, loading: false, error: null } };
    const columns = boardColumns(view, type, big, {}, '未设置');
    expect(columns[0].more).toBe(true);
    expect(columns[1].more).toBe(false);
    expect(columns[1].loading).toBe(true);
  });
});

describe('counts from facets', () => {
  const facets: Facets = {
    total: 4,
    tags: [],
    fields: [
      {
        field: 'state',
        values: [
          { value: 'todo', count: 2 },
          { value: 'doing', count: 1 },
        ],
        unset: 1,
      },
    ],
  };

  it('reads a column count, including unset', () => {
    expect(facetCount(facets, 'state', 'todo')).toBe(2);
    expect(facetCount(facets, 'state', 'doing')).toBe(1);
    expect(facetCount(facets, 'state', null)).toBe(1);
    expect(facetCount(facets, 'state', 'done')).toBe(0);
    expect(facetCount(null, 'state', 'todo')).toBe(0);
  });

  it('counts values outside the value list separately', () => {
    const withUnknown: Facets = {
      ...facets,
      fields: [{ field: 'state', values: [{ value: 'todo', count: 2 }, { value: 'blocked', count: 3 }], unset: 0 }],
    };
    expect(outOfRange(withUnknown, type.fields[1])).toEqual({ count: 3, values: ['blocked'] });
    expect(outOfRange(facets, type.fields[1])).toEqual({ count: 0, values: [] });
    expect(outOfRange(null, type.fields[1])).toEqual({ count: 0, values: [] });
  });
});

describe('draggable documents', () => {
  it('refuses read-only, broken and path-id documents', () => {
    expect(canDrag(doc('T-1', { state: 'todo' }))).toBe(true);
    expect(canDrag(doc('T-1', { state: 'todo' }, { editable: false }))).toBe(false);
    expect(canDrag(doc('T-1', { state: 'todo' }, { hasErrors: true }))).toBe(false);
    expect(canDrag(doc('~tasks/a.md', { state: 'todo' }))).toBe(false);
  });
});

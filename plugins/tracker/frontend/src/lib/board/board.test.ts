import { describe, expect, it } from 'vitest';
import type { DocSummary, Facets, FieldValue, TypeDef } from '../api/types';
import type { KanbanView } from '../views/config';
import { parseListState } from '../state/listState';
import {
  boardColumns,
  boardSortOptions,
  canDrag,
  columnSpecs,
  columnState,
  columnTitle,
  columnTone,
  facetCount,
  laneDisplay,
  otherCount,
  otherKey,
  outOfRange,
  planMove,
  visibleLanes,
} from './board';

function doc(id: string, fields: Record<string, FieldValue> = {}, patch: Partial<DocSummary> = {}): DocSummary {
  const numbered = !id.startsWith('~');
  return {
    id,
    number: numbered ? id : '',
    canHaveChildren: numbered,
    childFolder: numbered ? id : '',
    parentNumber: '',
    rev: 'r-' + id,
    collection: 'tasks',
    folder: '',
    path: 'tasks/' + id + '.md',
    type: 'task',
    title: id,
    tags: [],
    fields,
    editability: 'editable',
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
  colors: {},
  lanes: {},
  other: {},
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

const keys = (columns: { key: string }[]) => columns.map((column) => column.key);

describe('board lanes', () => {
  it('uses the normalized order and the key of the catch-all lane', () => {
    expect(columnSpecs(view)).toEqual([
      { key: 'todo', value: 'todo' },
      { key: 'doing', value: 'doing' },
      { key: otherKey, value: null },
    ]);
  });

  it('titles a lane with its own label, the enum label, the raw value, or the text for “other”', () => {
    expect(columnTitle(view, 'doing', type, '其他')).toBe('进行中');
    expect(columnTitle(view, 'other', type, '其他')).toBe('other');
    expect(columnTitle(view, null, type, '其他')).toBe('其他');

    const named: KanbanView = { ...view, lanes: { todo: { label: '未开始' } }, other: { label: '剩下的' } };
    expect(columnTitle(named, 'todo', type, '其他')).toBe('未开始');
    expect(columnTitle(named, 'doing', type, '其他')).toBe('进行中');
    expect(columnTitle(named, null, type, '其他')).toBe('剩下的');
  });

  it('asks for one value per lane and replaces a stale condition on the same field', () => {
    const base = parseListState('?col=tasks&tag=x&in.state=done&sort=-due&page=3');
    const state = columnState(base, 'state', 'todo');
    expect(state.page).toBe(1);
    expect(state.conditions).toEqual([{ field: 'state', values: ['todo'], unset: false, other: false, from: '', to: '' }]);
    expect(state.tags).toEqual(['x']);
    expect(state.sort).toEqual([{ field: 'due', descending: true }]);
  });

  it('asks for the catch-all condition for “other”, not an empty value', () => {
    const state = columnState(parseListState('?col=tasks'), 'state', null);
    expect(state.conditions).toEqual([{ field: 'state', values: [], unset: false, other: true, from: '', to: '' }]);
  });
});

describe('lane display', () => {
  const snapshot = {
    todo: column([doc('T-1', { state: 'todo' })]),
    doing: column([], 0),
    [otherKey]: column([], 0),
  };

  it('shows value lanes by default and draws “other” only when it has cards', () => {
    expect(laneDisplay(view, 'todo')).toBe('show');
    expect(laneDisplay(view, null)).toBe('auto');
    const columns = boardColumns(view, type, snapshot, {}, '其他');
    expect(keys(visibleLanes(columns))).toEqual(['todo', 'doing']);
    expect(columns.map((column) => column.display)).toEqual(['show', 'show', 'auto']);
  });

  it('draws “other” once it has a card, and keeps drawing a lane whose query failed', () => {
    const withOther = { ...snapshot, [otherKey]: column([doc('T-9', { state: 'blocked' })]) };
    expect(keys(visibleLanes(boardColumns(view, type, withOther, {}, '其他')))).toEqual(['todo', 'doing', otherKey]);

    const failed = { ...snapshot, [otherKey]: { items: [], total: 0, loading: false, error: new Error('x') } };
    expect(keys(visibleLanes(boardColumns(view, type, failed, {}, '其他')))).toEqual(['todo', 'doing', otherKey]);
  });

  it('follows the view configuration lane by lane', () => {
    const custom: KanbanView = {
      ...view,
      lanes: { doing: { display: 'auto' }, todo: { display: 'hidden' } },
      other: { display: 'show' },
    };
    expect(laneDisplay(custom, 'doing')).toBe('auto');
    expect(laneDisplay(custom, 'todo')).toBe('hidden');
    expect(laneDisplay(custom, null)).toBe('show');
    // doing 是 auto 且空着：不画；todo 是 hidden：有卡片也不画。
    expect(keys(visibleLanes(boardColumns(custom, type, snapshot, {}, '其他')))).toEqual([otherKey]);
  });

  it('counts a pending move, so that a lane set to auto appears as soon as a card is on its way', () => {
    const moved = { 'T-1': { from: 'todo', to: otherKey, doc: doc('T-1', {}) } };
    expect(keys(visibleLanes(boardColumns(view, type, snapshot, moved, '其他')))).toEqual(['todo', 'doing', otherKey]);
  });
});

describe('planning a move', () => {
  it('writes the target value, or null for “other”', () => {
    expect(planMove(view, doc('T-1', { state: 'todo' }), 'doing')).toEqual({ state: 'doing' });
    expect(planMove(view, doc('T-1', { state: 'todo' }), null)).toEqual({ state: null });
  });

  it('does nothing when the card is already in that lane', () => {
    expect(planMove(view, doc('T-1', { state: 'todo' }), 'todo')).toBeNull();
    expect(planMove(view, doc('T-1', {}), null)).toBeNull();
  });

  it('treats a missing key and a value outside the value list as cards of “other”', () => {
    expect(planMove(view, doc('T-1', {}), 'todo')).toEqual({ state: 'todo' });
    expect(planMove(view, doc('T-1', { state: 'blocked' }), 'doing')).toEqual({ state: 'doing' });
  });
});

describe('snapshot with pending moves', () => {
  const snapshot = {
    todo: column([doc('T-1', { state: 'todo' }), doc('T-2', { state: 'todo' })], 2),
    doing: column([doc('T-3', { state: 'doing' })], 1),
    [otherKey]: column([], 0),
  };

  it('moves the card and both counts without touching the snapshot', () => {
    const moved = { 'T-1': { from: 'todo', to: 'doing', doc: doc('T-1', { state: 'doing' }) } };
    const columns = boardColumns(view, type, snapshot, moved, '其他');

    expect(columns[0]).toMatchObject({ key: 'todo', total: 1, more: false });
    expect(columns[0].items.map((item) => item.id)).toEqual(['T-2']);
    expect(columns[1]).toMatchObject({ key: 'doing', total: 2 });
    expect(columns[1].items.map((item) => item.id)).toEqual(['T-3', 'T-1']);
    expect(snapshot.todo.items.map((item) => item.id)).toEqual(['T-1', 'T-2']);
  });

  it('counts each card once across all lanes', () => {
    const moved = {
      'T-1': { from: 'todo', to: otherKey, doc: doc('T-1', {}) },
      'T-2': { from: 'todo', to: 'doing', doc: doc('T-2', { state: 'doing' }) },
    };
    const columns = boardColumns(view, type, snapshot, moved, '其他');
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
    const columns = boardColumns(view, type, snapshotWithBoth, moved, '其他');
    expect(columns[1].items.map((item) => item.id)).toEqual(['T-3', 'T-1']);
  });

  it('marks a lane with more cards than the limit', () => {
    const big = { todo: { items: [doc('T-1', { state: 'todo' })], total: 51, loading: false, error: null } };
    const columns = boardColumns(view, type, big, {}, '其他');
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

  it('reads a lane count, including “other”', () => {
    expect(facetCount(facets, 'state', 'todo')).toBe(2);
    expect(facetCount(facets, 'state', 'doing')).toBe(1);
    expect(facetCount(facets, 'state', null, type)).toBe(1);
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

  it('counts “other” as the documents without a value plus those outside the value list', () => {
    const mixed: Facets = {
      ...facets,
      fields: [{ field: 'state', values: [{ value: 'blocked', count: 3 }], unset: 1 }],
    };
    expect(otherCount(mixed, type.fields[1])).toBe(4);
    expect(facetCount(mixed, 'state', null, type)).toBe(4);
    expect(otherCount(facets, type.fields[1])).toBe(1);
    expect(otherCount(null, type.fields[1])).toBe(0);
    expect(otherCount(facets, undefined)).toBe(0);
  });
});

describe('draggable documents', () => {
  it('refuses read-only, broken and path-id documents', () => {
    expect(canDrag(doc('T-1', { state: 'todo' }))).toBe(true);
    expect(canDrag(doc('T-1', { state: 'todo' }, { editability: 'readonly' }))).toBe(false);
    expect(canDrag(doc('T-1', { state: 'todo' }, { editability: 'configError' }))).toBe(false);
    expect(canDrag(doc('T-1', { state: 'todo' }, { hasErrors: true }))).toBe(false);
    expect(canDrag(doc('~tasks/a.md', { state: 'todo' }))).toBe(false);
  });
});

describe('column tones', () => {
  it('takes the tone from the view and falls back to neutral', () => {
    const colored: KanbanView = { ...view, colors: { todo: 'warn' } };
    expect(columnTone(colored, 'todo')).toBe('warn');
    expect(columnTone(colored, 'doing')).toBe('neutral');
    expect(columnTone(colored, null)).toBe('neutral');
    expect(columnTone(view, 'todo')).toBe('neutral');

    const snapshot = { todo: column([]), doing: column([]), [otherKey]: column([]) };
    const columns = boardColumns(colored, type, snapshot, {}, '其他');
    expect(columns.map((item) => item.tone)).toEqual(['warn', 'neutral', 'neutral']);
  });
});

describe('column sorting', () => {
  it('offers the number and every field the engine can sort', () => {
    const full: TypeDef = {
      ...type,
      fields: [
        ...type.fields,
        { name: 'depends', type: 'refs', required: false, label: 'Depends' },
        { name: 'assignee', type: 'strings', required: false, label: 'Assignee' },
        { name: 'updated', type: 'datetime', required: false, label: 'Updated', managed: 'updated' },
      ],
    };
    expect(boardSortOptions(full, { id: 'Number' })).toEqual([
      { field: 'id', label: 'Number' },
      { field: 'title', label: 'Title' },
      { field: 'state', label: 'State' },
      { field: 'updated', label: 'Updated' },
    ]);
    expect(boardSortOptions(null, { id: 'Number' })).toEqual([{ field: 'id', label: 'Number' }]);
  });
});

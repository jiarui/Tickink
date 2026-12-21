import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import { parseViews, pickView, tableViewOf, type ViewConfig } from './config';

const type: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'done'] },
    { name: 'due', type: 'date', required: false, label: 'Due' },
    { name: 'depends', type: 'refs', required: false, label: 'Depends' },
    { name: 'assignee', type: 'strings', required: false, label: 'Assignee' },
  ],
};

const implemented = new Set(['table']);

describe('view configuration', () => {
  it('accepts a table view with localized names and a sort', () => {
    const parsed = parseViews(
      [
        {
          view: 'table',
          id: 'list',
          name: { 'zh-CN': '列表', en: 'List' },
          columns: ['id', 'title', 'due'],
          sort: { by: 'due', dir: 'desc' },
        },
      ],
      type,
      implemented,
      'zh-CN',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({
      id: 'list',
      type: 'table',
      name: '列表',
      columns: ['id', 'title', 'due'],
      sort: [{ field: 'due', descending: true }],
    });
  });

  it('rejects an empty or non-list views value', () => {
    expect(parseViews(undefined, type, implemented, 'en').issues[0].code).toBe('VIEW_LIST_INVALID');
    expect(parseViews([], type, implemented, 'en').issues[0].code).toBe('VIEW_LIST_INVALID');
  });

  it('rejects a view type this presentation does not provide', () => {
    const parsed = parseViews([{ view: 'calendar', id: 'cal' }], type, implemented, 'en');
    expect(parsed.views).toHaveLength(0);
    expect(parsed.issues[0]).toEqual({ code: 'VIEW_UNKNOWN_TYPE', params: { type: 'calendar' } });
  });

  it('rejects invalid and duplicate ids', () => {
    const parsed = parseViews(
      [
        { view: 'table', id: 'List', columns: ['id'] },
        { view: 'table', id: 'list', columns: ['id'] },
        { view: 'table', id: 'list', columns: ['id'] },
      ],
      type,
      implemented,
      'en',
    );
    expect(parsed.views).toHaveLength(1);
    expect(parsed.issues.map((issue) => issue.code)).toEqual(['VIEW_ID_INVALID', 'VIEW_ID_DUPLICATE']);
  });

  it('drops unknown columns but keeps the view', () => {
    const parsed = parseViews(
      [{ view: 'table', id: 'list', columns: ['id', 'nope', 'title'] }],
      type,
      implemented,
      'en',
    );
    expect(parsed.views[0]).toMatchObject({ columns: ['id', 'title'] });
    expect(parsed.issues[0]).toEqual({ code: 'VIEW_COLUMN_UNKNOWN', params: { id: 'list', column: 'nope' } });
  });

  it('rejects sorting by a list field', () => {
    const parsed = parseViews(
      [{ view: 'table', id: 'list', columns: ['id'], sort: { by: 'depends', dir: 'asc' } }],
      type,
      implemented,
      'en',
    );
    expect(parsed.views[0].sort).toEqual([]);
    expect(parsed.issues[0].code).toBe('VIEW_SORT_INVALID');

    // 字符串列表也是列表。
    const strings = parseViews(
      [{ view: 'table', id: 'list', columns: ['id'], sort: { by: 'assignee', dir: 'asc' } }],
      type,
      implemented,
      'en',
    );
    expect(strings.views[0].sort).toEqual([]);
    expect(strings.issues[0].code).toBe('VIEW_SORT_INVALID');
  });

  it('still sorts by an ordinary string field', () => {
    const parsed = parseViews(
      [{ view: 'table', id: 'list', columns: ['id'], sort: { by: 'title', dir: 'desc' } }],
      type,
      implemented,
      'en',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0].sort).toEqual([{ field: 'title', descending: true }]);
  });

  it('accepts a tree view with nothing but an id, and shares the show rules with the board', () => {
    const withTree = new Set([...implemented, 'tree']);
    const bare = parseViews([{ view: 'tree', id: 'tree' }], type, withTree, 'en');
    expect(bare.issues).toEqual([]);
    expect(bare.views[0]).toEqual({ type: 'tree', id: 'tree', name: 'tree', sort: [], show: [] });

    const parsed = parseViews(
      [{ view: 'tree', id: 'tree', name: { 'zh-CN': '树', en: 'Tree' }, show: ['state', 'nope', 'state'], sort: { by: 'id', dir: 'asc' } }],
      type,
      withTree,
      'zh-CN',
    );
    // 认得的留下，认不得的只报不丢视图。
    expect(parsed.views[0]).toEqual({
      type: 'tree',
      id: 'tree',
      name: '树',
      sort: [{ field: 'id', descending: false }],
      show: ['state'],
    });
    expect(parsed.issues).toEqual([{ code: 'VIEW_SHOW_UNKNOWN', params: { id: 'tree', field: 'nope' } }]);

    expect(parseViews([{ view: 'tree', id: 'tree', show: 'state' }], type, withTree, 'en').issues[0].code).toBe(
      'VIEW_SHOW_INVALID',
    );
    // 没有实现树形视图的呈现不认它。
    expect(parseViews([{ view: 'tree', id: 'tree' }], type, implemented, 'en').issues[0].code).toBe('VIEW_UNKNOWN_TYPE');
  });

  it('reads a trace view like a tree view: show and sort, unknown show fields only reported', () => {
    const withTrace = new Set([...implemented, 'trace']);
    const bare = parseViews([{ view: 'trace', id: 'trace' }], type, withTrace, 'en');
    expect(bare.issues).toEqual([]);
    expect(bare.views[0]).toEqual({ type: 'trace', id: 'trace', name: 'trace', sort: [], show: [] });

    const parsed = parseViews(
      [
        {
          view: 'trace',
          id: 'trace',
          name: { 'zh-CN': '追溯', en: 'Trace' },
          show: ['state', 'nope', 'state'],
          sort: { by: 'id', dir: 'asc' },
        },
      ],
      type,
      withTrace,
      'zh-CN',
    );
    expect(parsed.views[0]).toEqual({
      type: 'trace',
      id: 'trace',
      name: '追溯',
      sort: [{ field: 'id', descending: false }],
      show: ['state'],
    });
    expect(parsed.issues).toEqual([{ code: 'VIEW_SHOW_UNKNOWN', params: { id: 'trace', field: 'nope' } }]);
    // 没有实现追溯视图的呈现不认它，也不会把它当成表格。
    expect(parseViews([{ view: 'trace', id: 'trace' }], type, new Set(['table']), 'en').issues[0].code).toBe(
      'VIEW_UNKNOWN_TYPE',
    );
    // 排序的规则同别的视图：引用列表不让排。
    expect(
      parseViews([{ view: 'trace', id: 'trace', sort: { by: 'depends' } }], type, withTrace, 'en').issues[0]?.code,
    ).toBe('VIEW_SORT_INVALID');
  });

  it('falls back to the first view when defaultView is missing', () => {
    const views: ViewConfig[] = [
      { id: 'list', type: 'table', name: 'List', columns: ['id'], sort: [] },
      { id: 'other', type: 'table', name: 'Other', columns: ['id'], sort: [] },
    ];
    expect(pickView(views, 'nope')?.id).toBe('list');
    expect(pickView(views, 'other')?.id).toBe('other');
    expect(pickView(views, 'other', 'list')?.id).toBe('list');
  });

  it('links the board to the first table view, whatever its id', () => {
    const table = (id: string): ViewConfig => ({ id, type: 'table', name: id, columns: ['id'], sort: [] });
    const board: ViewConfig = {
      id: 'board',
      type: 'kanban',
      name: 'Board',
      groupBy: 'state',
      order: [null],
      show: [],
      colors: {},
      lanes: {},
      other: {},
      sort: [],
    };

    // 表格视图不叫 list 时，写死的 view=list 会落到默认视图或者第一个视图，那可能还是看板。
    expect(tableViewOf([board, table('grid'), table('list')])?.id).toBe('grid');
    expect(tableViewOf([board])).toBeUndefined();
    expect(tableViewOf([])).toBeUndefined();
  });
});

const kanbanType: TypeDef = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    { name: 'title', type: 'string', required: true, label: 'Title' },
    { name: 'state', type: 'enum', required: false, label: 'State', values: ['todo', 'doing', 'done'] },
    { name: 'due', type: 'date', required: false, label: 'Due' },
  ],
};

const bothViews = new Set(['table', 'kanban']);

describe('kanban view configuration', () => {
  const base = { view: 'kanban', id: 'board', groupBy: 'state' };

  it('parses groupBy, a full order and the fields shown on cards', () => {
    const parsed = parseViews(
      [{ ...base, order: ['done', null, 'todo', 'doing'], show: ['due'], sort: { by: 'due', dir: 'asc' } }],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0]).toMatchObject({
      type: 'kanban',
      id: 'board',
      groupBy: 'state',
      order: ['done', null, 'todo', 'doing'],
      show: ['due'],
      sort: [{ field: 'due', descending: false }],
    });
  });

  it('appends values missing from order, then the unset column', () => {
    const parsed = parseViews([{ ...base, order: ['doing'] }], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ order: ['doing', 'todo', 'done', null] });
  });

  it('keeps unset where order puts it', () => {
    const parsed = parseViews([{ ...base, order: [null, 'done'] }], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ order: [null, 'done', 'todo', 'doing'] });
  });

  it('defaults to the value list and unset last', () => {
    const parsed = parseViews([base], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ order: ['todo', 'doing', 'done', null], show: [] });
  });

  it('drops the view when groupBy is missing or not an enum field', () => {
    const missing = parseViews([{ view: 'kanban', id: 'board' }], kanbanType, bothViews, 'en');
    expect(missing.views).toHaveLength(0);
    expect(missing.issues.map((issue) => issue.code)).toEqual(['VIEW_GROUPBY_REQUIRED']);

    const notEnum = parseViews([{ ...base, groupBy: 'due' }], kanbanType, bothViews, 'en');
    expect(notEnum.views).toHaveLength(0);
    expect(notEnum.issues[0]).toEqual({ code: 'VIEW_GROUPBY_NOT_ENUM', params: { id: 'board', field: 'due' } });

    const unknown = parseViews([{ ...base, groupBy: 'nope' }], kanbanType, bothViews, 'en');
    expect(unknown.views).toHaveLength(0);
    expect(unknown.issues[0].code).toBe('VIEW_GROUPBY_NOT_ENUM');
  });

  it('drops the view when order is not a list, has an unknown value or repeats one', () => {
    expect(parseViews([{ ...base, order: 'todo' }], kanbanType, bothViews, 'en').issues[0].code).toBe(
      'VIEW_ORDER_INVALID',
    );
    expect(parseViews([{ ...base, order: ['todo', 3] }], kanbanType, bothViews, 'en').issues[0].code).toBe(
      'VIEW_ORDER_INVALID',
    );

    const unknown = parseViews([{ ...base, order: ['todo', 'blocked'] }], kanbanType, bothViews, 'en');
    expect(unknown.views).toHaveLength(0);
    expect(unknown.issues[0]).toEqual({ code: 'VIEW_ORDER_UNKNOWN', params: { id: 'board', value: 'blocked' } });

    const repeated = parseViews([{ ...base, order: ['todo', null, null] }], kanbanType, bothViews, 'en');
    expect(repeated.views).toHaveLength(0);
    expect(repeated.issues[0]).toEqual({ code: 'VIEW_ORDER_DUPLICATE', params: { id: 'board', value: 'null' } });
  });

  it('keeps the view and drops unknown fields from show', () => {
    const parsed = parseViews([{ ...base, show: ['due', 'nope'] }], kanbanType, bothViews, 'en');
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({ show: ['due'] });
    expect(parsed.issues[0]).toEqual({ code: 'VIEW_SHOW_UNKNOWN', params: { id: 'board', field: 'nope' } });

    const broken = parseViews([{ ...base, show: 'due' }], kanbanType, bothViews, 'en');
    expect(broken.views).toHaveLength(1);
    expect(broken.views[0]).toMatchObject({ show: [] });
    expect(broken.issues[0].code).toBe('VIEW_SHOW_INVALID');
  });

  it('ignores columns on a board and does not require them', () => {
    const parsed = parseViews([{ ...base, columns: ['id', 'nope'] }], kanbanType, bothViews, 'en');
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0]).toMatchObject({ type: 'kanban' });
  });

  it('keeps the colors it recognises and reports the rest without dropping the view', () => {
    const parsed = parseViews(
      [{ ...base, colors: { todo: 'neutral', doing: 'warn', done: 'nope', blocked: 'ok', extra: 'danger' } }],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({ colors: { todo: 'neutral', doing: 'warn' } });
    expect(parsed.issues).toEqual([
      { code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: 'done: nope' } },
      { code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: 'blocked: ok' } },
      { code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: 'extra: danger' } },
    ]);

    const notMapping = parseViews([{ ...base, colors: 'warn' }], kanbanType, bothViews, 'en');
    expect(notMapping.views[0]).toMatchObject({ colors: {} });
    expect(notMapping.issues).toEqual([{ code: 'VIEW_COLOR_INVALID', params: { id: 'board', entry: '' } }]);
  });

  it('reads the lane settings and localizes their labels', () => {
    const parsed = parseViews(
      [
        {
          ...base,
          lanes: { done: { display: 'hidden' }, doing: { label: { 'zh-CN': '在做', en: 'In progress' } } },
          other: { display: 'show', label: '剩下' },
        },
      ],
      kanbanType,
      bothViews,
      'zh-CN',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views[0]).toMatchObject({
      lanes: { done: { display: 'hidden' }, doing: { label: '在做' } },
      other: { display: 'show', label: '剩下' },
    });
  });

  it('leaves lanes and other empty when they are not written', () => {
    const parsed = parseViews([base], kanbanType, bothViews, 'en');
    expect(parsed.views[0]).toMatchObject({ lanes: {}, other: {} });
  });

  it('reports lane settings it cannot use and keeps the rest of the view', () => {
    const parsed = parseViews(
      [
        {
          ...base,
          lanes: { done: { display: 'nope', width: 3 }, blocked: { display: 'hidden' }, todo: 'narrow' },
          other: { display: 'sometimes', label: 5 },
        },
      ],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.views).toHaveLength(1);
    expect(parsed.views[0]).toMatchObject({ lanes: { done: {} }, other: {} });
    expect(parsed.issues).toEqual([
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'done', entry: 'display: nope' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'done', entry: 'width' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'blocked', entry: '' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'todo', entry: 'narrow' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'other', entry: 'display: sometimes' } },
      { code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: 'other', entry: 'label: 5' } },
    ]);

    const notMapping = parseViews([{ ...base, lanes: 'done' }], kanbanType, bothViews, 'en');
    expect(notMapping.views[0]).toMatchObject({ lanes: {} });
    expect(notMapping.issues).toEqual([{ code: 'VIEW_LANE_INVALID', params: { id: 'board', lane: '', entry: 'done' } }]);
  });

  it('parses a collection with both views', () => {
    const parsed = parseViews(
      [
        { view: 'table', id: 'list', columns: ['id', 'title'] },
        { ...base, order: ['todo', 'doing', 'done'] },
      ],
      kanbanType,
      bothViews,
      'en',
    );
    expect(parsed.issues).toEqual([]);
    expect(parsed.views.map((view) => view.type)).toEqual(['table', 'kanban']);
  });
});

import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import { parseViews, pickView } from './config';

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
    const parsed = parseViews([{ view: 'kanban', id: 'board', columns: ['id'] }], type, implemented, 'en');
    expect(parsed.views).toHaveLength(0);
    expect(parsed.issues[0]).toEqual({ code: 'VIEW_UNKNOWN_TYPE', params: { type: 'kanban' } });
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
    expect(parsed.views[0].columns).toEqual(['id', 'title']);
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
  });

  it('falls back to the first view when defaultView is missing', () => {
    const views = [
      { id: 'list', type: 'table', name: 'List', columns: ['id'], sort: [] },
      { id: 'other', type: 'table', name: 'Other', columns: ['id'], sort: [] },
    ];
    expect(pickView(views, 'nope')?.id).toBe('list');
    expect(pickView(views, 'other')?.id).toBe('other');
    expect(pickView(views, 'other', 'list')?.id).toBe('list');
  });
});

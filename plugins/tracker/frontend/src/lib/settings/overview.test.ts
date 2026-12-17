import { describe, expect, it } from 'vitest';
import type { Collection, LibraryInfo, Presentations, TypeDef } from '../api/types';
import { boardSnippet, buildOverview } from './overview';

const taskType: TypeDef = {
  name: 'task',
  label: '任务',
  valid: true,
  fields: [
    { name: 'state', type: 'enum', required: false, label: '状态', values: ['todo', 'doing', 'done'] },
    { name: 'title', type: 'string', required: false, label: '标题' },
    { name: 'due', type: 'date', required: false, label: '截止' },
  ],
  issues: [],
};

function collection(overrides: Partial<Collection> = {}): Collection {
  return {
    name: 'tasks',
    type: 'task',
    idPrefix: 'T',
    idWidth: 4,
    idFormat: ['prefix', 'number'],
    storage: 'files',
    defaultView: 'table',
    views: [{ view: 'table', id: 'table', columns: ['id', 'title'] }],
    render: { rawHtml: false },
    configError: false,
    docCount: 12,
    folders: [],
    issues: [],
    ...overrides,
  };
}

function library(collections: Collection[]): LibraryInfo {
  return { path: 'D:/notes', name: 'Demo', collections, issues: [] };
}

const presentations: Presentations = {
  engine: { version: '0.1.0', apiVersion: 1 },
  presentations: [
    {
      name: 'tracker',
      version: '0.1.0',
      label: '追踪',
      prefix: '/tracker',
      views: ['table', 'kanban'],
      default: true,
    },
  ],
  warnings: [],
};

describe('boardSnippet', () => {
  it('takes the first enum field and lists every value', () => {
    expect(boardSnippet(taskType)).toBe(
      [
        '  - view: kanban',
        '    id: board',
        '    name: { zh-CN: 看板, en: Board }',
        '    groupBy: state',
        '    order: [todo, doing, done]',
      ].join('\n'),
    );
  });

  it('returns null when there is no enum or no type', () => {
    expect(boardSnippet(null)).toBeNull();
    expect(boardSnippet({ ...taskType, fields: [taskType.fields[1]] })).toBeNull();
    expect(boardSnippet({ ...taskType, fields: [{ ...taskType.fields[0], values: [] }] })).toBeNull();
  });

  it('writes identifiers verbatim without escaping', () => {
    const type: TypeDef = {
      ...taskType,
      fields: [{ name: 'my-state', type: 'enum', required: false, label: 'x', values: ['a b', 'c:d'] }],
    };
    expect(boardSnippet(type)).toContain('groupBy: my-state');
    expect(boardSnippet(type)).toContain('order: [a b, c:d]');
  });
});

describe('buildOverview', () => {
  it('totals documents, collections and types', () => {
    const out = buildOverview(
      library([collection({ docCount: 12 }), collection({ name: 'notes', type: 'task', docCount: 8 })]),
      [taskType],
      presentations,
      'zh-CN',
    );
    expect(out.docCount).toBe(20);
    expect(out.collectionCount).toBe(2);
    expect(out.typeCount).toBe(1);
    expect(out.path).toBe('D:/notes');
    expect(out.libraryName).toBe('Demo');
  });

  it('lists view names and marks the default one', () => {
    const out = buildOverview(
      library([
        collection({
          views: [
            { view: 'table', id: 'all', name: { 'zh-CN': '全部', en: 'All' }, columns: ['id'] },
            { view: 'kanban', id: 'board', columns: ['id'], groupBy: 'state' },
          ],
          defaultView: 'board',
        }),
      ]),
      [taskType],
      presentations,
      'zh-CN',
    );
    expect(out.collections[0].views.map((view) => [view.id, view.name, view.type, view.isDefault])).toEqual([
      ['all', '全部', 'table', false],
      ['board', 'board', 'kanban', true],
    ]);
    expect(out.collections[0].typeLabel).toBe('任务');
  });

  it('aggregates view problems per collection', () => {
    const out = buildOverview(
      library([
        collection({
          name: 'tasks',
          views: [{ view: 'kanban', id: 'board', groupBy: 'state', order: ['todo', 'doinng'] }],
        }),
        collection({ name: 'notes', views: [{ view: 'calendar', id: 'cal' }] }),
      ]),
      [taskType],
      presentations,
      'en',
    );
    const byCollection = new Map<string, string[]>();
    for (const problem of out.problems) {
      const codes = byCollection.get(problem.collection) ?? [];
      codes.push(problem.code);
      byCollection.set(problem.collection, codes);
    }
    expect(byCollection.get('tasks')).toContain('VIEW_ORDER_UNKNOWN');
    expect(byCollection.get('notes')).toContain('VIEW_UNKNOWN_TYPE');
    expect(out.collections.find((row) => row.name === 'tasks')?.issueCount).toBeGreaterThan(0);
  });

  it('degrades view checks when types cannot be loaded', () => {
    const out = buildOverview(library([collection()]), null, presentations, 'en');
    expect(out.typesAvailable).toBe(false);
    expect(out.typeCount).toBe(0);
    expect(out.collections[0].typeLabel).toBe('task');
    expect(out.collections[0].views).toEqual([]);
    expect(out.problems).toEqual([]);
    expect(out.collections[0].boardHint).toBe('noType');
  });

  it('only offers a snippet when a collection has a table but no kanban', () => {
    const missing = buildOverview(library([collection()]), [taskType], presentations, 'zh-CN');
    expect(missing.collections[0].boardHint).toBe('missing');
    expect(missing.collections[0].boardSnippet).toContain('groupBy: state');

    const hasBoard = buildOverview(
      library([collection({ views: [{ view: 'kanban', id: 'board', groupBy: 'state' }] })]),
      [taskType],
      presentations,
      'zh-CN',
    );
    expect(hasBoard.collections[0].boardSnippet).toBeNull();
    expect(hasBoard.collections[0].boardHint).toBeNull();

    // 写坏了的 kanban 也不算缺：那是修配置，不是补视图。
    const brokenBoard = buildOverview(
      library([collection({ views: [{ view: 'kanban', id: 'board', groupBy: 'nope' }] })]),
      [taskType],
      presentations,
      'zh-CN',
    );
    expect(brokenBoard.collections[0].boardSnippet).toBeNull();
  });

  it('reports noEnum when the type has no enum field', () => {
    const out = buildOverview(library([collection()]), [{ ...taskType, fields: [taskType.fields[1]] }], presentations, 'en');
    expect(out.collections[0].boardSnippet).toBeNull();
    expect(out.collections[0].boardHint).toBe('noEnum');
  });

  it('still checks views when the presentation manifest failed to load', () => {
    const out = buildOverview(
      library([collection({ views: [{ view: 'calendar', id: 'cal' }] })]),
      [taskType],
      null,
      'en',
    );
    expect(out.problems[0].code).toBe('VIEW_UNKNOWN_TYPE');
  });
});

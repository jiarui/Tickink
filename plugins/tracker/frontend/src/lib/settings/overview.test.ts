import { describe, expect, it } from 'vitest';
import type { Collection, LibraryInfo, Presentations, TypeDef } from '../api/types';
import { boardSnippet, buildOverview, isLinked, traceSnippet } from './overview';

// 启用了 trace/v1 的类型：生命周期字段是语义层推出来的（仅有的那个枚举字段）。
const taskType: TypeDef = {
  name: 'task',
  label: '任务',
  valid: true,
  extensions: { semantics: 'trace/v1' },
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
    docErrors: 0,
    docWarnings: 0,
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
  it('takes the lifecycle field and lists every value', () => {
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
    expect(out.collections[0].snippets).toEqual([{ kind: 'kanban', text: null, hint: 'noType' }]);
  });

  it('only offers a snippet when a collection has a table but no kanban', () => {
    const missing = buildOverview(library([collection()]), [taskType], presentations, 'zh-CN');
    expect(missing.collections[0].snippets).toEqual([
      { kind: 'kanban', text: expect.stringContaining('groupBy: state'), hint: null },
    ]);

    const hasBoard = buildOverview(
      library([collection({ views: [{ view: 'kanban', id: 'board', groupBy: 'state' }] })]),
      [taskType],
      presentations,
      'zh-CN',
    );
    expect(hasBoard.collections[0].snippets).toEqual([]);

    // 写坏了的 kanban 也不算缺：那是修配置，不是补视图。
    const brokenBoard = buildOverview(
      library([collection({ views: [{ view: 'kanban', id: 'board', groupBy: 'nope' }] })]),
      [taskType],
      presentations,
      'zh-CN',
    );
    expect(brokenBoard.collections[0].snippets).toEqual([]);
  });

  it('reports noEnum when the type has no enum field', () => {
    const out = buildOverview(library([collection()]), [{ ...taskType, fields: [taskType.fields[1]] }], presentations, 'en');
    expect(out.collections[0].snippets).toEqual([{ kind: 'kanban', text: null, hint: 'noEnum' }]);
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

describe('traceSnippet', () => {
  const withTrace: Presentations = {
    engine: { version: '0.1.0', apiVersion: 1 },
    presentations: [
      { name: 'tracker', version: '0.1.0', label: '追踪', prefix: '/tracker', views: ['table', 'kanban', 'tree', 'trace'], default: true },
    ],
    warnings: [],
  };
  const project: TypeDef = {
    name: 'project',
    label: '项目',
    valid: true,
    issues: [],
    extensions: { semantics: 'trace/v1' },
    fields: [{ name: 'state', type: 'enum', required: false, label: '状态', values: ['active'] }],
  };
  const linkedTask: TypeDef = {
    ...taskType,
    fields: [...taskType.fields, { name: 'project', type: 'ref', required: false, label: '项目', of: ['project'] }],
  };
  const memo: TypeDef = {
    name: 'memo',
    label: '备忘',
    valid: true,
    issues: [],
    fields: [{ name: 'title', type: 'string', required: false, label: '标题' }],
  };
  const types = [linkedTask, project, memo];

  it('writes show from the lifecycle field, and no show when there is none', () => {
    expect(traceSnippet(taskType)).toBe(
      [
        '  - view: trace',
        '    id: trace',
        '    name: { zh-CN: 追溯, en: Trace }',
        '    show: [state]',
        '    sort: { by: id, dir: asc }',
      ].join('\n'),
    );
    expect(traceSnippet(memo)).toBe(
      ['  - view: trace', '    id: trace', '    name: { zh-CN: 追溯, en: Trace }', '    sort: { by: id, dir: asc }'].join('\n'),
    );
    expect(traceSnippet(null)).toBeNull();
  });

  it('offers it when the type has a reference field or is pointed at, and explains when it is linked to nothing', () => {
    expect(isLinked(linkedTask, types)).toBe(true);
    expect(isLinked(project, types)).toBe(true);
    expect(isLinked(memo, types)).toBe(false);
    expect(isLinked(null, types)).toBe(false);
    // 没写 of 的引用指向自己所在的类型，连不到别的类型上。
    const sibling: TypeDef = {
      ...memo,
      fields: [...memo.fields, { name: 'sibling', type: 'ref', required: false, label: '同类' }],
    };
    expect(isLinked(project, [project, sibling])).toBe(false);

    const out = buildOverview(
      library([
        collection(),
        collection({ name: 'projects', type: 'project' }),
        collection({ name: 'memos', type: 'memo' }),
      ]),
      types,
      withTrace,
      'zh-CN',
    );
    expect(out.collections.map((row) => row.snippets.map((snippet) => [snippet.kind, snippet.hint]))).toEqual([
      [
        ['kanban', null],
        ['trace', null],
      ],
      [
        ['kanban', null],
        ['trace', null],
      ],
      [
        ['kanban', 'noEnum'],
        ['trace', 'noRelation'],
      ],
    ]);
    expect(out.collections[0].snippets[1]?.text).toContain('show: [state]');
    expect(out.collections[1].snippets[1]?.text).toContain('show: [state]');
    expect(out.collections[2].snippets[1]?.text).toBeNull();
  });

  it('says nothing about a trace view the presentation does not offer, or the collection already declares', () => {
    const plain = buildOverview(library([collection()]), [linkedTask], presentations, 'en');
    expect(plain.collections[0].snippets.map((snippet) => snippet.kind)).toEqual(['kanban']);

    const declared = buildOverview(
      library([collection({ views: [{ view: 'table', id: 'list', columns: ['id'] }, { view: 'trace', id: 'trace' }] })]),
      [linkedTask],
      withTrace,
      'en',
    );
    // 已经声明了追溯视图的不再给它的片段；缺看板的那一段照给。
    expect(declared.collections[0].snippets.map((snippet) => snippet.kind)).toEqual(['kanban']);

    // 呈现清单没读到：退回前端自己实现的那几种，追溯的片段照给。
    const fallback = buildOverview(library([collection()]), [linkedTask], null, 'en');
    expect(fallback.collections[0].snippets.map((snippet) => snippet.kind)).toEqual(['kanban', 'trace']);
    // 类型也读不到：只有一句说明。
    const blind = buildOverview(library([collection()]), null, null, 'en');
    expect(blind.collections[0].snippets).toEqual([
      { kind: 'kanban', text: null, hint: 'noType' },
      { kind: 'trace', text: null, hint: 'noType' },
    ]);
  });
});

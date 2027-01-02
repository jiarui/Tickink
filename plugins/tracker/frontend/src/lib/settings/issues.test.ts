import { describe, expect, it } from 'vitest';
import type { PageListQuery } from '../query/shapes';
import type { Collection, DocSummary, Issue, LibraryInfo, PageResult, Presentations, TypeDef } from '../api/types';
import {
  collectDocumentIssues,
  hasErrorIssue,
  loadBodyLinkIssues,
  docErrorCount,
  loadDocumentIssues,
  mergeConfigIssues,
  viewConfigIssuesOf,
} from './issues';

function issue(overrides: Partial<Issue> = {}): Issue {
  return {
    severity: 'warning',
    file: 'tasks/T-0001.md',
    line: 1,
    code: 'DOC_FIELD_REQUIRED',
    params: { field: 'title' },
    detail: '',
    ...overrides,
  };
}

function doc(overrides: Partial<DocSummary> = {}): DocSummary {
  return {
    id: 'T-0001',
    number: 'T-0001',
    canHaveChildren: false,
    childFolder: '',
    parentNumber: '',
    rev: 'r1',
    collection: 'tasks',
    folder: '',
    path: 'tasks/T-0001.md',
    type: 'task',
    title: '第一条',
    tags: [],
    fields: {},
    editability: 'editable',
    hasErrors: false,
    issues: [],
    ...overrides,
  };
}

function typeDef(name: string, overrides: Partial<TypeDef> = {}): TypeDef {
  return { name, label: name, valid: true, fields: [], issues: [], ...overrides };
}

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
    docCount: 0,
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

const taskType: TypeDef = {
  ...typeDef('task', { label: '任务' }),
  extensions: { semantics: 'trace/v1' },
  fields: [
    { name: 'state', type: 'enum', required: false, label: '状态', values: ['todo', 'doing', 'done'] },
    { name: 'title', type: 'string', required: false, label: '标题' },
  ],
};

const presentations: Presentations = {
  engine: { version: '0.1.0', apiVersion: 1 },
  presentations: [{ name: 'tracker', version: '0.1.0', label: '追踪', prefix: '/tracker', views: ['table', 'kanban'], default: true }],
  warnings: [],
};

function page(items: DocSummary[], total: number, pageNumber: number, pageSize = 500): PageResult {
  return { items, total, page: pageNumber, pageSize };
}

describe('viewConfigIssuesOf', () => {
  it('maps parseViews issues in order with collection config path and defaults', () => {
    const lib = library([
      collection({
        name: 'tasks',
        views: [
          { view: 'calendar', id: 'cal' },
          { view: 'kanban', id: 'board', groupBy: 'state', order: ['todo', 'doinng'] },
        ],
      }),
      collection({ name: 'notes', views: [{ view: 'table', id: 'all', columns: ['id'] }] }),
    ]);
    const out = viewConfigIssuesOf(lib, [taskType], presentations, 'zh-CN');
    expect(out.map((item) => item.code)).toEqual(['VIEW_UNKNOWN_TYPE', 'VIEW_ORDER_UNKNOWN']);
    for (const item of out) {
      expect(item).toMatchObject({ severity: 'warning', file: 'tasks/collection.yaml', line: 0, detail: '' });
    }
    expect(out[0].params).toEqual({ type: 'calendar' });
    expect(out[1].params.value).toBe('doinng');
  });

  it('still checks broken collections when types are available and falls back views when presentations fail', () => {
    const lib = library([
      collection({ name: 'broken', configError: true, views: [{ view: 'unknown-view', id: 'x' }] }),
      collection({ name: 'trace-owner', views: [{ view: 'trace', id: 't' }] }),
    ]);
    const out = viewConfigIssuesOf(lib, [taskType], null, 'en');
    // 呈现清单没读到时退回前端自带视图集合（含 trace），trace-owner 的 trace 视图不报未知类型。
    expect(out.map((item) => [item.file, item.code])).toEqual([['broken/collection.yaml', 'VIEW_UNKNOWN_TYPE']]);
    expect(out).toHaveLength(1);
  });

  it('returns empty when library or types are unavailable', () => {
    expect(viewConfigIssuesOf(null, [taskType], presentations, 'en')).toEqual([]);
    expect(viewConfigIssuesOf(library([collection()]), null, presentations, 'en')).toEqual([]);
  });
});

describe('mergeConfigIssues and hasErrorIssue', () => {
  it('concatenates into a new array without mutating inputs', () => {
    const a = [issue({ code: 'A' })];
    const b = [issue({ code: 'B' })];
    const merged = mergeConfigIssues(a, b);
    expect(merged.map((item) => item.code)).toEqual(['A', 'B']);
    merged.push(issue({ code: 'C' }));
    expect(a).toHaveLength(1);
    expect(b).toHaveLength(1);
    expect(mergeConfigIssues([], [])).toEqual([]);
  });

  it('detects error severity only', () => {
    expect(hasErrorIssue([])).toBe(false);
    expect(hasErrorIssue([{ severity: 'warning' }])).toBe(false);
    expect(hasErrorIssue([{ severity: 'warning' }, { severity: 'error' }])).toBe(true);
  });
});

describe('loadDocumentIssues', () => {
  // 库信息里的集合带着两个计数；这里的集合都有带错误的文档，所以每一个都要取。
  const dirty = (name: string) => ({ name, docErrors: 1, docWarnings: 0 });
  // 各集合之间没有依赖，一起发；快照由调用方保证是新的，一律不带强制重扫。
  it('pages a 503-doc collection with default pageSize 500 and never forces a rescan', async () => {
    const calls: Array<{ body: PageListQuery; lang: string; refresh: boolean }> = [];
    const items1 = Array.from({ length: 500 }, (_, i) => doc({ id: `T-${i}` }));
    const items2 = Array.from({ length: 3 }, (_, i) => doc({ id: `T-${i + 500}` }));
    const fetchPage = async (body: PageListQuery, lang: string, refreshFlag: boolean): Promise<PageResult> => {
      calls.push({ body, lang, refresh: refreshFlag });
      return body.page === 1 ? page(items1, 503, 1) : page(items2, 503, 2);
    };

    const out = await loadDocumentIssues({ collections: [dirty('tasks')], lang: 'zh-CN', fetchPage });
    expect(out.stale).toBe(false);
    expect(out.docs).toHaveLength(503);
    expect(out.docs[502].id).toBe('T-502');
    expect(calls).toEqual([
      { body: { scope: { collection: 'tasks' }, hasIssues: true, page: 1, pageSize: 500 }, lang: 'zh-CN', refresh: false },
      { body: { scope: { collection: 'tasks' }, hasIssues: true, page: 2, pageSize: 500 }, lang: 'zh-CN', refresh: false },
    ]);
  });

  it('starts every collection at once and keeps the collections in order', async () => {
    const started: string[] = [];
    const releases: Array<() => void> = [];
    const fetchPage = async (body: PageListQuery, _lang: string, refreshFlag: boolean): Promise<PageResult> => {
      started.push(body.scope.collection);
      expect(refreshFlag).toBe(false);
      // 第二个集合先放行：结果仍按请求的顺序排，不按回来的先后。
      await new Promise<void>((resolve) => releases.push(resolve));
      const all = [doc({ id: body.scope.collection + '1' })];
      return page(all, all.length, 1);
    };
    const pending = loadDocumentIssues({ collections: [dirty('a'), dirty('b'), dirty('c')], lang: 'en', fetchPage });
    expect(started).toEqual(['a', 'b', 'c']);
    // 全部放行，而且故意让后面的先回来：结果仍按请求的顺序排。
    for (const release of [...releases].reverse()) release();
    const out = await pending;
    expect(out.docs.map((item) => item.id)).toEqual(['a1', 'b1', 'c1']);
  });

  it('requests one page for total 0 and stops early on an empty page below total', async () => {
    const emptyCalls: number[] = [];
    const zero = await loadDocumentIssues({
      collections: [dirty('a')],
      lang: 'en',
      fetchPage: async (body) => {
        emptyCalls.push(body.page ?? 0);
        return page([], 0, 1);
      },
    });
    expect(emptyCalls).toEqual([1]);
    expect(zero).toEqual({ docs: [], stale: false });

    const guardPages: number[] = [];
    const guarded = await loadDocumentIssues({
      collections: [dirty('a')],
      lang: 'en',
      fetchPage: async (body) => {
        guardPages.push(body.page ?? 0);
        return (body.page ?? 1) === 1 ? page([doc(), doc()], 100, 1) : page([], 100, 2);
      },
    });
    expect(guardPages).toEqual([1, 2]);
    expect(guarded.stale).toBe(false);
    expect(guarded.docs).toHaveLength(2);
  });

  it('gives up with stale and no partial docs when the round is no longer current', async () => {
    let current = true;
    const fetchPage = async (body: PageListQuery): Promise<PageResult> => {
      if (body.scope.collection === 'tasks') current = false;
      return page([doc({ id: body.scope.collection })], 1, 1);
    };
    const out = await loadDocumentIssues({
      collections: [dirty('tasks'), dirty('notes')],
      lang: 'en',
      fetchPage,
      isCurrent: () => current,
    });
    expect(out).toEqual({ docs: [], stale: true });
  });

  it('treats an aborted signal as stale, not as an error, and lets other errors through', async () => {
    const controller = new AbortController();
    const aborted = await loadDocumentIssues({
      collections: [dirty('a')],
      lang: 'en',
      signal: controller.signal,
      fetchPage: async () => {
        throw new DOMException('aborted', 'AbortError');
      },
    });
    expect(aborted).toEqual({ docs: [], stale: true });

    controller.abort();
    const already = await loadDocumentIssues({
      collections: [dirty('a')],
      lang: 'en',
      signal: controller.signal,
      fetchPage: async () => {
        throw new Error('must not be called');
      },
    });
    expect(already).toEqual({ docs: [], stale: true });

    await expect(
      loadDocumentIssues({
        collections: [dirty('a')],
        lang: 'en',
        fetchPage: async () => {
          throw new Error('boom');
        },
      }),
    ).rejects.toThrow('boom');
  });

  it('skips the collections whose two counts are both zero and asks only the ones with issue-bearing documents', async () => {
    // 库信息已经说了哪些集合没有带问题的文档：不为它们发那一串分页查询。只有警告的集合照样要取。
    const asked: string[] = [];
    const fetchPage = async (body: PageListQuery): Promise<PageResult> => {
      asked.push(body.scope.collection);
      const all = [doc({ id: body.scope.collection + '1' })];
      return page(all, all.length, 1);
    };
    const out = await loadDocumentIssues({
      collections: [
        { name: 'clean', docErrors: 0, docWarnings: 0 },
        { name: 'warned', docErrors: 0, docWarnings: 2 },
        { name: 'broken', docErrors: 1, docWarnings: 0 },
      ],
      lang: 'en',
      fetchPage,
    });
    expect(asked).toEqual(['warned', 'broken']);
    expect(out.docs.map((item) => item.id)).toEqual(['warned1', 'broken1']);
    expect(out.stale).toBe(false);
  });
});

describe('docErrorCount', () => {
  it('adds the per-collection error counts', () => {
    expect(docErrorCount([])).toBe(0);
    expect(
      docErrorCount([
        { docErrors: 0 },
        { docErrors: 3 },
        { docErrors: 1 },
      ]),
    ).toBe(4);
  });
});

describe('collectDocumentIssues', () => {
  it('flattens issues in doc and issue order and keeps issue object identity', () => {
    const i1 = issue({ code: 'ONE' });
    const i2 = issue({ code: 'TWO' });
    const i3 = issue({ code: 'THREE' });
    const out = collectDocumentIssues([
      doc({ id: 'T-1', collection: 'tasks', issues: [i1, i2] }),
      doc({ id: 'N-9', collection: 'notes', issues: [i3] }),
      doc({ id: 'T-2', collection: 'tasks', issues: [] }),
    ]);
    expect(out.map((entry) => [entry.issue.code, entry.docId, entry.collection])).toEqual([
      ['ONE', 'T-1', 'tasks'],
      ['TWO', 'T-1', 'tasks'],
      ['THREE', 'N-9', 'notes'],
    ]);
    expect(out[0].issue).toBe(i1);
    expect(out[2].issue).toBe(i3);
    expect(collectDocumentIssues([])).toEqual([]);
  });
});

describe('loadBodyLinkIssues', () => {
  it('queries <type>.@links with missingOnly and maps reasons with notFound default', async () => {
    const calls: Array<{ relation: string; options: { missingOnly?: boolean }; refresh: boolean }> = [];
    const fetchRelation = async (relation: string, options: { missingOnly?: boolean }, refreshFlag: boolean) => {
      calls.push({ relation, options, refresh: refreshFlag });
      if (relation === 'task.@links') {
        return {
          missing: [
            { id: 'T-1', ref: 'gone.md', reason: 'deleted' },
            { id: 'T-1', ref: 'nope.md' },
          ],
        };
      }
      return { missing: [{ id: 'P-1', ref: 'nope.md', reason: 'ambiguous', target: '' }] };
    };
    const out = await loadBodyLinkIssues({ types: [typeDef('task'), typeDef('project')], refresh: true, fetchRelation });
    expect(calls).toEqual([
      { relation: 'task.@links', options: { missingOnly: true }, refresh: true },
      { relation: 'project.@links', options: { missingOnly: true }, refresh: false },
    ]);
    expect(out).toEqual({
      stale: false,
      errors: [],
      items: [
        { sourceId: 'T-1', ref: 'gone.md', reason: 'deleted' },
        { sourceId: 'T-1', ref: 'nope.md', reason: 'notFound' },
        { sourceId: 'P-1', ref: 'nope.md', reason: 'ambiguous' },
      ],
    });
  });

  it('records a failing type error and continues other types', async () => {
    const boom = new Error('bad relation');
    const out = await loadBodyLinkIssues({
      types: [typeDef('bad'), typeDef('good')],
      refresh: false,
      fetchRelation: async (relation, _options, refreshFlag) => {
        expect(refreshFlag).toBe(false);
        if (relation === 'bad.@links') throw boom;
        return { missing: [{ id: 'G-1', ref: 'x.md' }] };
      },
    });
    expect(out.stale).toBe(false);
    expect(out.errors).toEqual([boom]);
    expect(out.items).toEqual([{ sourceId: 'G-1', ref: 'x.md', reason: 'notFound' }]);
  });

  it('returns stale on abort error or when isCurrent turns false and stops further types', async () => {
    let called = 0;
    const aborted = await loadBodyLinkIssues({
      types: [typeDef('task'), typeDef('project')],
      refresh: false,
      fetchRelation: async () => {
        called += 1;
        throw new DOMException('aborted', 'AbortError');
      },
    });
    expect(aborted.stale).toBe(true);
    expect(called).toBe(1);

    let current = true;
    const seen: string[] = [];
    const stale = await loadBodyLinkIssues({
      types: [typeDef('task'), typeDef('project')],
      refresh: false,
      fetchRelation: async (relation) => {
        seen.push(relation);
        current = false;
        return { missing: [{ id: 'T-1', ref: 'x.md' }] };
      },
      isCurrent: () => current,
    });
    expect(stale).toEqual({ items: [], errors: [], stale: true });
    expect(seen).toEqual(['task.@links']);
  });
});

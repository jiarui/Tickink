import { describe, expect, it } from 'vitest';
import type { QueryBody } from '../api/queries';
import type { Collection, DocSummary, Issue, LibraryInfo, PageResult, Presentations, TypeDef } from '../api/types';
import {
  collectDocumentIssues,
  hasErrorIssue,
  loadBodyLinkIssues,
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
  it('pages a 503-doc collection with default pageSize 500 and refreshes only the first page of the round', async () => {
    const calls: Array<{ body: QueryBody; lang: string; refresh: boolean }> = [];
    const items1 = Array.from({ length: 500 }, (_, i) => doc({ id: `T-${i}` }));
    const items2 = Array.from({ length: 3 }, (_, i) => doc({ id: `T-${i + 500}` }));
    const fetchPage = async (body: QueryBody, lang: string, refreshFlag: boolean): Promise<PageResult> => {
      calls.push({ body, lang, refresh: refreshFlag });
      return body.page === 1 ? page(items1, 503, 1) : page(items2, 503, 2);
    };

    const out = await loadDocumentIssues({
      collections: [{ name: 'tasks' }],
      lang: 'zh-CN',
      refresh: true,
      fetchPage,
    });
    expect(out.stale).toBe(false);
    expect(out.docs).toHaveLength(503);
    expect(out.docs[502].id).toBe('T-502');
    expect(calls).toEqual([
      { body: { collection: 'tasks', hasIssues: true, page: 1, pageSize: 500 }, lang: 'zh-CN', refresh: true },
      { body: { collection: 'tasks', hasIssues: true, page: 2, pageSize: 500 }, lang: 'zh-CN', refresh: false },
    ]);
  });

  it('sends refresh only on the very first request across multiple collections and honors custom pageSize', async () => {
    const seen: Array<{ collection: string; page: number; pageSize: number; refresh: boolean }> = [];
    const fetchPage = async (body: QueryBody, _lang: string, refreshFlag: boolean): Promise<PageResult> => {
      seen.push({ collection: body.collection, page: body.page ?? 0, pageSize: body.pageSize ?? 0, refresh: refreshFlag });
      const all = body.collection === 'a' ? [doc({ id: 'a1' }), doc({ id: 'a2' }), doc({ id: 'a3' })] : [doc({ id: 'b1' })];
      const start = ((body.page ?? 1) - 1) * 2;
      return page(all.slice(start, start + 2), all.length, body.page ?? 1, 2);
    };
    const out = await loadDocumentIssues({
      collections: [{ name: 'a' }, { name: 'b' }],
      lang: 'en',
      refresh: true,
      pageSize: 2,
      fetchPage,
    });
    expect(seen).toEqual([
      { collection: 'a', page: 1, pageSize: 2, refresh: true },
      { collection: 'a', page: 2, pageSize: 2, refresh: false },
      { collection: 'b', page: 1, pageSize: 2, refresh: false },
    ]);
    expect(out.docs.map((item) => item.id)).toEqual(['a1', 'a2', 'a3', 'b1']);
  });

  it('passes refresh=false for the whole round when opts.refresh is false', async () => {
    const flags: boolean[] = [];
    const fetchPage = async (body: QueryBody, _lang: string, refreshFlag: boolean): Promise<PageResult> => {
      flags.push(refreshFlag);
      return body.page === 1 ? page([doc()], 2, 1, 1) : page([doc()], 2, 2, 1);
    };
    await loadDocumentIssues({ collections: [{ name: 'tasks' }], lang: 'en', refresh: false, pageSize: 1, fetchPage });
    expect(flags).toEqual([false, false]);
  });

  it('requests one page for total 0 and stops early on an empty page below total', async () => {
    const emptyCalls: number[] = [];
    const zero = await loadDocumentIssues({
      collections: [{ name: 'a' }],
      lang: 'en',
      refresh: false,
      fetchPage: async (body) => {
        emptyCalls.push(body.page ?? 0);
        return page([], 0, 1);
      },
    });
    expect(emptyCalls).toEqual([1]);
    expect(zero).toEqual({ docs: [], stale: false });

    const guardPages: number[] = [];
    const guarded = await loadDocumentIssues({
      collections: [{ name: 'a' }],
      lang: 'en',
      refresh: false,
      fetchPage: async (body) => {
        guardPages.push(body.page ?? 0);
        return (body.page ?? 1) === 1 ? page([doc(), doc()], 100, 1) : page([], 100, 2);
      },
    });
    expect(guardPages).toEqual([1, 2]);
    expect(guarded.stale).toBe(false);
    expect(guarded.docs).toHaveLength(2);
  });

  it('stops immediately with stale and no partial docs when isCurrent turns false mid-way', async () => {
    let current = true;
    const pages: number[] = [];
    const fetchPage = async (body: QueryBody): Promise<PageResult> => {
      pages.push(body.page ?? 0);
      if (body.page === 1) current = false;
      return page([doc({ id: 'd' + body.page })], 1500, body.page ?? 1);
    };
    const out = await loadDocumentIssues({
      collections: [{ name: 'tasks' }, { name: 'notes' }],
      lang: 'en',
      refresh: true,
      pageSize: 1,
      fetchPage,
      isCurrent: () => current,
    });
    expect(pages).toEqual([1]);
    expect(out).toEqual({ docs: [], stale: true });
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

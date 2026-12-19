import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { DocSummary, FieldDef, TypeDef } from '../api/types';
import { idBatchSize, loadGroup } from './load';
import { traceGroups, type TraceNode } from './relations';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const task = {
  name: 'task',
  label: 'Task',
  valid: true,
  issues: [],
  fields: [
    field('state', { type: 'enum', values: ['todo', 'done'], done: ['done'] }),
    field('depends', { type: 'refs', of: 'task', trace: 'depends' }),
    field('requirement', { type: 'ref', of: 'requirement', trace: 'derive' }),
  ],
} as TypeDef;
const requirement = {
  name: 'requirement',
  label: 'Requirement',
  valid: true,
  issues: [],
  fields: [field('title', { required: true })],
} as TypeDef;
const types = [task, requirement];
const collections = [
  { name: 'tasks', type: 'task', idPrefix: 'T', idWidth: 4, idFormat: ['prefix', 'number'] },
  { name: 'requirements', type: 'requirement', idPrefix: 'REQ', idWidth: 3, idFormat: ['prefix', 'number'] },
];
// 任务另有一个集合：写了 of 的引用要去那个类型的各个集合里找。
const spread = [collections[0], collections[1], { name: 'tasks/archive', type: 'task', idPrefix: 'T', idWidth: 4, idFormat: ['prefix', 'number'] }];

const doc = (id: string, fields: Record<string, string | string[]> = {}, collection = 'tasks'): DocSummary => ({
  id,
  rev: '',
  collection,
  folder: '',
  path: collection + '/' + id + '.md',
  type: collection === 'requirements' ? 'requirement' : 'task',
  title: '文档 ' + id,
  tags: [],
  fields,
  editable: true,
  configError: false,
  hasErrors: false,
  issues: [],
});

// 一个最小的假引擎：只认追溯面板会发的那些条件（in.id、in.<字段>、has.<字段>、folder），
// 列表回一页，聚合回第一个枚举字段的分布。每一条请求都记下来。
let library: DocSummary[] = [];
let failFacets = false;
let failDocs = false;
const calls: string[] = [];

function matching(params: URLSearchParams): DocSummary[] {
  const ids = params.getAll('in.id');
  return library.filter((item) => item.collection === params.get('name')).filter((item) => {
    if (ids.length > 0 && !ids.includes(item.id)) return false;
    if (params.has('folder') && item.folder !== params.get('folder')) return false;
    for (const [key, value] of params) {
      if (key.startsWith('in.') && key !== 'in.id' && item.fields[key.slice(3)] !== value) return false;
      if (key.startsWith('has.')) {
        const list = item.fields[key.slice(4)];
        if (!Array.isArray(list) || !list.includes(value)) return false;
      }
    }
    return true;
  });
}

function facetsOf(items: DocSummary[]): Record<string, unknown> {
  const counts = new Map<string, number>();
  let unset = 0;
  for (const item of items) {
    const state = item.fields.state;
    if (typeof state === 'string') counts.set(state, (counts.get(state) ?? 0) + 1);
    else unset += 1;
  }
  return {
    total: items.length,
    tags: [],
    fields: [
      {
        field: 'state',
        values: ['todo', 'doing', 'done'].map((value) => ({ value, count: counts.get(value) ?? 0 })),
        unset,
      },
    ],
  };
}

beforeEach(() => {
  library = [];
  failFacets = false;
  failDocs = false;
  calls.length = 0;
  vi.stubGlobal(
    'fetch',
    vi.fn(async (input: RequestInfo | URL): Promise<Response> => {
      const url = new URL(String(input), 'http://127.0.0.1');
      calls.push(url.pathname + url.search);
      const docs = url.pathname === '/api/collection/docs';
      if ((docs && failDocs) || (!docs && failFacets)) return new Response('nope', { status: 500 });
      const found = matching(url.searchParams);
      const size = Number(url.searchParams.get('pageSize') ?? 50);
      const body = docs
        ? { items: found.slice(0, size), total: found.length, page: 1, pageSize: size }
        : facetsOf(found);
      return new Response(JSON.stringify(body), { status: 200, headers: { 'Content-Type': 'application/json' } });
    }),
  );
});

afterEach(() => {
  vi.unstubAllGlobals();
});

const node = (partial: Partial<TraceNode> & Pick<TraceNode, 'id' | 'type'>): TraceNode => ({
  collection: partial.type + 's',
  folder: '',
  title: partial.id,
  fields: {},
  hasErrors: false,
  ...partial,
});
const groupOf = (node: TraceNode, key: string, shape = collections) =>
  traceGroups(node, types, shape).find((group) => group.key === key)!;
const docsCalls = (): string[] => calls.filter((call) => call.startsWith('/api/collection/docs?'));
const facetsCalls = (): string[] => calls.filter((call) => call.startsWith('/api/collection/facets?'));

describe('fetching a group by numbers (upstream)', () => {
  it('takes the targets in one batch, in the order of the field, and counts the distribution itself', async () => {
    library = [doc('T-0002', { state: 'done' }), doc('T-0003', { state: 'todo' }), doc('REQ-001', {}, 'requirements')];
    const me = node({ id: 'T-0001', type: 'task', fields: { depends: ['T-0003', 'T-0002'] } });
    const data = await loadGroup(me, groupOf(me, 'up:depends'), 'en', false, new AbortController().signal);
    // 一页装得下：只有列表这一个请求，没有聚合。
    expect(docsCalls()).toHaveLength(1);
    expect(facetsCalls()).toHaveLength(0);
    const params = new URL(docsCalls()[0], 'http://x').searchParams;
    expect(params.get('name')).toBe('tasks');
    expect(params.getAll('in.id')).toEqual(['T-0003', 'T-0002']);
    expect(params.get('pageSize')).toBe('2');
    expect(params.get('lang')).toBe('en');
    expect(data.items.map((item) => item.id)).toEqual(['T-0003', 'T-0002']);
    expect(data.total).toBe(2);
    expect(data.missing).toEqual([]);
    expect(data.facets?.fields[0]).toEqual({
      field: 'state',
      values: [
        { value: 'todo', count: 1 },
        { value: 'done', count: 1 },
      ],
      unset: 0,
    });
  });

  it('lists the numbers it cannot find, without counting them', async () => {
    library = [doc('T-0002', { state: 'done' })];
    const me = node({ id: 'T-0001', type: 'task', fields: { depends: ['T-0002', 'T-0099'] } });
    const data = await loadGroup(me, groupOf(me, 'up:depends'), 'en', false, new AbortController().signal);
    expect(data.items.map((item) => item.id)).toEqual(['T-0002']);
    expect(data.missing).toEqual(['T-0099']);
    expect(data.total).toBe(1);
    expect(data.facets?.total).toBe(1);
  });

  it('asks every collection of the target type and merges', async () => {
    library = [doc('T-0002', { state: 'done' }), doc('T-0003', { state: 'todo' }, 'tasks/archive')];
    const me = node({ id: 'T-0001', type: 'task', fields: { depends: ['T-0002', 'T-0003'] } });
    const data = await loadGroup(me, groupOf(me, 'up:depends', spread), 'en', false, new AbortController().signal);
    expect(docsCalls().map((call) => new URL(call, 'http://x').searchParams.get('name'))).toEqual([
      'tasks',
      'tasks/archive',
    ]);
    expect(data.items.map((item) => item.id)).toEqual(['T-0002', 'T-0003']);
    expect(data.facets?.fields[0].values.find((item) => item.value === 'done')?.count).toBe(1);
    expect(data.facets?.fields[0].values.find((item) => item.value === 'todo')?.count).toBe(1);
  });

  it('splits a long list into batches and still counts the distribution itself', async () => {
    const ids = Array.from({ length: idBatchSize + 7 }, (_, at) => 'T-' + String(at + 1).padStart(4, '0'));
    library = ids.map((id, at) => doc(id, { state: at % 2 === 0 ? 'done' : 'todo' }));
    const me = node({ id: 'T-9000', type: 'task', fields: { depends: ids } });
    const data = await loadGroup(me, groupOf(me, 'up:depends'), 'en', false, new AbortController().signal);
    // 地址有长度上限：一批最多带 50 个编号，分两批都取回来，分布还是由取回的文档算。
    expect(docsCalls()).toHaveLength(2);
    expect(docsCalls()[0].split('in.id=').length - 1).toBe(idBatchSize);
    expect(docsCalls()[1].split('in.id=').length - 1).toBe(7);
    expect(data.items).toHaveLength(idBatchSize + 7);
    expect(data.total).toBe(idBatchSize + 7);
    expect(facetsCalls()).toHaveLength(0);
    const done = data.facets?.fields[0].values.find((item) => item.value === 'done')?.count ?? 0;
    expect(done).toBe(ids.filter((_, at) => at % 2 === 0).length);
  });

  it('asks for the distribution when the pages hold more than the distinct documents', async () => {
    // 同一个编号出现在目标类型的两个集合里（编号重复）：文档只列一次，篇数是两篇，分布另外取聚合再并起来。
    library = [doc('T-0002', { state: 'done' }), doc('T-0002', { state: 'todo' }, 'tasks/archive')];
    const me = node({ id: 'T-0001', type: 'task', fields: { depends: ['T-0002'] } });
    const data = await loadGroup(me, groupOf(me, 'up:depends', spread), 'en', false, new AbortController().signal);
    expect(data.items).toHaveLength(1);
    expect(data.total).toBe(2);
    expect(facetsCalls()).toHaveLength(2);
    expect(data.facets?.total).toBe(2);
    expect(data.facets?.fields[0].values.find((item) => item.value === 'done')?.count).toBe(1);
  });

  it('makes no request for a field that is not set', async () => {
    const me = node({ id: 'T-0001', type: 'task' });
    const data = await loadGroup(me, groupOf(me, 'up:depends'), 'en', false, new AbortController().signal);
    expect(calls).toEqual([]);
    expect(data).toEqual({ items: [], total: 0, missing: [], facets: { total: 0, tags: [], fields: expect.any(Array) } });
  });
});

describe('fetching a group by condition (downstream, sub-items)', () => {
  it('asks for a page and for the facets with the same conditions', async () => {
    library = [doc('T-0002', { depends: ['T-0001'], state: 'done' }), doc('T-0003', { state: 'todo' })];
    const me = node({ id: 'T-0001', type: 'task' });
    const data = await loadGroup(me, groupOf(me, 'down:tasks:depends'), 'zh-CN', false, new AbortController().signal);
    expect(calls).toHaveLength(2);
    const docs = new URL(docsCalls()[0], 'http://x').searchParams;
    const facets = new URL(facetsCalls()[0], 'http://x').searchParams;
    expect(docs.get('has.depends')).toBe('T-0001');
    expect(facets.get('has.depends')).toBe('T-0001');
    expect(docs.get('lang')).toBe('zh-CN');
    // 聚合不带语言：它只有计数。
    expect(facets.has('lang')).toBe(false);
    expect(data.items.map((item) => item.id)).toEqual(['T-0002']);
    expect(data.total).toBe(1);
    expect(data.missing).toEqual([]);
    expect(data.facets?.fields[0].values.find((item) => item.value === 'done')?.count).toBe(1);
  });

  it('forces a rescan only when asked', async () => {
    const me = node({ id: 'T-0001', type: 'task' });
    await loadGroup(me, groupOf(me, 'down:tasks:depends'), 'en', true, new AbortController().signal);
    expect(calls).toHaveLength(2);
    expect(calls.every((call) => call.includes('refresh=1'))).toBe(true);
  });

  it('keeps the documents when only the facets fail', async () => {
    library = [doc('T-0002', { depends: ['T-0001'] })];
    failFacets = true;
    const me = node({ id: 'T-0001', type: 'task' });
    const data = await loadGroup(me, groupOf(me, 'down:tasks:depends'), 'en', false, new AbortController().signal);
    expect(data.items).toHaveLength(1);
    expect(data.facets).toBeNull();
  });

  it('fails the whole node when the page cannot be read', async () => {
    failDocs = true;
    const me = node({ id: 'T-0001', type: 'task' });
    await expect(
      loadGroup(me, groupOf(me, 'down:tasks:depends'), 'en', false, new AbortController().signal),
    ).rejects.toThrow();
  });

  it('asks for one level of the folder named after the document, sorted by number', async () => {
    library = [doc('T-0002'), Object.assign(doc('T-0005'), { folder: 'T-0001' })];
    const me = node({ id: 'T-0001', type: 'task' });
    const data = await loadGroup(me, groupOf(me, 'down:@children'), 'en', false, new AbortController().signal);
    const params = new URL(docsCalls()[0], 'http://x').searchParams;
    expect(params.get('folder')).toBe('T-0001');
    expect(params.getAll('sort')).toEqual(['id']);
    expect(data.items.map((item) => item.id)).toEqual(['T-0005']);
  });
});

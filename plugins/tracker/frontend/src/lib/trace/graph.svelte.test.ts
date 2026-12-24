import { describe, expect, it } from 'vitest';
import type { RelationTrace, TraceRow } from '../api/types';
import type { RelationLoader, RowsLoader } from './graph.svelte';
import { createTraceGraph } from './graph.svelte';

const relationOf = (key: string): RelationTrace => {
  const [type, field] = key.split('.');
  return {
    relation: { type: type ?? '', field: field ?? '', list: true, targetTypes: ['task'] },
    groups: [{ id: 'T-0001', total: 1, holders: ['T-0002'] }],
    unset: [],
    uncovered: [],
    missing: [],
    cycles: [],
  };
};
const rowOf = (id: string): TraceRow => ({
  id,
  number: id,
  canHaveChildren: true,
  childFolder: '',
  title: id,
  type: 'task',
  collection: 'tasks',
  folder: '',
  lifecycle: '',
  verdict: '',
  dropped: false,
  hasErrors: false,
  expandable: true,
});

interface RelationCall {
  key: string;
  by?: string;
  cycles?: boolean;
  refresh: boolean;
}
interface RowsCall {
  ids: string[];
  refresh: boolean;
}

// 假的取数：记下每一次取的是哪条关系、哪些编号；要它慢它就等放行，要它失败它就失败。
// T-0099 那一篇不在：行取不回来。
function fakeLoaders() {
  const relationCalls: RelationCall[] = [];
  const rowsCalls: RowsCall[] = [];
  const failing = new Set<string>();
  let gated = false;
  const waiting: (() => void)[] = [];
  const relations: RelationLoader = (key, request, refresh) => {
    relationCalls.push({ key, by: request.by, cycles: request.cycles, refresh });
    if (failing.has(key)) return Promise.reject(new Error('nope'));
    return Promise.resolve(relationOf(key));
  };
  const rows: RowsLoader = (ids, refresh) => {
    rowsCalls.push({ ids, refresh });
    const found = ids.filter((id) => id !== 'T-0099').map(rowOf);
    if (!gated) return Promise.resolve(found);
    return new Promise((resolve) => {
      waiting.push(() => resolve(found));
    });
  };
  return {
    relationCalls,
    rowsCalls,
    relations,
    rows,
    fail(key: string): void {
      failing.add(key);
    },
    gate(): void {
      gated = true;
    },
    letGo(): void {
      for (const go of waiting) go();
      waiting.length = 0;
    },
  };
}

const settle = (): Promise<void> => new Promise((resolve) => setTimeout(resolve, 0));
const keys = [{ key: 'task.depends', request: { by: 'state', cycles: true } }];

describe('the state of the matrix view', () => {
  it('fetches a relation once, with the distribution and the cycles it was asked for', async () => {
    const fake = fakeLoaders();
    const graph = createTraceGraph(fake.relations, fake.rows);
    graph.sync(keys, false, false);
    expect(graph.relation('task.depends')).toBeUndefined(); // 还没回来
    expect(graph.failure('task.depends')).toBeNull();
    await settle();
    expect(fake.relationCalls).toEqual([{ key: 'task.depends', by: 'state', cycles: true, refresh: false }]);
    expect(graph.relation('task.depends')?.byTarget.get('T-0001')).toEqual(['T-0002']);
    graph.sync(keys, true, false);
    await settle();
    expect(fake.relationCalls).toHaveLength(1); // 这一轮已经有了
  });

  it('passes a forced rescan through only when told to', async () => {
    const fake = fakeLoaders();
    const graph = createTraceGraph(fake.relations, fake.rows);
    graph.sync(keys, true, false);
    graph.wantRows(['T-0002'], true);
    await settle();
    expect(fake.relationCalls.every((call) => call.refresh)).toBe(true);
    expect(fake.rowsCalls.every((call) => call.refresh)).toBe(true);
  });

  it('does not ask twice for a relation that is still loading', async () => {
    const fake = fakeLoaders();
    fake.gate();
    const graph = createTraceGraph(fake.relations, fake.rows);
    graph.sync(keys, false, false);
    graph.sync(keys, false, false);
    expect(fake.relationCalls).toHaveLength(1);
    fake.letGo();
    await settle();
    expect(graph.relation('task.depends')).toBeDefined();
  });

  it('asks for the rows it is missing in one request, and not again for an id that came back missing', async () => {
    const fake = fakeLoaders();
    const graph = createTraceGraph(fake.relations, fake.rows);
    graph.wantRows(['T-0002', 'T-0099'], false);
    graph.wantRows(['T-0002'], false); // 在途的那一次不重复发
    expect(fake.rowsCalls).toHaveLength(1);
    await settle();
    expect(fake.rowsCalls[0]).toEqual({ ids: ['T-0002', 'T-0099'], refresh: false });
    expect(graph.row('T-0002')?.id).toBe('T-0002');
    expect(graph.row('T-0099')).toBeUndefined();
    expect(graph.hasRow('T-0099')).toBe(true);
    graph.wantRows(['T-0002', 'T-0099'], false);
    await settle();
    expect(fake.rowsCalls).toHaveLength(1);
    graph.wantRows(['T-0003'], false);
    await settle();
    expect(fake.rowsCalls).toHaveLength(2);
  });

  it('keeps what it had across a new round until the new data is here, then fetches everything again', async () => {
    const fake = fakeLoaders();
    const graph = createTraceGraph(fake.relations, fake.rows);
    graph.sync(keys, false, false);
    graph.wantRows(['T-0002'], false);
    await settle();
    const before = graph.relation('task.depends');
    expect(before).toBeDefined();

    // 保存过：关系和行都算旧了，要重取；旧的照旧读得到，不闪。
    graph.sync(keys, false, true);
    expect(graph.relation('task.depends')).toBe(before);
    expect(graph.row('T-0002')).toBeDefined();
    expect(graph.hasRow('T-0002')).toBe(false);
    graph.wantRows(['T-0002'], false);
    await settle();
    expect(fake.relationCalls).toHaveLength(2);
    expect(fake.rowsCalls).toHaveLength(2);
    expect(graph.hasRow('T-0002')).toBe(true);
  });

  it('keeps the error of a relation that failed, and fetches it again on the next round', async () => {
    const fake = fakeLoaders();
    const graph = createTraceGraph(fake.relations, fake.rows);
    fake.fail('task.depends');
    graph.sync(keys, false, false);
    await settle();
    expect(graph.relation('task.depends')).toBeUndefined();
    expect(graph.failure('task.depends')).toEqual(new Error('nope'));
    // 同一轮里不再试。
    graph.sync(keys, false, false);
    await settle();
    expect(fake.relationCalls).toHaveLength(1);
    graph.sync(keys, false, true);
    await settle();
    expect(fake.relationCalls).toHaveLength(2);
    expect(graph.failure('task.depends')).toEqual(new Error('nope'));
  });

  it('abandons what is still loading when the view closes', async () => {
    const fake = fakeLoaders();
    fake.gate();
    const graph = createTraceGraph(fake.relations, fake.rows);
    graph.sync(keys, false, false);
    graph.wantRows(['T-0002'], false);
    graph.close();
    fake.letGo();
    await settle();
    expect(graph.relation('task.depends')).toBeUndefined();
    expect(graph.row('T-0002')).toBeUndefined();
  });
});

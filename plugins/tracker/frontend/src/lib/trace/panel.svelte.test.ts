import { describe, expect, it } from 'vitest';
import type { DocSummary, FieldDef } from '../api/types';
import type { GroupLoader } from './load';
import { createTracePanel, type TraceContext } from './panel.svelte';
import type { GroupData, TraceNode } from './relations';

const field = (name: string, extra: Partial<FieldDef>): FieldDef => ({
  name,
  type: 'string',
  required: false,
  label: name,
  ...extra,
});
const context: TraceContext = {
  types: [
    {
      name: 'task',
      label: 'Task',
      valid: true,
      issues: [],
      fields: [field('depends', { type: 'refs', of: 'task', trace: 'depends' })],
    },
  ],
  collections: [{ name: 'tasks', type: 'task', idPrefix: 'T', idWidth: 4, idFormat: ['prefix', 'number'] }],
};
// 任务的三个组：依赖（上游）、被依赖（下游）、子项。
const groupKeys = ['down:@children', 'down:tasks:depends', 'up:depends'];

const doc = (id: string): DocSummary => ({
  id,
  rev: '',
  collection: 'tasks',
  folder: '',
  path: id + '.md',
  type: 'task',
  title: '任务 ' + id,
  tags: [],
  fields: {},
  editable: true,
  configError: false,
  hasErrors: false,
  issues: [],
});

const empty: GroupData = { items: [], total: 0, facets: null, missing: [] };
// T-0001 的被依赖里有一篇 T-0002：它可以在面板里展开。
const withChild: GroupData = { items: [doc('T-0002')], total: 1, facets: null, missing: [] };

interface Call {
  node: string;
  group: string;
  lang: string;
  refresh: boolean;
}

// 假的取数：记下每一次取的是哪个节点的哪一组；要它慢它就等放行，要它失败它就失败。
function fakeLoader() {
  const calls: Call[] = [];
  const failing = new Set<string>();
  let gated = false;
  const waiting: (() => void)[] = [];
  const loader: GroupLoader = (node, group, lang, refresh) => {
    calls.push({ node: node.id, group: group.key, lang, refresh });
    if (failing.has(node.id)) return Promise.reject(new Error('nope'));
    const data: GroupData = node.id === 'T-0001' && group.key === 'down:tasks:depends' ? withChild : empty;
    if (!gated) return Promise.resolve(data);
    return new Promise((resolve) => {
      waiting.push(() => resolve(data));
    });
  };
  return {
    calls,
    loader,
    fail(id: string): void {
      failing.add(id);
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
const of = (calls: Call[], node: string): string[] => calls.filter((call) => call.node === node).map((call) => call.group).sort();

describe('the state of the trace panel', () => {
  it('loads the root as soon as it is synced, one call per group', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    const root: TraceNode = doc('T-0001');
    panel.sync(root, context, 'en', false, false);
    expect(panel.nodes['T-0001']).toBeUndefined(); // 还没回来
    await settle();
    expect(fake.calls).toHaveLength(3);
    expect(of(fake.calls, 'T-0001')).toEqual(groupKeys);
    expect(fake.calls.every((call) => call.lang === 'en' && !call.refresh)).toBe(true);
    expect(panel.nodes['T-0001']?.error).toBeNull();
    expect(Object.keys(panel.nodes['T-0001']?.byKey ?? {}).sort()).toEqual(groupKeys);
    expect(panel.openIds).toBe('');
  });

  it('passes a forced rescan through only when told to', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    const root: TraceNode = doc('T-0001');
    panel.sync(root, context, 'en', true, true);
    await settle();
    expect(fake.calls.every((call) => call.refresh)).toBe(true);
  });

  it('loads an expanded node only when it is expanded, and keeps its data across a collapse', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    const root: TraceNode = doc('T-0001');
    panel.sync(root, context, 'en', false, false);
    await settle();
    expect(of(fake.calls, 'T-0002')).toEqual([]);

    panel.toggle('T-0002');
    expect(panel.isOpen('T-0002')).toBe(true);
    panel.sync(root, context, 'en', false, false);
    await settle();
    expect(of(fake.calls, 'T-0002')).toEqual(groupKeys);
    // 根节点的数据还是原来那一份：展开不动已经取到的。
    const before = panel.nodes['T-0001'];
    expect(of(fake.calls, 'T-0001')).toEqual(groupKeys);
    expect(panel.nodes['T-0001']).toBe(before);
    expect(panel.openIds).toBe('T-0002');

    // 收起再展开：用缓存，一次都不取。
    const count = fake.calls.length;
    const inner = panel.nodes['T-0002'];
    panel.toggle('T-0002');
    expect(panel.isOpen('T-0002')).toBe(false);
    panel.toggle('T-0002');
    panel.sync(root, context, 'en', false, false);
    await settle();
    expect(fake.calls).toHaveLength(count);
    expect(panel.nodes['T-0002']).toBe(inner);
  });

  it('reloads the root and what is open after a change, and a collapsed node when it is opened again', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    const root: TraceNode = doc('T-0001');
    panel.sync(root, context, 'en', false, false);
    await settle();
    panel.toggle('T-0002');
    panel.sync(root, context, 'en', false, false);
    await settle();
    expect(fake.calls).toHaveLength(6);

    // 保存过：根节点和展开着的 T-0002 都重取。
    const old = panel.nodes['T-0002'];
    panel.sync(root, context, 'en', false, true);
    expect(panel.nodes['T-0002']).toBe(old); // 旧数据留到新的回来，不闪“载入中”
    await settle();
    expect(fake.calls).toHaveLength(12);
    expect(panel.nodes['T-0002']).not.toBe(old);

    // 改动时收起着的节点不重取；再展开它时才算旧了，这时取。
    panel.toggle('T-0002');
    panel.sync(root, context, 'en', false, true);
    await settle();
    expect(fake.calls).toHaveLength(15);
    panel.toggle('T-0002');
    panel.sync(root, context, 'en', false, false);
    await settle();
    expect(fake.calls).toHaveLength(18);
  });

  it('nothing is fetched again when a sync changes nothing', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    const root: TraceNode = doc('T-0001');
    panel.sync(root, context, 'en', false, false);
    await settle();
    panel.sync(root, context, 'en', false, false);
    await settle();
    expect(fake.calls).toHaveLength(3);
  });

  it('keeps the error of a node that failed, and does not touch the others', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    const root: TraceNode = doc('T-0001');
    panel.sync(root, context, 'en', false, false);
    await settle();
    fake.fail('T-0002');
    panel.toggle('T-0002');
    panel.sync(root, context, 'en', false, false);
    await settle();
    expect(panel.nodes['T-0002']?.error).toEqual(new Error('nope'));
    expect(panel.nodes['T-0002']?.byKey).toEqual({});
    expect(panel.nodes['T-0001']?.error).toBeNull();
  });

  it('throws away what comes back after it was aborted', async () => {
    const fake = fakeLoader();
    fake.gate();
    const panel = createTracePanel(fake.loader);
    const root: TraceNode = doc('T-0001');
    const controller = panel.sync(root, context, 'en', false, false);
    controller.abort();
    fake.letGo();
    await settle();
    expect(panel.nodes['T-0001']).toBeUndefined();
  });

  it('starts over when the document changes', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync(doc('T-0001'), context, 'en', false, false);
    await settle();
    panel.toggle('T-0002');
    panel.sync(doc('T-0001'), context, 'en', false, false);
    await settle();
    expect(panel.openIds).toBe('T-0002');

    // 换了一篇：上一篇展开着的和取过的都不相干，哪怕新的一篇就是刚才展开过的那一篇。
    const calls = fake.calls.length;
    panel.sync(doc('T-0002'), context, 'en', false, false);
    expect(panel.openIds).toBe('');
    await settle();
    expect(panel.nodes['T-0001']).toBeUndefined();
    expect(fake.calls.slice(calls).every((call) => call.node === 'T-0002')).toBe(true);
    expect(fake.calls).toHaveLength(calls + 3);
  });
});

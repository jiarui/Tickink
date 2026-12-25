import { describe, expect, it } from 'vitest';
import type { DocumentTrace, TraceGroup } from '../api/types';
import type { TraceLoader } from './panel.svelte';
import { createTracePanel } from './panel.svelte';

// 任务的三个组：依赖（上游）、被依赖（下游）、子项。照引擎送来的样子。
const groupsOf = (node: string): TraceGroup[] => {
  const made = (key: string, side: TraceGroup['side'], kind: TraceGroup['kind'], field: string): TraceGroup => ({
    key,
    side,
    kind,
    holderType: 'task',
    field,
    targetTypes: ['task'],
    collections: ['tasks'],
    inbound: side === 'upstream' ? [] : [{ collection: 'tasks', type: 'task', field }],
    ids: side === 'upstream' ? [] : null,
    total: 0,
    items: [],
    nonDropped: 0,
    lifecycleDistribution: null,
    progress: [],
    uncovered: false,
    unsourced: false,
    missing: [],
  });
  const downstream = made('down:tasks:depends', 'downstream', 'field', 'depends');
  return [
    made('up:depends', 'upstream', 'field', 'depends'),
    node === 'T-0001'
      ? {
          ...downstream,
          total: 1,
          // T-0001 的被依赖里有一篇 T-0002：它可以在面板里展开。
          items: [
            {
              id: 'T-0002',
              number: 'T-0002',
              canHaveChildren: true,
              childFolder: 'T-0002',
              title: '任务 T-0002',
              type: 'task',
              collection: 'tasks',
              folder: '',
              lifecycle: '',
              dropped: false,
              hasErrors: false,
              expandable: true,
            },
          ],
        }
      : downstream,
    made('down:@children', 'downstream', 'children', ''),
  ];
};
const traceOf = (node: string): DocumentTrace => ({ groups: groupsOf(node) });
// 引擎给的顺序：上游、下游、子项。
const groupKeys = ['up:depends', 'down:tasks:depends', 'down:@children'];

interface Call {
  node: string;
  refresh: boolean;
}

// 假的取数：记下每一次取的是哪个节点；要它慢它就等放行，要它失败它就失败。一个节点一个请求。
function fakeLoader() {
  const calls: Call[] = [];
  const failing = new Set<string>();
  let gated = false;
  const waiting: (() => void)[] = [];
  const loader: TraceLoader = (node, refresh) => {
    calls.push({ node, refresh });
    if (failing.has(node)) return Promise.reject(new Error('nope'));
    if (!gated) return Promise.resolve(traceOf(node));
    return new Promise((resolve) => {
      waiting.push(() => resolve(traceOf(node)));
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
const nodesCalled = (calls: Call[]): string[] => calls.map((call) => call.node);

describe('the state of the trace panel', () => {
  it('loads the root as soon as it is synced, with one request that carries every group', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    expect(panel.nodes['T-0001']).toBeUndefined(); // 还没回来
    await settle();
    expect(nodesCalled(fake.calls)).toEqual(['T-0001']);
    expect(fake.calls[0].refresh).toBe(false);
    expect(panel.nodes['T-0001']?.error).toBeNull();
    expect(panel.nodes['T-0001']?.groups.map((group) => group.key)).toEqual(groupKeys);
    expect(panel.openIds).toBe('');
  });

  it('passes a forced rescan through only when told to', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', true, false);
    await settle();
    expect(fake.calls.every((call) => call.refresh)).toBe(true);
  });

  it('loads an expanded node only when it is expanded, and keeps its data across a collapse', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    await settle();
    expect(nodesCalled(fake.calls)).toEqual(['T-0001']);

    panel.toggle('T-0002');
    expect(panel.isOpen('T-0002')).toBe(true);
    panel.sync('T-0001', false, false);
    await settle();
    // 展开一个节点是又一个单篇追溯：一个请求。
    expect(nodesCalled(fake.calls)).toEqual(['T-0001', 'T-0002']);
    // 根节点的数据还是原来那一份：展开不动已经取到的。
    const before = panel.nodes['T-0001'];
    expect(panel.nodes['T-0001']).toBe(before);
    expect(panel.openIds).toBe('T-0002');

    // 收起再展开：用缓存，一次都不取。
    panel.toggle('T-0002');
    expect(panel.isOpen('T-0002')).toBe(false);
    panel.toggle('T-0002');
    panel.sync('T-0001', false, false);
    await settle();
    expect(fake.calls).toHaveLength(2);
    expect(panel.nodes['T-0002']).toBeDefined();
  });

  it('reloads the root and what is open after a change, and a collapsed node when it is opened again', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    await settle();
    panel.toggle('T-0002');
    panel.sync('T-0001', false, false);
    await settle();
    expect(fake.calls).toHaveLength(2);

    // 保存过：根节点和展开着的 T-0002 都重取。
    const old = panel.nodes['T-0002'];
    panel.sync('T-0001', false, true);
    expect(panel.nodes['T-0002']).toBe(old); // 旧数据留到新的回来，不闪“载入中”
    await settle();
    expect(fake.calls).toHaveLength(4);
    expect(panel.nodes['T-0002']).not.toBe(old);

    // 改动时收起着的节点不重取；再展开它时才算旧了，这时取。
    panel.toggle('T-0002');
    panel.sync('T-0001', false, true);
    await settle();
    expect(fake.calls).toHaveLength(5);
    panel.toggle('T-0002');
    panel.sync('T-0001', false, false);
    await settle();
    expect(fake.calls).toHaveLength(6);
  });

  it('nothing is fetched again when a sync changes nothing', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    await settle();
    panel.sync('T-0001', false, false);
    await settle();
    expect(fake.calls).toHaveLength(1);
  });

  it('keeps the error of a node that failed, and does not touch the others', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    await settle();
    fake.fail('T-0002');
    panel.toggle('T-0002');
    panel.sync('T-0001', false, false);
    await settle();
    expect(panel.nodes['T-0002']?.error).toEqual(new Error('nope'));
    expect(panel.nodes['T-0002']?.groups).toEqual([]);
    expect(panel.nodes['T-0001']?.error).toBeNull();
  });

  it('throws away what comes back after the panel was closed', async () => {
    const fake = fakeLoader();
    fake.gate();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    panel.close();
    fake.letGo();
    await settle();
    expect(panel.nodes['T-0001']).toBeUndefined();
  });

  it('does not ask twice for a node that is still loading', async () => {
    const fake = fakeLoader();
    fake.gate();
    const panel = createTracePanel(fake.loader);
    // 换了一篇文档之后，调用方的效应常常紧接着再跑一次：在途的留着，不重复发。
    panel.sync('T-0001', false, true);
    panel.sync('T-0001', false, false);
    expect(fake.calls).toHaveLength(1);
    fake.letGo();
    await settle();
    expect(panel.nodes['T-0001']?.groups.map((group) => group.key)).toEqual(groupKeys);
    panel.sync('T-0001', false, false);
    await settle();
    expect(fake.calls).toHaveLength(1);
  });

  it('abandons what is still loading when the document changes, and fetches again on a new round', async () => {
    const fake = fakeLoader();
    fake.gate();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    panel.sync('T-0002', false, false);
    fake.letGo();
    await settle();
    // 上一篇的在途请求不要了：回来也不放进去。
    expect(panel.nodes['T-0001']).toBeUndefined();
    expect(panel.nodes['T-0002']?.groups.map((group) => group.key)).toEqual(groupKeys);

    // 保存过：上一轮在途的也是旧的，作废了重取；同一个节点同一轮还是只发一个。
    fake.gate();
    panel.sync('T-0002', false, true);
    panel.sync('T-0002', false, true);
    fake.letGo();
    await settle();
    expect(fake.calls.filter((call) => call.node === 'T-0002')).toHaveLength(3);
    expect(panel.nodes['T-0002']?.groups.map((group) => group.key)).toEqual(groupKeys);
  });

  it('starts over when the document changes', async () => {
    const fake = fakeLoader();
    const panel = createTracePanel(fake.loader);
    panel.sync('T-0001', false, false);
    await settle();
    panel.toggle('T-0002');
    panel.sync('T-0001', false, false);
    await settle();
    expect(panel.openIds).toBe('T-0002');

    // 换了一篇：上一篇展开着的和取过的都不相干，哪怕新的一篇就是刚才展开过的那一篇。
    panel.sync('T-0002', false, false);
    expect(panel.openIds).toBe('');
    await settle();
    expect(panel.nodes['T-0001']).toBeUndefined();
    expect(nodesCalled(fake.calls)).toEqual(['T-0001', 'T-0002', 'T-0002']);
  });
});

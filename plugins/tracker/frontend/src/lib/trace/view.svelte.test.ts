import { describe, expect, it } from 'vitest';
import type { DocumentTrace, TraceGroup } from '../api/types';
import { createTraceView, type HeadsLoader, type NodeLoader } from './view.svelte';

// 引擎给的组：组头没有行，全的组带第一页。键的末尾记它是第几次取回来的，换了一轮时好认。
const groupsOf = (round: number, withRows: boolean): TraceGroup[] => {
  const made = (key: string, side: TraceGroup['side'], kind: TraceGroup['kind'], field: string): TraceGroup => ({
    key: `${key}#${round}`,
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
  const downstream = made('down:task:depends', 'downstream', 'field', 'depends');
  // 被依赖里有一篇 T-0002，只有全的组才带着它的行。
  downstream.total = 1;
  if (withRows) {
    downstream.items = [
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
    ];
  }
  return [made('up:depends', 'upstream', 'field', 'depends'), downstream, made('down:@children', 'downstream', 'children', '')];
};

interface Call {
  id: string;
  refresh: boolean;
}

// 假的取组头：记下每一批要的是哪些编号；要它慢它就等放行，要它失败它就失败。
function fakeHeads() {
  const calls: { ids: string[]; refresh: boolean }[] = [];
  const failing = new Set<string>();
  let gated = false;
  const waiting: (() => void)[] = [];
  const loader: HeadsLoader = (ids, refresh) => {
    calls.push({ ids: [...ids], refresh });
    if (ids.some((id) => failing.has(id))) return Promise.reject(new Error('nope'));
    const round = calls.length;
    const answer = () => ids.map((id) => ({ id, groups: groupsOf(round, false) }));
    if (!gated) return Promise.resolve(answer());
    return new Promise((resolve) => {
      waiting.push(() => resolve(answer()));
    });
  };
  return {
    calls,
    loader,
    fail(id: string): void {
      failing.add(id);
    },
    forgive(): void {
      failing.clear();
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

// 假的取全的组，一个节点一个请求。
function fakeNodes() {
  const calls: Call[] = [];
  const failing = new Set<string>();
  let gated = false;
  const waiting: (() => void)[] = [];
  const loader: NodeLoader = (id, refresh) => {
    calls.push({ id, refresh });
    if (failing.has(id)) return Promise.reject(new Error('nope'));
    const round = calls.length;
    const answer = (): DocumentTrace => ({ groups: groupsOf(round, true) });
    if (!gated) return Promise.resolve(answer());
    return new Promise((resolve) => {
      waiting.push(() => resolve(answer()));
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

describe('the state of the trace view', () => {
  it('asks for the heads of the rows it is synced with, in one request', async () => {
    const heads = fakeHeads();
    const view = createTraceView(heads.loader, fakeNodes().loader);
    view.sync(['P-0001', 'P-0002', 'P-0003'], [], false, false);
    expect(heads.calls.map((call) => call.ids)).toEqual([['P-0001', 'P-0002', 'P-0003']]);
    await settle();
    expect(view.nodeOf('P-0002')).toMatchObject({ full: false, error: null });
    expect(view.nodeOf('P-0002')?.groups).toEqual(groupsOf(1, false));
    expect(view.error).toBeNull();
  });

  it('asks again only for what it does not have, and nothing when a sync changes nothing', async () => {
    const heads = fakeHeads();
    const view = createTraceView(heads.loader, fakeNodes().loader);
    view.sync(['P-0001', 'P-0002'], [], false, false);
    await settle();
    view.sync(['P-0001', 'P-0002'], [], false, false);
    expect(heads.calls.length).toBe(1);
    view.sync(['P-0002', 'P-0003'], [], false, false);
    expect(heads.calls.map((call) => call.ids)).toEqual([
      ['P-0001', 'P-0002'],
      ['P-0003'],
    ]);
  });

  it('asks in batches of the limit, the next one only after the last one is back', async () => {
    const heads = fakeHeads();
    const view = createTraceView(heads.loader, fakeNodes().loader);
    const ids = Array.from({ length: 501 }, (_, at) => `P-${String(at).padStart(4, '0')}`);
    view.sync(ids, [], false, false);
    expect(heads.calls.map((call) => call.ids.length)).toEqual([500]);
    await settle();
    expect(heads.calls.map((call) => call.ids.length)).toEqual([500, 1]);
    expect(view.nodeOf('P-0500')).toBeDefined();
  });

  it('passes a forced rescan to the requests it starts, and not to the ones after', async () => {
    const heads = fakeHeads();
    const nodes = fakeNodes();
    const view = createTraceView(heads.loader, nodes.loader);
    view.sync(['P-0001', 'P-0002'], ['P-0003'], true, true);
    await settle();
    expect(heads.calls.map((call) => call.refresh)).toEqual([true]);
    expect(nodes.calls.map((call) => call.refresh)).toEqual([true]);
    view.sync(['P-0004'], ['P-0005'], false, false);
    await settle();
    expect(heads.calls.map((call) => call.refresh)).toEqual([true, false]);
    expect(nodes.calls.map((call) => call.refresh)).toEqual([true, false]);
  });

  it('loads the full groups of the open rows, and keeps them when heads arrive later', async () => {
    const heads = fakeHeads();
    const nodes = fakeNodes();
    const view = createTraceView(heads.loader, nodes.loader);
    heads.gate();
    view.sync(['P-0001', 'P-0002'], ['P-0001'], false, false);
    await settle();
    // 全的组先到：带着行。
    expect(view.nodeOf('P-0001')).toMatchObject({ full: true, error: null });
    expect(view.nodeOf('P-0001')?.groups[1].items.map((row) => row.id)).toEqual(['T-0002']);
    expect(view.nodeOf('P-0002')).toBeUndefined();
    // 组头后到：不盖掉全的组。
    heads.letGo();
    await settle();
    expect(view.nodeOf('P-0001')?.full).toBe(true);
    expect(view.nodeOf('P-0002')).toMatchObject({ full: false });
    // 再同步一次都不重取。
    view.sync(['P-0001', 'P-0002'], ['P-0001'], false, false);
    expect(heads.calls.length).toBe(1);
    expect(nodes.calls.length).toBe(1);
  });

  it('reloads everything on a new round and keeps the old data until the new is here', async () => {
    const heads = fakeHeads();
    const nodes = fakeNodes();
    const view = createTraceView(heads.loader, nodes.loader);
    view.sync(['P-0001'], ['P-0001'], false, false);
    await settle();
    expect(view.nodeOf('P-0001')?.groups[0].key).toBe('up:depends#1');
    heads.gate();
    nodes.gate();
    view.sync(['P-0001'], ['P-0001'], false, true);
    expect(heads.calls.length).toBe(2);
    expect(nodes.calls.length).toBe(2);
    // 新的还没回来：旧的全的组照旧读得到。
    expect(view.nodeOf('P-0001')).toMatchObject({ full: true });
    expect(view.nodeOf('P-0001')?.groups[0].key).toBe('up:depends#1');
    // 新的组头先回来：旧的全的组还留着，不闪“载入中”。
    heads.letGo();
    await settle();
    expect(view.nodeOf('P-0001')).toMatchObject({ full: true });
    nodes.letGo();
    await settle();
    expect(view.nodeOf('P-0001')).toMatchObject({ full: true });
    expect(view.nodeOf('P-0001')?.groups[0].key).toBe('up:depends#2');
  });

  it('keeps the error of a heads batch, and asks for those rows again next time', async () => {
    const heads = fakeHeads();
    const view = createTraceView(heads.loader, fakeNodes().loader);
    heads.fail('P-0002');
    view.sync(['P-0001', 'P-0002'], [], false, false);
    await settle();
    expect(view.error).toBeInstanceOf(Error);
    expect(view.nodeOf('P-0001')).toBeUndefined();
    expect(view.nodeOf('P-0002')).toBeUndefined();
    // 没取到的不算要过了：重试时再要一遍，取到了错误就清掉。
    heads.forgive();
    view.sync(['P-0001', 'P-0002'], [], false, false);
    expect(heads.calls.length).toBe(2);
    await settle();
    expect(view.error).toBeNull();
    expect(view.nodeOf('P-0002')).toBeDefined();
  });

  it('keeps the error of a node whose full groups failed, and does not touch the others', async () => {
    const nodes = fakeNodes();
    const view = createTraceView(fakeHeads().loader, nodes.loader);
    nodes.fail('P-0002');
    view.sync(['P-0001', 'P-0002'], ['P-0001', 'P-0002'], false, false);
    await settle();
    expect(view.nodeOf('P-0002')).toMatchObject({ full: false });
    expect(view.nodeOf('P-0002')?.error).toBeInstanceOf(Error);
    expect(view.nodeOf('P-0001')).toMatchObject({ full: true, error: null });
    // 一个节点没取到不是视图的错：顶上的错误条是给整批组头的。
    expect(view.error).toBeNull();
  });

  it('does not ask twice for a node whose full groups are still loading', async () => {
    const nodes = fakeNodes();
    const view = createTraceView(fakeHeads().loader, nodes.loader);
    nodes.gate();
    view.sync([], ['P-0001'], false, false);
    view.sync([], ['P-0001'], false, false);
    await settle();
    expect(nodes.calls.length).toBe(1);
    nodes.letGo();
    await settle();
    expect(view.nodeOf('P-0001')).toMatchObject({ full: true });
  });

  it('throws away what comes back after the view was closed', async () => {
    const heads = fakeHeads();
    const nodes = fakeNodes();
    const view = createTraceView(heads.loader, nodes.loader);
    heads.gate();
    nodes.gate();
    view.sync(['P-0001'], ['P-0001'], false, false);
    await settle();
    view.close();
    heads.letGo();
    nodes.letGo();
    await settle();
    expect(view.nodeOf('P-0001')).toBeUndefined();
  });

  it('abandons what is still loading when a new round starts, and takes only the new data', async () => {
    const heads = fakeHeads();
    const nodes = fakeNodes();
    const view = createTraceView(heads.loader, nodes.loader);
    heads.gate();
    nodes.gate();
    view.sync(['P-0001'], ['P-0001'], false, false);
    await settle();
    view.sync(['P-0001'], ['P-0001'], false, true);
    // 上一轮的在途放行：它们的结果属于旧的一轮，不要。
    heads.letGo();
    nodes.letGo();
    await settle();
    expect(heads.calls.length).toBe(2);
    expect(nodes.calls.length).toBe(2);
    expect(view.nodeOf('P-0001')?.groups[0].key).toBe('up:depends#2');
  });
});

import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import type { Projection, ProjectionDoc, ProjectionRelation } from './projection';
import { SemanticSession, type SemanticLoad, sameProjection } from './session';

// 假时钟：计时器由测试拨动。取数由测试给：每次调用记一笔，返回什么、什么时候返回都由测试定。
function harness() {
  const timers: { run: () => void; ms: number }[] = [];
  // 取消计时器就是从队列里拿掉：被顶掉的保存不该再去取。
  const calls: { resolve: (load: SemanticLoad) => void; reject: (error: unknown) => void; signal: AbortSignal; since: string | undefined }[] = [];
  const session = new SemanticSession(
    (signal, since) =>
      new Promise((resolve, reject) => {
        calls.push({ resolve, reject, signal, since });
      }),
    {
      debounceMs: 400,
      setTimer: (run, ms) => {
        const entry = { run, ms };
        timers.push(entry);
        return entry;
      },
      clearTimer: (handle) => {
        const at = timers.indexOf(handle as { run: () => void; ms: number });
        if (at >= 0) timers.splice(at, 1);
      },
    },
  );
  return {
    session,
    calls,
    timers,
    fire(): void {
      const timer = timers.shift();
      timer?.run();
    },
    // 回应第 n 次取数（从 0 数）。
    answer(at: number, load: SemanticLoad): void {
      calls[at].resolve(load);
    },
    fail(at: number, error: unknown): void {
      calls[at].reject(error);
    },
  };
}

const task: TypeDef = {
  name: 'task',
  label: 'task',
  valid: true,
  file: 'types/task.yaml',
  issues: [],
  extensions: { semantics: 'trace/v1' },
  extensionLines: {},
  fields: [
    { name: 'title', label: 'title', required: false, symmetric: false, type: 'string', extensions: {}, extensionLines: {} },
    { name: 'state', label: 'state', required: false, symmetric: false, type: 'enum', values: ['todo', 'done'], extensions: { done: ['done'] }, extensionLines: {} },
  ],
};

function doc(id: string, state: string | null): ProjectionDoc {
  return { id, path: `tasks/${id}.md`, number: id, type: 'task', collection: 'tasks', fields: { state }, fieldLines: { state: 3 } };
}

function load(states: Record<string, string | null>, types: TypeDef[] = [task]): SemanticLoad {
  const projection: Projection = { docs: Object.entries(states).map(([id, state]) => doc(id, state)), relations: [] };
  return { types, projection };
}

describe('rounds', () => {
  it('the first load makes round 1 ready with fresh semantics', async () => {
    const h = harness();
    const pending = h.session.load();
    expect(h.session.current).toMatchObject({ index: 1, state: 'loading', semantics: null });
    expect(h.calls).toHaveLength(1);
    h.answer(0, load({ 'T-1': 'todo' }));
    const round = await pending;
    expect(round).toMatchObject({ index: 1, state: 'ready', reused: false });
    expect(round.semantics?.projection.docs).toHaveLength(1);
  });

  it('a late response from a superseded round is discarded and never covers the newer one', async () => {
    const h = harness();
    const first = h.session.load();
    // 第一次还没回来就换了轮：立刻重取。
    const second = h.session.invalidate('now');
    expect(h.session.current.index).toBe(2);
    expect(h.calls).toHaveLength(2);
    h.answer(1, load({ 'T-1': 'done' }));
    expect((await second).semantics?.projection.docs[0].fields.state).toBe('done');
    // 旧轮的等待者早就被顶掉了：拿被顶掉当时的那一轮回去。
    expect((await first).index).toBe(2);
    // 旧轮的响应这时才到：丢掉，当前轮一动不动。
    const current = h.session.current;
    h.answer(0, load({ 'T-1': 'todo' }));
    await Promise.resolve();
    expect(h.session.current).toBe(current);
    expect(h.session.current.semantics?.projection.docs[0].fields.state).toBe('done');
  });

  it('a superseded fetch is aborted, and its rejection is swallowed by the newer round', async () => {
    const h = harness();
    const first = h.session.load();
    const second = h.session.load();
    expect(h.calls).toHaveLength(2);
    // 换轮就把还在飞的旧取数中止：不等它自己回来。
    expect(h.calls[0].signal.aborted).toBe(true);
    expect(h.calls[1].signal.aborted).toBe(false);
    // 被中止的取数以失败收场：错误不落到任何一轮上，新轮照常就绪。
    h.fail(0, new Error('aborted'));
    h.answer(1, load({ 'T-1': 'done' }));
    expect(await second).toMatchObject({ index: 2, state: 'ready', reused: false });
    // 被顶掉的等待者拿顶掉当时的那一轮回去。
    expect((await first).index).toBe(2);
    await Promise.resolve();
    expect(h.session.current).toMatchObject({ index: 2, state: 'ready' });
    expect(h.session.current.semantics?.projection.docs[0].fields.state).toBe('done');
  });

  it('while a new round loads the old conclusions stay on display', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo' }));
    const before = (await first).semantics;
    const second = h.session.invalidate('now');
    expect(h.session.current).toMatchObject({ index: 2, state: 'loading' });
    expect(h.session.current.semantics).toBe(before);
    h.answer(1, load({ 'T-1': 'done' }));
    await second;
    expect(h.session.current.semantics).not.toBe(before);
  });

  it('a failed load keeps the old conclusions and reports the error', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo' }));
    const before = (await first).semantics;
    const second = h.session.invalidate('now');
    h.fail(1, new Error('offline'));
    expect(await second).toMatchObject({ state: 'error', semantics: before, error: new Error('offline') });
    expect(h.session.current.semantics).toBe(before);
    // 第一次就失败：没有结论，状态是 error。
    const fresh = harness();
    const pending = fresh.session.load();
    fresh.fail(0, new Error('boom'));
    expect(await pending).toMatchObject({ state: 'error', semantics: null });
  });

  it('invalidate without refetch just moves the round on and keeps the conclusions', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo' }));
    const before = (await first).semantics;
    expect(await h.session.invalidate('none')).toMatchObject({ index: 2, state: 'ready', semantics: before });
    expect(h.calls).toHaveLength(1);
    expect(h.timers).toHaveLength(0);
  });

  it('listeners hear every change and can unsubscribe; dispose aborts the load in flight', async () => {
    const h = harness();
    const seen: number[] = [];
    const off = h.session.subscribe((round) => seen.push(round.index));
    const pending = h.session.load();
    h.answer(0, load({ 'T-1': 'todo' }));
    await pending;
    expect(seen).toEqual([1, 1]);
    off();
    const second = h.session.load();
    h.session.dispose();
    expect(h.calls[1].signal.aborted).toBe(true);
    expect(await second).toMatchObject({ index: 2, state: 'loading' });
    expect(seen).toEqual([1, 1]);
  });
});

describe('saves', () => {
  it('a body-only save reuses the very same semantics object: the slice did not change, nothing is recomputed', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo', 'T-2': 'done' }));
    const before = (await first).semantics!;
    // 结论先算过一部分：复用后这些缓存还在。
    before.warm();
    const saved = h.session.saved();
    expect(h.session.current).toMatchObject({ index: 2, state: 'loading', semantics: before });
    // 去抖：停顿之前不取。
    expect(h.calls).toHaveLength(1);
    expect(h.timers[0]?.ms).toBe(400);
    h.fire();
    expect(h.calls).toHaveLength(2);
    // 新投影是另一个对象，但字段和边一样。
    h.answer(1, load({ 'T-1': 'todo', 'T-2': 'done' }));
    const round = await saved;
    expect(round).toMatchObject({ index: 2, state: 'ready', reused: true });
    expect(round.semantics).toBe(before);
  });

  it('a state change gets a new semantics object with the new conclusions', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo', 'T-2': 'done' }));
    const before = (await first).semantics!;
    const saved = h.session.saved();
    h.fire();
    h.answer(1, load({ 'T-1': 'done', 'T-2': 'done' }));
    const round = await saved;
    expect(round.reused).toBe(false);
    expect(round.semantics).not.toBe(before);
    expect(round.semantics?.doc('T-1')?.fields.state).toBe('done');
  });

  it('typing storms collapse into one refetch; a reload refetches at once', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo' }));
    await first;
    const a = h.session.saved();
    const b = h.session.saved();
    const c = h.session.saved();
    // 三次保存只留一个计时器：后来的保存把前面的顶掉，停顿后只取一次。
    expect(h.timers).toHaveLength(1);
    expect(h.session.current.index).toBe(4);
    h.fire();
    expect(h.calls).toHaveLength(2);
    h.answer(1, load({ 'T-1': 'todo' }));
    // 前两次保存的等待者被后来的保存顶掉了：各拿被顶掉当时的那一轮；最后一次等到取回来。
    expect((await a).index).toBe(3);
    expect((await b).index).toBe(4);
    expect(await c).toMatchObject({ index: 4, reused: true });
    // 去抖计时还没到就点“重新读取”：立刻取，计时器作废。
    const waiting = h.session.saved();
    const reload = h.session.invalidate('now');
    expect(h.calls).toHaveLength(3);
    h.answer(2, load({ 'T-1': 'done' }));
    expect((await waiting).index).toBe(6);
    expect((await reload).semantics?.doc('T-1')?.fields.state).toBe('done');
    h.fire();
    expect(h.calls).toHaveLength(3);
  });

  it('a changed declaration recomputes even when the projection is the same', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo' }));
    await first;
    const edited: TypeDef = { ...task, fields: task.fields.map((field) => (field.name === 'state' ? { ...field, extensions: { done: ['todo'] } } : field)) };
    const second = h.session.invalidate('now');
    h.answer(1, load({ 'T-1': 'todo' }, [edited]));
    const round = await second;
    expect(round.reused).toBe(false);
    expect(round.semantics?.decl.byName.get('task')?.fields[1].done).toEqual(['todo']);
  });

  it('a save response is never used to patch the cache: only the refetched projection counts', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, load({ 'T-1': 'todo' }));
    const before = (await first).semantics!;
    // 界面拿着 saved.fields 即时显示；协调层只换轮、不碰结论。
    const saved = h.session.saved();
    expect(h.session.current.semantics).toBe(before);
    expect(before.doc('T-1')?.fields.state).toBe('todo');
    h.fire();
    h.answer(1, load({ 'T-1': 'done' }));
    await saved;
    expect(before.doc('T-1')?.fields.state).toBe('todo');
    expect(h.session.current.semantics?.doc('T-1')?.fields.state).toBe('done');
  });
});

describe('deltas', () => {
  // 回应之后会话要再走几步才会发起补取整份：等这些微任务跑完。
  const flush = () => new Promise<void>((resolve) => setTimeout(resolve, 0));
  // 带 depends 的声明：增量里的边要有地方落。
  const taskWithDeps: TypeDef = {
    ...task,
    fields: [
      ...task.fields,
      { name: 'depends', label: 'depends', required: false, symmetric: false, type: 'refs', of: ['task'], extensions: {}, extensionLines: {} },
    ],
  };
  const depends = (edges: [string, string][]): ProjectionRelation => ({ relation: 'task.depends', edges });
  // 整份：三篇，T-1 和 T-3 都依赖 T-2。
  // 版本令牌不透明，测试用固定 epoch 的字符串核对“原样保存、原样回传”。
  const token = (version: number): string => `epoch:${version}`;
  const whole = (version: number): SemanticLoad => ({
    types: [taskWithDeps],
    projection: {
      docs: [doc('T-1', 'todo'), doc('T-2', 'todo'), doc('T-3', 'todo')],
      relations: [depends([['T-1', 'T-2'], ['T-3', 'T-2']])],
      version: token(version),
    },
  });
  const delta = (version: number, docs: ProjectionDoc[], edges: [string, string][]): SemanticLoad => ({
    types: [taskWithDeps],
    projection: { docs, relations: [depends(edges)], version: token(version), delta: true },
  });

  it('the first load asks without since and the next round carries the version it got', async () => {
    const h = harness();
    const first = h.session.load();
    expect(h.calls[0].since).toBeUndefined();
    h.answer(0, whole(7));
    await first;
    const saved = h.session.saved();
    h.fire();
    expect(h.calls[1].since).toBe('epoch:7');
    h.answer(1, delta(8, [], []));
    const round = await saved;
    expect(round).toMatchObject({ state: 'ready', reused: true });
    expect(round.semantics).toBe(h.session.current.semantics);
    // 空的增量：手里那份原样沿用，下一轮带新的版本号。
    const again = h.session.saved();
    h.fire();
    expect(h.calls[2].since).toBe('epoch:8');
    h.answer(2, delta(8, [], []));
    await again;
  });

  it('a delta with one changed document is merged into the held projection, in the whole projection order', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, whole(7));
    const before = (await first).semantics!;
    const saved = h.session.saved();
    h.fire();
    // T-3 改成 done，依赖改成 T-1：增量只带它和它的边。
    h.answer(1, delta(9, [doc('T-3', 'done')], [['T-3', 'T-1']]));
    const round = await saved;
    expect(round.reused).toBe(false);
    const after = round.semantics!;
    expect(after).not.toBe(before);
    // 合出来的是完整的一份：文档还是三篇、位置不变，边按持有方归位，T-1 的边留着。
    expect(after.projection.docs.map((item) => item.id)).toEqual(['T-1', 'T-2', 'T-3']);
    expect(after.doc('T-3')?.fields.state).toBe('done');
    expect(after.projection.relations[0].edges).toEqual([['T-1', 'T-2'], ['T-3', 'T-1']]);
    expect(after.projection.version).toBe('epoch:9');
    // 之后哪一轮取到整份（比如引擎重建过），内容和手里的一样，就还是沿用。
    const savedAgain = h.session.saved();
    h.fire();
    expect(h.calls[2].since).toBe('epoch:9');
    h.answer(2, {
      types: [taskWithDeps],
      projection: {
        docs: [doc('T-1', 'todo'), doc('T-2', 'todo'), doc('T-3', 'done')],
        relations: [depends([['T-1', 'T-2'], ['T-3', 'T-1']])],
        version: 'epoch:20',
      },
    });
    const settled = await savedAgain;
    expect(settled.reused).toBe(true);
    expect(settled.semantics).toBe(after);
  });

  it('a delta whose content is the same as what is held reuses the semantics: a body-only save', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, whole(7));
    const before = (await first).semantics!;
    before.warm();
    const saved = h.session.saved();
    h.fire();
    h.answer(1, delta(8, [doc('T-2', 'todo')], []));
    const round = await saved;
    expect(round.reused).toBe(true);
    expect(round.semantics).toBe(before);
  });

  it('a delta that does not fit the held projection falls back to a whole fetch in the same round', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, whole(7));
    const before = (await first).semantics!;
    const saved = h.session.saved();
    h.fire();
    // 手里没有 T-4：合不了。
    h.answer(1, delta(9, [doc('T-4', 'todo')], []));
    await flush();
    expect(h.calls).toHaveLength(3);
    expect(h.calls[2].since).toBeUndefined();
    h.answer(2, whole(9));
    const round = await saved;
    expect(round.reused).toBe(true);
    expect(round.semantics).toBe(before);
  });

  it('a failed fallback keeps the old conclusions, reports the error and still asks since the version it holds', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, whole(7));
    const before = (await first).semantics!;
    const saved = h.session.saved();
    h.fire();
    h.answer(1, delta(9, [doc('T-4', 'todo')], []));
    await flush();
    expect(h.calls).toHaveLength(3);
    // 补取整份失败：这一轮是错误，旧结论留着，手里的版本号不前进，下一轮还从 epoch:7 问起。
    const offline = new Error('offline');
    h.fail(2, offline);
    const round = await saved;
    expect(round.state).toBe('error');
    expect(round.semantics).toBe(before);
    expect(round.error).toBe(offline);
    const again = h.session.saved();
    h.fire();
    expect(h.calls[3].since).toBe('epoch:7');
    h.answer(3, whole(9));
    await again;
  });

  it('a delta that arrives without a version is merged, and the next round asks for the whole again', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, whole(7));
    await first;
    const saved = h.session.saved();
    h.fire();
    const { projection, ...rest } = delta(8, [], []);
    delete projection.version;
    h.answer(1, { ...rest, projection });
    const round = await saved;
    expect(round.state).toBe('ready');
    // 手里没有可回传的版本：下一轮不带 since，拿整份。
    const again = h.session.saved();
    h.fire();
    expect(h.calls[2].since).toBeUndefined();
    h.answer(2, whole(9));
    await again;
  });

  it('a delta that arrives after the declaration changed is not merged', async () => {
    const h = harness();
    const first = h.session.load();
    h.answer(0, whole(7));
    await first;
    const saved = h.session.saved();
    h.fire();
    h.answer(1, { ...delta(9, [doc('T-3', 'done')], []), types: [task] });
    await flush();
    expect(h.calls).toHaveLength(3);
    expect(h.calls[2].since).toBeUndefined();
    // 新的声明没有 depends 字段，整份里也就没有这条关系。
    h.answer(2, { types: [task], projection: { docs: [doc('T-1', 'todo'), doc('T-2', 'todo'), doc('T-3', 'todo')], relations: [], version: 'epoch:9' } });
    const round = await saved;
    expect(round.reused).toBe(false);
    expect(round.semantics?.doc('T-3')?.fields.state).toBe('todo');
  });

  it('a response without a version (an old engine) is taken as the whole and nothing is asked since', async () => {
    const h = harness();
    const first = h.session.load();
    const { projection, ...rest } = whole(7);
    delete projection.version;
    h.answer(0, { ...rest, projection });
    await first;
    const saved = h.session.saved();
    h.fire();
    expect(h.calls[1].since).toBeUndefined();
    h.answer(1, { ...rest, projection });
    await saved;
  });
});

describe('sameProjection', () => {
  const base = load({ 'T-1': 'todo' }).projection;
  it('is true for an equal copy and false for any changed field, edge, path or line', () => {
    expect(sameProjection(base, load({ 'T-1': 'todo' }).projection)).toBe(true);
    expect(sameProjection(base, load({ 'T-1': 'done' }).projection)).toBe(false);
    expect(sameProjection(base, load({ 'T-1': 'todo', 'T-2': null }).projection)).toBe(false);
    const moved = load({ 'T-1': 'todo' }).projection;
    moved.docs[0].path = 'tasks/g1/T-1.md';
    expect(sameProjection(base, moved)).toBe(false);
    const relined = load({ 'T-1': 'todo' }).projection;
    relined.docs[0].fieldLines.state = 7;
    expect(sameProjection(base, relined)).toBe(false);
    const edges: Projection = { docs: base.docs, relations: [{ relation: 'task.depends', edges: [['T-1', 'T-1']] }] };
    expect(sameProjection(edges, { docs: base.docs, relations: [{ relation: 'task.depends', edges: [['T-1', 'T-1']] }] })).toBe(true);
    expect(sameProjection(edges, { docs: base.docs, relations: [{ relation: 'task.depends', edges: [] }] })).toBe(false);
  });
  it('an equal copy parsed from another response text is the same slice', () => {
    expect(sameProjection(base, JSON.parse(JSON.stringify(base)))).toBe(true);
  });
});

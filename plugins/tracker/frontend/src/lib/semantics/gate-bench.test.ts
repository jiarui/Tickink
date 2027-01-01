// Gate B：完整语义循环的基准，在 Vitest 里跑的是同一份 lib/semantics。平时跳过；环境变量 TICKINK_BENCH_URL 指向一个
// 跑在基准库上的实例（tickink browser <基准库> --port <非默认> --no-open）时才跑：
//   TICKINK_BENCH_URL=http://127.0.0.1:7654 npx vitest run src/lib/semantics/gate-bench.test.ts
// 量四样：投影上的全量求值；只改正文的保存循环（保存 → 重取投影 → 切片差分，要求求值 0 次）；改状态字段的保存循环
// （保存 → 重取 → 重算 → 编号集查询一页和计数 → 页行徽章）；编号集查询和徽章本身。阈值是暂定的，量过之后再定。
import { describe, expect, it } from 'vitest';
import type { TypeDef } from '../api/types';
import { projectionRequestOf, SemanticSession, Semantics, type Projection, type SemanticLoad } from './index';

declare const process: { env: Record<string, string | undefined> };

const base = process.env.TICKINK_BENCH_URL;
const rounds = Number(process.env.TICKINK_BENCH_ROUNDS ?? 10);
const kGate = { evaluateMs: 150, bodyRoundMs: 300, stateRoundMs: 500, queryMs: 60 };

async function json<T>(path: string, init: RequestInit = {}): Promise<T> {
  const response = await fetch(`${base}${path}`, { ...init, headers: { 'Content-Type': 'application/json', ...init.headers } });
  if (!response.ok) throw new Error(`${init.method ?? 'GET'} ${path} → ${response.status}: ${await response.text()}`);
  return (await response.json()) as T;
}

function median(values: number[]): number {
  const sorted = [...values].sort((a, b) => a - b);
  return sorted[Math.floor(sorted.length / 2)] ?? 0;
}

describe.skipIf(base === undefined)('gate b: the full semantic loop on the bench library', () => {
  it('keeps body-only saves free of evaluation and the state round inside the budget', async () => {
    // 投影请求的耗时和回的是整份还是增量：照真的会话那样带 since。
    const projections: { ms: number; docs: number; delta: boolean }[] = [];
    const load = async (signal: AbortSignal, since: string | undefined): Promise<SemanticLoad> => {
      const types = await json<TypeDef[]>('/api/types?lang=en', { signal });
      const started = performance.now();
      const projection = await json<Projection>('/api/projection', {
        method: 'POST',
        body: JSON.stringify(since === undefined ? projectionRequestOf(types) : { ...projectionRequestOf(types), since }),
        signal,
      });
      projections.push({ ms: performance.now() - started, docs: projection.docs.length, delta: projection.delta === true });
      return { types, projection };
    };
    // 保存后立刻重取（去抖窗口在基准里不算工作量）。
    const session = new SemanticSession(load, { setTimer: (run) => (run(), null), clearTimer: () => undefined });
    const first = await session.load();
    expect(first.state).toBe('ready');
    const size = first.semantics?.projection.docs.length ?? 0;

    // 全量求值：每篇的判断和到了没到、每条关系的名单和环、全部语义问题。
    const evaluate: number[] = [];
    const reference = first.semantics!;
    for (let i = 0; i < 5; i += 1) {
      const started = performance.now();
      new Semantics(reference.decl.types, reference.projection).warm();
      evaluate.push(performance.now() - started);
    }

    // 改一篇任务：正文和 state 交替。先取它的 rev。
    const docId = process.env.TICKINK_BENCH_DOC ?? 'T-00001';
    const opened = await json<{ rev: string; body: string | null }>(`/api/doc?id=${encodeURIComponent(docId)}&lang=en`);
    let rev = opened.rev;
    let body = opened.body ?? '';
    const states = ['doing', 'done', 'todo'];
    const bodyRounds: number[] = [];
    const stateRounds: number[] = [];
    const queries: number[] = [];
    for (let i = 0; i < rounds + 2; i += 1) {
      const measured = i >= 2;
      const started = performance.now();
      if (i % 2 === 0) {
        body += `\n基准第 ${i} 轮。\n`;
        const saved = await json<{ rev: string }>(`/api/doc?id=${encodeURIComponent(docId)}&lang=en`, { method: 'PATCH', body: JSON.stringify({ rev, body }) });
        rev = saved.rev;
        const round = await session.saved();
        // 只改正文：切片没变，沿用同一个结论对象，一次求值都没有。
        expect(round.reused, `round ${i}: reused`).toBe(true);
        expect(round.semantics).toBe(session.current.semantics);
      } else {
        const saved = await json<{ rev: string }>(`/api/doc?id=${encodeURIComponent(docId)}&lang=en`, {
          method: 'PATCH',
          body: JSON.stringify({ rev, fields: { state: states[(i >> 1) % states.length] } }),
        });
        rev = saved.rev;
        const round = await session.saved();
        expect(round.reused, `round ${i}: recomputed`).toBe(false);
        const semantics = round.semantics!;
        semantics.warm();
        // 编号集查询：没到的里程碑一页，加 facets 计数；页行徽章按当前页的编号贴。
        const queryStarted = performance.now();
        const ids = semantics.filterSet('unreached', 'criterion.milestone');
        const page = await json<{ items: { id: string }[]; total: number }>('/api/query/docs?lang=en', {
          method: 'POST',
          body: JSON.stringify({ collection: 'milestones', ids, page: 1, pageSize: 50 }),
        });
        await json('/api/query/facets', { method: 'POST', body: JSON.stringify({ collection: 'milestones', ids }) });
        const badges = semantics.rowBadges(page.items.map((item) => item.id));
        expect(badges).toHaveLength(page.items.length);
        queries.push(performance.now() - queryStarted);
        expect(round.state).toBe('ready');
      }
      const elapsed = performance.now() - started;
      if (measured) (i % 2 === 0 ? bodyRounds : stateRounds).push(elapsed);
    }

    const saves = projections.slice(1);
    const result = {
      docs: size,
      rounds,
      evaluateMs: median(evaluate),
      bodyRoundMs: median(bodyRounds),
      stateRoundMs: median(stateRounds),
      queryMs: median(queries),
      // 第一次是整份；之后每次保存后的重取：耗时中位数、增量占几次、增量带回的文档数中位数。
      fullProjectionMs: projections[0]?.ms ?? 0,
      refetchMs: median(saves.map((one) => one.ms)),
      refetchDelta: saves.filter((one) => one.delta).length,
      refetchDocs: median(saves.map((one) => one.docs)),
      gate: kGate,
      passed: median(evaluate) <= kGate.evaluateMs && median(bodyRounds) <= kGate.bodyRoundMs && median(stateRounds) <= kGate.stateRoundMs && median(queries) <= kGate.queryMs,
    };
    console.log(`gate b: ${JSON.stringify(result)}`);
    expect(result.passed, JSON.stringify(result)).toBe(true);
  }, 600_000);
});


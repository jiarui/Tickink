// 差分测试：lib/semantics 在每个夹具场景的新格式投影上算出的结论，要和引擎（旧格式、C++ 求值）采出的黄金结果一致。
// 黄金是引擎的真实输出；两处有意的差异在 notes.json 里登记过：切不出形状的句子 TS 报 syntax（旧引擎报 DOC_FIELD_INVALID
// 错误、求值不带 problem），点名的类型不存在 TS 报 semantics（旧引擎报 target）。
// 子项那一组（文件夹层级）不在投影里，组头的分布由界面另取，这里不比。
import { describe, expect, it } from 'vitest';
import type { Issue, JudgmentResult, ReachedResult, TraceCycle, TraceGroup, TypeDef } from '../api/types';
import { traceKindOf } from './declare';
import { exportCsv, exportMarkdown, exportRows } from './export';
import { type RelationSemantics, type RowBadges, Semantics } from './evaluate';
import type { Projection } from './projection';

// 夹具按路径找（Vite 的 import.meta.glob，和种子测试一个办法）：新增一个场景目录不用改这里。
const goldens = import.meta.glob<Golden>('./__fixtures__/*/golden.json', { eager: true, import: 'default' });
const structural = import.meta.glob<Projection & { types: TypeDef[] }>('./__fixtures__/*/projection.json', { eager: true, import: 'default' });
const scenarios = Object.keys(goldens)
  .map((path) => path.split('/')[2])
  .filter((name) => structural[`./__fixtures__/${name}/projection.json`] !== undefined)
  .sort();

interface GoldenRow {
  id: string;
  lifecycle: string;
  dropped: boolean;
  judgment?: JudgmentResult;
  reached?: ReachedResult;
}

interface Golden {
  docs: Record<string, { title: string; path: string; issues: Issue[]; judgment?: JudgmentResult; reached?: ReachedResult }>;
  relations: Record<string, {
    unset?: string[];
    unreferenced?: string[];
    unmet?: string[];
    unreached?: string[];
    cycles?: TraceCycle[];
    missing: { id: string; ref: string }[];
  }>;
  export: Record<string, { csv: string; markdown: string }>;
  trace: Record<string, { groups: TraceGroup[] }>;
  rows: { items: GoldenRow[] }[];
}

function load(name: string): { golden: Golden; types: TypeDef[]; projection: Projection } {
  const golden = goldens[`./__fixtures__/${name}/golden.json`];
  const projection = structural[`./__fixtures__/${name}/projection.json`];
  return { golden, types: projection.types, projection: { docs: projection.docs, relations: projection.relations } };
}

// 求值的三样数严格相等；problem 容下两处有意的差异。
function expectJudgment(id: string, golden: JudgmentResult | undefined, actual: JudgmentResult | undefined): void {
  expect(actual === undefined, `${id}: judgment presence`).toBe(golden === undefined);
  if (golden === undefined || actual === undefined) return;
  expect({ met: actual.met, total: actual.total, hit: actual.hit }, `${id}: ${JSON.stringify(golden)}`).toEqual({
    met: golden.met,
    total: golden.total,
    hit: golden.hit,
  });
  if (actual.problem === 'syntax' && golden.problem === undefined) return;
  if (actual.problem === 'semantics' && golden.problem === 'target') return;
  expect(actual.problem, `${id}: problem`).toBe(golden.problem);
}

function expectCycles(golden: TraceCycle[] | undefined, actual: { members: string[]; path: string[] }[] | undefined): void {
  expect(actual?.map((cycle) => ({ members: cycle.members, path: cycle.path }))).toEqual(golden);
}

function expectRow(id: string, golden: GoldenRow, actual: RowBadges | undefined): void {
  expect(actual, `${id}: row presence`).toBeDefined();
  if (actual === undefined) return;
  expect({ lifecycle: actual.lifecycle, dropped: actual.dropped }, `${id}: lifecycle`).toEqual({ lifecycle: golden.lifecycle, dropped: golden.dropped });
  expectJudgment(id, golden.judgment, actual.judgment);
  expect(actual.reached, `${id}: reached`).toEqual(golden.reached);
}

// 采黄金时去掉了库名、导出时间和引擎版本三行，这里也去掉再比。
function stripHead(markdown: string): string {
  return markdown
    .split('\n')
    .filter((line) => !/^- (Library|Exported|Engine): /.test(line))
    .join('\n');
}

describe.each(scenarios)('golden scenario %s', (name) => {
  const { golden, types, projection } = load(name);
  const semantics = new Semantics(types, projection);

  it('judges and reaches every document as the engine did', () => {
    for (const [id, doc] of Object.entries(golden.docs)) {
      expectJudgment(id, doc.judgment, semantics.judgmentOf(id));
      expect(semantics.reachedOf(id), `${id}: reached`).toEqual(doc.reached);
    }
  });

  it('gives the rows the same badges', () => {
    for (const page of golden.rows) {
      const badges = semantics.rowBadges(page.items.map((row) => row.id));
      expect(badges.map((badge) => badge.id)).toEqual(page.items.map((row) => row.id));
      page.items.forEach((row, at) => expectRow(row.id, row, badges[at]));
    }
  });

  it('computes every group header from the whole relation', () => {
    for (const [id, trace] of Object.entries(golden.trace)) {
      for (const group of trace.groups) {
        const label = `${id} ${group.key}`;
        const computed = semantics.groupOf(id, group);
        if (group.kind !== 'field') {
          expect(computed, label).toBeUndefined();
          continue;
        }
        expect(computed, label).toBeDefined();
        if (computed === undefined) continue;
        expect({ total: computed.total, nonDropped: computed.nonDropped }, label).toEqual({ total: group.total, nonDropped: group.nonDropped });
        expect(computed.lifecycleDistribution, `${label}: distribution`).toEqual(group.lifecycleDistribution);
        expect(computed.progress, `${label}: progress`).toEqual(group.progress);
        expect({ uncovered: computed.uncovered, unsourced: computed.unsourced }, label).toEqual({ uncovered: group.uncovered, unsourced: group.unsourced });
        expect({ blocked: computed.blocked, pending: computed.pending, overlap: computed.overlap }, label).toEqual({
          blocked: group.blocked,
          pending: group.pending,
          overlap: group.overlap,
        });
        expect(computed.judged, `${label}: judged`).toEqual(group.judged);
        expect(computed.reached, `${label}: reached`).toEqual(group.reached);
        expectCycles(group.cycle === undefined ? undefined : [group.cycle], computed.cycle === undefined ? undefined : [computed.cycle]);
      }
    }
  });

  it('lists the same relation sets and cycles', () => {
    for (const [relation, trace] of Object.entries(golden.relations)) {
      if (relation.endsWith('.@children')) continue;
      const computed: RelationSemantics = semantics.relationOf(relation);
      expect(computed.unreferenced, `${relation}: unreferenced`).toEqual(trace.unreferenced);
      expect(computed.unsourced, `${relation}: unset`).toEqual(trace.unset);
      expect(computed.unmet, `${relation}: unmet`).toEqual(trace.unmet);
      expect(computed.unreached, `${relation}: unreached`).toEqual(trace.unreached);
      expectCycles(trace.cycles, computed.cycles);
    }
  });

  it('exports the same table', () => {
    for (const [relation, texts] of Object.entries(golden.export)) {
      const [holder, field] = relation.split('.') as [string, string];
      const type = types.find((item) => item.name === holder);
      // 关系的种类写进 Markdown 的抬头：写了 trace 是它；对称的关系原来写 related（它当时是 trace 的取值），
      // 新格式里对称是 symmetric，不再是 trace 的取值，抬头跟着写成 symmetric；都没有是 directed。
      const declaration = type?.fields.find((item) => item.name === field);
      const kind = declaration === undefined ? 'directed' : (traceKindOf(type!, declaration) ?? (declaration.symmetric === true ? 'symmetric' : 'directed'));
      const expected = texts.markdown.replace('- Relation: ' + relation + ' (related)', '- Relation: ' + relation + ' (symmetric)');
      const rows = exportRows(semantics, relation, {
        missing: golden.relations[relation]?.missing ?? [],
        titleOf: (id) => golden.docs[id]?.title ?? '',
      });
      expect(exportCsv(rows), `${relation}: csv`).toBe(texts.csv);
      expect(stripHead(exportMarkdown(rows, { relation, kind, library: '', exported: '', engine: '' })), `${relation}: markdown`).toBe(expected);
    }
  });
});

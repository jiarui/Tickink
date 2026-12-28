// 设置页问题汇总的纯逻辑：不发请求、不 import Svelte，接口函数全部经参数注入，方便在 Vitest 里用假接口核对。
import { isAbort } from '../api/client';
import type { QueryBody } from '../api/queries';
import type { DocSummary, Issue, LibraryInfo, PageResult, Presentations, TypeDef } from '../api/types';
import { parseViews } from '../views/config';
import { implementedViews } from './overview';

export interface LoadDocumentIssuesOptions {
  collections: Array<{ name: string }>;
  lang: string;
  refresh: boolean;
  pageSize?: number;
  fetchPage: (body: QueryBody, lang: string, refresh: boolean, signal?: AbortSignal) => Promise<PageResult>;
  signal?: AbortSignal;
  isCurrent?: () => boolean;
}

export interface LoadBodyLinkIssuesOptions {
  types: TypeDef[];
  refresh: boolean;
  fetchRelation: (
    relation: string,
    options: { missingOnly?: boolean },
    refresh: boolean,
    signal?: AbortSignal,
  ) => Promise<{ missing: Array<{ id: string; ref: string; reason?: string; target?: string }> }>;
  signal?: AbortSignal;
  isCurrent?: () => boolean;
}

export function viewConfigIssuesOf(
  library: LibraryInfo | null,
  types: TypeDef[] | null,
  presentations: Presentations | null,
  lang: string,
): Issue[] {
  // 类型读不到时不能跑 parseViews：缺字段定义会把合法列也误报成未知列，和设置页概览同一口径。
  if (library === null || types === null) return [];
  const implemented = implementedViews(presentations);
  const out: Issue[] = [];
  for (const collection of library.collections) {
    const type = types.find((item) => item.name === collection.type) ?? null;
    const parsed = parseViews(collection.views, type, implemented, lang, types);
    for (const issue of parsed.issues) {
      out.push({
        severity: 'warning',
        file: `${collection.name}/collection.yaml`,
        line: 0,
        code: issue.code,
        params: issue.params,
        detail: '',
      });
    }
  }
  return out;
}

export function mergeConfigIssues(libraryIssues: Issue[], viewIssues: Issue[]): Issue[] {
  // library.issues 已含类型和集合 YAML 的问题，这里只追加前端算出的视图问题，不再叠 type.issues / collection.issues。
  return [...libraryIssues, ...viewIssues];
}

export function hasErrorIssue(issues: ReadonlyArray<{ severity: string }>): boolean {
  return issues.some((issue) => issue.severity === 'error');
}

function isAbortedError(problem: unknown): boolean {
  return isAbort(problem) || (problem as { name?: unknown } | null)?.name === 'AbortError';
}

export async function loadDocumentIssues(opts: LoadDocumentIssuesOptions): Promise<{ docs: DocSummary[]; stale: boolean }> {
  const pageSize = opts.pageSize ?? 500;
  const isStale = (): boolean => opts.signal?.aborted === true || (opts.isCurrent !== undefined && !opts.isCurrent());
  const docs: DocSummary[] = [];
  let isFirstRequest = true;

  for (const collection of opts.collections) {
    let collected = 0;
    for (let page = 1; ; page += 1) {
      // 当轮只让首请求强制重扫，后续请求吃同一快照，避免重复触发重扫节流。
      const force = isFirstRequest ? opts.refresh : false;
      isFirstRequest = false;
      const res = await opts.fetchPage({ collection: collection.name, hasIssues: true, page, pageSize }, opts.lang, force, opts.signal);
      if (isStale()) return { docs: [], stale: true };
      docs.push(...res.items);
      collected += res.items.length;
      if (res.items.length === 0 || collected >= res.total || page >= 1000) break;
    }
  }
  return { docs, stale: false };
}

export function collectDocumentIssues(docs: DocSummary[]): Array<{ issue: Issue; docId: string; collection: string }> {
  const out: Array<{ issue: Issue; docId: string; collection: string }> = [];
  for (const doc of docs) {
    for (const issue of doc.issues) {
      // 保留 issue 原对象引用：调用方按引用建 Map 找回所属文档。
      out.push({ issue, docId: doc.id, collection: doc.collection });
    }
  }
  return out;
}

export async function loadBodyLinkIssues(
  opts: LoadBodyLinkIssuesOptions,
): Promise<{ items: Array<{ sourceId: string; ref: string; reason: string }>; errors: unknown[]; stale: boolean }> {
  const items: Array<{ sourceId: string; ref: string; reason: string }> = [];
  const errors: unknown[] = [];
  const isStale = (): boolean => opts.signal?.aborted === true || (opts.isCurrent !== undefined && !opts.isCurrent());
  let isFirstRequest = true;

  for (const type of opts.types) {
    const force = isFirstRequest ? opts.refresh : false;
    isFirstRequest = false;
    try {
      const res = await opts.fetchRelation(`${type.name}.@links`, { missingOnly: true }, force, opts.signal);
      if (isStale()) return { items: [], errors: [], stale: true };
      for (const m of res.missing) {
        // 来源文档只属于一个类型，各类型 @links 返回的 missing 天然互斥，直接拼接不会重复。
        items.push({ sourceId: m.id, ref: m.ref, reason: m.reason ?? 'notFound' });
      }
    } catch (problem) {
      if (isAbortedError(problem) || opts.signal?.aborted === true) return { items: [], errors: [], stale: true };
      errors.push(problem);
      if (isStale()) return { items: [], errors: [], stale: true };
    }
  }
  return { items, errors, stale: false };
}

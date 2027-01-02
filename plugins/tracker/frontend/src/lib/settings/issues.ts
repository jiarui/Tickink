// 问题汇总的纯逻辑：不发请求、不 import Svelte，接口函数全部经参数注入，方便在 Vitest 里用假接口核对。
import { isAbort } from '../api/client';
import type { PageListQuery } from '../query/shapes';
import type { Collection, DocSummary, Issue, LibraryInfo, PageResult, Presentations, TypeDef } from '../api/types';
import { parseViews } from '../views/config';
import { implementedViews } from './overview';

export interface LoadDocumentIssuesOptions {
  // 库信息里的集合带着两个计数：都是 0 的集合没有带问题的文档，不为它发那一串分页查询。
  collections: Array<{ name: string; docErrors: number; docWarnings: number }>;
  lang: string;
  pageSize?: number;
  fetchPage: (query: PageListQuery, lang: string, refresh: boolean, signal?: AbortSignal) => Promise<PageResult>;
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

// 库信息里带着每个集合里有错误、有警告的文档各几篇：顶栏的角标和首页的横幅只要这两个总数，不必为了知道
// “有没有”把全库的问题文档翻一遍。清单本身在设置页里另取。
export function docErrorCount(collections: ReadonlyArray<Pick<Collection, 'docErrors'>>): number {
  return collections.reduce((sum, collection) => sum + collection.docErrors, 0);
}

function isAbortedError(problem: unknown): boolean {
  return isAbort(problem) || (problem as { name?: unknown } | null)?.name === 'AbortError';
}

// 各集合之间没有依赖，一起发；快照由调用方保证是新的（锚点已经落定），所以一律不带强制重扫。
// 同一集合里按页接着翻，拿到空页或者够数就停。
export async function loadDocumentIssues(opts: LoadDocumentIssuesOptions): Promise<{ docs: DocSummary[]; stale: boolean }> {
  const pageSize = opts.pageSize ?? 500;
  const isStale = (): boolean => opts.signal?.aborted === true || (opts.isCurrent !== undefined && !opts.isCurrent());
  const stale = { docs: [] as DocSummary[], stale: true as const };
  if (opts.signal?.aborted) return stale;

  const oneCollection = async (collection: { name: string }): Promise<DocSummary[]> => {
    const docs: DocSummary[] = [];
    let collected = 0;
    for (let page = 1; ; page += 1) {
      const res = await opts.fetchPage({ scope: { collection: collection.name }, hasIssues: true, page, pageSize }, opts.lang, false, opts.signal);
      docs.push(...res.items);
      collected += res.items.length;
      if (res.items.length === 0 || collected >= res.total || page >= 1000) break;
    }
    return docs;
  };

  try {
    // 两个计数都是 0 的集合没有带问题的文档：hasIssues 查它只会得到空页，一个请求也不发。
    const withIssues = opts.collections.filter((collection) => collection.docErrors + collection.docWarnings > 0);
    const lists = await Promise.all(withIssues.map(oneCollection));
    if (isStale()) return stale;
    return { docs: lists.flat(), stale: false };
  } catch (problem) {
    // 取消不算错：调用方已经不要这一轮了。别的错误原样抛给调用方。
    if (isAbortedError(problem) || isStale()) return stale;
    throw problem;
  }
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

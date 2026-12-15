import { buildQuery as queryString, deleteJson, getJson, patchJson, postBinary, postJson } from './client';
import type {
  Collection,
  Doc,
  DocSummary,
  Facets,
  FieldValue,
  LibraryInfo,
  PageResult,
  Presentations,
  Rendered,
  TypeDef,
} from './types';
import { buildQuery as listQuery, type ListState } from '../state/listState';

export function fetchLibrary(refresh: boolean, signal?: AbortSignal): Promise<LibraryInfo> {
  return getJson<LibraryInfo>('/api/library' + (refresh ? '?refresh=1' : ''), { signal });
}

export function fetchTypes(lang: string, refresh: boolean, signal?: AbortSignal): Promise<TypeDef[]> {
  return getJson<TypeDef[]>('/api/types' + queryString({ lang, refresh: refresh ? '1' : undefined }), { signal });
}

// 呈现清单在启动时扫描一次，运行期间不变，不需要 refresh 参数。
export function fetchPresentations(lang: string, signal?: AbortSignal): Promise<Presentations> {
  return getJson<Presentations>('/api/presentations' + queryString({ lang }), { signal });
}

export function fetchCollection(name: string, refresh: boolean, signal?: AbortSignal): Promise<Collection> {
  return getJson<Collection>(
    '/api/collection' + queryString({ name, refresh: refresh ? '1' : undefined }),
    { signal },
  );
}

export function fetchDocs(
  state: ListState,
  lang: string,
  refresh: boolean,
  signal?: AbortSignal,
  pageSize?: number,
): Promise<PageResult> {
  const params = listQuery(state);
  params.set('lang', lang);
  if (refresh) params.set('refresh', '1');
  // 看板每列只要 50 张，但要知道“还有多少”，所以 size 可调。
  if (pageSize !== undefined) params.set('pageSize', String(pageSize));
  return getJson<PageResult>('/api/collection/docs?' + params.toString(), { signal });
}

export function fetchFacets(state: ListState, refresh: boolean, signal?: AbortSignal): Promise<Facets> {
  const params = listQuery(state);
  if (refresh) params.set('refresh', '1');
  return getJson<Facets>('/api/collection/facets?' + params.toString(), { signal });
}

export function fetchDoc(id: string, lang: string, refresh: boolean, signal?: AbortSignal): Promise<Doc> {
  return getJson<Doc>('/api/doc' + queryString({ id, lang, refresh: refresh ? '1' : undefined }), { signal });
}

// 新建和保存的响应不带正文和原始文件（DocSummary）：这里只用到新的 rev、issues 和托管字段，
// 正文是刚发出去的那一份。要看全文走 fetchDoc。
export function createDoc(
  collection: string,
  folder: string,
  fields: Record<string, FieldValue>,
  lang: string,
): Promise<DocSummary> {
  return postJson<DocSummary>('/api/collection/docs' + queryString({ name: collection, folder, lang }), { fields });
}

export interface SaveRequest {
  rev: string;
  body?: string;
  fields?: Record<string, FieldValue>;
}

export interface SaveResponse {
  rev: string;
  fields: Record<string, FieldValue>;
}

export function saveDoc(
  id: string,
  lang: string,
  body: SaveRequest,
  options: { signal?: AbortSignal; keepalive?: boolean } = {},
): Promise<DocSummary> {
  return patchJson<DocSummary>('/api/doc' + queryString({ id, lang }), body, options);
}

export function deleteDoc(id: string, rev: string): Promise<void> {
  return deleteJson('/api/doc' + queryString({ id, rev }));
}

export function renderDoc(id: string, markdown: string, signal?: AbortSignal): Promise<Rendered> {
  return postJson<Rendered>('/api/render', { id, markdown }, { signal });
}

export function uploadAttachment(doc: string, name: string, blob: Blob): Promise<{ path: string }> {
  return postBinary<{ path: string }>('/api/files' + queryString({ doc, name }), blob);
}

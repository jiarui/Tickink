import { ApiError, buildQuery as queryString, deleteJson, getJson, patchJson, postBinary, postJson } from './client';
import type {
  Collection,
  Doc,
  DocSummary,
  DocumentTrace,
  Facets,
  FieldValue,
  LibraryInfo,
  NodeTrace,
  NodeTracesResult,
  PageResult,
  Presentations,
  RelationTrace,
  Rendered,
  TitleEntry,
  TitlesResult,
  TraceGrouping,
  TracePageResult,
  TraceRow,
  TypeDef,
} from './types';
import type { ListState } from '../state/listState';
import type { CollectionSpec } from '../collections/defaults';
import type { Projection, ProjectionRequest } from '../semantics/projection';
import { facetsQuery, headsQuery, listQuery, projectionQuery, relationQuery, rowsQuery, titlesQuery, traceQuery, type QueryContext } from '../query/build';
import type { FacetsQuery, ListQuery, ProjectionQuery, Query, RelationQuery, TitlesQuery, TraceQuery } from '../query/shapes';

export type { TitleEntry };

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

// ---- 文档集的读：只有一个端点。----

// POST /api/query：一条 Query 发出去，响应是那个形状自己的 JSON。按形状重载，请求和响应的类型关联起来。
// 几种专门的形状排在前面：它们结构上也像一条列表，先认它们，剩下的才是列表。
// lang 给带显示名的行用，紧凑行和投影用不上；refresh=1 强制重扫。lang 和 refresh 加在拷贝上，不改调用方给的参数。
export type ListResult<Q extends ListQuery> = Q extends { fields: 'compact' } ? TracePageResult : PageResult;
export function postQuery(query: FacetsQuery, lang?: string, refresh?: boolean, signal?: AbortSignal): Promise<Facets>;
export function postQuery(query: TraceQuery, lang?: string, refresh?: boolean, signal?: AbortSignal): Promise<NodeTracesResult>;
export function postQuery(query: RelationQuery, lang?: string, refresh?: boolean, signal?: AbortSignal): Promise<RelationTrace>;
export function postQuery(query: ProjectionQuery, lang?: string, refresh?: boolean, signal?: AbortSignal): Promise<Projection>;
export function postQuery(query: TitlesQuery, lang?: string, refresh?: boolean, signal?: AbortSignal): Promise<TitlesResult>;
export function postQuery<Q extends ListQuery>(query: Q, lang?: string, refresh?: boolean, signal?: AbortSignal): Promise<ListResult<Q>>;
export function postQuery(query: Query, lang = '', refresh = false, signal?: AbortSignal): Promise<unknown> {
  return postJson<unknown>(
    '/api/query' + queryString({ lang: lang === '' ? undefined : lang, refresh: refresh ? '1' : undefined }),
    query,
    { signal },
  );
}

// 列表的一页。ids 是语义条件算出来的编号集（lib/semantics/query）：带了就走编号集，空数组也是带了，
// 引擎一篇都不列；null 表示条件在等语义结论，这次不发查询，给一个空页。
const emptyPage = (pageSize: number): PageResult => ({ items: [], total: 0, page: 1, pageSize });

// 看板每列只要 50 张，但要知道“还有多少”，所以 size 可调。context 只在全库范围上用：展开和语义条件隐含的类型。
export function fetchDocs(
  state: ListState,
  lang: string,
  refresh: boolean,
  signal?: AbortSignal,
  pageSize?: number,
  ids?: string[] | null,
  context?: QueryContext,
): Promise<PageResult> {
  if (ids === null) return Promise.resolve(emptyPage(pageSize ?? 50));
  return postQuery(listQuery(state, ids, pageSize, context), lang, refresh, signal);
}

export function fetchFacets(
  state: ListState,
  refresh: boolean,
  signal?: AbortSignal,
  ids?: string[] | null,
  context?: QueryContext,
): Promise<Facets> {
  if (ids === null) return Promise.resolve({ total: 0, tags: [], fields: [] });
  return postQuery(facetsQuery(state, ids, context), undefined, refresh, signal);
}

// 一次取齐语义计算要用的字段值和原始边，不分页、不带 rev。since 是手里那份的版本令牌（不透明字符串）：
// 带了，引擎覆盖得到就只回这之后变化的部分（Projection.delta）；请求清单要和上次一样。
export function fetchProjection(
  request: ProjectionRequest,
  refresh: boolean,
  signal?: AbortSignal,
  since?: string,
): Promise<Projection> {
  return postQuery(projectionQuery(request, since), undefined, refresh, signal);
}

// 引用字段的候选值：一个集合里编号正常的文档，只有编号和标题，一次取全。
export function fetchTitles(collection: string, refresh: boolean, signal?: AbortSignal): Promise<TitleEntry[]> {
  return postQuery(titlesQuery({ collection }), undefined, refresh, signal).then((body) => body.items);
}

// 一篇文档的追溯：上游、下游、相关各组，引擎在同一份快照里算好，一个节点一个请求。groupBy 是按条件取的组
// 怎么分，不写是每个集合一组。行不带显示名，界面按类型自己排，所以不要语言。
// 这一篇不在结果里时合成和以前一样的 DOC_NOT_FOUND：面板和视图的错误处理照旧。
export function fetchTrace(
  id: string,
  refresh: boolean,
  signal?: AbortSignal,
  groupBy?: TraceGrouping,
): Promise<DocumentTrace> {
  return postQuery(traceQuery(id, groupBy ?? 'collection'), undefined, refresh, signal).then((body) => {
    const node = body.items.find((item) => item.id === id);
    if (node === undefined) throw new ApiError(404, 'DOC_NOT_FOUND', 'document does not exist', { id });
    return { groups: node.groups };
  });
}

// 一批节点的组头：只要组，不要行，用来知道画出来的行能不能展开。一次最多 500 个编号，顺序照请求，
// 找不到的编号不在里面。
export function fetchTraces(ids: string[], refresh: boolean, signal?: AbortSignal, groupBy?: TraceGrouping): Promise<NodeTrace[]> {
  return postQuery(headsQuery(ids, groupBy ?? 'collection'), undefined, refresh, signal).then((body) => body.items);
}

// 整条关系：谁指向谁，按被指向的文档分组，带持有方的编号。矩阵视图的一条关系取一次。
// relation 写“<类型>.<字段>”，字段也可以是 @children 或 @links。missingOnly 是给设置页查断链用的。
export function fetchRelation(
  relation: string,
  options: { missingOnly?: boolean },
  refresh: boolean,
  signal?: AbortSignal,
): Promise<RelationTrace> {
  return postQuery(relationQuery(relation, { missingOnly: options.missingOnly }), undefined, refresh, signal);
}

// 按编号取追溯里的行：一次最多 500 个编号，顺序照请求，找不到的编号不在里面。by 指定行上的状态取哪个枚举字段。
// 引擎给的是快照顺序的一页，顺序照请求在这里排回去。
export function fetchTraceRows(ids: string[], refresh: boolean, signal?: AbortSignal, by?: string): Promise<TraceRow[]> {
  return postQuery(rowsQuery(ids, by), undefined, refresh, signal).then((page) => {
    const byId = new Map(page.items.map((row) => [row.id, row]));
    return ids.flatMap((id) => {
      const row = byId.get(id);
      return row === undefined ? [] : [row];
    });
  });
}

// 新建一层子文件夹。已经在了的文件夹也按成功返回。返回相对集合根的路径。
export function createFolder(collection: string, folder: string): Promise<{ path: string }> {
  return postJson<{ path: string }>('/api/collection/folders' + queryString({ name: collection, folder }), {});
}

// 新建一个集合：建文件夹、写 collection.yaml。views 由呈现给，引擎原样写进去。
export function createCollection(spec: CollectionSpec): Promise<{ name: string }> {
  return postJson<{ name: string }>('/api/collections', spec);
}

export function fetchDoc(id: string, lang: string, refresh: boolean, signal?: AbortSignal): Promise<Doc> {
  return getJson<Doc>('/api/doc' + queryString({ id, lang, refresh: refresh ? '1' : undefined }), { signal });
}

// 新建和保存的响应不带正文和原始文件（DocSummary）：这里只用到新的 rev、issues 和托管字段，
// 正文是刚发出去的那一份。要看全文走 fetchDoc。
// body 是草稿里写下的正文；不写时引擎取类型的 bodyTemplate。
export function createDoc(
  collection: string,
  folder: string,
  fields: Record<string, FieldValue>,
  lang: string,
  body?: string,
): Promise<DocSummary> {
  const payload = body === undefined ? { fields } : { fields, body };
  return postJson<DocSummary>('/api/collection/docs' + queryString({ name: collection, folder, lang }), payload);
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

// 把一篇文档挪到同一集合里的另一个子文件夹。folder 相对集合根，空是集合根；文档自己的子项文件夹跟着走。
// 响应和保存的同形：挪完的这一篇，不带正文。rev 和保存一样要带，冲突时引擎报 REV_CONFLICT。
export function moveDoc(id: string, lang: string, rev: string, folder: string): Promise<DocSummary> {
  return postJson<DocSummary>('/api/doc/move' + queryString({ id, rev, folder, lang }), {});
}

export function renderDoc(id: string, markdown: string, signal?: AbortSignal): Promise<Rendered> {
  return postJson<Rendered>('/api/render', { id, markdown }, { signal });
}

export function uploadAttachment(doc: string, name: string, blob: Blob): Promise<{ path: string }> {
  return postBinary<{ path: string }>('/api/files' + queryString({ doc, name }), blob);
}

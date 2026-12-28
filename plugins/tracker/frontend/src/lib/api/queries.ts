import { buildQuery as queryString, deleteJson, getJson, patchJson, postBinary, postJson } from './client';
import type {
  Collection,
  Doc,
  DocSummary,
  DocumentTrace,
  Facets,
  FieldValue,
  JudgmentTypeOption,
  LibraryInfo,
  NodeTrace,
  PageResult,
  Presentations,
  RelationTrace,
  Rendered,
  TraceGrouping,
  TraceRow,
  TypeDef,
} from './types';
import { buildQuery as listQuery, type ListState } from '../state/listState';
import type { CollectionSpec } from '../collections/defaults';
import type { Projection, ProjectionRequest } from '../semantics/projection';

export function fetchLibrary(refresh: boolean, signal?: AbortSignal): Promise<LibraryInfo> {
  return getJson<LibraryInfo>('/api/library' + (refresh ? '?refresh=1' : ''), { signal });
}

// GET /api/collection/titles 的一项：引用字段候选值的全部内容。
export interface TitleEntry {
  id: string;
  title: string;
}

export function fetchTypes(lang: string, refresh: boolean, signal?: AbortSignal): Promise<TypeDef[]> {
  return getJson<TypeDef[]>('/api/types' + queryString({ lang, refresh: refresh ? '1' : undefined }), { signal });
}

// holder 是写这个判断字段的类型：带了它，每个类型另带它能配的锚点字段。
export function fetchJudgmentOptions(
  lang: string,
  refresh: boolean,
  holder?: string,
  signal?: AbortSignal,
): Promise<JudgmentTypeOption[]> {
  return getJson<JudgmentTypeOption[]>(
    '/api/judgments' + queryString({ lang, refresh: refresh ? '1' : undefined, holder }),
    { signal },
  );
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

// 查询参数由调用方给好的两个通用形。
export function fetchDocsWith(params: URLSearchParams, lang: string, refresh: boolean, signal?: AbortSignal): Promise<PageResult> {
  params.set('lang', lang);
  if (refresh) params.set('refresh', '1');
  return getJson<PageResult>('/api/collection/docs?' + params.toString(), { signal });
}

export function fetchFacetsWith(params: URLSearchParams, refresh: boolean, signal?: AbortSignal): Promise<Facets> {
  if (refresh) params.set('refresh', '1');
  return getJson<Facets>('/api/collection/facets?' + params.toString(), { signal });
}

export function fetchDocs(
  state: ListState,
  lang: string,
  refresh: boolean,
  signal?: AbortSignal,
  pageSize?: number,
): Promise<PageResult> {
  const params = listQuery(state);
  // 看板每列只要 50 张，但要知道“还有多少”，所以 size 可调。
  if (pageSize !== undefined) params.set('pageSize', String(pageSize));
  return fetchDocsWith(params, lang, refresh, signal);
}

export function fetchFacets(state: ListState, refresh: boolean, signal?: AbortSignal): Promise<Facets> {
  return fetchFacetsWith(listQuery(state), refresh, signal);
}

// 带请求体的查询（POST /api/query/docs、/api/query/facets）的一个条件。op 只有通用的五种，和 GET 的前缀同名；
// 按判断的条件不走这里，由调用方先算成编号集放进 ids。
export interface QueryCondition {
  op: 'in' | 'has' | 'unset' | 'other' | 'range';
  field: string;
  values?: string[];
  from?: string;
  to?: string;
}

// 带请求体的查询：键和 GET 的参数同名，响应的形状也相同。用在编号集大到放不进地址栏的场合。
// ids 键在就按它过滤，空列表就是空集；不写这个键才不过滤。列表一律写成数组，不接受单个字符串。
export interface QueryBody {
  collection: string;
  q?: string;
  tag?: string[];
  conditions?: QueryCondition[];
  folder?: string;
  // - 开头的是降序，和 GET 的 sort 一样。
  sort?: string[];
  ids?: string[];
  hasIssues?: boolean;
  page?: number;
  pageSize?: number;
}

export function queryDocs(body: QueryBody, lang: string, refresh: boolean, signal?: AbortSignal): Promise<PageResult> {
  return postJson<PageResult>('/api/query/docs' + queryString({ lang, refresh: refresh ? '1' : undefined }), body, { signal });
}

export function queryFacets(body: QueryBody, refresh: boolean, signal?: AbortSignal): Promise<Facets> {
  return postJson<Facets>('/api/query/facets' + queryString({ refresh: refresh ? '1' : undefined }), body, { signal });
}

// 一次取齐语义计算要用的字段值和原始边。不分页、不带 rev，只给纯计算用；lang 用不上。
export function fetchProjection(
  request: ProjectionRequest,
  refresh: boolean,
  signal?: AbortSignal,
): Promise<Projection> {
  return postJson<Projection>('/api/projection' + queryString({ refresh: refresh ? '1' : undefined }), request, { signal });
}

// 引用字段的候选值：一个集合里编号正常的文档，只有编号和标题，一次取全。
export function fetchTitles(collection: string, refresh: boolean, signal?: AbortSignal): Promise<TitleEntry[]> {
  return getJson<TitleEntry[]>(
    '/api/collection/titles' + queryString({ name: collection, refresh: refresh ? '1' : undefined }),
    { signal },
  );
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

// 一篇文档的追溯：上游、下游、相关各组，引擎在同一份快照里算好，一个节点一个请求。groupBy 是按条件取的组
// 怎么分，不写是每个集合一组。行不带显示名，界面按类型自己排，所以不要语言。
export function fetchTrace(
  id: string,
  refresh: boolean,
  signal?: AbortSignal,
  groupBy?: TraceGrouping,
): Promise<DocumentTrace> {
  return getJson<DocumentTrace>(
    '/api/doc/trace' + queryString({ id, groupBy, refresh: refresh ? '1' : undefined }),
    { signal },
  );
}

// 一批节点的组头：只要组，不要行，用来知道画出来的行能不能展开。一次最多 500 个编号，顺序照请求，
// 找不到的编号不在里面。
export function fetchTraces(
  ids: string[],
  refresh: boolean,
  signal?: AbortSignal,
  groupBy?: TraceGrouping,
): Promise<NodeTrace[]> {
  const params = new URLSearchParams();
  for (const id of ids) params.append('id', id);
  if (groupBy !== undefined) params.set('groupBy', groupBy);
  if (refresh) params.set('refresh', '1');
  return getJson<{ items: NodeTrace[] }>('/api/doc/traces?' + params.toString(), { signal }).then((body) => body.items);
}

// 整条关系：谁指向谁，按被指向的文档分组，带持有方的编号。矩阵视图的一条关系取一次。by 给了就带持有方
// 按那个枚举字段的分布；cycles 只对 depends 的关系有用。relation 写“<类型>.<字段>”，字段也可以是 @children
// 或 @links。行不带显示名，不要语言。
// missingOnly 是给设置页查断链用的：只要解析不到的那一项，groups 是空的、不算分布，整条邻接不跟着出来。
export function fetchRelation(
  relation: string,
  options: { by?: string; cycles?: boolean; missingOnly?: boolean },
  refresh: boolean,
  signal?: AbortSignal,
): Promise<RelationTrace> {
  return getJson<RelationTrace>(
    '/api/trace' +
      queryString({
        relation,
        by: options.by,
        cycles: options.cycles ? '1' : undefined,
        missingOnly: options.missingOnly ? '1' : undefined,
        refresh: refresh ? '1' : undefined,
      }),
    { signal },
  );
}

// 按编号取追溯里的行：顺序照请求，找不到的编号不在里面。一次最多 500 个编号。by 指定行上的状态取哪个枚举字段，
// 不写是各类型里的第一个。
export function fetchTraceRows(ids: string[], refresh: boolean, signal?: AbortSignal, by?: string): Promise<TraceRow[]> {
  const params = new URLSearchParams();
  for (const id of ids) params.append('id', id);
  if (by !== undefined) params.set('by', by);
  if (refresh) params.set('refresh', '1');
  return getJson<{ items: TraceRow[] }>('/api/trace/rows?' + params.toString(), { signal }).then((body) => body.items);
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

export function renderDoc(id: string, markdown: string, signal?: AbortSignal): Promise<Rendered> {
  return postJson<Rendered>('/api/render', { id, markdown }, { signal });
}

export function uploadAttachment(doc: string, name: string, blob: Blob): Promise<{ path: string }> {
  return postBinary<{ path: string }>('/api/files' + queryString({ doc, name }), blob);
}

import { buildQuery as queryString, deleteJson, getJson, patchJson, postBinary, postJson } from './client';
import type {
  Collection,
  Doc,
  DocSummary,
  DocumentTrace,
  Facets,
  FieldValue,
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

// 查询参数由调用方给好的两个通用形。lang 和 refresh 加在拷贝上，不改调用方给的那份：
// 这两个函数看起来只管取数，悄悄改传进来的参数是个坑，调用方再拿它发第二个请求就会多出一个 refresh。
export function fetchDocsWith(params: URLSearchParams, lang: string, refresh: boolean, signal?: AbortSignal): Promise<PageResult> {
  const query = new URLSearchParams(params);
  query.set('lang', lang);
  if (refresh) query.set('refresh', '1');
  return getJson<PageResult>('/api/collection/docs?' + query.toString(), { signal });
}

export function fetchFacetsWith(params: URLSearchParams, refresh: boolean, signal?: AbortSignal): Promise<Facets> {
  const query = new URLSearchParams(params);
  if (refresh) query.set('refresh', '1');
  return getJson<Facets>('/api/collection/facets?' + query.toString(), { signal });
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

// 列表状态的请求体：和地址栏的筛选参数是同一份条件，只是列表写成数组。语义条件不在这里，它算成的编号集由调用处
// 经 ids 给：给了就带上这个键（空数组也带，引擎见到它就一篇都不列），不给就不按编号过滤。
export function queryBodyOf(state: ListState, ids?: string[], pageSize?: number): QueryBody {
  const body: QueryBody = { collection: state.collection };
  if (state.q !== '') body.q = state.q;
  if (state.tags.length > 0) body.tag = [...state.tags];
  const conditions: QueryCondition[] = [];
  for (const item of state.conditions) {
    if (item.values.length > 0) conditions.push({ op: 'in', field: item.field, values: [...item.values] });
    if (item.unset) conditions.push({ op: 'unset', field: item.field });
    if (item.other) conditions.push({ op: 'other', field: item.field });
    if (item.from !== '' || item.to !== '') conditions.push({ op: 'range', field: item.field, from: item.from, to: item.to });
  }
  if (conditions.length > 0) body.conditions = conditions;
  if (state.folder) body.folder = state.folder;
  const sort = state.sort.map((key) => (key.descending ? '-' : '') + key.field);
  if (sort.length > 0) body.sort = sort;
  if (state.page > 1) body.page = state.page;
  if (pageSize !== undefined) body.pageSize = pageSize;
  if (ids !== undefined) body.ids = ids;
  return body;
}

export function queryDocs(body: QueryBody, lang: string, refresh: boolean, signal?: AbortSignal): Promise<PageResult> {
  return postJson<PageResult>('/api/query/docs' + queryString({ lang, refresh: refresh ? '1' : undefined }), body, { signal });
}

export function queryFacets(body: QueryBody, refresh: boolean, signal?: AbortSignal): Promise<Facets> {
  return postJson<Facets>('/api/query/facets' + queryString({ refresh: refresh ? '1' : undefined }), body, { signal });
}

// 一次取齐语义计算要用的字段值和原始边。不分页、不带 rev，只给纯计算用；lang 用不上。
// since 是手里那份的版本令牌（不透明字符串）：带了，引擎覆盖得到就只回这之后变化的部分（Projection.delta）；
// 请求清单要和上次一样。令牌只原样回传，不解析。
export function fetchProjection(
  request: ProjectionRequest,
  refresh: boolean,
  signal?: AbortSignal,
  since?: string,
): Promise<Projection> {
  return postJson<Projection>(
    '/api/projection' + queryString({ refresh: refresh ? '1' : undefined }),
    since === undefined ? request : { ...request, since },
    { signal },
  );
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

// 整条关系：谁指向谁，按被指向的文档分组，带持有方的编号。矩阵视图的一条关系取一次。
// relation 写“<类型>.<字段>”，字段也可以是 @children 或 @links。行不带显示名，不要语言。
// missingOnly 是给设置页查断链用的：只要解析不到的那一项，groups 是空的，整条邻接不跟着出来。
export function fetchRelation(
  relation: string,
  options: { missingOnly?: boolean },
  refresh: boolean,
  signal?: AbortSignal,
): Promise<RelationTrace> {
  return getJson<RelationTrace>(
    '/api/trace' +
      queryString({
        relation,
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

// ---- 列表和聚合：按有没有语义条件选接口。

// ids 是语义条件算出来的编号集（lib/semantics/query）。不带这个参数走地址栏参数的接口；带了就走带请求体的接口，
// 编号集放进请求体：空数组也是带了，引擎一篇都不列。null 表示条件在等语义结论，这次不发查询，给一个空页。
const emptyPage = (pageSize: number): PageResult => ({ items: [], total: 0, page: 1, pageSize });

// 看板每列只要 50 张，但要知道“还有多少”，所以 size 可调。
export function fetchDocs(
  state: ListState,
  lang: string,
  refresh: boolean,
  signal?: AbortSignal,
  pageSize?: number,
  ids?: string[] | null,
): Promise<PageResult> {
  if (ids === null) return Promise.resolve(emptyPage(pageSize ?? 50));
  if (ids !== undefined) return queryDocs(queryBodyOf(state, ids, pageSize), lang, refresh, signal);
  const params = listQuery(state);
  if (pageSize !== undefined) params.set('pageSize', String(pageSize));
  return fetchDocsWith(params, lang, refresh, signal);
}

export function fetchFacets(state: ListState, refresh: boolean, signal?: AbortSignal, ids?: string[] | null): Promise<Facets> {
  if (ids === null) return Promise.resolve({ total: 0, tags: [], fields: [] });
  if (ids !== undefined) return queryFacets(queryBodyOf(state, ids), refresh, signal);
  return fetchFacetsWith(listQuery(state), refresh, signal);
}

// 追溯面板怎么取数：只用现有的列表查询和聚合，不加反向引用的接口。按编号取是上游和相关自己这一头，
// 按条件取是下游、相关的对面那一头和子项。认识接口的形状，不认识 Svelte 和消息表。
import { fetchDocsWith, fetchFacetsWith } from '../api/queries';
import type { DocSummary, Facets } from '../api/types';
import { facetsOf, mergeFacets } from './judgments';
import { groupPageSize, type GroupData, type TraceGroup, type TraceNode } from './relations';

// 按编号取时一批最多带这么多个编号：请求的地址有长度上限。
export const idBatchSize = 50;

// 取一个节点的一组数据。组里已经带着取数要的一切，节点只是给调用方认出“这是谁的组”。lang 给引擎排版
// 显示名，refresh 是不是强制重扫，signal 作废了就不再等结果。
export type GroupLoader = (
  node: TraceNode,
  group: TraceGroup,
  lang: string,
  refresh: boolean,
  signal: AbortSignal,
) => Promise<GroupData>;

function chunk(list: string[], size: number): string[][] {
  const out: string[][] = [];
  for (let at = 0; at < list.length; at += size) out.push(list.slice(at, at + size));
  return out;
}

// 一批编号的查询参数。一页正好装下这一批，不用翻页。
function idsParams(collection: string, ids: string[]): URLSearchParams {
  const params = new URLSearchParams({ name: collection });
  for (const id of ids) params.append('in.id', id);
  params.set('pageSize', String(ids.length));
  return params;
}

interface Fetched {
  items: DocSummary[];
  total: number;
  facets: Facets | null;
}

// 按编号取：这个节点的字段里写着哪些编号，就把那些文档取回来，顺序照字段里的。目标类型有几个集合就各取
// 一遍再并起来。一页装得下时分布由取回的文档算，省一个请求；装不下（引用列表很长）才取一次聚合。
async function fetchByIds(group: TraceGroup, lang: string, refresh: boolean, signal: AbortSignal): Promise<GroupData> {
  const ids = group.ids ?? [];
  const batches = chunk(ids, idBatchSize);
  const requests = group.collections.flatMap((collection) => batches.map((batch) => ({ collection, batch })));
  const pages = await Promise.all(
    requests.map(({ collection, batch }) => fetchDocsWith(idsParams(collection, batch), lang, refresh, signal)),
  );
  const found = new Map<string, DocSummary>();
  for (const page of pages) {
    for (const doc of page.items) found.set(doc.id, doc);
  }
  const items = ids.flatMap((id) => {
    const doc = found.get(id);
    return doc === undefined ? [] : [doc];
  });
  const total = pages.reduce((sum, page) => sum + page.total, 0);
  let facets = items.length >= total ? facetsOf(items, group.targetType) : null;
  if (facets === null && group.targetType !== null && total > 0) {
    const counts = await Promise.all(
      requests.map(({ collection, batch }) =>
        fetchFacetsWith(idsParams(collection, batch), refresh, signal).catch(() => null),
      ),
    );
    facets = mergeFacets(counts);
  }
  return { items, total, missing: ids.filter((id) => !found.has(id)), facets };
}

// 按条件取：每个查询一页文档加一份聚合。聚合是用“除这个维度以外的其余条件”算的，所以带上的正是这一组的条件。
async function fetchByQuery(group: TraceGroup, lang: string, refresh: boolean, signal: AbortSignal): Promise<Fetched> {
  const results = await Promise.all(
    (group.queries ?? []).map(async ({ params }) => {
      const docs = fetchDocsWith(new URLSearchParams(params), lang, refresh, signal);
      // 聚合取不到只是少了分布，组和文档照常列出来。
      const counts = fetchFacetsWith(new URLSearchParams(params), refresh, signal).catch(() => null);
      const [page, facets] = await Promise.all([docs, counts]);
      return { page, facets };
    }),
  );
  return {
    items: results.flatMap((item) => item.page.items).slice(0, groupPageSize),
    total: results.reduce((sum, item) => sum + item.page.total, 0),
    facets: mergeFacets(results.map((item) => item.facets)),
  };
}

export const loadGroup: GroupLoader = async (_node, group, lang, refresh, signal) => {
  // 两头都读的相关：自己指向的，和指向自己的，并成一组。
  if (group.ids !== null && group.queries !== null) {
    const [own, theirs] = await Promise.all([fetchByIds(group, lang, refresh, signal), fetchByQuery(group, lang, refresh, signal)]);
    const seen = new Set(own.items.map((item) => item.id));
    return {
      items: [...own.items, ...theirs.items.filter((item) => !seen.has(item.id))].slice(0, groupPageSize),
      total: own.total + theirs.total,
      missing: own.missing,
      facets: mergeFacets([own.facets, theirs.facets]),
    };
  }
  if (group.ids !== null) return fetchByIds(group, lang, refresh, signal);
  return { ...(await fetchByQuery(group, lang, refresh, signal)), missing: [] };
};

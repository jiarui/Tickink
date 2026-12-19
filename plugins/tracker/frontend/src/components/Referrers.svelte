<script lang="ts">
  import type { Collection, Doc, DocSummary, Facets, TypeDef } from '../lib/api/types';
  import { fetchDocsWith, fetchFacetsWith } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { fieldText } from '../lib/format/fieldValue';
  import { refresh } from '../lib/state/refresh.svelte';
  import { buildSearch, type ListState } from '../lib/state/listState';
  import { collectionHref, docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { implementedViews, parseViews, tableViewOf } from '../lib/views/config';
  import {
    countOf,
    distributionOf,
    referrerCreateTarget,
    referrerGroups,
    referrerParams,
    type CreateTarget,
    type ReferrerGroup,
  } from '../lib/refs/referrers';

  let {
    doc,
    types,
    collections,
    version,
    canCreate,
    onOpenDoc,
    onDraft,
  }: {
    doc: Doc;
    types: TypeDef[];
    collections: Collection[];
    // 这次打开期间改过东西就变：引用这一篇的文档可能就是刚改过的那一篇，换回来时要重取。
    version: number;
    canCreate: boolean;
    onOpenDoc: (id: string, anchor: string) => void;
    // “新建”：换成一篇引用当前文档的草稿，保存才建。建在哪个集合由 referrerCreateTarget 定。
    onDraft?: (target: CreateTarget) => void;
  } = $props();

  interface GroupData {
    items: DocSummary[];
    total: number;
    loading: boolean;
    error: unknown;
    facets: Facets | null;
  }

  let data = $state<Record<string, GroupData>>({});
  let lastRefresh = 0;

  const messages = $derived(i18n.messages);
  const groups = $derived(referrerGroups(doc.type, doc.collection, types, collections));

  // 每组两个请求：引用它的文档各一页，和它们的聚合（分布用）。聚合是用“除这个维度以外的其余条件”算的，
  // 所以带上的正是这一组的条件。
  $effect(() => {
    const current = groups;
    const id = doc.id;
    const lang = i18n.lang;
    void version;
    const force = refresh.token !== lastRefresh;
    lastRefresh = refresh.token;

    const controller = new AbortController();
    // 先在本地拼好再一次性赋值：在这里读 data 会让它成为这段逻辑自己的依赖，请求回来一写就重跑，
    // 重跑又作废在途的请求，成了死循环。
    const next: Record<string, GroupData> = {};
    for (const group of current) {
      next[keyOf(group)] = { items: [], total: 0, loading: true, error: null, facets: null };
    }
    data = next;

    for (const group of current) {
      const key = keyOf(group);
      void Promise.all([
        fetchDocsWith(referrerParams(group, id), lang, force, controller.signal).catch((problem: unknown) => ({ problem })),
        fetchFacetsWith(referrerParams(group, id), force, controller.signal).catch(() => null),
      ]).then(([page, facets]) => {
        if (controller.signal.aborted) return;
        data = {
          ...data,
          [key]: {
            items: 'page' in page ? page.items : [],
            total: 'page' in page ? page.total : 0,
            loading: false,
            error: 'problem' in page ? page.problem : null,
            facets: facets ?? null,
          },
        };
      });
    }
    return () => controller.abort();
  });

  function keyOf(group: ReferrerGroup): string {
    return group.collection + '.' + group.field.name;
  }

  function open(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpenDoc(id, '');
  }

  // “在表格中查看”：落到那个集合配置里的第一个表格视图，带上这一组的条件。
  // 引用列表的条件是 has.<字段>，地址栏的列表状态里没有这种写法，给不出链接。
  function tableHref(group: ReferrerGroup): string | undefined {
    if (group.field.type !== 'ref') return undefined;
    const views = collections.find((item) => item.name === group.collection)?.views;
    const tableId = tableViewOf(parseViews(views, group.type, implementedViews, i18n.lang).views)?.id;
    if (tableId === undefined) return undefined;
    const state: ListState = {
      collection: group.collection,
      view: tableId,
      q: '',
      tags: [],
      conditions: [{ field: group.field.name, values: [doc.id], unset: false, other: false, from: '', to: '' }],
      folder: undefined,
      sort: [],
      page: 1,
    };
    return collectionHref(buildSearch(state));
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }
</script>

{#if groups.length > 0}
  <section class="referrers" aria-label={messages.doc.referrers.title}>
    <h2 class="referrers-title">{messages.doc.referrers.title}</h2>

    {#each groups as group (keyOf(group))}
      {@const entry = data[keyOf(group)]}
      {@const dist = distributionOf(group.type)}
      {@const href = tableHref(group)}
      {@const target = canCreate ? referrerCreateTarget(group, doc, collections) : null}
      <div class="referrer-group">
        <h3 class="referrer-head">
          <span>{messages.doc.referrers.group(group.type.label, group.field.label)}</span>
          {#if entry !== undefined && !entry.loading}
            <span class="badge">{formatCount(entry.total, i18n.lang)}</span>
            {#if dist !== undefined}
              {#each dist.values ?? [] as value (value)}
                {@const hits = countOf(entry.facets, dist.name, value)}
                {#if hits > 0}
                  <span class="badge enum">{dist.labels?.[value] ?? value} {formatCount(hits, i18n.lang)}</span>
                {/if}
              {/each}
            {/if}
          {/if}
          <span class="referrer-space"></span>
          <!-- “在表格中查看”是切到那个集合的入口，不是溢出提示：只要那个集合有表格视图就给，比如从项目切到它的任务看板。
               这一组超过一页时面板列的是前 50 篇，前面加上还有多少篇。 -->
          {#if entry !== undefined && !entry.loading && entry.total > 0 && href !== undefined}
            <a href={href} onclick={(event) => openTable(event, href)}>
              {entry.total > entry.items.length
                ? `${messages.board.more(formatCount(entry.total - entry.items.length, i18n.lang))} · ${messages.board.showInTable}`
                : messages.board.showInTable}
            </a>
          {/if}
          {#if target !== null && onDraft !== undefined}
            <button type="button" class="button ghost small" onclick={() => onDraft(target)}>
              + {messages.doc.referrers.create(group.type.label)}
            </button>
          {/if}
        </h3>

        {#if entry === undefined || entry.loading}
          <p class="referrer-none">{messages.list.loading}</p>
        {:else if entry.error !== null}
          <p class="referrer-none">{errorText(entry.error, i18n.lang)}</p>
        {:else if entry.items.length === 0}
          <p class="referrer-none">{messages.doc.referrers.none(group.type.label)}</p>
        {:else}
          <ul class="referrer-list">
            {#each entry.items as item (item.id)}
              {@const state = dist !== undefined ? fieldText(item, dist.name, group.type, i18n.lang) : ''}
              <li class:has-errors={item.hasErrors}>
                <a href={docHref(item.id)} onclick={(event) => open(event, item.id)}>
                  {item.title || messages.doc.noTitle}
                </a>
                <span class="referrer-id">{item.id}</span>
                {#if state !== ''}<span class="badge enum">{state}</span>{/if}
                {#if item.hasErrors}
                  <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
                {/if}
              </li>
            {/each}
          </ul>
        {/if}
      </div>
    {/each}
  </section>
{/if}

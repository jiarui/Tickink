<script lang="ts">
  import type { Collection, Doc, DocSummary, Facets, TypeDef } from '../lib/api/types';
  import { fetchDocsWith, fetchFacetsWith } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { fieldText } from '../lib/format/fieldValue';
  import { refresh } from '../lib/state/refresh.svelte';
  import { buildSearch } from '../lib/state/listState';
  import { collectionHref, docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { implementedViews, parseViews, tableViewOf } from '../lib/views/config';
  import { countOf, distributionOf, type CreateTarget } from '../lib/refs/referrers';
  import { childCreateTarget, childrenParams, childrenState } from '../lib/tree/children';

  let {
    doc,
    type,
    collections,
    version,
    canCreate,
    onOpenDoc,
    onDraft,
  }: {
    doc: Doc;
    // 这一篇的类型。子项和它同一个类型，分布看的是它的第一个枚举字段。
    type: TypeDef;
    collections: Collection[];
    // 这次打开期间改过东西就变：子项可能就是刚建出来、刚改过的那一篇，换回来时要重取。
    version: number;
    canCreate: boolean;
    onOpenDoc: (id: string, anchor: string) => void;
    // “新建子项”：换成一篇放进这篇同名文件夹的草稿，保存才建文件和文件夹。
    onDraft?: (target: CreateTarget) => void;
  } = $props();

  let items = $state<DocSummary[]>([]);
  let total = $state(0);
  let loading = $state(true);
  let error = $state<unknown>(null);
  let facets = $state<Facets | null>(null);
  let lastRefresh = 0;

  const messages = $derived(i18n.messages);
  const dist = $derived(distributionOf(type));
  const href = $derived(tableHref());
  const target = $derived(canCreate && onDraft !== undefined ? childCreateTarget(doc, type) : null);

  // 两个请求：这个文件夹里的文档一页，和它们的聚合（分布用）。
  $effect(() => {
    const current = doc;
    const lang = i18n.lang;
    void version;
    const force = refresh.token !== lastRefresh;
    lastRefresh = refresh.token;

    const controller = new AbortController();
    // 换了一篇文档时先把上一篇的子项清掉，不把它们留到新请求回来。
    items = [];
    total = 0;
    loading = true;
    error = null;
    facets = null;

    void Promise.all([
      fetchDocsWith(childrenParams(current), lang, force, controller.signal).catch((problem: unknown) => ({ problem })),
      fetchFacetsWith(childrenParams(current), force, controller.signal).catch(() => null),
    ]).then(([page, found]) => {
      if (controller.signal.aborted) return;
      loading = false;
      if ('page' in page) {
        items = page.items;
        total = page.total;
      } else {
        error = page.problem;
      }
      facets = found ?? null;
    });
    return () => controller.abort();
  });

  function open(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpenDoc(id, '');
  }

  // “在表格中查看”：落到这个集合的第一个表格视图，只看这个文件夹。
  function tableHref(): string | undefined {
    const views = collections.find((item) => item.name === doc.collection)?.views;
    const tableId = tableViewOf(parseViews(views, type, implementedViews, i18n.lang).views)?.id;
    if (tableId === undefined) return undefined;
    return collectionHref(buildSearch({ ...childrenState(doc), view: tableId }));
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }
</script>

<section class="referrers" aria-label={messages.doc.children.title}>
  <h2 class="referrer-head">
    <span>{messages.doc.children.title}</span>
    {#if !loading && error === null}
      <span class="badge">{formatCount(total, i18n.lang)}</span>
      {#if dist !== undefined}
        {#each dist.values ?? [] as value (value)}
          {@const hits = countOf(facets, dist.name, value)}
          {#if hits > 0}
            <span class="badge enum">{dist.labels?.[value] ?? value} {formatCount(hits, i18n.lang)}</span>
          {/if}
        {/each}
      {/if}
    {/if}
    <span class="referrer-space"></span>
    <!-- “在表格中查看”是切到只看这个文件夹的列表的入口，只要那个集合有表格视图就给；超过一页时前面加上还有多少篇。 -->
    {#if !loading && error === null && total > 0 && href !== undefined}
      <a href={href} onclick={(event) => openTable(event, href)}>
        {total > items.length
          ? `${messages.board.more(formatCount(total - items.length, i18n.lang))} · ${messages.board.showInTable}`
          : messages.board.showInTable}
      </a>
    {/if}
    {#if target !== null}
      <button type="button" class="button ghost small" onclick={() => onDraft?.(target)}>
        + {messages.doc.children.create}
      </button>
    {/if}
  </h2>

  {#if loading}
    <p class="referrer-none">{messages.list.loading}</p>
  {:else if error !== null}
    <p class="referrer-none">{errorText(error, i18n.lang)}</p>
  {:else if items.length === 0}
    <p class="referrer-none">{messages.doc.children.none}</p>
  {:else}
    <ul class="referrer-list">
      {#each items as item (item.id)}
        {@const state = dist !== undefined ? fieldText(item, dist.name, type, i18n.lang) : ''}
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
</section>

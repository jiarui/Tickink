<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, PageResult, TraceGroup, TypeDef } from '../lib/api/types';
  import type { TraceView as TraceViewConfig } from '../lib/views/config';
  import { fetchTrace, fetchTraces } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { fieldText, type TitleResolver } from '../lib/format/fieldValue';
  import { boardSortOptions } from '../lib/board/board';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import type { ListState } from '../lib/state/listState';
  import { docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import type { Semantics } from '../lib/semantics/evaluate';
  import { lifecycleFieldOf } from '../lib/trace/judgments';
  import { linkMissingReasonText, markOf, tableHref } from '../lib/trace/head';
  import type { TraceNode } from '../lib/trace/relations';
  import { createTraceView } from '../lib/trace/view.svelte';
  import { viewRows, type ViewRow } from '../lib/trace/viewRows';
  import Banner from '../components/Banner.svelte';
  import JudgmentBadges from '../components/JudgmentBadges.svelte';
  import PopupMenu from '../components/PopupMenu.svelte';
  import TraceGroupHead from '../components/TraceGroupHead.svelte';

  let {
    type,
    view,
    page,
    base,
    collections,
    types,
    semantics,
    version,
    resolve,
    current,
    onOpen,
    onSort,
    onResetSort,
  }: {
    // 根行所在的集合的类型：行上 show 的字段按它排。
    type: TypeDef | null;
    view: TraceViewConfig;
    // 列表的一页，就是根行。由集合页取，和表格共用筛选、排序和分页。
    page: PageResult | null;
    base: ListState;
    // 库里的全部集合：“在表格中查看”要到别的集合里找表格视图。
    collections: Collection[];
    // 全部类型：连着哪个类型有哪些关系、判断和显示名都从类型来。
    types: TypeDef[];
    // 本轮的语义结论：组头的判断和行上的徽章从这里来；还没到时是 null，先不画。
    semantics: Semantics | null;
    // 文档弹窗里改过、删过、新建过东西就变：关系和行都重取。
    version: number;
    resolve?: TitleResolver;
    // 地址栏里开着的文档：行上高亮。
    current: string | null;
    onOpen: (id: string) => void;
    onSort: (field: string) => void;
    onResetSort: () => void;
  } = $props();

  // 组由引擎算好，和面板同一份规则：进来时一批要根行的组头，展开一行取这一行的全的组。按条件取的组一条关系一组，
  // 面板是每个集合一组。
  const trace = createTraceView(fetchTraces, (id, force, signal) => fetchTrace(id, force, signal, 'relation'));
  // 展开着的行，按行的键。键带着分支：同一篇在两条分支上是两行，各展各的。组按编号缓存，
  // 另一处再展开不多发请求。
  let open = $state<Record<string, boolean>>({});

  const messages = $derived(i18n.messages);
  // condition 这类要靠全部类型和消息表排文字的字段，显示时带上。
  const fieldContext = $derived({ types, trace: messages.doc.trace });
  const sortOptions = $derived(boardSortOptions(type, messages.list.columns));
  // 菜单里标出的是真正生效的排序：地址栏里有就用它，没有就是视图配置的默认排序。
  const currentSort = $derived(base.sort[0]);
  const openCount = $derived(Object.values(open).filter((isOpen) => isOpen).length);

  const roots = $derived(page?.items ?? []);
  const flattened = $derived(viewRows({ roots, nodeOf: trace.nodeOf, isOpen: (key) => open[key] === true, types, semantics }));
  const rows = $derived(flattened.rows);
  const wantedHeads = $derived(flattened.wantedHeads);
  const wantedFull = $derived(flattened.wantedFull);

  // 组：画出来的行要组头，展开着的行要全的组，这一轮还没有的才取。保存过、点了“重新读取”就换一轮：在途的不要了，
  // 取到的都重取，旧数据留到新的回来为止，不闪一下“载入中”。
  // 效应只依赖这几个派生值：多展开一行时它照常重跑，但已经取到的和在途的都不动。
  let lastData = '';
  let lastToken = 0;
  $effect(() => {
    const data = JSON.stringify([version, refresh.token]);
    const force = refresh.token !== lastToken;
    lastToken = refresh.token;
    const reload = data !== lastData;
    lastData = data;
    trace.sync(wantedHeads, wantedFull, force, reload);
  });

  // 视图关掉：在途的请求都不要了。这个效应不读任何状态，只在销毁时收拾一次。
  $effect(() => () => trace.close());

  // 文档弹窗关掉后把焦点还给那一行。改过东西时关系和行是重新取数之后才重建的，所以要跟着行看。
  $effect(() => {
    const wanted = cardFocus.wanted;
    if (wanted === null) return;
    void rows;
    const link = document.querySelector<HTMLElement>(`.trace-view .tree-row[data-id="${CSS.escape(wanted)}"] .tree-title`);
    if (link === null) return;
    untrack(() => cardFocus.clear());
    link.focus();
  });

  function toggle(key: string): void {
    open = { ...open, [key]: open[key] !== true };
  }

  function collapseAll(): void {
    open = {};
  }

  function openRow(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpen(id);
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }

  // 超过一页时组尾的“还有 N 篇”：组头上的链接带得出条件时那里已经有了，这里只在没有链接时说明还有多少篇。
  function moreHref(group: TraceGroup, node: TraceNode): string | undefined {
    return tableHref(group, node, types, collections, i18n.lang);
  }

  function sortItems() {
    return [
      { key: '', text: messages.board.defaultOrder, current: currentSort === undefined },
      ...sortOptions.map((option) => ({
        key: option.field,
        text: option.label,
        current: currentSort?.field === option.field,
        hint: currentSort?.field === option.field ? (currentSort.descending ? '↓' : '↑') : undefined,
      })),
    ];
  }

  function pickSort(key: string): void {
    if (key === '') onResetSort();
    else onSort(key);
  }

  // 行上的状态：取值本身由徽章给，显示名按这一行自己的类型和它的生命周期字段排，不拿组的类型顶替。
  function lifecycleText(row: Extract<ViewRow, { kind: 'doc' }>): string {
    const lifecycle = row.badges?.lifecycle ?? '';
    if (lifecycle === '') return '';
    const field = lifecycleFieldOf(types.find((item) => item.name === row.node.type));
    return field?.labels?.[lifecycle] ?? lifecycle;
  }

  function sideText(side: TraceGroup['side']): string {
    const trace = messages.doc.trace;
    return side === 'upstream' ? trace.upstream : side === 'downstream' ? trace.downstream : trace.related;
  }

  function depthOf(row: ViewRow): number {
    return row.kind === 'root' ? 0 : row.depth;
  }

  // 文档行（根行和展开出来的行）才有的几样，别的行是 undefined / false。
  function idOf(row: ViewRow): string | undefined {
    return row.kind === 'root' ? row.doc.id : row.kind === 'doc' ? row.node.id : undefined;
  }

  function titleOf(row: ViewRow): string {
    if (row.kind === 'root') return row.doc.title || messages.doc.noTitle;
    if (row.kind === 'doc') return row.node.title || messages.doc.noTitle;
    return '';
  }

  function expandableOf(row: ViewRow): boolean {
    return (row.kind === 'root' || row.kind === 'doc') && row.expandable;
  }

  function expandedOf(row: ViewRow): boolean {
    return (row.kind === 'root' || row.kind === 'doc') && row.expandable && row.expanded;
  }

  function hasErrorsOf(row: ViewRow): boolean {
    return row.kind === 'root' ? row.doc.hasErrors : row.kind === 'doc' ? row.node.hasErrors : false;
  }
</script>

{#if trace.error !== null}
  <Banner tone="error">
    <p>{errorText(trace.error, i18n.lang)}</p>
    <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.app.retry}</button>
  </Banner>
{/if}

<div class="tree-bar">
  <PopupMenu label={messages.doc.trace.actions} title={messages.board.sort} items={sortItems()} onPick={pickSort} />
  {#if openCount > 0}
    <button type="button" class="button ghost small" onclick={collapseAll}>{messages.tree.collapseAll}</button>
  {/if}
</div>

<ul class="tree-rows trace-view" role="tree" aria-label={messages.doc.trace.title}>
  {#each rows as row (row.key)}
    {@const id = idOf(row)}
    {@const rowTitle = titleOf(row)}
    {@const currentRow = id !== undefined && id === current}
    <li
      class="tree-row"
      class:trace-view-group={row.kind === 'group'}
      class:trace-view-line={row.kind === 'missing' || row.kind === 'more' || row.kind === 'note'}
      class:current={currentRow}
      class:has-errors={hasErrorsOf(row)}
      data-id={id}
      role={id !== undefined ? 'treeitem' : 'none'}
      aria-level={id !== undefined ? depthOf(row) + 1 : undefined}
      aria-expanded={expandableOf(row) ? expandedOf(row) : undefined}
      aria-selected={id !== undefined ? currentRow : undefined}
      style="--depth: {depthOf(row)}"
    >
      {#if row.kind === 'root'}
        <span class="tree-toggle">
          {#if row.expandable}
            <button
              type="button"
              class="tree-toggle-button"
              aria-label={row.expanded ? messages.tree.collapse(rowTitle) : messages.tree.expand(rowTitle)}
              onclick={() => toggle(row.doc.id)}
            >
              {row.expanded ? '▾' : '▸'}
            </button>
          {/if}
        </span>
        <span class="trace-mark" aria-hidden="true"></span>
        <a class="tree-id" href={docHref(row.doc.id)} onclick={(event) => openRow(event, row.doc.id)}>{row.doc.id}</a>
        <a class="tree-title" href={docHref(row.doc.id)} onclick={(event) => openRow(event, row.doc.id)}>
          {row.doc.title || messages.doc.noTitle}
        </a>
        {#if row.doc.hasErrors}
          <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
        {/if}
        {#each view.show as name (name)}
          {@const text = fieldText(row.doc, name, type, i18n.lang, resolve, fieldContext)}
          {#if text !== ''}<span class="tree-field">{text}</span>{/if}
        {/each}
      {:else if row.kind === 'group'}
        <TraceGroupHead group={row.group} node={row.node} {types} {collections} semantics={semantics} />
      {:else if row.kind === 'doc'}
        {@const state = lifecycleText(row)}
        <span class="tree-toggle">
          {#if row.expandable}
            <button
              type="button"
              class="tree-toggle-button"
              aria-label={row.expanded ? messages.tree.collapse(rowTitle) : messages.tree.expand(rowTitle)}
              onclick={() => toggle(row.key)}
            >
              {row.expanded ? '▾' : '▸'}
            </button>
          {/if}
        </span>
        <span class="trace-mark" role="img" aria-label={sideText(row.group.side)}>{markOf(row.group.side)}</span>
        <a class="tree-id" href={docHref(row.node.id)} onclick={(event) => openRow(event, row.node.id)}>
          {row.node.id}
        </a>
        <a class="tree-title" href={docHref(row.node.id)} onclick={(event) => openRow(event, row.node.id)}>
          {rowTitle}
        </a>
        {#if state !== ''}<span class="badge enum">{state}</span>{/if}
        <!-- 这一篇自己的判断求值（满足、不满足、未判）和它的到了没到（到了、没到）。都是这一行的性质，不管展开它的那一篇作废没作废。 -->
        <JudgmentBadges judgment={row.badges?.judgment} reached={row.badges?.reached} />
        {#if row.cycle}
          <!-- 展开路径上已经有这一篇：只列出来，不再展开，免得绕回来。 -->
          <span class="badge trace-cycle">{messages.doc.trace.loopBack}</span>
        {/if}
        {#if row.node.hasErrors}
          <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
        {/if}
      {:else if row.kind === 'missing'}
        <span class="tree-toggle" aria-hidden="true"></span>
        <span class="trace-mark" role="img" aria-label={sideText(row.group.side)}>{markOf(row.group.side)}</span>
        {#if row.group.kind === 'links'}
          <!-- 正文断链是原始链接地址，不是文档编号：只做文本展示，不能点去打开文档。 -->
          <span class="tree-id trace-link-ref">{row.id}</span>
          <span class="trace-missing-text trace-link-reason">
            {linkMissingReasonText(row.group, row.id, messages.doc.trace)}
          </span>
        {:else}
          <span class="tree-id">{row.id}</span>
          <span class="trace-missing-text">{messages.doc.trace.missing}</span>
        {/if}
      {:else if row.kind === 'more'}
        {@const href = moreHref(row.group, row.node)}
        <span class="tree-toggle" aria-hidden="true"></span>
        <span class="trace-mark" aria-hidden="true"></span>
        <p class="tree-more">
          {messages.board.more(formatCount(row.more, i18n.lang))}
          {#if href !== undefined}
            · <a href={href} onclick={(event) => openTable(event, href)}>{messages.board.showInTable}</a>
          {/if}
        </p>
      {:else if row.kind === 'note'}
        <span class="tree-toggle" aria-hidden="true"></span>
        <span class="trace-mark" aria-hidden="true"></span>
        <p class="tree-more trace-note">
          {#if row.note === 'loading'}
            {messages.list.loading}
          {:else}
            {errorText(row.error, i18n.lang)}
            <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.app.retry}</button>
          {/if}
        </p>
      {/if}
    </li>
  {/each}

  {#if page === null || semantics === null}
    <!-- 语义结论没到之前不画：哪些空组值得画（未覆盖、无来源）要看它才知道，先画再改会闪。 -->
    <li class="tree-empty" role="none">{messages.list.loading}</li>
  {:else if rows.length === 0}
    <li class="tree-empty" role="none">{messages.list.empty}</li>
  {/if}
</ul>

<style>
  /* 原始链接地址可能很长：允许它收缩换行，后面的原因文字保持完整。 */
  .trace-link-ref {
    flex: 0 1 auto;
    min-width: 0;
    overflow-wrap: anywhere;
  }

  .trace-link-reason {
    flex: none;
  }
</style>

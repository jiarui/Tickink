<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, PageResult, TraceGroup, TraceRow, TypeDef } from '../lib/api/types';
  import type { TraceView as TraceViewConfig } from '../lib/views/config';
  import { fetchRelation, fetchTraceRows } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { fieldText, type TitleResolver } from '../lib/format/fieldValue';
  import { boardSortOptions } from '../lib/board/board';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import type { ListState } from '../lib/state/listState';
  import { docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { groupsOf as assembleOf } from '../lib/trace/assemble';
  import { relationsOf, requestOf } from '../lib/trace/graph';
  import { createTraceGraph } from '../lib/trace/graph.svelte';
  import { distributionOf } from '../lib/trace/judgments';
  import { markOf, tableHref } from '../lib/trace/head';
  import { definitionsOf, type TraceNode } from '../lib/trace/relations';
  import { viewRows, type NodeGroups, type ViewRow } from '../lib/trace/viewRows';
  import Banner from '../components/Banner.svelte';
  import PopupMenu from '../components/PopupMenu.svelte';
  import TraceGroupHead from '../components/TraceGroupHead.svelte';

  let {
    type,
    view,
    page,
    base,
    collections,
    types,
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
    // 文档弹窗里改过、删过、新建过东西就变：关系和行都重取。
    version: number;
    resolve?: TitleResolver;
    // 地址栏里开着的文档：行上高亮。
    current: string | null;
    onOpen: (id: string) => void;
    onSort: (field: string) => void;
    onResetSort: () => void;
  } = $props();

  const graph = createTraceGraph(fetchRelation, fetchTraceRows);
  // 展开着的行，按行的键。键带着分支：同一篇在两条分支上是两行，各展各的。数据是按编号共享的，
  // 另一处再展开不多发请求。
  let open = $state<Record<string, boolean>>({});

  const messages = $derived(i18n.messages);
  const sortOptions = $derived(boardSortOptions(type, messages.list.columns));
  // 菜单里标出的是真正生效的排序：地址栏里有就用它，没有就是视图配置的默认排序。
  const currentSort = $derived(base.sort[0]);
  const openCount = $derived(Object.values(open).filter((isOpen) => isOpen).length);

  // 一个节点的各组：它连着的关系都取到了才拼得出来；有一条没取到就是没取到。
  function groupsOf(node: TraceNode): NodeGroups | undefined {
    for (const def of relationsOf(node.type, types)) {
      const failed = graph.failure(def.key);
      if (failed !== null) return { groups: [], error: failed };
    }
    const groups = assembleOf(node, graph, types, collections);
    return groups === undefined ? undefined : { groups, error: null };
  }

  const roots = $derived(page?.items ?? []);
  const flattened = $derived(
    viewRows({ roots, groupsOf, isOpen: (key) => open[key] === true, hasRow: graph.hasRow, types }),
  );
  const rows = $derived(flattened.rows);
  const wantedTypes = $derived(flattened.wantedTypes);
  const wantedRows = $derived(flattened.wantedRows);

  // 关系：根类型一进视图就取；别的类型的行画出来了才取它那几条。每条关系一个请求，同一轮里只取一次。
  // 保存过、点了“重新读取”就换一轮：在途的不要了，取到的都重取，旧数据留到新的回来为止，不闪一下“载入中”。
  // 效应只依赖这几个派生值：多展开一行时它照常重跑，但已经取到的和在途的都不动。
  let lastData = '';
  let lastToken = 0;
  $effect(() => {
    const data = JSON.stringify([version, refresh.token]);
    const force = refresh.token !== lastToken;
    lastToken = refresh.token;
    const reload = data !== lastData;
    lastData = data;
    const keys = wantedTypes
      .flatMap((name) => relationsOf(name, types))
      .map((def) => ({ key: def.key, request: requestOf(def, types) }));
    graph.sync(keys, force, reload);
  });

  // 行：展开一行补一个请求，连同它上游全部目标的行。强制重扫跟着令牌走，同上。
  let lastRowsToken = 0;
  $effect(() => {
    const force = refresh.token !== lastRowsToken;
    lastRowsToken = refresh.token;
    graph.wantRows(wantedRows, force);
  });

  // 视图关掉：在途的请求都不要了。这个效应不读任何状态，只在销毁时收拾一次。
  $effect(() => () => graph.close());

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

  // 行上的状态：列的文档的类型里第一个枚举字段的值。行里带的是取值本身，显示名在这里按类型排。
  function stateOf(node: TraceRow, group: TraceGroup): string {
    const dist = distributionOf(definitionsOf(group, types).target);
    if (dist === undefined || node.state === '') return '';
    return dist.labels?.[node.state] ?? node.state;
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

{#if graph.rowsError !== null}
  <Banner tone="error">
    <p>{errorText(graph.rowsError, i18n.lang)}</p>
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
          {@const text = fieldText(row.doc, name, type, i18n.lang, resolve)}
          {#if text !== ''}<span class="tree-field">{text}</span>{/if}
        {/each}
      {:else if row.kind === 'group'}
        <TraceGroupHead group={row.group} node={row.node} {types} {collections} pending={row.pending} />
      {:else if row.kind === 'doc'}
        {@const state = stateOf(row.node, row.group)}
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
        {#if row.cycle}
          <!-- 展开路径上已经有这一篇：只列出来，不再展开，免得绕回来。 -->
          <span class="badge trace-cycle">{messages.doc.trace.cycle}</span>
        {/if}
        {#if row.node.hasErrors}
          <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
        {/if}
      {:else if row.kind === 'missing'}
        <span class="tree-toggle" aria-hidden="true"></span>
        <span class="trace-mark" role="img" aria-label={sideText(row.group.side)}>{markOf(row.group.side)}</span>
        <span class="tree-id">{row.id}</span>
        <span class="trace-missing-text">{messages.doc.trace.missing}</span>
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

  {#if page === null}
    <li class="tree-empty" role="none">{messages.list.loading}</li>
  {:else if rows.length === 0}
    <li class="tree-empty" role="none">{messages.list.empty}</li>
  {/if}
</ul>

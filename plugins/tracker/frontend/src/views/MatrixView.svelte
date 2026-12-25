<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, PageResult, TypeDef } from '../lib/api/types';
  import type { MatrixView as MatrixViewConfig } from '../lib/views/config';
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
  import { requestOf, type RelationIndex } from '../lib/trace/graph';
  import { createTraceGraph } from '../lib/trace/graph.svelte';
  import { verdictOf, type Verdict } from '../lib/trace/judgments';
  import { verdictText } from '../lib/trace/head';
  import {
    buildMatrix,
    legendOf,
    linkOf,
    mergedHref,
    toneOf,
    unlinkedHref,
    unmetHref,
    uncoveredHref,
    verdictLegend,
    verdictTone,
    type LegendEntry,
    type MatrixRow,
  } from '../lib/trace/matrix';
  import Banner from '../components/Banner.svelte';
  import PopupMenu from '../components/PopupMenu.svelte';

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
    // 行所在的集合的类型：行上 show 的字段按它排。
    type: TypeDef | null;
    view: MatrixViewConfig;
    // 列表的一页，就是行。由集合页取，和表格共用筛选、排序和分页。
    page: PageResult | null;
    base: ListState;
    // 库里的全部集合：“在表格中查看”要到别的集合里找表格视图。
    collections: Collection[];
    // 全部类型：关系写在哪个类型的哪个字段上、格子的状态字段都从类型来。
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

  // 行上的状态要的是视图配置的那个枚举字段：按编号取行时带上它。关系和行的缓存、在途去重和作废同追溯视图。
  const graph = createTraceGraph(fetchRelation, (ids, force, signal) =>
    fetchTraceRows(ids, force, signal, view.status === '' ? undefined : view.status),
  );
  // 点开的那一个数：未覆盖、无来源、断链、不满足。一次只开一个。
  let opened = $state<'uncovered' | 'unlinked' | 'broken' | 'unmet' | null>(null);
  // 清单一次最多列这么多篇，多出来的写明还有多少。
  const listLimit = 50;

  const messages = $derived(i18n.messages);
  // condition 这类要靠全部类型和消息表排文字的字段，显示时带上。
  const fieldContext = $derived({ types, trace: messages.doc.trace });
  const sortOptions = $derived(boardSortOptions(type, messages.list.columns));
  // 菜单里标出的是真正生效的排序：地址栏里有就用它，没有就是视图配置的默认排序。
  const currentSort = $derived(base.sort[0]);
  const link = $derived(linkOf(view, type, types));
  const rows = $derived(page?.items ?? []);

  // 要取的整条关系，每条一个请求。分布按格子的状态字段来，对面那一头的按它自己类型显式声明的生命周期字段。
  const requests = $derived(
    link === null
      ? []
      : link.relations.map((def, at) => {
          const request = requestOf(def, types);
          if (at === 0) {
            if (view.status === '') delete request.by;
            else request.by = view.status;
          }
          return { key: def.key, request };
        }),
  );
  // 关系都取到了才是排得好的矩阵；有一条没取到就先不画，免得画出来又变。
  const loaded = $derived.by(() => {
    const out: RelationIndex[] = [];
    for (const item of requests) {
      const index = graph.relation(item.key);
      if (index === undefined) return null;
      out.push(index);
    }
    return out;
  });
  const failure = $derived(requests.map((item) => graph.failure(item.key)).find((problem) => problem !== null) ?? null);
  const model = $derived(link !== null && loaded !== null ? buildMatrix(rows, link, loaded, collections) : null);

  // 清单里的编号。断链的清单里同一篇会指向好几个找不到的编号：每篇一行，指向的都列出来。
  const listIds = $derived.by(() => {
    if (opened === null || model === null) return [];
    const ids =
      opened === 'uncovered'
        ? model.uncovered
        : opened === 'unlinked'
          ? model.unlinked
          : opened === 'unmet'
            ? model.unmet
            : model.broken.map((entry) => entry.holder);
    return [...new Set(ids)].sort();
  });
  const listShown = $derived(listIds.slice(0, listLimit));
  // 要补取的行：列的编号（标题和状态）和点开的清单里的。行的状态自己带着，不用取。
  const wantedRows = $derived([
    ...new Set([...(model?.columns.map((column) => column.id) ?? []), ...listShown]),
  ]);

  // 关系：保存过、点了“重新读取”就换一轮。在途的不要了，取到的都重取，旧数据留到新的回来为止。
  // 效应只依赖这几个派生值。
  let lastData = '';
  let lastToken = 0;
  $effect(() => {
    const data = JSON.stringify([version, refresh.token]);
    const force = refresh.token !== lastToken;
    lastToken = refresh.token;
    const reload = data !== lastData;
    lastData = data;
    graph.sync(requests, force, reload);
  });

  // 行：翻页、点开一个数就补一次请求。强制重扫跟着令牌走，同上。
  let lastRowsToken = 0;
  $effect(() => {
    const force = refresh.token !== lastRowsToken;
    lastRowsToken = refresh.token;
    graph.wantRows(wantedRows, force);
  });

  // 视图关掉：在途的请求都不要了。这个效应不读任何状态，只在销毁时收拾一次。
  $effect(() => () => graph.close());

  // 文档弹窗关掉后把焦点还给那一行。
  $effect(() => {
    const wanted = cardFocus.wanted;
    if (wanted === null) return;
    void rows;
    const anchor = document.querySelector<HTMLElement>(`.matrix-row[data-id="${CSS.escape(wanted)}"] .tree-title`);
    if (anchor === null) return;
    untrack(() => cardFocus.clear());
    anchor.focus();
  });

  function toggle(which: 'uncovered' | 'unlinked' | 'broken' | 'unmet'): void {
    opened = opened === which ? null : which;
  }

  function openDoc(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpen(id);
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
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

  // 格子的状态：持有方就是行时读行自己的字段，否则读按编号取回来的行。没有值、读不到都是空串。
  function stateOf(holder: string, row: MatrixRow): string {
    const value = holder === row.doc.id ? row.doc.fields[view.status] : graph.row(holder)?.value;
    return typeof value === 'string' ? value : '';
  }

  // 这条关系按求值着色：持有方的类型里有 condition 字段，并且引擎的响应带了 unmet（旧引擎不带，照旧按状态着色）。
  const verdictMode = $derived(model?.judged === true);

  // 格子的求值：持有方就是行时手里是整篇的文档，没有求值，当未判；否则读按编号取回来的行，读不到也是未判。
  function cellVerdict(holder: string, row: MatrixRow): Verdict {
    const found = holder === row.doc.id ? undefined : graph.row(holder);
    return found === undefined ? 'unjudged' : (verdictOf(found) ?? 'unjudged');
  }

  // 格子的文档还没取到：先画一个没有颜色的，不先空心再填色闪一下。看取到的行本身，它是响应的；
  // 图状态里“要过没有”的那两个集合不是，格子画出来之后不会再跟着重算。
  function waiting(holder: string, row: MatrixRow): boolean {
    return holder !== row.doc.id && graph.row(holder) === undefined;
  }

  // 这条边存在，但持有方没达到字段声明的 evidence 条件：换中性样式，不当作有效覆盖。
  function isUnqualified(holder: string): boolean {
    return model?.qualified != null && !model.qualified.has(holder);
  }

  function stateLabel(value: string): string {
    return value === '' ? '' : (link?.status?.labels?.[value] ?? value);
  }

  // 格子悬停时的说明：持有方的编号、标题，和它的状态或者求值。
  function cellText(holder: string, row: MatrixRow): string {
    const found = graph.row(holder);
    const title = holder === row.doc.id ? row.doc.title : (found?.title ?? '');
    let note = verdictMode ? verdictText(cellVerdict(holder, row), messages.doc.trace) : stateLabel(stateOf(holder, row));
    if (isUnqualified(holder)) note = note === '' ? messages.matrix.unqualified : `${note} · ${messages.matrix.unqualified}`;
    return messages.matrix.cell(holder, title || messages.doc.noTitle, note);
  }

  const legend = $derived.by(() => {
    // 按求值着色时图例固定三项，不列状态的取值。
    if (model?.judged === true) return verdictLegend();
    const used = new Set<string>();
    if (model !== null) {
      for (const row of model.rows) {
        for (const holders of row.cells.values()) {
          for (const holder of holders) {
            if (!waiting(holder, row)) used.add(stateOf(holder, row));
          }
        }
      }
    }
    const entries = legendOf(link?.status, view.colors, used);
    if (model?.unqualified === true) entries.push({ kind: 'unqualified', value: '', tone: 'unqualified' });
    return entries;
  });

  function legendLabel(entry: LegendEntry): string {
    const matrix = messages.matrix;
    if (entry.kind === 'verdict') return verdictText(entry.value as Verdict, messages.doc.trace);
    if (entry.kind === 'none') return matrix.noValue;
    if (entry.kind === 'outside') return matrix.outOfTable;
    if (entry.kind === 'unqualified') return matrix.unqualified;
    return link?.status?.labels?.[entry.value] ?? entry.value;
  }

  function brokenRefsOf(id: string): string {
    return (model?.broken ?? [])
      .filter((entry) => entry.holder === id)
      .map((entry) => entry.ref)
      .join('、');
  }

  const unlinkedTable = $derived(link === null ? undefined : unlinkedHref(link, types, collections, i18n.lang));
  // “未覆盖”的清单超过 50 篇时，剩下的到表格里看：带着“没有被指向”的条件落到行所在的类型的集合里。
  const uncoveredTable = $derived(
    link === null || type === null ? undefined : uncoveredHref(link, type, types, collections, i18n.lang),
  );
  // “不满足”的清单一样：带着“判断不满足”的条件落到持有方的集合里。
  const unmetTable = $derived(link === null ? undefined : unmetHref(link, types, collections, i18n.lang));
  // 列头写的是哪一头：行是持有方时列是被指向的类型，反过来也是。行是持有方时关系只指向一个类型。
  const columnType = $derived(
    link === null ? '' : (link.rowsHold ? (link.target ?? link.holder) : link.holder).label,
  );
</script>

{#if failure !== null}
  <Banner tone="error">
    <p>{errorText(failure, i18n.lang)}</p>
    <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.app.retry}</button>
  </Banner>
{/if}
{#if graph.rowsError !== null}
  <Banner tone="error">
    <p>{errorText(graph.rowsError, i18n.lang)}</p>
    <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.app.retry}</button>
  </Banner>
{/if}

<div class="matrix-bar">
  <PopupMenu label={messages.matrix.actions} title={messages.board.sort} items={sortItems()} onPick={pickSort} />
  {#if model !== null}
    {#if model.derive}
      {#if model.covered}
        <button
          type="button"
          class="matrix-count"
          class:open={opened === 'uncovered'}
          aria-expanded={opened === 'uncovered'}
          onclick={() => toggle('uncovered')}
        >
          {messages.matrix.uncovered(model.uncovered.length)}
        </button>
      {/if}
      <button
        type="button"
        class="matrix-count"
        class:open={opened === 'unlinked'}
        aria-expanded={opened === 'unlinked'}
        onclick={() => toggle('unlinked')}
      >
        {messages.matrix.unlinked(model.unlinked.length)}
      </button>
    {/if}
    {#if model.judged}
      <!-- 这条关系写在带条件字段的类型上：不满足的是全库的篇数，来自整条关系。 -->
      <button
        type="button"
        class="matrix-count"
        class:open={opened === 'unmet'}
        aria-expanded={opened === 'unmet'}
        onclick={() => toggle('unmet')}
      >
        {messages.matrix.unmet(model.unmet.length)}
      </button>
    {/if}
    <button
      type="button"
      class="matrix-count"
      class:open={opened === 'broken'}
      aria-expanded={opened === 'broken'}
      onclick={() => toggle('broken')}
    >
      {messages.matrix.broken(model.broken.length)}
    </button>
    {#if legend.length > 0}
      <span class="matrix-legend" role="img" aria-label={messages.matrix.legend}>
        {#each legend as entry (entry.kind + entry.value)}
          <span><span class="matrix-swatch tone-{entry.tone}" class:none={entry.tone === 'none'} aria-hidden="true"></span>{legendLabel(entry)}</span>
        {/each}
      </span>
    {/if}
  {/if}
</div>

{#if opened !== null && model !== null && link !== null}
  {@const total = listIds.length}
  {@const title = opened === 'uncovered'
    ? messages.matrix.uncoveredTitle(link.holder.label)
    : opened === 'unlinked'
      ? messages.matrix.unlinkedTitle(link.holder.label, link.field.label)
      : opened === 'unmet'
        ? messages.matrix.unmetTitle(link.holder.label)
        : messages.matrix.brokenTitle(link.holder.label, link.field.label)}
  <section class="matrix-list" aria-label={title}>
    <p class="matrix-list-title">{title}</p>
    {#if listShown.length === 0}
      <p class="tree-more">{messages.matrix.none}</p>
    {:else}
      <ul class="matrix-list-rows">
        {#each listShown as id (id)}
          <li>
            <a class="tree-id" href={docHref(id)} onclick={(event) => openDoc(event, id)}>{id}</a>
            <a class="tree-title" href={docHref(id)} onclick={(event) => openDoc(event, id)}>
              {graph.row(id)?.title || messages.doc.noTitle}
            </a>
            {#if opened === 'broken'}
              <span class="matrix-list-note">→ {brokenRefsOf(id)} · {messages.doc.trace.missing}</span>
            {/if}
          </li>
        {/each}
      </ul>
      {#if total > listShown.length}
        <p class="tree-more">{messages.board.more(formatCount(total - listShown.length, i18n.lang))}</p>
      {/if}
    {/if}
    {#if opened === 'unlinked' && unlinkedTable !== undefined}
      <p class="tree-more">
        <a href={unlinkedTable} onclick={(event) => openTable(event, unlinkedTable)}>{messages.board.showInTable}</a>
      </p>
    {/if}
    {#if opened === 'uncovered' && uncoveredTable !== undefined}
      <p class="tree-more">
        <a href={uncoveredTable} onclick={(event) => openTable(event, uncoveredTable)}>{messages.board.showInTable}</a>
      </p>
    {/if}
    {#if opened === 'unmet' && unmetTable !== undefined}
      <p class="tree-more">
        <a href={unmetTable} onclick={(event) => openTable(event, unmetTable)}>{messages.board.showInTable}</a>
      </p>
    {/if}
  </section>
{/if}

{#if model === null}
  {#if failure === null && page !== null && rows.length > 0}
    <p class="muted matrix-note">{messages.list.loading}</p>
  {/if}
{:else if rows.length > 0}
  <div class="matrix-wrap">
    <table class="matrix" aria-label={view.name}>
      <thead>
        <tr>
          <th class="matrix-corner" scope="col">{columnType}</th>
          {#each model.columns as column (column.id)}
            {@const title = graph.row(column.id)?.title ?? ''}
            {@const text = title === '' ? column.id : messages.matrix.cell(column.id, title, '')}
            <th class="matrix-col" scope="col" data-id={column.id}>
              <a
                class="matrix-col-link"
                href={docHref(column.id)}
                title={`${text} · ${messages.matrix.columnCount(column.count)}`}
                onclick={(event) => openDoc(event, column.id)}
              >
                <span class="matrix-col-count">{column.count}</span>
                <span class="matrix-col-text">{column.id} {title}</span>
              </a>
            </th>
          {/each}
          {#if model.merged > 0}
            <th class="matrix-col matrix-merged" scope="col">
              <span class="matrix-col-link matrix-col-plain">
                <span class="matrix-col-text">{messages.matrix.others(model.merged)}</span>
              </span>
            </th>
          {/if}
        </tr>
      </thead>
      <tbody>
        {#each model.rows as row (row.doc.id)}
          {@const currentRow = row.doc.id === current}
          <tr class:current={currentRow} class:has-errors={row.doc.hasErrors}>
            <th class="matrix-row" scope="row" data-id={row.doc.id}>
              <!-- 行头同追溯视图的根行：编号、标题、show 的字段、错误标记，再加上判断。 -->
              <div class="tree-row matrix-row-line">
                <a class="tree-id" href={docHref(row.doc.id)} onclick={(event) => openDoc(event, row.doc.id)}>
                  {row.doc.id}
                </a>
                <a class="tree-title" href={docHref(row.doc.id)} onclick={(event) => openDoc(event, row.doc.id)}>
                  {row.doc.title || messages.doc.noTitle}
                </a>
                {#if row.doc.hasErrors}
                  <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
                {/if}
                {#each view.show as name (name)}
                  {@const text = fieldText(row.doc, name, type, i18n.lang, resolve, fieldContext)}
                  {#if text !== ''}<span class="tree-field">{text}</span>{/if}
                {/each}
                <!-- 标记写短的不把行撑高，悬停时的说明同追溯面板。 -->
                {#if row.uncovered && link !== null}
                  <span class="badge warn" title={messages.doc.trace.uncovered(link.holder.label)}>
                    {messages.matrix.uncoveredMark}
                  </span>
                {:else if row.unlinked && link !== null}
                  <span class="badge" title={messages.matrix.unlinkedHint(link.field.label)}>
                    {messages.matrix.unlinkedMark}
                  </span>
                {/if}
              </div>
            </th>
            {#each model.columns as column (column.id)}
              {@const holders = row.cells.get(column.id)}
              {@const holder = holders?.[0]}
              <td class="matrix-cell" class:filled={holder !== undefined}>
                {#if holder !== undefined}
                  {@const value = stateOf(holder, row)}
                  {@const baseTone = model.judged
                    ? verdictTone(cellVerdict(holder, row))
                    : toneOf(link?.status, view.colors, value)}
                  {@const unqualified = isUnqualified(holder) && baseTone !== 'dropped'}
                  {@const tone = unqualified ? 'unqualified' : baseTone}
                  <!-- 格子的文档从行头、列头都能打开，这里不进 Tab 的顺序：一格一个的话有上万个落脚点。 -->
                  <a
                    class="matrix-dot"
                    class:waiting={waiting(holder, row)}
                    class:none={tone === 'none'}
                    class:tone-ok={tone === 'ok'}
                    class:tone-warn={tone === 'warn'}
                    class:tone-danger={tone === 'danger'}
                    class:tone-neutral={tone === 'neutral'}
                    class:tone-dropped={tone === 'dropped'}
                    class:tone-unqualified={tone === 'unqualified'}
                    tabindex="-1"
                    href={docHref(holder)}
                    title={cellText(holder, row)}
                    aria-label={cellText(holder, row)}
                    onclick={(event) => openDoc(event, holder)}
                  >
                    <span aria-hidden="true"></span>
                  </a>
                {/if}
              </td>
            {/each}
            {#if model.merged > 0}
              {@const count = row.overflow.size}
              {@const href = count > 0 && link !== null ? mergedHref(model, row, link, types, collections, i18n.lang) : undefined}
              <td class="matrix-cell matrix-merged">
                {#if count > 0}
                  {#if href !== undefined}
                    <a
                      class="matrix-plus"
                      href={href}
                      title={messages.board.showInTable}
                      onclick={(event) => openTable(event, href)}
                    >
                      {messages.matrix.plus(count)}
                    </a>
                  {:else}
                    <span class="matrix-plus">{messages.matrix.plus(count)}</span>
                  {/if}
                {/if}
              </td>
            {/if}
          </tr>
        {/each}
      </tbody>
    </table>
  </div>
{/if}

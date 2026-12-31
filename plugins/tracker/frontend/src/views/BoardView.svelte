<script lang="ts">
  import { untrack } from 'svelte';
  import type { DocSummary, Facets, TypeDef } from '../lib/api/types';
  import type { KanbanView } from '../lib/views/config';
  import { buildSearch, withView, type ListState } from '../lib/state/listState';
  import { collectionHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { fetchDocs, saveDoc } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import type { TitleResolver } from '../lib/format/fieldValue';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import {
    boardColumns,
    boardSortOptions,
    columnKey,
    columnLimit,
    columnSpecs,
    columnState,
    facetCount,
    planMove,
    visibleLanes,
    type ColumnView,
    type Snapshot,
  } from '../lib/board/board';
  import { CardMover, type MoverState } from '../lib/board/mover';
  import { parentOf } from '../lib/tree/children';
  import { semanticStore } from '../lib/semantics/store.svelte';
  import type { Semantics } from '../lib/semantics/evaluate';
  import BoardCard from '../components/BoardCard.svelte';
  import Banner from '../components/Banner.svelte';
  import PopupMenu from '../components/PopupMenu.svelte';

  let {
    type,
    view,
    base,
    list,
    facets,
    types,
    semantics,
    ids,
    version,
    resolve,
    tableId,
    canCreate,
    onOpen,
    onCreate,
    onSort,
    onResetSort,
  }: {
    type: TypeDef | null;
    view: KanbanView;
    base: ListState;
    // 地址栏里的状态：相对日期条件还是关键字。查询用 base（已经展开成区间），写回地址栏的链接用它，链接里留着关键字。
    list: ListState;
    facets: Facets | null;
    // 库里的全部类型：condition 这类字段显示文字时要用。
    types: TypeDef[];
    // 本轮的语义结论：卡片上的徽章从这里来；还没到时是 null，先不画。
    semantics: Semantics | null;
    // 地址栏里的语义条件算出的编号集（lib/semantics/query）：有它时每一列的查询都带上；null 是结论还没到，先不查。
    ids?: string[] | null;
    // 文档弹窗里改过、删过、新建过东西就变：各列跟着重新取一遍。
    version: number;
    // 单个 ref 字段的“编号 → 标题”，拿不到就显示编号。
    resolve?: TitleResolver;
    // “在表格中查看”落到哪个视图：配置里第一个表格视图的 id，由集合页给出。没有表格视图时不出这个链接。
    tableId?: string;
    canCreate: boolean;
    onOpen: (id: string) => void;
    // 在某一栏里新建，带上这一栏的取值；兜底的“其他”栏是 null。
    onCreate: (value: string | null) => void;
    onSort: (field: string) => void;
    onResetSort: () => void;
  } = $props();

  let snapshot = $state<Snapshot>({});
  let moverState = $state<MoverState>({ moved: {}, busy: new Set<string>(), conflicts: [], error: null });
  let dragging = $state<DocSummary | null>(null);
  let overKey = $state<string | null>(null);
  let announcement = $state('');
  let lastRefresh = 0;

  const messages = $derived(i18n.messages);
  const groupField = $derived(type?.fields.find((item) => item.name === view.groupBy));

  // 全部条目。“移到…”菜单用这一份：藏起来的条目也能把卡片移进去。
  const columns = $derived(boardColumns(view, type, snapshot, moverState.moved, messages.list.other));
  const targets = $derived(columns.map((column) => ({ key: column.key, title: column.title, value: column.value })));
  // 画出来的条目由各自的显示方式决定（见 board.ts 的 visibleLanes）。
  const visible = $derived(visibleLanes(columns));
  // 配置成不画、却里面有卡片的条目：不能让这些文档悄无声息地不见，顶部说一声并给去表格的路。
  const tucked = $derived(columns.filter((column) => column.display === 'hidden' && column.total > 0 && !column.loading));
  // 各列卡片的徽章（判断、到了没到）一批算完，按编号取。
  const badges = $derived(
    new Map((semantics?.rowBadges(visible.flatMap((column) => column.items.map((doc) => doc.id))) ?? []).map((item) => [item.id, item])),
  );

  // 文档弹窗关掉后把焦点还给那张卡片。改过东西时卡片是重新取数之后才重建的，所以要跟着快照看。
  $effect(() => {
    const wanted = cardFocus.wanted;
    if (wanted === null) return;
    void columns;
    const card = document.querySelector<HTMLElement>(`.board-card[data-id="${CSS.escape(wanted)}"] .board-card-title`);
    if (card === null) return;
    untrack(() => cardFocus.clear());
    card.focus();
  });
  const sortOptions = $derived(boardSortOptions(type, messages.list.columns));
  // 列菜单里标出的是真正生效的排序：地址栏里有就用它，没有就是视图配置的默认排序。
  const currentSort = $derived(base.sort[0]);

  const mover = new CardMover({
    groupBy: () => view.groupBy,
    send: (id, rev, fields) => saveDoc(id, i18n.lang, { rev, fields }),
    onChange: (state) => {
      moverState = state;
    },
  });

  $effect(() => () => mover.dispose());

  // 每个条目一条查询：条目是配置的一部分，不是查询结果，所以空着的也要发（拿到 0 和 total），
  // 设成 auto 的条目更要靠它才知道该不该画。
  $effect(() => {
    const specs = columnSpecs(view);
    const current = base;
    const lang = i18n.lang;
    const wanted = ids;
    void version;
    const force = refresh.token !== lastRefresh;
    lastRefresh = refresh.token;

    mover.reset();
    // 聚合只是数据到达前的一个占位计数：用 untrack 读，别让它成为这次取数的依赖，
    // 否则聚合一到就会把整板再取一遍（5000 篇上就是多四个请求）。
    const hint = untrack(() => facets);
    const known = untrack(() => type);
    // 旧的一板留到新的到达：写后重取时卡片不清空、滚动不回顶，只标着在取。
    // 条目键不在这一版配置里的（换了视图或集合）自然落掉。
    const previous = untrack(() => snapshot);
    const next: Snapshot = {};
    for (const spec of specs) {
      const kept = previous[spec.key];
      next[spec.key] = {
        items: kept?.items ?? [],
        total: facetCount(hint, view.groupBy, spec.value, known),
        loading: true,
        error: null,
      };
    }
    snapshot = next;

    const controller = new AbortController();
    for (const spec of specs) {
      // 语义条件还没算出编号集时（null）每一列都等：fetchDocs 给空页，不会把没筛的整列先画出来。
      if (wanted === null) continue;
      fetchDocs(columnState(current, view.groupBy, spec.value), lang, force, controller.signal, columnLimit, wanted)
        .then((page) => {
          if (controller.signal.aborted) return;
          snapshot = { ...snapshot, [spec.key]: { items: page.items, total: page.total, loading: false, error: null } };
        })
        .catch((problem) => {
          if (controller.signal.aborted || isAbort(problem)) return;
          const data = snapshot[spec.key];
          snapshot = { ...snapshot, [spec.key]: { ...data, loading: false, error: problem } };
        });
    }
    return () => controller.abort();
  });

  async function move(doc: DocSummary, value: string | null): Promise<void> {
    if (moverState.busy.has(doc.id) || planMove(view, doc, value) === null) return;
    const from = columns.find((column) => column.items.some((item) => item.id === doc.id))?.key ?? columnKey(value);
    const target = columns.find((column) => column.value === value);

    await mover.move(doc, from, columnKey(value), value);
    const state = mover.state;
    if (state.conflicts.some((item) => item.id === doc.id)) {
      announcement = messages.board.conflictOne(doc.title || doc.id);
    } else if (state.error !== null) {
      announcement = messages.board.moveFailed;
    } else {
      announcement = messages.board.moved(doc.title || doc.id, target?.title ?? '');
      // 移动了就换了语义结论：进展、阻塞这些都看状态。
      void semanticStore.saved();
    }
  }

  async function retryConflicts(): Promise<void> {
    await mover.retry();
    announcement = mover.state.conflicts.length === 0 ? messages.doc.saved : messages.board.moveFailed;
  }

  function reload(): void {
    mover.dismiss();
    announcement = '';
    refresh.bump();
  }

  function onDragOver(event: DragEvent, column: ColumnView): void {
    if (dragging === null) return;
    event.preventDefault();
    if (event.dataTransfer !== null) event.dataTransfer.dropEffect = 'move';
    overKey = column.key;
  }

  function onDragLeave(event: DragEvent, key: string): void {
    const related = event.relatedTarget as Node | null;
    if (related !== null && (event.currentTarget as HTMLElement).contains(related)) return;
    if (overKey === key) overKey = null;
  }

  function onDrop(event: DragEvent, column: ColumnView): void {
    event.preventDefault();
    overKey = null;
    const doc = dragging;
    dragging = null;
    if (doc !== null) void move(doc, column.value);
  }

  // “还有 N 篇 · 在表格中查看”：列出这一栏的条件，切到表格视图。
  // 表格视图的 id 不写死：看板只拿到自己这一个视图，落在哪个表格上由集合页给（tableId）。
  function tableHref(column: ColumnView): string {
    return collectionHref(buildSearch(withView(columnState(list, view.groupBy, column.value), tableId)));
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }

  // “其他”栏里新建出来的文档要有默认值才会落在别处，所以这一栏只在字段没有默认值时才给“新建”。
  function canCreateIn(column: ColumnView): boolean {
    if (!canCreate) return false;
    return column.value !== null || groupField?.default === undefined;
  }

  // 第一项是“默认顺序”：去掉地址栏里的 sort，回到视图配置的排序。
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
</script>

{#each tucked as column (column.key)}
  <p class="board-tucked">
    {messages.board.hiddenLane(column.title, column.total)}
    {#if tableId !== undefined}
      <a href={tableHref(column)} onclick={(event) => openTable(event, tableHref(column))}>{messages.board.showInTable}</a>
    {/if}
  </p>
{/each}

{#if moverState.conflicts.length > 0}
  <Banner tone="warning" title={messages.doc.conflict}>
    <p>
      {moverState.conflicts.length === 1
        ? messages.board.conflictOne(moverState.conflicts[0].title || moverState.conflicts[0].id)
        : messages.board.conflictMany(moverState.conflicts.map((item) => item.title || item.id))}
    </p>
    <div class="actions">
      <button type="button" class="button" onclick={reload}>{messages.board.reload}</button>
      <button type="button" class="button primary" onclick={() => void retryConflicts()}>{messages.board.overwrite}</button>
    </div>
  </Banner>
{/if}

{#if moverState.error !== null}
  <Banner tone="error" title={messages.board.moveFailed}>
    <p>{errorText(moverState.error, i18n.lang)}</p>
    <button type="button" class="button ghost small" onclick={() => mover.clearError()}>{messages.list.clear}</button>
  </Banner>
{/if}

<p class="visually-hidden" aria-live="polite">{announcement}</p>

<div class="board">
  {#each visible as column (column.key)}
    <section
      class="board-column tone-{column.tone}"
      class:other={column.value === null}
      class:over={overKey === column.key}
      aria-label={`${column.title} ${formatCount(column.total, i18n.lang)}`}
      ondragover={(event) => onDragOver(event, column)}
      ondragleave={(event) => onDragLeave(event, column.key)}
      ondrop={(event) => onDrop(event, column)}
    >
      <header
        class="board-column-head"
        title={column.value === null ? messages.board.otherHint(groupField?.label ?? view.groupBy) : undefined}
      >
        <span class="board-column-title">{column.title}</span>
        <span class="board-column-count">{formatCount(column.total, i18n.lang)}</span>
        <PopupMenu
          label={messages.board.columnActions(column.title)}
          title={messages.board.sort}
          items={sortItems()}
          onPick={pickSort}
        />
      </header>

      <div class="board-cards">
        {#each column.items as doc (doc.id)}
          <BoardCard
            {doc}
            {view}
            {type}
            {types}
            {resolve}
            parent={parentOf(doc)}
            currentKey={column.key}
            {targets}
            busy={moverState.busy.has(doc.id)}
            conflict={moverState.conflicts.some((item) => item.id === doc.id)}
            badges={badges.get(doc.id)}
            {onOpen}
            onMove={(value) => void move(doc, value)}
            onDragState={(current) => {
              dragging = current;
              if (current === null) overKey = null;
            }}
          />
        {/each}

        {#if column.items.length === 0}
          <p class="board-empty">
            {#if column.loading}
              {messages.board.loading}
            {:else if column.error !== null}
              <span>{errorText(column.error, i18n.lang)}</span>
              <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.board.retry}</button>
            {:else}
              {messages.board.empty}
            {/if}
          </p>
        {/if}
      </div>

      {#if column.more}
        <p class="board-more">
          {messages.board.more(formatCount(column.total - columnLimit, i18n.lang))}
          {#if tableId !== undefined}
            · <a href={tableHref(column)} onclick={(event) => openTable(event, tableHref(column))}>{messages.board.showInTable}</a>
          {/if}
        </p>
      {/if}

      {#if canCreateIn(column)}
        <button type="button" class="board-add" onclick={() => onCreate(column.value)}>
          + {messages.board.addHere}
        </button>
      {/if}
    </section>
  {/each}
</div>

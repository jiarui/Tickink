<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, DocSummary, Facets, TypeDef } from '../lib/api/types';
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
  import { loadRefOptions, refOptions } from '../lib/refs/options.svelte';
  import { optionsOf, targetsOf } from '../lib/refs/targets';
  import {
    boardColumns,
    boardSortOptions,
    columnKey,
    columnLimit,
    columnState,
    emptyPlan,
    facetCount,
    missingOrder,
    planLanes,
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
    collections,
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
    // 库里的全部集合：按引用字段分组时条目是 of 指向的类型的全部文档，候选值按集合来取。
    collections: Pick<Collection, 'name' | 'type'>[];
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

  const messages = $derived(i18n.messages);
  const groupField = $derived(type?.fields.find((item) => item.name === view.groupBy));
  // 按引用字段分组：条目是被指向的文档，不是配置里写死的。
  const byRef = $derived(view.groupKind === 'ref');
  const refTargets = $derived(byRef && groupField !== undefined ? targetsOf(groupField, type?.name ?? '') : []);

  // 候选值自己取：没写 of 的引用指向自己所在的类型，集合页不会替它加载。有缓存，和集合页重复调用无害。
  $effect(() => {
    const stops = refTargets.map((target) => loadRefOptions(target, collections));
    return () => {
      for (const stop of stops) stop();
    };
  });

  // 条目的主体是候选值（of 指向的类型的全部文档）；聚合里出现、候选里没有的编号是指向已删文档的引用，也各成一栏。
  const extra = $derived.by(() => {
    if (!byRef || groupField === undefined) return [];
    const options = optionsOf(groupField, type?.name ?? '', refOptions).map((option) => option.value);
    const seen = facets?.fields.find((item) => item.field === view.groupBy)?.values.map((item) => item.value) ?? [];
    return [...new Set([...options, ...seen])];
  });
  // 候选值取失败：说一声并给重试，不停在“载入中”。失败也记了条目，loaded() 为真，所以 ready 还要看有没有错。
  const refError = $derived(byRef ? refTargets.map((target) => refOptions.error(target)).find((item) => item !== null) ?? null : null);
  // 候选值没到、或者取失败时条目还不全，每一个都会像不存在：先不画。聚合到了才知道哪些栏是空的。
  const ready = $derived(
    !byRef ||
      (facets !== null && refTargets.every((target) => refOptions.loaded(target) && refOptions.error(target) === null)),
  );
  // 要画哪些条目、哪些不发查询。枚举看板的条目是配置的一部分，这份清单不随聚合变；引用看板的跟着候选值和聚合走。
  const lanes = $derived(byRef ? (ready ? planLanes(view, facets, extra) : emptyPlan) : planLanes(view, null, []));
  const lanesKey = $derived(lanes.key);
  // order 里点了名、库里却没有的编号：不成条目，顶上提一句。
  const missing = $derived(byRef && ready ? missingOrder(view, extra) : []);

  // 全部条目。“移到…”菜单用这一份：藏起来的条目也能把卡片移进去。
  const columns = $derived(
    boardColumns(view, type, snapshot, moverState.moved, messages.list.other, columnLimit, { specs: lanes.specs, resolve }),
  );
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

  // 每个条目一条查询：枚举看板的条目是配置的一部分，不是查询结果，空着的也要发（拿到 0 和 total），
  // 设成 auto 的条目更要靠它才知道该不该画。
  $effect(() => {
    // 取数只认这个字符串：条目清单和哪些栏要查都没变就不重取。枚举看板它恒定，聚合不再是依赖；
    // 引用看板保存后 version 和聚合各触发一次，只有空栏的集合变了才取第二遍。
    void lanesKey;
    const current = base;
    const lang = i18n.lang;
    const wanted = ids;
    void version;
    // “重新读取”等锚点落定再跟着取：不带 refresh=1，读刚扫出来的那份快照。
    void refresh.settled;

    mover.reset();
    // 聚合只是数据到达前的一个占位计数：用 untrack 读。引用看板的空栏集合已经压进 lanesKey，
    // 这里再 tracked 地读一遍聚合，就又回到“聚合一到就把整板再取一遍”。
    const hint = untrack(() => facets);
    const known = untrack(() => type);
    const { specs, skip } = untrack(() => lanes);
    // 旧的一板留到新的到达：写后重取时卡片不清空、滚动不回顶，只标着在取。
    // 条目键不在这一版清单里的（换了视图或集合）自然落掉。
    const previous = untrack(() => snapshot);
    const next: Snapshot = {};
    const skipped = new Set<string>();
    for (const spec of specs) {
      const kept = previous[spec.key];
      // 聚合说了是空的条目不查，直接画空的：候选值多半没有卡片（做完的里程碑、还没排任务的项目）。
      // 上一版里还有卡片的照常查，不然刚拖走最后一张卡的那一栏会先空一下再取。
      const skipIt = skip.has(spec.key) && (kept?.items.length ?? 0) === 0;
      if (skipIt) skipped.add(spec.key);
      next[spec.key] = {
        items: skipIt ? [] : (kept?.items ?? []),
        total: facetCount(hint, view.groupBy, spec.value, known),
        loading: !skipIt,
        error: null,
      };
    }
    snapshot = next;

    const controller = new AbortController();
    for (const spec of specs) {
      if (skipped.has(spec.key)) continue;
      // 语义条件还没算出编号集时（null）每一列都等：fetchDocs 给空页，不会把没筛的整列先画出来。
      if (wanted === null) continue;
      fetchDocs(columnState(current, view.groupBy, spec.value, byRef), lang, false, controller.signal, columnLimit, wanted)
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
    return collectionHref(buildSearch(withView(columnState(list, view.groupBy, column.value, byRef), tableId)));
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }

  // 兜底栏收哪些文档。按引用字段分组时没有取值表，只有“没设置”一种。
  function catchAllHint(): string {
    const field = groupField?.label ?? view.groupBy;
    return byRef ? messages.board.unsetHint(field) : messages.board.otherHint(field);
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

{#if missing.length > 0}
  <p class="board-tucked">{messages.board.orderMissing(missing)}</p>
{/if}

{#if byRef && !ready}
  <p class="board-tucked">{refError === null ? messages.board.loading : errorText(refError, i18n.lang)}</p>
{/if}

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
      <header class="board-column-head" title={column.value === null ? catchAllHint() : undefined}>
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

<script lang="ts">
  import { untrack } from 'svelte';
  import type { DocSummary, Facets, TypeDef } from '../lib/api/types';
  import type { KanbanView } from '../lib/views/config';
  import { clone, buildSearch, withView, type ListState } from '../lib/state/listState';
  import { collectionHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { fetchDocs, saveDoc } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { refresh } from '../lib/state/refresh.svelte';
  import {
    boardColumns,
    columnKey,
    columnLimit,
    columnSpecs,
    columnState,
    facetCount,
    outOfRange,
    planMove,
    type ColumnView,
    type Snapshot,
  } from '../lib/board/board';
  import { CardMover, type MoverState } from '../lib/board/mover';
  import BoardCard from '../components/BoardCard.svelte';
  import Banner from '../components/Banner.svelte';

  let {
    type,
    view,
    base,
    facets,
    onOpen,
  }: {
    type: TypeDef | null;
    view: KanbanView;
    base: ListState;
    facets: Facets | null;
    onOpen: (id: string) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  const groupField = $derived(type?.fields.find((item) => item.name === view.groupBy));
  const extra = $derived(outOfRange(facets, groupField));

  let snapshot = $state<Snapshot>({});
  let moverState = $state<MoverState>({ moved: {}, busy: new Set<string>(), conflicts: [], error: null });
  let dragging = $state<DocSummary | null>(null);
  let overKey = $state<string | null>(null);
  let announcement = $state('');
  let lastRefresh = 0;

  const columns = $derived(boardColumns(view, type, snapshot, moverState.moved, messages.list.unset));
  const targets = $derived(columns.map((column) => ({ key: column.key, title: column.title, value: column.value })));

  const mover = new CardMover({
    groupBy: () => view.groupBy,
    send: (id, rev, fields) => saveDoc(id, i18n.lang, { rev, fields }),
    onChange: (state) => {
      moverState = state;
    },
  });

  $effect(() => () => mover.dispose());

  // 每列一条查询：列是配置的一部分，不是查询结果，所以空列也要发（拿到 0 和 total）。
  $effect(() => {
    const specs = columnSpecs(view);
    const current = base;
    const lang = i18n.lang;
    const force = refresh.token !== lastRefresh;
    lastRefresh = refresh.token;

    mover.reset();
    // 聚合只是数据到达前的一个占位计数：用 untrack 读，别让它成为这次取数的依赖，
    // 否则聚合一到就会把整板再取一遍（5000 篇上就是多四个请求）。
    const hint = untrack(() => facets);
    const next: Snapshot = {};
    for (const spec of specs) {
      next[spec.key] = {
        items: [],
        total: facetCount(hint, view.groupBy, spec.value),
        loading: true,
        error: null,
      };
    }
    snapshot = next;

    const controller = new AbortController();
    for (const spec of specs) {
      fetchDocs(columnState(current, view.groupBy, spec.value), lang, force, controller.signal, columnLimit)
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

  // “还有 N 篇 · 在表格中查看”：列出这一列的条件，切到表格视图。
  function tableHref(column: ColumnView): string {
    return collectionHref(buildSearch(withView(columnState(base, view.groupBy, column.value), 'list')));
  }

  const allHref = $derived(collectionHref(buildSearch(withView(clone(base), 'list'))));

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }
</script>

{#if extra.count > 0}
  <Banner tone="warning" title={messages.board.unknownValues(formatCount(extra.count, i18n.lang), groupField?.label ?? view.groupBy)}>
    <p><a href={allHref} onclick={(event) => openTable(event, allHref)}>{messages.board.showInTable}</a></p>
  </Banner>
{/if}

{#if moverState.conflicts.length > 0}
  <Banner tone="warning" title={messages.doc.conflict}>
    <p>
      {moverState.conflicts.length === 1
        ? messages.board.conflictOne(moverState.conflicts[0].title || moverState.conflicts[0].id)
        : messages.board.conflictMany(moverState.conflicts.map((item) => item.title || item.id).join('、'))}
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
  {#each columns as column (column.key)}
    <section
      class="board-column"
      class:over={overKey === column.key}
      aria-label={`${column.title} ${column.total}`}
      ondragover={(event) => onDragOver(event, column)}
      ondragleave={(event) => onDragLeave(event, column.key)}
      ondrop={(event) => onDrop(event, column)}
    >
      <header class="board-column-head">
        <span class="board-column-title">{column.title}</span>
        <span class="board-column-count">{formatCount(column.total, i18n.lang)}</span>
      </header>

      <div class="board-cards">
        {#each column.items as doc (doc.id)}
          <BoardCard
            {doc}
            {view}
            {type}
            currentKey={column.key}
            {targets}
            busy={moverState.busy.has(doc.id)}
            conflict={moverState.conflicts.some((item) => item.id === doc.id)}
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
        <a class="board-more" href={tableHref(column)} onclick={(event) => openTable(event, tableHref(column))}>
          {messages.board.more(formatCount(column.total - columnLimit, i18n.lang))} · {messages.board.showInTable}
        </a>
      {/if}
    </section>
  {/each}
</div>

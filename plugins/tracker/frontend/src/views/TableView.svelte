<script lang="ts">
  import { untrack } from 'svelte';
  import type { DocSummary, FieldDef, PageResult, TypeDef } from '../lib/api/types';
  import type { TableView as TableViewConfig } from '../lib/views/config';
  import { isSortableAcross } from '../lib/list/scope';
  import type { ListState } from '../lib/state/listState';
  import { i18n } from '../lib/i18n/index.svelte';
  import { fieldText, type TitleResolver } from '../lib/format/fieldValue';
  import { docHref } from '../lib/router/route';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { clampWidth, viewPrefs } from '../lib/state/viewPrefs.svelte';
  import { parentOf } from '../lib/tree/children';
  import type { Semantics } from '../lib/semantics/evaluate';
  import { deadlineFieldsOf, dueBadgesOf } from '../lib/due/due';
  import { today } from '../lib/due/clock.svelte';
  import JudgmentBadges from '../components/JudgmentBadges.svelte';
  import DueBadge from '../components/DueBadge.svelte';

  let {
    scope,
    view,
    page,
    list,
    resolve,
    types,
    semantics,
    onSort,
    onOpen,
  }: {
    // 范围里还有文档可能命中的类型：列的名字、能不能排按它们推，每一格按那一行自己的类型显示。
    scope: TypeDef[];
    view: TableViewConfig;
    page: PageResult | null;
    list: ListState;
    // 单个 ref 字段的“编号 → 标题”，拿不到就显示编号。
    resolve?: TitleResolver;
    // 库里的全部类型：condition 这类字段显示文字时要用。
    types: TypeDef[];
    // 本轮的语义结论：行上的徽章从这里来；还没到时是 null，先不画徽章。
    semantics: Semantics | null;
    onSort: (field: string) => void;
    onOpen: (id: string) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  // condition 这类要靠全部类型和消息表排文字的字段，显示时带上。
  const fieldContext = $derived({ types, trace: messages.doc.trace });
  // 这一页的徽章（判断、到了没到）一批算完，按编号取。
  const badges = $derived(
    new Map((semantics?.rowBadges(page?.items.map((doc) => doc.id) ?? []) ?? []).map((item) => [item.id, item])),
  );

  // 文档弹窗关掉后把焦点还给那一行。改过东西时表格是重新取数之后才重建的，所以要跟着这一页看。
  $effect(() => {
    const wanted = cardFocus.wanted;
    if (wanted === null) return;
    void page;
    const link = document.querySelector<HTMLElement>(`tr[data-id="${CSS.escape(wanted)}"] .cell-title`);
    if (link === null) return;
    untrack(() => cardFocus.clear());
    link.focus();
  });

  // 一行自己的类型：全库的范围里各行类型不同，格子的文字按它排。
  function typeOf(doc: DocSummary): TypeDef | null {
    return scope.find((type) => type.name === doc.type) ?? null;
  }

  // 第一个声明这个字段的类型里的定义。
  function fieldOf(name: string): FieldDef | undefined {
    return scope.find((type) => type.fields.some((field) => field.name === name))?.fields.find((field) => field.name === name);
  }

  function labelOf(column: string): string {
    const system = messages.list.columns as Record<string, string>;
    if (column in system) return system[column];
    return fieldOf(column)?.label ?? column;
  }

  function sortOf(column: string): 'asc' | 'desc' | 'none' {
    const key = list.sort.find((item) => item.field === column);
    if (!key) return 'none';
    return key.descending ? 'desc' : 'asc';
  }

  function textOf(doc: DocSummary, column: string): string {
    return fieldText(doc, column, typeOf(doc), i18n.lang, resolve, fieldContext);
  }

  function typeLabel(doc: DocSummary): string {
    return typeOf(doc)?.label ?? doc.type;
  }

  function open(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpen(id);
  }

  // 列宽记在这台浏览器里，按范围加视图分：一个集合是集合名，全库是 *。拖动手柄时改本地的一份，松手才落进偏好；
  // 换了范围或视图，偏好里那一份换上来。
  const widthsKey = $derived(list.collection ?? '*');
  let widths = $state<Record<string, number>>({});
  $effect(() => {
    widths = viewPrefs.widthsOf(widthsKey, view.id);
  });
  const hasWidths = $derived(Object.keys(widths).length > 0);

  function widthStyle(column: string): string | undefined {
    const width = widths[column];
    return width === undefined ? undefined : `width: ${width}px`;
  }

  function startResize(event: PointerEvent, column: string): void {
    event.preventDefault();
    event.stopPropagation();
    const th = (event.currentTarget as HTMLElement).closest('th');
    if (th === null) return;
    // 第一下拖就把这张表切成固定布局：先把每一列的实测宽度记下来，别的列才不会跳到别的位置。
    const table = th.closest('table');
    const measured: Record<string, number> = {};
    if (table !== null) {
      table.querySelectorAll<HTMLTableCellElement>('thead th').forEach((cell, index) => {
        const name = view.columns[index];
        if (name !== undefined) measured[name] = widths[name] ?? Math.round(cell.getBoundingClientRect().width);
      });
    }
    measured[column] = widths[column] ?? Math.round(th.getBoundingClientRect().width);
    widths = measured;
    const startWidth = measured[column];
    const startX = event.clientX;
    const move = (moveEvent: PointerEvent): void => {
      widths = { ...widths, [column]: clampWidth(startWidth + moveEvent.clientX - startX) };
    };
    const up = (): void => {
      // 整张表的宽度一起落进偏好，下次固定布局还是这个分配。
      viewPrefs.setWidths(widthsKey, view.id, widths);
      removeEventListener('pointermove', move);
      removeEventListener('pointerup', up);
    };
    addEventListener('pointermove', move);
    addEventListener('pointerup', up);
  }

  // 双击手柄：这一列回到自动宽度。
  function resetWidth(column: string): void {
    viewPrefs.setColumnWidth(widthsKey, view.id, column, undefined);
  }
</script>

{#snippet parentLink(id: string)}
  <a class="cell-parent" href={docHref(id)} onclick={(event) => open(event, id)}>{messages.list.childOf(id)}</a>
{/snippet}

<div class="table-wrap">
  <table class="table" class:fixed={hasWidths} class:dense={viewPrefs.density === 'compact'} class:roomy={viewPrefs.density === 'roomy'}>
    <thead>
      <tr>
        {#each view.columns as column (column)}
          {@const sortable = isSortableAcross(column, scope)}
          <th
            scope="col"
            aria-sort={sortOf(column) === 'asc' ? 'ascending' : sortOf(column) === 'desc' ? 'descending' : 'none'}
            style={widthStyle(column)}
          >
            {#if sortable}
              <button
                type="button"
                class="sort-button"
                class:sorted={sortOf(column) !== 'none'}
                onclick={() => onSort(column)}
                title={messages.list.sort(labelOf(column))}
              >
                {labelOf(column)}
                <span class="sort-arrow" aria-hidden="true">
                  {sortOf(column) === 'desc' ? '↓' : sortOf(column) === 'asc' ? '↑' : ''}
                </span>
              </button>
            {:else}
              {labelOf(column)}
            {/if}
            <!-- 列宽的手柄：拖动改宽度，双击回到自动。 -->
            <span
              class="col-resize"
              aria-hidden="true"
              onpointerdown={(event) => startResize(event, column)}
              ondblclick={() => resetWidth(column)}
            ></span>
          </th>
        {/each}
      </tr>
    </thead>
    <tbody>
      {#if page === null}
        <tr><td class="table-loading" colspan={view.columns.length}>{messages.list.loading}</td></tr>
      {:else}
        {#each page.items as doc (doc.id)}
          {@const parent = parentOf(doc)}
          <!-- 这一行自己的类型里声明成截止的日期列：这几格的日期后面跟一枚逾期或临期的提醒，对着今天的日期看；
               做完、作废的一行一枚也没有。别的日期列（构建日期、开始日期）不跟。 -->
          {@const rowType = typeOf(doc)}
          {@const dues = rowType === null ? [] : dueBadgesOf(rowType, doc.fields, today.value)}
          {@const deadlines = new Set(deadlineFieldsOf(rowType).map((field) => field.name))}
          <tr class:has-errors={doc.hasErrors} data-id={doc.id}>
            {#each view.columns as column (column)}
              <td class={column === 'id' || column === 'type' ? 'cell-id' : ''}>
                {#if column === 'id'}
                  <a href={docHref(doc.id)} onclick={(event) => open(event, doc.id)}>{doc.id}</a>
                  {#if parent !== null && !view.columns.includes('title')}
                    {@render parentLink(parent)}
                  {/if}
                {:else if column === 'type'}
                  <!-- 全库的范围里各行类型不同：这一格说清它是哪种文档，悬停带上集合名。 -->
                  <span title={doc.collection}>{typeLabel(doc)}</span>
                {:else if column === 'title'}
                  <a class="cell-title" href={docHref(doc.id)} onclick={(event) => open(event, doc.id)}>
                    {textOf(doc, column) || messages.doc.noTitle}
                  </a>
                  {#if doc.hasErrors}
                    <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
                  {/if}
                  <!-- 这一篇自己的判断求值、它的到了没到：本轮语义结论给在行上的。 -->
                  <span class="cell-badges"><JudgmentBadges judgment={badges.get(doc.id)?.judgment} reached={badges.get(doc.id)?.reached} /></span>
                  {#if parent !== null}
                    {@render parentLink(parent)}
                  {/if}
                {:else if column === 'tags'}
                  <span class="tags">
                    {#each doc.tags as tag (tag)}<span class="tag">{tag}</span>{/each}
                  </span>
                {:else}
                  {textOf(doc, column)}
                  {#if deadlines.has(column)}
                    {@const due = dues.find((item) => item.field === column)?.status}
                    {#if due !== undefined}<DueBadge status={due} />{/if}
                  {/if}
                {/if}
              </td>
            {/each}
          </tr>
        {/each}
      {/if}
    </tbody>
  </table>
</div>

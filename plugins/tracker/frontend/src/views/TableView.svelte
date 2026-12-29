<script lang="ts">
  import { untrack } from 'svelte';
  import type { DocSummary, FieldDef, PageResult, TypeDef } from '../lib/api/types';
  import type { TableView as TableViewConfig } from '../lib/views/config';
  import { isSortableColumn } from '../lib/views/config';
  import type { ListState } from '../lib/state/listState';
  import { i18n } from '../lib/i18n/index.svelte';
  import { fieldText, type TitleResolver } from '../lib/format/fieldValue';
  import { docHref } from '../lib/router/route';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { parentOf } from '../lib/tree/children';
  import type { Semantics } from '../lib/semantics/evaluate';
  import JudgmentBadges from '../components/JudgmentBadges.svelte';

  let {
    type,
    view,
    page,
    list,
    resolve,
    types,
    semantics,
    onSort,
    onOpen,
  }: {
    type: TypeDef | null;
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

  function fieldOf(name: string): FieldDef | undefined {
    return type?.fields.find((field) => field.name === name);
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
    return fieldText(doc, column, type, i18n.lang, resolve, fieldContext);
  }

  function open(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpen(id);
  }
</script>

{#snippet parentLink(id: string)}
  <a class="cell-parent" href={docHref(id)} onclick={(event) => open(event, id)}>{messages.list.childOf(id)}</a>
{/snippet}

<div class="table-wrap">
  <table class="table">
    <thead>
      <tr>
        {#each view.columns as column (column)}
          {@const sortable = isSortableColumn(column, type)}
          <th
            scope="col"
            aria-sort={sortOf(column) === 'asc' ? 'ascending' : sortOf(column) === 'desc' ? 'descending' : 'none'}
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
          <tr class:has-errors={doc.hasErrors} data-id={doc.id}>
            {#each view.columns as column (column)}
              <td class={column === 'id' ? 'cell-id' : ''}>
                {#if column === 'id'}
                  <a href={docHref(doc.id)} onclick={(event) => open(event, doc.id)}>{doc.id}</a>
                  {#if parent !== null && !view.columns.includes('title')}
                    {@render parentLink(parent)}
                  {/if}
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
                {:else if fieldOf(column)?.type === 'enum'}
                  {#if textOf(doc, column) !== ''}
                    <span class="badge enum">{textOf(doc, column)}</span>
                  {/if}
                {:else}
                  {textOf(doc, column)}
                {/if}
              </td>
            {/each}
          </tr>
        {/each}
      {/if}
    </tbody>
  </table>
</div>

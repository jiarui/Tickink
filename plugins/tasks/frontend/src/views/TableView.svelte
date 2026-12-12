<script lang="ts">
  import type { DocSummary, FieldDef, PageResult, TypeDef } from '../lib/api/types';
  import type { ViewConfig } from '../lib/views/config';
  import { isSortableColumn } from '../lib/views/config';
  import type { ListState } from '../lib/state/listState';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatDate, formatDateTime, formatNumber } from '../lib/format/format';
  import { docHref } from '../lib/router/route';

  let {
    type,
    view,
    page,
    list,
    onSort,
    onOpen,
  }: {
    type: TypeDef | null;
    view: ViewConfig;
    page: PageResult | null;
    list: ListState;
    onSort: (field: string) => void;
    onOpen: (id: string) => void;
  } = $props();

  const messages = $derived(i18n.messages);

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
    if (column === 'id') return doc.id;
    if (column === 'folder') return doc.folder;
    if (column === 'tags') return doc.tags.join(', ');
    if (column === 'created' || column === 'updated') {
      const value = doc.fields[column];
      return typeof value === 'string' ? formatDateTime(value, i18n.lang) : '';
    }
    const field = fieldOf(column);
    const value = doc.fields[column];
    if (value === null || value === undefined || value === '') return '';
    if (typeof value === 'boolean') return value ? '✓' : '—';
    if (typeof value === 'number') return formatNumber(value, i18n.lang);
    if (Array.isArray(value)) return value.join(', ');
    if (field?.type === 'enum') return field.labels?.[value] ?? value;
    if (field?.type === 'date') return formatDate(value, i18n.lang);
    if (field?.type === 'datetime') return formatDateTime(value, i18n.lang);
    return value;
  }

  function open(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpen(id);
  }
</script>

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
          <tr class:has-errors={doc.hasErrors}>
            {#each view.columns as column (column)}
              <td class={column === 'id' ? 'cell-id' : ''}>
                {#if column === 'id'}
                  <a href={docHref(doc.id)} onclick={(event) => open(event, doc.id)}>{doc.id}</a>
                {:else if column === 'title'}
                  <a class="cell-title" href={docHref(doc.id)} onclick={(event) => open(event, doc.id)}>
                    {textOf(doc, column) || messages.doc.noTitle}
                  </a>
                  {#if doc.hasErrors}
                    <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
                  {/if}
                {:else if column === 'tags'}
                  <span class="tags">
                    {#each doc.tags as tag (tag)}<span class="tag">{tag}</span>{/each}
                  </span>
                {:else if column === 'list' || fieldOf(column)?.type === 'enum'}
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

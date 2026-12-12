<script lang="ts">
  import type { Collection, Facets, FieldDef, TypeDef } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import type { ConditionState, ListState } from '../lib/state/listState';
  import { hasFilters } from '../lib/state/listState';

  let {
    type,
    facets,
    collection,
    list,
    hiddenField,
    onQuery,
    onToggleTag,
    onToggleValue,
    onCondition,
    onFolder,
    onClear,
  }: {
    type: TypeDef | null;
    facets: Facets | null;
    collection: Collection;
    list: ListState;
    hiddenField?: string;
    onQuery: (value: string) => void;
    onToggleTag: (tag: string) => void;
    onToggleValue: (field: string, value: string) => void;
    onCondition: (field: string, patch: Partial<Omit<ConditionState, 'field'>>) => void;
    onFolder: (folder: string | undefined) => void;
    onClear: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
  let timer: ReturnType<typeof setTimeout> | null = null;

  function onSearchInput(event: Event): void {
    const value = (event.currentTarget as HTMLInputElement).value;
    if (timer !== null) clearTimeout(timer);
    timer = setTimeout(() => {
      timer = null;
      onQuery(value);
    }, 250);
  }

  $effect(() => () => {
    if (timer !== null) clearTimeout(timer);
  });

  function conditionOf(field: string): ConditionState {
    return list.conditions.find((item) => item.field === field) ?? { field, values: [], unset: false, from: '', to: '' };
  }

  // 看板把 groupBy 这个维度交给列了，筛选条里再出现一行只会让人以为它有用。
  const enumFields = $derived(
    (type?.fields ?? []).filter((field) => field.type === 'enum' && field.name !== hiddenField),
  );
  const dateFields = $derived((type?.fields ?? []).filter((field) => field.type === 'date'));

  function facetValues(field: string): { value: string; count: number }[] {
    return facets?.fields.find((item) => item.field === field)?.values ?? [];
  }

  function facetUnset(field: string): number {
    return facets?.fields.find((item) => item.field === field)?.unset ?? 0;
  }

  function enumLabel(field: FieldDef, value: string): string {
    return field.labels?.[value] ?? value;
  }

  interface FolderRow {
    path: string;
    depth: number;
  }

  function flatten(folders: Collection['folders'], depth = 0, out: FolderRow[] = []): FolderRow[] {
    for (const folder of folders) {
      out.push({ path: folder.path, depth });
      flatten(folder.children, depth + 1, out);
    }
    return out;
  }

  const folders = $derived(flatten(collection.folders));
</script>

<div class="filters">
  <div class="filter-search">
    <input
      type="search"
      value={list.q}
      placeholder={messages.list.search}
      aria-label={messages.list.search}
      oninput={onSearchInput}
    />
  </div>

  {#if enumFields.length > 0 || list.tags.length > 0 || (facets && facets.tags.length > 0)}
    <div class="filter-row" role="group" aria-label={messages.list.tags}>
      <span class="filter-label">{messages.list.tags}</span>
      <div class="chips">
        {#each facets?.tags ?? [] as tag (tag.value)}
          <button
            type="button"
            class="chip"
            class:on={list.tags.includes(tag.value)}
            aria-pressed={list.tags.includes(tag.value)}
            onclick={() => onToggleTag(tag.value)}
          >
            {tag.value}<span class="chip-count">{formatCount(tag.count, i18n.lang)}</span>
          </button>
        {/each}
      </div>
    </div>
  {/if}

  {#each enumFields as field (field.name)}
    <div class="filter-row" role="group" aria-label={field.label}>
      <span class="filter-label">{field.label}</span>
      <div class="chips">
        {#each facetValues(field.name) as item (item.value)}
          <button
            type="button"
            class="chip"
            class:on={conditionOf(field.name).values.includes(item.value)}
            aria-pressed={conditionOf(field.name).values.includes(item.value)}
            onclick={() => onToggleValue(field.name, item.value)}
          >
            {enumLabel(field, item.value)}<span class="chip-count">{formatCount(item.count, i18n.lang)}</span>
          </button>
        {/each}
        <button
          type="button"
          class="chip"
          class:on={conditionOf(field.name).unset}
          aria-pressed={conditionOf(field.name).unset}
          onclick={() => onCondition(field.name, { unset: !conditionOf(field.name).unset })}
        >
          {messages.list.unset}<span class="chip-count">{formatCount(facetUnset(field.name), i18n.lang)}</span>
        </button>
      </div>
    </div>
  {/each}

  {#each dateFields as field (field.name)}
    <div class="filter-row">
      <span class="filter-label">{field.label}</span>
      <div class="date-range">
        <label>
          <span class="visually-hidden">{messages.list.from}</span>
          <input
            type="date"
            value={conditionOf(field.name).from}
            aria-label={messages.list.from + ' ' + field.label}
            onchange={(event) => onCondition(field.name, { from: event.currentTarget.value })}
          />
        </label>
        <span aria-hidden="true">–</span>
        <label>
          <span class="visually-hidden">{messages.list.to}</span>
          <input
            type="date"
            value={conditionOf(field.name).to}
            aria-label={messages.list.to + ' ' + field.label}
            onchange={(event) => onCondition(field.name, { to: event.currentTarget.value })}
          />
        </label>
      </div>
    </div>
  {/each}

  {#if folders.length > 0}
    <div class="filter-row">
      <span class="filter-label">{messages.list.folder}</span>
      <select
        value={list.folder ?? ''}
        aria-label={messages.list.folder}
        onchange={(event) => onFolder(event.currentTarget.value === '' ? undefined : event.currentTarget.value)}
      >
        <option value="">{messages.list.allFolders}</option>
        {#each folders as folder (folder.path)}
          <option value={folder.path}>{'　'.repeat(folder.depth)}{folder.path}</option>
        {/each}
      </select>
    </div>
  {/if}

  {#if hasFilters(list)}
    <div class="filter-row">
      <button type="button" class="button ghost" onclick={onClear}>{messages.list.clear}</button>
    </div>
  {/if}
</div>

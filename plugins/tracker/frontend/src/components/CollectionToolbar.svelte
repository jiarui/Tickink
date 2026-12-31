<script lang="ts">
  import type { Collection, Facets, TypeDef } from '../lib/api/types';
  import type { TitleResolver } from '../lib/format/fieldValue';
  import type { ConditionState, ListState, SemanticCondition } from '../lib/state/listState';
  import type { ViewConfig } from '../lib/views/config';
  import FilterBar from './FilterBar.svelte';
  import ViewTabs from './ViewTabs.svelte';

  let {
    views,
    view,
    type,
    types,
    facets,
    collection,
    list,
    hiddenField,
    hideFolder,
    resolve,
    viewHref,
    onQuery,
    onToggleTag,
    onToggleValue,
    onCondition,
    onFolder,
    onRemove,
    onToggleSemantic,
    onClear,
  }: {
    views: ViewConfig[];
    view: ViewConfig | undefined;
    type: TypeDef | null;
    // 库里全部的类型，给筛选条写按判断的条件用的。
    types?: TypeDef[];
    facets: Facets | null;
    collection: Collection;
    list: ListState;
    hiddenField?: string;
    hideFolder: boolean;
    resolve?: TitleResolver;
    viewHref: (id: string) => string;
    onQuery: (value: string) => void;
    onToggleTag: (tag: string) => void;
    onToggleValue: (field: string, value: string) => void;
    onCondition: (field: string, patch: Partial<Omit<ConditionState, 'field'>>) => void;
    onFolder: (folder: string | undefined) => void;
    onRemove: (key: string) => void;
    onToggleSemantic: (condition: SemanticCondition) => void;
    onClear: () => void;
  } = $props();
</script>

<div class="collection-bar">
  {#if views.length > 1 && view !== undefined}
    <ViewTabs {views} current={view.id} hrefFor={viewHref} />
  {/if}
  <FilterBar
    {type}
    {types}
    {facets}
    {collection}
    {list}
    {hiddenField}
    {hideFolder}
    {resolve}
    {onQuery}
    {onToggleTag}
    {onToggleValue}
    {onCondition}
    {onFolder}
    {onRemove}
    {onToggleSemantic}
    {onClear}
  />
</div>

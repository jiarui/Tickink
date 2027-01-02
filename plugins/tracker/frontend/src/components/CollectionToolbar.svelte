<script lang="ts">
  import type { Collection, Facets, TypeDef } from '../lib/api/types';
  import type { TitleResolver } from '../lib/format/fieldValue';
  import type { ConditionState, ListState, RelativeCondition, SemanticCondition } from '../lib/state/listState';
  import type { ViewConfig } from '../lib/views/config';
  import { i18n } from '../lib/i18n/index.svelte';
  import { viewPrefs, type Density } from '../lib/state/viewPrefs.svelte';
  import FilterBar from './FilterBar.svelte';
  import ViewTabs from './ViewTabs.svelte';
  import PopupMenu from './PopupMenu.svelte';

  let {
    views,
    view,
    scope,
    types,
    facets,
    collection,
    libraryCollections,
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
    onToggleRelative,
    onCollection,
    onClear,
  }: {
    views: ViewConfig[];
    view: ViewConfig | undefined;
    // 范围里还有文档可能命中的类型，筛选行按它们推。
    scope: TypeDef[];
    // 库里全部的类型，给筛选条写按结论的条件用的。
    types?: TypeDef[];
    facets: Facets | null;
    // 有集合时才有文件夹那一行。
    collection?: Collection;
    libraryCollections?: Pick<Collection, 'name' | 'type'>[];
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
    onToggleRelative: (condition: RelativeCondition) => void;
    onCollection?: (name: string) => void;
    onClear: () => void;
  } = $props();

  const messages = $derived(i18n.messages);

  // 行距的三档：存的是这台浏览器的偏好，不进地址栏。只有表格用它，别的视图不给这个菜单。
  const densityItems = $derived([
    { key: 'compact', text: messages.list.densityCompact, current: viewPrefs.density === 'compact' },
    { key: 'normal', text: messages.list.densityNormal, current: viewPrefs.density === 'normal' },
    { key: 'roomy', text: messages.list.densityRoomy, current: viewPrefs.density === 'roomy' },
  ]);

  function pickDensity(key: string): void {
    viewPrefs.setDensity(key as Density);
  }
</script>

<div class="collection-bar">
  {#if views.length > 1 && view !== undefined}
    <ViewTabs {views} current={view.id} hrefFor={viewHref} />
  {/if}
  <FilterBar
    {scope}
    {types}
    {facets}
    {collection}
    {libraryCollections}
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
    {onToggleRelative}
    {onCollection}
    {onClear}
  >
    {#if view?.type === 'table'}
      <PopupMenu
        label={messages.list.density}
        title={messages.list.density}
        text={messages.list.density}
        items={densityItems}
        onPick={pickDensity}
      />
    {/if}
  </FilterBar>
</div>

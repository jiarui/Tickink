<script lang="ts">
  import type { Collection, Facets, FieldValue, TypeDef } from '../lib/api/types';
  import PropertyPanel from './PropertyPanel.svelte';

  let {
    type,
    values,
    tags,
    collection,
    folder,
    collections,
    types,
    facets,
    focusField,
    disabled,
    hideField = null,
    onField,
    onFieldInput,
    onTags,
    onRefCreated,
    onFocused,
  }: {
    type: TypeDef | null;
    values: Record<string, FieldValue>;
    tags: string[];
    collection: string;
    folder: string;
    collections: Collection[];
    types: TypeDef[];
    facets: Facets | null;
    focusField: string | null;
    disabled: boolean;
    // 头部已经就地编辑这个字段时，属性面板不再画它第二遍。
    hideField?: string | null;
    onField: (name: string, value: FieldValue) => void;
    onFieldInput: (name: string, value: FieldValue) => void;
    onTags: (tags: string[]) => void;
    onRefCreated: () => void;
    onFocused: () => void;
  } = $props();
</script>

{#if type !== null}
  <PropertyPanel
    {type}
    {values}
    {tags}
    {collection}
    {folder}
    {collections}
    {types}
    {facets}
    {focusField}
    {disabled}
    {hideField}
    {onField}
    {onFieldInput}
    {onTags}
    {onRefCreated}
    {onFocused}
  />
{/if}

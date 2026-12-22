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
    {onField}
    {onFieldInput}
    {onTags}
    {onRefCreated}
    {onFocused}
  />
{/if}

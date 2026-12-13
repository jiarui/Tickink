<script lang="ts">
  import type { FieldValue, TypeDef } from '../lib/api/types';
  import { fetchDocs } from '../lib/api/queries';
  import { i18n } from '../lib/i18n/index.svelte';
  import FieldControl from './FieldControl.svelte';
  import TokenInput from './TokenInput.svelte';

  let {
    type,
    values,
    tags,
    collection,
    disabled,
    onField,
    onTags,
  }: {
    type: TypeDef;
    values: Record<string, FieldValue>;
    tags: string[];
    collection: string;
    disabled: boolean;
    onField: (name: string, value: FieldValue) => void;
    onTags: (tags: string[]) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  let suggestions = $state<{ value: string; label: string }[]>([]);
  let timer: ReturnType<typeof setTimeout> | null = null;

  function suggest(text: string): void {
    if (timer !== null) clearTimeout(timer);
    const query = text.trim();
    if (query === '') {
      suggestions = [];
      return;
    }
    timer = setTimeout(() => {
      timer = null;
      fetchDocs({ collection, q: query, tags: [], conditions: [], sort: [], page: 1 }, i18n.lang, false)
        .then((result) => {
          suggestions = result.items.slice(0, 8).map((doc) => ({ value: doc.id, label: doc.title || doc.id }));
        })
        .catch(() => {
          suggestions = [];
        });
    }, 120);
  }

  $effect(() => () => {
    if (timer !== null) clearTimeout(timer);
  });
</script>

<aside class="properties">
  <h2 class="properties-title">{messages.doc.properties}</h2>

  {#each type.fields as field (field.name)}
    <div class="property">
      {#if field.managed !== undefined}
        <span class="property-label">
          {field.label}
          {#if field.required}<span class="required" aria-hidden="true">*</span>{/if}
        </span>
      {:else}
        <label class="property-label" for={`field-${field.name}`}>
          {field.label}
          {#if field.required}<span class="required" aria-hidden="true">*</span>{/if}
        </label>
      {/if}
      <FieldControl
        {field}
        value={values[field.name] ?? null}
        {disabled}
        {suggestions}
        onChange={(value) => onField(field.name, value)}
        onSuggest={suggest}
      />
    </div>
  {/each}

  <div class="property">
    <label class="property-label" for="field-tags">{messages.list.tags}</label>
    <TokenInput
      name="tags"
      value={tags}
      {disabled}
      onChange={(next) => onTags(next)}
    />
  </div>
</aside>

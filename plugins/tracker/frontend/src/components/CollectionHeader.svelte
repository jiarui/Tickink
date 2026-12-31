<script lang="ts">
  import type { Collection, TypeDef } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';

  let {
    name,
    collection,
    type,
    total,
    configError,
    onNew,
  }: {
    name: string;
    collection: Collection | null;
    type: TypeDef | null;
    total: number;
    configError: boolean;
    onNew: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
</script>

<header class="page-header">
  <div class="page-title">
    <h1>{type?.label ?? collection?.type ?? name}</h1>
    {#if collection}
      <span class="muted">
        {name}
        {#if total > 0}· {messages.list.total(total)}{/if}
      </span>
    {/if}
  </div>
  <div class="actions">
    <button type="button" class="button primary" disabled={configError || collection === null} onclick={onNew}>
      {messages.list.newDoc}
    </button>
  </div>
</header>

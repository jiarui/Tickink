<script lang="ts">
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';

  let {
    page,
    total,
    pageSize,
    onPage,
  }: { page: number; total: number; pageSize: number; onPage: (page: number) => void } = $props();

  const messages = $derived(i18n.messages);
  const lastPage = $derived(Math.max(1, Math.ceil(total / pageSize)));
</script>

{#if total > pageSize}
  <nav class="pagination" aria-label={messages.list.page(formatCount(page, i18n.lang), formatCount(total, i18n.lang))}>
    <button type="button" class="button ghost" disabled={page <= 1} onclick={() => onPage(page - 1)}>
      {messages.list.previous}
    </button>
    <span class="pagination-info">{messages.list.page(formatCount(page, i18n.lang), formatCount(total, i18n.lang))}</span>
    <button type="button" class="button ghost" disabled={page >= lastPage} onclick={() => onPage(page + 1)}>
      {messages.list.next}
    </button>
  </nav>
{:else}
  <p class="pagination-info">{messages.list.total(formatCount(total, i18n.lang))}</p>
{/if}

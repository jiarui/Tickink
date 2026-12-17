<script lang="ts">
  import type { ViewConfig } from '../lib/views/config';
  import { i18n } from '../lib/i18n/index.svelte';
  import { router } from '../lib/router/router.svelte';

  let {
    views,
    current,
    hrefFor,
  }: {
    views: ViewConfig[];
    current: string;
    hrefFor: (id: string) => string;
  } = $props();

  const messages = $derived(i18n.messages);

  function open(event: MouseEvent, id: string): void {
    event.preventDefault();
    void router.navigate(hrefFor(id));
  }
</script>

{#if views.length > 1}
  <nav class="view-tabs" aria-label={messages.list.views}>
    {#each views as view (view.id)}
      <a
        class="view-tab"
        class:on={view.id === current}
        href={hrefFor(view.id)}
        aria-current={view.id === current ? 'page' : undefined}
        onclick={(event) => open(event, view.id)}
      >
        {view.name}
      </a>
    {/each}
  </nav>
{/if}

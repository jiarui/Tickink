<script lang="ts">
  import type { Snippet } from 'svelte';

  let {
    tone = 'info',
    title = '',
    children,
  }: { tone?: 'info' | 'warning' | 'error' | 'success'; title?: string; children?: Snippet } = $props();
</script>

<div class="banner banner-{tone}" role={tone === 'error' ? 'alert' : 'status'}>
  {#if title}<strong class="banner-title">{title}</strong>{/if}
  <div class="banner-body">{@render children?.()}</div>
</div>

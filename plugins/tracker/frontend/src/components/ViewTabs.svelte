<script lang="ts">
  import { i18n } from '../lib/i18n/index.svelte';
  import { router } from '../lib/router/router.svelte';

  // 页签上要的几样：配置里的视图都有，首页的两个视图（集合卡片、全库的表格）也按这个形状给。
  interface Tab {
    id: string;
    name: string;
    type: string;
  }

  let {
    views,
    current,
    hrefFor,
  }: {
    views: readonly Tab[];
    current: string;
    hrefFor: (id: string) => string;
  } = $props();

  const messages = $derived(i18n.messages);
  // 页签名是用户起的，看不出这一项是表格、看板还是矩阵；用一个不抢眼的小记号标出种类。
  const marks: Record<string, string> = {
    table: '▦',
    kanban: '▥',
    tree: '▤',
    trace: '⇄',
    matrix: '⊞',
    cards: '≣',
  };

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
        <span class="view-tab-kind" aria-hidden="true">{marks[view.type] ?? ''}</span>
        {view.name}
      </a>
    {/each}
  </nav>
{/if}

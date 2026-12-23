<script lang="ts">
  import type { Collection, TraceGroup, TypeDef } from '../lib/api/types';
  import type { Snippet } from 'svelte';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { router } from '../lib/router/router.svelte';
  import { definitionsOf, type TraceNode, typeLabelOf } from '../lib/trace/relations';
  import { groupTitle, headOf, markOf, tableHref, uncoveredHrefOf } from '../lib/trace/head';

  // 追溯的一组的组头：方向标记、关系的名字、篇数、分布和判断，加上“在表格中查看”。文档下的面板和集合上的
  // 追溯视图共用。组头上的操作（“新建”那一类）由用它的地方经 children 放进来；没有就不画。
  let {
    group,
    node,
    types,
    collections,
    children,
  }: {
    group: TraceGroup;
    node: TraceNode;
    types: TypeDef[];
    collections: Pick<Collection, 'name' | 'views'>[];
    children?: Snippet;
  } = $props();

  const messages = $derived(i18n.messages);
  const defs = $derived(definitionsOf(group, types));
  // 这一篇自己的类型：重合的文字要点明它上面比的是哪个字段，defs 里只有关系和列出来那一侧的类型。
  const nodeType = $derived(types.find((item) => item.name === node.type) ?? null);
  const view = $derived(headOf(group, defs, messages.doc.trace, nodeType));
  const href = $derived(tableHref(group, node, types, collections, i18n.lang));
  // 未覆盖的组是空的：普通的那条链接带不出东西，另给一条到这个集合里所有没被指向的。
  const uncoveredHref = $derived(uncoveredHrefOf(group, node, defs, types, collections, i18n.lang));
  // 方向标记是图形：读屏和悬停时说全称。
  const sideText = $derived(
    group.side === 'upstream'
      ? messages.doc.trace.upstream
      : group.side === 'downstream'
        ? messages.doc.trace.downstream
        : messages.doc.trace.related,
  );

  function openTable(event: MouseEvent, target: string): void {
    event.preventDefault();
    void router.navigate(target);
  }
</script>

<div class="trace-group">
  {#if group.side !== 'downstream'}
    <span class="trace-mark" role="img" aria-label={sideText} title={sideText}>{markOf(group.side)}</span>
  {:else}
    <span class="trace-mark" aria-hidden="true"></span>
  {/if}
  <span class="trace-group-name">{groupTitle(group, defs, messages.doc.trace)}</span>
  <span class="badge">{formatCount(group.total, i18n.lang)}</span>
  {#each view.values as entry (entry.value)}
    {#if entry.hits > 0}
      <span class="badge enum">{entry.label} {formatCount(entry.hits, i18n.lang)}</span>
    {/if}
  {/each}
  <!-- 未覆盖的组是空的，没有进展可画：说明它没有被谁落实。 -->
  {#if view.uncovered}
    <span class="badge warn">{messages.doc.trace.uncovered(typeLabelOf(defs, group, ' / '))}</span>
    {#if uncoveredHref !== undefined}
      <a href={uncoveredHref} onclick={(event) => openTable(event, uncoveredHref)}>{messages.doc.trace.uncoveredList}</a>
    {/if}
  {:else if view.progress !== ''}
    <span class="badge trace-progress">{view.progress}</span>
  {/if}
  {#if view.blocked > 0}
    <span class="badge danger">{messages.doc.trace.blocked(defs.field?.label ?? '', view.blocked)}</span>
  {/if}
  <!-- 指向这一篇的里面还有没做完的：只提醒，不是这一篇自己的问题，所以不上危险色。 -->
  {#if view.pending > 0}
    <span class="badge warn">{messages.doc.trace.pending(view.pending)}</span>
  {/if}
  <!-- 评审人也是作者这一类：引擎只认得字面一样，提醒人来看，同样不上危险色。 -->
  {#if view.overlap !== ''}
    <span class="badge warn trace-overlap">{view.overlap}</span>
  {/if}
  <!-- 依赖成环：这一篇在环上，列出环上的文档。和行上的“循环”不是一回事。 -->
  {#if view.cycle !== ''}
    <span class="badge danger trace-dep-cycle">{view.cycle}</span>
  {/if}
  <span class="trace-space"></span>
  <!-- “在表格中查看”是切到那个集合的入口，只要那个集合有表格视图就给；超过一页时前面写明还有多少篇。 -->
  {#if group.total > 0 && href !== undefined}
    <a href={href} onclick={(event) => openTable(event, href)}>
      {#if group.total > group.items.length}
        {messages.board.more(formatCount(group.total - group.items.length, i18n.lang))} · {messages.board.showInTable}
      {:else}
        {messages.board.showInTable}
      {/if}
    </a>
  {/if}
  {@render children?.()}
</div>

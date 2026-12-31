<script lang="ts">
  import type { Collection, TraceGroup, TypeDef } from '../lib/api/types';
  import type { Snippet } from 'svelte';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { router } from '../lib/router/router.svelte';
  import type { Semantics } from '../lib/semantics/evaluate';
  import { definitionsOf, type TraceNode, typeLabelOf } from '../lib/trace/relations';
  import {
    blockedHrefOf,
    cycleHrefOf,
    groupTitle,
    headOf,
    markOf,
    overlapHrefOf,
    pendingHrefOf,
    tableHref,
    unsourcedHrefOf,
    uncoveredHrefOf,
    unreachedHrefOf,
  } from '../lib/trace/head';

  // 追溯的一组的组头：方向标记、关系的名字、篇数、分布和判断，加上“在表格中查看”。文档下的面板和集合上的
  // 追溯视图共用。组是引擎给的结构，判断由 lib/semantics 给（本轮的结论，按整条关系算，不看第一页）；
  // 结论还没到时只有篇数。组头上的操作（“新建”那一类）由用它的地方经 children 放进来；没有就不画。
  let {
    group,
    node,
    types,
    collections,
    semantics,
    children,
  }: {
    group: TraceGroup;
    node: TraceNode;
    types: TypeDef[];
    // 重合的徽章落在持有方的集合里：对面指过来的那一组要知道哪个集合是哪个类型的，所以集合带着类型。
    collections: (Pick<Collection, 'name' | 'views'> & { type?: string })[];
    semantics: Semantics | null;
    children?: Snippet;
  } = $props();

  const messages = $derived(i18n.messages);
  const defs = $derived(definitionsOf(group, types));
  // 这一组在本轮的结论：分布、进展和各项判断。
  const concluded = $derived(semantics?.groupOf(node.id, group));
  // 这一篇自己的类型和它带着的状态：重合的文字要点明它上面比的是哪个字段，defs 里只有关系和列出来那一侧的
  // 类型；作废的判断看状态，作废的一篇不再给它下判断。
  const nodeType = $derived(types.find((item) => item.name === node.type) ?? null);
  const view = $derived(headOf(group, concluded, defs, messages.doc.trace, nodeType, node.lifecycle ?? ''));
  const href = $derived(tableHref(group, node, types, collections, i18n.lang));
  // 未覆盖的组是空的：普通的那条链接带不出东西，另给一条到这个集合里所有没被指向的。无来源的组一样。
  const uncoveredHref = $derived(uncoveredHrefOf(concluded, node, defs, types, collections, i18n.lang));
  const unsourcedHref = $derived(unsourcedHrefOf(concluded, node, defs, types, collections, i18n.lang));
  // 没到的准则那一组也一样：另给一条到这个集合里所有没到的。
  const unreachedHref = $derived(unreachedHrefOf(concluded, node, defs, types, collections, i18n.lang));
  // 阻塞、还没做完、成环、重合四种徽章也和未覆盖、无来源一样，各带一条到全量清单的链接。
  const blockedHref = $derived(blockedHrefOf(concluded, node, defs, types, collections, i18n.lang));
  const pendingHref = $derived(pendingHrefOf(concluded, node, defs, types, collections, i18n.lang));
  const cycleHref = $derived(cycleHrefOf(concluded, node, defs, types, collections, i18n.lang));
  const overlapHref = $derived(overlapHrefOf(concluded, node, group, defs, types, collections, i18n.lang));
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
  <!-- 作废的照实列在组里：提醒一声，进展的分母里没有它们。 -->
  {#if view.dropped > 0}
    <span class="badge enum trace-dropped">{messages.doc.trace.dropped(view.dropped)}</span>
  {/if}
  <!-- 按条件取的组：有结论的里满足了几篇，判不了的另给一个数。只提醒，不上危险色。 -->
  {#if view.satisfied !== ''}
    <span class="badge trace-progress trace-satisfied">{view.satisfied}</span>
  {/if}
  {#if view.unjudged > 0}
    <span class="badge trace-unjudged">{messages.doc.trace.unjudged(view.unjudged)}</span>
  {/if}
  {#if view.unconcluded}
    <span class="badge trace-unjudged">{messages.doc.trace.noVerdict}</span>
  {/if}
  <!-- 列的是指着这一篇的准则时：到了，或者没到和原因。按此刻的库判，不写进文件；没到的徽章旁边给一条到清单的链接。 -->
  {#if view.arrival !== ''}
    <span class="badge {view.arrivalReached ? 'enum ' : 'warn '}trace-arrival">{view.arrival}</span>
    {#if !view.arrivalReached && unreachedHref !== undefined}
      <a href={unreachedHref} onclick={(event) => openTable(event, unreachedHref)}>{messages.doc.trace.showAll}</a>
    {/if}
  {/if}
  <!-- 未覆盖的组是空的，没有进展可画：说明它没有被谁落实。 -->
  {#if view.uncovered}
    <span class="badge warn">{messages.doc.trace.uncovered(typeLabelOf(defs, group, ' / '))}</span>
    {#if uncoveredHref !== undefined}
      <a href={uncoveredHref} onclick={(event) => openTable(event, uncoveredHref)}>{messages.doc.trace.showAll}</a>
    {/if}
  {:else}
    <!-- 进展：列的文档的类型里每个写了 done 的枚举字段各一句。 -->
    {#each view.progress as line (line)}
      <span class="badge trace-progress">{line}</span>
    {/each}
  {/if}
  <!-- 无来源的组也是空的：这一篇没有写它的来处，徽章旁边同样给一条到“字段未设置”的清单的链接。 -->
  {#if view.unsourced}
    <span class="badge warn">{messages.doc.trace.unsourced}</span>
    {#if unsourcedHref !== undefined}
      <a href={unsourcedHref} onclick={(event) => openTable(event, unsourcedHref)}>{messages.doc.trace.showAll}</a>
    {/if}
  {/if}
  {#if view.blocked > 0}
    <span class="badge danger">{messages.doc.trace.blocked(defs.field?.label ?? '', view.blocked)}</span>
    {#if blockedHref !== undefined}
      <a href={blockedHref} onclick={(event) => openTable(event, blockedHref)}>{messages.doc.trace.showAll}</a>
    {/if}
  {/if}
  <!-- 指向这一篇的里面还有没做完的：只提醒，不是这一篇自己的问题，所以不上危险色。 -->
  {#if view.pending > 0}
    <span class="badge warn">{messages.doc.trace.pending(view.pending)}</span>
    {#if pendingHref !== undefined}
      <a href={pendingHref} onclick={(event) => openTable(event, pendingHref)}>{messages.doc.trace.showAll}</a>
    {/if}
  {/if}
  <!-- 评审人也是作者这一类：只认得字面一样，提醒人来看，同样不上危险色。 -->
  {#if view.overlap !== ''}
    <span class="badge warn trace-overlap">{view.overlap}</span>
    {#if overlapHref !== undefined}
      <a href={overlapHref} onclick={(event) => openTable(event, overlapHref)}>{messages.doc.trace.showAll}</a>
    {/if}
  {/if}
  <!-- 依赖成环：这一篇在环上，列出环上的文档。和行上的“循环”不是一回事。 -->
  {#if view.cycle !== ''}
    <span class="badge danger trace-dep-cycle">{view.cycle}</span>
    {#if cycleHref !== undefined}
      <a href={cycleHref} onclick={(event) => openTable(event, cycleHref)}>{messages.doc.trace.showAll}</a>
    {/if}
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

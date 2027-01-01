<script lang="ts">
  import type { Collection, Doc, FieldDef, FieldValue, TraceGroup, TraceRow, TraceSide, TypeDef } from '../lib/api/types';
  import { createDoc, fetchDoc, fetchTrace } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { refresh } from '../lib/state/refresh.svelte';
  import { docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { refOptions } from '../lib/refs/options.svelte';
  import { buildContextInitial, type ContextSource } from '../lib/refs/context';
  import type { QuickTarget } from '../lib/refs/quickCreate';
  import type { CreateTarget } from '../lib/state/draft';
  import { createTracePanel } from '../lib/trace/panel.svelte';
  import { isUnsourced, lifecycleFieldOf, lifecycleOfFields } from '../lib/trace/judgments';
  import { linkMissingReasonText, tableHref } from '../lib/trace/head';
  import {
    definitionsOf,
    draftTargetOf,
    quickTargetOf,
    typeLabelOf,
    type TraceNode,
  } from '../lib/trace/relations';
  import { sideCounts, traceRows } from '../lib/trace/rows';
  import { semanticStore } from '../lib/semantics/store.svelte';
  import type { RowBadges } from '../lib/semantics/evaluate';
  import CreateDialog from './CreateDialog.svelte';
  import JudgmentBadges from './JudgmentBadges.svelte';
  import TraceGroupHead from './TraceGroupHead.svelte';

  let {
    doc,
    fields,
    types,
    collections,
    version,
    canCreate,
    onOpenDoc,
    onDraft,
    onField,
    onRefCreated,
  }: {
    doc: Doc;
    // 界面上当前的字段值，含还没存完的改动。从这一篇的组里“新建”时，草稿带的上下文引用按它算。
    fields: Record<string, FieldValue>;
    types: TypeDef[];
    collections: Collection[];
    // 这次打开期间保存成功过就变：追溯跟的是存下去的样子，这一篇和指着它的都要重取。
    version: number;
    canCreate: boolean;
    onOpenDoc: (id: string, anchor: string) => void;
    // 下游和相关的“新建”：换成一篇引用那个节点的草稿，保存才建。上下文引用取那个节点自己的。
    onDraft?: (target: CreateTarget) => void;
    // 上游的“新建…”建好之后，把新编号写回这个字段并立即保存。只有正在打开的这一篇给这一项。
    onField?: (name: string, value: FieldValue) => void;
    // 就地新建了一篇被引用的文档：后面的列表和候选值要马上重取。
    onRefCreated?: () => void;
  } = $props();

  const panel = createTracePanel(fetchTrace);

  const messages = $derived(i18n.messages);
  // 本轮的语义结论：组头的判断和行上的徽章都从这里来。保存之后换一轮，结论对象换了，这里跟着重算。
  const semantics = $derived(semanticStore.semantics);
  // 正在打开的这一篇。追溯由引擎按快照算，只用它的编号、类型和位置；状态从手里的字段算，作废的判断看它。
  const rootId = $derived(doc.id);
  // 生命周期字段手里的值单独算：手里的字段每敲一个字都是新对象，根节点要是直接读它，每敲一个字就换一个根节点，
  // 整棵树的行跟着重算。值是个字符串，没变下游就不动。
  const lifecycle = $derived(lifecycleOfFields(types.find((item) => item.name === doc.type) ?? null, fields));
  const root: TraceNode = $derived({
    id: rootId,
    type: doc.type,
    collection: doc.collection,
    folder: doc.folder,
    childFolder: doc.childFolder,
    lifecycle,
  });
  // 换了一篇文档、保存过、点了“重新读取”（等锚点落定）：这些都要重取，而且之前取过的都算旧了。显示名在这里
  // 按类型排，切换语言不用重取。
  const baseStamp = $derived(JSON.stringify([rootId, doc.type, doc.collection, doc.folder, version, refresh.settled]));
  // 展开和收起也要让下面的节点取数，但不动已经取到的。
  const openIds = $derived(panel.openIds);

  // 追溯的页签：默认“全部”，三面连着画；点了某一面的页签只画那一面的行。根节点一打开就取，
  // 三面的角标是从这一份数据数出来的。
  let side = $state<TraceSide | 'all'>('all');

  let lastBase = '';
  let seenRoot = '';

  // 根节点一打开就取；展开出来的节点点了才取，收起再展开用缓存，保存过才重取。效应只依赖上面几个字符串：
  // 依赖整个文档对象的话，改一个标题也会重跑。重跑不作废在途的请求（同一个节点不重复发），
  // 请求只在换了一篇文档、换了一轮、面板关掉时作废。强制重扫是锚点的事，这里不带 refresh=1。
  $effect(() => {
    const base = baseStamp;
    void openIds;
    const rootChanged = rootId !== seenRoot;
    const reload = rootChanged || base !== lastBase;
    lastBase = base;
    seenRoot = rootId;

    panel.sync(rootId, false, reload);
  });

  // 面板关掉时在途的请求都不要了。这个效应不读任何状态，只在销毁时收拾一次。
  $effect(() => () => panel.close());

  const rows = $derived.by(() => {
    const all = traceRows({ root, nodes: panel.nodes, isOpen: panel.isOpen });
    // “全部”把三面连着画，面标题行夹在中间当分隔。点了某一面的页签：面标题行去掉，行跟着最近挂着的组走
    //（行上带着 side）。根节点自己的 loading 和 error 没有 side，哪一面开着都画。
    if (side === 'all') return all;
    return all.filter((row) => row.kind !== 'side' && (row.side === null || row.side === side));
  });
  // 页签的角标：根节点每一面直接列出几行。还没取回来、或者取失败时不画。
  const counts = $derived.by(() => {
    const data = panel.nodes[doc.id];
    return data === undefined || data.error !== null ? null : sideCounts(data.groups);
  });
  const tabs = $derived([
    {
      id: 'all' as const,
      label: messages.doc.trace.all,
      count: counts === null ? null : counts.upstream + counts.downstream + counts.related,
    },
    { id: 'upstream' as const, label: messages.doc.trace.upstream, count: counts?.upstream ?? null },
    { id: 'downstream' as const, label: messages.doc.trace.downstream, count: counts?.downstream ?? null },
    { id: 'related' as const, label: messages.doc.trace.related, count: counts?.related ?? null },
  ]);
  // 行上的徽章（状态、作废、判断、到了没到）一批算完，按编号取。
  const badges = $derived(
    new Map((semantics?.rowBadges(rows.flatMap((row) => (row.kind === 'doc' ? [row.node.id] : []))) ?? []).map((item) => [item.id, item])),
  );
  const badgeOf = (id: string): RowBadges | undefined => badges.get(id);

  // “全部”里夹在三面中间的面标题行。
  function sideText(which: TraceSide): string {
    const trace = messages.doc.trace;
    return which === 'upstream' ? trace.upstream : which === 'downstream' ? trace.downstream : trace.related;
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }

  function openDocLink(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpenDoc(id, '');
  }

  // “新建”没做成时的问题，画在面板底下。
  let actionError = $state<unknown>(null);

  // 下游和相关的“新建”：草稿带着指向那个节点的引用，再加上那个节点自己的上下文引用。从展开出来的一篇新建时，
  // 带的是那一篇的项目和目标版本，不是正在打开的这一篇的。正在打开的那一篇用界面上的值；展开出来的行不带字段，
  // 点的时候才取那一篇。
  async function draftFrom(group: TraceGroup, node: TraceNode): Promise<void> {
    const target = draftTargetOf(group, definitionsOf(group, types), node, collections);
    if (target === null) return;
    const context = async (): Promise<ContextSource> => {
      if (node.id === doc.id) return { type: types.find((item) => item.name === node.type) ?? null, fields };
      const source = await fetchDoc(node.id, i18n.lang, false);
      return { type: types.find((item) => item.name === source.type) ?? null, fields: source.fields };
    };
    actionError = null;
    try {
      onDraft?.({ ...target, initial: buildContextInitial(await context(), target.type, target.initial) });
    } catch (problem) {
      actionError = problem;
    }
  }

  function isDraftable(group: TraceGroup, node: TraceNode): boolean {
    return (
      canCreate && onDraft !== undefined && draftTargetOf(group, definitionsOf(group, types), node, collections) !== null
    );
  }

  // 上游的“新建…”：引用字段下拉框底部那条路。只给正在打开的这一篇：建好要把新编号写回它的字段并保存。
  function quickTargetFor(group: TraceGroup, node: TraceNode): { field: FieldDef; target: QuickTarget } | null {
    const defs = definitionsOf(group, types);
    const field = defs.field;
    if (!canCreate || onField === undefined || field === null || node.id !== doc.id) return null;
    const target = quickTargetOf(group, defs, node, types, collections, i18n.lang);
    return target === null ? null : { field, target };
  }

  // 引用字段的“新建…”：记着是哪个字段、要建到哪个类型去。
  let quick = $state<{ field: FieldDef; target: QuickTarget } | null>(null);

  // 新建的表单交回来的就是它问的那些字段（lib/refs/quickCreate.ts 的 QuickTarget.fields）。
  async function createQuick(values: Record<string, FieldValue>): Promise<void> {
    if (quick === null) throw new Error('no referenced document is being created');
    const { field, target } = quick;
    // 表单没问、但还缺值的必填字段带上占位值；引擎不接受缺必填字段的文档。
    const created = await createDoc(target.collection, target.folder, { ...target.placeholders, ...values }, i18n.lang);
    // 字段当场设成新编号并保存；候选值重取，语义结论换一轮。
    refOptions.invalidate(target.type.name);
    void semanticStore.saved();
    quick = null;
    onField?.(field.name, created.id);
    onRefCreated?.();
  }

  // 行上的状态：取值本身由徽章给，显示名按这一行自己的类型和它的生命周期字段排，不拿组的类型顶替。
  function lifecycleText(node: TraceRow): string {
    const lifecycle = badgeOf(node.id)?.lifecycle ?? '';
    if (lifecycle === '') return '';
    const field = lifecycleFieldOf(types.find((item) => item.name === node.type));
    return field?.labels?.[lifecycle] ?? lifecycle;
  }
</script>

<section class="trace" aria-label={messages.doc.trace.title}>
  <!-- 追溯的页签：全部加三面，角标是这一面直接列出几行。 -->
  <div class="trace-tabs" role="tablist" aria-label={messages.doc.trace.title}>
    {#each tabs as item (item.id)}
      <button
        type="button"
        role="tab"
        id={`trace-tab-${item.id}`}
        class="trace-tab"
        class:on={side === item.id}
        aria-selected={side === item.id}
        aria-controls="trace-panel"
        onclick={() => (side = item.id)}
      >
        {item.label}
        {#if item.count !== null && item.count > 0}
          <span class="trace-tab-count">{formatCount(item.count, i18n.lang)}</span>
        {/if}
      </button>
    {/each}
  </div>

  <div id="trace-panel" role="tabpanel" aria-labelledby={`trace-tab-${side}`}>
    {#if rows.length === 0}
      <p class="trace-note">{messages.doc.trace.empty}</p>
    {:else}
      <ul class="trace-rows" role="tree" aria-label={messages.doc.trace.title}>
        {#each rows as row (row.key)}
          <li class="trace-row" role="none" style="--depth: {row.depth}">
            {#if row.kind === 'side'}
              <div class="trace-side">{sideText(row.side)}</div>
            {:else if row.kind === 'group'}
                {@const defs = definitionsOf(row.group, types)}
                {@const quickTarget = quickTargetFor(row.group, row.node)}
                {@const draftable = isDraftable(row.group, row.node)}
                <TraceGroupHead group={row.group} node={row.node} {types} {collections} {semantics}>
                  {#if quickTarget !== null}
                    <button
                      type="button"
                      class="button ghost small"
                      onclick={() => (quick = { field: quickTarget.field, target: quickTarget.target })}
                    >
                      + {messages.create.refOption(quickTarget.target.type.label)}
                    </button>
                  {:else if draftable}
                    <button type="button" class="button ghost small" onclick={() => void draftFrom(row.group, row.node)}>
                      + {row.group.kind === 'children'
                        ? messages.doc.trace.createChild
                        : messages.doc.trace.create(defs.target?.label ?? '')}
                    </button>
                  {/if}
                </TraceGroupHead>
              {:else if row.kind === 'doc'}
                {@const state = lifecycleText(row.node)}
                {@const title = row.node.title || messages.doc.noTitle}
                {@const badges = badgeOf(row.node.id)}
                <div
                  class="trace-doc"
                  class:has-errors={row.node.hasErrors}
                  role={row.expandable ? 'treeitem' : 'none'}
                  aria-level={row.depth + 1}
                  aria-expanded={row.expandable ? row.expanded : undefined}
                >
                  <span class="trace-toggle">
                    {#if row.expandable}
                      <button
                        type="button"
                        class="tree-toggle-button"
                        aria-label={row.expanded ? messages.tree.collapse(title) : messages.tree.expand(title)}
                        onclick={() => panel.toggle(row.node.id)}
                      >
                        {row.expanded ? '▾' : '▸'}
                      </button>
                    {/if}
                  </span>
                  <a class="trace-doc-title" href={docHref(row.node.id)} onclick={(event) => openDocLink(event, row.node.id)}>
                    {title}
                  </a>
                  <span class="trace-doc-id">{row.node.id}</span>
                  {#if state !== ''}<span class="badge enum">{state}</span>{/if}
                  <!-- 这一篇自己的判断求值（满足、不满足、未判）和它的到了没到（到了、没到）。都是这一行的性质，不管展开它的那一篇作废没作废。 -->
                  <JudgmentBadges judgment={badges?.judgment} reached={badges?.reached} />
                  {#if row.cycle}
                    <!-- 展开路径上已经有这一篇：只列出来，不再展开，免得绕回来。 -->
                    <span class="badge trace-cycle">{messages.doc.trace.loopBack}</span>
                  {/if}
                  {#if row.node.hasErrors}
                    <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
                  {/if}
                </div>
              {:else if row.kind === 'missing'}
                <div class="trace-doc trace-missing">
                  <span class="trace-toggle" aria-hidden="true"></span>
                  {#if row.group.kind === 'links'}
                    <!-- 正文断链是原始链接地址，不是文档编号：只做文本展示，不能点去打开文档。 -->
                    <span class="trace-doc-id trace-link-ref">{row.id}</span>
                    <span class="trace-missing-text trace-link-reason">
                      {linkMissingReasonText(row.group, row.id, messages.doc.trace)}
                    </span>
                  {:else}
                    <span class="trace-doc-id">{row.id}</span>
                    <span class="trace-missing-text">{messages.doc.trace.missing}</span>
                  {/if}
                </div>
              {:else if row.kind === 'more'}
                {@const href = tableHref(row.group, row.node, types, collections, i18n.lang)}
                <p class="trace-note">
                  {messages.board.more(formatCount(row.more, i18n.lang))}
                  {#if href !== undefined}
                    · <a href={href} onclick={(event) => openTable(event, href)}>{messages.board.showInTable}</a>
                  {/if}
                </p>
              {:else if row.kind === 'note'}
                {@const group = row.group}
                {@const defs = group === null ? null : definitionsOf(group, types)}
                {@const target = defs !== null && group !== null ? typeLabelOf(defs, group, ' / ') : ''}
                {#if row.note === 'unset' && group !== null && isUnsourced(semantics?.groupOf(row.node.id, group))}
                  <!-- 无来源已经在组头上提醒了，不再画一遍“未设置”。 -->
                {:else}
                  <p class="trace-note">
                    {row.note === 'unset'
                      ? messages.list.unset
                      : row.note === 'loading'
                        ? messages.list.loading
                        : row.note === 'noneChildren'
                          ? messages.doc.trace.noneChildren
                          : messages.doc.trace.none(target)}
                  </p>
                {/if}
              {:else if row.kind === 'error'}
                <p class="trace-note trace-error">
                  {errorText(row.error, i18n.lang)}
                  <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.app.retry}</button>
                </p>
              {/if}
          </li>
        {/each}
      </ul>
    {/if}
    {#if actionError !== null}
      <p class="trace-note trace-error">{errorText(actionError, i18n.lang)}</p>
    {/if}
  </div>
</section>

{#if quick !== null}
  <CreateDialog
    fields={quick.target.fields}
    initial={quick.target.placeholders}
    title={messages.create.title(quick.target.type.label)}
    onClose={() => (quick = null)}
    onCreate={createQuick}
  />
{/if}

<style>
  /* 原始链接地址可能很长：允许它收缩换行，后面的原因文字保持完整。 */
  .trace-link-ref {
    flex: 0 1 auto;
    min-width: 0;
    overflow-wrap: anywhere;
  }

  .trace-link-reason {
    flex: none;
  }
</style>

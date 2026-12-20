<script lang="ts">
  import type { Collection, Doc, FieldDef, FieldValue, TraceGroup, TraceRow, TraceSide, TypeDef } from '../lib/api/types';
  import { createDoc, fetchDoc, fetchTrace } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { refresh } from '../lib/state/refresh.svelte';
  import { buildSearch } from '../lib/state/listState';
  import { collectionHref, docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { implementedViews, parseViews, tableViewOf } from '../lib/views/config';
  import { refOptions } from '../lib/refs/options.svelte';
  import { buildContextInitial, type ContextSource } from '../lib/refs/context';
  import type { QuickTarget } from '../lib/refs/quickCreate';
  import type { CreateTarget } from '../lib/state/draft';
  import { createTracePanel } from '../lib/trace/panel.svelte';
  import { blockedOf, countOf, cycleOf, distributionOf, isUncovered, progressOf } from '../lib/trace/judgments';
  import {
    definitionsOf,
    draftTargetOf,
    groupListState,
    quickTargetOf,
    tableCollectionsOf,
    tableSideOf,
    type GroupDefs,
    type TraceNode,
  } from '../lib/trace/relations';
  import { traceRows } from '../lib/trace/rows';
  import CreateDialog from './CreateDialog.svelte';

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
  // 正在打开的这一篇。追溯由引擎按快照算，只用它的编号、类型和位置。
  const rootId = $derived(doc.id);
  const root: TraceNode = $derived({ id: doc.id, type: doc.type, collection: doc.collection, folder: doc.folder });
  // 换了一篇文档、保存过、点了“重新读取”：这些都要重取，而且之前取过的都算旧了。显示名在这里按类型排，
  // 切换语言不用重取。
  const baseStamp = $derived(JSON.stringify([rootId, doc.type, doc.collection, doc.folder, version, refresh.token]));
  // 展开和收起也要让下面的节点取数，但不动已经取到的。
  const openIds = $derived(panel.openIds);

  let lastBase = '';
  let seenRoot = '';
  let lastToken = 0;

  // 根节点一打开就取；展开出来的节点点了才取，收起再展开用缓存，保存过才重取。效应只依赖上面几个字符串：
  // 依赖整个文档对象的话，改一个标题也会重跑。重跑不作废在途的请求（同一个节点不重复发），
  // 请求只在换了一篇文档、换了一轮、面板关掉时作废。
  $effect(() => {
    const base = baseStamp;
    void openIds;
    // 强制重扫只在令牌变的那一次：之后保存、切换文档带来的重跑照常走引擎的节流。
    const force = refresh.token !== lastToken;
    lastToken = refresh.token;
    const rootChanged = rootId !== seenRoot;
    const reload = rootChanged || base !== lastBase;
    lastBase = base;
    seenRoot = rootId;

    panel.sync(rootId, force, reload);
  });

  // 面板关掉时在途的请求都不要了。这个效应不读任何状态，只在销毁时收拾一次。
  $effect(() => () => panel.close());

  const rows = $derived(traceRows({ root, nodes: panel.nodes, isOpen: panel.isOpen }));

  function sideText(side: TraceSide): string {
    const trace = messages.doc.trace;
    return side === 'upstream' ? trace.upstream : side === 'downstream' ? trace.downstream : trace.related;
  }

  // 组的名字：列的文档的类型 · 关系所在的字段。文件夹里的上级和子项没有字段。
  function groupTitle(group: TraceGroup, defs: GroupDefs): string {
    const trace = messages.doc.trace;
    if (group.kind === 'children') return trace.children;
    if (group.kind === 'parent') return trace.parent;
    return trace.group(defs.target?.label ?? group.targetType, defs.field?.label ?? group.field);
  }

  // “在表格中查看”：落到这一组的集合里第一个有表格视图的，带上这一组的条件。两头都读的相关两头都有文档时
  // 带不出条件，不给。
  function tableHref(group: TraceGroup, node: TraceNode): string | undefined {
    const side = tableSideOf(group);
    if (side === null) return undefined;
    const target = definitionsOf(group, types).target;
    for (const name of tableCollectionsOf(group, side)) {
      const views = collections.find((item) => item.name === name)?.views;
      const tableId = tableViewOf(parseViews(views, target, implementedViews, i18n.lang).views)?.id;
      if (tableId === undefined) continue;
      const state = groupListState(group, node, types, name, side);
      if (state === null) return undefined;
      return collectionHref(buildSearch({ ...state, view: tableId }));
    }
    return undefined;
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
    const target = quickTargetOf(group, defs, node, types, collections);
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
    // 字段当场设成新编号并保存；候选值重取。
    refOptions.invalidate(target.type.name);
    quick = null;
    onField?.(field.name, created.id);
    onRefCreated?.();
  }

  // 组头的分布、进展和判断。
  function viewOf(group: TraceGroup, defs: GroupDefs): {
    values: { value: string; label: string; hits: number }[];
    progress: string;
    uncovered: boolean;
    blocked: number;
    cycle: string;
  } {
    const dist = distributionOf(defs.target);
    const progress = progressOf(defs.target, group);
    const pending = blockedOf(group, defs.field, defs.target);
    const cycle = cycleOf(group, defs.field);
    return {
      values: (dist?.values ?? []).map((value) => ({
        value,
        label: dist?.labels?.[value] ?? value,
        hits: countOf(group.distribution, value),
      })),
      // 空的组没有进展可说（0/0 只是噪音）。
      progress:
        progress === undefined || group.total === 0 ? '' : messages.doc.trace.progress(progress.done, progress.total),
      uncovered: isUncovered(group, defs.field),
      blocked: pending ?? 0,
      cycle: cycle === undefined ? '' : messages.doc.trace.depCycle(cycle.members),
    };
  }

  // 行上的状态：列的文档的类型里第一个枚举字段的值。行里带的是取值本身，显示名在这里按类型排。
  function stateOf(node: TraceRow, defs: GroupDefs): string {
    const dist = distributionOf(defs.target);
    if (dist === undefined || node.state === '') return '';
    return dist.labels?.[node.state] ?? node.state;
  }
</script>

{#if rows.length > 0}
  <section class="trace" aria-label={messages.doc.trace.title}>
    <h2 class="trace-title">{messages.doc.trace.title}</h2>
    <ul class="trace-rows" role="tree" aria-label={messages.doc.trace.title}>
      {#each rows as row (row.key)}
        <li class="trace-row" role="none" style="--depth: {row.depth}">
          {#if row.kind === 'side'}
            <div class="trace-side">{sideText(row.side)}</div>
          {:else if row.kind === 'group'}
            {@const defs = definitionsOf(row.group, types)}
            {@const view = viewOf(row.group, defs)}
            {@const href = tableHref(row.group, row.node)}
            {@const quickTarget = quickTargetFor(row.group, row.node)}
            {@const draftable = isDraftable(row.group, row.node)}
            <div class="trace-group">
              <span class="trace-group-name">{groupTitle(row.group, defs)}</span>
              <span class="badge">{formatCount(row.group.total, i18n.lang)}</span>
              {#each view.values as entry (entry.value)}
                {#if entry.hits > 0}
                  <span class="badge enum">{entry.label} {formatCount(entry.hits, i18n.lang)}</span>
                {/if}
              {/each}
              <!-- 未覆盖的组是空的，没有进展可画：说明它没有被谁落实。 -->
              {#if view.uncovered}
                <span class="badge warn">
                  {messages.doc.trace.uncovered(defs.target?.label ?? row.group.targetType)}
                </span>
              {:else if view.progress !== ''}
                <span class="badge trace-progress">{view.progress}</span>
              {/if}
              {#if view.blocked > 0}
                <span class="badge danger">
                  {messages.doc.trace.blocked(defs.field?.label ?? '', view.blocked)}
                </span>
              {/if}
              <!-- 依赖成环：这一篇在环上，列出环上的文档。和行上的“循环”不是一回事。 -->
              {#if view.cycle !== ''}
                <span class="badge danger trace-dep-cycle">{view.cycle}</span>
              {/if}
              <span class="trace-space"></span>
              <!-- “在表格中查看”是切到那个集合的入口，只要那个集合有表格视图就给；超过一页时前面写明还有多少篇。 -->
              {#if row.group.total > 0 && href !== undefined}
                <a href={href} onclick={(event) => openTable(event, href)}>
                  {row.group.total > row.group.items.length
                    ? `${messages.board.more(formatCount(row.group.total - row.group.items.length, i18n.lang))} · ${messages.board.showInTable}`
                    : messages.board.showInTable}
                </a>
              {/if}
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
            </div>
          {:else if row.kind === 'doc'}
            {@const state = stateOf(row.node, definitionsOf(row.group, types))}
            {@const title = row.node.title || messages.doc.noTitle}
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
              {#if row.cycle}
                <!-- 展开路径上已经有这一篇：只列出来，不再展开，免得绕回来。 -->
                <span class="badge trace-cycle">{messages.doc.trace.cycle}</span>
              {/if}
              {#if row.node.hasErrors}
                <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
              {/if}
            </div>
          {:else if row.kind === 'missing'}
            <div class="trace-doc trace-missing">
              <span class="trace-toggle" aria-hidden="true"></span>
              <span class="trace-doc-id">{row.id}</span>
              <span class="trace-missing-text">{messages.doc.trace.missing}</span>
            </div>
          {:else if row.kind === 'more'}
            {@const href = tableHref(row.group, row.node)}
            <p class="trace-note">
              {messages.board.more(formatCount(row.more, i18n.lang))}
              {#if href !== undefined}
                · <a href={href} onclick={(event) => openTable(event, href)}>{messages.board.showInTable}</a>
              {/if}
            </p>
          {:else if row.kind === 'note'}
            {@const group = row.group}
            {@const target = group === null ? '' : (definitionsOf(group, types).target?.label ?? group.targetType)}
            <p class="trace-note">
              {row.note === 'unset'
                ? messages.list.unset
                : row.note === 'loading'
                  ? messages.list.loading
                  : row.note === 'noneChildren'
                    ? messages.doc.trace.noneChildren
                    : messages.doc.trace.none(target)}
            </p>
          {:else if row.kind === 'error'}
            <p class="trace-note trace-error">
              {errorText(row.error, i18n.lang)}
              <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.app.retry}</button>
            </p>
          {/if}
        </li>
      {/each}
    </ul>
    {#if actionError !== null}
      <p class="trace-note trace-error">{errorText(actionError, i18n.lang)}</p>
    {/if}
  </section>
{/if}

{#if quick !== null}
  <CreateDialog
    fields={quick.target.fields}
    title={messages.create.title(quick.target.type.label)}
    onClose={() => (quick = null)}
    onCreate={createQuick}
  />
{/if}

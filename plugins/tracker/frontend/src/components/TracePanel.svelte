<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, Doc, FieldValue, TypeDef } from '../lib/api/types';
  import { createDoc } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { fieldText } from '../lib/format/fieldValue';
  import { refresh } from '../lib/state/refresh.svelte';
  import { buildSearch } from '../lib/state/listState';
  import { collectionHref, docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { implementedViews, parseViews, tableViewOf } from '../lib/views/config';
  import { refOptions } from '../lib/refs/options.svelte';
  import { buildContextInitial } from '../lib/refs/context';
  import type { FieldDef } from '../lib/api/types';
  import type { QuickTarget } from '../lib/refs/quickCreate';
  import type { CreateTarget } from '../lib/state/draft';
  import { loadGroup } from '../lib/trace/load';
  import { createTracePanel, type TraceContext } from '../lib/trace/panel.svelte';
  import { blockedOf, countOf, distributionOf, isUncovered, progressOf } from '../lib/trace/judgments';
  import {
    draftTargetOf,
    groupListState,
    quickTargetOf,
    tableCollectionsOf,
    tableSideOf,
    type GroupData,
    type TraceGroup,
    type TraceNode,
    type TraceSide,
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
    // 界面上当前的字段值，含还没存完的改动。根节点的上游按它读：改了一个引用，面板跟着变。
    fields: Record<string, FieldValue>;
    types: TypeDef[];
    collections: Collection[];
    // 这次打开期间保存成功过就变：下游和相关取决于别的文档，也取决于这一篇存下去的样子，要重取。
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

  const panel = createTracePanel(loadGroup);

  const messages = $derived(i18n.messages);
  const type = $derived(types.find((item) => item.name === doc.type) ?? null);
  // 根节点的引用值。上游的组只跟着它变：标题、日期这些字段改了不用重取。
  const refStamp = $derived(
    JSON.stringify(
      (type?.fields ?? [])
        .filter((field) => field.type === 'ref' || field.type === 'refs')
        .map((field) => fields[field.name] ?? null),
    ),
  );
  // 换了一篇文档、保存过、点了“重新读取”、切换语言：这些都要重取，而且之前取过的都算旧了。
  const baseStamp = $derived(
    JSON.stringify([doc.id, doc.type, doc.collection, doc.folder, version, refresh.token, i18n.lang]),
  );
  // 展开和收起也要让下面的节点取数，但不动已经取到的。
  const openIds = $derived(panel.openIds);

  // 根节点带着界面上当前的值。换了一篇文档（应用内顺着一行点过去，两篇的引用值可能一模一样）或者引用值变了
  // 才重算；其余字段改了不重算，所以 fields 不盯着，只盯上面那个引用值的记号。
  const root = $derived.by(() => {
    void refStamp;
    return { ...doc, fields: untrack(() => fields) };
  });

  let lastBase = '';
  let lastRefs = '';
  let seenRoot = '';
  let lastToken = 0;

  // 根节点一打开就取；展开出来的节点点了才取，收起再展开用缓存，保存过才重取。
  $effect(() => {
    const base = baseStamp;
    const refs = refStamp;
    void openIds;
    const node = root;
    const lang = i18n.lang;
    const context: TraceContext = { types, collections };
    // 强制重扫只在令牌变的那一次：之后切换语言、改引用值带来的重跑照常走引擎的节流。
    const force = refresh.token !== lastToken;
    lastToken = refresh.token;
    const rootChanged = node.id !== seenRoot;
    const reload = rootChanged || base !== lastBase || refs !== lastRefs;
    // 只是引用值变了（在属性面板里改了一个引用）：输入框里的编号是一个字一个字敲出来的，停一下再取。
    const typed = !rootChanged && base === lastBase && refs !== lastRefs;
    lastBase = base;
    lastRefs = refs;
    seenRoot = node.id;

    let controller: AbortController | null = null;
    const run = (): void => {
      controller = panel.sync(node, context, lang, force, reload);
    };
    let timer: ReturnType<typeof setTimeout> | null = null;
    if (typed) timer = setTimeout(run, 250);
    else run();
    return () => {
      if (timer !== null) clearTimeout(timer);
      controller?.abort();
    };
  });

  const rows = $derived(
    traceRows({ root, nodes: panel.nodes, isOpen: panel.isOpen, types, collections }),
  );

  function sideText(side: TraceSide): string {
    const trace = messages.doc.trace;
    return side === 'upstream' ? trace.upstream : side === 'downstream' ? trace.downstream : trace.related;
  }

  // 组的名字：列的文档的类型 · 关系所在的字段。文件夹里的上级和子项没有字段。
  function groupTitle(group: TraceGroup): string {
    const trace = messages.doc.trace;
    if (group.children) return trace.children;
    if (group.field === null) return trace.parent;
    return trace.group(group.targetType?.label ?? group.field.of ?? '', group.field.label);
  }

  // “在表格中查看”：落到这一组的集合里第一个有表格视图的，带上这一组的条件。两头都读的相关两头都有文档时
  // 带不出条件，不给。
  function tableHref(group: TraceGroup, node: TraceNode, data: GroupData): string | undefined {
    const side = tableSideOf(group, data);
    if (side === null) return undefined;
    for (const name of tableCollectionsOf(group, side)) {
      const views = collections.find((item) => item.name === name)?.views;
      const tableId = tableViewOf(parseViews(views, group.targetType, implementedViews, i18n.lang).views)?.id;
      if (tableId === undefined) continue;
      const state = groupListState(group, node, name, side);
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

  // 下游和相关的“新建”：草稿带着指向那个节点的引用，再加上那个节点自己的上下文引用。从展开出来的
  // 一篇新建时，带的是那一篇的项目和目标版本，不是正在打开的这一篇的。
  function draftFrom(group: TraceGroup, node: TraceNode): void {
    const target = draftTargetOf(group, node, collections);
    if (target === null) return;
    const source = types.find((item) => item.name === node.type) ?? null;
    onDraft?.({ ...target, initial: buildContextInitial({ type: source, fields: node.fields }, target.type, target.initial) });
  }

  function isDraftable(group: TraceGroup, node: TraceNode): boolean {
    return canCreate && onDraft !== undefined && draftTargetOf(group, node, collections) !== null;
  }

  // 上游的“新建…”：引用字段下拉框底部那条路。只给正在打开的这一篇：建好要把新编号写回它的字段并保存。
  function quickTargetFor(group: TraceGroup, node: TraceNode): { field: FieldDef; target: QuickTarget } | null {
    const field = group.field;
    if (!canCreate || onField === undefined || field === null || node.id !== doc.id) return null;
    const target = quickTargetOf(group, node, types, collections);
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
  function viewOf(data: GroupData, group: TraceGroup): {
    values: { value: string; label: string; hits: number }[];
    progress: string;
    uncovered: boolean;
    blocked: number;
  } {
    const dist = distributionOf(group.targetType);
    const progress = progressOf(group.targetType, data);
    const pending = blockedOf(group, group.targetType, data);
    return {
      values: (dist?.values ?? []).map((value) => ({
        value,
        label: dist?.labels?.[value] ?? value,
        hits: countOf(data.facets, dist?.name ?? '', value),
      })),
      // 空的组没有进展可说（0/0 只是噪音）。
      progress: progress === undefined || data.total === 0 ? '' : messages.doc.trace.progress(progress.done, progress.total),
      uncovered: isUncovered(group, data),
      blocked: pending ?? 0,
    };
  }

  // 行上的状态：列的文档的类型里第一个枚举字段的值。
  function stateOf(node: TraceNode, group: TraceGroup): string {
    const dist = distributionOf(group.targetType);
    return dist === undefined ? '' : fieldText(node as Doc, dist.name, group.targetType, i18n.lang);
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
            {@const view = viewOf(row.data, row.group)}
            {@const href = tableHref(row.group, row.node, row.data)}
            {@const quickTarget = quickTargetFor(row.group, row.node)}
            {@const draftable = isDraftable(row.group, row.node)}
            <div class="trace-group">
              <span class="trace-group-name">{groupTitle(row.group)}</span>
              <span class="badge">{formatCount(row.data.total, i18n.lang)}</span>
              {#each view.values as entry (entry.value)}
                {#if entry.hits > 0}
                  <span class="badge enum">{entry.label} {formatCount(entry.hits, i18n.lang)}</span>
                {/if}
              {/each}
              <!-- 未覆盖的组是空的，没有进展可画：说明它没有被谁落实。 -->
              {#if view.uncovered}
                <span class="badge warn">
                  {messages.doc.trace.uncovered(row.group.targetType?.label ?? '')}
                </span>
              {:else if view.progress !== ''}
                <span class="badge trace-progress">{view.progress}</span>
              {/if}
              {#if view.blocked > 0}
                <span class="badge danger">
                  {messages.doc.trace.blocked(row.group.field?.label ?? '', view.blocked)}
                </span>
              {/if}
              <span class="trace-space"></span>
              <!-- “在表格中查看”是切到那个集合的入口，只要那个集合有表格视图就给；超过一页时前面写明还有多少篇。 -->
              {#if row.data.total > 0 && href !== undefined}
                <a href={href} onclick={(event) => openTable(event, href)}>
                  {row.data.total > row.data.items.length
                    ? `${messages.board.more(formatCount(row.data.total - row.data.items.length, i18n.lang))} · ${messages.board.showInTable}`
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
                <button type="button" class="button ghost small" onclick={() => draftFrom(row.group, row.node)}>
                  + {row.group.children
                    ? messages.doc.trace.createChild
                    : messages.doc.trace.create(row.group.targetType?.label ?? '')}
                </button>
              {/if}
            </div>
          {:else if row.kind === 'doc'}
            {@const state = stateOf(row.node, row.group)}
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
            {@const href = tableHref(row.group, row.node, row.data)}
            <p class="trace-note">
              {messages.board.more(formatCount(row.more, i18n.lang))}
              {#if href !== undefined}
                · <a href={href} onclick={(event) => openTable(event, href)}>{messages.board.showInTable}</a>
              {/if}
            </p>
          {:else if row.kind === 'note'}
            {@const group = row.group}
            <p class="trace-note">
              {row.note === 'unset'
                ? messages.list.unset
                : row.note === 'loading'
                  ? messages.list.loading
                  : row.note === 'noneChildren'
                    ? messages.doc.trace.noneChildren
                    : messages.doc.trace.none(group?.targetType?.label ?? '')}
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

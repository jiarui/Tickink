<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, DocSummary, FieldValue, TypeDef } from '../lib/api/types';
  import type { TreeView as TreeViewConfig } from '../lib/views/config';
  import { buildSearch, folderState, hasFilters, withView, type ListState } from '../lib/state/listState';
  import { collectionHref, docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { fetchDoc, fetchDocs, fetchTitles } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { fieldText, type TitleResolver } from '../lib/format/fieldValue';
  import { boardSortOptions, columnLimit } from '../lib/board/board';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import {
    childFolderOf,
    folderNameProblem,
    lazyRows,
    matchRows,
    rootFolder,
    type Numbering,
    type TreeRow,
  } from '../lib/tree/tree';
  import Banner from '../components/Banner.svelte';
  import CreateDialog from '../components/CreateDialog.svelte';
  import PopupMenu from '../components/PopupMenu.svelte';

  // 带筛选时把命中的文档取完放回树里，一次取一页。上限防的是一次筛选命中上万篇时把界面卡住；
  // 超出了就说明一声，并给去表格的路。
  const filterLimit = 2000;
  const filterPage = 500;

  let {
    type,
    view,
    base,
    collection,
    types,
    ids,
    version,
    resolve,
    tableId,
    current,
    canCreate,
    onOpen,
    onCreateChild,
    onCreateIn,
    onSort,
    onResetSort,
  }: {
    type: TypeDef | null;
    view: TreeViewConfig;
    // 不含文件夹的查询状态：树里展开就是选文件夹，筛选和排序照常生效。
    base: ListState;
    collection: Collection;
    // 库里的全部类型：condition 这类字段显示文字时要用。
    types: TypeDef[];
    // 地址栏里的语义条件算出的编号集（lib/semantics/query）：有它时带筛选的取法每一页都带上；null 是结论还没到，先不查。
    ids?: string[] | null;
    // 文档弹窗里改过、删过、新建过东西就变：各层跟着重新取一遍。
    version: number;
    // 单个 ref 字段的“编号 → 标题”，拿不到就显示编号。
    resolve?: TitleResolver;
    // “在表格中查看”落到哪个视图：配置里第一个表格视图的 id，由集合页给出。没有表格视图时不出这个链接。
    tableId?: string;
    // 地址栏里开着的文档：展开它所在的路径，行上高亮。
    current: string | null;
    canCreate: boolean;
    onOpen: (id: string) => void;
    // 在一篇文档下面新建子项：新文档放进它同名的文件夹。那一篇也交给调用方，子项带着它的上下文引用，
    // 和“子项”面板里的“新建子项”一样。
    onCreateChild: (doc: DocSummary, folder: string) => void;
    // 在这个文件夹里新建一篇；mkdir 为真时这个文件夹还没有，保存时才建。集合根是空串。
    onCreateIn: (folder: string, mkdir: boolean) => void;
    onSort: (field: string) => void;
    onResetSort: () => void;
  } = $props();

  interface Level {
    items: DocSummary[];
    total: number;
    // 这一层取到过没有。没取到的不画它下面的东西，也不把它当成空文件夹。
    loaded: boolean;
    error?: unknown;
  }
  interface Matches {
    items: DocSummary[];
    total: number;
    truncated: boolean;
    loading: boolean;
    error: unknown;
  }

  // 展开着的文件夹（路径）。集合根总是要取的，不算在里面。
  let open = $state<ReadonlySet<string>>(new Set());
  let levels = $state<Record<string, Level>>({});
  let matches = $state<Matches | null>(null);
  // 这个集合里的“编号 → 标题”，只给带筛选时补出来的祖先行用：那一层没取过文档，手里只有文件夹名，
  // 也就是上级那一篇的编号。
  let titles = $state<Map<string, string>>(new Map());
  // 新建文件夹时在哪个文件夹下面建，null 是没在问。问完不建文件夹，开一篇放进它的草稿，保存时才建。
  let newFolderParent = $state<string | null>(null);
  let lastRefresh = 0;

  const messages = $derived(i18n.messages);
  // condition 这类要靠全部类型和消息表排文字的字段，显示时带上。
  const fieldContext = $derived({ types, trace: messages.doc.trace });
  const filtered = $derived(hasFilters(base));
  // 判“像不像这个集合的编号”要用的三样。
  const numbering = $derived<Numbering>({
    idPrefix: collection.idPrefix,
    idWidth: collection.idWidth,
    idFormat: collection.idFormat,
  });
  // 缺上级由引擎按全库判，随集合的问题一起回来。每一层只取一页，按手里的这一页判会把后页那一篇的同名文件夹误标。
  const orphans = $derived(
    new Set(
      collection.issues.filter((issue) => issue.code === 'DOC_PARENT_MISSING').map((issue) => issue.params.folder ?? ''),
    ),
  );
  const root = $derived(rootFolder(collection.folders, levels['']?.total ?? 0));
  const rows = $derived(
    filtered
      ? matchRows({ root, matches: matches?.items ?? [], numbering })
      : lazyRows({ root, levels, open, orphans }),
  );
  const loading = $derived(
    filtered ? (matches?.loading ?? true) : [...open].some((path) => levels[path]?.loaded !== true),
  );
  const failure = $derived(
    filtered ? (matches?.error ?? null) : (Object.values(levels).find((level) => level.error !== undefined)?.error ?? null),
  );
  const sortOptions = $derived(boardSortOptions(type, messages.list.columns));
  // 菜单里标出的是真正生效的排序：地址栏里有就用它，没有就是视图配置的默认排序。
  const currentSort = $derived(base.sort[0]);

  // 没有筛选时逐层取：集合根一层，展开的文件夹各一层。数据换了（筛选、排序、文档变过、重新读取）才把
  // 取到的各层作废重取；只是多展开了一个文件夹时，只有它那一层不在手里，就只取它，已经画出来的不闪。
  let lastStamp = '';
  $effect(() => {
    if (hasFilters(base)) return;
    const current = base;
    const lang = i18n.lang;
    const force = refresh.token !== lastRefresh;
    lastRefresh = refresh.token;
    // 这几样任何一样变了都算数据换了：读进一个记号里，和上一次的比较。
    const stamp = JSON.stringify([current, version, collection.folders, refresh.token]);
    const fresh = stamp !== lastStamp;
    lastStamp = stamp;
    const paths = ['', ...open];

    const controller = new AbortController();
    const held = untrack(() => levels);
    const next: Record<string, Level> = {};
    for (const path of paths) {
      const level = fresh ? undefined : held[path];
      next[path] = level !== undefined ? level : { items: [], total: 0, loaded: false };
    }
    levels = next;

    for (const path of paths) {
      if (next[path].loaded) continue;
      fetchDocs(folderState(current, path === '' ? null : path), lang, force, controller.signal, columnLimit)
        .then((page) => {
          if (controller.signal.aborted) return;
          levels = { ...levels, [path]: { items: page.items, total: page.total, loaded: true } };
        })
        .catch((problem) => {
          if (controller.signal.aborted || isAbort(problem)) return;
          levels = { ...levels, [path]: { items: [], total: 0, loaded: true, error: problem } };
        });
    }
    return () => controller.abort();
  });

  // 有筛选时换个取法：把命中的文档按页取完，按各自的文件夹放回树里。祖先由 matchRows 补出来，
  // 不用逐个文件夹去问哪些里面有你。
  $effect(() => {
    if (!hasFilters(base)) return;
    const current = base;
    const lang = i18n.lang;
    const wanted = ids;
    void version;
    const force = refresh.token !== lastRefresh;
    lastRefresh = refresh.token;

    const controller = new AbortController();
    matches = { items: [], total: 0, truncated: false, loading: true, error: null };
    (async () => {
      const items: DocSummary[] = [];
      let total = 0;
      for (let page = 1; ; ++page) {
        // 强制重扫只要第一次：之后几页沿用刚扫出来的那份快照。语义条件还没算出编号集时（null）fetchDocs 给空页，不会再翻。
        const result = await fetchDocs({ ...current, page }, lang, force && page === 1, controller.signal, filterPage, wanted);
        total = result.total;
        items.push(...result.items);
        if (result.items.length === 0 || items.length >= total || items.length >= filterLimit) break;
      }
      if (controller.signal.aborted) return;
      matches = { items, total, truncated: items.length < total, loading: false, error: null };
    })().catch((problem) => {
      if (controller.signal.aborted || isAbort(problem)) return;
      matches = { items: [], total: 0, truncated: false, loading: false, error: problem };
    });
    return () => controller.abort();
  });

  // 祖先行的标题：这个集合的全部标题，一次取全。集合换了、重新读取了、里面的文档变了就重取。
  $effect(() => {
    const name = collection.name;
    void version;
    void collection.folders;
    const force = refresh.token !== lastRefresh;
    const controller = new AbortController();
    void fetchTitles(name, force, controller.signal)
      .then((entries) => {
        if (controller.signal.aborted) return;
        titles = new Map(entries.map((entry) => [entry.id, entry.title]));
      })
      .catch(() => {
        // 取不到就只显示编号。
      });
    return () => controller.abort();
  });

  // 地址栏里开着某一篇：展开它所在的路径，树里看得出它在哪一层。
  $effect(() => {
    const id = current;
    if (id === null || hasFilters(base)) return;
    const controller = new AbortController();
    void fetchDoc(id, i18n.lang, false, controller.signal)
      .then((doc) => {
        if (controller.signal.aborted) return;
        const next = new Set(untrack(() => open));
        let path = '';
        for (const segment of doc.folder.split('/').filter((piece) => piece !== '')) {
          path = path === '' ? segment : path + '/' + segment;
          next.add(path);
        }
        if (next.size !== untrack(() => open.size)) open = next;
      })
      .catch(() => {
        // 读不到这篇：路径就展不开，不影响别的。
      });
    return () => controller.abort();
  });

  // 文档弹窗关掉后把焦点还给那一行。改过东西时各层是重新取数之后才重建的，所以要跟着行看。
  $effect(() => {
    const wanted = cardFocus.wanted;
    if (wanted === null) return;
    void rows;
    const link = document.querySelector<HTMLElement>(`.tree-row[data-id="${CSS.escape(wanted)}"] .tree-title`);
    if (link === null) return;
    untrack(() => cardFocus.clear());
    link.focus();
  });

  function toggle(path: string): void {
    const next = new Set(open);
    if (next.has(path)) next.delete(path);
    else next.add(path);
    open = next;
  }

  function openRow(event: MouseEvent, id: string): void {
    event.preventDefault();
    onOpen(id);
  }

  // “还有 N 篇 · 在表格中查看”：带上这一层的文件夹，切到表格视图。集合根那一层带的是“没有子文件夹”的条件。
  function tableHref(folder: string): string {
    return collectionHref(buildSearch(withView(folderState(base, folder === '' ? null : folder), tableId)));
  }

  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }

  function rowTitle(row: TreeRow): string {
    return row.doc !== undefined ? row.doc.title || row.doc.id : row.name ?? '';
  }

  // 文件夹行的名字。带筛选时补出来的祖先行只有文件夹名，也就是上级那一篇的编号：带上它的标题，并且能点开。
  function folderLabel(row: TreeRow): string {
    const name = row.name ?? '';
    if (!row.context) return name;
    const title = titles.get(name);
    return title === undefined ? name : `${name} ${title}`;
  }

  function folderOpens(row: TreeRow): boolean {
    return row.context && titles.has(row.name ?? '');
  }

  function sortItems() {
    return [
      { key: '', text: messages.board.defaultOrder, current: currentSort === undefined },
      ...sortOptions.map((option) => ({
        key: option.field,
        text: option.label,
        current: currentSort?.field === option.field,
        hint: currentSort?.field === option.field ? (currentSort.descending ? '↓' : '↑') : undefined,
      })),
    ];
  }

  function pickSort(key: string): void {
    if (key === '') onResetSort();
    else onSort(key);
  }

  // 新建文件夹的小窗只问名字。名字先按集合的编号方式查一遍：编号带文件夹的集合，文件夹名要进编号。
  const folderField = $derived({ name: 'name', type: 'string' as const, required: true, label: messages.tree.folderName });

  function promptFolder(parent: string): void {
    newFolderParent = parent;
  }

  function createFolderDraft(values: Record<string, FieldValue>): Promise<void> {
    const parent = newFolderParent;
    if (parent === null) return Promise.resolve();
    const name = String(values.name ?? '');
    const problem = folderNameProblem(name, numbering);
    if (problem !== null) {
      // 小窗把字符串当一句提示显示，留着让人改。
      return Promise.reject(
        problem === 'empty'
          ? messages.tree.folderNameEmpty
          : problem === 'reserved'
            ? messages.tree.folderNameReserved
            : messages.tree.folderNamePlain,
      );
    }
    newFolderParent = null;
    onCreateIn(parent === '' ? name : parent + '/' + name, true);
    return Promise.resolve();
  }
</script>

{#if failure !== null}
  <Banner tone="error">
    <p>{errorText(failure, i18n.lang)}</p>
    <button type="button" class="button ghost small" onclick={() => refresh.bump()}>{messages.board.retry}</button>
  </Banner>
{/if}

{#if matches?.truncated}
  <p class="tree-note">
    {messages.tree.tooMany(formatCount(matches.items.length, i18n.lang), formatCount(matches.total, i18n.lang))}
    {#if tableId !== undefined}
      · <a href={tableHref('')} onclick={(event) => openTable(event, tableHref(''))}>{messages.board.showInTable}</a>
    {/if}
  </p>
{/if}

<div class="tree-bar">
  <PopupMenu label={messages.tree.actions} title={messages.board.sort} items={sortItems()} onPick={pickSort} />
  {#if canCreate}
    <button type="button" class="button ghost small" onclick={() => promptFolder('')}>+ {messages.tree.newFolder}</button>
  {/if}
  {#if open.size > 0}
    <button type="button" class="button ghost small" onclick={() => (open = new Set())}>
      {messages.tree.collapseAll}
    </button>
  {/if}
</div>

<ul class="tree-rows" role="tree" aria-label={messages.list.views}>
  {#each rows as row (row.key)}
    {@const title = rowTitle(row)}
    {@const child = row.childFolder}
    {#if row.kind === 'more'}
      <li class="tree-row tree-more-row" role="none" style="--depth: {row.depth}">
        <span class="tree-toggle" aria-hidden="true"></span>
        <p class="tree-more">
          {messages.board.more(formatCount(row.more ?? 0, i18n.lang))}
          {#if tableId !== undefined}
            · <a href={tableHref(row.folder ?? '')} onclick={(event) => openTable(event, tableHref(row.folder ?? ''))}>
              {messages.board.showInTable}
            </a>
          {/if}
        </p>
      </li>
    {:else}
      <li
        class="tree-row"
        class:context={row.context}
        class:current={row.doc !== undefined && row.doc.id === current}
        class:has-errors={row.doc?.hasErrors ?? false}
        data-id={row.doc?.id}
        role="treeitem"
        aria-level={row.depth + 1}
        aria-selected={row.doc !== undefined && row.doc.id === current}
        aria-expanded={child !== undefined ? row.expanded : undefined}
        style="--depth: {row.depth}"
      >
        <span class="tree-toggle">
          {#if child !== undefined}
            <button
              type="button"
              class="tree-toggle-button"
              aria-label={row.expanded ? messages.tree.collapse(title) : messages.tree.expand(title)}
              onclick={() => toggle(child)}
            >
              {row.expanded ? '▾' : '▸'}
            </button>
          {/if}
        </span>

        {#if row.doc !== undefined}
          {@const doc = row.doc}
          <a class="tree-id" href={docHref(doc.id)} onclick={(event) => openRow(event, doc.id)}>{doc.id}</a>
          <a class="tree-title" href={docHref(doc.id)} onclick={(event) => openRow(event, doc.id)}>
            {doc.title || messages.doc.noTitle}
          </a>
          {#if doc.hasErrors}
            <span class="row-flag" title={messages.list.errorRow} aria-label={messages.list.errorRow}>!</span>
          {/if}
          {#each view.show as name (name)}
            {@const text = fieldText(doc, name, type, i18n.lang, resolve, fieldContext)}
            {#if text !== ''}<span class="tree-field">{text}</span>{/if}
          {/each}
          {#if canCreate && doc.canHaveChildren}
            <button type="button" class="tree-add" onclick={() => onCreateChild(doc, childFolderOf(doc))}>
              + {messages.tree.addChild}
            </button>
          {/if}
        {:else if folderOpens(row)}
          <a class="tree-title" href={docHref(row.name ?? '')} onclick={(event) => openRow(event, row.name ?? '')}>
            {folderLabel(row)}
          </a>
        {:else}
          <span class="tree-title tree-folder">
            {folderLabel(row)}
            {#if row.orphan}
              <span class="badge error tree-orphan" title={messages.tree.orphanHint}>{messages.tree.orphan}</span>
            {/if}
          </span>
        {/if}

        {#if row.count > 0}
          <span class="tree-count" title={messages.tree.children(row.count)} aria-label={messages.tree.children(row.count)}>
            {formatCount(row.count, i18n.lang)}
          </span>
        {/if}

        <!-- 分组文件夹：在这里面新建，或者在它下面再建一层。带筛选时补出来的祖先行只是上下文，不给。 -->
        {#if canCreate && row.kind === 'folder' && !row.context}
          <button type="button" class="tree-add" onclick={() => onCreateIn(row.folder ?? '', false)}>
            + {messages.list.newDoc}
          </button>
          <button type="button" class="tree-add" onclick={() => promptFolder(row.folder ?? '')}>
            + {messages.tree.newFolder}
          </button>
        {/if}
      </li>
    {/if}
  {/each}

  {#if loading}
    <li class="tree-empty" role="none">{messages.list.loading}</li>
  {:else if rows.length === 0}
    <li class="tree-empty" role="none">{filtered ? messages.list.empty : messages.list.emptyCollection}</li>
  {/if}
</ul>

{#if newFolderParent !== null}
  <CreateDialog
    fields={[folderField]}
    title={messages.tree.newFolder}
    onClose={() => (newFolderParent = null)}
    onCreate={createFolderDraft}
  />
{/if}

<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, Facets, FieldValue, LibraryInfo, PageResult, TypeDef } from '../lib/api/types';
  import { fetchCollection, fetchDocs, fetchFacets, fetchTypes } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import Banner from '../components/Banner.svelte';
  import DocDialog from '../components/DocDialog.svelte';
  import FilterBar from '../components/FilterBar.svelte';
  import IssueList from '../components/IssueList.svelte';
  import Pagination from '../components/Pagination.svelte';
  import TableView from '../views/TableView.svelte';
  import BoardView from '../views/BoardView.svelte';
  import TreeView from '../views/TreeView.svelte';
  import TraceView from '../views/TraceView.svelte';
  import MatrixView from '../views/MatrixView.svelte';
  import ViewTabs from '../components/ViewTabs.svelte';
  import { errorText, i18n, viewIssueText } from '../lib/i18n/index.svelte';
  import { collectionHref, docOf, draftId, withDoc } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { rememberCollection } from '../lib/state/prefs';
  import { refresh } from '../lib/state/refresh.svelte';
  import { loadRefOptions, refOptions } from '../lib/refs/options.svelte';
  import { titleOf } from '../lib/refs/titles';
  import type { CreateTarget } from '../lib/state/draft';
  import {
    buildSearch,
    clearFilters,
    clone,
    hasFilters,
    parseListState,
    removeFilter,
    setCondition,
    toBoardState,
    toTreeState,
    toggleValue,
    withDefaultSort,
    withPage,
    withSort,
    withView,
    withoutSort,
    type ConditionState,
    type ListState,
  } from '../lib/state/listState';
  import { implementedViews, parseViews, pickView, tableViewOf } from '../lib/views/config';
  import { focusFieldOf } from '../lib/state/create';
  import { initialForCreate } from '../lib/state/draft';
  import { requestDraft } from '../lib/state/draftRequest';
  import { buildContextInitial } from '../lib/refs/context';

  let {
    library,
    collection: collectionName,
    search,
  }: { library: LibraryInfo | null; collection: string; search: string } = $props();

  let collection = $state<Collection | null>(null);
  let types = $state<TypeDef[]>([]);
  let page = $state<PageResult | null>(null);
  let facets = $state<Facets | null>(null);
  let error = $state<unknown>(null);
  let listError = $state<unknown>(null);
  let loading = $state(true);
  // 草稿打开之后把焦点放到哪个字段上：类型里声明了 focus 的那一个。用完就清，下次再打开一篇不该又跳过去。
  let focusField = $state<string | null>(null);
  // 文档弹窗里改过、删过、新建过东西就加一：聚合、表格和各列跟着重新取一遍。
  let dataVersion = $state(0);
  let lastMetaRefresh = 0;
  let lastFacetRefresh = 0;
  let lastDocRefresh = 0;

  const messages = $derived(i18n.messages);
  // props 是 getter：在派生值和效应里直接读它们，等于依赖整个路由对象，每次导航都会重算，哪怕值没变。
  // 这两个派生值只是字符串，值不变就不往下传。
  const listCollection = $derived(collectionName);
  // 开关文档只改地址栏里的 doc 参数，不算筛选变了：先把它摘掉再解析，
  // 否则每次开弹窗各列都会重新取数，卡片先清空再重建。
  const listSearch = $derived(withDoc(search, null));
  const list = $derived(parseListState(listSearch, listCollection));
  const type = $derived(types.find((item) => item.name === collection?.type) ?? null);
  // 矩阵视图的 link 写在别的类型上，校验它要全部的类型。
  const parsed = $derived(parseViews(collection?.views ?? null, type, implementedViews, i18n.lang, types));
  const view = $derived(pickView(parsed.views, collection?.defaultView ?? '', list.view));
  const board = $derived(view !== undefined && view.type === 'kanban' ? view : null);
  const tree = $derived(view !== undefined && view.type === 'tree' ? view : null);
  // 看板的“在表格中查看”落到配置里的第一个表格视图。看板只拿到自己这一个视图，别的视图叫什么得由这里给。
  const tableView = $derived(tableViewOf(parsed.views));
  // 看板的列就是这个维度：进入看板后不再按它筛，页码也只对表格有意义。
  // 树按文件夹分层，进入树后不按文件夹筛。
  const base = $derived(board !== null ? toBoardState(list, board.groupBy) : tree !== null ? toTreeState(list) : list);
  // 真正发出去的排序：地址栏里有就用它，没有就用视图配置里的默认排序。
  const queryState = $derived(withDefaultSort(base, view?.sort ?? []));
  const configError = $derived(collection?.configError ?? false);
  const total = $derived(page?.total ?? facets?.total ?? 0);
  // 开在这个集合页上的文档。
  const opened = $derived(docOf(search));
  // 单个 ref 字段指向的类型。候选值取回来后，表格、卡片和筛选片就能把编号换成标题。
  const refTargets = $derived([
    ...new Set(
      (type?.fields ?? [])
        .filter((field) => field.type === 'ref' && field.of !== undefined)
        .map((field) => field.of as string),
    ),
  ]);

  $effect(() => {
    const name = listCollection;
    const lang = i18n.lang;
    const token = refresh.token;
    const force = token !== lastMetaRefresh;
    lastMetaRefresh = token;
    const controller = new AbortController();
    loading = true;
    Promise.all([fetchCollection(name, force, controller.signal), fetchTypes(lang, force, controller.signal)])
      .then(([loaded, loadedTypes]) => {
        collection = loaded;
        types = loadedTypes;
        error = null;
      })
      .catch((problem) => {
        if (!isAbort(problem)) error = problem;
      })
      .finally(() => {
        if (!controller.signal.aborted) loading = false;
      });
    return () => controller.abort();
  });

  // 看板的列计数也来自这份聚合，所以两种视图都取；条件用 base，和列查询保持一致。
  $effect(() => {
    // 集合还没读到时 base 还不知道要按哪个维度归一（看板的 groupBy 在集合配置里），先不取。
    if (collection === null) return;
    const current = base;
    const token = refresh.token;
    void dataVersion;
    const force = token !== lastFacetRefresh;
    lastFacetRefresh = token;
    const controller = new AbortController();
    fetchFacets(current, force, controller.signal)
      .then((loaded) => {
        facets = loaded;
      })
      .catch((problem) => {
        if (!isAbort(problem)) facets = null;
      });
    return () => controller.abort();
  });

  // 列表的一页给表格、追溯视图和矩阵视图：它们的行就是列表，展开出来的行和列它们自己取。看板和树自己取数。
  $effect(() => {
    const current = queryState;
    const which = view;
    const token = refresh.token;
    void dataVersion;
    const force = token !== lastDocRefresh;
    lastDocRefresh = token;
    if (which === undefined || (which.type !== 'table' && which.type !== 'trace' && which.type !== 'matrix')) {
      page = null;
      listError = null;
      return;
    }
    const lang = i18n.lang;
    const controller = new AbortController();
    fetchDocs(current, lang, force, controller.signal)
      .then((loaded) => {
        page = loaded;
        listError = null;
      })
      .catch((problem) => {
        if (!isAbort(problem)) {
          listError = problem;
          page = null;
        }
      });
    return () => controller.abort();
  });

  // 文档弹窗里改过东西之后重取集合信息：树里新建了子文件夹、子项被删光了，文件夹树要跟上。
  // 只重取集合，不重取类型；取失败就沿用手里那一份。
  $effect(() => {
    void dataVersion;
    const name = listCollection;
    if (untrack(() => collection) === null) return;
    const controller = new AbortController();
    fetchCollection(name, false, controller.signal)
      .then((loaded) => {
        if (!controller.signal.aborted) collection = loaded;
      })
      .catch(() => {
        // 取失败就沿用手里那一份。
      });
    return () => controller.abort();
  });

  // 候选值跟着类型走：of 写的类型各有各的集合，集合、“重新读取”和这个集合里的改动都会让它重取。
  $effect(() => {
    void dataVersion;
    const stops = refTargets.map((target) => loadRefOptions(target, library?.collections));
    return () => {
      for (const stop of stops) stop();
    };
  });

  const resolveTitle = $derived(titleOf(refTargets.flatMap((target) => refOptions.get(target))));

  // 直接打开带 sort / page / groupBy / folder 条件的看板或树的地址时，把这几样从地址栏去掉（replaceState）。
  // 地址栏里不能留着看不见的条件，否则分享出去的链接和看到的不是一回事。
  $effect(() => {
    if (board !== null) {
      const normalized = toBoardState(list, board.groupBy);
      if (buildSearch(normalized) !== buildSearch(list)) apply(normalized, true);
    } else if (tree !== null) {
      const normalized = toTreeState(list);
      if (buildSearch(normalized) !== buildSearch(list)) apply(normalized, true);
    }
  });

  $effect(() => {
    if (library !== null && collection !== null) rememberCollection(library.path, collection.name);
  });

  // 没有弹窗开着的时候不留焦点的请求：一篇没动过的草稿关掉了，请求没人用，不能留给下一篇。
  $effect(() => {
    if (opened === null) focusField = null;
  });

  function apply(next: ListState, replace = false): void {
    void router.navigate(collectionHref(withDoc(buildSearch(next), opened)), { replace });
  }

  function setQuery(value: string): void {
    const next = clone(list);
    next.q = value;
    next.page = 1;
    apply(next, true);
  }

  function toggleTag(tag: string): void {
    const next = clone(list);
    const at = next.tags.indexOf(tag);
    if (at >= 0) next.tags.splice(at, 1);
    else next.tags.push(tag);
    next.page = 1;
    apply(next);
  }

  function toggleFieldValue(field: string, value: string): void {
    apply(withPage(toggleValue(list, field, value), 1));
  }

  function patchCondition(field: string, patch: Partial<Omit<ConditionState, 'field'>>): void {
    apply(withPage(setCondition(list, field, patch), 1));
  }

  function removeOne(key: string): void {
    apply(removeFilter(list, key));
  }

  function setFolder(folder: string | undefined): void {
    const next = clone(list);
    next.folder = folder;
    next.page = 1;
    apply(next);
  }

  function clear(): void {
    apply(clearFilters(list));
  }

  function sortBy(field: string): void {
    apply(withSort(list, field));
  }

  function resetSort(): void {
    apply(withoutSort(list));
  }

  // 切视图：目标要是看板或树，就把只对表格有意义的状态一起去掉。追溯视图和矩阵视图沿用表格的筛选、排序和页码，不动。
  function viewState(id: string): ListState {
    const target = parsed.views.find((item) => item.id === id);
    const next = withView(list, id);
    if (target?.type === 'kanban') return toBoardState(next, target.groupBy);
    if (target?.type === 'tree') return toTreeState(next);
    return next;
  }

  function viewHref(id: string): string {
    return collectionHref(buildSearch(viewState(id)));
  }

  // 文档开在集合页上：地址多一个 doc 参数，压一条历史，后退就关。
  function openDoc(id: string, anchor = ''): void {
    void router.navigate(collectionHref(withDoc(search, { id, anchor })));
  }

  function closeDoc(): void {
    // 用 replace：关掉之后按后退不该又把这篇打开。
    void router.navigate(collectionHref(withDoc(search, null)), { replace: true });
  }

  function dataChanged(): void {
    dataVersion += 1;
    // 指向这个类型的 ref 字段在别的集合页上也有：它们的候选值要跟着重取。
    if (collection !== null) refOptions.invalidate(collection.type);
  }

  // 新建先开一篇草稿：什么都不写盘，在弹窗里填，点“保存”才建文件（lib/state/draft.ts）。
  // initial 是一打开就带着的字段值里发起的地方明确给的：从看板的某一列新建时是这一列的取值，树里“新建子项”时是
  // 上级的上下文引用。列表上正好按一个引用值筛着时，那个值也带进去（lib/state/draft.ts 的 initialForCreate），
  // 明确给的更具体，同名时盖过它。
  // target 不写就放进正在浏览的子文件夹；写了就是指定的文件夹，mkdir 表示它还不存在、保存时先建（给一篇文档新建子项）。
  function openDraft(initial: Record<string, FieldValue>, target?: { folder: string; mkdir: boolean }): void {
    requestDraft({
      collection: listCollection,
      folder: target?.folder ?? list.folder ?? '',
      initial: initialForCreate(type, base, initial),
      mkdir: target?.mkdir ?? false,
    });
    // 草稿打开之后把焦点交给类型里声明的那个字段。这时弹窗里可能还是上一篇，弹窗自己会等草稿拼出来。
    focusField = focusFieldOf(type);
    void router.navigate(collectionHref(withDoc(search, { id: draftId, anchor: '' })));
  }

  // 看板的“在这一列新建”：草稿一打开就带着这一列的取值，保存出来的文档落在这列里。“其他”列不带。
  function createIn(value: string | null): void {
    const groupBy = board?.groupBy;
    openDraft(groupBy !== undefined && value !== null ? { [groupBy]: value } : {});
  }

  // 追溯面板里的“新建”（下游和相关）：换成一篇草稿。目标多半是别的集合，带着初值到那个集合的页面上开；
  // 子项的文件夹以那一篇文档的编号命名，多半还没有，保存时才建。
  function draftFromReferrers(target: CreateTarget): void {
    requestDraft({
      collection: target.collection,
      folder: target.folder,
      initial: target.initial,
      mkdir: target.mkdir ?? false,
    });
    // 焦点按目标类型的声明给：页面换到那个集合之后，草稿拼出来才交给属性面板。
    focusField = focusFieldOf(target.type);
    void router.navigate(
      collectionHref(withDoc(buildSearch(parseListState('', target.collection)), { id: draftId, anchor: '' })),
    );
  }

  // 草稿保存成了：后面的列表和候选值重取，地址换成新文档。用 replace：关掉之后按后退不该又回到草稿。
  async function draftSaved(id: string): Promise<void> {
    dataChanged();
    await router.navigate(collectionHref(withDoc(search, { id, anchor: '' })), { replace: true });
  }
</script>

<section class="page wide collection">
  <header class="page-header">
    <div class="page-title">
      <h1>{collectionName}</h1>
      {#if collection}
        <span class="muted">
          {type?.label ?? collection.type}
          {#if total > 0}· {messages.list.total(total)}{/if}
        </span>
      {/if}
    </div>
    <div class="actions">
      <button type="button" class="button primary" disabled={configError || collection === null} onclick={() => openDraft({})}>
        {messages.list.newDoc}
      </button>
    </div>
  </header>

  {#if error !== null}
    <Banner tone="error" title={messages.app.unexpected}>
      <p>{errorText(error, i18n.lang)}</p>
      <button type="button" class="button" onclick={() => refresh.bump()}>{messages.app.retry}</button>
    </Banner>
  {/if}

  {#if collection?.configError}
    <Banner tone="warning" title={messages.home.configError}>
      <p>{messages.list.configReadonly}</p>
      <IssueList issues={collection.issues} lang={i18n.lang} />
    </Banner>
  {/if}

  {#if parsed.issues.length > 0}
    <Banner tone="warning" title={messages.list.viewIssues}>
      <ul class="issues">
        {#each parsed.issues as issue (issue.code + JSON.stringify(issue.params))}
          <li class="issue issue-warning">
            <span class="issue-dot" aria-hidden="true"></span>
            <span class="issue-text">{viewIssueText(issue.code, issue.params, i18n.lang)}</span>
          </li>
        {/each}
      </ul>
    </Banner>
  {/if}

  {#if collection === null}
    {#if loading}<p class="muted">{messages.list.loading}</p>{/if}
  {:else}
    <div class="collection-bar">
      {#if parsed.views.length > 1 && view !== undefined}
        <ViewTabs views={parsed.views} current={view.id} hrefFor={viewHref} />
      {/if}
      <FilterBar
        {type}
        {facets}
        {collection}
        list={base}
        hiddenField={board?.groupBy}
        hideFolder={tree !== null}
        resolve={resolveTitle}
        onQuery={setQuery}
        onToggleTag={toggleTag}
        onToggleValue={toggleFieldValue}
        onCondition={patchCondition}
        onFolder={setFolder}
        onRemove={removeOne}
        onClear={clear}
      />
    </div>

    {#if listError !== null}
      <Banner tone="error">
        <p>{errorText(listError, i18n.lang)}</p>
      </Banner>
    {/if}

    {#if view === undefined}
      <p class="muted">{messages.list.viewMissing}</p>
    {:else if view.type === 'table' || view.type === 'trace' || view.type === 'matrix'}
      {#if view.type === 'table'}
        <TableView {type} {view} {page} list={queryState} resolve={resolveTitle} numbering={collection} onSort={sortBy} onOpen={openDoc} />
      {:else if type !== null}
        <!-- 追溯视图和矩阵视图：行是列表的一页，筛选、排序、分页同表格；空状态和分页也共用下面那两段。 -->
        {#key view.id}
          {#if view.type === 'trace'}
            <TraceView
              {type}
              {view}
              {page}
              base={queryState}
              collections={library?.collections ?? []}
              {types}
              version={dataVersion}
              resolve={resolveTitle}
              current={opened?.id ?? null}
              onOpen={openDoc}
              onSort={sortBy}
              onResetSort={resetSort}
            />
          {:else}
            <MatrixView
              {type}
              {view}
              {page}
              base={queryState}
              collections={library?.collections ?? []}
              {types}
              version={dataVersion}
              resolve={resolveTitle}
              current={opened?.id ?? null}
              onOpen={openDoc}
              onSort={sortBy}
              onResetSort={resetSort}
            />
          {/if}
        {/key}
      {/if}

      {#if page !== null && page.items.length === 0}
        <div class="empty">
          {#if hasFilters(list)}
            <p>{messages.list.empty}</p>
            <button type="button" class="button ghost" onclick={clear}>{messages.list.clear}</button>
          {:else}
            <p>{messages.list.emptyCollection}</p>
            {#if !configError}
              <button type="button" class="button primary" onclick={() => openDraft({})}>{messages.list.createFirst}</button>
            {/if}
          {/if}
        </div>
      {:else}
        <Pagination
          page={page?.page ?? 1}
          total={page?.total ?? 0}
          pageSize={page?.pageSize ?? 50}
          onPage={(next) => apply(withPage(list, next))}
        />
      {/if}
    {:else if type !== null}
      {#if view.type === 'tree'}
        {#key view.id}
          <TreeView
            {type}
            {view}
            base={queryState}
            {collection}
            version={dataVersion}
            resolve={resolveTitle}
            tableId={tableView?.id}
            current={opened?.id ?? null}
            canCreate={!configError}
            onOpen={openDoc}
            onCreateChild={(doc, folder) =>
              openDraft(buildContextInitial({ type, fields: doc.fields }, type, {}), { folder, mkdir: true })}
            onCreateIn={(folder, mkdir) => openDraft({}, { folder, mkdir })}
            onSort={sortBy}
            onResetSort={resetSort}
          />
        {/key}
      {:else}
        {#key view.id}
          <BoardView
            {type}
            {view}
            base={queryState}
            {facets}
            version={dataVersion}
            resolve={resolveTitle}
            numbering={collection}
            tableId={tableView?.id}
            canCreate={!configError}
            onOpen={openDoc}
            onCreate={createIn}
            onSort={sortBy}
            onResetSort={resetSort}
          />
        {/key}
      {/if}
    {/if}

    {#if opened !== null}
      <DocDialog
        id={opened.id}
        draft={opened.id === draftId}
        draftCollection={collection.name}
        draftType={collection.type}
        draftFolder={list.folder ?? ''}
        anchor={opened.anchor}
        collections={library?.collections ?? []}
        {facets}
        {focusField}
        onClose={closeDoc}
        onOpenDoc={openDoc}
        onChanged={dataChanged}
        onFocused={() => (focusField = null)}
        onDraftSaved={draftSaved}
        onDraft={draftFromReferrers}
      />
    {/if}
  {/if}
</section>

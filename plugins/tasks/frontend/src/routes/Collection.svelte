<script lang="ts">
  import type { Collection, Facets, FieldDef, FieldValue, LibraryInfo, PageResult, TypeDef } from '../lib/api/types';
  import { fetchCollection, fetchDocs, fetchFacets, fetchTypes, createDoc } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import Banner from '../components/Banner.svelte';
  import CreateDialog from '../components/CreateDialog.svelte';
  import DocDialog from '../components/DocDialog.svelte';
  import FilterBar from '../components/FilterBar.svelte';
  import IssueList from '../components/IssueList.svelte';
  import Pagination from '../components/Pagination.svelte';
  import TableView from '../views/TableView.svelte';
  import BoardView from '../views/BoardView.svelte';
  import ViewTabs from '../components/ViewTabs.svelte';
  import { errorText, i18n, viewIssueText } from '../lib/i18n/index.svelte';
  import { collectionHref, docOf, withDoc } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { rememberCollection } from '../lib/state/prefs';
  import { refresh } from '../lib/state/refresh.svelte';
  import { loadRefOptions, refOptions } from '../lib/refs/options.svelte';
  import { titleOf } from '../lib/refs/titles';
  import {
    buildSearch,
    clearFilters,
    clone,
    hasFilters,
    parseListState,
    removeFilter,
    setCondition,
    toBoardState,
    toggleValue,
    withDefaultSort,
    withPage,
    withSort,
    withView,
    withoutSort,
    type ConditionState,
    type ListState,
  } from '../lib/state/listState';
  import { parseViews, pickView, tableViewOf } from '../lib/views/config';
  import { focusFieldOf, formFields, needsForm, placeholderFields } from '../lib/state/create';

  let {
    library,
    collection: collectionName,
    search,
  }: { library: LibraryInfo | null; collection: string; search: string } = $props();

  const implemented = new Set(['table', 'kanban']);

  let collection = $state<Collection | null>(null);
  let types = $state<TypeDef[]>([]);
  let page = $state<PageResult | null>(null);
  let facets = $state<Facets | null>(null);
  let error = $state<unknown>(null);
  let listError = $state<unknown>(null);
  let loading = $state(true);
  // 新建之前要问的字段。不为空时弹表单，问齐再建；规则在 lib/state/create.ts 的 formFields。
  let form = $state<FieldDef[] | null>(null);
  // 不弹表单直接新建时请求在途：挡住重复点击，免得点两下建出两篇。
  let createBusy = $state(false);
  // 新建后把焦点放到哪个字段上：类型里声明了 focus 的那一个。用完就清，下次再打开这篇不该又跳过去。
  let focusField = $state<string | null>(null);
  // 从看板的某一列新建时，先把这一列的取值填上，新建出来的文档就落在这列里。
  let createInitial = $state<Record<string, FieldValue>>({});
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
  const parsed = $derived(parseViews(collection?.views ?? null, type, implemented, i18n.lang));
  const view = $derived(pickView(parsed.views, collection?.defaultView ?? '', list.view));
  const board = $derived(view !== undefined && view.type === 'kanban' ? view : null);
  // 看板的“在表格中查看”落到配置里的第一个表格视图。看板只拿到自己这一个视图，别的视图叫什么得由这里给。
  const tableView = $derived(tableViewOf(parsed.views));
  // 看板的列就是这个维度：进入看板后不再按它筛，页码也只对表格有意义。
  const base = $derived(board === null ? list : toBoardState(list, board.groupBy));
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

  $effect(() => {
    const current = queryState;
    const which = view;
    const token = refresh.token;
    void dataVersion;
    const force = token !== lastDocRefresh;
    lastDocRefresh = token;
    if (which === undefined || which.type !== 'table') {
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

  // 候选值跟着类型走：of 写的类型各有各的集合，集合、“重新读取”和这个集合里的改动都会让它重取。
  $effect(() => {
    void dataVersion;
    const stops = refTargets.map((target) => loadRefOptions(target, library?.collections));
    return () => {
      for (const stop of stops) stop();
    };
  });

  const resolveTitle = $derived(titleOf(refTargets.flatMap((target) => refOptions.get(target))));

  // 直接打开带 sort / page / groupBy 条件的看板地址时，把这几样从地址栏去掉（replaceState）。
  // 地址栏里不能留着看不见的条件，否则分享出去的链接和看到的不是一回事。
  $effect(() => {
    if (board === null) return;
    const normalized = toBoardState(list, board.groupBy);
    if (buildSearch(normalized) !== buildSearch(list)) apply(normalized, true);
  });

  $effect(() => {
    if (library !== null && collection !== null) rememberCollection(library.path, collection.name);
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

  // 切视图：目标要是看板，就把只对表格有意义的状态一起去掉。
  function viewState(id: string): ListState {
    const target = parsed.views.find((item) => item.id === id);
    const next = withView(list, id);
    return target?.type === 'kanban' ? toBoardState(next, target.groupBy) : next;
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

  function startCreate(): void {
    openCreate({});
  }

  function createIn(value: string | null): void {
    openCreate(board !== null && value !== null ? { [board.groupBy]: value } : {});
  }

  // 还缺值的必填字段都有占位值或默认值，就点了直接建；有缺了值的才弹表单问齐。规则在 lib/state/create.ts。
  function openCreate(initial: Record<string, FieldValue>): void {
    createInitial = initial;
    if (needsForm(type, initial)) {
      form = formFields(type, initial);
      return;
    }
    createBusy = true;
    // 建好之后把焦点放到类型里声明的那个字段上并全选，打字就替换掉占位值。
    create({}, true)
      .catch((problem: unknown) => {
        // 这条路没有小窗，错误显示在页面顶上。
        error = problem;
      })
      .finally(() => {
        createBusy = false;
      });
  }

  // values 是表单里填的，连同看板那一列带过来的取值。focus：直接新建的才把焦点交给声明的字段；
  // 经过表单的值是用户刚填的，不动它。
  async function create(values: Record<string, FieldValue>, focus = false): Promise<void> {
    const created = await createDoc(
      collectionName,
      list.folder ?? '',
      { ...placeholderFields(type, createInitial), ...createInitial, ...values },
      i18n.lang,
    );
    form = null;
    dataChanged();
    await router.navigate(collectionHref(withDoc(search, { id: created.id, anchor: '' })));
    // 导航之后才记：早一步的话弹窗里还是上一篇，属性面板会在那一篇的标题上全选，新文档一载入全选就没了。
    if (focus) focusField = focusFieldOf(type);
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
      <button type="button" class="button primary" disabled={configError || collection === null || createBusy} onclick={startCreate}>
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
    {:else if view.type === 'table'}
      <TableView {type} {view} {page} list={queryState} resolve={resolveTitle} onSort={sortBy} onOpen={openDoc} />

      {#if page !== null && page.items.length === 0}
        <div class="empty">
          {#if hasFilters(list)}
            <p>{messages.list.empty}</p>
            <button type="button" class="button ghost" onclick={clear}>{messages.list.clear}</button>
          {:else}
            <p>{messages.list.emptyCollection}</p>
            {#if !configError}
              <button type="button" class="button primary" disabled={createBusy} onclick={startCreate}>{messages.list.createFirst}</button>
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
      {#key view.id}
        <BoardView
          {type}
          view={view}
          base={queryState}
          {facets}
          version={dataVersion}
          resolve={resolveTitle}
          tableId={tableView?.id}
          canCreate={!configError && !createBusy}
          onOpen={openDoc}
          onCreate={createIn}
          onSort={sortBy}
          onResetSort={resetSort}
        />
      {/key}
    {/if}

    {#if opened !== null}
      <DocDialog
        id={opened.id}
        anchor={opened.anchor}
        collections={library?.collections ?? []}
        {facets}
        {focusField}
        onClose={closeDoc}
        onOpenDoc={openDoc}
        onChanged={dataChanged}
        onFocused={() => (focusField = null)}
      />
    {/if}
  {/if}
</section>

{#if form !== null && type !== null}
  <CreateDialog
    fields={form}
    title={messages.create.title(type.label)}
    initial={createInitial}
    onClose={() => (form = null)}
    onCreate={create}
  />
{/if}

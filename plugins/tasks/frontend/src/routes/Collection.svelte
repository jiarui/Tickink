<script lang="ts">
  import type { Collection, Facets, FieldValue, LibraryInfo, PageResult, TypeDef } from '../lib/api/types';
  import { fetchCollection, fetchDocs, fetchFacets, fetchTypes, createDoc } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import Banner from '../components/Banner.svelte';
  import CreateDialog from '../components/CreateDialog.svelte';
  import FilterBar from '../components/FilterBar.svelte';
  import IssueList from '../components/IssueList.svelte';
  import Pagination from '../components/Pagination.svelte';
  import TableView from '../views/TableView.svelte';
  import BoardView from '../views/BoardView.svelte';
  import ViewTabs from '../components/ViewTabs.svelte';
  import { errorText, i18n, viewIssueText } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { collectionHref, docHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { rememberCollection } from '../lib/state/prefs';
  import { refresh } from '../lib/state/refresh.svelte';
  import {
    buildSearch,
    clearFilters,
    clone,
    hasFilters,
    parseListState,
    setCondition,
    toBoardState,
    toggleValue,
    withPage,
    withSort,
    withView,
    type ConditionState,
    type ListState,
  } from '../lib/state/listState';
  import { parseViews, pickView } from '../lib/views/config';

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
  let creating = $state(false);
  let lastMetaRefresh = 0;
  let lastFacetRefresh = 0;
  let lastDocRefresh = 0;

  const messages = $derived(i18n.messages);
  const list = $derived(parseListState(search, collectionName));
  const type = $derived(types.find((item) => item.name === collection?.type) ?? null);
  const parsed = $derived(parseViews(collection?.views ?? null, type, implemented, i18n.lang));
  const view = $derived(pickView(parsed.views, collection?.defaultView ?? '', list.view));
  const board = $derived(view !== undefined && view.type === 'kanban' ? view : null);
  // 看板的列就是这个维度：进入看板后不再按它筛，排序和页码也只对表格有意义。
  const base = $derived(board === null ? list : toBoardState(list, board.groupBy));
  const configError = $derived(collection?.configError ?? false);
  const total = $derived(page?.total ?? facets?.total ?? 0);

  $effect(() => {
    const name = collectionName;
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
    const current = base;
    const which = view;
    const token = refresh.token;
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
    void router.navigate(collectionHref(buildSearch(next)), { replace });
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

  // 切视图：目标要是看板，就把只对表格有意义的状态一起去掉（docs/m4.md 2.3）。
  function viewState(id: string): ListState {
    const target = parsed.views.find((item) => item.id === id);
    const next = withView(list, id);
    return target?.type === 'kanban' ? toBoardState(next, target.groupBy) : next;
  }

  function viewHref(id: string): string {
    return collectionHref(buildSearch(viewState(id)));
  }

  function openDoc(id: string): void {
    void router.navigate(docHref(id));
  }

  async function create(fields: Record<string, FieldValue>): Promise<void> {
    const created = await createDoc(collectionName, list.folder ?? '', fields, i18n.lang);
    creating = false;
    await router.navigate(docHref(created.id));
  }
</script>

<section class="page wide">
  <header class="page-header">
    <div class="page-title">
      <h1>{collectionName}</h1>
      {#if collection}
        <span class="muted">
          {type?.label ?? collection.type}
          {#if total > 0}· {messages.list.total(formatCount(total, i18n.lang))}{/if}
        </span>
      {/if}
    </div>
    <div class="actions">
      <button type="button" class="button primary" disabled={configError || collection === null} onclick={() => (creating = true)}>
        {messages.list.newDoc}
      </button>
    </div>
  </header>

  {#if parsed.views.length > 1 && view !== undefined}
    <ViewTabs views={parsed.views} current={view.id} hrefFor={viewHref} />
  {/if}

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
    <FilterBar
      {type}
      {facets}
      {collection}
      list={base}
      hiddenField={board?.groupBy}
      onQuery={setQuery}
      onToggleTag={toggleTag}
      onToggleValue={toggleFieldValue}
      onCondition={patchCondition}
      onFolder={setFolder}
      onClear={clear}
    />

    {#if listError !== null}
      <Banner tone="error">
        <p>{errorText(listError, i18n.lang)}</p>
      </Banner>
    {/if}

    {#if view === undefined}
      <p class="muted">{messages.list.viewMissing}</p>
    {:else if view.type === 'table'}
      <TableView {type} {view} {page} list={base} onSort={sortBy} onOpen={openDoc} />

      {#if page !== null && page.items.length === 0}
        <div class="empty">
          {#if hasFilters(list)}
            <p>{messages.list.empty}</p>
            <button type="button" class="button ghost" onclick={clear}>{messages.list.clear}</button>
          {:else}
            <p>{messages.list.emptyCollection}</p>
            {#if !configError}
              <button type="button" class="button primary" onclick={() => (creating = true)}>{messages.list.createFirst}</button>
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
        <BoardView {type} view={view} {base} {facets} onOpen={openDoc} />
      {/key}
    {/if}
  {/if}
</section>

<CreateDialog open={creating} {type} onClose={() => (creating = false)} onCreate={create} />

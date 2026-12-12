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
    toggleValue,
    withPage,
    withSort,
    type ConditionState,
    type ListState,
  } from '../lib/state/listState';
  import { parseViews, pickView } from '../lib/views/config';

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
  let creating = $state(false);
  let lastMetaRefresh = 0;
  let lastListRefresh = 0;

  const messages = $derived(i18n.messages);
  const list = $derived(parseListState(search, collectionName));
  const type = $derived(types.find((item) => item.name === collection?.type) ?? null);
  const parsed = $derived(parseViews(collection?.views ?? null, type, new Set(['table']), i18n.lang));
  const view = $derived(pickView(parsed.views, collection?.defaultView ?? '', list.view));
  const configError = $derived(collection?.configError ?? false);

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

  $effect(() => {
    const current = list;
    const lang = i18n.lang;
    const token = refresh.token;
    const force = token !== lastListRefresh;
    lastListRefresh = token;
    const controller = new AbortController();
    Promise.all([fetchDocs(current, lang, force, controller.signal), fetchFacets(current, force, controller.signal)])
      .then(([loadedPage, loadedFacets]) => {
        page = loadedPage;
        facets = loadedFacets;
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
          {#if page}· {messages.list.total(formatCount(page.total, i18n.lang))}{/if}
        </span>
      {/if}
    </div>
    <div class="actions">
      <button type="button" class="button primary" disabled={configError || collection === null} onclick={() => (creating = true)}>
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
    <FilterBar
      {type}
      {facets}
      {collection}
      {list}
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
    {:else}
      <TableView {type} {view} {page} {list} onSort={sortBy} onOpen={openDoc} />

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
    {/if}
  {/if}
</section>

<CreateDialog open={creating} {type} onClose={() => (creating = false)} onCreate={create} />

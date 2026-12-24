<script lang="ts">
  import type { Collection, DocSummary, Facets, PageResult, TypeDef } from '../lib/api/types';
  import type { TitleResolver } from '../lib/format/fieldValue';
  import { hasFilters, type ListState } from '../lib/state/listState';
  import type { ViewConfig } from '../lib/views/config';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import Banner from './Banner.svelte';
  import Pagination from './Pagination.svelte';
  import TableView from '../views/TableView.svelte';
  import BoardView from '../views/BoardView.svelte';
  import TreeView from '../views/TreeView.svelte';
  import TraceView from '../views/TraceView.svelte';
  import MatrixView from '../views/MatrixView.svelte';

  let {
    view,
    type,
    page,
    list,
    queryState,
    listError,
    collection,
    collections,
    facets,
    types,
    resolve,
    version,
    opened,
    tableId,
    configError,
    onOpen,
    onCreate,
    onSort,
    onResetSort,
    onPage,
    onClear,
    onNew,
    onCreateIn,
    onCreateChild,
  }: {
    view: ViewConfig | undefined;
    type: TypeDef | null;
    page: PageResult | null;
    // 筛选判断和分页用；视图查询用 queryState，看板和树按自己的语义归一过。
    list: ListState;
    queryState: ListState;
    listError: unknown;
    collection: Collection;
    collections: Collection[];
    facets: Facets | null;
    types: TypeDef[];
    resolve?: TitleResolver;
    version: number;
    opened: string | null;
    tableId?: string;
    configError: boolean;
    onOpen: (id: string) => void;
    onCreate: (value: string | null) => void;
    onSort: (field: string) => void;
    onResetSort: () => void;
    onPage: (next: number) => void;
    onClear: () => void;
    onNew: () => void;
    onCreateIn: (folder: string, mkdir: boolean) => void;
    onCreateChild: (doc: DocSummary, folder: string) => void;
  } = $props();

  const messages = $derived(i18n.messages);
</script>

{#if listError !== null}
  <Banner tone="error">
    <p>{errorText(listError, i18n.lang)}</p>
  </Banner>
{/if}

{#if view === undefined}
  <p class="muted">{messages.list.viewMissing}</p>
{:else if view.type === 'table' || view.type === 'trace' || view.type === 'matrix'}
  {#if view.type === 'table'}
    <TableView {type} {view} {page} list={queryState} {resolve} {types} numbering={collection} {onSort} {onOpen} />
  {:else if type !== null}
    <!-- 追溯视图和矩阵视图：行是列表的一页，筛选、排序、分页同表格；空状态和分页也共用下面那两段。 -->
    {#key view.id}
      {#if view.type === 'trace'}
        <TraceView
          {type}
          {view}
          {page}
          base={queryState}
          {collections}
          {types}
          {version}
          {resolve}
          current={opened}
          {onOpen}
          {onSort}
          {onResetSort}
        />
      {:else}
        <MatrixView
          {type}
          {view}
          {page}
          base={queryState}
          {collections}
          {types}
          {version}
          {resolve}
          current={opened}
          {onOpen}
          {onSort}
          {onResetSort}
        />
      {/if}
    {/key}
  {/if}

  {#if page !== null && page.items.length === 0}
    <div class="empty">
      {#if hasFilters(list)}
        <p>{messages.list.empty}</p>
        <button type="button" class="button ghost" onclick={onClear}>{messages.list.clear}</button>
      {:else}
        <p>{messages.list.emptyCollection}</p>
        {#if !configError}
          <button type="button" class="button primary" onclick={onNew}>{messages.list.createFirst}</button>
        {/if}
      {/if}
    </div>
  {:else}
    <Pagination
      page={page?.page ?? 1}
      total={page?.total ?? 0}
      pageSize={page?.pageSize ?? 50}
      {onPage}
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
        {types}
        {version}
        {resolve}
        {tableId}
        current={opened}
        canCreate={!configError}
        {onOpen}
        {onCreateChild}
        {onCreateIn}
        {onSort}
        {onResetSort}
      />
    {/key}
  {:else}
    {#key view.id}
      <BoardView
        {type}
        {view}
        base={queryState}
        {facets}
        {types}
        {version}
        {resolve}
        numbering={collection}
        {tableId}
        canCreate={!configError}
        {onOpen}
        {onCreate}
        {onSort}
        {onResetSort}
      />
    {/key}
  {/if}
{/if}

<script lang="ts">
  import type { Collection, DocSummary, Facets, PageResult, TypeDef } from '../lib/api/types';
  import type { TitleResolver } from '../lib/format/fieldValue';
  import { buildSearch, hasFilters, type ListState } from '../lib/state/listState';
  import type { ViewConfig } from '../lib/views/config';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { collectionHref } from '../lib/router/route';
  import type { ElsewhereCondition } from '../lib/semantics/query';
  import type { Semantics } from '../lib/semantics/evaluate';
  import Banner from './Banner.svelte';
  import ChunkFailure from './ChunkFailure.svelte';
  import Pagination from './Pagination.svelte';
  import TableView from '../views/TableView.svelte';
  import BoardView from '../views/BoardView.svelte';
  import TreeView from '../views/TreeView.svelte';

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
    semantics,
    ids,
    elsewhere,
    libraryName,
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
    onMoved,
  }: {
    view: ViewConfig | undefined;
    type: TypeDef | null;
    page: PageResult | null;
    // 筛选判断、分页和写回地址栏的链接用；视图查询用 queryState（相对日期条件已经展开成区间），看板和树按自己的语义归一过。
    list: ListState;
    queryState: ListState;
    listError: unknown;
    collection: Collection;
    collections: Collection[];
    facets: Facets | null;
    types: TypeDef[];
    // 本轮的语义结论：徽章、组头的判断从这里来；还没到时是 null。
    semantics: Semantics | null;
    // 地址栏里的语义条件算出的编号集：undefined 是没有这种条件，null 是结论还没到（视图先不查），数组是算出来的。
    ids?: string[] | null;
    // 冲着别的类型去的语义条件：有它时列表是空的，空态里说明并给去处。
    elsewhere: ElsewhereCondition[];
    // 库的名字：矩阵视图导出时写进抬头。
    libraryName: string;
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
    // 树里挪动成功之后：换一版数据，各层和集合的文件夹树重取。
    onMoved: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
  // 筛选生效时在分页旁边报一声：条件留下多少篇、整个集合有多少篇。命中的数来自这一页的查询，
  // 共的数是集合信息里的文档数，不用另取。
  const hitsText = $derived(page !== null && hasFilters(list) ? messages.list.hits(page.total, collection.docCount) : null);
  // 空态里给冲着别的类型去的条件各一句：它筛的是哪些类型的文档，以及那些类型的第一个集合的链接（条件照带）。
  const elsewhereHints = $derived(
    elsewhere.map((item) => {
      const target = collections.find((candidate) => item.types.includes(candidate.type));
      return {
        key: `${item.condition.kind}:${item.condition.target}`,
        text: messages.list.semanticElsewhere(item.types.map((name) => types.find((entry) => entry.name === name)?.label ?? name)),
        collection: target?.name ?? '',
        href: target === undefined ? undefined : collectionHref(buildSearch({ ...list, collection: target.name, folder: undefined, page: 1 })),
      };
    }),
  );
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
    <TableView {type} {view} {page} list={queryState} {resolve} {types} {semantics} {onSort} {onOpen} />
  {:else if type !== null}
    <!-- 追溯视图和矩阵视图：行是列表的一页，筛选、排序、分页同表格；空状态和分页也共用下面那两段。
         这两个镜头用到才加载（追溯的索引、矩阵的模型和导出表格都不小），首次打开多等一个本地的分片，启动时少下载少编译。 -->
    {#key view.id}
      {#if view.type === 'trace'}
        {#await import('../views/TraceView.svelte') then { default: TraceView }}
        <TraceView
          {type}
          {view}
          {page}
          base={queryState}
          {collections}
          {types}
          {semantics}
          {version}
          {resolve}
          current={opened}
          {onOpen}
          {onSort}
          {onResetSort}
        />
        {:catch problem}
        <ChunkFailure {problem} />
        {/await}
      {:else}
        {#await import('../views/MatrixView.svelte') then { default: MatrixView }}
        <MatrixView
          {type}
          {view}
          {page}
          base={queryState}
          {collections}
          {types}
          {semantics}
          {libraryName}
          {version}
          {resolve}
          current={opened}
          {onOpen}
          {onSort}
          {onResetSort}
        />
        {:catch problem}
        <ChunkFailure {problem} />
        {/await}
      {/if}
    {/key}
  {/if}

  {#if page !== null && page.items.length === 0}
    <div class="empty">
      {#if elsewhereHints.length > 0}
        <!-- 语义条件冲着别的类型的文档去：这一页本来就是空的，说清它筛的是谁，并给过去的路。 -->
        {#each elsewhereHints as hint (hint.key)}
          <p>
            {hint.text}
            {#if hint.href !== undefined}<a href={hint.href}>{hint.collection}</a>{/if}
          </p>
        {/each}
        <button type="button" class="button ghost" onclick={onClear}>{messages.list.clear}</button>
      {:else if hasFilters(list)}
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
    {#if hitsText !== null}
      <p class="list-hits">{hitsText}</p>
    {/if}
  {/if}
{:else if type !== null}
  {#if view.type === 'tree'}
    {#key view.id}
      <TreeView
        {type}
        {view}
        base={queryState}
        {list}
        {collection}
        {types}
        {ids}
        {version}
        {resolve}
        {tableId}
        current={opened}
        canCreate={!configError}
        {onOpen}
        {onCreateChild}
        {onCreateIn}
        {onMoved}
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
        {list}
        {facets}
        {collections}
        {types}
        {semantics}
        {ids}
        {version}
        {resolve}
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

<script lang="ts">
  import { untrack, type Snippet } from 'svelte';
  import type { Collection, DocSummary, Facets, FieldValue, LibraryInfo, PageResult, TypeDef } from '../lib/api/types';
  import { fetchCollection, fetchDocs, fetchFacets, fetchTypes } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import CollectionAlerts from './CollectionAlerts.svelte';
  import CollectionHeader from './CollectionHeader.svelte';
  import CollectionToolbar from './CollectionToolbar.svelte';
  import CollectionViews from './CollectionViews.svelte';
  import DocDialog from './DocDialog.svelte';
  import { i18n } from '../lib/i18n/index.svelte';
  import { collectionHref, docOf, draftOpen, homeListHref, withDoc, withDraft } from '../lib/router/route';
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
    expandRelative,
    parseListState,
    removeFilter,
    setCondition,
    toBoardState,
    toTreeState,
    toggleRelative,
    toggleSemantic,
    toggleValue,
    withDefaultSort,
    withPage,
    withSort,
    withView,
    withoutSort,
    type ConditionState,
    type ListState,
    type RelativeCondition,
    type SemanticCondition,
  } from '../lib/state/listState';
  import { effectiveTypes, derivedTableView, withDerivedTable } from '../lib/list/scope';
  import { today } from '../lib/due/clock.svelte';
  import { implementedViews, parseViews, pickView, tableViewOf } from '../lib/views/config';
  import { focusFieldOf } from '../lib/state/create';
  import { initialForCreate } from '../lib/state/draft';
  import { requestDraft } from '../lib/state/draftRequest';
  import { buildContextInitial } from '../lib/refs/context';
  import type { ElsewhereCondition } from '../lib/semantics/query';
  import { semanticQuery } from '../lib/semantics/query';
  import { semanticStore } from '../lib/semantics/store.svelte';

  let {
    library,
    collection: collectionName,
    search,
    header,
  }: {
    library: LibraryInfo | null;
    // 范围：一个集合的名字；不写是全库。页面自己不设默认值，由路由决定给什么。
    collection?: string;
    search: string;
    // 全库的范围上页头由用它的页面给（参数是命中总数）；有集合时用自己的页头。
    header?: Snippet<[number]>;
  } = $props();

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

  const messages = $derived(i18n.messages);
  // props 是 getter：在派生值和效应里直接读它们，等于依赖整个路由对象，每次导航都会重算，哪怕值没变。
  // 这两个派生值只是字符串，值不变就不往下传。
  const listCollection = $derived(collectionName);
  // 开关文档只改地址栏里的 doc 参数，不算筛选变了：先把它摘掉再解析，
  // 否则每次开弹窗各列都会重新取数，卡片先清空再重建。
  const listSearch = $derived(withDraft(withDoc(search, null), false));
  const list = $derived(parseListState(listSearch));
  const type = $derived(types.find((item) => item.name === collection?.type) ?? null);
  const noCollections: Pick<Collection, 'name' | 'type'>[] = [];
  // 本轮的语义结论。地址栏里的语义条件在它上面算出一个编号集，随每一页和聚合的查询发出去；换了轮（保存、
  // 重新读取）结论对象换了，编号集重算，列表跟着重取。没有语义条件时 ids 是 undefined，各处照常走地址栏参数。
  // 全库的范围上没有“冲着别的类型去”这回事，编号集来自哪里就列哪里。
  const semantics = $derived(semanticStore.semantics);
  const semantic = $derived(semanticQuery(semantics, list.semantic, collection?.type ?? null));
  // ids 是 undefined 时各轮之间相等，不带语义条件的列表不会因为换轮而重取。
  const ids = $derived(semantic.ids);
  const noElsewhere: ElsewhereCondition[] = [];
  const elsewhere = $derived(semantic.elsewhere.length === 0 ? noElsewhere : semantic.elsewhere);
  // 范围里还有文档可能命中的类型：列、筛选行、能不能排都按它们推。
  const scope = $derived(effectiveTypes(list, library?.collections ?? noCollections, types, semantics));
  // 矩阵视图的 link 写在别的类型上，校验它要全部的类型。
  const parsed = $derived(parseViews(collection?.views ?? null, type, implementedViews, i18n.lang, types));
  // 可用的视图：有集合是配置里的（缺表格就追加一个推出来的），全库只有推出来的那一个。
  const views = $derived(collection === null ? [derivedTableView(scope, messages.home.tableView)] : withDerivedTable(parsed.views, type, messages.list.tableView));
  const view = $derived(pickView(views, collection?.defaultView ?? '', list.view));
  const board = $derived(view !== undefined && view.type === 'kanban' ? view : null);
  const tree = $derived(view !== undefined && view.type === 'tree' ? view : null);
  // 看板的“在表格中查看”落到配置里的第一个表格视图。看板只拿到自己这一个视图，别的视图叫什么得由这里给。
  const tableView = $derived(tableViewOf(views));
  // 看板的列就是这个维度：进入看板后不再按它筛，页码也只对表格有意义。
  // 树按文件夹分层，进入树后不按文件夹筛。
  const base = $derived(board !== null ? toBoardState(list, board.groupBy) : tree !== null ? toTreeState(list) : list);
  // 地址栏里的相对日期关键字（逾期、7 天内……）在这里按今天的日期换成区间。发出去的查询用它，写回地址栏的链接
  //（看板和树里“在表格中查看”）仍用 base：链接里留着关键字，放上几天打开还是同一个意思。
  const expanded = $derived(expandRelative(base, today.value));
  // 真正发出去的排序：地址栏里有就用它，没有就用视图配置里的默认排序。
  const queryState = $derived(withDefaultSort(expanded, view?.sort ?? []));
  const configError = $derived(collection?.configError ?? false);
  const total = $derived(page?.total ?? facets?.total ?? 0);
  // 命中计数里的“共”：范围里所有集合的文档数之和。
  const whole = $derived(
    (library?.collections ?? [])
      .filter((item) => list.collection === undefined || item.name === list.collection)
      .reduce((sum, item) => sum + item.docCount, 0),
  );
  // 开在这个页面上的文档。
  const opened = $derived(docOf(search));
  const drafting = $derived(draftOpen(search));
  // 单个 ref 字段指向的类型，一个字段可以指向好几个。候选值取回来后，表格、卡片和筛选片就能把编号换成标题。
  // 全库的范围上范围里的每个类型都算。
  const refTargets = $derived([
    ...new Set(scope.flatMap((item) => item.fields.filter((field) => field.type === 'ref').flatMap((field) => field.of ?? []))),
  ]);
  // 拼查询时的上下文：全库的范围上，展开和语义条件隐含的类型写进 scope。
  const queryContext = $derived.by(() => ({ types, semantics }));

  $effect(() => {
    const name = listCollection;
    const lang = i18n.lang;
    // “重新读取”等锚点落定再跟着取：不带 refresh=1，读刚扫出来的那份快照。
    void refresh.settled;
    const controller = new AbortController();
    loading = true;
    // 全库的范围没有集合可取。
    const loadedCollection = name === undefined ? Promise.resolve(null) : fetchCollection(name, false, controller.signal);
    Promise.all([loadedCollection, fetchTypes(lang, false, controller.signal)])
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

  // 看板的列计数也来自这份聚合，所以两种视图都取；条件用展开过的，和列查询保持一致。带语义条件时走编号集查询。
  $effect(() => {
    // 集合还没读到时 base 还不知道要按哪个维度归一（看板的 groupBy 在集合配置里），先不取。
    if (collection === null && listCollection !== undefined) return;
    const current = expanded;
    const wanted = ids;
    const context = queryContext;
    void refresh.settled;
    void dataVersion;
    // 语义条件还没算出编号集：等结论到了这个效应重跑，手里那份聚合先留着。
    if (wanted === null) return;
    const controller = new AbortController();
    fetchFacets(current, false, controller.signal, wanted, context)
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
    const wanted = ids;
    void refresh.settled;
    void dataVersion;
    if (which === undefined || (which.type !== 'table' && which.type !== 'trace' && which.type !== 'matrix')) {
      page = null;
      listError = null;
      return;
    }
    // 语义条件还没算出编号集：同上，先不查。
    if (wanted === null) {
      page = null;
      return;
    }
    const lang = i18n.lang;
    const context = queryContext;
    const controller = new AbortController();
    fetchDocs(current, lang, false, controller.signal, undefined, wanted, context)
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
  // 只重取集合，不重取类型；取失败就沿用手里那一份。全库的范围没有集合可重取。
  $effect(() => {
    void dataVersion;
    const name = listCollection;
    if (name === undefined || untrack(() => collection) === null) return;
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
    if (opened === null && !drafting) focusField = null;
  });

  // 改一个维度就是一次导航：地址由列表状态拼，写了集合是集合页，没写是首页的表格视图（全库只有那一个视图，地址里写明）。
  // doc 是路由层的参数，拼在查询串上。
  function apply(next: ListState, replace = false): void {
    const search = withDoc(buildSearch(next.collection === undefined ? { ...next, view: 'table' } : next), opened);
    const target = next.collection === undefined ? homeListHref(search) : collectionHref(search);
    void router.navigate(target, { replace });
  }

  // 全库的范围上点了某个集合：范围换成它，进它配置的默认视图；筛选和排序照带，子文件夹没有意义去掉，页码回到第一页。
  function pickCollection(name: string): void {
    const next = clone(list);
    next.collection = name;
    next.view = undefined;
    next.folder = undefined;
    next.page = 1;
    apply(next);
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

  function toggleSemanticFilter(condition: SemanticCondition): void {
    apply(withPage(toggleSemantic(list, condition), 1));
  }

  function toggleRelativeFilter(condition: RelativeCondition): void {
    apply(toggleRelative(list, condition));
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
    const target = views.find((item) => item.id === id);
    const next = withView(list, id);
    if (target?.type === 'kanban') return toBoardState(next, target.groupBy);
    if (target?.type === 'tree') return toTreeState(next);
    return next;
  }

  function viewHref(id: string): string {
    const next = viewState(id);
    return next.collection === undefined ? homeListHref(buildSearch(next)) : collectionHref(buildSearch(next));
  }

  // 这个页面的地址：有集合是集合页，没有是首页的表格视图。doc 和 draft 是路由层的参数，原样留在查询串里。
  function pageHref(search: string): string {
    return collectionName === undefined ? homeListHref(search) : collectionHref(search);
  }

  // 文档开在列表页上：地址多一个 doc 参数，压一条历史，后退就关。
  function openDoc(id: string, anchor = ''): void {
    void router.navigate(pageHref(withDoc(search, { id, anchor })));
  }

  function closeDoc(): void {
    // 用 replace：关掉之后按后退不该又把这篇打开。
    void router.navigate(pageHref(withDraft(withDoc(search, null), false)), { replace: true });
  }

  function dataChanged(typeName?: string): void {
    dataVersion += 1;
    // 指向被保存那篇的类型的 ref 字段在别的集合页上也有：它们的候选值要跟着重取。弹窗里的文档可能来自别的
    // 集合（从追溯面板点开的），按它自己的类型作废，不按页面所在集合的类型猜。
    refOptions.invalidate(typeName ?? collection?.type ?? '');
  }

  // 新建先开一篇草稿：什么都不写盘，在弹窗里填，点“保存”才建文件（lib/state/draft.ts）。
  // initial 是一打开就带着的字段值里发起的地方明确给的：从看板的某一列新建时是这一列的取值，树里“新建子项”时是
  // 上级的上下文引用。列表上正好按一个引用值筛着时，那个值也带进去（lib/state/draft.ts 的 initialForCreate），
  // 明确给的更具体，同名时盖过它。
  // target 不写就放进正在浏览的子文件夹；写了就是指定的文件夹，mkdir 表示它还不存在、保存时先建（给一篇文档新建子项）。
  function openDraft(initial: Record<string, FieldValue>, target?: { folder: string; mkdir: boolean }): void {
    requestDraft({
      collection: collectionName ?? '',
      folder: target?.folder ?? list.folder ?? '',
      initial: initialForCreate(type, base, initial),
      mkdir: target?.mkdir ?? false,
    });
    // 草稿打开之后把焦点交给类型里声明的那个字段。这时弹窗里可能还是上一篇，弹窗自己会等草稿拼出来。
    focusField = focusFieldOf(type);
    void router.navigate(pageHref(withDraft(search, true)));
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
      collectionHref(withDraft(buildSearch(parseListState('?col=' + encodeURIComponent(target.collection))), true)),
    );
  }

  // 草稿保存成了：后面的列表和候选值重取，地址换成新文档。用 replace：关掉之后按后退不该又回到草稿。
  async function draftSaved(id: string): Promise<void> {
    dataChanged();
    await router.navigate(pageHref(withDoc(search, { id, anchor: '' })), { replace: true });
  }

  // 树里给一篇文档新建子项：草稿放进以它编号命名的文件夹，带着它的上下文引用。
  function createChild(doc: DocSummary, folder: string): void {
    if (type === null) return;
    openDraft(buildContextInitial({ type, fields: doc.fields }, type, {}), { folder, mkdir: true });
  }
</script>

<section class="page wide collection">
  <!-- 页头：有集合是集合自己的（类型标签、篇数、新建）；全库由用它的页面给。 -->
  {#if header !== undefined}
    {@render header(total)}
  {:else}
    <CollectionHeader name={collectionName ?? ''} {collection} {type} {total} {configError} onNew={() => openDraft({})} />
  {/if}

  {#if collectionName !== undefined}
    <CollectionAlerts {error} {collection} viewIssues={parsed.issues} onRetry={() => refresh.bump()} />
  {/if}

  {#if collectionName !== undefined && collection === null}
    {#if loading}<p class="muted">{messages.list.loading}</p>{/if}
  {:else}
    <CollectionToolbar
      {views}
      {view}
      {scope}
      {types}
      {facets}
      collection={collection ?? undefined}
      libraryCollections={library?.collections}
      list={base}
      hiddenField={board?.groupBy}
      hideFolder={tree !== null}
      resolve={resolveTitle}
      {viewHref}
      onQuery={setQuery}
      onToggleTag={toggleTag}
      onToggleValue={toggleFieldValue}
      onCondition={patchCondition}
      onFolder={setFolder}
      onRemove={removeOne}
      onToggleSemantic={toggleSemanticFilter}
      onToggleRelative={toggleRelativeFilter}
      onCollection={collectionName === undefined ? pickCollection : undefined}
      onClear={clear}
    />

    <CollectionViews
      {view}
      {type}
      {scope}
      {page}
      {list}
      {queryState}
      {listError}
      collection={collection ?? undefined}
      {whole}
      collections={library?.collections ?? []}
      {facets}
      {types}
      {semantics}
      {ids}
      {elsewhere}
      libraryName={library?.name ?? ''}
      resolve={resolveTitle}
      version={dataVersion}
      opened={opened?.id ?? null}
      tableId={tableView?.id}
      {configError}
      onOpen={openDoc}
      onCreate={createIn}
      onSort={sortBy}
      onResetSort={resetSort}
      onPage={(next) => apply(withPage(list, next))}
      onClear={clear}
      onNew={() => openDraft({})}
      onCreateIn={(folder, mkdir) => openDraft({}, { folder, mkdir })}
      onCreateChild={createChild}
      onMoved={dataChanged}
    />

    {#if opened !== null || drafting}
      <DocDialog
        id={opened?.id ?? ''}
        draft={drafting}
        draftCollection={collection?.name ?? ''}
        draftType={collection?.type ?? ''}
        draftFolder={list.folder ?? ''}
        anchor={opened?.anchor ?? ''}
        libraryName={library?.name ?? 'TickInk'}
        collections={library?.collections ?? []}
        {types}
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

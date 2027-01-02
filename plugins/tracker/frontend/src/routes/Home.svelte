<script lang="ts">
  import type { Collection, Facets, LibraryInfo, TypeDef } from '../lib/api/types';
  import { fetchFacets, fetchTypes } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { cardDistribution, cardDue, dueFieldOf, homeListState } from '../lib/home/distribution';
  import { expandRelative, hasFilters, parseListState } from '../lib/state/listState';
  import { today } from '../lib/due/clock.svelte';
  import { collectionHref, homeListHref, settingsHref, withDoc, withDraft, withView } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { docErrorCount, hasErrorIssue } from '../lib/settings/issues';
  import { refresh } from '../lib/state/refresh.svelte';
  import { focusFieldOf } from '../lib/state/create';
  import { requestDraft } from '../lib/state/draftRequest';
  import { lifecycleFieldOf } from '../lib/semantics/declare';
  import Banner from '../components/Banner.svelte';
  import CollectionDialog from '../components/CollectionDialog.svelte';
  import IssueList from '../components/IssueList.svelte';
  import ListPage from '../components/ListPage.svelte';
  import ViewTabs from '../components/ViewTabs.svelte';

  // 首页是拥有跨集合能力的那一页：两个视图。「集合」是每个集合一张卡片（地址里不带 view），「全部文档」是全库的表格
  // （view=table）。search 是列表状态：表格视图的筛选、排序、分页和打开的文档都在里面。
  let { library, search = '' }: { library: LibraryInfo | null; search?: string } = $props();
  const messages = $derived(i18n.messages);

  // 地址栏里带着列表的键（筛选、排序、页码）而没有 view 时是表格视图：卡片视图显示不出那些条件，地址栏里不能留着看不见的东西。
  // 这时把 view=table 补上（replaceState）。
  const listState = $derived(parseListState(withDraft(withDoc(search, null), false)));
  const requestedView = $derived(new URLSearchParams(search).get('view'));
  const tableView = $derived(
    requestedView === 'table' || (requestedView === null && (hasFilters(listState) || listState.sort.length > 0 || listState.page > 1)),
  );

  $effect(() => {
    if (tableView && requestedView !== 'table') void router.navigate(homeListHref(withView(search, 'table')), { replace: true });
  });

  const tabs = $derived([
    { id: 'collections', name: messages.home.title, type: 'cards' },
    { id: 'table', name: messages.home.tableView, type: 'table' },
  ]);

  // 切到表格视图条件照带；切回卡片就什么条件都不带，卡片不是列表。
  function tabHref(id: string): string {
    return id === 'table' ? homeListHref(withView(search, 'table')) : homeListHref('');
  }

  // 新建集合的小窗。
  let creating = $state(false);
  let types = $state<TypeDef[]>([]);
  let typesError = $state<unknown>(null);

  // 类型：卡片上“新建”的文字是“新建”加类型的标签（新建项目、新建任务），新建集合的表单里也要选类型。
  // 标签来自类型文件，呈现自己不认识哪个类型叫什么。读不到时卡片上退回类型的名字。
  $effect(() => {
    if (library === null) return;
    const lang = i18n.lang;
    // “重新读取”等锚点落定再跟着取：不带 refresh=1，读刚扫出来的那份快照。
    void refresh.settled;
    const controller = new AbortController();
    fetchTypes(lang, false, controller.signal)
      .then((loaded) => {
        types = loaded;
        typesError = null;
      })
      .catch((problem) => {
        if (!isAbort(problem)) typesError = problem;
      });
    return () => controller.abort();
  });

  // 卡片上的分布：每个集合一份聚合，按集合名存。没有的那一张（还没到、取失败，或者本来就不取）就没有分布。
  let facetsByName = $state<Record<string, Facets>>({});
  // 卡片上的截止提醒：有截止字段的集合各两份带条件的聚合（逾期的、7 天内到期的）。哪一份没到就没有哪一枚。
  let dueByName = $state<Record<string, Partial<Record<'overdue' | 'week', Facets>>>>({});

  // 要取分布的集合：没有配置错误、有文档，并且类型声明了生命周期字段（分布看的就是它）。收成一个字符串：
  // 类型重取回来（换了语言，或者点了“重新读取”之后的第二次）而名单没变时，下面的效应就不重跑。
  // 集合名是文件夹名，不会含 NUL。
  const facetTargets = $derived(
    library !== null && types.length > 0
      ? library.collections
          .filter(
            (collection) =>
              !collection.configError &&
              collection.docCount > 0 &&
              lifecycleFieldOf(types.find((item) => item.name === collection.type) ?? null) !== undefined,
          )
          .map((collection) => collection.name)
          .join('\u0000')
      : '',
  );

  // 要取截止提醒的集合和它看着的截止字段：上面名单里类型声明了截止字段的那些。同样收成一个字符串。
  const dueTargets = $derived.by(() => {
    if (library === null || types.length === 0 || facetTargets === '') return '';
    const pairs: [string, string][] = [];
    for (const name of facetTargets.split('\u0000')) {
      const typeName = library.collections.find((item) => item.name === name)?.type;
      const field = dueFieldOf(types.find((item) => item.name === typeName) ?? null);
      if (field !== undefined) pairs.push([name, field.name]);
    }
    return JSON.stringify(pairs);
  });

  // 每张卡片：集合和它生命周期字段的分布，加上截止提醒。取不到时分布是 null、提醒是空的，卡片上就不画。
  const cards = $derived(
    library === null
      ? []
      : library.collections.map((collection) => {
          const type = types.find((item) => item.name === collection.type) ?? null;
          const due = dueByName[collection.name];
          return {
            collection,
            distribution: cardDistribution(collection, type, facetsByName[collection.name], types, i18n.lang),
            due: cardDue(collection, type, due?.overdue, due?.week, types, i18n.lang),
          };
        }),
  );

  // 库换了（App 每次点了“重新读取”都重取库信息，回来时快照就是刚扫过的）或者要取的集合名单变了就重取，旧的先清掉。
  // 聚合请求不带 refresh=1：引擎对每个带它的请求都从头重扫一遍，互不合并，十几个集合就是十几遍；不带时两秒内
  // 沿用同一份快照，库信息回来时那份就是新的。这样卡片上的文档数和分布也出自同一份快照。
  // 一个请求失败只是那张卡片没有分布，不弹错误：分布是顺手看的，不该挡住首页。
  $effect(() => {
    if (library === null) return;
    const names = facetTargets === '' ? [] : facetTargets.split('\u0000');
    facetsByName = {};
    if (names.length === 0) return;
    const controller = new AbortController();
    for (const name of names) {
      fetchFacets(homeListState(name), false, controller.signal)
        .then((loaded) => {
          // 作废了的请求回来了也不写：它那一轮已经过去了。
          if (!controller.signal.aborted) facetsByName[name] = loaded;
        })
        .catch(() => {
          // 取失败的那一张卡片没有分布。
        });
    }
    return () => controller.abort();
  });

  // 截止提醒：每个有截止字段的集合两份带条件的聚合（逾期的、7 天内到期的），条件按今天的日期展开；一个请求失败
  // 只是那枚提醒不出来。过午夜 today 换了，条件跟着重取。
  $effect(() => {
    const pairs = dueTargets === '' ? [] : (JSON.parse(dueTargets) as [string, string][]);
    dueByName = {};
    if (pairs.length === 0) return;
    const day = today.value;
    const controller = new AbortController();
    for (const [name, field] of pairs) {
      for (const kind of ['overdue', 'week'] as const) {
        fetchFacets(expandRelative(homeListState(name, [], [{ kind, field }]), day), false, controller.signal)
          .then((loaded) => {
            // 作废了的请求回来了也不写：它那一轮已经过去了。
            if (!controller.signal.aborted) dueByName[name] = { ...dueByName[name], [kind]: loaded };
          })
          .catch(() => {
            // 取失败的那一枚提醒不出来。
          });
      }
    }
    return () => controller.abort();
  });

  function open(event: MouseEvent, name: string): void {
    event.preventDefault();
    void router.navigate(collectionHref('?col=' + encodeURIComponent(name)));
  }

  // 分布里的每一枚都落到那个集合的表格：和主链接一样走路由，不开整页。
  function openTable(event: MouseEvent, href: string): void {
    event.preventDefault();
    void router.navigate(href);
  }

  function goSettingsPage(event: MouseEvent): void {
    event.preventDefault();
    void router.navigate(settingsHref());
  }

  const hasDocErrors = $derived(docErrorCount(library?.collections ?? []) > 0);

  // 建成了：库信息重取，新集合才会出现在首页上；然后打开它。
  function created(name: string): void {
    creating = false;
    refresh.bump();
    void router.navigate(collectionHref('?col=' + encodeURIComponent(name)));
  }

  function typeLabel(name: string): string {
    return types.find((item) => item.name === name)?.label ?? name;
  }

  // 卡片上的“新建”：到那个集合的页面上开一篇草稿，保存才建，和集合页的“新建”是同一条路。
  // 初值和焦点的请求由草稿通道带过去：集合页是换过去的新页面，手里还没有焦点请求。
  function createIn(collection: Collection): void {
    requestDraft({
      collection: collection.name,
      folder: '',
      initial: {},
      mkdir: false,
      focus: focusFieldOf(types.find((item) => item.name === collection.type) ?? null),
    });
    void router.navigate(collectionHref(withDraft('?col=' + encodeURIComponent(collection.name), true)));
  }
</script>

{#snippet pageHeader(title: string, count: number)}
  <header class="page-header">
    <div class="page-title">
      <h1>{title}</h1>
      {#if library}<span class="muted">{messages.home.count(count)}</span>{/if}
    </div>
    {#if library !== null}
      <div class="actions">
        <button type="button" class="button primary" onclick={() => (creating = true)}>{messages.newCollection.title}</button>
      </div>
    {/if}
  </header>

  {#if library}<p class="home-path">{library.path}</p>{/if}
{/snippet}

{#snippet libraryAlerts()}
  {#if creating && typesError !== null}
    <Banner tone="error" title={messages.newCollection.noTypes}>
      <p>{errorText(typesError, i18n.lang)}</p>
    </Banner>
  {/if}
  {#if library !== null}
    {#if library.issues.length > 0}
      <Banner tone={hasErrorIssue(library.issues) ? 'error' : 'warning'} title={messages.home.problems}>
        <IssueList issues={library.issues} lang={i18n.lang} />
        <p><a href={settingsHref()} onclick={goSettingsPage}>{messages.home.openIssues}</a></p>
      </Banner>
    {:else if hasDocErrors}
      <Banner tone="error" title={messages.settings.issueSummary.docsTitle}>
        <p><a href={settingsHref()} onclick={goSettingsPage}>{messages.home.openIssues}</a></p>
      </Banner>
    {/if}
  {/if}
{/snippet}

<!-- 表格视图：列表页自己管筛选、表格和弹窗，页头、横幅和页签由这里给进它的页头位置。 -->
{#if tableView}
  <ListPage {library} {search}>
    {#snippet header(total)}
      {@render pageHeader(messages.home.tableView, total)}
      {@render libraryAlerts()}
      <ViewTabs views={tabs} current="table" hrefFor={tabHref} />
    {/snippet}
  </ListPage>
{:else}
  <section class="page">
    {@render pageHeader(messages.home.title, library?.collections.reduce((sum, item) => sum + item.docCount, 0) ?? 0)}
    {@render libraryAlerts()}
    <ViewTabs views={tabs} current="collections" hrefFor={tabHref} />

    {#if library === null}
      <p class="muted">{messages.home.missing}</p>
    {:else}
    {#if library.collections.length === 0}
      <div class="empty">
        <p>{messages.home.empty}</p>
        <code>tickink init {library.path}</code>
      </div>
    {:else}
      <div class="cards">
        {#each cards as card (card.collection.name)}
          {@const collection = card.collection}
          <!-- 卡片的主体是进集合的链接，角上是到那个集合新建一篇的入口。两个都能点，所以卡片本身不是链接。 -->
          <div class="card">
            <a class="card-link" href={collectionHref('?col=' + encodeURIComponent(collection.name))} onclick={(event) => open(event, collection.name)}>
              <span class="card-name">{typeLabel(collection.type)}</span>
              <span class="card-meta">{messages.home.count(collection.docCount)}</span>
              <span class="card-type">{collection.name}</span>
              {#if collection.configError}
                <span class="badge error">{messages.home.configError}</span>
              {/if}
            </a>
            <!-- 分布另起一行，在主链接外面：链接里不能套链接。每一枚都进那个集合的表格，带着“等于这个取值”的条件；
                 没有表格视图时只是徽章。作废的取值不各列一枚，另给“作废 N”，悬停写明是哪些取值。 -->
            {#if card.distribution !== null}
              {@const distribution = card.distribution}
              <span class="card-distribution">
                {#each distribution.values as hit (hit.value)}
                  {@const href = hit.href}
                  {#if href !== undefined}
                    <a class="badge enum" href={href} onclick={(event) => openTable(event, href)}>{hit.label} {formatCount(hit.hits, i18n.lang)}</a>
                  {:else}
                    <span class="badge enum">{hit.label} {formatCount(hit.hits, i18n.lang)}</span>
                  {/if}
                {/each}
                {#if distribution.dropped !== null}
                  {@const dropped = distribution.dropped}
                  {@const href = dropped.href}
                  {#if href !== undefined}
                    <a class="badge enum trace-dropped" href={href} title={dropped.label} onclick={(event) => openTable(event, href)}>{messages.doc.trace.dropped(dropped.hits)}</a>
                  {:else}
                    <span class="badge enum trace-dropped" title={dropped.label}>{messages.doc.trace.dropped(dropped.hits)}</span>
                  {/if}
                {/if}
              </span>
            {/if}
            <!-- 截止提醒也另起一行：逾期的用提醒色，7 天内到期的中性；点进去带的是关键字，不是展开后的日期。 -->
            {#if card.due.length > 0}
              <span class="card-distribution">
                {#each card.due as due (due.kind)}
                  {@const href = due.href}
                  {@const text = due.kind === 'overdue' ? messages.home.dueOverdue(due.hits) : messages.home.dueWeek(due.hits)}
                  {#if href !== undefined}
                    <a class="badge {due.kind === 'overdue' ? 'error' : 'enum'}" href={href} onclick={(event) => openTable(event, href)}>{text}</a>
                  {:else}
                    <span class="badge {due.kind === 'overdue' ? 'error' : 'enum'}">{text}</span>
                  {/if}
                {/each}
              </span>
            {/if}
            {#if !collection.configError}
              <button type="button" class="button ghost small card-create" onclick={() => createIn(collection)}>
                + {messages.home.create(typeLabel(collection.type))}
              </button>
            {/if}
          </div>
        {/each}
      </div>
    {/if}
    {/if}
  </section>
{/if}

{#if creating}
  <CollectionDialog types={types.filter((item) => item.valid)} onClose={() => (creating = false)} onCreated={created} />
{/if}

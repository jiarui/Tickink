<script lang="ts">
  import Banner from './components/Banner.svelte';
  import ChunkFailure from './components/ChunkFailure.svelte';
  import Palette from './components/Palette.svelte';
  import TopBar from './components/TopBar.svelte';
  import { fetchLibrary } from './lib/api/queries';
  import { isAbort } from './lib/api/client';
  import type { LibraryInfo } from './lib/api/types';
  import { errorText, i18n } from './lib/i18n/index.svelte';
  import { docErrorCount, hasErrorIssue } from './lib/settings/issues';
  import { collectionHref, docOf, draftOpen, homeHref } from './lib/router/route';
  import { router } from './lib/router/router.svelte';
  import { lastCollection } from './lib/state/prefs';
  import { viewPrefs } from './lib/state/viewPrefs.svelte';
  import { refresh } from './lib/state/refresh.svelte';
  import { semanticStore } from './lib/semantics/store.svelte';
  import CollectionPage from './routes/Collection.svelte';
  import DocRedirect from './routes/DocRedirect.svelte';
  import Home from './routes/Home.svelte';
  import NotFound from './routes/NotFound.svelte';

  let library = $state<LibraryInfo | null>(null);
  let loadError = $state<unknown>(null);
  let loading = $state(true);
  let lastRefresh = 0;
  const noCollections: LibraryInfo['collections'] = [];

  const route = $derived(router.route);
  const messages = $derived(i18n.messages);

  // 全库只有这一次取数盯着 refresh.token：它带 refresh=1 重扫，做完（成败都算）才宣布这一轮落定，
  // 其余的取数等落定再不带 refresh=1 地跟上来。被新一轮顶掉的旧请求不算数，新一轮由它自己宣布。
  $effect(() => {
    const token = refresh.token;
    const force = token !== lastRefresh;
    lastRefresh = token;
    const controller = new AbortController();
    loading = true;
    fetchLibrary(force, controller.signal)
      .then((info) => {
        library = info;
        loadError = null;
      })
      .catch((problem) => {
        if (isAbort(problem)) return;
        loadError = problem;
        library = null;
      })
      .finally(() => {
        if (!controller.signal.aborted) loading = false;
        if (refresh.token === token) refresh.settle();
      });
    return () => controller.abort();
  });

  // 语义结论：启动时取一次，“重新读取”等锚点落定再跟着取，不带强制重扫。保存、删除这些换轮的地方各自调 semanticStore。
  $effect(() => {
    void refresh.settled;
    void semanticStore.load(false);
  });

  // 界面偏好按库分命名存：库信息回来了才知道路径，换库时换一份。
  $effect(() => {
    if (library !== null) viewPrefs.setLibrary(library.path);
  });

  // 顶栏的角标：配置里有错误，或者有带错误的文档。后者读库信息里每个集合的计数，不在启动时翻全库的问题文档；
  // 清单在设置页里打开时才取。
  const hasGlobalIssueErrors = $derived(
    hasErrorIssue(library?.issues ?? []) || docErrorCount(library?.collections ?? noCollections) > 0,
  );

  // 入口：跳到上次访问的集合，它不在了就去首页。
  $effect(() => {
    if (route.kind !== 'entry' || library === null) return;
    const remembered = lastCollection(library.path);
    const exists = remembered !== null && library.collections.some((collection) => collection.name === remembered);
    const target = exists ? collectionHref('?col=' + encodeURIComponent(remembered)) : homeHref();
    void router.navigate(target, { replace: true });
  });

  $effect(() => {
    const name = library?.name ?? 'TickInk';
    // 文档开在列表页上（集合页或首页的表格视图）时标题由弹窗写：只有它知道文档的标题。
    if ((route.kind === 'collection' || route.kind === 'home') && docOf(route.search) !== null) return;
    if (route.kind === 'collection' && draftOpen(route.search)) return;
    const page =
      route.kind === 'home'
        ? messages.nav.home
        : route.kind === 'settings'
          ? messages.settings.title
          : route.kind === 'collection'
            ? route.collection
            : '';
    document.title = page === '' ? name : page + ' · ' + name;
  });
</script>

<div class="app">
  <TopBar {library} {route} settingsError={hasGlobalIssueErrors} />

  <!-- Ctrl/⌘+K 的命令面板：挂在应用层，各个页面它都够得着。 -->
  <Palette {library} />

  <main class="main">
    {#if loadError !== null && library === null}
      <div class="page">
        <Banner tone="error" title={messages.app.unexpected}>
          <p>{errorText(loadError, i18n.lang)}</p>
          <button type="button" class="button" onclick={() => refresh.bump()}>{messages.app.retry}</button>
        </Banner>
      </div>
    {:else if route.kind === 'home'}
      <Home {library} search={route.search} />
    {:else if route.kind === 'settings'}
      <!-- 设置页用到才加载：它带着整套种子的对照表，启动时不必下载和编译。分片取不到要说出原因并给出路，不能空白。 -->
      {#await import('./routes/Settings.svelte') then { default: Settings }}
        <Settings {library} />
      {:catch problem}
        <div class="page">
          <ChunkFailure {problem} />
        </div>
      {/await}
    {:else if route.kind === 'collection'}
      <CollectionPage {library} collection={route.collection} search={route.search} />
    {:else if route.kind === 'doc'}
      <DocRedirect id={route.id} anchor={route.anchor} />
    {:else if route.kind === 'notFound'}
      <NotFound />
    {:else if loading}
      <p class="page muted">{messages.app.loading}</p>
    {/if}
  </main>
</div>

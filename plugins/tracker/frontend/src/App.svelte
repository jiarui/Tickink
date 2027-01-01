<script lang="ts">
  import Banner from './components/Banner.svelte';
  import Palette from './components/Palette.svelte';
  import TopBar from './components/TopBar.svelte';
  import { untrack } from 'svelte';
  import { fetchLibrary, queryDocs } from './lib/api/queries';
  import { isAbort } from './lib/api/client';
  import type { LibraryInfo } from './lib/api/types';
  import { errorText, i18n } from './lib/i18n/index.svelte';
  import { hasErrorIssue, loadDocumentIssues } from './lib/settings/issues';
  import { documentIssues } from './lib/settings/issues.svelte';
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
  import Settings from './routes/Settings.svelte';

  let library = $state<LibraryInfo | null>(null);
  let loadError = $state<unknown>(null);
  let loading = $state(true);
  let lastRefresh = 0;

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

  // 集合名单或库路径变了（含重新读取带回的新快照）就重取文档问题；语言切换只重传 lang，问题集合本身与语言无关。
  let docIssuesSeq = 0;
  const libraryKey = $derived(
    library === null ? '' : library.path + '|' + library.collections.map((item) => item.name).join(','),
  );
  const hasGlobalIssueErrors = $derived(
    hasErrorIssue(library?.issues ?? []) || documentIssues.docs.some((doc) => hasErrorIssue(doc.issues)),
  );

  $effect(() => {
    const key = libraryKey;
    void refresh.settled;
    const lang = i18n.lang;
    if (key === '') return;
    const info = untrack(() => library);
    if (info === null) {
      documentIssues.setLoading(false);
      return;
    }
    const controller = new AbortController();
    const seq = ++docIssuesSeq;
    const isCurrent = () => !controller.signal.aborted && seq === docIssuesSeq;
    documentIssues.setLoading(true);
    loadDocumentIssues({
      collections: info.collections,
      lang,
      refresh: false,
      fetchPage: queryDocs,
      signal: controller.signal,
      isCurrent,
    })
      .then((result) => {
        if (result.stale || !isCurrent()) return;
        documentIssues.setDocs(result.docs);
      })
      .catch((problem) => {
        if (isAbort(problem) || !isCurrent()) return;
        documentIssues.setError(problem);
      })
      .finally(() => {
        if (isCurrent()) documentIssues.setLoading(false);
      });
    return () => controller.abort();
  });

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
    // 文档开在集合页上时标题由弹窗写：只有它知道文档的标题。
    if (route.kind === 'collection' && (docOf(route.search) !== null || draftOpen(route.search))) return;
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
      <Home {library} />
    {:else if route.kind === 'settings'}
      <Settings {library} />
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

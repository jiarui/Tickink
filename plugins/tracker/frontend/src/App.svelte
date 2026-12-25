<script lang="ts">
  import Banner from './components/Banner.svelte';
  import TopBar from './components/TopBar.svelte';
  import { fetchLibrary } from './lib/api/queries';
  import { isAbort } from './lib/api/client';
  import type { LibraryInfo } from './lib/api/types';
  import { errorText, i18n } from './lib/i18n/index.svelte';
import { collectionHref, docOf, draftOpen, homeHref } from './lib/router/route';
import { router } from './lib/router/router.svelte';
  import { lastCollection } from './lib/state/prefs';
  import { refresh } from './lib/state/refresh.svelte';
  import { ensureJudgmentOptions } from './lib/trace/options.svelte';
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
      });
    return () => controller.abort();
  });

  // 判断的种类和对象在表格和卡片上的显示名。进应用就取，一进来就在表格里也画得出名字，
  // 不等到打开一篇带判断字段的文档；语言和“重新读取”变了跟着重取。
  $effect(() => {
    void ensureJudgmentOptions();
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
  <TopBar {library} {route} />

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

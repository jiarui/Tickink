<script lang="ts">
  import type { Collection, LibraryInfo, TypeDef } from '../lib/api/types';
  import { fetchTypes } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { i18n, type Lang } from '../lib/i18n/index.svelte';
  import { router } from '../lib/router/router.svelte';
  import { collectionHref, homeHref, settingsHref, type Route } from '../lib/router/route';
  import { flushActive } from '../lib/save/active';
  import { refresh } from '../lib/state/refresh.svelte';

  let {
    library,
    route,
    settingsError = false,
  }: { library: LibraryInfo | null; route: Route; settingsError?: boolean } = $props();

  const messages = $derived(i18n.messages);
  const collections = $derived(library?.collections ?? []);
  const current = $derived(route.kind === 'collection' ? route.collection : '');

  // 下拉里写类型的标签，原始集合名跟在后面：标签来自类型文件，别的页面已经各取一份，这里也取一份。
  let types = $state<TypeDef[]>([]);
  let lastTypesRefresh = 0;
  $effect(() => {
    if (library === null) return;
    const lang = i18n.lang;
    const token = refresh.token;
    const force = token !== lastTypesRefresh;
    lastTypesRefresh = token;
    const controller = new AbortController();
    fetchTypes(lang, force, controller.signal)
      .then((loaded) => {
        if (!controller.signal.aborted) types = loaded;
      })
      .catch((problem) => {
        if (!isAbort(problem) && !controller.signal.aborted) types = [];
      });
    return () => controller.abort();
  });

  function collectionLabel(collection: Collection): string {
    const label = types.find((item) => item.name === collection.type)?.label;
    return label === undefined ? collection.name : `${label} · ${collection.name}`;
  }

  function goHome(event: MouseEvent): void {
    event.preventDefault();
    void router.navigate(homeHref());
  }

  function goSettings(event: MouseEvent): void {
    event.preventDefault();
    void router.navigate(settingsHref());
  }

  async function pickCollection(event: Event): Promise<void> {
    const select = event.currentTarget as HTMLSelectElement;
    const name = select.value;
    const target = name === '' ? homeHref() : collectionHref('?col=' + encodeURIComponent(name));
    // 离开守卫拒绝时地址不变，下拉框得拨回去，不然显示的不是当前页面。
    if (!(await router.navigate(target))) select.value = current;
  }

  async function pickLanguage(event: Event): Promise<void> {
    const select = event.currentTarget as HTMLSelectElement;
    const lang = select.value as Lang;
    // 先把正在编辑的内容落盘，切换语言会重新取数，不能把没保存的正文冲掉。
    if (!(await flushActive())) {
      // 没存成就不切换：下拉框拨回当前的语言。
      select.value = i18n.lang;
      return;
    }
    i18n.set(lang);
    refresh.bump();
  }

  async function reload(): Promise<void> {
    // 有没保存的内容先落盘；失败或冲突时留在原地，别用磁盘上的旧内容盖掉它。
    if (!(await flushActive())) return;
    refresh.bump();
  }
</script>

<header class="topbar">
  <a class="brand" href={homeHref()} onclick={goHome}>
    <span class="brand-mark" aria-hidden="true"></span>
    <span class="brand-name">TickInk</span>
    {#if library}<span class="brand-library">{library.name}</span>{/if}
  </a>

  <nav class="topbar-nav">
    <a href={homeHref()} onclick={goHome} class:active={route.kind === 'home'}>{messages.nav.home}</a>
    <a
      href={settingsHref()}
      onclick={goSettings}
      class:active={route.kind === 'settings'}
      class:settings-alert={settingsError}
      title={settingsError ? messages.nav.settingsIssues : undefined}
    >
      {messages.nav.settings}{#if settingsError}<span class="settings-dot" aria-hidden="true"></span>{/if}
    </a>
  </nav>

  <label class="topbar-collection">
    <span class="visually-hidden">{messages.nav.collection}</span>
    <select value={current} onchange={pickCollection}>
      <option value="">{messages.nav.collections}</option>
      {#each collections as collection (collection.name)}
        <option value={collection.name}>{collectionLabel(collection)}</option>
      {/each}
    </select>
  </label>

  <div class="topbar-spacer"></div>

  <button type="button" class="button ghost" onclick={reload}>{messages.nav.refresh}</button>

  <label class="topbar-language">
    <span class="visually-hidden">{messages.nav.language}</span>
    <select value={i18n.lang} onchange={pickLanguage}>
      <option value="zh-CN">{messages.settings.language.chinese}</option>
      <option value="en">{messages.settings.language.english}</option>
    </select>
  </label>
</header>

<style>
  .topbar-nav a.settings-alert {
    color: var(--danger);
    background: var(--danger-surface);
  }

  .settings-dot {
    display: inline-block;
    width: 8px;
    height: 8px;
    margin-left: 5px;
    border-radius: 50%;
    background: var(--danger);
    vertical-align: middle;
  }
</style>

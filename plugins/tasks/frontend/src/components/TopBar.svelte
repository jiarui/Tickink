<script lang="ts">
  import type { LibraryInfo } from '../lib/api/types';
  import { i18n, type Lang } from '../lib/i18n/index.svelte';
  import { router } from '../lib/router/router.svelte';
  import { collectionHref, homeHref, settingsHref, type Route } from '../lib/router/route';
  import { flushActive } from '../lib/save/active';
  import { refresh } from '../lib/state/refresh.svelte';

  let { library, route }: { library: LibraryInfo | null; route: Route } = $props();

  const messages = $derived(i18n.messages);
  const collections = $derived(library?.collections ?? []);
  const current = $derived(route.kind === 'collection' ? route.collection : '');

  function goHome(event: MouseEvent): void {
    event.preventDefault();
    void router.navigate(homeHref());
  }

  function goSettings(event: MouseEvent): void {
    event.preventDefault();
    void router.navigate(settingsHref());
  }

  function pickCollection(event: Event): void {
    const name = (event.currentTarget as HTMLSelectElement).value;
    if (name === '') void router.navigate(homeHref());
    else void router.navigate(collectionHref('?col=' + encodeURIComponent(name)));
  }

  async function pickLanguage(event: Event): Promise<void> {
    const lang = (event.currentTarget as HTMLSelectElement).value as Lang;
    // 先把正在编辑的内容落盘，切换语言会重新取数，不能把没保存的正文冲掉。
    if (!(await flushActive())) return;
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
    <a href={settingsHref()} onclick={goSettings} class:active={route.kind === 'settings'}>{messages.nav.settings}</a>
  </nav>

  <label class="topbar-collection">
    <span class="visually-hidden">{messages.nav.collection}</span>
    <select value={current} onchange={pickCollection}>
      <option value="">{messages.nav.collections}</option>
      {#each collections as collection (collection.name)}
        <option value={collection.name}>{collection.name}</option>
      {/each}
    </select>
  </label>

  <div class="topbar-spacer"></div>

  <button type="button" class="button ghost" onclick={reload}>{messages.nav.refresh}</button>

  <label class="topbar-language">
    <span class="visually-hidden">{messages.nav.language}</span>
    <select value={i18n.lang} onchange={pickLanguage}>
      <option value="zh-CN">中文</option>
      <option value="en">English</option>
    </select>
  </label>
</header>

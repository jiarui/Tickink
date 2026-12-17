<script lang="ts">
  import type { LibraryInfo, TypeDef } from '../lib/api/types';
  import { fetchTypes } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { collectionHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import Banner from '../components/Banner.svelte';
  import CollectionDialog from '../components/CollectionDialog.svelte';
  import IssueList from '../components/IssueList.svelte';

  let { library }: { library: LibraryInfo | null } = $props();
  const messages = $derived(i18n.messages);

  // 新建集合的小窗。类型在打开时才取：表单里要选一个。
  let creating = $state(false);
  let types = $state<TypeDef[]>([]);
  let typesError = $state<unknown>(null);

  $effect(() => {
    if (!creating) return;
    const controller = new AbortController();
    fetchTypes(i18n.lang, false, controller.signal)
      .then((loaded) => {
        types = loaded.filter((item) => item.valid);
        typesError = null;
      })
      .catch((problem) => {
        if (!isAbort(problem)) typesError = problem;
      });
    return () => controller.abort();
  });

  function open(event: MouseEvent, name: string): void {
    event.preventDefault();
    void router.navigate(collectionHref('?col=' + encodeURIComponent(name)));
  }

  // 建成了：库信息重取，新集合才会出现在首页上；然后打开它。
  function created(name: string): void {
    creating = false;
    refresh.bump();
    void router.navigate(collectionHref('?col=' + encodeURIComponent(name)));
  }
</script>

<section class="page">
  <header class="page-header">
    <div class="page-title">
      <h1>{messages.home.title}</h1>
      {#if library}<span class="muted">{messages.home.count(library.collections.reduce((sum, item) => sum + item.docCount, 0))}</span>{/if}
    </div>
    {#if library !== null}
      <div class="actions">
        <button type="button" class="button primary" onclick={() => (creating = true)}>{messages.newCollection.title}</button>
      </div>
    {/if}
  </header>

  {#if library}<p class="home-path">{library.path}</p>{/if}

  {#if typesError !== null}
    <Banner tone="error" title={messages.newCollection.noTypes}>
      <p>{errorText(typesError, i18n.lang)}</p>
    </Banner>
  {/if}

  {#if library === null}
    <p class="muted">{messages.home.missing}</p>
  {:else}
    {#if library.issues.length > 0}
      <Banner tone="warning" title={messages.home.problems}>
        <IssueList issues={library.issues} lang={i18n.lang} />
      </Banner>
    {/if}

    {#if library.collections.length === 0}
      <div class="empty">
        <p>{messages.home.empty}</p>
        <code>tickink init {library.path}</code>
      </div>
    {:else}
      <div class="cards">
        {#each library.collections as collection (collection.name)}
          <a class="card" href={collectionHref('?col=' + encodeURIComponent(collection.name))} onclick={(event) => open(event, collection.name)}>
            <span class="card-name">{collection.name}</span>
            <span class="card-meta">{messages.home.count(collection.docCount)}</span>
            <span class="card-type">{collection.type}</span>
            {#if collection.configError}
              <span class="badge error">{messages.home.configError}</span>
            {/if}
          </a>
        {/each}
      </div>
    {/if}
  {/if}
</section>

{#if creating}
  <CollectionDialog {types} onClose={() => (creating = false)} onCreated={created} />
{/if}

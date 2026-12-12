<script lang="ts">
  import type { LibraryInfo } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { collectionHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import Banner from '../components/Banner.svelte';
  import IssueList from '../components/IssueList.svelte';

  let { library }: { library: LibraryInfo | null } = $props();
  const messages = $derived(i18n.messages);

  function open(event: MouseEvent, name: string): void {
    event.preventDefault();
    void router.navigate(collectionHref('?col=' + encodeURIComponent(name)));
  }
</script>

<section class="page">
  <header class="page-header">
    <div class="page-title">
      <h1>{messages.home.title}</h1>
      {#if library}<span class="muted">{messages.home.count(formatCount(library.collections.reduce((sum, item) => sum + item.docCount, 0), i18n.lang))}</span>{/if}
    </div>
  </header>

  {#if library}<p class="home-path">{library.path}</p>{/if}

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
            <span class="card-meta">{messages.home.count(formatCount(collection.docCount, i18n.lang))}</span>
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

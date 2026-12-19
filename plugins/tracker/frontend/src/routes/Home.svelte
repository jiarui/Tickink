<script lang="ts">
  import type { Collection, LibraryInfo, TypeDef } from '../lib/api/types';
  import { fetchTypes } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { collectionHref, draftId, withDoc } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import { focusFieldOf } from '../lib/state/create';
  import { requestDraft } from '../lib/state/draftRequest';
  import Banner from '../components/Banner.svelte';
  import CollectionDialog from '../components/CollectionDialog.svelte';
  import IssueList from '../components/IssueList.svelte';

  let { library }: { library: LibraryInfo | null } = $props();
  const messages = $derived(i18n.messages);

  // 新建集合的小窗。
  let creating = $state(false);
  let types = $state<TypeDef[]>([]);
  let typesError = $state<unknown>(null);
  let lastTypesRefresh = 0;

  // 类型：卡片上“新建”的文字是“新建”加类型的标签（新建项目、新建任务），新建集合的表单里也要选类型。
  // 标签来自类型文件，呈现自己不认识哪个类型叫什么。读不到时卡片上退回类型的名字。
  $effect(() => {
    if (library === null) return;
    const lang = i18n.lang;
    const token = refresh.token;
    const force = token !== lastTypesRefresh;
    lastTypesRefresh = token;
    const controller = new AbortController();
    fetchTypes(lang, force, controller.signal)
      .then((loaded) => {
        types = loaded;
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
    void router.navigate(collectionHref(withDoc('?col=' + encodeURIComponent(collection.name), { id: draftId, anchor: '' })));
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

  {#if creating && typesError !== null}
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
          <!-- 卡片的主体是进集合的链接，角上是到那个集合新建一篇的入口。两个都能点，所以卡片本身不是链接。 -->
          <div class="card">
            <a class="card-link" href={collectionHref('?col=' + encodeURIComponent(collection.name))} onclick={(event) => open(event, collection.name)}>
              <span class="card-name">{collection.name}</span>
              <span class="card-meta">{messages.home.count(collection.docCount)}</span>
              <span class="card-type">{collection.type}</span>
              {#if collection.configError}
                <span class="badge error">{messages.home.configError}</span>
              {/if}
            </a>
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

{#if creating}
  <CollectionDialog types={types.filter((item) => item.valid)} onClose={() => (creating = false)} onCreated={created} />
{/if}

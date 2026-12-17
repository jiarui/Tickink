<script lang="ts">
  import { fetchDoc } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import Banner from '../components/Banner.svelte';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { collectionHref, homeHref, withDoc } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';

  // 文档的固定地址（/d?id=…）：旧链接和“在新标签页打开”走这里。文档开在它的集合页上，
  // 所以先读出它属于哪个集合，再把地址换成带 doc 参数的集合页。
  let { id, anchor = '' }: { id: string; anchor?: string } = $props();

  let error = $state<unknown>(null);
  const messages = $derived(i18n.messages);

  $effect(() => {
    const docId = id;
    const controller = new AbortController();
    fetchDoc(docId, i18n.lang, false, controller.signal)
      .then((doc) => {
        if (controller.signal.aborted) return;
        const target = collectionHref(withDoc('?col=' + encodeURIComponent(doc.collection), { id: docId, anchor }));
        void router.navigate(target, { replace: true });
      })
      .catch((problem) => {
        if (!controller.signal.aborted && !isAbort(problem)) error = problem;
      });
    return () => controller.abort();
  });
</script>

{#if error !== null}
  <div class="page">
    <Banner tone="error" title={messages.app.unexpected}>
      <p>{errorText(error, i18n.lang)}</p>
      <a href={homeHref()} onclick={(event) => { event.preventDefault(); void router.navigate(homeHref()); }}>
        {messages.app.backHome}
      </a>
    </Banner>
  </div>
{:else}
  <p class="page muted">{messages.doc.loading}</p>
{/if}

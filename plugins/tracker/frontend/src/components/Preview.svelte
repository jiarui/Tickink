<script lang="ts">
  import DOMPurify from 'dompurify';
  import { renderDoc } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import { bindPreviewLinks } from '../lib/markdown/links';
  import { errorText, i18n } from '../lib/i18n/index.svelte';

  let {
    id,
    markdown,
    anchor = '',
    onOpenDoc,
  }: {
    id: string;
    markdown: string;
    anchor?: string;
    onOpenDoc: (id: string, anchor: string) => void;
  } = $props();

  let html = $state('');
  let warnings = $state<{ code: string; target: string }[]>([]);
  let error = $state<unknown>(null);
  let container = $state<HTMLDivElement | null>(null);
  let scrolled = $state('');

  const messages = $derived(i18n.messages);

  $effect(() => {
    const docId = id;
    const text = markdown;
    const controller = new AbortController();
    const timer = setTimeout(() => {
      renderDoc(docId, text, controller.signal)
        .then((rendered) => {
          html = DOMPurify.sanitize(rendered.html);
          warnings = rendered.warnings;
          error = null;
        })
        .catch((problem) => {
          if (!isAbort(problem)) error = problem;
        });
    }, 250);
    return () => {
      clearTimeout(timer);
      controller.abort();
    };
  });

  $effect(() => {
    if (container === null) return;
    return bindPreviewLinks(container, (docId, target) => onOpenDoc(docId, target));
  });

  // 内部链接带锚点时滚到对应的元素。标题没有 id 时什么也不做。
  $effect(() => {
    const target = anchor;
    const rendered = html;
    if (container === null || target === '' || rendered === '' || scrolled === target) return;
    const element = container.querySelector('#' + CSS.escape(target));
    if (element !== null) {
      element.scrollIntoView({ block: 'start' });
      scrolled = target;
    }
  });
</script>

<div class="preview" bind:this={container}>
  {#if html === '' && error === null}
    <p class="muted">{messages.doc.emptyBody}</p>
  {:else}
    <div class="markdown">{@html html}</div>
  {/if}

  {#if error !== null}
    <p class="form-error" role="alert">{errorText(error, i18n.lang)}</p>
  {/if}

  {#if warnings.length > 0}
    <ul class="issues">
      {#each warnings as warning (warning.target + warning.code)}
        <li class="issue issue-warning">
          <span class="issue-dot" aria-hidden="true"></span>
          <span class="issue-text">{i18n.messages.issues.LINK_UNAVAILABLE({ target: warning.target })}</span>
        </li>
      {/each}
    </ul>
  {/if}
</div>

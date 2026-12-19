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
  // 这一篇的渲染还没回来。回来之前正文区空着，不显示“正文是空的”：那只是还没画出来。
  let rendering = $state(false);
  // 画面上的 HTML 属于哪一篇，还没画过是 undefined。换了一篇就先清掉旧正文，不让上一篇留到新的一篇画出来。
  let shownFor: string | undefined;
  // 正文是不是空的，看文字就知道，不用等渲染。
  const empty = $derived(markdown.trim() === '');

  const messages = $derived(i18n.messages);

  $effect(() => {
    const docId = id;
    const text = markdown;
    const controller = new AbortController();
    // 一篇的第一次渲染没有可防抖的，马上发；之后正文再变才等一等，旧画面留到新的回来。
    const first = shownFor !== docId;
    if (first) {
      shownFor = docId;
      html = '';
      warnings = [];
      error = null;
    }
    rendering = true;
    const timer = setTimeout(
      () => {
        renderDoc(docId, text, controller.signal)
          .then((rendered) => {
            html = DOMPurify.sanitize(rendered.html);
            warnings = rendered.warnings;
            error = null;
            rendering = false;
          })
          .catch((problem) => {
            if (!isAbort(problem)) {
              error = problem;
              rendering = false;
            }
          });
      },
      first ? 0 : 250,
    );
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
  {#if empty || (!rendering && html === '' && error === null)}
    <p class="muted">{messages.doc.emptyBody}</p>
  {:else if html !== ''}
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

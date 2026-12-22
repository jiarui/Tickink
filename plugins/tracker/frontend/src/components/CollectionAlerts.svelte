<script lang="ts">
  import type { Collection } from '../lib/api/types';
  import type { ViewIssue } from '../lib/views/config';
  import { errorText, i18n, viewIssueText } from '../lib/i18n/index.svelte';
  import Banner from './Banner.svelte';
  import IssueList from './IssueList.svelte';

  let {
    error,
    collection,
    viewIssues,
    onRetry,
  }: {
    error: unknown;
    collection: Collection | null;
    viewIssues: ViewIssue[];
    onRetry: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
</script>

{#if error !== null}
  <Banner tone="error" title={messages.app.unexpected}>
    <p>{errorText(error, i18n.lang)}</p>
    <button type="button" class="button" onclick={onRetry}>{messages.app.retry}</button>
  </Banner>
{/if}

{#if collection?.configError}
  <Banner tone="warning" title={messages.home.configError}>
    <p>{messages.list.configReadonly}</p>
    <IssueList issues={collection.issues} lang={i18n.lang} />
  </Banner>
{/if}

{#if viewIssues.length > 0}
  <Banner tone="warning" title={messages.list.viewIssues}>
    <ul class="issues">
      {#each viewIssues as issue (issue.code + JSON.stringify(issue.params))}
        <li class="issue issue-warning">
          <span class="issue-dot" aria-hidden="true"></span>
          <span class="issue-text">{viewIssueText(issue.code, issue.params, i18n.lang)}</span>
        </li>
      {/each}
    </ul>
  </Banner>
{/if}

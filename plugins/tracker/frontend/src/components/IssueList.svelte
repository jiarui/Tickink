<script lang="ts">
  import type { Issue } from '../lib/api/types';
  import { issueText, viewIssueText } from '../lib/i18n/index.svelte';

  let {
    issues,
    lang,
    onSelect,
  }: { issues: Issue[]; lang: string; onSelect?: (issue: Issue) => void } = $props();

  function textOf(issue: Issue, lang: string): string {
    // 视图问题（parseViews 产出）的文案在 views 表，其余引擎问题在 issues 表。
    return issue.code.startsWith('VIEW_') ? viewIssueText(issue.code, issue.params, lang) : issueText(issue, lang);
  }
</script>

{#if issues.length > 0}
  <ul class="issues">
    {#each issues as issue, index (issue.file + ':' + issue.line + ':' + issue.code + ':' + index)}
      <li class={'issue issue-' + issue.severity}>
        {#if onSelect}
          <button type="button" class="issue-action" onclick={() => onSelect(issue)}>
            <span class="issue-dot" aria-hidden="true"></span>
            <span class="issue-text">{textOf(issue, lang)}</span>
            <span class="issue-where">
              {#if issue.line > 0}{issue.file}:{issue.line}{:else}{issue.file}{/if}
            </span>
          </button>
        {:else}
          <span class="issue-dot" aria-hidden="true"></span>
          <span class="issue-text">{textOf(issue, lang)}</span>
          <span class="issue-where">
            {#if issue.line > 0}{issue.file}:{issue.line}{:else}{issue.file}{/if}
          </span>
        {/if}
      </li>
    {/each}
  </ul>
{/if}

<style>
  .issue-action {
    display: flex;
    flex: 1;
    align-items: baseline;
    gap: 7px;
    width: 100%;
    padding: 2px 6px;
    margin: -2px -6px;
    border: none;
    border-radius: 6px;
    background: transparent;
    color: inherit;
    font: inherit;
    text-align: left;
    cursor: pointer;
  }

  .issue-action:hover {
    background: var(--surface-2);
  }
</style>

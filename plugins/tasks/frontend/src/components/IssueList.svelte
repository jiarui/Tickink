<script lang="ts">
  import type { Issue } from '../lib/api/types';
  import { issueText } from '../lib/i18n/index.svelte';

  let { issues, lang }: { issues: Issue[]; lang: string } = $props();
</script>

{#if issues.length > 0}
  <ul class="issues">
    {#each issues as issue, index (issue.file + ':' + issue.line + ':' + issue.code + ':' + index)}
      <li class={'issue issue-' + issue.severity}>
        <span class="issue-dot" aria-hidden="true"></span>
        <span class="issue-text">{issueText(issue, lang)}</span>
        <span class="issue-where">
          {#if issue.line > 0}{issue.file}:{issue.line}{:else}{issue.file}{/if}
        </span>
      </li>
    {/each}
  </ul>
{/if}

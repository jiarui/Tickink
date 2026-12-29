<script lang="ts">
  import type { ReachedResult } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import type { JudgmentResult } from '../lib/semantics/evaluate';
  import { arrivalText, verdictDetailText, verdictText } from '../lib/trace/head';
  import { verdictOf } from '../lib/trace/judgments';

  // 行上的两样判断：这一篇自己那句判断的求值（满足、不满足、未判）和它的到了没到（到了、没到）。
  // 都是 lib/semantics 按此刻的库算好、跟着行走的（rowBadges），这里只是认出来、画出来；没有就不画。
  // 追溯里的行和列表里的行共用。
  let { judgment, reached }: { judgment?: JudgmentResult; reached?: ReachedResult } = $props();

  const trace = $derived(i18n.messages.doc.trace);
  const verdict = $derived(verdictOf(judgment));
</script>

<span class="judgment-badges">
  {#if reached !== undefined}
    <span
      class="badge {reached.reached ? 'enum ' : 'warn '}trace-arrival"
      title={arrivalText(reached, trace.arrivalSubject, trace)}
    >
      {reached.reached ? trace.reachedMark : trace.unreachedMark}
    </span>
  {/if}
  {#if verdict !== undefined}
    <span
      class="badge {verdict === 'met' ? 'enum ' : verdict === 'unmet' ? 'warn ' : ''}trace-{verdict}"
      title={verdictDetailText(judgment, trace)}
    >
      {verdictText(verdict, trace)}
    </span>
  {/if}
</span>

<style>
  /* 两枚徽章挨着放；外面怎么隔开由用它的地方管，追溯的行和表格的格子和它们的邻居不是一个排法。 */
  .judgment-badges {
    display: inline-flex;
    gap: 4px;
  }
</style>

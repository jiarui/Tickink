<script lang="ts">
  import type { DueStatus } from '../lib/due/due';
  import { i18n } from '../lib/i18n/index.svelte';

  // 截止日期的一枚提醒：逾期几天、今天到期、几天后到期。算在 lib/due 里（看当天的日期和类型声明），这里只画。
  // 逾期用危险色，今天到期用警告色，几天后到期中性。表格的行、看板的卡片和文档弹窗的头共用。
  // title 默认就是徽章的文字；弹窗头上几个截止字段并排时由外面写字段的名字。
  let { status, title = '' }: { status: DueStatus; title?: string } = $props();

  const messages = $derived(i18n.messages);
  const text = $derived(
    status.kind === 'overdue'
      ? messages.list.dueOverdue(status.days)
      : status.kind === 'today'
        ? messages.list.dueToday
        : messages.list.dueSoon(status.days),
  );
</script>

<span class="badge {status.kind === 'overdue' ? 'error' : status.kind === 'today' ? 'warn' : 'enum'} due-badge" title={title === '' ? text : title}>
  {text}
</span>

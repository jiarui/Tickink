<script lang="ts">
  import type { Doc } from '../lib/api/types';
  import type { SaveStatus } from '../lib/save/controller';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import Banner from './Banner.svelte';
  import IssueList from './IssueList.svelte';

  let {
    doc,
    status,
    showingDraft,
    saveError,
    uploadError,
    onReload,
    onOverwrite,
    onDiscard,
  }: {
    doc: Doc;
    status: SaveStatus;
    showingDraft: boolean;
    saveError: unknown;
    uploadError: unknown;
    onReload: () => void;
    onOverwrite: () => void;
    // 保存失败（不是冲突）时给的一条出路：丢掉没存下去的改动并关掉弹窗。离开守卫在错误状态下挡着导航，
    // 没有它用户只能刷新页面。草稿不给：草稿的离开守卫自己会问。
    onDiscard?: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
  const editable = $derived(doc.editability === 'editable');
  const readonlyTitle = $derived(
    doc.editability === 'configError' ? messages.doc.readonlyConfig : messages.doc.readonly,
  );
</script>

{#if !editable}
  <Banner tone="warning" title={readonlyTitle}></Banner>
{/if}

{#if status === 'conflict'}
  <Banner tone="warning" title={messages.doc.conflict}>
    <p>{messages.doc.conflictHint}</p>
    <div class="actions">
      <button type="button" class="button" onclick={onReload}>{messages.doc.reload}</button>
      <button type="button" class="button primary" onclick={onOverwrite}>{messages.doc.overwrite}</button>
    </div>
  </Banner>
{/if}

{#if saveError !== null && (status === 'error' || showingDraft)}
  <Banner tone="error" title={messages.doc.failed}>
    <p>{errorText(saveError, i18n.lang)}</p>
    {#if status === 'error' && onDiscard !== undefined}
      <div class="actions">
        <button type="button" class="button" onclick={onDiscard}>{messages.doc.discardAndClose}</button>
      </div>
    {/if}
  </Banner>
{/if}

{#if uploadError !== null}
  <Banner tone="error" title={messages.upload.failed}>
    <p>{errorText(uploadError, i18n.lang)}</p>
  </Banner>
{/if}

{#if doc.issues.length > 0}
  <Banner tone={doc.hasErrors ? 'error' : 'warning'} title={messages.doc.issues}>
    <IssueList issues={doc.issues} lang={i18n.lang} />
  </Banner>
{/if}

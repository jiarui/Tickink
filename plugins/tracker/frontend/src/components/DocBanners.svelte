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
  }: {
    doc: Doc;
    status: SaveStatus;
    showingDraft: boolean;
    saveError: unknown;
    uploadError: unknown;
    onReload: () => void;
    onOverwrite: () => void;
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

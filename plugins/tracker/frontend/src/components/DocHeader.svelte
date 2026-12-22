<script lang="ts">
  import type { Doc } from '../lib/api/types';
  import type { SaveStatus } from '../lib/save/controller';
  import { i18n } from '../lib/i18n/index.svelte';

  let {
    heading,
    doc,
    showingDraft,
    editable,
    status,
    saveFailed,
    creating,
    uploading,
    showRaw,
    editing,
    onSave,
    onToggleEditing,
    onToggleRaw,
    onDelete,
    onClose,
  }: {
    heading: string;
    doc: Doc;
    showingDraft: boolean;
    editable: boolean;
    status: SaveStatus;
    // 草稿新建失败：状态条也标成错误。
    saveFailed: boolean;
    creating: boolean;
    uploading: boolean;
    showRaw: boolean;
    editing: boolean;
    onSave: () => void;
    onToggleEditing?: () => void;
    onToggleRaw?: () => void;
    onDelete?: () => void;
    onClose: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
  const statusText = $derived(
    status === 'saving'
      ? messages.doc.saving
      : status === 'dirty'
        ? messages.doc.dirty
        : status === 'saved'
          ? messages.doc.saved
          : status === 'error'
            ? messages.doc.failed
            : '',
  );
</script>

<header class="doc-header">
  <div class="doc-heading">
    <h1 id="doc-title">{heading}</h1>
    <span class="muted">
      {#if showingDraft}
        {messages.doc.unsaved} · {doc.collection}{#if doc.folder}/{doc.folder}{/if}
      {:else}
        {doc.id}{#if doc.folder} · {doc.collection}/{doc.folder}{/if}
      {/if}
    </span>
  </div>

  <div class="doc-actions">
    {#if editable}
      <span
        class="save-status"
        class:error={status === 'error' || (showingDraft && saveFailed)}
        class:conflict={status === 'conflict'}
      >
        {#if showingDraft}
          {creating ? messages.doc.creating : messages.doc.unsaved}
        {:else}
          {uploading ? messages.upload.uploading : statusText}
        {/if}
      </span>
      {#if showingDraft}
        <!-- 草稿没有自动保存：点它才建文件。没动过也能建，那是用户明确要一篇空文档。 -->
        <button type="button" class="button primary small" disabled={creating} onclick={onSave}>
          {messages.doc.save}
        </button>
      {:else}
        <button
          type="button"
          class="button ghost small"
          disabled={status !== 'dirty' && status !== 'error'}
          onclick={onSave}
        >
          {messages.doc.saveNow}
        </button>
        {#if !showRaw}
          <button type="button" class="button ghost small" class:on={editing} aria-pressed={editing} onclick={() => onToggleEditing?.()}>
            {editing ? messages.doc.done : messages.doc.edit}
          </button>
        {/if}
      {/if}
    {/if}
    {#if !showingDraft}
      <button type="button" class="button ghost small" class:on={showRaw} aria-pressed={showRaw} onclick={() => onToggleRaw?.()}>
        {messages.doc.raw}
      </button>
      <button type="button" class="button small danger" onclick={() => onDelete?.()}>{messages.doc.delete}</button>
    {/if}
    <button type="button" class="doc-close" aria-label={messages.doc.close} onclick={onClose}>×</button>
  </div>
</header>

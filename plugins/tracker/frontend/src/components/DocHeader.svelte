<script lang="ts">
  import type { Doc, FieldValue, TypeDef } from '../lib/api/types';
  import type { SaveStatus } from '../lib/save/controller';
  import { i18n } from '../lib/i18n/index.svelte';
  import { dueBadgesOf } from '../lib/due/due';
  import { today } from '../lib/due/clock.svelte';
  import DueBadge from './DueBadge.svelte';

  let {
    heading,
    doc,
    fields,
    showingDraft,
    editable,
    status,
    saveFailed,
    creating,
    uploading,
    showRaw,
    editing,
    type = null,
    titleField = null,
    titleValue = '',
    titleLabel = '',
    titlePlaceholder = '',
    titleFocus = null,
    onTitleInput,
    onTitleFocused,
    onSave,
    onToggleEditing,
    onToggleRaw,
    onDelete,
    onClose,
  }: {
    heading: string;
    doc: Doc;
    // 界面上当前的字段值，含还没存完的改动：头上的截止提醒对着它算，改了日期它跟着变。
    fields: Record<string, FieldValue>;
    showingDraft: boolean;
    editable: boolean;
    status: SaveStatus;
    // 草稿新建失败：状态条也标成错误。
    saveFailed: boolean;
    creating: boolean;
    uploading: boolean;
    showRaw: boolean;
    editing: boolean;
    // 这一篇的类型：头上的截止提醒按它声明成截止的字段给。没给（类型还没读到）就没有提醒。
    type?: TypeDef | null;
    // 类型声明的标题字段：给了它，抬头就是可编辑的输入框，写回走和属性面板同一条路。
    // 不给（类型没声明、或者这一篇只读）保持只读的标题。
    titleField?: string | null;
    titleValue?: string;
    // 输入框的可达名：字段自己声明的显示名。
    titleLabel?: string;
    titlePlaceholder?: string;
    // 指向标题字段的焦点请求：光标交到这里，用完就还。
    titleFocus?: string | null;
    onTitleInput?: (value: string) => void;
    onTitleFocused?: () => void;
    onSave: () => void;
    onToggleEditing?: () => void;
    onToggleRaw?: () => void;
    onDelete?: () => void;
    onClose: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
  // 头上的截止提醒：每个截止字段一枚，悬停写字段的名字。对着今天的日期算，做完、作废的一篇一枚也没有。
  const dues = $derived(dueBadgesOf(type, fields, today.value));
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

  let titleInput = $state<HTMLInputElement | null>(null);

  // 焦点请求用一次就还：只读的文档收不下，输入框还没画出来也一样，别让发起的一方一直等着。
  $effect(() => {
    const wanted = titleFocus;
    if (wanted === null) return;
    if (!editable || titleInput === null) {
      onTitleFocused?.();
      return;
    }
    titleInput.focus();
    titleInput.select();
    onTitleFocused?.();
  });
</script>

<header class="doc-header">
  <div class="doc-heading">
    {#if titleField !== null}
      <!-- 弹窗用 aria-labelledby="doc-title" 指着标题：输入框顶上标题时它接着这个 id。 -->
      <input
        bind:this={titleInput}
        id="doc-title"
        class="doc-title-input"
        type="text"
        value={titleValue}
        placeholder={titlePlaceholder}
        aria-label={titleLabel !== '' ? titleLabel : heading}
        oninput={(event) => onTitleInput?.((event.currentTarget as HTMLInputElement).value)}
      />
    {:else}
      <h1 id="doc-title">{heading}</h1>
    {/if}
    <span class="muted">
      {#if showingDraft}
        {messages.doc.unsaved} · {doc.collection}{#if doc.folder}/{doc.folder}{/if}
      {:else}
        {doc.id}{#if doc.folder} · {doc.collection}/{doc.folder}{/if}
      {/if}
    </span>
    {#if dues.length > 0}
      <span class="doc-due">
        {#each dues as due (due.field)}
          <DueBadge status={due.status} title={type?.fields.find((field) => field.name === due.field)?.label ?? due.field} />
        {/each}
      </span>
    {/if}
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

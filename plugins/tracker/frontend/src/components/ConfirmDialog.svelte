<script lang="ts">
  import { ApiError } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import IssueList from './IssueList.svelte';

  let {
    open,
    title,
    body,
    confirmLabel,
    cancelLabel,
    danger = false,
    busy = false,
    error = null,
    onConfirm,
    onCancel,
  }: {
    open: boolean;
    title: string;
    body: string;
    confirmLabel: string;
    cancelLabel: string;
    danger?: boolean;
    busy?: boolean;
    error?: unknown;
    onConfirm: () => void;
    onCancel: () => void;
  } = $props();

  let dialog = $state<HTMLDialogElement | null>(null);

  $effect(() => {
    if (dialog === null) return;
    if (open && !dialog.open) dialog.showModal();
    else if (!open && dialog.open) dialog.close();
  });
</script>

<dialog bind:this={dialog} class="dialog" onclose={onCancel}>
  <div class="dialog-form">
    <h2 class="dialog-title">{title}</h2>
    <p class="dialog-body">{body}</p>

    {#if error !== null}
      <div class="form-error" role="alert">
        {errorText(error, i18n.lang)}
        {#if error instanceof ApiError}<IssueList issues={error.details} lang={i18n.lang} />{/if}
      </div>
    {/if}

    <div class="dialog-actions">
      <button type="button" class="button ghost" onclick={onCancel} disabled={busy}>{cancelLabel}</button>
      <button type="button" class="button" class:danger onclick={onConfirm} disabled={busy}>{confirmLabel}</button>
    </div>
  </div>
</dialog>

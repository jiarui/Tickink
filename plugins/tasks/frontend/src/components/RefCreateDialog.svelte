<script lang="ts">
  import { ApiError } from '../lib/api/client';
  import type { FieldDef, FieldValue, TypeDef } from '../lib/api/types';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import FieldControl from './FieldControl.svelte';
  import IssueList from './IssueList.svelte';

  let {
    type,
    fields,
    onClose,
    onCreate,
  }: {
    // 要新建的文档的类型：小窗的标题和字段的标签都来自它。
    type: TypeDef;
    // 小窗里问的字段，见 lib/refs/quickCreate.ts。
    fields: FieldDef[];
    onClose: () => void;
    // 建好后返回新文档的编号；建不成就抛出来，错误留在小窗里。
    onCreate: (values: Record<string, FieldValue>) => Promise<string>;
  } = $props();

  const messages = $derived(i18n.messages);
  let values = $state<Record<string, FieldValue>>({});
  let error = $state<unknown>(null);
  let busy = $state(false);
  let dialog = $state<HTMLDialogElement | null>(null);

  // 挂上来就打开（调用方只在要用的时候才画它），第一个输入框直接拿到焦点。
  $effect(() => {
    const element = dialog;
    if (element === null || element.open) return;
    element.showModal();
    element.querySelector<HTMLElement>('input, select, textarea')?.focus();
  });

  function setValue(name: string, value: FieldValue): void {
    values = { ...values, [name]: value };
  }

  async function submit(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    error = null;
    const missing = fields.some((field) => {
      const value = values[field.name];
      return field.required && (value === undefined || value === null || value === '');
    });
    if (missing) {
      error = messages.create.required;
      return;
    }
    busy = true;
    try {
      // 建成了调用方会把这个小窗收掉，所以只有失败时才把 busy 放下来。
      await onCreate(values);
    } catch (problem) {
      error = problem;
      busy = false;
    }
  }
</script>

<dialog bind:this={dialog} class="dialog" onclose={onClose}>
  <form class="dialog-form" onsubmit={submit}>
    <h2 class="dialog-title">{messages.create.refTitle(type.label)}</h2>

    {#each fields as field (field.name)}
      <label class="field">
        <span class="field-label">{field.label}{#if field.required}<span class="required" aria-hidden="true">*</span>{/if}</span>
        <FieldControl
          {field}
          value={values[field.name] ?? null}
          disabled={busy}
          idPrefix="quick-create"
          onChange={(value) => setValue(field.name, value)}
        />
      </label>
    {/each}

    {#if error !== null}
      <div class="form-error" role="alert">
        {typeof error === 'string' ? error : errorText(error, i18n.lang)}
        {#if error instanceof ApiError}<IssueList issues={error.details} lang={i18n.lang} />{/if}
      </div>
    {/if}

    <div class="dialog-actions">
      <button type="button" class="button ghost" onclick={onClose} disabled={busy}>{messages.create.cancel}</button>
      <button type="submit" class="button primary" disabled={busy}>{messages.create.submit}</button>
    </div>
  </form>
</dialog>

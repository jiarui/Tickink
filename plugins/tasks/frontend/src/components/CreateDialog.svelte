<script lang="ts">
  import { ApiError } from '../lib/api/client';
  import type { FieldDef, FieldValue } from '../lib/api/types';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import FieldControl from './FieldControl.svelte';
  import IssueList from './IssueList.svelte';

  let dialogCount = 0;

  let {
    fields,
    title,
    initial = {},
    onClose,
    onCreate,
  }: {
    // 表单里问的字段，按类型里的顺序（lib/state/create.ts 的 formFields）。只有引用字段下拉框底部的
    // “新建…”用这个表单：建好之后不打开它，所以点“创建”才建。建好要打开的新建开的是草稿。
    fields: FieldDef[];
    // 小窗的标题，“新建”加目标类型的标签。
    title: string;
    // 打开时已经填好的字段。它们原样交给 onCreate，不一定出现在表单里。
    initial?: Record<string, FieldValue>;
    onClose: () => void;
    // 建成了调用方会把这个小窗收掉，所以只有失败时才把 busy 放下来。
    onCreate: (values: Record<string, FieldValue>) => Promise<void>;
  } = $props();

  const messages = $derived(i18n.messages);
  // 标题的 id，给小窗的 aria-labelledby 用。同一时刻可能叠着两个这样的小窗，所以每个一个号。
  const titleId = `create-dialog-title-${++dialogCount}`;
  let values = $state<Record<string, FieldValue>>({});
  let error = $state<unknown>(null);
  let busy = $state(false);
  let dialog = $state<HTMLDialogElement | null>(null);

  // 挂上来就打开（调用方只在要用的时候才画它），带着初值，第一个输入框直接拿到焦点。
  $effect(() => {
    const element = dialog;
    if (element === null || element.open) return;
    values = { ...initial };
    error = null;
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
      // 列表字段清空了也算没填。
      return (
        field.required &&
        (value === undefined || value === null || value === '' || (Array.isArray(value) && value.length === 0))
      );
    });
    if (missing) {
      error = messages.create.required;
      return;
    }
    busy = true;
    try {
      await onCreate(values);
    } catch (problem) {
      error = problem;
      busy = false;
    }
  }
</script>

<dialog bind:this={dialog} class="dialog" aria-labelledby={titleId} onclose={onClose}>
  <form class="dialog-form" onsubmit={submit}>
    <h2 class="dialog-title" id={titleId}>{title}</h2>

    {#each fields as field (field.name)}
      <label class="field">
        <span class="field-label">{field.label}{#if field.required}<span class="required" aria-hidden="true">*</span>{/if}</span>
        <FieldControl
          {field}
          value={values[field.name] ?? null}
          disabled={busy}
          idPrefix="create-form"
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

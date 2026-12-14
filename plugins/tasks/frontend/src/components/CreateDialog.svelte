<script lang="ts">
  import type { FieldValue, TypeDef } from '../lib/api/types';
  import { ApiError } from '../lib/api/client';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import IssueList from './IssueList.svelte';
  import TokenInput from './TokenInput.svelte';

  let {
    open,
    type,
    initial = {},
    onClose,
    onCreate,
  }: {
    open: boolean;
    type: TypeDef | null;
    // 打开时已经填好的字段：从看板的某一列新建时带上这一列的取值。
    initial?: Record<string, FieldValue>;
    onClose: () => void;
    onCreate: (fields: Record<string, FieldValue>) => Promise<void>;
  } = $props();

  const messages = $derived(i18n.messages);
  const required = $derived((type?.fields ?? []).filter((field) => field.required && field.managed === undefined));
  let values = $state<Record<string, FieldValue>>({});
  let error = $state<unknown>(null);
  let busy = $state(false);
  let dialog = $state<HTMLDialogElement | null>(null);

  $effect(() => {
    if (dialog === null) return;
    if (open && !dialog.open) {
      values = { ...initial };
      error = null;
      dialog.showModal();
    } else if (!open && dialog.open) {
      dialog.close();
    }
  });

  function setValue(name: string, value: FieldValue): void {
    values = { ...values, [name]: value };
  }

  async function submit(event: SubmitEvent): Promise<void> {
    event.preventDefault();
    error = null;
    const missing = required.some((field) => {
      const value = values[field.name];
      // 列表字段清空了也算没填。
      return value === undefined || value === null || value === '' || (Array.isArray(value) && value.length === 0);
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
    } finally {
      busy = false;
    }
  }
</script>

<dialog bind:this={dialog} class="dialog" onclose={onClose}>
  <form class="dialog-form" onsubmit={submit}>
    <h2 class="dialog-title">{messages.create.title}</h2>

    {#if required.length === 0}
      <p class="muted">{messages.create.noRequired}</p>
    {/if}

    {#each required as field (field.name)}
      <label class="field">
        <span class="field-label">{field.label}{#if field.required}<span class="required" aria-hidden="true">*</span>{/if}</span>
        {#if field.type === 'enum'}
          <select
            value={typeof values[field.name] === 'string' ? (values[field.name] as string) : ''}
            onchange={(event) => setValue(field.name, event.currentTarget.value === '' ? null : event.currentTarget.value)}
          >
            <option value="">—</option>
            {#each field.values ?? [] as value (value)}
              <option value={value}>{field.labels?.[value] ?? value}</option>
            {/each}
          </select>
        {:else if field.type === 'date'}
          <input type="date" value={typeof values[field.name] === 'string' ? (values[field.name] as string) : ''} oninput={(event) => setValue(field.name, event.currentTarget.value)} />
        {:else if field.type === 'number'}
          <input type="number" step="any" value={typeof values[field.name] === 'number' ? String(values[field.name]) : ''} oninput={(event) => setValue(field.name, event.currentTarget.value === '' ? null : Number(event.currentTarget.value))} />
        {:else if field.type === 'boolean'}
          <select value={values[field.name] === true ? 'true' : values[field.name] === false ? 'false' : ''} onchange={(event) => setValue(field.name, event.currentTarget.value === '' ? null : event.currentTarget.value === 'true')}>
            <option value="">—</option>
            <option value="true">✓</option>
            <option value="false">—</option>
          </select>
        {:else if field.type === 'strings' || field.type === 'refs'}
          <TokenInput
            name={field.name}
            value={Array.isArray(values[field.name]) ? (values[field.name] as string[]) : []}
            onChange={(next) => setValue(field.name, next)}
          />
        {:else}
          <input
            type="text"
            required={field.required}
            value={typeof values[field.name] === 'string' ? (values[field.name] as string) : ''}
            oninput={(event) => setValue(field.name, event.currentTarget.value)}
          />
        {/if}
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

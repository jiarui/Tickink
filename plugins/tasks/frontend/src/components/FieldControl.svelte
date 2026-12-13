<script lang="ts">
  import type { FieldDef, FieldValue } from '../lib/api/types';
  import { formatDateTime } from '../lib/format/format';
  import { i18n } from '../lib/i18n/index.svelte';
  import TokenInput from './TokenInput.svelte';

  let {
    field,
    value,
    disabled,
    suggestions = [],
    onChange,
    onSuggest,
  }: {
    field: FieldDef;
    value: FieldValue;
    disabled: boolean;
    suggestions?: { value: string; label: string }[];
    onChange: (value: FieldValue) => void;
    onSuggest?: (text: string) => void;
  } = $props();

  const listId = $derived(`field-suggestions-${field.name}`);
  const inputId = $derived(`field-${field.name}`);
  const text = $derived(typeof value === 'string' ? value : '');

  function asText(value: FieldValue): string {
    return typeof value === 'string' ? value : '';
  }
</script>

{#if field.managed !== undefined}
  <span class="readonly-value">{text === '' ? '—' : formatDateTime(text, i18n.lang)}</span>
{:else if field.type === 'enum'}
  <select
    id={inputId}
    {disabled}
    value={asText(value)}
    onchange={(event) => onChange(event.currentTarget.value === '' ? null : event.currentTarget.value)}
  >
    <option value="">{i18n.messages.list.unset}</option>
    {#each field.values ?? [] as option (option)}
      <option value={option}>{field.labels?.[option] ?? option}</option>
    {/each}
  </select>
{:else if field.type === 'boolean'}
  <select
    id={inputId}
    {disabled}
    value={value === true ? 'true' : value === false ? 'false' : ''}
    onchange={(event) =>
      onChange(event.currentTarget.value === '' ? null : event.currentTarget.value === 'true')}
  >
    <option value="">{i18n.messages.list.unset}</option>
    <option value="true">✓</option>
    <option value="false">—</option>
  </select>
{:else if field.type === 'date'}
  <input
    type="date"
    id={inputId}
    {disabled}
    value={asText(value)}
    oninput={(event) => onChange(event.currentTarget.value === '' ? null : event.currentTarget.value)}
  />
{:else if field.type === 'number'}
  <input
    type="number"
    step="any"
    id={inputId}
    {disabled}
    value={typeof value === 'number' ? String(value) : asText(value)}
    oninput={(event) => {
      const raw = event.currentTarget.value;
      onChange(raw === '' ? null : Number(raw));
    }}
  />
{:else if field.type === 'refs'}
  <TokenInput
    name={field.name}
    value={Array.isArray(value) ? value : []}
    {disabled}
    {suggestions}
    onChange={(next) => onChange(next.length === 0 ? null : next)}
    onSuggest={onSuggest}
  />
{:else if field.type === 'ref'}
  <input
    type="text"
    id={inputId}
    {disabled}
    value={text}
    list={suggestions.length > 0 ? listId : undefined}
    oninput={(event) => {
      onChange(event.currentTarget.value === '' ? null : event.currentTarget.value);
      onSuggest?.(event.currentTarget.value);
    }}
  />
  {#if suggestions.length > 0}
    <datalist id={listId}>
      {#each suggestions as suggestion (suggestion.value)}
        <option value={suggestion.value}>{suggestion.label}</option>
      {/each}
    </datalist>
  {/if}
{:else}
  <input
    type="text"
    id={inputId}
    {disabled}
    value={asText(value)}
    oninput={(event) => onChange(event.currentTarget.value === '' ? null : event.currentTarget.value)}
  />
{/if}

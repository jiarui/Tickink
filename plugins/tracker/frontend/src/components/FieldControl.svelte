<script lang="ts">
  import type { FieldDef, FieldValue, TypeDef } from '../lib/api/types';
  import { formatDateTime } from '../lib/format/format';
  import { i18n } from '../lib/i18n/index.svelte';
  import { judgmentFieldOf } from '../lib/semantics/declare';
  import { createOptionValue } from '../lib/refs/quickCreate';
  import ConditionControl from './ConditionControl.svelte';
  import TokenInput from './TokenInput.svelte';

  let {
    field,
    value,
    disabled,
    idPrefix = 'field',
    suggestions = [],
    types,
    holder,
    options,
    createLabel,
    onCreate,
    onChange,
    onInput,
    onSuggest,
  }: {
    field: FieldDef;
    value: FieldValue;
    disabled: boolean;
    // 控件 id 的前缀。同一个页面上有两份字段时要错开，label 的 for 才指得准。
    idPrefix?: string;
    suggestions?: { value: string; label: string }[];
    // 库里的全部类型。给了时判断字段是几个下拉框；不给时（引用字段下拉框底部那个“新建…”的小窗）
    // 它落回文本框：原样能存能读，只是要自己写对形状。
    types?: TypeDef[];
    // 字段所在的类型。判断字段按它取候选：范围能按哪个字段限定，只能从这个类型的字段里挑。
    holder?: TypeDef;
    // 单个 ref 字段的全部候选值。给了就渲染成下拉框；不给（目标类型的文档取不全）就是输入框加补全。
    options?: { value: string; label: string }[];
    // 下拉框底部“新建…”那一项的文字。选它时不改字段的值，只调 onCreate。
    createLabel?: string;
    onCreate?: () => void;
    onChange: (value: FieldValue) => void;
    // 键入的文字（字符串、数字、手输的编号）每变一次调一次。给了它，键入的值就交给它去防抖保存；
    // 不给就每次变化立即保存，和选完就定的控件（下拉、日期）一样。
    onInput?: (value: FieldValue) => void;
    onSuggest?: (text: string) => void;
  } = $props();

  // 判断字段：字符串字段上标了 judgment 的那一个（lib/semantics 认）。给了全部类型时是几个下拉框；不给时
  //（引用字段下拉框底部那个“新建…”的小窗）它落回文本框：原样能存能读，只是要自己写对形状。
  const judgment = $derived(
    types !== undefined && holder !== undefined && judgmentFieldOf(holder)?.name === field.name ? { types, holder } : undefined,
  );

  const listId = $derived(`field-suggestions-${field.name}`);
  const inputId = $derived(`${idPrefix}-${field.name}`);
  const text = $derived(typeof value === 'string' ? value : '');

  function asText(value: FieldValue): string {
    return typeof value === 'string' ? value : '';
  }

  function typed(value: FieldValue): void {
    if (onInput !== undefined) onInput(value);
    else onChange(value);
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
  <!-- 对错号是刻意的中性符号，两种语言显示一样，不进消息表。 -->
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
  <!-- 日期用 change 不用 input：输完整之前 value 一直是空的，按 input 走会把“清空”当一次改动立刻写盘。选完就定，和下拉一样。 -->
  <input
    type="date"
    id={inputId}
    {disabled}
    value={asText(value)}
    onchange={(event) => onChange(event.currentTarget.value === '' ? null : event.currentTarget.value)}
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
      typed(raw === '' ? null : Number(raw));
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
{:else if field.type === 'strings'}
  <TokenInput
    name={field.name}
    value={Array.isArray(value) ? value : []}
    {disabled}
    {suggestions}
    onChange={(next) => onChange(next.length === 0 ? null : next)}
  />
{:else if field.type === 'ref' && options !== undefined}
  {@const known = options.some((option) => option.value === text)}
  <select
    id={inputId}
    {disabled}
    value={text}
    onchange={(event) => {
      const select = event.currentTarget;
      // 选了“新建…”：先把下拉框拨回原值，字段的值不动。建成了由调用方设上新编号，取消了就停在原值上。
      if (select.value === createOptionValue && onCreate !== undefined) {
        select.value = text;
        onCreate();
        return;
      }
      onChange(select.value === '' ? null : select.value);
    }}
  >
    <option value="">{i18n.messages.list.unset}</option>
    {#if !known && text !== ''}<option value={text}>{text}</option>{/if}
    {#each options as option (option.value)}
      <option value={option.value}>{option.label}</option>
    {/each}
    {#if createLabel !== undefined}<option value={createOptionValue}>{createLabel}</option>{/if}
  </select>
{:else if field.type === 'ref'}
  <!-- 候选值太多时没有下拉框，“新建…”是输入框旁边的一个按钮。 -->
  <span class="ref-input">
    <input
      type="text"
      id={inputId}
      {disabled}
      value={text}
      list={suggestions.length > 0 ? listId : undefined}
      oninput={(event) => {
        typed(event.currentTarget.value === '' ? null : event.currentTarget.value);
        onSuggest?.(event.currentTarget.value);
      }}
    />
    {#if createLabel !== undefined}
      <button type="button" class="button ghost small" disabled={disabled} onclick={() => onCreate?.()}>
        {createLabel}
      </button>
    {/if}
  </span>
    {#if suggestions.length > 0}
    <datalist id={listId}>
      {#each suggestions as suggestion (suggestion.value)}
        <option value={suggestion.value}>{suggestion.label}</option>
      {/each}
    </datalist>
  {/if}
{:else if judgment !== undefined}
  <ConditionControl {value} {disabled} inputId={inputId} holder={judgment.holder} types={judgment.types} {onChange} />
{:else}
  <input
    type="text"
    id={inputId}
    {disabled}
    value={asText(value)}
    oninput={(event) => typed(event.currentTarget.value === '' ? null : event.currentTarget.value)}
  />
{/if}

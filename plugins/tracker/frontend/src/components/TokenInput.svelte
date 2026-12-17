<script lang="ts">
  import { i18n } from '../lib/i18n/index.svelte';

  let {
    name,
    value,
    disabled = false,
    placeholder = '',
    suggestions = [],
    onChange,
    onSuggest,
    onCommit,
  }: {
    // 字段名派生 datalist 和输入框的 id：同名字段一页只有一处，不会撞也不会随挂载顺序变。
    name: string;
    value: string[];
    disabled?: boolean;
    placeholder?: string;
    suggestions?: { value: string; label: string }[];
    onChange: (value: string[]) => void;
    onSuggest?: (text: string) => void;
    onCommit?: () => void;
  } = $props();

  const listId = $derived(`field-suggestions-${name}`);
  const inputId = $derived(`field-${name}`);
  let draft = $state('');

  function commit(): void {
    const parts = draft
      .split(/[,，]/)
      .map((part) => part.trim())
      .filter((part) => part !== '');
    if (parts.length > 0) {
      const next = [...value];
      for (const part of parts) if (!next.includes(part)) next.push(part);
      onChange(next);
    }
    draft = '';
    onCommit?.();
  }

  function remove(item: string): void {
    onChange(value.filter((entry) => entry !== item));
  }

  function onKeydown(event: KeyboardEvent): void {
    if (event.key === 'Enter' || event.key === ',' || event.key === '，') {
      event.preventDefault();
      commit();
    } else if (event.key === 'Backspace' && draft === '' && value.length > 0) {
      onChange(value.slice(0, -1));
    }
  }

  function onInput(event: Event): void {
    draft = (event.currentTarget as HTMLInputElement).value;
    onSuggest?.(draft);
  }
</script>

<div class="tokens" class:disabled>
  {#each value as item (item)}
    <span class="token">
      {item}
      {#if !disabled}
        <button type="button" class="token-remove" aria-label={i18n.messages.common.remove(item)} onclick={() => remove(item)}>×</button>
      {/if}
    </span>
  {/each}
  {#if !disabled}
    <input
      type="text"
      class="token-input"
      id={inputId}
      {placeholder}
      bind:value={draft}
      list={suggestions.length > 0 ? listId : undefined}
      onkeydown={onKeydown}
      oninput={onInput}
      onchange={commit}
      onblur={commit}
    />
    {#if suggestions.length > 0}
      <!-- 候选列表是浏览器自己画的。从里面选一项时回车到不了页面，只来一个 change：在这里也成词，选一下就落成一个标签。 -->
      <datalist id={listId}>
        {#each suggestions as suggestion (suggestion.value)}
          <option value={suggestion.value}>{suggestion.label}</option>
        {/each}
      </datalist>
    {/if}
  {/if}
</div>

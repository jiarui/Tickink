<script lang="ts">
  import { tick } from 'svelte';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import type { FilterChoice } from '../lib/list/filterChoices';
  import { filterChoices } from '../lib/list/filterChoices';

  // 可取的值多到一行放不下时用的可搜索多选下拉：行内只占一个触发按钮，已选的写在按钮上。
  // 点选项不收起，方便连续多选；点外面、按 Esc 或 Tab 收起。
  let { label, choices }: { label: string; choices: FilterChoice[] } = $props();

  const messages = $derived(i18n.messages);
  const uid = $props.id();

  let open = $state(false);
  let query = $state('');
  let active = $state(0);
  let root = $state<HTMLDivElement | null>(null);
  let trigger = $state<HTMLButtonElement | null>(null);
  let searchInput = $state<HTMLInputElement | null>(null);

  const filtered = $derived(filterChoices(choices, query));
  const current = $derived(Math.min(active, Math.max(filtered.length - 1, 0)));
  const selected = $derived(choices.filter((choice) => choice.active).map((choice) => choice.display));
  const summary = $derived(selected.length === 0 ? messages.list.choose : messages.list.choiceSummary(selected));

  function close(refocus: boolean): void {
    if (!open) return;
    open = false;
    if (refocus) trigger?.focus();
  }

  $effect(() => {
    if (!open) return;
    const away = (event: MouseEvent): void => {
      if (root !== null && !root.contains(event.target as Node)) close(false);
    };
    addEventListener('mousedown', away);
    return () => removeEventListener('mousedown', away);
  });

  // 打开就把焦点交给搜索框；收起时清掉上一次的搜索词。这个效应只跟着开关走。
  $effect(() => {
    if (open) {
      void tick().then(() => searchInput?.focus());
    } else {
      query = '';
      active = 0;
    }
  });

  function reveal(index: number): void {
    void tick().then(() => {
      document.getElementById(`${uid}-option-${index}`)?.scrollIntoView({ block: 'nearest' });
    });
  }

  function move(delta: number): void {
    if (filtered.length === 0) return;
    active = (current + delta + filtered.length) % filtered.length;
    reveal(current);
  }

  function pick(choice: FilterChoice): void {
    choice.pick();
    searchInput?.focus();
  }

  function onSearchKeydown(event: KeyboardEvent): void {
    if (event.key === 'ArrowDown') {
      event.preventDefault();
      move(1);
    } else if (event.key === 'ArrowUp') {
      event.preventDefault();
      move(-1);
    } else if (event.key === 'Home') {
      event.preventDefault();
      active = 0;
      reveal(0);
    } else if (event.key === 'End') {
      event.preventDefault();
      active = Math.max(filtered.length - 1, 0);
      reveal(current);
    } else if (event.key === 'Enter') {
      event.preventDefault();
      const choice = filtered[current];
      if (choice !== undefined) pick(choice);
    } else if (event.key === 'Escape') {
      if (!open) return;
      event.preventDefault();
      event.stopPropagation();
      close(true);
    } else if (event.key === 'Tab') {
      close(false);
    }
  }
</script>

<div class="filter-picker" bind:this={root}>
  <button
    type="button"
    class="picker-trigger"
    class:has-value={selected.length > 0}
    bind:this={trigger}
    aria-haspopup="listbox"
    aria-expanded={open}
    aria-controls={open ? `${uid}-list` : undefined}
    aria-label={messages.list.filterBy(label, selected.length === 0 ? '' : summary)}
    title={selected.length === 0 ? undefined : summary}
    onclick={() => (open = !open)}
    onkeydown={(event) => {
      if (event.key !== 'Escape' || !open) return;
      event.preventDefault();
      close(true);
    }}
  >
    <span class="picker-text">{summary}</span>
    <span class="picker-caret" aria-hidden="true">▾</span>
  </button>

  {#if open}
    <div class="picker-pop">
      <input
        bind:this={searchInput}
        type="search"
        class="picker-search"
        value={query}
        placeholder={messages.list.searchRef(label)}
        aria-label={messages.list.searchRef(label)}
        role="combobox"
        aria-autocomplete="list"
        aria-expanded="true"
        aria-controls={`${uid}-list`}
        aria-activedescendant={filtered.length > 0 ? `${uid}-option-${current}` : undefined}
        oninput={(event) => {
          query = event.currentTarget.value;
          active = 0;
        }}
        onkeydown={onSearchKeydown}
      />
      <div class="picker-list" id={`${uid}-list`} role="listbox" aria-multiselectable="true">
        {#each filtered as choice, index (choice.key)}
          <button
            type="button"
            role="option"
            id={`${uid}-option-${index}`}
            tabindex="-1"
            class="picker-option"
            class:on={choice.active}
            class:active={index === current && filtered.length > 0}
            aria-selected={choice.active}
            onmousedown={(event) => event.preventDefault()}
            onpointerenter={() => (active = index)}
            onclick={() => pick(choice)}
          >
            <span class="picker-check" aria-hidden="true">{choice.active ? '✓' : ''}</span>
            <span class="picker-option-label">{choice.display}</span>
            {#if choice.count !== null}
              <span class="picker-count">{formatCount(choice.count, i18n.lang)}</span>
            {/if}
          </button>
        {:else}
          <p class="picker-empty muted">{messages.list.noMatch}</p>
        {/each}
      </div>
    </div>
  {/if}
</div>

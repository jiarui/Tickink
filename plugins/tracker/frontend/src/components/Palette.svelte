<script lang="ts">
  import { tick } from 'svelte';
  import type { LibraryInfo } from '../lib/api/types';
  import { collectionHref, docHref, withDoc } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { i18n } from '../lib/i18n/index.svelte';
  import { isPaletteKey, matchItems, type PaletteItem } from '../lib/palette/palette';
  import { refOptions, loadRefOptions } from '../lib/refs/options.svelte';

  let { library }: { library: LibraryInfo | null } = $props();

  const messages = $derived(i18n.messages);
  let dialog = $state<HTMLDialogElement | null>(null);
  let input = $state<HTMLInputElement | null>(null);
  let listEl = $state<HTMLDivElement | null>(null);
  let pressedOnBackdrop = false;
  let open = $state(false);
  let query = $state('');
  let active = $state(0);

  // Ctrl/⌘+K 开关面板：全局的键，输在哪儿都响应。开着时再按一次是关。
  $effect(() => {
    const handler = (event: KeyboardEvent): void => {
      if (!isPaletteKey(event)) return;
      event.preventDefault();
      open = !open;
    };
    addEventListener('keydown', handler);
    return () => removeEventListener('keydown', handler);
  });

  $effect(() => {
    const element = dialog;
    if (element === null) return;
    if (open) {
      if (!element.open) element.showModal();
      query = '';
      active = 0;
      input?.focus();
    } else if (element.open) {
      element.close();
    }
  });

  // 打了字才取数：类型候选值按类型缓存，和引用字段的下拉框共用一份。集合页取过的不再发请求。
  $effect(() => {
    if (!open || query.trim() === '') return;
    const list = library?.collections ?? [];
    if (list.length === 0) return;
    const stops = [...new Set(list.map((item) => item.type))].map((type) => loadRefOptions(type, list));
    return () => {
      for (const stop of stops) stop();
    };
  });

  // 文档的候选：一次取全的编号加标题，按类型合并去重。只跟着候选值变，不跟着查询变：一万篇的库每敲一个字
  // 就重建一万项，时间和内存都花在这上面；匹配留在下面那一步。
  const docItems = $derived.by(() => {
    const out: PaletteItem[] = [];
    const seen = new Set<string>();
    for (const collection of library?.collections ?? []) {
      if (seen.has(collection.type)) continue;
      seen.add(collection.type);
      for (const option of refOptions.get(collection.type)) {
        out.push({
          key: 'doc:' + option.value,
          label: option.label,
          alias: option.value,
          detail: option.value,
          run: () => openDoc(option.value),
        });
      }
    }
    return out;
  });

  // 面板只做一件事：跳到一篇文档。集合、视图、设置这些地方顶栏和首页都够得着，不再重复一份。
  const items = $derived<PaletteItem[]>(docItems);

  // 没打字就不匹配，列表是空的。
  const shown = $derived(query.trim() === '' ? [] : matchItems(items, query));

  // 查询变了列表就变：光标收回到头上。
  $effect(() => {
    void shown.length;
    if (active >= shown.length) active = Math.max(0, shown.length - 1);
  });

  async function scrollActive(): Promise<void> {
    await tick();
    listEl?.querySelector('[data-active="true"]')?.scrollIntoView({ block: 'nearest' });
  }

  // 文档在哪个集合只有引擎知道：集合页上就着现在的筛选换一篇，别的地址走固定入口让它自己接。
  function openDoc(id: string): void {
    const current = router.route;
    const search = current.kind === 'collection' ? withDoc(current.search, { id, anchor: '' }) : null;
    void router.navigate(search !== null ? collectionHref(search) : docHref(id));
  }

  async function pick(index: number): Promise<void> {
    const item = shown[index];
    if (item === undefined) return;
    open = false;
    await item.run();
  }

  function onInputKeydown(event: KeyboardEvent): void {
    // 输入法组字时的方向键和回车是在选字。
    if (event.isComposing) return;
    if (event.key === 'ArrowDown') {
      event.preventDefault();
      active = Math.min(active + 1, shown.length - 1);
      void scrollActive();
    } else if (event.key === 'ArrowUp') {
      event.preventDefault();
      active = Math.max(active - 1, 0);
      void scrollActive();
    } else if (event.key === 'Enter') {
      event.preventDefault();
      void pick(active);
    }
  }

  // Esc 默认会关掉 <dialog>：拦下来走状态，列表的查询跟着清空。
  function onCancel(event: Event): void {
    event.preventDefault();
    open = false;
  }

  // 点在遮罩上关闭。按下和松开都得在遮罩上：从列表里拖动选字松到外面，不算。
  function onBackdropDown(event: PointerEvent): void {
    pressedOnBackdrop = event.target === dialog;
  }

  function onBackdropClick(event: MouseEvent): void {
    const onBackdrop = pressedOnBackdrop && event.target === dialog;
    pressedOnBackdrop = false;
    if (onBackdrop) open = false;
  }
</script>

<dialog
  bind:this={dialog}
  class="dialog palette"
  aria-label={messages.palette.placeholder}
  oncancel={onCancel}
  onpointerdown={onBackdropDown}
  onclick={onBackdropClick}
>
  <input
    bind:this={input}
    type="text"
    class="palette-input"
    role="combobox"
    aria-autocomplete="list"
    aria-expanded={shown.length > 0}
    aria-controls="palette-listbox"
    aria-activedescendant={shown.length > 0 ? `palette-option-${active}` : undefined}
    value={query}
    placeholder={messages.palette.placeholder}
    aria-label={messages.palette.placeholder}
    oninput={(event) => {
      query = (event.currentTarget as HTMLInputElement).value;
      active = 0;
    }}
    onkeydown={onInputKeydown}
  />
  <div class="palette-list" id="palette-listbox" role="listbox" bind:this={listEl}>
    {#each shown as item, index (item.key)}
      <button
        type="button"
        role="option"
        id={`palette-option-${index}`}
        aria-selected={index === active}
        class="palette-item"
        class:on={index === active}
        data-active={index === active}
        onpointerenter={() => (active = index)}
        onclick={() => void pick(index)}
      >
        <span class="palette-label">{item.label}</span>
        {#if item.detail !== undefined}
          <span class="palette-detail">{item.detail}</span>
        {/if}
      </button>
    {:else}
      {#if query.trim() !== ''}
        <p class="muted palette-empty">{messages.palette.empty}</p>
      {/if}
    {/each}
  </div>
  <p class="palette-keys">{messages.palette.keys}</p>
</dialog>

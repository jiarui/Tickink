<script module lang="ts">
  // 菜单里的一项。current 标出“现在就是它”，disabled 的不能点，hint 是右侧的小字（比如升降序）。
  export interface MenuItem {
    key: string;
    text: string;
    current?: boolean;
    disabled?: boolean;
    hint?: string;
  }
</script>

<script lang="ts">
  // 一个“⋯”按钮加一个菜单。卡片的“移到…”和看板列头的排序共用它：
  // 点外面关掉，Escape 关掉并把焦点还给按钮。
  let {
    label,
    title = '',
    text,
    items,
    onPick,
  }: {
    label: string;
    title?: string;
    // 给文字时按钮就写这几个字，不给保留原来的“⋯”。密度菜单要写出来才找得到。
    text?: string;
    // 可以给一个现算的函数：菜单关着时不算，打开才算。树里每一行都有一个“移到…”菜单，每一项都要扫一遍整棵树，
    // 画的时候就都算出来是平方级的白算。
    items: MenuItem[] | (() => MenuItem[]);
    onPick: (key: string) => void;
  } = $props();

  let open = $state(false);
  const shownItems = $derived(open ? (typeof items === 'function' ? items() : items) : []);
  let root: HTMLDivElement | undefined = $state();
  let button: HTMLButtonElement | undefined = $state();
  let list: HTMLDivElement | undefined = $state();

  function closeMenu(refocus: boolean): void {
    if (!open) return;
    open = false;
    if (refocus) button?.focus();
  }

  // 菜单开着时的 Escape 要拦下默认动作：菜单多半开在 <dialog> 里，Esc 的默认动作是关掉整个对话框，
  // 用户只是想收起菜单。菜单没开时照常放行，对话框该关就关。
  function onEscape(event: KeyboardEvent): void {
    if (event.key !== 'Escape' || !open) return;
    event.preventDefault();
    closeMenu(true);
  }

  // 上下键在能点的项之间循环，Home、End 跳到两头。role="menu" 对读屏承诺了这些键，
  // 不给的话键盘用户只能靠 Tab 一项项试。
  function onMenuKeydown(event: KeyboardEvent): void {
    if (event.key === 'Escape') {
      onEscape(event);
      return;
    }
    if (list === undefined) return;
    const items = [...list.querySelectorAll<HTMLButtonElement>('.popup-item:not([disabled])')];
    if (items.length === 0) return;
    const at = items.findIndex((item) => item === document.activeElement);
    let next = -1;
    if (event.key === 'ArrowDown') next = (at + 1) % items.length;
    else if (event.key === 'ArrowUp') next = (at - 1 + items.length) % items.length;
    else if (event.key === 'Home') next = 0;
    else if (event.key === 'End') next = items.length - 1;
    else return;
    event.preventDefault();
    items[next]?.focus();
  }

  $effect(() => {
    if (!open) return;
    const away = (event: MouseEvent): void => {
      if (root !== undefined && !root.contains(event.target as Node)) closeMenu(false);
    };
    addEventListener('mousedown', away);
    return () => removeEventListener('mousedown', away);
  });

  // 打开就把焦点交给菜单：键盘用户按了按钮就能上下走，不用再找进去。有“现在就是它”的那一项就从它起。
  $effect(() => {
    if (!open || list === undefined) return;
    const current = list.querySelector<HTMLButtonElement>('.popup-item[aria-current="true"]:not([disabled])');
    (current ?? list.querySelector<HTMLButtonElement>('.popup-item:not([disabled])'))?.focus();
  });

  function pick(key: string): void {
    closeMenu(true);
    onPick(key);
  }
</script>

<div class="popup" bind:this={root}>
  <button
    type="button"
    class="popup-button"
    class:with-text={text !== undefined}
    bind:this={button}
    aria-label={label}
    aria-haspopup="menu"
    aria-expanded={open}
    onclick={() => (open = !open)}
    onkeydown={onEscape}
  >
    {text ?? '⋯'}
  </button>
  {#if open}
    <div class="popup-list" role="menu" tabindex="-1" bind:this={list} onkeydown={onMenuKeydown}>
      {#if title !== ''}<span class="popup-title">{title}</span>{/if}
      {#each shownItems as item (item.key)}
        <button
          type="button"
          role="menuitem"
          class="popup-item"
          aria-current={item.current ? 'true' : undefined}
          disabled={item.disabled}
          onclick={() => pick(item.key)}
        >
          <span class="popup-text">{item.text}</span>
          {#if item.hint !== undefined}<span class="popup-hint" aria-hidden="true">{item.hint}</span>{/if}
        </button>
      {/each}
    </div>
  {/if}
</div>

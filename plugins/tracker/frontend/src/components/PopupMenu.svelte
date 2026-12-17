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
    items,
    onPick,
  }: {
    label: string;
    title?: string;
    items: MenuItem[];
    onPick: (key: string) => void;
  } = $props();

  let open = $state(false);
  let root: HTMLDivElement | undefined = $state();
  let button: HTMLButtonElement | undefined = $state();

  function closeMenu(refocus: boolean): void {
    if (!open) return;
    open = false;
    if (refocus) button?.focus();
  }

  $effect(() => {
    if (!open) return;
    const away = (event: MouseEvent): void => {
      if (root !== undefined && !root.contains(event.target as Node)) closeMenu(false);
    };
    addEventListener('mousedown', away);
    return () => removeEventListener('mousedown', away);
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
    bind:this={button}
    aria-label={label}
    aria-haspopup="menu"
    aria-expanded={open}
    onclick={() => (open = !open)}
    onkeydown={(event) => {
      if (event.key === 'Escape') closeMenu(true);
    }}
  >
    ⋯
  </button>
  {#if open}
    <div
      class="popup-list"
      role="menu"
      tabindex="-1"
      onkeydown={(event) => {
        if (event.key === 'Escape') closeMenu(true);
      }}
    >
      {#if title !== ''}<span class="popup-title">{title}</span>{/if}
      {#each items as item (item.key)}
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

<script lang="ts">
  import { i18n } from '../lib/i18n/index.svelte';
  import { inFile, sectionText, type Section } from '../lib/markdown/sections';
  import PopupMenu from './PopupMenu.svelte';

  let {
    section,
    index,
    disabled,
    onChange,
    onRename,
    onRemove,
    onFocus,
    onKeyDown,
    registerTextarea,
  }: {
    section: Section;
    // 这一栏在整篇分栏里的位置：改动都按它报回去。
    index: number;
    disabled: boolean;
    onChange: (index: number, text: string) => void;
    onRename: (index: number, title: string) => void;
    onRemove: (index: number) => void;
    onFocus: (index: number) => void;
    // 文本框里的按键。快捷键归编辑器管，文本框只负责把按键报上去。
    onKeyDown?: (event: KeyboardEvent) => void;
    // 把文本框交给编辑器：改名、加栏之后编辑器要把焦点放回去，它得拿到这一栏的文本框。栏卸载时报 null。
    registerTextarea?: (index: number, element: HTMLTextAreaElement | null) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  const text = $derived(sectionText(section));
  const menu = $derived([
    { key: 'rename', text: messages.doc.sectionRename },
    { key: 'delete', text: messages.doc.sectionDelete },
  ]);

  let textarea = $state<HTMLTextAreaElement | null>(null);
  let renameInput = $state<HTMLInputElement | null>(null);
  let renaming = $state(false);
  let draft = $state('');

  // 文本框跟着内容长高，整栏一起滚动。高度写在 style 上，不拿视口高度当最小高度。
  // 最后一栏会被 flex 拉到底，拉满之后的高度不是内容的高度：量的时候先不拉，量完再还回去。
  function fit(): void {
    if (textarea === null) return;
    textarea.style.flexGrow = '0';
    textarea.style.height = 'auto';
    const height = textarea.scrollHeight;
    textarea.style.height = `${height}px`;
    textarea.style.flexGrow = '';
  }

  // 只在这里量：内容变了之后量一次。输入事件里再量一次是重复的，每敲一个字要强制排两次版。
  $effect(() => {
    void text;
    fit();
  });

  // 文本框挂上、换掉、卸下都报给编辑器一次；卸下时 bind:this 已经是 null。
  $effect(() => {
    registerTextarea?.(index, textarea);
  });

  $effect(() => {
    if (renaming) {
      renameInput?.focus();
      renameInput?.select();
    }
  });

  function startRename(): void {
    draft = section.title ?? '';
    renaming = true;
  }

  function commitRename(): void {
    if (!renaming) return;
    renaming = false;
    const title = draft.trim();
    // 没变的、空的、以 # 开头的（会被当成标题记号）都不改。
    if (title === '' || title === section.title || title.startsWith('#')) return;
    onRename(index, title);
  }

  function renameKey(event: KeyboardEvent): void {
    // 输入法组字时的回车是在选字，不是确认。
    if (event.isComposing) return;
    if (event.key === 'Enter') {
      event.preventDefault();
      commitRename();
    } else if (event.key === 'Escape') {
      event.preventDefault();
      renaming = false;
    }
  }
</script>

<section class="editor-section">
  {#if section.title !== null}
    <div class="section-head">
      {#if renaming}
        <input
          bind:this={renameInput}
          type="text"
          class="section-rename"
          value={draft}
          aria-label={messages.doc.sectionTitle}
          oninput={(event) => (draft = event.currentTarget.value)}
          onkeydown={renameKey}
          onblur={commitRename}
        />
      {:else}
        <h2 class="section-title">{section.title === '' ? messages.doc.noTitle : section.title}</h2>
        {#if inFile(section)}
          <PopupMenu
            label={messages.doc.sectionMenu}
            items={menu}
            onPick={(key) => (key === 'rename' ? startRename() : onRemove(index))}
          />
        {/if}
      {/if}
    </div>
  {/if}

  <textarea
    bind:this={textarea}
    class="editor-text"
    data-section={index}
    value={text}
    {disabled}
    spellcheck="false"
    aria-label={section.title === null ? messages.doc.body : section.title}
    oninput={(event) => onChange(index, (event.currentTarget as HTMLTextAreaElement).value)}
    onfocus={() => onFocus(index)}
    onkeydown={onKeyDown}
  ></textarea>
</section>

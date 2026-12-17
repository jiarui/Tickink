<script lang="ts">
  import { tick } from 'svelte';
  import {
    addSection,
    hasText,
    removeSection,
    renameSection,
    sectionText,
    setSectionText,
    showsIntro,
    type Section,
  } from '../lib/markdown/sections';
  import { insertAtCursor } from '../lib/upload/upload';
  import { i18n } from '../lib/i18n/index.svelte';
  import ConfirmDialog from './ConfirmDialog.svelte';
  import SectionBox from './SectionBox.svelte';

  let {
    sections,
    declared = [],
    disabled,
    onChange,
    onUpload,
    hint,
  }: {
    // 正文分成的栏，第 0 栏是第一个二级标题之前的内容。规则在 lib/markdown/sections.ts。
    sections: Section[];
    // 类型声明的小节：删不掉，只能清空。
    declared?: readonly string[];
    disabled: boolean;
    onChange: (sections: Section[]) => void;
    // 不给就是这一篇还不能插附件（还没有文件的草稿）：选择、粘贴和拖放都不收。
    onUpload?: (file: File) => Promise<string | null>;
    // 工具栏左侧的提示文字，不写是附件的那一句。
    hint?: string;
  } = $props();

  const messages = $derived(i18n.messages);
  // 第一栏只在有内容、或者没有别的栏时才显示；每个栏带着它在 sections 里的位置。
  const boxes = $derived(
    sections.map((section, index) => ({ section, index })).filter(({ index }) => index > 0 || showsIntro(sections)),
  );

  let root = $state<HTMLDivElement | null>(null);
  let input = $state<HTMLInputElement | null>(null);
  let dragging = $state(false);
  // 最后聚焦的那一栏：粘贴和拖进来的附件插到它的光标处。
  let active = $state<number | null>(null);
  let adding = $state(false);
  let draft = $state('');
  let addInput = $state<HTMLInputElement | null>(null);
  let pendingRemove = $state<number | null>(null);
  const taken = $derived(sections.some((section) => section.title === draft.trim()));

  function textareaOf(index: number): HTMLTextAreaElement | null {
    return root?.querySelector<HTMLTextAreaElement>(`[data-section="${index}"]`) ?? null;
  }

  function change(index: number, text: string): void {
    onChange(setSectionText(sections, index, text));
  }

  async function rename(index: number, title: string): Promise<void> {
    onChange(renameSection(sections, index, title));
    // 改过名的栏是重新画出来的，焦点要重新给。
    await tick();
    textareaOf(index)?.focus();
  }

  // 没有内容的栏直接删；有内容的先问一句。
  function requestRemove(index: number): void {
    if (hasText(sections[index])) pendingRemove = index;
    else onChange(removeSection(sections, index, declared));
  }

  function confirmRemove(): void {
    if (pendingRemove === null) return;
    onChange(removeSection(sections, pendingRemove, declared));
    pendingRemove = null;
  }

  $effect(() => {
    if (adding) addInput?.focus();
  });

  function addKey(event: KeyboardEvent): void {
    // 输入法组字时的回车是在选字，不是确认。
    if (event.isComposing) return;
    if (event.key === 'Enter') {
      event.preventDefault();
      void add();
    } else if (event.key === 'Escape') {
      event.preventDefault();
      adding = false;
    }
  }

  async function add(): Promise<void> {
    const title = draft.trim();
    // 以 # 开头的会被当成标题记号，不让用。
    if (title === '' || title.startsWith('#') || taken) return;
    adding = false;
    const next = addSection(sections, title);
    onChange(next);
    await tick();
    textareaOf(next.length - 1)?.focus();
  }

  async function upload(files: File[]): Promise<void> {
    if (onUpload === undefined || files.length === 0 || root === null) return;
    const snippets: string[] = [];
    for (const file of files) {
      const snippet = await onUpload(file);
      if (snippet !== null) snippets.push(snippet);
    }
    // 没有栏聚焦过时插到第一栏。
    const textarea = textareaOf(active ?? boxes[0]?.index ?? 0);
    if (snippets.length === 0 || textarea === null) return;

    const index = Number(textarea.dataset.section ?? 0);
    const inserted = insertAtCursor(
      sectionText(sections[index]),
      textarea.selectionStart,
      textarea.selectionEnd,
      snippets.join('\n'),
    );
    onChange(setSectionText(sections, index, inserted.value));
    await tick();
    textarea.focus();
    textarea.setSelectionRange(inserted.caret, inserted.caret);
  }

  async function onPaste(event: ClipboardEvent): Promise<void> {
    const files = Array.from(event.clipboardData?.files ?? []);
    if (files.length === 0) return;
    event.preventDefault();
    await upload(files);
  }

  function onDragOver(event: DragEvent): void {
    if (disabled) return;
    event.preventDefault();
    dragging = true;
  }

  async function onDrop(event: DragEvent): Promise<void> {
    event.preventDefault();
    dragging = false;
    if (disabled) return;
    // 拖到哪一栏就插到那一栏的光标处。
    const box = (event.target as HTMLElement).closest<HTMLTextAreaElement>('[data-section]');
    if (box !== null) active = Number(box.dataset.section ?? 0);
    await upload(Array.from(event.dataTransfer?.files ?? []));
  }

  async function onPick(event: Event): Promise<void> {
    const element = event.currentTarget as HTMLInputElement;
    await upload(Array.from(element.files ?? []));
    element.value = '';
  }
</script>

<div
  bind:this={root}
  class="editor"
  class:dragging
  role="group"
  aria-label={messages.doc.body}
  ondragover={onDragOver}
  ondragleave={() => (dragging = false)}
  ondrop={onDrop}
  onpaste={onPaste}
>
  <div class="editor-toolbar">
    <span class="editor-hint">{hint ?? messages.upload.hint}</span>
    {#if onUpload !== undefined}
      <button type="button" class="button ghost small" disabled={disabled} onclick={() => input?.click()}>
        {messages.doc.attach}
      </button>
      <input bind:this={input} class="visually-hidden" type="file" multiple onchange={onPick} />
    {/if}
  </div>

  <div class="editor-sections">
    {#each boxes as box (`${box.index}:${box.section.title || ''}`)}
      <SectionBox
        section={box.section}
        index={box.index}
        {disabled}
        onChange={change}
        onRename={(index, title) => void rename(index, title)}
        onRemove={requestRemove}
        onFocus={(index) => (active = index)}
      />
    {/each}
  </div>

  {#if !disabled}
    <div class="editor-add">
      {#if adding}
        <input
          bind:this={addInput}
          type="text"
          class="section-rename"
          class:invalid={taken}
          value={draft}
          placeholder={messages.doc.sectionTitle}
          aria-label={messages.doc.sectionTitle}
          aria-invalid={taken}
          oninput={(event) => (draft = event.currentTarget.value)}
          onkeydown={addKey}
          onblur={() => (adding = false)}
        />
        {#if taken}<span class="editor-add-error" role="alert">{messages.doc.sectionExists}</span>{/if}
      {:else}
        <button
          type="button"
          class="button ghost small"
          onclick={() => {
            draft = '';
            adding = true;
          }}
        >
          {messages.doc.sectionAdd}
        </button>
      {/if}
    </div>
  {/if}
</div>

<ConfirmDialog
  open={pendingRemove !== null}
  title={messages.doc.sectionDeleteTitle}
  body={messages.doc.sectionDeleteBody(sections[pendingRemove ?? 0].title ?? '')}
  confirmLabel={messages.doc.sectionDelete}
  cancelLabel={messages.doc.cancel}
  danger={true}
  onConfirm={confirmRemove}
  onCancel={() => (pendingRemove = null)}
/>

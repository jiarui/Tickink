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
  import { isInsertDateKey, localDate } from '../lib/editor/date';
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
  // 最后聚焦的那一栏：粘贴和拖进来的附件、插入的日期都插到它的光标处。
  let active = $state<number | null>(null);
  let adding = $state(false);
  let draft = $state('');
  let addInput = $state<HTMLInputElement | null>(null);
  let pendingRemove = $state<number | null>(null);
  const taken = $derived(sections.some((section) => section.title === draft.trim()));

  // 每一栏的文本框由栏自己登记上来：改名、加栏之后要把焦点放回去，编辑器得拿到那一栏的文本框。
  // 不按 data-section 去查 DOM：那要靠栏的模板长什么样，模板一改焦点就悄悄丢了。
  const textareas = new Map<number, HTMLTextAreaElement>();

  function registerTextarea(index: number, element: HTMLTextAreaElement | null): void {
    if (element === null) textareas.delete(index);
    else textareas.set(index, element);
  }

  function textareaOf(index: number): HTMLTextAreaElement | null {
    return textareas.get(index) ?? null;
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

  // 把一段文字插到最后聚焦的那一栏的光标处，选中了的替换掉；没有栏聚焦过时插到第一栏。
  // 插完把焦点和光标还到插入处。怎么插由调用的一方定：附件是一段独立的 Markdown，日期照光标原样插。
  async function insert(
    build: (value: string, start: number, end: number) => { value: string; caret: number },
  ): Promise<void> {
    const textarea = textareaOf(active ?? boxes[0]?.index ?? 0);
    if (textarea === null) return;

    const index = Number(textarea.dataset.section ?? 0);
    const inserted = build(sectionText(sections[index]), textarea.selectionStart, textarea.selectionEnd);
    onChange(setSectionText(sections, index, inserted.value));
    await tick();
    textarea.focus();
    textarea.setSelectionRange(inserted.caret, inserted.caret);
  }

  async function upload(files: File[]): Promise<void> {
    if (onUpload === undefined || files.length === 0 || root === null) return;
    const snippets: string[] = [];
    for (const file of files) {
      const snippet = await onUpload(file);
      if (snippet !== null) snippets.push(snippet);
    }
    if (snippets.length === 0) return;
    await insert((value, start, end) => insertAtCursor(value, start, end, snippets.join('\n')));
  }

  // 只插日期本身，不带列表符号和冒号：栏里怎么写是人的约定，编辑器不替人定。
  function insertDate(): void {
    const date = localDate();
    void insert((value, start, end) => ({ value: value.slice(0, start) + date + value.slice(end), caret: start + date.length }));
  }

  function onKeydown(event: KeyboardEvent): void {
    // 只读的文档里文本框本来就禁用，这里再挡一道。
    if (disabled || !isInsertDateKey(event)) return;
    event.preventDefault();
    insertDate();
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
    <button type="button" class="button ghost small" disabled={disabled} onclick={insertDate}>
      {messages.doc.insertDate}
    </button>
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
        onKeyDown={onKeydown}
        {registerTextarea}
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

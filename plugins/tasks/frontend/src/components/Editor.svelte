<script lang="ts">
  import { tick } from 'svelte';
  import { insertAtCursor } from '../lib/upload/upload';
  import { i18n } from '../lib/i18n/index.svelte';

  let {
    value,
    disabled,
    onChange,
    onUpload,
  }: {
    value: string;
    disabled: boolean;
    onChange: (value: string) => void;
    onUpload: (file: File) => Promise<string | null>;
  } = $props();

  const messages = $derived(i18n.messages);
  let textarea = $state<HTMLTextAreaElement | null>(null);
  let input = $state<HTMLInputElement | null>(null);
  let dragging = $state(false);

  function onInput(event: Event): void {
    onChange((event.currentTarget as HTMLTextAreaElement).value);
  }

  async function upload(files: File[]): Promise<void> {
    if (files.length === 0) return;
    const snippets: string[] = [];
    for (const file of files) {
      const snippet = await onUpload(file);
      if (snippet !== null) snippets.push(snippet);
    }
    if (snippets.length === 0 || textarea === null) return;

    const start = textarea.selectionStart;
    const end = textarea.selectionEnd;
    const inserted = insertAtCursor(value, start, end, snippets.join('\n'));
    onChange(inserted.value);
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
    await upload(Array.from(event.dataTransfer?.files ?? []));
  }

  async function onPick(event: Event): Promise<void> {
    const element = event.currentTarget as HTMLInputElement;
    await upload(Array.from(element.files ?? []));
    element.value = '';
  }
</script>

<div
  class="editor"
  class:dragging
  role="group"
  aria-label={messages.doc.body}
  ondragover={onDragOver}
  ondragleave={() => (dragging = false)}
  ondrop={onDrop}
>
  <div class="editor-toolbar">
    <span class="editor-hint">{messages.upload.hint}</span>
    <button type="button" class="button ghost small" disabled={disabled} onclick={() => input?.click()}>
      {messages.doc.attach}
    </button>
    <input bind:this={input} class="visually-hidden" type="file" multiple onchange={onPick} />
  </div>

  <textarea
    bind:this={textarea}
    class="editor-text"
    value={value}
    disabled={disabled}
    spellcheck="false"
    oninput={onInput}
    onpaste={onPaste}
  ></textarea>
</div>

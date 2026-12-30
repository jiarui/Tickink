<script lang="ts">
  import type { Collection, Doc, FieldValue, TypeDef } from '../lib/api/types';
  import type { Section } from '../lib/markdown/sections';
  import type { CreateTarget } from '../lib/state/draft';
  import { i18n } from '../lib/i18n/index.svelte';
  import Editor from './Editor.svelte';
  import Preview from './Preview.svelte';
  import TracePanel from './TracePanel.svelte';

  let {
    doc,
    showingDraft,
    showRaw,
    editing,
    editable,
    sections,
    declared,
    body,
    anchor,
    fields,
    types,
    collections,
    savedVersion,
    onSectionsChange,
    onUpload,
    onOpenDoc,
    onDraft,
    onField,
    onRefCreated,
  }: {
    doc: Doc;
    showingDraft: boolean;
    showRaw: boolean;
    editing: boolean;
    editable: boolean;
    sections: Section[];
    // 类型声明的小节，进编辑时按这一篇自己的取值挑好了：空栏和“删不掉”都认这一份。规则在 lib/markdown/declared.ts。
    declared: readonly string[];
    body: string;
    anchor: string;
    fields: Record<string, FieldValue>;
    types: TypeDef[];
    collections: Collection[];
    savedVersion: number;
    onSectionsChange: (sections: Section[]) => void;
    onUpload?: (file: File) => Promise<string | null>;
    onOpenDoc: (id: string, anchor: string) => void;
    onDraft?: (target: CreateTarget) => void;
    onField: (name: string, value: FieldValue) => void;
    onRefCreated: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
</script>

{#if showRaw}
  {#if doc.raw === null}
    <p class="muted">{messages.doc.readonly}</p>
  {:else}
    <pre class="raw">{doc.raw}</pre>
  {/if}
{:else if editing}
  <!-- 草稿还没有文件，附件没处放：保存之后才能插。 -->
  <Editor
    {sections}
    {declared}
    disabled={!editable}
    onChange={onSectionsChange}
    onUpload={showingDraft ? undefined : onUpload}
    hint={showingDraft ? messages.upload.draftHint : undefined}
  />
{:else}
  <Preview id={doc.id} markdown={body} {anchor} {onOpenDoc} />
{/if}

<!-- 正文下面的追溯面板：这一篇的上游、下游和相关，每一篇都能再展开。
     它是正文栏的第二个孩子：正文栏是纵向弹性布局，正文让出多高它就占多高。
     看原始文件时不画；草稿还没有文件，既没有上游，也没有谁指向它。 -->
{#if !showRaw && !showingDraft}
  <div class="doc-panels">
    <TracePanel
      {doc}
      {fields}
      {types}
      {collections}
      version={savedVersion}
      canCreate={editable}
      {onOpenDoc}
      {onDraft}
      onField={editable ? onField : undefined}
      {onRefCreated}
    />
  </div>
{/if}

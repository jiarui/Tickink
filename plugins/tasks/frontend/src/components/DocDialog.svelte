<script lang="ts">
  import { untrack } from 'svelte';
  import { fetchDoc, fetchTypes, saveDoc, deleteDoc, uploadAttachment } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import type { Collection, Doc, Facets, FieldValue, TypeDef } from '../lib/api/types';
  import Banner from './Banner.svelte';
  import ConfirmDialog from './ConfirmDialog.svelte';
  import Editor from './Editor.svelte';
  import IssueList from './IssueList.svelte';
  import Preview from './Preview.svelte';
  import PropertyPanel from './PropertyPanel.svelte';
  import { SaveController, type SaveStatus } from '../lib/save/controller';
  import { setActiveFlush } from '../lib/save/active';
  import { setNavigationGuard } from '../lib/router/router.svelte';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import { isUploadable, maxUploadBytes, uploadName } from '../lib/upload/upload';
  import { allBlank, assemble, splitBody, withDeclared, type Section } from '../lib/markdown/sections';

  let {
    id,
    anchor = '',
    collections = [],
    facets = null,
    focusField = null,
    onClose,
    onOpenDoc,
    onChanged,
    onFocused,
  }: {
    id: string;
    anchor?: string;
    // 库里的集合。属性面板按 ref 字段的 of 从这里找出该去哪个集合里找候选值。
    collections: Collection[];
    // 文档所在集合的聚合。属性面板用它给字符串列表字段提候选值。
    facets?: Facets | null;
    // 打开后把焦点放到这个字段上并全选。刚新建的文档用它把占位的标题交到用户手里。
    focusField?: string | null;
    // 关闭是一次导航，由集合页决定去哪个地址，所以和别的跳转一样过离开守卫。
    onClose: () => void;
    onOpenDoc: (id: string, anchor: string) => void;
    // 这次打开期间改过东西：关掉或者换到别的文档时告诉后面的那一页重新取数。
    onChanged: () => void;
    onFocused?: () => void;
  } = $props();

  let dialog = $state<HTMLDialogElement | undefined>();

  let doc = $state<Doc | null>(null);
  let types = $state<TypeDef[]>([]);
  let type = $state<TypeDef | null>(null);
  let loadError = $state<unknown>(null);
  let loading = $state(true);

  // 正文按二级标题分成栏来编辑，拼回去就是保存的正文。规则在 lib/markdown/sections.ts。
  let sections = $state<Section[]>([]);
  const body = $derived(assemble(sections));
  let fields = $state<Record<string, FieldValue>>({});
  let tags = $state<string[]>([]);
  let status = $state<SaveStatus>('idle');
  let saveError = $state<unknown>(null);
  let controller = $state<SaveController | null>(null);

  // 打开是阅读，点“编辑”才换编辑器。正文是空的（多半是刚新建的）直接进编辑。
  let editing = $state(false);
  let showRaw = $state(false);
  let deleteOpen = $state(false);
  let deleting = $state(false);
  let deleteError = $state<unknown>(null);
  let uploadError = $state<unknown>(null);
  let uploading = $state(false);
  let reloadToken = $state(0);
  let lastRefresh = 0;
  let lastReload = 0;
  let session = 0;
  let changed = false;
  let pressedOnBackdrop = false;

  const messages = $derived(i18n.messages);
  const title = $derived(typeof fields['title'] === 'string' ? (fields['title'] as string) : (doc?.title ?? ''));
  const editable = $derived(doc?.editable ?? false);
  // 焦点请求是给某一篇的。集合页在新建之前就记下“焦点放到标题上”，这时弹窗里还是上一篇：
  // 等请求的那一篇载入了再交给属性面板，否则会在上一篇的标题上全选，随后值一换全选就没了。
  const focusFor = $derived(doc !== null && doc.id === id ? focusField : null);
  const statusText = $derived(
    status === 'saving'
      ? messages.doc.saving
      : status === 'dirty'
        ? messages.doc.dirty
        : status === 'saved'
          ? messages.doc.saved
          : status === 'error'
            ? messages.doc.failed
            : '',
  );

  $effect(() => {
    const element = dialog;
    if (element === undefined || element.open) return;
    // 打开它的是哪张卡片或哪一行：关掉之后把焦点还回去。
    const opener = document.activeElement instanceof HTMLElement ? document.activeElement : null;
    const cardId = opener?.closest('[data-id]')?.getAttribute('data-id') ?? null;
    // 上一次留下的请求作废：那是另一篇、另一个时候的事了。
    untrack(() => cardFocus.clear());
    element.showModal();
    return () => {
      element.close();
      // 模态框刚关掉的那个回合里，页面其余部分还不可交互，这时聚焦不生效；推到下一个回合。
      setTimeout(() => {
        // 改过东西时后面的各列重新取过数，原来那一张已经被换掉，等新卡片出现后再聚焦。
        if (opener?.isConnected) opener.focus();
        else if (cardId !== null) cardFocus.request(cardId);
      }, 0);
    };
  });

  $effect(() => {
    const docId = id;
    const lang = i18n.lang;
    const token = refresh.token;
    const reload = reloadToken;
    // 强制重扫只在令牌变的那一次：之后切换语言、点刷新带来的重跑照常走引擎的节流。
    const force = token !== lastRefresh || reload !== lastReload;
    lastRefresh = token;
    lastReload = reload;
    const abort = new AbortController();
    loading = true;

    (async () => {
      const loaded = await fetchDoc(docId, lang, force, abort.signal);
      const loadedTypes = await fetchTypes(lang, force, abort.signal);
      if (abort.signal.aborted) return;
      doc = loaded;
      types = loadedTypes;
      type = loadedTypes.find((item) => item.name === loaded.type) ?? null;
      sections = withDeclared(splitBody(loaded.body ?? ''), type?.sections ?? []);
      fields = { ...loaded.fields };
      tags = [...loaded.tags];
      loadError = null;
      saveError = null;
      uploadError = null;
      showRaw = false;
      // 每一栏都是空的（只有标题也算），或者正文还是类型模板的原样，多半是刚新建的：直接进编辑。
      const fromTemplate = type?.bodyTemplate !== undefined && body === type.bodyTemplate;
      editing = allBlank(sections) || fromTemplate;
      setController(loaded);
    })()
      .catch((problem) => {
        if (!isAbort(problem)) loadError = problem;
      })
      .finally(() => {
        if (!abort.signal.aborted) loading = false;
      });

    return () => {
      abort.abort();
      controller?.flushKeepalive();
      controller?.dispose();
      controller = null;
    };
  });

  $effect(() => {
    const active = controller;
    if (active === null) return;
    setNavigationGuard(async () => {
      await active.flush();
      return active.state !== 'conflict' && active.state !== 'error';
    });
    setActiveFlush(async () => {
      await active.flush();
      return active.state !== 'conflict' && active.state !== 'error';
    });
    return () => {
      setNavigationGuard(null);
      setActiveFlush(null);
    };
  });

  $effect(() => {
    document.title = (title || messages.doc.noTitle) + ' · TickInk';
  });

  // 改动过的标记跟着文档走：换到别的文档也算把上一篇关掉了。
  $effect(() => {
    void id;
    changed = false;
    return () => {
      if (changed) onChanged();
    };
  });

  $effect(() => {
    const handler = (): void => controller?.flushKeepalive();
    addEventListener('pagehide', handler);
    return () => removeEventListener('pagehide', handler);
  });

  $effect(() => {
    const handler = (event: KeyboardEvent): void => {
      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 's') {
        event.preventDefault();
        void controller?.flush();
      }
    };
    addEventListener('keydown', handler);
    return () => removeEventListener('keydown', handler);
  });

  function setController(loaded: Doc): void {
    controller?.dispose();
    status = 'idle';
    if (!loaded.editable) {
      controller = null;
      return;
    }
    const docId = loaded.id;
    // 每建一个控制器换一个会话号：A 保存途中切到 B 又切回来，旧控制器的响应凭它作废。
    const mine = ++session;
    controller = new SaveController({
      rev: loaded.rev,
      send: async (request, options) => {
        const saved = await saveDoc(loaded.id, i18n.lang, request, options);
        // 已经换到别的文档（或者这一篇重新载入过）时，这次迟到的响应不能把旧 rev 写到新页面上。
        if (session === mine && doc?.id === docId) {
          doc = { ...doc, rev: saved.rev, issues: saved.issues, hasErrors: saved.hasErrors, title: saved.title };
        }
        return saved;
      },
      onChange: (next, detail) => {
        status = next;
        if (detail.error !== undefined) saveError = detail.error;
        if (next === 'saved') {
          saveError = null;
          changed = true;
        }
        if (detail.fields !== undefined) {
          const managed: Record<string, FieldValue> = {};
          for (const field of type?.fields ?? []) {
            if (field.managed !== undefined && field.name in detail.fields) {
              managed[field.name] = detail.fields[field.name] ?? null;
            }
          }
          if (Object.keys(managed).length > 0) fields = { ...fields, ...managed };
        }
      },
    });
  }

  function onSectionsChange(next: Section[]): void {
    sections = next;
    controller?.bodyChanged(assemble(next));
  }

  function onField(name: string, value: FieldValue): void {
    fields = { ...fields, [name]: value };
    controller?.fieldsChanged({ [name]: value });
  }

  // 键入的文字：停下再存，不然每敲一个字都是一次保存。离开守卫和“立即保存”照常把等着的改动发出去。
  function onFieldInput(name: string, value: FieldValue): void {
    fields = { ...fields, [name]: value };
    controller?.fieldsChanged({ [name]: value }, { debounce: true });
  }

  function onTags(next: string[]): void {
    tags = next;
    controller?.fieldsChanged({ tags: next.length === 0 ? null : next });
  }

  // 就地新建出来的文档在别的集合里：后面的列表和候选值要马上重取，不等关掉弹窗。
  function refCreated(): void {
    changed = true;
    onChanged();
  }

  function toggleEditing(): void {
    if (editing) {
      editing = false;
      void controller?.flush();
    } else {
      // 每次进编辑都按现在的正文重新分栏：上一次在一栏里写下的二级标题，这时成为新的一栏。
      // 不在打字的途中拆，免得打断输入法。
      sections = withDeclared(splitBody(body), type?.sections ?? []);
      editing = true;
    }
  }

  async function reload(): Promise<void> {
    controller?.discard();
    reloadToken += 1;
  }

  async function overwrite(): Promise<void> {
    await controller?.overwrite();
  }

  async function remove(): Promise<void> {
    if (doc === null) return;
    deleting = true;
    deleteError = null;
    controller?.discard();
    try {
      await deleteDoc(doc.id, doc.rev);
      deleteOpen = false;
      changed = true;
      onClose();
    } catch (problem) {
      deleteError = problem;
    } finally {
      deleting = false;
    }
  }

  async function upload(file: File): Promise<string | null> {
    if (doc === null) return null;
    if (file.size > maxUploadBytes) {
      uploadError = new Error(messages.upload.tooLarge);
      return null;
    }
    if (!isUploadable(file)) {
      uploadError = new Error(messages.upload.unsupported);
      return null;
    }
    uploading = true;
    uploadError = null;
    try {
      const name = uploadName(file);
      const result = await uploadAttachment(doc.id, name, file);
      const alt = name.replace(/[[\]]/g, '');
      return `![${alt}](${result.path})`;
    } catch (problem) {
      uploadError = problem;
      return null;
    } finally {
      uploading = false;
    }
  }

  // 点在遮罩上关闭。按下和松开都得在遮罩上：从正文里选字选到外面松手，不算。
  function onBackdropDown(event: PointerEvent): void {
    pressedOnBackdrop = event.target === dialog;
  }

  function onBackdropClick(event: MouseEvent): void {
    const onBackdrop = pressedOnBackdrop && event.target === dialog;
    pressedOnBackdrop = false;
    if (onBackdrop) onClose();
  }

  // Esc 默认会直接关掉 <dialog>。这里拦下来走导航，未保存的改动才来得及过守卫。
  function onCancel(event: Event): void {
    event.preventDefault();
    onClose();
  }
</script>

<dialog
  bind:this={dialog}
  class="dialog doc-dialog"
  aria-labelledby="doc-title"
  oncancel={onCancel}
  onpointerdown={onBackdropDown}
  onclick={onBackdropClick}
>
  {#if loadError !== null}
    <div class="doc-dialog-message">
      <Banner tone="error" title={messages.app.unexpected}>
        <p>{errorText(loadError, i18n.lang)}</p>
        <button type="button" class="button ghost" onclick={onClose}>{messages.doc.close}</button>
      </Banner>
    </div>
  {:else if doc === null}
    <div class="doc-dialog-message">
      <p class="muted">{loading ? messages.doc.loading : messages.doc.missing}</p>
      {#if !loading}<button type="button" class="button ghost" onclick={onClose}>{messages.doc.close}</button>{/if}
    </div>
  {:else}
    <header class="doc-header">
      <div class="doc-heading">
        <h1 id="doc-title">{title || messages.doc.noTitle}</h1>
        <span class="muted">
          {doc.id}{#if doc.folder} · {doc.collection}/{doc.folder}{/if}
        </span>
      </div>

      <div class="doc-actions">
        {#if editable}
          <span class="save-status" class:error={status === 'error'} class:conflict={status === 'conflict'}>
            {uploading ? messages.upload.uploading : statusText}
          </span>
          <button
            type="button"
            class="button ghost small"
            disabled={status !== 'dirty' && status !== 'error'}
            onclick={() => void controller?.flush()}
          >
            {messages.doc.saveNow}
          </button>
          {#if !showRaw}
            <button type="button" class="button ghost small" class:on={editing} aria-pressed={editing} onclick={toggleEditing}>
              {editing ? messages.doc.done : messages.doc.edit}
            </button>
          {/if}
        {/if}
        <button type="button" class="button ghost small" class:on={showRaw} aria-pressed={showRaw} onclick={() => (showRaw = !showRaw)}>
          {messages.doc.raw}
        </button>
        <button type="button" class="button small danger" onclick={() => (deleteOpen = true)}>{messages.doc.delete}</button>
        <button type="button" class="doc-close" aria-label={messages.doc.close} onclick={onClose}>×</button>
      </div>
    </header>

    {#if !editable}
      <Banner tone="warning" title={messages.doc.readonly}></Banner>
    {/if}

    {#if status === 'conflict'}
      <Banner tone="warning" title={messages.doc.conflict}>
        <p>{messages.doc.conflictHint}</p>
        <div class="actions">
          <button type="button" class="button" onclick={() => void reload()}>{messages.doc.reload}</button>
          <button type="button" class="button primary" onclick={() => void overwrite()}>{messages.doc.overwrite}</button>
        </div>
      </Banner>
    {/if}

    {#if status === 'error' && saveError !== null}
      <Banner tone="error" title={messages.doc.failed}>
        <p>{errorText(saveError, i18n.lang)}</p>
      </Banner>
    {/if}

    {#if uploadError !== null}
      <Banner tone="error" title={messages.upload.failed}>
        <p>{errorText(uploadError, i18n.lang)}</p>
      </Banner>
    {/if}

    {#if doc.issues.length > 0}
      <Banner tone={doc.hasErrors ? 'error' : 'warning'} title={messages.doc.issues}>
        <IssueList issues={doc.issues} lang={i18n.lang} />
      </Banner>
    {/if}

    <div class="doc-body">
      <div class="doc-main">
        {#if showRaw}
          {#if doc.raw === null}
            <p class="muted">{messages.doc.readonly}</p>
          {:else}
            <pre class="raw">{doc.raw}</pre>
          {/if}
        {:else if editing}
          <Editor
            sections={sections}
            declared={type?.sections ?? []}
            disabled={!editable}
            onChange={onSectionsChange}
            onUpload={upload}
          />
        {:else}
          <Preview id={doc.id} markdown={body} anchor={anchor} onOpenDoc={onOpenDoc} />
        {/if}
      </div>

      {#if type !== null}
        <PropertyPanel
          {type}
          values={fields}
          {tags}
          collection={doc.collection}
          folder={doc.folder}
          {collections}
          {types}
          {facets}
          focusField={focusFor}
          disabled={!editable}
          onField={onField}
          onFieldInput={onFieldInput}
          onTags={onTags}
          onRefCreated={refCreated}
          {onFocused}
        />
      {/if}
    </div>
  {/if}
</dialog>

<ConfirmDialog
  open={deleteOpen}
  title={messages.doc.deleteTitle}
  body={messages.doc.deleteBody}
  confirmLabel={messages.doc.confirmDelete}
  cancelLabel={messages.doc.cancel}
  danger={true}
  busy={deleting}
  error={deleteError}
  onConfirm={() => void remove()}
  onCancel={() => (deleteOpen = false)}
/>

<script lang="ts">
  import { fetchDoc, fetchTypes, saveDoc, deleteDoc, uploadAttachment } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import type { Doc, FieldValue, TypeDef } from '../lib/api/types';
  import Banner from '../components/Banner.svelte';
  import ConfirmDialog from '../components/ConfirmDialog.svelte';
  import Editor from '../components/Editor.svelte';
  import IssueList from '../components/IssueList.svelte';
  import Preview from '../components/Preview.svelte';
  import PropertyPanel from '../components/PropertyPanel.svelte';
  import { SaveController, type SaveStatus } from '../lib/save/controller';
  import { setActiveFlush } from '../lib/save/active';
  import { setNavigationGuard, router } from '../lib/router/router.svelte';
  import { collectionHref, docHref, homeHref } from '../lib/router/route';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import { isUploadable, maxUploadBytes, uploadName } from '../lib/upload/upload';

  let { id, anchor = '' }: { id: string; anchor?: string } = $props();

  type Mode = 'edit' | 'preview' | 'split';

  function readMode(): Mode {
    try {
      const saved = localStorage.getItem('tickink.docMode');
      if (saved === 'edit' || saved === 'preview' || saved === 'split') return saved;
    } catch {
      // 读不到就用默认。
    }
    return 'split';
  }

  let doc = $state<Doc | null>(null);
  let type = $state<TypeDef | null>(null);
  let loadError = $state<unknown>(null);
  let loading = $state(true);

  let body = $state('');
  let fields = $state<Record<string, FieldValue>>({});
  let tags = $state<string[]>([]);
  let status = $state<SaveStatus>('idle');
  let saveError = $state<unknown>(null);
  let controller = $state<SaveController | null>(null);

  let mode = $state<Mode>(readMode());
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

  const messages = $derived(i18n.messages);
  const title = $derived(typeof fields['title'] === 'string' ? (fields['title'] as string) : (doc?.title ?? ''));
  const editable = $derived(doc?.editable ?? false);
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
      type = loadedTypes.find((item) => item.name === loaded.type) ?? null;
      body = loaded.body ?? '';
      fields = { ...loaded.fields };
      tags = [...loaded.tags];
      loadError = null;
      saveError = null;
      uploadError = null;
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
        // 路由已经换到别的文档（或这一页重新载入过）时，这次迟到的响应不能把旧 rev 写到新页面上。
        if (session === mine && doc?.id === docId) {
          doc = { ...doc, rev: saved.rev, issues: saved.issues, hasErrors: saved.hasErrors, title: saved.title };
        }
        return saved;
      },
      onChange: (next, detail) => {
        status = next;
        if (detail.error !== undefined) saveError = detail.error;
        if (next === 'saved') saveError = null;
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

  function onBodyChange(value: string): void {
    body = value;
    controller?.bodyChanged(value);
  }

  function onField(name: string, value: FieldValue): void {
    fields = { ...fields, [name]: value };
    controller?.fieldsChanged({ [name]: value });
  }

  function onTags(next: string[]): void {
    tags = next;
    controller?.fieldsChanged({ tags: next.length === 0 ? null : next });
  }

  function setMode(next: Mode): void {
    mode = next;
    try {
      localStorage.setItem('tickink.docMode', next);
    } catch {
      // 写不进去不影响使用。
    }
  }

  function openDoc(docId: string, target: string): void {
    void router.navigate(docHref(docId, target));
  }

  function back(): void {
    if (doc === null) {
      void router.navigate(homeHref());
      return;
    }
    void router.navigate(collectionHref('?col=' + encodeURIComponent(doc.collection)));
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
      await router.navigate(collectionHref('?col=' + encodeURIComponent(doc.collection)));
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
</script>

<section class="page doc">
  {#if loadError !== null}
    <Banner tone="error" title={messages.app.unexpected}>
      <p>{errorText(loadError, i18n.lang)}</p>
      <button type="button" class="button ghost" onclick={back}>{messages.app.backHome}</button>
    </Banner>
  {:else if doc === null}
    <p class="muted">{loading ? messages.doc.loading : messages.doc.missing}</p>
  {:else}
    <header class="doc-header">
      <div class="doc-heading">
        <button type="button" class="button ghost small" onclick={back}>← {messages.doc.back}</button>
        <h1>{title || messages.doc.noTitle}</h1>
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
        {/if}
        <div class="segmented" role="group" aria-label={messages.doc.body}>
          <button type="button" class:on={mode === 'edit'} onclick={() => setMode('edit')}>{messages.doc.edit}</button>
          <button type="button" class:on={mode === 'split'} onclick={() => setMode('split')}>{messages.doc.split}</button>
          <button type="button" class:on={mode === 'preview'} onclick={() => setMode('preview')}>{messages.doc.preview}</button>
        </div>
        <button type="button" class="button ghost small" class:on={showRaw} onclick={() => (showRaw = !showRaw)}>
          {messages.doc.raw}
        </button>
        <button type="button" class="button small danger" onclick={() => (deleteOpen = true)}>{messages.doc.delete}</button>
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
        {:else}
          <div class="doc-panes" class:split={mode === 'split'}>
            {#if mode !== 'preview'}
              <Editor value={body} disabled={!editable} onChange={onBodyChange} onUpload={upload} />
            {/if}
            {#if mode !== 'edit'}
              <Preview id={doc.id} markdown={body} anchor={anchor} onOpenDoc={openDoc} />
            {/if}
          </div>
        {/if}
      </div>

      {#if type !== null}
        <PropertyPanel
          {type}
          values={fields}
          {tags}
          collection={doc.collection}
          disabled={!editable}
          onField={onField}
          onTags={onTags}
        />
      {/if}
    </div>
  {/if}
</section>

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

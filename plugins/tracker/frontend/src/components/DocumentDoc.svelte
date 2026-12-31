<script lang="ts">
  import { untrack } from 'svelte';
  import { fetchDoc, fetchTypes, saveDoc } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import type { Collection, Doc, Facets, FieldValue, TypeDef } from '../lib/api/types';
  import Banner from './Banner.svelte';
  import ConfirmDialog from './ConfirmDialog.svelte';
  import DocBanners from './DocBanners.svelte';
  import DocDeleteDialog from './DocDeleteDialog.svelte';
  import DocHeader from './DocHeader.svelte';
  import DocMain from './DocMain.svelte';
  import DocProperties from './DocProperties.svelte';
  import { SaveController, type SaveStatus } from '../lib/save/controller';
  import { setActiveFlush } from '../lib/save/active';
  import { setNavigationGuard } from '../lib/router/router.svelte';
  import type { CreateTarget } from '../lib/state/draft';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import { loadRefOptions } from '../lib/refs/options.svelte';
  import { createUploader } from '../lib/upload/uploading.svelte';
  import { semanticStore } from '../lib/semantics/store.svelte';
  import { allBlank, assemble, splitBody, withDeclared, type Section } from '../lib/markdown/sections';
  import { declaredSections } from '../lib/markdown/declared';

  let {
    id,
    anchor,
    libraryName = 'TickInk',
    collections,
    facets,
    focusField,
    startEditing = false,
    onStarted,
    onClose,
    onOpenDoc,
    onChanged,
    onFocused,
    onDraft,
  }: {
    id: string;
    anchor: string;
    // 库的名字，窗口标题的后半段。应用其余页面用的也是它。
    libraryName?: string;
    collections: Collection[];
    facets: Facets | null;
    focusField: string | null;
    // 从刚保存的草稿换过来：第一次载入时留在编辑里，人还在写。
    startEditing?: boolean;
    onStarted?: () => void;
    onClose: () => void;
    onOpenDoc: (id: string, anchor: string) => void;
    onChanged: () => void;
    onFocused?: () => void;
    onDraft?: (target: CreateTarget) => void;
  } = $props();

  let doc = $state<Doc | null>(null);
  let types = $state<TypeDef[]>([]);
  let type = $state<TypeDef | null>(null);
  let loadError = $state<unknown>(null);
  let loading = $state(true);

  // 正文按二级标题分成栏来编辑，拼回去就是保存的正文。规则在 lib/markdown/sections.ts。
  let sections = $state<Section[]>([]);
  const body = $derived(assemble(sections));
  // 声明的小节在载入和每次进编辑时按当时的字段值挑一次，之后不动：编辑途中改了取值，空栏等下一次进编辑才换，
  // 同正文不在打字的途中重新分栏。
  let declared = $state<readonly string[]>([]);
  let fields = $state<Record<string, FieldValue>>({});
  let tags = $state<string[]>([]);
  let status = $state<SaveStatus>('idle');
  let saveError = $state<unknown>(null);
  let controller = $state<SaveController | null>(null);

  // 打开是阅读，点“编辑”才换编辑器。正文是空的（多半是刚新建的）直接进编辑。
  let editing = $state(false);
  let showRaw = $state(false);
  let deleteOpen = $state(false);
  // 保存失败之后用户选了“放弃改动并关闭”：先问一声，和草稿一样。
  let discardOpen = $state(false);
  // 这次打开期间保存成功过几次：追溯面板靠它知道该重取了。下游和相关取决于别的文档，也取决于这一篇存下去的样子。
  let savedVersion = $state(0);
  const uploader = createUploader();
  const uploadError = $derived(uploader.error);
  const uploading = $derived(uploader.uploading);
  let reloadToken = $state(0);
  let lastRefresh = 0;
  let lastReload = 0;
  let session = 0;
  let changed = false;
  let carriedFocus = $state<string | null>(null);

  const messages = $derived(i18n.messages);
  const title = $derived(typeof fields['title'] === 'string' ? (fields['title'] as string) : (doc?.title ?? ''));
  const heading = $derived(title || messages.doc.noTitle);
  const editable = $derived(doc?.editability === 'editable');
  // 焦点请求是给某一篇的。集合页在开草稿之前就记下“焦点放到标题上”，这时弹窗里可能还是上一篇：
  // 等草稿拼出来再交给属性面板，否则焦点会落在上一篇的标题上，随后界面一换就没了。
  // 从别的页面带来的草稿请求（首页卡片上的“新建”）把焦点请求一并带来：用一次就清，别的文档不该又跳过去。
  const focusFor = $derived(doc !== null && doc.id === id ? (carriedFocus ?? focusField) : null);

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
    // 草稿刚保存成真文档时也留在编辑里：人还在写，不该一点保存就换成预览。
    // 要在换掉 doc 之前记下这个请求，而且不盯着 prop 读，免得它变了又重跑一次。
    const fromDraft = untrack(() => startEditing);
    if (fromDraft) untrack(() => onStarted?.());

    (async () => {
      const loaded = await fetchDoc(docId, lang, force, abort.signal);
      const loadedTypes = await fetchTypes(lang, force, abort.signal);
      if (abort.signal.aborted) return;
      doc = loaded;
      types = loadedTypes;
      type = loadedTypes.find((item) => item.name === loaded.type) ?? null;
      declared = declaredSections(type, loaded.fields);
      sections = withDeclared(splitBody(loaded.body ?? ''), declared);
      fields = { ...loaded.fields };
      tags = [...loaded.tags];
      loadError = null;
      saveError = null;
      uploader.clearError();
      showRaw = false;
      // 每一栏都是空的（只有标题也算），或者正文还是类型模板的原样，多半是刚新建的：直接进编辑。
      const fromTemplate = type?.bodyTemplate !== undefined && body === type.bodyTemplate;
      editing = fromDraft || allBlank(sections) || fromTemplate;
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
    document.title = heading + ' · ' + libraryName;
  });

  // 弹窗里的文档可能来自别的集合，比如从需求的追溯面板里点开一个任务。后面那个集合页只为它自己类型的
  // 引用字段加载候选值，这里按正在显示的这一篇的类型再加载一遍，任务里的需求和里程碑才是带标题的下拉框。
  $effect(() => {
    const current = type;
    if (current === null) return;
    const targets = [
      ...new Set(
        current.fields.filter((field) => field.type === 'ref' && field.of !== undefined).flatMap((field) => field.of ?? []),
      ),
    ];
    const stops = targets.map((target) => loadRefOptions(target, collections));
    return () => {
      for (const stop of stops) stop();
    };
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

  // 从往返缓存里原样回来（persisted）：离开前用 keepalive 发出去的那次保存，服务器多半已经收下，手里的 rev
  // 却还是旧的，下一次保存会带着它换来一个假的冲突。重新取一遍文档。keepalive 没发出去（太大、在途）就什么都不做，
  // 等着的改动照常由自动保存发出。
  $effect(() => {
    const handler = (event: PageTransitionEvent): void => {
      if (!event.persisted || controller?.sentKeepalive !== true) return;
      void reload();
    };
    addEventListener('pageshow', handler);
    return () => removeEventListener('pageshow', handler);
  });

  $effect(() => {
    const handler = (event: KeyboardEvent): void => {
      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 's') {
        event.preventDefault();
        void saveNow();
      }
    };
    addEventListener('keydown', handler);
    return () => removeEventListener('keydown', handler);
  });

  function setController(loaded: Doc): void {
    controller?.dispose();
    status = 'idle';
    if (loaded.editability !== 'editable') {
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
          savedVersion += 1;
          // 存下去了：语义结论换一轮。去抖后重取投影，连续打字的自动保存合并成一次；
          // 只改正文时投影的语义切片不变，结论对象原样沿用。
          void semanticStore.saved();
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

  // 属性面板用完了焦点的请求：带来的那一份一并清掉，之后换到别的文档不再跳过去。
  function focused(): void {
    carriedFocus = null;
    onFocused?.();
  }

  async function saveNow(): Promise<void> {
    await controller?.flush();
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
      declared = declaredSections(type, fields);
      sections = withDeclared(splitBody(body), declared);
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

  // 保存失败（不是冲突）时的出路。守卫看的是控制器的状态，错误不动它就一直挡着导航；放弃之后状态回到 idle，
  // 关闭这一次导航才放行。没存下去的改动就此丢掉，所以先过确认框。
  function discardAndClose(): void {
    discardOpen = false;
    controller?.discard();
    onClose();
  }

  // 删掉之后后面的列表要重取，弹窗跟着关掉。
  function deleted(): void {
    deleteOpen = false;
    changed = true;
    // 删掉了一篇：指着它的、它指着的都变了，立刻重取。
    void semanticStore.removed();
    onClose();
  }

  async function upload(file: File): Promise<string | null> {
    if (doc === null) return null;
    return uploader.upload(doc.id, file, messages.upload);
  }
</script>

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
  <DocHeader
    {heading}
    {doc}
    showingDraft={false}
    {editable}
    {status}
    saveFailed={saveError !== null}
    creating={false}
    {uploading}
    {showRaw}
    {editing}
    onSave={() => void saveNow()}
    onToggleEditing={toggleEditing}
    onToggleRaw={() => (showRaw = !showRaw)}
    onDelete={() => (deleteOpen = true)}
    {onClose}
  />

  <DocBanners
    {doc}
    {status}
    showingDraft={false}
    {saveError}
    {uploadError}
    onReload={() => void reload()}
    onOverwrite={() => void overwrite()}
    onDiscard={() => (discardOpen = true)}
  />

  <div class="doc-body">
    <div class="doc-main">
      <DocMain
        {doc}
        showingDraft={false}
        {showRaw}
        {editing}
        {editable}
        {sections}
        {declared}
        {body}
        {anchor}
        {fields}
        {types}
        {collections}
        {savedVersion}
        {onSectionsChange}
        onUpload={upload}
        {onOpenDoc}
        {onDraft}
        {onField}
        onRefCreated={refCreated}
      />
    </div>

    <DocProperties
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
      {onField}
      {onFieldInput}
      {onTags}
      onRefCreated={refCreated}
      onFocused={focused}
    />
  </div>
{/if}

<DocDeleteDialog
  open={deleteOpen}
  {doc}
  onBeforeDelete={() => controller?.discard()}
  onDeleted={deleted}
  onClose={() => (deleteOpen = false)}
/>

<!-- 保存失败后选择放弃：确认了才丢掉没存下去的改动并关掉弹窗。 -->
<ConfirmDialog
  open={discardOpen}
  title={messages.doc.discardFailedTitle}
  body={messages.doc.discardFailedBody}
  confirmLabel={messages.doc.discardAndClose}
  cancelLabel={messages.doc.keepEditing}
  danger={true}
  onConfirm={discardAndClose}
  onCancel={() => (discardOpen = false)}
/>

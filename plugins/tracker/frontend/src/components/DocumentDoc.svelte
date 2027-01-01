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
  import { viewPrefs } from '../lib/state/viewPrefs.svelte';
  import { loadRefOptions } from '../lib/refs/options.svelte';
  import { createUploader } from '../lib/upload/uploading.svelte';
  import { semanticStore } from '../lib/semantics/store.svelte';
  import { allBlank, assemble, splitBody, withDeclared, type Section } from '../lib/markdown/sections';
  import { declaredSections } from '../lib/markdown/declared';
  import { titleFieldOf } from '../lib/state/create';

  let {
    id,
    anchor,
    libraryName = 'TickInk',
    collections,
    // 集合页已经取好的类型：带来了就不发第二个请求，弹窗立刻拼得出属性面板。页面重新取类型时会跟着换。
    types: providedTypes = [],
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
    types?: TypeDef[];
    facets: Facets | null;
    focusField: string | null;
    // 从刚保存的草稿换过来：第一次载入时留在编辑里，人还在写。
    startEditing?: boolean;
    onStarted?: () => void;
    onClose: () => void;
    onOpenDoc: (id: string, anchor: string) => void;
    // 这次打开期间保存成功过就调一次；带着被保存那篇的类型：弹窗里的文档可能来自别的集合，页面按它作废候选值。
    onChanged: (typeName?: string) => void;
    onFocused?: () => void;
    onDraft?: (target: CreateTarget) => void;
  } = $props();

  let doc = $state<Doc | null>(null);
  // 类型八成是集合页带来的：带来了就不发第二个请求；自己取的那份只在没带来时用。
  let fetchedTypes = $state<TypeDef[]>([]);
  const types = $derived(providedTypes.length > 0 ? providedTypes : fetchedTypes);
  const type = $derived.by(() => {
    const name = doc?.type;
    return name === undefined ? null : (types.find((item) => item.name === name) ?? null);
  });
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
  let lastReload = 0;
  let session = 0;
  let changed = false;
  let carriedFocus = $state<string | null>(null);

  const messages = $derived(i18n.messages);
  // 标题就地编辑：类型声明了标题字段时把它提到头部，值和属性面板是同一份。
  const titleFieldDef = $derived(titleFieldOf(type));
  const titleField = $derived(titleFieldDef?.name ?? null);
  const title = $derived.by(() => {
    const name = titleFieldDef?.name;
    if (name !== undefined && typeof fields[name] === 'string') return fields[name] as string;
    return doc?.title ?? '';
  });
  const heading = $derived(title || messages.doc.noTitle);
  const editable = $derived(doc?.editability === 'editable');
  // 属性面板收起没有，全局一个布尔，记在这台浏览器里（viewPrefs）。收起时只留一个展开的按钮。
  const propsOpen = $derived(viewPrefs.propsOpen);
  function toggleProps(): void {
    viewPrefs.setPropsOpen(!propsOpen);
  }
  // 有焦点请求指向属性面板而面板收着时先把它展开：请求要用一次，不展开就没人收它。
  $effect(() => {
    const wanted = panelFocus;
    if (wanted === null || propsOpen) return;
    viewPrefs.setPropsOpen(true);
  });
  // 焦点请求是给某一篇的。集合页在开草稿之前就记下“焦点放到标题上”，这时弹窗里可能还是上一篇：
  // 等草稿拼出来再交给属性面板，否则焦点会落在上一篇的标题上，随后界面一换就没了。
  // 从别的页面带来的草稿请求（首页卡片上的“新建”）把焦点请求一并带来：用一次就清，别的文档不该又跳过去。
  const focusFor = $derived(doc !== null && doc.id === id ? (carriedFocus ?? focusField) : null);
  // 焦点请求指向标题字段时归头部（标题在那里就地编辑），其余的照旧给属性面板。
  const titleFocus = $derived(focusFor !== null && focusFor === titleField ? focusFor : null);
  const panelFocus = $derived(titleFocus !== null ? null : focusFor);

  $effect(() => {
    const docId = id;
    const lang = i18n.lang;
    // “重新读取”等锚点落定再跟着取：不带 refresh=1，读刚扫出来的那份快照。
    void refresh.settled;
    const reload = reloadToken;
    // 冲突之后用户明说要重读磁盘的那一次仍带 refresh=1；其余的重跑照常走引擎的节流。
    const force = reload !== lastReload;
    lastReload = reload;
    const abort = new AbortController();
    loading = true;
    // 草稿刚保存成真文档时也留在编辑里：人还在写，不该一点保存就换成预览。
    // 要在换掉 doc 之前记下这个请求，而且不盯着 prop 读，免得它变了又重跑一次。
    const fromDraft = untrack(() => startEditing);
    if (fromDraft) untrack(() => onStarted?.());

    (async () => {
      // 类型已经带来了就不发第二个请求。untrack：集合页重新取类型不该把这一篇也跟着重取。
      const known = untrack(() => types);
      const [loaded, loadedTypes] = await Promise.all([
        fetchDoc(docId, lang, force, abort.signal),
        known.length > 0 ? Promise.resolve(known) : fetchTypes(lang, force, abort.signal),
      ]);
      if (abort.signal.aborted) return;
      doc = loaded;
      fetchedTypes = loadedTypes;
      const nextType = loadedTypes.find((item) => item.name === loaded.type) ?? null;
      declared = declaredSections(nextType, loaded.fields);
      sections = withDeclared(splitBody(loaded.body ?? ''), declared);
      fields = { ...loaded.fields };
      tags = [...loaded.tags];
      loadError = null;
      saveError = null;
      uploader.clearError();
      showRaw = false;
      // 每一栏都是空的（只有标题也算），或者正文还是类型模板的原样，多半是刚新建的：直接进编辑。
      const fromTemplate = nextType?.bodyTemplate !== undefined && body === nextType.bodyTemplate;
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
  // 换到别的文档也算把上一篇关掉了：这时 doc 已经可能是新那一篇了，所以把保存过的那一篇的类型单独记着。
  let changedType: string | undefined = $state(undefined);
  $effect(() => {
    void id;
    changed = false;
    untrack(() => (changedType = undefined));
    return () => {
      if (changed) onChanged(changedType);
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
          changedType = doc?.type;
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

  // 头部的标题输入框：和属性面板的键入一样防抖保存。
  function onTitleInput(value: string): void {
    if (titleFieldDef === null) return;
    onFieldInput(titleFieldDef.name, value);
  }

  function onTags(next: string[]): void {
    tags = next;
    controller?.fieldsChanged({ tags: next.length === 0 ? null : next });
  }

  // 就地新建出来的文档在别的集合里：后面的列表和候选值要马上重取，不等关掉弹窗。
  function refCreated(): void {
    changed = true;
    onChanged(doc?.type);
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
    doc={doc}
    {fields}
    showingDraft={false}
    {type}
    {editable}
    {status}
    saveFailed={saveError !== null}
    creating={false}
    {uploading}
    {showRaw}
    {editing}
    titleField={doc !== null && editable ? titleField : null}
    titleValue={title}
    titleLabel={titleFieldDef?.label ?? ''}
    titlePlaceholder={messages.doc.noTitle}
    {titleFocus}
    onTitleInput={onTitleInput}
    onTitleFocused={focused}
    onSave={() => void saveNow()}
    onToggleEditing={toggleEditing}
    onToggleRaw={() => (showRaw = !showRaw)}
    onDelete={() => (deleteOpen = true)}
    {onClose}
  />

  <DocBanners
    doc={doc}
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

    <div class="doc-side" class:folded={!propsOpen}>
      <button
        type="button"
        class="doc-side-fold"
        aria-expanded={propsOpen}
        aria-label={messages.doc.properties}
        title={messages.doc.properties}
        onclick={toggleProps}
      >
        {propsOpen ? '»' : '«'}
      </button>
      {#if propsOpen}
        <DocProperties
          {type}
          values={fields}
          {tags}
          collection={doc.collection}
          folder={doc.folder}
          {collections}
          {types}
          {facets}
          focusField={panelFocus}
          disabled={!editable}
          hideField={editable ? titleField : null}
          {onField}
          {onFieldInput}
          {onTags}
          onRefCreated={refCreated}
          onFocused={focused}
        />
      {/if}
    </div>
  </div>
{/if}

<DocDeleteDialog
  open={deleteOpen}
  doc={doc}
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

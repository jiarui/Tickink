<script lang="ts">
  import { createDoc, createFolder, fetchTypes } from '../lib/api/queries';
  import { semanticStore } from '../lib/semantics/store.svelte';
  import { isAbort } from '../lib/api/client';
  import type { Collection, Doc, Facets, FieldValue, TypeDef } from '../lib/api/types';
  import Banner from './Banner.svelte';
  import ConfirmDialog from './ConfirmDialog.svelte';
  import DocBanners from './DocBanners.svelte';
  import DocHeader from './DocHeader.svelte';
  import DocMain from './DocMain.svelte';
  import DocProperties from './DocProperties.svelte';
  import { setActiveFlush } from '../lib/save/active';
  import { setNavigationGuard } from '../lib/router/router.svelte';
  import {
    draftChanged,
    draftDoc,
    draftFields,
    draftValues,
    missingRequired,
    type DraftSnapshot,
  } from '../lib/state/draft';
  import { takeDraft, waitingForAnother } from '../lib/state/draftRequest';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import { viewPrefs } from '../lib/state/viewPrefs.svelte';
  import { loadRefOptions } from '../lib/refs/options.svelte';
  import { assemble, splitBody, withDeclared, type Section } from '../lib/markdown/sections';
  import { declaredSections } from '../lib/markdown/declared';
  import { titleFieldOf } from '../lib/state/create';

  let {
    draftCollection,
    draftType,
    draftFolder,
    libraryName = 'TickInk',
    collections,
    facets,
    focusField,
    onClose,
    onOpenDoc,
    onChanged,
    onFocused,
    onDraftSaved,
  }: {
    draftCollection: string;
    draftType: string;
    draftFolder: string;
    // 库的名字，窗口标题的后半段。应用其余页面用的也是它。
    libraryName?: string;
    collections: Collection[];
    facets: Facets | null;
    focusField: string | null;
    onClose: () => void;
    onOpenDoc: (id: string, anchor: string) => void;
    onChanged: () => void;
    onFocused?: () => void;
    onDraftSaved?: (id: string) => Promise<void> | void;
  } = $props();

  let doc = $state<Doc | null>(null);
  let types = $state<TypeDef[]>([]);
  let type = $state<TypeDef | null>(null);
  let loadError = $state<unknown>(null);
  let loading = $state(true);
  let sections = $state<Section[]>([]);
  const body = $derived(assemble(sections));
  // 草稿打开时按带进来的初值挑一次声明的小节；之后在属性面板里改了取值，空栏等保存后下一次进编辑才换。
  let declared = $state<readonly string[]>([]);
  let fields = $state<Record<string, FieldValue>>({});
  let tags = $state<string[]>([]);
  let saveError = $state<unknown>(null);
  let lastRefresh = 0;
  let changed = false;

  // 刚打开时的样子，拿它判断动过没有；动过了，离开之前先问一声。discardAnswer 是等着回答的那个守卫。
  // draftOpenFor 记着现在开着的是哪个集合的草稿。
  let draftStart = $state<DraftSnapshot | null>(null);
  let draftTarget = '';
  let draftMkdir = false;
  let draftSaved = false;
  let draftOpenFor = '';
  let discardOpen = $state(false);
  let discardAnswer: ((leave: boolean) => void) | null = null;
  // 等着回答的那个等待。确认框开着时再来一次导航，共用同一个等待：各建各的话，后一个会把前一个的回答者覆盖掉，
  // 前一个导航就永远落不了定。
  let discardWaiter: Promise<boolean> | null = null;
  // 保存这个动作在途：挡住重复点击，离开守卫也等它。它结果是新文档的编号，失败是 null。
  let creation: Promise<string | null> | null = null;
  let creating = $state(false);

  const messages = $derived(i18n.messages);
  const draftDirty = $derived(draftStart !== null && draftChanged(draftStart, fields, tags, body));
  // 标题就地编辑：和已有文档一样提到头部。打了字窗口标题跟着它，还没打字写明是哪一类的草稿。
  const titleFieldDef = $derived(titleFieldOf(type));
  const titleField = $derived(titleFieldDef?.name ?? null);
  const titleValue = $derived.by(() => {
    const name = titleFieldDef?.name;
    return name !== undefined && typeof fields[name] === 'string' ? (fields[name] as string) : '';
  });
  const heading = $derived(titleValue !== '' ? titleValue : messages.doc.draftOf(type?.label ?? ''));
  // 焦点请求是给某一篇的。集合页在开草稿之前就记下“焦点放到标题上”，这时弹窗里可能还是上一篇：
  // 等草稿拼出来再交给属性面板，否则焦点会落在上一篇的标题上，随后界面一换就没了。
  let carriedFocus = $state<string | null>(null);
  const focusFor = $derived(doc !== null ? (carriedFocus ?? focusField) : null);
  // 指向标题字段的焦点请求归头部，其余的给属性面板。
  const titleFocus = $derived(focusFor !== null && focusFor === titleField ? focusFor : null);
  const panelFocus = $derived(titleFocus !== null ? null : focusFor);
  // 属性面板收起没有，全局一个布尔，记在这台浏览器里（viewPrefs）。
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

  $effect(() => {
    const lang = i18n.lang;
    const token = refresh.token;
    // 强制重扫只在令牌变的那一次：之后切换语言、点刷新带来的重跑照常走引擎的节流。
    const force = token !== lastRefresh;
    lastRefresh = token;
    const abort = new AbortController();
    loading = true;
    fetchTypes(lang, force, abort.signal)
      .then((loadedTypes) => {
        if (abort.signal.aborted) return;
        types = loadedTypes;
        loadError = null;
      })
      .catch((problem) => {
        if (!isAbort(problem)) loadError = problem;
      })
      .finally(() => {
        if (!abort.signal.aborted) loading = false;
      });
    return () => abort.abort();
  });

  // 草稿的内容按类型拼。跟着集合走：从别的集合转过来开草稿时，页面上的集合信息要晚一步才到，
  // 早一步拼出来的草稿会挂到上一个集合上。切换语言也会让取类型的效应重跑，草稿已经开了就只换类型里的文字，内容不动。
  $effect(() => {
    const collection = draftCollection;
    const typeName = draftType;
    // 等着的草稿是别的集合的：页面正换过去，这时还开着上一篇，不动。
    if (waitingForAnother(collection)) return;
    const loaded = types.find((item) => item.name === typeName) ?? null;
    type = loaded;
    if (loading) return;
    if (doc !== null && draftOpenFor === collection) return;
    openDraft(loaded, collection);
  });

  $effect(() => {
    // 草稿没有文件，守卫要保的是没保存的内容：动过了先问一声。切换语言、点刷新这类不经过路由的变化不用等它：
    // 草稿的内容留在内存里，重取类型时不会被冲掉。
    setNavigationGuard(leaveDraft);
    setActiveFlush(async () => true);
    return () => {
      setNavigationGuard(null);
      setActiveFlush(null);
    };
  });

  $effect(() => {
    document.title = heading + ' · ' + libraryName;
  });

  // 刷新或关掉标签页时，动过的草稿没有文件可恢复，让浏览器问一声。
  $effect(() => {
    if (!draftDirty) return;
    const handler = (event: BeforeUnloadEvent): void => {
      event.preventDefault();
      event.returnValue = '';
    };
    addEventListener('beforeunload', handler);
    return () => removeEventListener('beforeunload', handler);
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

  $effect(() => () => {
    if (changed) onChanged();
  });

  $effect(() => {
    const handler = (event: KeyboardEvent): void => {
      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === 's') {
        event.preventDefault();
        void saveDraft();
      }
    };
    addEventListener('keydown', handler);
    return () => removeEventListener('keydown', handler);
  });

  // 草稿没有文件可取：按类型和带进来的初值现拼一篇，撑起同一套布局。地址上的记号不带初值和文件夹，
  // 它们由发起的地方放进 draftRequest；刷新之后取不到，就开一篇空的、放进正在浏览的文件夹。
  function openDraft(loaded: TypeDef | null, collection: string): void {
    const request = takeDraft(collection);
    const initial = draftFields(loaded, request?.initial ?? {});
    fields = initial;
    tags = [];
    declared = declaredSections(loaded, initial);
    sections = withDeclared(splitBody(''), declared);
    loadError = null;
    saveError = null;
    draftStart = { fields: initial, tags: [], body: '' };
    draftTarget = request?.folder ?? draftFolder;
    draftMkdir = request?.mkdir ?? false;
    draftSaved = false;
    draftOpenFor = collection;
    carriedFocus = request?.focus ?? null;
    doc = draftDoc(collection, draftType, draftTarget, initial);
  }

  // 属性面板用完了焦点的请求：带来的那一份一并清掉，之后换到别的文档不再跳过去。
  function focused(): void {
    carriedFocus = null;
    onFocused?.();
  }

  // 草稿的离开守卫。没动过就放行；动过了问一声，答“放弃”才走。保存正在途中的话等它的结果：建成了内容
  // 已经在文件里，放行；没建成留在草稿上，错误就显示在眼前。
  function leaveDraft(): Promise<boolean> {
    if (draftSaved) return Promise.resolve(true);
    if (creation !== null) return creation.then((created) => created !== null);
    if (!draftDirty) return Promise.resolve(true);
    if (discardWaiter === null) {
      discardOpen = true;
      discardWaiter = new Promise<boolean>((resolve) => {
        discardAnswer = resolve;
      });
    }
    return discardWaiter;
  }

  // 确认框关掉就是回答了：确认是“放弃”，别的关法（取消、Esc）都是“留下”。
  function answerDiscard(leave: boolean): void {
    discardOpen = false;
    const answer = discardAnswer;
    discardAnswer = null;
    discardWaiter = null;
    answer?.(leave);
  }

  async function saveDraft(): Promise<void> {
    if (creating) return;
    // 先在前端查一遍必填字段：缺了就不发请求。给一篇文档新建子项要先建文件夹，请求被引擎拒绝的话
    // 会留下一层空文件夹。引擎还会再校验一次，它才是准的。
    if (missingRequired(type, fields).length > 0) {
      saveError = messages.create.required;
      return;
    }
    saveError = null;
    creating = true;
    creation = (async () => {
      try {
        if (draftMkdir && draftTarget !== '') await createFolder(draftCollection, draftTarget);
        const values = draftValues(fields);
        if (tags.length > 0) values.tags = [...tags];
        const created = await createDoc(draftCollection, draftTarget, values, i18n.lang, assemble(sections));
        // 建出来了就是库里多了一篇：语义结论换一轮（它可能指着谁、也被准则查到）。
        void semanticStore.saved();
        changed = true;
        draftSaved = true;
        return created.id;
      } catch (problem) {
        saveError = problem;
        return null;
      } finally {
        creating = false;
        creation = null;
      }
    })();
    const created = await creation;
    // 导航要过守卫，守卫在读 creation，所以等它落定之后再走。
    if (created !== null) await onDraftSaved?.(created);
  }

  function onSectionsChange(next: Section[]): void {
    sections = next;
  }

  function onField(name: string, value: FieldValue): void {
    fields = { ...fields, [name]: value };
  }

  // 头部的标题输入框：草稿没有自动保存，改了就记在字段上。
  function onTitleInput(value: string): void {
    if (titleFieldDef === null) return;
    onField(titleFieldDef.name, value);
  }

  function onTags(next: string[]): void {
    tags = next;
  }

  function refCreated(): void {
    changed = true;
    onChanged();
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
    {fields}
    showingDraft={true}
    {type}
    editable={true}
    status="idle"
    saveFailed={saveError !== null}
    {creating}
    uploading={false}
    showRaw={false}
    editing={true}
    {titleField}
    {titleValue}
    titleLabel={titleFieldDef?.label ?? ''}
    titlePlaceholder={messages.doc.noTitle}
    {titleFocus}
    onTitleInput={onTitleInput}
    onTitleFocused={focused}
    onSave={() => void saveDraft()}
    {onClose}
  />

  <DocBanners
    {doc}
    status="idle"
    showingDraft={true}
    {saveError}
    uploadError={null}
    onReload={() => {}}
    onOverwrite={() => {}}
  />

  <div class="doc-body">
    <div class="doc-main">
      <DocMain
        {doc}
        showingDraft={true}
        showRaw={false}
        editing={true}
        editable={true}
        {sections}
        {declared}
        {body}
        anchor=""
        {fields}
        {types}
        {collections}
        savedVersion={0}
        {onSectionsChange}
        {onOpenDoc}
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
          disabled={false}
          hideField={titleField}
          {onField}
          onFieldInput={onField}
          {onTags}
          onRefCreated={refCreated}
          onFocused={focused}
        />
      {/if}
    </div>
  </div>
{/if}

<!-- 动过的草稿要关掉时先问一声。×、Esc、遮罩和后退都是一次导航，回答交给等着的守卫。 -->
<ConfirmDialog
  open={discardOpen}
  title={messages.doc.discardTitle}
  body={messages.doc.discardBody}
  confirmLabel={messages.doc.discard}
  cancelLabel={messages.doc.keepEditing}
  danger={true}
  onConfirm={() => answerDiscard(true)}
  onCancel={() => answerDiscard(false)}
/>

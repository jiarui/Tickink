<script lang="ts">
  import { untrack } from 'svelte';
  import {
    createDoc,
    createFolder,
    fetchCollection,
    fetchDoc,
    fetchTypes,
    saveDoc,
    deleteDoc,
    uploadAttachment,
  } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import type { Collection, Doc, Facets, FieldValue, TypeDef } from '../lib/api/types';
  import Banner from './Banner.svelte';
  import Children from './Children.svelte';
  import ConfirmDialog from './ConfirmDialog.svelte';
  import Editor from './Editor.svelte';
  import IssueList from './IssueList.svelte';
  import Preview from './Preview.svelte';
  import PropertyPanel from './PropertyPanel.svelte';
  import Referrers from './Referrers.svelte';
  import { SaveController, type SaveStatus } from '../lib/save/controller';
  import { setActiveFlush } from '../lib/save/active';
  import { draftId } from '../lib/router/route';
  import { setNavigationGuard } from '../lib/router/router.svelte';
  import { draftChanged, draftDoc, draftFields, draftValues, missingRequired, type DraftSnapshot } from '../lib/state/draft';
  import { takeDraft, waitingForAnother } from '../lib/state/draftRequest';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { cardFocus } from '../lib/state/focus.svelte';
  import { refresh } from '../lib/state/refresh.svelte';
  import { canHaveChildren } from '../lib/tree/children';
  import { childFolderOf, findFolder, subtreeDocCount } from '../lib/tree/tree';
  import { loadRefOptions } from '../lib/refs/options.svelte';
  import { buildContextInitial } from '../lib/refs/context';
  import type { CreateTarget } from '../lib/refs/referrers';
  import { isUploadable, maxUploadBytes, uploadName } from '../lib/upload/upload';
  import { allBlank, assemble, splitBody, withDeclared, type Section } from '../lib/markdown/sections';

  let {
    id,
    draft = false,
    draftCollection = '',
    draftType = '',
    draftFolder = '',
    anchor = '',
    collections = [],
    facets = null,
    focusField = null,
    onClose,
    onOpenDoc,
    onChanged,
    onFocused,
    onDraftSaved,
    onDraft,
  }: {
    id: string;
    // 这一篇是草稿：还没有文件，点“保存”才建。集合页、看板、树和“被引用”面板的新建都开成它。
    draft?: boolean;
    // 草稿保存到哪个集合、那个集合的类型。从别的集合转过来开草稿时页面会换，这两个值晚一步才到。
    draftCollection?: string;
    draftType?: string;
    // 没有别的指定时，草稿放进正在浏览的那个子文件夹。
    draftFolder?: string;
    anchor?: string;
    // 库里的集合。属性面板按 ref 字段的 of 从这里找出该去哪个集合里找候选值。
    collections: Collection[];
    // 文档所在集合的聚合。属性面板用它给字符串列表字段提候选值。
    facets?: Facets | null;
    // 打开后把焦点放到这个字段上。新建的草稿用它把光标交给标题栏，点完“新建”就能直接打字。
    focusField?: string | null;
    // 关闭是一次导航，由集合页决定去哪个地址，所以和别的跳转一样过离开守卫。
    onClose: () => void;
    onOpenDoc: (id: string, anchor: string) => void;
    // 这次打开期间改过东西：关掉或者换到别的文档时告诉后面的那一页重新取数。
    onChanged: () => void;
    onFocused?: () => void;
    // 草稿建成了：后面的列表重取，地址换成新文档。
    onDraftSaved?: (id: string) => Promise<void> | void;
    // 面板里的“新建”（被引用、子项）：换成一篇草稿，初值里带着指向当前文档的引用和当前文档的上下文引用。
    onDraft?: (target: CreateTarget) => void;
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
  // 这篇文档的子项有几篇：子项放在和它同名的文件夹里。打开删除确认时现取，null 表示还不知道。
  let childCount = $state<number | null>(null);
  // 这次打开期间改过东西的次数：被引用面板靠它知道该重取了。
  let changedVersion = $state(0);
  let uploadError = $state<unknown>(null);
  let uploading = $state(false);
  let reloadToken = $state(0);
  let lastRefresh = 0;
  let lastReload = 0;
  let session = 0;
  let changed = false;
  let pressedOnBackdrop = false;

  // 草稿：刚打开时的样子，拿它判断动过没有；动过了，离开之前先问一声。discardAnswer 是等着回答的那个守卫。
  // draftOpenFor 记着现在开着的是哪个集合的草稿。
  let draftStart = $state<DraftSnapshot | null>(null);
  let draftTarget = '';
  let draftMkdir = false;
  let draftSaved = false;
  let draftOpenFor = '';
  let discardOpen = $state(false);
  let discardAnswer: ((leave: boolean) => void) | null = null;
  // 保存这个动作在途：挡住重复点击，离开守卫也等它。它结果是新文档的编号，失败是 null。
  let creation: Promise<string | null> | null = null;
  let creating = $state(false);

  const messages = $derived(i18n.messages);
  // 画面上是一篇草稿：包括刚建好、真文档还没取回来的那一会儿。
  const showingDraft = $derived(doc?.id === draftId);
  const draftDirty = $derived(draftStart !== null && draftChanged(draftStart, fields, tags, body));
  const title = $derived(typeof fields['title'] === 'string' ? (fields['title'] as string) : (doc?.title ?? ''));
  // 草稿还没有标题：抬头写“新”加类型的名字，不写“无标题”。
  const heading = $derived(showingDraft ? messages.doc.draftOf(type?.label ?? '') : title || messages.doc.noTitle);
  const editable = $derived(doc?.editable ?? false);
  // 焦点请求是给某一篇的。集合页在开草稿之前就记下“焦点放到标题上”，这时弹窗里可能还是上一篇：
  // 等草稿拼出来再交给属性面板，否则焦点会落在上一篇的标题上，随后界面一换就没了。
  // 从别的页面带来的草稿请求（首页卡片上的“新建”）把焦点请求一并带来：用一次就清，别的文档不该又跳过去。
  let carriedFocus = $state<string | null>(null);
  const focusFor = $derived(doc !== null && doc.id === id ? (carriedFocus ?? focusField) : null);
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
    // 草稿刚保存成真文档时也留在编辑里：人还在写，不该一点保存就换成预览。要在换掉 doc 之前记下它是草稿，
    // 而且不盯着 doc 读：让它成了这个效应的依赖，换一次文档就重跑一次，成了不停重取的循环。
    const fromDraft = untrack(() => doc?.id === draftId);

    (async () => {
      if (draft) {
        // 草稿没有文件可取，只取类型；内容另由下面的效应按类型拼出来。
        const loadedTypes = await fetchTypes(lang, force, abort.signal);
        if (abort.signal.aborted) return;
        types = loadedTypes;
        return;
      }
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

  // 草稿的内容按类型拼。跟着集合走：从别的集合转过来开草稿时，页面上的集合信息要晚一步才到，
  // 早一步拼出来的草稿会挂到上一个集合上。切换语言也会让载入的效应重跑，草稿已经开了就只换类型里的文字，内容不动。
  $effect(() => {
    if (!draft) return;
    const collection = draftCollection;
    const typeName = draftType;
    // 等着的草稿是别的集合的：页面正换过去，这时还开着上一篇，不动。
    if (waitingForAnother(collection)) return;
    const loaded = types.find((item) => item.name === typeName) ?? null;
    type = loaded;
    if (loading) return;
    if (doc?.id === draftId && draftOpenFor === collection) return;
    openDraft(loaded, collection);
  });

  $effect(() => {
    if (draft) {
      // 草稿没有文件，守卫要保的是没保存的内容：动过了先问一声。切换语言、点刷新这类不经过路由的变化不用等它：
      // 草稿的内容留在内存里，重取类型时不会被冲掉。
      setNavigationGuard(leaveDraft);
      setActiveFlush(async () => true);
      return () => {
        setNavigationGuard(null);
        setActiveFlush(null);
      };
    }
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
    document.title = heading + ' · TickInk';
  });

  // 刷新或关掉标签页时，动过的草稿没有文件可恢复，让浏览器问一声。
  $effect(() => {
    if (!(draft && draftDirty)) return;
    const handler = (event: BeforeUnloadEvent): void => {
      event.preventDefault();
      event.returnValue = '';
    };
    addEventListener('beforeunload', handler);
    return () => removeEventListener('beforeunload', handler);
  });

  // 弹窗里的文档可能来自别的集合，比如从需求的“被引用”里点开一个任务。后面那个集合页只为它自己类型的
  // 引用字段加载候选值，这里按正在显示的这一篇的类型再加载一遍，任务里的需求和里程碑才是带标题的下拉框。
  $effect(() => {
    const current = type;
    if (current === null) return;
    const targets = [
      ...new Set(
        current.fields.filter((field) => field.type === 'ref' && field.of !== undefined).map((field) => field.of as string),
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
      if (changed) {
        onChanged();
        changedVersion += 1;
      }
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
        void saveNow();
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

  // 草稿没有文件可取：按类型和带进来的初值现拼一篇，撑起同一套布局。地址上的记号不带初值和文件夹，
  // 它们由发起的地方放进 draftRequest；刷新之后取不到，就开一篇空的、放进正在浏览的文件夹。
  function openDraft(loaded: TypeDef | null, collection: string): void {
    const request = takeDraft(collection);
    const initial = draftFields(loaded, request?.initial ?? {});
    controller?.dispose();
    controller = null;
    status = 'idle';
    fields = initial;
    tags = [];
    sections = withDeclared(splitBody(''), loaded?.sections ?? []);
    editing = true;
    showRaw = false;
    loadError = null;
    saveError = null;
    uploadError = null;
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

  // 面板里的“新建”（被引用、子项）：目标带着指向当前文档的引用，再加上当前文档的上下文引用，
  // 比如从一条需求新建任务，任务的里程碑和需求的项目、目标版本是一样的。按界面上当前的值带，含还没存完的改动。
  function draftFromPanel(target: CreateTarget): void {
    onDraft?.({ ...target, initial: buildContextInitial({ type, fields }, target.type, target.initial) });
  }

  // 草稿的离开守卫。没动过就放行；动过了问一声，答“放弃”才走。保存正在途中的话等它的结果：建成了内容
  // 已经在文件里，放行；没建成留在草稿上，错误就显示在眼前。
  function leaveDraft(): Promise<boolean> {
    if (draftSaved) return Promise.resolve(true);
    if (creation !== null) return creation.then((created) => created !== null);
    if (!draftDirty) return Promise.resolve(true);
    discardOpen = true;
    return new Promise((resolve) => {
      discardAnswer = resolve;
    });
  }

  // 确认框关掉就是回答了：确认是“放弃”，别的关法（取消、Esc）都是“留下”。
  function answerDiscard(leave: boolean): void {
    discardOpen = false;
    const answer = discardAnswer;
    discardAnswer = null;
    answer?.(leave);
  }

  // “保存”：草稿是在建文件，已有的文档是把等着的改动发出去。
  async function saveNow(): Promise<void> {
    if (draft) {
      await saveDraft();
      return;
    }
    await controller?.flush();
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

  // 打开删除确认之前看一眼它还有没有子项。现取一次集合信息，不用首页那一份可能过期的。
  // 取不到就不提子项，确认框是原来的样子。
  async function openDelete(): Promise<void> {
    childCount = null;
    deleteOpen = true;
    const current = doc;
    if (current === null) return;
    try {
      const info = await fetchCollection(current.collection, false);
      const folder = findFolder(info.folders, childFolderOf(current));
      childCount = folder === undefined ? 0 : subtreeDocCount(folder);
    } catch {
      childCount = null;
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
        <h1 id="doc-title">{heading}</h1>
        <span class="muted">
          {#if showingDraft}
            {messages.doc.unsaved} · {doc.collection}{#if doc.folder}/{doc.folder}{/if}
          {:else}
            {doc.id}{#if doc.folder} · {doc.collection}/{doc.folder}{/if}
          {/if}
        </span>
      </div>

      <div class="doc-actions">
        {#if editable}
          <span
            class="save-status"
            class:error={status === 'error' || (showingDraft && saveError !== null)}
            class:conflict={status === 'conflict'}
          >
            {#if showingDraft}
              {creating ? messages.doc.creating : messages.doc.unsaved}
            {:else}
              {uploading ? messages.upload.uploading : statusText}
            {/if}
          </span>
          {#if showingDraft}
            <!-- 草稿没有自动保存：点它才建文件。没动过也能建，那是用户明确要一篇空文档。 -->
            <button type="button" class="button primary small" disabled={creating} onclick={() => void saveNow()}>
              {messages.doc.save}
            </button>
          {:else}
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
        {/if}
        {#if !showingDraft}
          <button type="button" class="button ghost small" class:on={showRaw} aria-pressed={showRaw} onclick={() => (showRaw = !showRaw)}>
            {messages.doc.raw}
          </button>
          <button type="button" class="button small danger" onclick={() => void openDelete()}>{messages.doc.delete}</button>
        {/if}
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

    {#if saveError !== null && (status === 'error' || showingDraft)}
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
          <!-- 草稿还没有文件，附件没处放：保存之后才能插。 -->
          <Editor
            sections={sections}
            declared={type?.sections ?? []}
            disabled={!editable}
            onChange={onSectionsChange}
            onUpload={showingDraft ? undefined : upload}
            hint={showingDraft ? messages.upload.draftHint : undefined}
          />
        {:else}
          <Preview id={doc.id} markdown={body} anchor={anchor} onOpenDoc={onOpenDoc} />
        {/if}

        <!-- 正文下面的面板：子项（放在这篇同名文件夹里的文档）和被引用（引用这一篇的文档）。
             两块合在一个容器里，它是正文栏的第二个孩子：正文栏是纵向弹性布局，正文让出多高它就占多高。
             看原始文件时不画；草稿还没有文件，既没有子项，也没有谁引用它。
             子项只给带编号的文档：路径型 id 的文档没有可以拿来命名文件夹的编号。 -->
        {#if !showRaw && !showingDraft}
          <div class="doc-panels">
            {#if type !== null && canHaveChildren(doc)}
              <Children
                {doc}
                {type}
                {collections}
                version={changedVersion}
                canCreate={editable}
                onOpenDoc={onOpenDoc}
                onDraft={onDraft === undefined ? undefined : draftFromPanel}
              />
            {/if}
            <Referrers
              {doc}
              {types}
              {collections}
              version={changedVersion}
              canCreate={editable}
              onOpenDoc={onOpenDoc}
              onDraft={onDraft === undefined ? undefined : draftFromPanel}
            />
          </div>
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
          onFocused={focused}
        />
      {/if}
    </div>
  {/if}
</dialog>

<ConfirmDialog
  open={deleteOpen}
  title={messages.doc.deleteTitle}
  // 还有子项时换一句：删掉这一篇，放在同名文件夹里的子项就没有上级了。
  body={childCount !== null && childCount > 0
    ? messages.doc.deleteBodyWithChildren(formatCount(childCount, i18n.lang))
    : messages.doc.deleteBody}
  confirmLabel={messages.doc.confirmDelete}
  cancelLabel={messages.doc.cancel}
  danger={true}
  busy={deleting}
  error={deleteError}
  onConfirm={() => void remove()}
  onCancel={() => (deleteOpen = false)}
/>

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

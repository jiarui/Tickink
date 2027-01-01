<script lang="ts">
  import { untrack } from 'svelte';
  import type { Collection, Facets, TypeDef } from '../lib/api/types';
  import type { CreateTarget } from '../lib/state/draft';
  import DocumentDoc from './DocumentDoc.svelte';
  import DraftDoc from './DraftDoc.svelte';
  import { cardFocus } from '../lib/state/focus.svelte';

  let {
    id,
    draft = false,
    draftCollection = '',
    draftType = '',
    draftFolder = '',
    anchor = '',
    libraryName = 'TickInk',
    collections = [],
    types = [],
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
    // 这一篇是草稿：还没有文件，点“保存”才建。集合页、看板、树和追溯面板的新建都开成它。
    draft?: boolean;
    // 草稿保存到哪个集合、那个集合的类型。从别的集合转过来开草稿时页面会换，这两个值晚一步才到。
    draftCollection?: string;
    draftType?: string;
    // 没有别的指定时，草稿放进正在浏览的那个子文件夹。
    draftFolder?: string;
    anchor?: string;
    // 库的名字，写进窗口标题的后半段。和应用其余页面用同一个来源，弹窗开着时标题不在两个名字之间跳。
    libraryName?: string;
    // 库里的集合。属性面板按 ref 字段的 of 从这里找出该去哪个集合里找候选值。
    collections: Collection[];
    // 页面已经取好的类型：传下去，弹窗不用再取一遍。
    types?: TypeDef[];
    // 文档所在集合的聚合。属性面板用它给字符串列表字段提候选值。
    facets?: Facets | null;
    // 打开后把焦点放到这个字段上。新建的草稿用它把光标交给标题栏，点完“新建”就能直接打字。
    focusField?: string | null;
    // 关闭是一次导航，由集合页决定去哪个地址，所以和别的跳转一样过离开守卫。
    onClose: () => void;
    onOpenDoc: (id: string, anchor: string) => void;
    // 这次打开期间改过东西：关掉或者换到别的文档时告诉后面的那一页重新取数。
    onChanged: (typeName?: string) => void;
    onFocused?: () => void;
    // 草稿建成了：后面的列表重取，地址换成新文档。
    onDraftSaved?: (id: string) => Promise<void> | void;
    // 追溯面板里的“新建”（下游和相关）：换成一篇草稿，初值里带着指向那个节点的引用和它的上下文引用。
    onDraft?: (target: CreateTarget) => void;
  } = $props();

  let dialog = $state<HTMLDialogElement | undefined>();
  let pressedOnBackdrop = false;
  // 草稿刚保存成真文档：换到已有文档之后留在编辑里，第一次载入后清掉。
  let startEditing = $state(false);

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

  // 草稿建成了：先记下“留在编辑里”，再让集合页换成新文档的地址。
  async function draftSaved(createdId: string): Promise<void> {
    startEditing = true;
    await onDraftSaved?.(createdId);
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
  {#if draft}
    <DraftDoc
      {draftCollection}
      {draftType}
      {draftFolder}
      {libraryName}
      {collections}
      {facets}
      {focusField}
      {onClose}
      {onOpenDoc}
      {onChanged}
      {onFocused}
      {types}
      onDraftSaved={draftSaved}
    />
  {:else}
    <DocumentDoc
      {id}
      {anchor}
      {libraryName}
      {collections}
      {types}
      {facets}
      {focusField}
      {startEditing}
      onStarted={() => (startEditing = false)}
      {onClose}
      {onOpenDoc}
      {onChanged}
      {onFocused}
      {onDraft}
    />
  {/if}
</dialog>

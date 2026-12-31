<script lang="ts">
  import type { DocSummary, TypeDef } from '../lib/api/types';
  import type { KanbanView } from '../lib/views/config';
  import { canDrag } from '../lib/board/board';
  import { fieldText, type TitleResolver } from '../lib/format/fieldValue';
  import { i18n } from '../lib/i18n/index.svelte';
  import { docHref } from '../lib/router/route';
  import type { RowBadges } from '../lib/semantics/evaluate';
  import { deadlineFieldsOf, dueBadgesOf } from '../lib/due/due';
  import { today } from '../lib/due/clock.svelte';
  import DueBadge from './DueBadge.svelte';
  import JudgmentBadges from './JudgmentBadges.svelte';
  import PopupMenu from './PopupMenu.svelte';

  let {
    doc,
    view,
    type,
    types,
    currentKey,
    targets,
    parent,
    busy,
    conflict,
    badges,
    resolve,
    onOpen,
    onMove,
    onDragState,
  }: {
    doc: DocSummary;
    view: KanbanView;
    type: TypeDef | null;
    // 库里的全部类型：condition 这类字段显示文字时要用。
    types: TypeDef[];
    currentKey: string;
    targets: { key: string; title: string; value: string | null }[];
    // 这一张是哪一篇的子项：null 表示不是，卡片上不标。
    parent: string | null;
    busy: boolean;
    conflict: boolean;
    // 这一篇的徽章（判断、到了没到）：本轮语义结论给在行上的；还没有就不画。
    badges?: RowBadges;
    // 单个 ref 字段的“编号 → 标题”，拿不到就显示编号。
    resolve?: TitleResolver;
    onOpen: (id: string) => void;
    onMove: (value: string | null) => void;
    onDragState: (doc: DocSummary | null) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  // condition 这类要靠全部类型和消息表排文字的字段，显示时带上。
  const fieldContext = $derived({ types, trace: messages.doc.trace });
  const draggable = $derived(canDrag(doc) && !busy);
  const blockedReason = $derived(
    doc.editability === 'readonly'
      ? messages.doc.readonly
      : doc.editability === 'configError'
        ? messages.doc.readonlyConfig
        : !doc.canHaveChildren
          ? messages.board.pathId
          : messages.board.notDraggable,
  );

  function showFields(): string[] {
    return view.show;
  }

  // show 里的截止字段旁边跟一枚逾期或临期的提醒，对着今天的日期算；做完、作废的卡片一枚也没有。
  const dues = $derived(deadlineFieldsOf(type).length > 0 ? dueBadgesOf(type, doc.fields, today.value) : []);
</script>

<article
  class="board-card"
  class:busy
  class:blocked={!canDrag(doc)}
  class:conflict
  {draggable}
  data-id={doc.id}
  ondragstart={(event) => {
    if (!draggable || event.dataTransfer === null) return;
    event.dataTransfer.effectAllowed = 'move';
    event.dataTransfer.setData('text/plain', doc.id);
    onDragState(doc);
  }}
  ondragend={() => onDragState(null)}
>
  <div class="board-card-top">
    <a class="board-card-id" href={docHref(doc.id)} draggable="false" onclick={(event) => { event.preventDefault(); onOpen(doc.id); }}>
      {doc.id}
    </a>
    <PopupMenu
      label={messages.board.menu(doc.title || doc.id)}
      title={messages.board.moveTo}
      items={targets.map((target) => ({
        key: target.key,
        text: target.title,
        current: target.key === currentKey,
        disabled: target.key === currentKey || busy,
      }))}
      onPick={(key) => onMove(targets.find((target) => target.key === key)?.value ?? null)}
    />
  </div>

  {#if parent !== null}
    <a class="board-card-parent" href={docHref(parent)} draggable="false" onclick={(event) => { event.preventDefault(); onOpen(parent); }}>
      {messages.list.childOf(parent)}
    </a>
  {/if}

  <a class="board-card-title" href={docHref(doc.id)} draggable="false" onclick={(event) => { event.preventDefault(); onOpen(doc.id); }}>
    {fieldText(doc, 'title', type, i18n.lang) || messages.doc.noTitle}
  </a>

  <!-- 这一篇自己的判断求值、它的到了没到：本轮语义结论给在行上的。 -->
  {#if badges !== undefined && (badges.reached !== undefined || badges.judgment !== undefined)}
    <div class="board-card-badges">
      <JudgmentBadges judgment={badges.judgment} reached={badges.reached} />
    </div>
  {/if}

  {#if doc.hasErrors || conflict}
    <p class="board-card-flag">
      <span class="row-flag" aria-hidden="true">!</span>
      {conflict ? messages.doc.conflict : messages.list.errorRow}
    </p>
  {/if}

  {#if doc.tags.length > 0}
    <div class="board-card-tags">
      {#each doc.tags as tag (tag)}<span class="tag">{tag}</span>{/each}
    </div>
  {/if}

  {#if showFields().length > 0}
    <dl class="board-card-fields">
      {#each showFields() as name (name)}
        {@const text = fieldText(doc, name, type, i18n.lang, resolve, fieldContext)}
        {@const due = dues.find((item) => item.field === name)?.status}
        {#if text !== ''}
          <div class="board-card-field">
            <dt>{type?.fields.find((item) => item.name === name)?.label ?? name}</dt>
            <dd>{text}{#if due !== undefined}<DueBadge status={due} />{/if}</dd>
          </div>
        {/if}
      {/each}
    </dl>
  {/if}

  {#if !draggable && !busy}
    <span class="visually-hidden">{blockedReason}</span>
  {/if}
</article>

<script lang="ts">
  import type { DocSummary, TypeDef } from '../lib/api/types';
  import type { KanbanView } from '../lib/views/config';
  import { canDrag } from '../lib/board/board';
  import { fieldText } from '../lib/format/fieldValue';
  import { i18n } from '../lib/i18n/index.svelte';
  import { docHref } from '../lib/router/route';

  let {
    doc,
    view,
    type,
    currentKey,
    targets,
    busy,
    conflict,
    onOpen,
    onMove,
    onDragState,
  }: {
    doc: DocSummary;
    view: KanbanView;
    type: TypeDef | null;
    currentKey: string;
    targets: { key: string; title: string; value: string | null }[];
    busy: boolean;
    conflict: boolean;
    onOpen: (id: string) => void;
    onMove: (value: string | null) => void;
    onDragState: (doc: DocSummary | null) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  const draggable = $derived(canDrag(doc) && !busy);
  const blockedReason = $derived(
    !doc.editable ? messages.doc.readonly : doc.id.startsWith('~') ? messages.board.pathId : messages.board.notDraggable,
  );

  let open = $state(false);
  let root: HTMLDivElement | undefined = $state();
  let button: HTMLButtonElement | undefined = $state();

  function closeMenu(refocus: boolean): void {
    if (!open) return;
    open = false;
    if (refocus) button?.focus();
  }

  function pick(value: string | null): void {
    closeMenu(true);
    onMove(value);
  }

  $effect(() => {
    if (!open) return;
    const away = (event: MouseEvent): void => {
      if (root !== undefined && !root.contains(event.target as Node)) closeMenu(false);
    };
    addEventListener('mousedown', away);
    return () => removeEventListener('mousedown', away);
  });

  function showFields(): string[] {
    return view.show;
  }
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
    <div class="board-card-menu" bind:this={root}>
      <button
        type="button"
        class="board-card-menu-button"
        bind:this={button}
        aria-label={messages.board.menu(doc.title || doc.id)}
        aria-haspopup="menu"
        aria-expanded={open}
        onclick={() => (open = !open)}
        onkeydown={(event) => {
          if (event.key === 'Escape') closeMenu(true);
        }}
      >
        ⋯
      </button>
      {#if open}
        <div class="board-card-menu-list" role="menu" tabindex="-1" onkeydown={(event) => { if (event.key === 'Escape') closeMenu(true); }}>
          <span class="board-card-menu-title">{messages.board.moveTo}</span>
          {#each targets as target (target.key)}
            <button
              type="button"
              role="menuitem"
              class="board-card-menu-item"
              aria-current={target.key === currentKey ? 'true' : undefined}
              disabled={target.key === currentKey || busy}
              onclick={() => pick(target.value)}
            >
              {target.title}
            </button>
          {/each}
        </div>
      {/if}
    </div>
  </div>

  <a class="board-card-title" href={docHref(doc.id)} draggable="false" onclick={(event) => { event.preventDefault(); onOpen(doc.id); }}>
    {fieldText(doc, 'title', type, i18n.lang) || messages.doc.noTitle}
  </a>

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
        {@const text = fieldText(doc, name, type, i18n.lang)}
        {#if text !== ''}
          <div class="board-card-field">
            <dt>{type?.fields.find((item) => item.name === name)?.label ?? name}</dt>
            <dd>{text}</dd>
          </div>
        {/if}
      {/each}
    </dl>
  {/if}

  {#if !draggable && !busy}
    <span class="visually-hidden">{blockedReason}</span>
  {/if}
</article>

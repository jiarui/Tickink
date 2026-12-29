<script lang="ts">
  import type { Collection, TypeDef } from '../lib/api/types';
  import { fetchPresentations, fetchRelation, fetchTitles } from '../lib/api/queries';
  import { errorText, i18n } from '../lib/i18n/index.svelte';
  import { downloadText, exportFileName } from '../lib/download';
  import { type ExportFormat, exportKindOf, exportText, exportableRelations } from '../lib/semantics/index';
  import type { Semantics } from '../lib/semantics/evaluate';
  import IssueList from './IssueList.svelte';
  import { ApiError } from '../lib/api/client';

  // 导出一条关系的追溯表：选关系和格式，点下载在浏览器里生成文件。内容来自本轮的语义结论（lib/semantics/export），
  // 断链和标题不在投影里，下载时另取一次。relation 是带进来的预设（矩阵视图上的入口），没给就选第一条。
  let {
    types,
    collections,
    semantics,
    libraryName = '',
    engineVersion,
    relation = '',
    onClose,
  }: {
    types: TypeDef[];
    collections: Collection[];
    // 本轮的语义结论；还没到时不能导出。
    semantics: Semantics | null;
    // 抬头里的库名和引擎版本。版本没给时下载前问一次呈现清单。
    libraryName?: string;
    engineVersion?: string;
    relation?: string;
    onClose: () => void;
  } = $props();

  let dialog = $state<HTMLDialogElement | null>(null);
  // 预设只在一打开时取一次：之后选哪条关系是用户在这个小窗里定的事。
  // svelte-ignore state_referenced_locally
  let chosen = $state(relation);
  let format = $state<ExportFormat>('csv');
  let busy = $state(false);
  let error = $state<unknown>(null);
  let controller: AbortController | null = null;

  // 挂上来就开；关掉（×、Esc、遮罩）都交给 onClose，由调用方卸掉。
  $effect(() => {
    dialog?.showModal();
  });
  $effect(() => () => controller?.abort());

  const messages = $derived(i18n.messages.exporting);
  const relations = $derived(exportableRelations(types));
  // 预设的关系不在可选之列（类型改了）时退回第一条。
  const picked = $derived(relations.some((item) => item.key === chosen) ? chosen : (relations[0]?.key ?? ''));

  async function download(): Promise<void> {
    if (semantics === null || picked === '') return;
    busy = true;
    error = null;
    const mine = new AbortController();
    controller = mine;
    try {
      // 断链问整条关系（只要 missing 那一项），标题按集合各取一份：这两样都不在投影里。引擎版本没给时也在这里问。
      const [trace, presented, ...titleLists] = await Promise.all([
        fetchRelation(picked, { missingOnly: true }, false, mine.signal),
        engineVersion === undefined ? fetchPresentations(i18n.lang, mine.signal) : Promise.resolve(null),
        ...collections.map((collection) => fetchTitles(collection.name, false, mine.signal)),
      ]);
      const titles = new Map(titleLists.flat().map((entry) => [entry.id, entry.title]));
      const text = exportText(
        semantics,
        picked,
        format,
        { missing: trace.missing, titleOf: (id) => titles.get(id) ?? '' },
        {
          relation: picked,
          kind: exportKindOf(picked, types),
          library: libraryName,
          exported: new Date().toISOString(),
          engine: engineVersion ?? presented?.engine.version ?? '',
        },
      );
      downloadText(
        exportFileName(picked, format === 'csv' ? 'csv' : 'md'),
        text,
        format === 'csv' ? 'text/csv;charset=utf-8' : 'text/markdown;charset=utf-8',
      );
      onClose();
    } catch (problem) {
      error = problem;
    } finally {
      if (controller === mine) controller = null;
      busy = false;
    }
  }
</script>

<dialog bind:this={dialog} class="dialog" onclose={onClose}>
  <div class="dialog-form">
    <h2 class="dialog-title">{messages.title}</h2>
    <p class="dialog-body">{messages.hint}</p>

    {#if semantics === null}
      <p class="muted">{messages.pending}</p>
    {:else if picked === ''}
      <p class="muted">{messages.failed}</p>
    {:else}
      <label class="setting-field">
        <span>{messages.relation}</span>
        <select bind:value={chosen} disabled={busy}>
          {#each relations as item (item.key)}
            <option value={item.key}>{item.label}</option>
          {/each}
        </select>
      </label>
      <label class="setting-field">
        <span>{messages.format}</span>
        <select bind:value={format} disabled={busy}>
          <option value="csv">{messages.csv}</option>
          <option value="markdown">{messages.markdown}</option>
        </select>
      </label>
    {/if}

    {#if error !== null}
      <div class="form-error" role="alert">
        {errorText(error, i18n.lang)}
        {#if error instanceof ApiError}<IssueList issues={error.details} lang={i18n.lang} />{/if}
      </div>
    {/if}

    <div class="dialog-actions">
      <button type="button" class="button ghost" onclick={onClose} disabled={busy}>{messages.cancel}</button>
      <button type="button" class="button primary" onclick={() => void download()} disabled={busy || semantics === null || picked === ''}>
        {messages.download}
      </button>
    </div>
  </div>
</dialog>

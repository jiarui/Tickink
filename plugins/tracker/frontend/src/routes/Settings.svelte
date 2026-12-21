<script lang="ts">
  import type { LibraryInfo, Presentations, TypeDef } from '../lib/api/types';
  import { fetchPresentations, fetchTypes } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import Banner from '../components/Banner.svelte';
  import { errorText, i18n, viewIssueText, type Lang } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { buildOverview, type Overview } from '../lib/settings/overview';
  import { collectionHref, homeHref } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { flushActive } from '../lib/save/active';
  import { refresh } from '../lib/state/refresh.svelte';

  let { library }: { library: LibraryInfo | null } = $props();

  const messages = $derived(i18n.messages);
  let types = $state<TypeDef[] | null>(null);
  let typeError = $state<unknown>(null);
  let presentations = $state<Presentations | null>(null);
  let presentationError = $state<unknown>(null);
  let copiedFor = $state('');
  let copyFailedFor = $state('');
  let lastKey = '';

  // 类型和呈现清单都按语言重新取（label 在引擎里解析）。刷新按钮也走这里。
  $effect(() => {
    const lang = i18n.lang;
    const token = refresh.token;
    const key = lang + ':' + token;
    if (key === lastKey) return;
    lastKey = key;
    const controller = new AbortController();

    fetchTypes(lang, token !== 0, controller.signal)
      .then((value) => {
        types = value;
        typeError = null;
      })
      .catch((problem) => {
        if (isAbort(problem)) return;
        typeError = problem;
        types = null;
      });

    fetchPresentations(lang, controller.signal)
      .then((value) => {
        presentations = value;
        presentationError = null;
      })
      .catch((problem) => {
        if (isAbort(problem)) return;
        presentationError = problem;
        presentations = null;
      });

    return () => controller.abort();
  });

  const overview = $derived<Overview | null>(
    library === null ? null : buildOverview(library, typeError ? null : types, presentationError ? null : presentations, i18n.lang),
  );

  async function pickLanguage(event: Event): Promise<void> {
    const select = event.currentTarget as HTMLSelectElement;
    const lang = select.value as Lang;
    if (!(await flushActive())) {
      // 没存成就不切换：下拉框拨回当前的语言。
      select.value = i18n.lang;
      return;
    }
    i18n.set(lang);
    refresh.bump();
  }

  function goHome(event: MouseEvent): void {
    event.preventDefault();
    void router.navigate(homeHref());
  }

  function openCollection(event: MouseEvent, name: string): void {
    event.preventDefault();
    void router.navigate(collectionHref('?col=' + encodeURIComponent(name)));
  }

  // key 认的是哪一段片段（集合加序号）：同一个集合可能有好几段，复制成功的提示要落在点的那一段上。
  async function copySnippet(event: MouseEvent, key: string, snippet: string): Promise<void> {
    try {
      await navigator.clipboard.writeText(snippet);
      copiedFor = key;
      copyFailedFor = '';
      window.setTimeout(() => {
        if (copiedFor === key) copiedFor = '';
      }, 3000);
    } catch {
      // 权限被拒时退回到选中本行的文本，让用户自己按 Ctrl+C。点的那一段自己就带着文本框。
      copyFailedFor = key;
      const row = (event.currentTarget as HTMLElement).closest('tr');
      const area = row?.querySelector('textarea') as HTMLTextAreaElement | null;
      requestAnimationFrame(() => {
        area?.focus();
        area?.select();
      });
    }
  }
</script>

<section class="page settings-page">
  <header class="page-header">
    <div class="page-title">
      <h1>{messages.settings.title}</h1>
      <a href={homeHref()} onclick={goHome}>{messages.settings.backHome}</a>
    </div>
  </header>

  {#if library === null || overview === null}
    <Banner tone="error" title={messages.settings.library.missing}>
      <button type="button" class="button" onclick={() => refresh.bump()}>{messages.app.retry}</button>
    </Banner>
  {:else}
    <section class="settings-block">
      <h2>{messages.settings.language.title}</h2>
      <p class="muted">{messages.settings.language.hint}</p>
      <label class="setting-field">
        <span>{messages.nav.language}</span>
        <select value={i18n.lang} onchange={pickLanguage}>
          <option value="zh-CN">{messages.settings.language.chinese}</option>
          <option value="en">{messages.settings.language.english}</option>
        </select>
      </label>
    </section>

    <section class="settings-block">
      <h2>{messages.settings.library.title}</h2>
      <dl class="settings-facts">
        <dt>{messages.settings.library.path}</dt>
        <dd class="mono">{overview.path}</dd>
        <dt>{messages.settings.library.documents}</dt>
        <dd>{formatCount(overview.docCount, i18n.lang)}</dd>
        <dt>{messages.settings.library.types}</dt>
        <dd>{formatCount(overview.typeCount, i18n.lang)}</dd>
        <dt>{messages.settings.library.collections}</dt>
        <dd>{formatCount(overview.collectionCount, i18n.lang)}</dd>
      </dl>
      <p class="muted">{messages.settings.library.layout}</p>
      <button type="button" class="button ghost" onclick={() => refresh.bump()}>{messages.settings.library.reload}</button>
    </section>

    <section class="settings-block">
      <h2>{messages.settings.collections.title}</h2>
      {#if overview.collections.length === 0}
        <p class="muted">{messages.settings.collections.empty}</p>
      {:else}
        <div class="settings-table-wrap">
          <table class="settings-table">
            <thead>
              <tr>
                <th>{messages.settings.collections.name}</th>
                <th>{messages.settings.collections.type}</th>
                <th>{messages.settings.collections.prefix}</th>
                <th>{messages.settings.collections.documents}</th>
                <th>{messages.settings.collections.views}</th>
                <th>{messages.settings.collections.problems}</th>
              </tr>
            </thead>
            <tbody>
              {#each overview.collections as row (row.name)}
                <tr>
                  <td data-label={messages.settings.collections.name}>
                    <a href={collectionHref('?col=' + encodeURIComponent(row.name))} onclick={(event) => openCollection(event, row.name)}>{row.name}</a>
                    {#if row.configError}<span class="badge error">{messages.settings.collections.configError}</span>{/if}
                  </td>
                  <td data-label={messages.settings.collections.type}>{row.typeLabel}</td>
                  <td class="mono" data-label={messages.settings.collections.prefix}>{row.idPrefix}</td>
                  <td data-label={messages.settings.collections.documents}>{formatCount(row.docCount, i18n.lang)}</td>
                  <td data-label={messages.settings.collections.views}>
                    <div class="view-chips">
                      {#each row.views as view (view.id)}
                        <span class="chip">{view.name}{#if view.isDefault}<span class="chip-note"> · {messages.settings.collections.default}</span>{/if}</span>
                      {/each}
                    </div>
                  </td>
                  <td data-label={messages.settings.collections.problems}>{row.issueCount > 0 ? formatCount(row.issueCount, i18n.lang) : '—'}</td>
                </tr>
                <!-- 缺哪个视图就给哪一段可复制的配置；同一个集合最多两段（看板、追溯）。 -->
                {#each row.snippets as snippet, index (snippet.kind)}
                  {@const key = `${row.name}:${index}`}
                  <tr class="snippet-row">
                    <td colspan="6">
                      <div class="snippet">
                        <strong>
                          {snippet.kind === 'kanban' ? messages.settings.snippet.missing : messages.settings.snippet.traceMissing}
                        </strong>
                        {#if snippet.text !== null}
                          <button
                            type="button"
                            class="button ghost"
                            onclick={(event) => void copySnippet(event, key, snippet.text ?? '')}
                          >
                            {#if copiedFor === key}
                              {messages.settings.snippet.copied}
                            {:else if snippet.kind === 'kanban'}
                              {messages.settings.snippet.copy}
                            {:else}
                              {messages.settings.snippet.traceCopy}
                            {/if}
                          </button>
                          <p class="muted">{messages.settings.snippet.where}</p>
                          <textarea class="snippet-text mono" readonly rows="5" value={snippet.text}></textarea>
                          {#if copyFailedFor === key}<p class="snippet-error">{messages.settings.snippet.failed}</p>{/if}
                        {:else if snippet.hint === 'noEnum'}
                          <p class="muted">{messages.settings.snippet.noEnum}</p>
                        {:else if snippet.hint === 'noRelation'}
                          <p class="muted">{messages.settings.snippet.noRelation}</p>
                        {:else if snippet.hint === 'noType'}
                          <p class="muted">{messages.settings.viewProblems.typesUnavailable}</p>
                        {/if}
                      </div>
                    </td>
                  </tr>
                {/each}
              {/each}
            </tbody>
          </table>
        </div>
      {/if}

      <h3>{messages.settings.viewProblems.title}</h3>
      {#if !overview.typesAvailable}
        <p class="muted">{messages.settings.viewProblems.typesUnavailable}</p>
      {:else if overview.problems.length === 0}
        <p class="muted">{messages.settings.viewProblems.empty}</p>
      {:else}
        <ul class="issues">
          {#each overview.problems as problem, index (problem.collection + ':' + problem.code + ':' + index)}
            <li class="issue issue-warning">
              <span class="issue-dot" aria-hidden="true"></span>
              <span class="issue-text">
                {messages.settings.viewProblems.item(problem.collection, viewIssueText(problem.code, problem.params, i18n.lang))}
              </span>
            </li>
          {/each}
        </ul>
      {/if}
    </section>

    <section class="settings-block">
      <h2>{messages.settings.presentation.title}</h2>
      {#if presentationError}
        <Banner tone="error" title={messages.settings.presentation.loadFailed}>
          <p>{errorText(presentationError, i18n.lang)}</p>
        </Banner>
      {:else if presentations === null}
        <p class="muted">{messages.app.loading}</p>
      {:else}
        <dl class="settings-facts">
          <dt>{messages.settings.presentation.engineVersion}</dt>
          <dd class="mono">{presentations.engine.version}</dd>
          <dt>{messages.settings.presentation.apiVersion}</dt>
          <dd class="mono">{presentations.engine.apiVersion}</dd>
        </dl>

        {#if presentations.presentations.length === 0}
          <p class="muted">{messages.settings.presentation.none}</p>
        {:else}
          <div class="settings-table-wrap">
            <table class="settings-table">
              <thead>
                <tr>
                  <th>{messages.settings.presentation.name}</th>
                  <th>{messages.settings.presentation.version}</th>
                  <th>{messages.settings.presentation.prefix}</th>
                  <th>{messages.settings.presentation.views}</th>
                </tr>
              </thead>
              <tbody>
                {#each presentations.presentations as plugin (plugin.name)}
                  <tr>
                    <td data-label={messages.settings.presentation.name}>{plugin.label}{#if plugin.default}<span class="chip-note"> · {messages.settings.presentation.isDefault}</span>{/if}</td>
                    <td class="mono" data-label={messages.settings.presentation.version}>{plugin.version}</td>
                    <td class="mono" data-label={messages.settings.presentation.prefix}>{plugin.prefix}</td>
                    <td data-label={messages.settings.presentation.views}>{plugin.views.join(', ')}</td>
                  </tr>
                {/each}
              </tbody>
            </table>
          </div>
        {/if}

        {#if presentations.warnings.length > 0}
          <h3>{messages.settings.presentation.warnings}</h3>
          <ul class="issues">
            {#each presentations.warnings as warning, index (index)}
              <li class="issue issue-warning"><span class="issue-dot" aria-hidden="true"></span><span class="issue-text mono">{warning}</span></li>
            {/each}
          </ul>
        {/if}
      {/if}
    </section>
  {/if}
</section>

<script lang="ts">
  import { untrack } from 'svelte';
  import type { Issue, LibraryInfo, Presentations, TypeDef } from '../lib/api/types';
  import { fetchPresentations, fetchRelation, fetchTraceRows, fetchTypes, postQuery } from '../lib/api/queries';
  import { isAbort } from '../lib/api/client';
  import Banner from '../components/Banner.svelte';
  import IssueList from '../components/IssueList.svelte';
  import { errorText, i18n, type Lang } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import { buildOverview, type Overview } from '../lib/settings/overview';
  import {
    collectDocumentIssues,
    hasErrorIssue,
    loadBodyLinkIssues,
    loadDocumentIssues,
    mergeConfigIssues,
    viewConfigIssuesOf,
  } from '../lib/settings/issues';
  import { documentIssues } from '../lib/settings/issues.svelte';
  import { collectionHref, docHref, homeHref, withDoc } from '../lib/router/route';
  import { router } from '../lib/router/router.svelte';
  import { flushActive } from '../lib/save/active';
  import { refresh } from '../lib/state/refresh.svelte';
  import { semanticStore } from '../lib/semantics/store.svelte';
  import ExportDialog from '../components/ExportDialog.svelte';

  let { library }: { library: LibraryInfo | null } = $props();

  const messages = $derived(i18n.messages);
  let types = $state<TypeDef[] | null>(null);
  let typeError = $state<unknown>(null);
  let presentations = $state<Presentations | null>(null);
  let presentationError = $state<unknown>(null);
  let copiedFor = $state('');
  let copyFailedFor = $state('');
  let lastKey = '';
  // 导出关系的小窗开着时为 true。
  let exporting = $state(false);

  // 类型和呈现清单都按语言重新取（label 在引擎里解析）。刷新按钮也走这里。
  $effect(() => {
    const lang = i18n.lang;
    // “重新读取”等锚点落定再跟着取：key 认落定到哪一轮，不带 refresh=1，读刚扫出来的那份快照。
    const key = lang + ':' + refresh.settled;
    if (key === lastKey) return;
    lastKey = key;
    const controller = new AbortController();

    fetchTypes(lang, false, controller.signal)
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

  const viewIssues = $derived(
    viewConfigIssuesOf(library, typeError ? null : types, presentationError ? null : presentations, i18n.lang),
  );
  const configIssues = $derived(mergeConfigIssues(library?.issues ?? [], viewIssues));
  const docIssueData = $derived.by(() => {
    const entries = collectDocumentIssues(documentIssues.docs);
    const issues = entries.map((entry) => entry.issue);
    const targets = new Map<Issue, { id: string; collection: string }>();
    for (const entry of entries) targets.set(entry.issue, { id: entry.docId, collection: entry.collection });
    return { issues, targets };
  });

  // 带问题的文档清单：只有设置页要用，打开设置页（或者落定到没取过的那一轮、集合名单变了）才取，各集合一起发。
  // 顶栏的角标和首页的横幅读库信息里的计数，不靠这份清单。
  let docsLoadedFor = '';
  let docsLoadingFor = '';
  let docsSeq = 0;
  // 在途请求的控制器：只有换到新一轮或者组件销毁时才取消。副作用重跑而 key 没变时，上面的守卫直接返回，
  // 不能把还在途的这一轮请求一起取消掉。
  let docsAbort: AbortController | null = null;
  $effect(() => {
    if (library === null) {
      docsAbort?.abort();
      docsAbort = null;
      docsLoadingFor = '';
      documentIssues.setLoading(false);
      return;
    }
    const key = JSON.stringify([library.path, refresh.settled, library.collections.map((item) => item.name)]);
    if (key === docsLoadedFor || key === docsLoadingFor) return;
    const info = untrack(() => library);
    // 文案在界面上按问题码翻译，取数不跟着语言重来；读 lang 会让语言切换带着重跑并取消在途请求。
    const lang = untrack(() => i18n.lang);
    docsAbort?.abort();
    const controller = new AbortController();
    docsAbort = controller;
    const seq = ++docsSeq;
    docsLoadingFor = key;
    const isCurrent = () => !controller.signal.aborted && seq === docsSeq;
    documentIssues.setLoading(true);
    loadDocumentIssues({
      collections: info.collections,
      lang,
      fetchPage: (query, lang, refresh, signal) => postQuery(query, lang, refresh, signal),
      signal: controller.signal,
      isCurrent,
    })
      .then((result) => {
        if (result.stale || !isCurrent()) return;
        docsLoadedFor = key;
        documentIssues.setDocs(result.docs);
      })
      .catch((problem) => {
        if (isAbort(problem) || !isCurrent()) return;
        docsLoadedFor = key;
        documentIssues.setError(problem);
      })
      .finally(() => {
        if (isCurrent()) documentIssues.setLoading(false);
      });
  });
  $effect(() => () => {
    docsAbort?.abort();
  });

  function openDocIssue(issue: Issue): void {
    const target = docIssueData.targets.get(issue);
    if (target === undefined) return;
    void router.navigate(collectionHref(withDoc('?col=' + encodeURIComponent(target.collection), { id: target.id, anchor: '' })));
  }

  // 追溯语义问题：类型声明上的（声明写错、没启用、关系的另一头没启用）和每一篇判断句的。全在本轮的语义结论里，
  // 不另发请求；结论没到时是 null，页面上说一声。判断句的问题按文件找回文档，点得开。
  const semantics = $derived(semanticStore.semantics);
  const semanticData = $derived.by(() => {
    if (semantics === null) return null;
    const targets = new Map(semantics.projection.docs.map((doc) => [doc.path, { id: doc.id, collection: doc.collection }]));
    return { declared: semantics.decl.issues, docs: semantics.docIssues(), targets };
  });
  function openSemanticIssue(issue: Issue): void {
    const target = semanticData?.targets.get(issue.file);
    if (target === undefined) return;
    void router.navigate(collectionHref(withDoc('?col=' + encodeURIComponent(target.collection), { id: target.id, anchor: '' })));
  }

  // 正文断链默认收起、不发请求；展开、点重新读取或落定到没查过的那一轮时才查。
  let linksOpen = $state(false);
  let linksLoading = $state(false);
  let linksItems = $state<Array<{ sourceId: string; ref: string; reason: string }>>([]);
  let linksSources = $state<Record<string, { title: string; number: string; collection: string }>>({});
  let linksErrors = $state<unknown[]>([]);
  let linksLoadedFor = $state<number | null>(null);
  let linksLoadingFor = $state<number | null>(null);
  let linksAbort: AbortController | null = null;
  let linksSeq = 0;

  async function loadLinks(): Promise<void> {
    const typeList = types;
    if (typeList === null) return;
    linksAbort?.abort();
    const controller = new AbortController();
    linksAbort = controller;
    const seq = ++linksSeq;
    const settled = refresh.settled;
    // 同步先记下正在加载的落定轮，下面读写的状态变化不会再让下面的 $effect 重复触发同一轮。
    linksLoadingFor = settled;
    linksLoading = true;
    const isCurrent = () => !controller.signal.aborted && seq === linksSeq;

    try {
      const result = await loadBodyLinkIssues({
        types: typeList,
        refresh: false,
        fetchRelation,
        signal: controller.signal,
        isCurrent,
      });
      if (result.stale || !isCurrent()) return;
      linksItems = result.items;
      linksErrors = result.errors;
      linksLoadedFor = settled;

      // 来源编号分批取编号/标题，接口一次最多 500 个；某批失败只让那批标题退回句柄，断链列表照常显示。
      const ids = [...new Set(result.items.map((item) => item.sourceId))];
      const sources: Record<string, { title: string; number: string; collection: string }> = {};
      for (let start = 0; start < ids.length; start += 500) {
        try {
          const rows = await fetchTraceRows(ids.slice(start, start + 500), false, controller.signal);
          for (const row of rows) {
            sources[row.id] = { title: row.title, number: row.number, collection: row.collection };
          }
        } catch (problem) {
          if (isAbort(problem) || !isCurrent()) return;
        }
        if (!isCurrent()) return;
      }
      linksSources = sources;
    } catch (problem) {
      if (!isAbort(problem) && isCurrent()) linksErrors = [...linksErrors, problem];
    } finally {
      if (seq === linksSeq) {
        linksLoading = false;
        linksLoadingFor = null;
      }
    }
  }

  function toggleLinks(): void {
    if (linksOpen) {
      linksOpen = false;
      linksAbort?.abort();
    } else {
      linksOpen = true;
    }
  }

  // 展开且类型表已就绪才拉断链：类型还没回来时展开不先用空类型表扫一遍再误标已加载。
  $effect(() => {
    const settled = refresh.settled;
    const typesReady = types !== null;
    if (linksOpen && typesReady && linksLoadedFor !== settled && linksLoadingFor !== settled) {
      untrack(() => {
        void loadLinks();
      });
    }
  });

  function linkReasonText(reason: string): string {
    if (reason === 'deleted') return messages.doc.trace.linkDeleted;
    if (reason === 'ambiguous') return messages.doc.trace.linkAmbiguous;
    return messages.doc.trace.linkNotFound;
  }

  function openLinkSource(sourceId: string): void {
    const source = linksSources[sourceId];
    if (source !== undefined && source.collection !== '') {
      void router.navigate(
        collectionHref(withDoc('?col=' + encodeURIComponent(source.collection), { id: sourceId, anchor: '' })),
      );
    } else {
      void router.navigate(docHref(sourceId));
    }
  }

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
      <div class="actions">
        <button
          type="button"
          class="button ghost"
          onclick={async () => {
            if (await flushActive()) refresh.bump();
          }}
        >
          {messages.settings.library.reload}
        </button>
        <!-- 导出一条关系的追溯表：在浏览器里生成文件下载。类型读不到时没有关系可选，不给入口。 -->
        {#if types !== null}
          <button type="button" class="button ghost" onclick={() => (exporting = true)}>{messages.exporting.open}</button>
        {/if}
      </div>
    </section>

    <section class="settings-block">
      <h2>{messages.settings.issueSummary.title}</h2>

      <h3>
        {messages.settings.issueSummary.configTitle}
        {#if hasErrorIssue(configIssues)}<span class="badge error">{messages.settings.issueSummary.hasErrors}</span>{/if}
      </h3>
      {#if typeError !== null || types === null}
        <p class="muted">{messages.settings.viewProblems.typesUnavailable}</p>
      {/if}
      {#if configIssues.length === 0}
        <p class="muted">{messages.settings.issueSummary.configEmpty}</p>
      {/if}
      <IssueList issues={configIssues} lang={i18n.lang} />

      <h3>
        {messages.settings.issueSummary.docsTitle}
        {#if hasErrorIssue(docIssueData.issues)}<span class="badge error">{messages.settings.issueSummary.hasErrors}</span>{/if}
      </h3>
      {#if documentIssues.loading && documentIssues.docs.length === 0}
        <p class="muted">{messages.list.loading}</p>
      {:else if docIssueData.issues.length === 0}
        <p class="muted">{messages.settings.issueSummary.docsEmpty}</p>
      {/if}
      <IssueList issues={docIssueData.issues} lang={i18n.lang} onSelect={openDocIssue} />
      {#if documentIssues.error !== null}
        <p class="muted">{errorText(documentIssues.error, i18n.lang)}</p>
      {/if}

      <!-- 追溯语义问题：类型声明上的和每篇判断句的，都带类型文件或文档的路径和行号。 -->
      <h3>{messages.settings.issueSummary.semanticTitle}</h3>
      {#if semanticData === null}
        <p class="muted">{messages.settings.issueSummary.semanticPending}</p>
      {:else if semanticData.declared.length === 0 && semanticData.docs.length === 0}
        <p class="muted">{messages.settings.issueSummary.semanticEmpty}</p>
      {:else}
        <IssueList issues={semanticData.declared} lang={i18n.lang} />
        <IssueList issues={semanticData.docs} lang={i18n.lang} onSelect={openSemanticIssue} />
      {/if}

      <h3>{messages.settings.issueSummary.linksTitle}</h3>
      <p>
        <button type="button" class="button ghost" onclick={toggleLinks}>
          {linksOpen ? messages.settings.issueSummary.linksCollapse : messages.settings.issueSummary.linksCheck}
        </button>
      </p>
      {#if linksOpen}
        {#if linksLoadedFor === null && linksErrors.length === 0}
          <p class="muted">{messages.list.loading}</p>
        {:else}
          {#if linksItems.length === 0 && linksErrors.length === 0}
            <p class="muted">{messages.settings.issueSummary.linksEmpty}</p>
          {:else if linksItems.length > 0}
            <p class="muted">{messages.settings.issueSummary.linksHint}</p>
            <p>{messages.settings.issueSummary.linksCount(linksItems.length)}</p>
            <ul class="links-list">
              {#each linksItems as item, index (item.sourceId + ':' + item.ref + ':' + index)}
                {@const source = linksSources[item.sourceId]}
                <li>
                  <button type="button" class="link-issue" onclick={() => openLinkSource(item.sourceId)}>
                    <span class="link-source">
                      {#if source}{source.number === '' ? '' : source.number + ' '}{source.title}{:else}{item.sourceId}{/if}
                    </span>
                    <code>{item.ref}</code>
                    <span class="muted">{linkReasonText(item.reason)}</span>
                  </button>
                </li>
              {/each}
            </ul>
          {/if}
          {#each linksErrors as problem, index (index)}
            <p class="links-error">
              <span>{errorText(problem, i18n.lang)}</span>
              <button type="button" class="button ghost" onclick={() => void loadLinks()}>
                {messages.settings.issueSummary.linksRetry}
              </button>
            </p>
          {/each}
          {#if linksLoading}<p class="muted">{messages.list.loading}</p>{/if}
        {/if}
      {/if}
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

{#if exporting && library !== null && types !== null}
  <ExportDialog
    {types}
    collections={library.collections}
    {semantics}
    libraryName={library.name}
    engineVersion={presentations?.engine.version ?? ''}
    onClose={() => (exporting = false)}
  />
{/if}

<style>
  .links-list {
    list-style: none;
    margin: 6px 0 10px;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: 3px;
  }

  .link-issue {
    display: flex;
    flex-wrap: wrap;
    align-items: baseline;
    gap: 8px;
    width: 100%;
    padding: 4px 6px;
    border: none;
    border-radius: 6px;
    background: transparent;
    color: inherit;
    font: inherit;
    text-align: left;
    cursor: pointer;
  }

  .link-issue:hover {
    background: var(--surface-2);
  }

  .links-error {
    display: flex;
    align-items: center;
    gap: 8px;
    color: var(--danger);
  }
</style>

<script lang="ts">
  import type { Snippet } from 'svelte';
  import type { Collection, Facets, FieldDef, FieldFacet, TypeDef } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import type { TitleResolver } from '../lib/format/fieldValue';
  import { otherCount } from '../lib/board/board';
  import { judgedFiltersOf } from '../lib/semantics/filters';
  import { refOptions } from '../lib/refs/options.svelte';
  import { optionsOf, relationParts } from '../lib/refs/targets';
  import { filterLimitOf, tagChipLimit, usesPicker, type FilterChoice } from '../lib/list/filterChoices';
  import { isDeadline } from '../lib/due/due';
  import { relativeKinds, type RelativeKind } from '../lib/due/relative';
  import {
    activeFilters,
    hasFilters,
    type ConditionState,
    type FilterNaming,
    type ListState,
    type RelativeCondition,
    type SemanticCondition,
  } from '../lib/state/listState';
  import { filterRows } from '../lib/list/filterFields';
  import FilterPicker from './FilterPicker.svelte';

  let {
    type,
    types = [],
    facets,
    collection,
    list,
    hiddenField,
    hideFolder,
    resolve,
    onQuery,
    onToggleTag,
    onToggleValue,
    onCondition,
    onFolder,
    onRemove,
    onToggleSemantic,
    onToggleRelative,
    onClear,
    children,
  }: {
    type: TypeDef | null;
    // 库里全部的类型：按判断的条件写的是别的关系“<类型>.<字段>”，片上的文字要用它们的显示名。
    types?: TypeDef[];
    facets: Facets | null;
    collection: Collection;
    list: ListState;
    hiddenField?: string;
    // 树形视图里展开就是选文件夹，筛选条上不再给文件夹的下拉。
    hideFolder?: boolean;
    // 单个 ref 字段的“编号 → 标题”，拿不到就显示编号。
    resolve?: TitleResolver;
    onQuery: (value: string) => void;
    onToggleTag: (tag: string) => void;
    onToggleValue: (field: string, value: string) => void;
    onCondition: (field: string, patch: Partial<Omit<ConditionState, 'field'>>) => void;
    onFolder: (folder: string | undefined) => void;
    onRemove: (key: string) => void;
    // “按判断筛选”分组里的片：点一下把这条语义条件加进地址栏，再点一下去掉。
    onToggleSemantic: (condition: SemanticCondition) => void;
    // 截止日期行上的快捷片：点一下把这个关键字加进地址栏，再点一下去掉；同一个字段换一个关键字是替换。
    onToggleRelative: (condition: RelativeCondition) => void;
    onClear: () => void;
    // 筛选条常驻一行右端的附加控件（表格的密度菜单）。放在这里才跟“筛选”排在一起。
    children?: Snippet;
  } = $props();

  const messages = $derived(i18n.messages);
  // 默认收起：常驻的只有搜索框和已经启用的条件，地址栏里的条件不会看不见。点开才看到每一行的筛选片。
  let expanded = $state(false);
  let searchInput = $state<HTMLInputElement | null>(null);
  let timer: ReturnType<typeof setTimeout> | null = null;

  // 按 / 把光标交到搜索框：集合页的键盘入口。焦点已经在可输入的地方、或者在弹窗里时不抢，
  // 输入法组字时也不响应。比 event.code 而不是 key：中文输入法的标点模式下按出来的是顿号。
  $effect(() => {
    const handler = (event: KeyboardEvent): void => {
      if (event.defaultPrevented || event.ctrlKey || event.metaKey || event.altKey || event.isComposing) return;
      if (event.code !== 'Slash' || event.shiftKey) return;
      const target = event.target;
      if (target instanceof Element && target.closest('input, textarea, select, [contenteditable="true"], dialog')) return;
      event.preventDefault();
      searchInput?.focus();
      searchInput?.select();
    };
    addEventListener('keydown', handler);
    return () => removeEventListener('keydown', handler);
  });

  function onSearchInput(event: Event): void {
    const value = (event.currentTarget as HTMLInputElement).value;
    if (timer !== null) clearTimeout(timer);
    timer = setTimeout(() => {
      timer = null;
      onQuery(value);
    }, 250);
  }

  // 地址栏里的关键字变了（点了清除、去掉一个片），等着的这次输入就作废：不然它会在那次导航之后
  // 把刚清掉的关键字再写回去。只认关键字本身变了，别的条件变了不动它。
  let seenQuery: string | undefined;
  $effect(() => {
    const q = list.q;
    const previous = seenQuery ?? q;
    seenQuery = q;
    if (q === previous) return;
    if (timer !== null) {
      clearTimeout(timer);
      timer = null;
    }
  });

  $effect(() => () => {
    if (timer !== null) clearTimeout(timer);
  });

  function conditionOf(field: string): ConditionState {
    return list.conditions.find((item) => item.field === field) ?? { field, values: [], unset: false, other: false, from: '', to: '' };
  }

  function facetOf(field: string): FieldFacet | null {
    return facets?.fields.find((item) => item.field === field) ?? null;
  }

  function facetValues(field: string): { value: string; count: number }[] {
    return facetOf(field)?.values ?? [];
  }

  function facetUnset(field: string): number {
    return facetOf(field)?.unset ?? 0;
  }

  // 枚举字段的兜底片“其他”收多少篇：没有值的，加上取值不在取值表里的。
  function facetOther(field: string): number {
    return otherCount(facets, fieldOf(field));
  }

  // 看板把 groupBy 这个维度交给列了，筛选条里再出现一行只会让人以为它有用。
  // 每行是什么形状（值片、日期、先搜再选、自由输入）由装配逻辑按字段类型和聚合结果定。
  const rows = $derived(filterRows(type, facets, hiddenField));
  let rowText = $state<Record<string, string>>({});

  function fieldOf(name: string): FieldDef | undefined {
    return type?.fields.find((field) => field.name === name);
  }

  function valueLabel(field: string, value: string): string {
    const definition = fieldOf(field);
    if (definition?.type === 'enum') return definition.labels?.[value] ?? value;
    if (definition?.type === 'ref') return resolve?.(value) ?? value;
    return value;
  }

  // 一个字段的候选选项，值片和下拉共用一份：聚合里的取值，加上条件里选了、聚合里却没有的值
  // （分享来的地址，或别的条件筛没了），最后是“其他”或“未设置”。零计数的兜底项只是噪音，除非正选着。
  function valueChoices(field: FieldDef): FilterChoice[] {
    const condition = conditionOf(field.name);
    const chosen = (value: string): boolean => condition.values.includes(value);
    const choices: FilterChoice[] = [];
    const listed = new Set<string>();
    for (const item of facetValues(field.name)) {
      if (item.value === '') continue;
      listed.add(item.value);
      choices.push({
        key: `value:${item.value}`,
        display: valueLabel(field.name, item.value),
        value: item.value,
        count: item.count,
        active: chosen(item.value),
        pick: () => onToggleValue(field.name, item.value),
      });
    }
    for (const value of condition.values) {
      if (listed.has(value)) continue;
      choices.push({
        key: `value:${value}`,
        display: valueLabel(field.name, value),
        value,
        count: null,
        active: true,
        pick: () => onToggleValue(field.name, value),
      });
    }
    if (field.type === 'enum') {
      const count = facetOther(field.name);
      if (count > 0 || condition.other) {
        choices.push({
          key: 'other',
          display: messages.list.other,
          count,
          active: condition.other,
          pick: () => onCondition(field.name, { other: !condition.other }),
        });
      }
    } else {
      const count = facetUnset(field.name);
      if (count > 0 || condition.unset) {
        choices.push({
          key: 'unset',
          display: messages.list.unset,
          count,
          active: condition.unset,
          pick: () => onCondition(field.name, { unset: !condition.unset }),
        });
      }
    }
    return choices;
  }

  // 引用字段超过聚合上限、没有 facet 时的先搜再选：候选是引用字段按类型缓存的全部文档，没有计数。
  function pickChoices(field: FieldDef): FilterChoice[] {
    const condition = conditionOf(field.name);
    const options = optionsOf(field, type?.name ?? '', refOptions);
    const listed = new Set(options.map((option) => option.value));
    const choices: FilterChoice[] = options.map((option) => ({
      key: `value:${option.value}`,
      display: option.label,
      value: option.value,
      count: null,
      active: condition.values.includes(option.value),
      pick: () => onToggleValue(field.name, option.value),
    }));
    for (const value of condition.values) {
      if (listed.has(value)) continue;
      choices.push({
        key: `value:${value}`,
        display: valueLabel(field.name, value),
        value,
        count: null,
        active: true,
        pick: () => onToggleValue(field.name, value),
      });
    }
    return choices;
  }

  // 标签是开放的，没有字段可以挂 filter，自己按内置阈值决定直排还是收进下拉。
  function tagChoices(): FilterChoice[] {
    const choices: FilterChoice[] = [];
    const listed = new Set<string>();
    for (const tag of facets?.tags ?? []) {
      listed.add(tag.value);
      choices.push({
        key: `tag:${tag.value}`,
        display: tag.value,
        value: tag.value,
        count: tag.count,
        active: list.tags.includes(tag.value),
        pick: () => onToggleTag(tag.value),
      });
    }
    for (const tag of list.tags) {
      if (listed.has(tag)) continue;
      choices.push({
        key: `tag:${tag}`,
        display: tag,
        value: tag,
        count: null,
        active: true,
        pick: () => onToggleTag(tag),
      });
    }
    return choices;
  }

  const naming = $derived<FilterNaming>({
    group: (field) =>
      field === 'tags' ? messages.list.tags : field === 'folder' ? messages.list.folder : (fieldOf(field)?.label ?? field),
    value: valueLabel,
    unset: messages.list.unset,
    other: messages.list.other,
    pair: messages.list.pair,
    range: (field, from, to) =>
      from !== '' && to !== ''
        ? messages.list.rangeBoth(field, from, to)
        : from !== ''
          ? messages.list.rangeFrom(field, from)
          : messages.list.rangeTo(field, to),
    // 语义条件：“<类型>.<字段>”：说清是被哪个类型的哪个字段指向的、或者哪个字段没有来源。类型或字段读不到时退回名字。
    semantic: judgedNaming(),
    relative: {
      overdue: messages.list.dueOverdueChip,
      today: messages.list.dueTodayChip,
      week: messages.list.dueWeekChip,
      month: messages.list.dueMonthChip,
    },
  });

  // 语义条件在筛选条上的文字。关系里的类型和字段换成显示名；unmet 只写类型。
  function judgedNaming(): FilterNaming['semantic'] {
    const labels = (relation: string) => {
      const parts = relationParts(relation);
      const holderName = parts?.holder ?? relation;
      const fieldName = parts?.field ?? '';
      const holder = types.find((item) => item.name === holderName);
      const field = holder?.fields.find((item) => item.name === fieldName);
      return { holder: holder?.label ?? holderName, field: field?.label ?? fieldName };
    };
    return {
      unreferenced: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.unreferencedBy(holder, field);
      },
      unsourced: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.unsourcedBy(holder, field);
      },
      unreached: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.unreachedBy(holder, field);
      },
      unmet: (type) => {
        const holder = types.find((item) => item.name === type);
        return messages.list.unmetBy(holder?.label ?? type);
      },
      blocked: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.blockedBy(holder, field);
      },
      pending: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.pendingBy(holder, field);
      },
      cycle: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.cycleBy(holder, field);
      },
      overlap: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.overlapBy(holder, field);
      },
    };
  }

  // “按判断筛选”一行：只列当前集合的类型上落得下来的条件，列哪些由类型声明推。
  const judgedFilters = $derived(type === null ? [] : judgedFiltersOf(types.length > 0 ? types : [type], type.name));

  function hasSemantic(option: SemanticCondition): boolean {
    return list.semantic.some((item) => item.kind === option.kind && item.target === option.target);
  }

  // 这个字段上选着的相对日期关键字；没选是 undefined。
  function relativeOf(field: string): RelativeKind | undefined {
    return list.relative.find((item) => item.field === field)?.kind;
  }

  const active = $derived(activeFilters(list, naming));
  // 面板里有没有东西可筛：标签、装配出来的任何一行，或者按判断筛选的那一行。一样都没有就不画筛选片；
  // 只有 refs 关系和判断字段、没有枚举的类型就只剩后一行，漏了它整个面板都打不开。
  const showPanel = $derived(
    list.tags.length > 0 || (facets !== null && facets.tags.length > 0) || rows.length > 0 || judgedFilters.length > 0,
  );

  interface FolderRow {
    path: string;
    depth: number;
  }

  function flatten(folders: Collection['folders'], depth = 0, out: FolderRow[] = []): FolderRow[] {
    for (const folder of folders) {
      out.push({ path: folder.path, depth });
      flatten(folder.children, depth + 1, out);
    }
    return out;
  }

  const folders = $derived(flatten(collection.folders));
</script>

<div class="filter-compact">
  <div class="filter-search">
    <input
      bind:this={searchInput}
      type="search"
      value={list.q}
      placeholder={messages.list.search}
      aria-label={messages.list.search}
      aria-keyshortcuts="/"
      oninput={onSearchInput}
    />
  </div>

  {#if active.length > 0}
    <div class="chips filter-active">
      {#each active as item (item.key)}
        <button
          type="button"
          class="chip on"
          title={item.text}
          aria-label={messages.common.remove(item.text)}
          onclick={() => onRemove(item.key)}
        >
          {item.text}<span class="chip-remove" aria-hidden="true">×</span>
        </button>
      {/each}
    </div>
  {/if}

  {#if hasFilters(list)}
    <button type="button" class="button ghost small" onclick={onClear}>{messages.list.clear}</button>
  {/if}

  <button
    type="button"
    class="button ghost small filter-toggle"
    aria-expanded={expanded}
    aria-controls={expanded ? 'filter-panel' : undefined}
    aria-label={expanded ? messages.list.hideFilters : messages.list.showFilters}
    onclick={() => (expanded = !expanded)}
  >
    {messages.list.filters}
    {#if active.length > 0}<span class="chip-count">{formatCount(active.length, i18n.lang)}</span>{/if}
  </button>
  {@render children?.()}
</div>

{#if expanded}
  <div class="filters" id="filter-panel">
    {#if showPanel && (facets?.tags.length ?? 0) > 0}
      {@const tagItems = tagChoices()}
      <div class="filter-row" role="group" aria-label={messages.list.tags}>
        <span class="filter-label">{messages.list.tags}</span>
        {#if usesPicker(tagItems, tagChipLimit)}
          <FilterPicker label={messages.list.tags} choices={tagItems} />
        {:else}
          <div class="chips">
            {#each tagItems as item (item.key)}
              <button type="button" class="chip" class:on={item.active} aria-pressed={item.active} onclick={item.pick}>
                {item.display}{#if item.count !== null}<span class="chip-count">{formatCount(item.count, i18n.lang)}</span>{/if}
              </button>
            {/each}
          </div>
        {/if}
      </div>
    {/if}

    {#each rows as row (row.field.name)}
      {@const field = row.field}
      {#if row.kind === 'values'}
        {@const choices = valueChoices(field)}
        <div class="filter-row" role="group" aria-label={field.label}>
          <span class="filter-label">{field.label}</span>
          {#if usesPicker(choices, filterLimitOf(field))}
            <FilterPicker label={field.label} {choices} />
          {:else}
            <div class="chips">
              {#each choices as item (item.key)}
                <button type="button" class="chip" class:on={item.active} aria-pressed={item.active} onclick={item.pick}>
                  {item.display}{#if item.count !== null}<span class="chip-count">{formatCount(item.count, i18n.lang)}</span>{/if}
                </button>
              {/each}
            </div>
          {/if}
        </div>
      {:else if row.kind === 'dates'}
        <div class="filter-row">
          <span class="filter-label">{field.label}</span>
          <!-- 声明成截止的日期字段先给四个快捷片。地址栏里写的是关键字，不写展开后的日期：链接放上几天打开还是同一个意思。 -->
          {#if isDeadline(field)}
            <div class="chips">
              {#each relativeKinds as kind (kind)}
                <button
                  type="button"
                  class="chip"
                  class:on={relativeOf(field.name) === kind}
                  aria-pressed={relativeOf(field.name) === kind}
                  onclick={() => onToggleRelative({ kind, field: field.name })}
                >
                  {naming.relative[kind]}
                </button>
              {/each}
            </div>
          {/if}
          <div class="date-range">
            <label>
              <span class="visually-hidden">{messages.list.from}</span>
              <input
                type="date"
                value={conditionOf(field.name).from}
                aria-label={messages.list.from + ' ' + field.label}
                onchange={(event) => onCondition(field.name, { from: event.currentTarget.value })}
              />
            </label>
            <span aria-hidden="true">–</span>
            <label>
              <span class="visually-hidden">{messages.list.to}</span>
              <input
                type="date"
                value={conditionOf(field.name).to}
                aria-label={messages.list.to + ' ' + field.label}
                onchange={(event) => onCondition(field.name, { to: event.currentTarget.value })}
              />
            </label>
          </div>
        </div>
      {:else if row.kind === 'pick'}
        {@const choices = pickChoices(field)}
        <div class="filter-row" role="group" aria-label={field.label}>
          <span class="filter-label">{field.label}</span>
          <FilterPicker label={field.label} {choices} />
        </div>
      {:else}
        <!-- 聚合里没有值的字符串字段：值片出不来，给一个自由输入，回车把值加进条件。值不必先存在于库里。 -->
        <div class="filter-row" role="group" aria-label={field.label}>
          <span class="filter-label">{field.label}</span>
          <div class="ref-picker">
            <input
              type="text"
              value={rowText[field.name] ?? ''}
              placeholder={messages.list.addFilterValue(field.label)}
              aria-label={messages.list.addFilterValue(field.label)}
              oninput={(event) => (rowText = { ...rowText, [field.name]: event.currentTarget.value })}
              onkeydown={(event) => {
                if (event.key !== 'Enter') return;
                const value = event.currentTarget.value.trim();
                if (value === '') return;
                onToggleValue(field.name, value);
                rowText = { ...rowText, [field.name]: '' };
              }}
            />
            {#each conditionOf(field.name).values as value (value)}
              <button
                type="button"
                class="chip on"
                aria-pressed="true"
                onclick={() => onToggleValue(field.name, value)}
              >
                {valueLabel(field.name, value)}<span class="chip-remove" aria-hidden="true">×</span>
              </button>
            {/each}
          </div>
        </div>
      {/if}
    {/each}

    <!-- 按判断筛选：每一条是 lib/semantics 在本轮结论上算出来的一个编号集，和别的筛选片同时满足。 -->
    {#if judgedFilters.length > 0}
      <div class="filter-row" role="group" aria-label={messages.list.judged}>
        <span class="filter-label">{messages.list.judged}</span>
        <div class="chips">
          {#each judgedFilters as option (option.kind + ':' + option.target)}
            <button
              type="button"
              class="chip"
              class:on={hasSemantic(option)}
              aria-pressed={hasSemantic(option)}
              onclick={() => onToggleSemantic(option)}
            >
              {naming.semantic[option.kind](option.target)}
            </button>
          {/each}
        </div>
      </div>
    {/if}

    {#if folders.length > 0 && !hideFolder}
      <div class="filter-row">
        <span class="filter-label">{messages.list.folder}</span>
        <select
          value={list.folder ?? ''}
          aria-label={messages.list.folder}
          onchange={(event) => onFolder(event.currentTarget.value === '' ? undefined : event.currentTarget.value)}
        >
          <option value="">{messages.list.allFolders}</option>
          {#each folders as folder (folder.path)}
            <option value={folder.path}>{'　'.repeat(folder.depth)}{folder.path}</option>
          {/each}
        </select>
      </div>
    {/if}
  </div>
{/if}

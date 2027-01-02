<script lang="ts">
  import type { Snippet } from 'svelte';
  import type { Collection, Facets, FieldDef, FieldFacet, TypeDef } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatCount } from '../lib/format/format';
  import type { TitleResolver } from '../lib/format/fieldValue';
  import { otherCount } from '../lib/board/board';
  import { judgedFiltersOf } from '../lib/semantics/filters';
  import { judgmentFieldOf } from '../lib/semantics/declare';
  import { refOptions } from '../lib/refs/options.svelte';
  import { optionsOf, relationParts } from '../lib/refs/targets';
  import { fieldAgreement } from '../lib/list/scope';
  import { filterLimitOf, tagChipLimit, usesPicker, type FilterChoice } from '../lib/list/filterChoices';
  import { filterRows, type FilterRowKind } from '../lib/list/filterFields';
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
  import FilterPicker from './FilterPicker.svelte';

  let {
    scope,
    types = [],
    facets,
    collection,
    libraryCollections = [],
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
    onCollection,
    onClear,
    children,
  }: {
    // 范围里还有文档可能命中的类型：筛选行按它们推。一个集合时就是它那一个类型。
    scope: TypeDef[];
    // 库里全部的类型：按结论的条件写的是别的关系“<类型>.<字段>”，片上的文字要用它们的显示名。
    types?: TypeDef[];
    facets: Facets | null;
    // 有集合时才有文件夹那一行；没有就是全库的范围。
    collection?: Collection;
    // 全库的范围上按集合收窄用的：库里的集合，点了进那个集合。
    libraryCollections?: Pick<Collection, 'name' | 'type'>[];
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
    // “按结论筛选”分组里的片：点一下把这条语义条件加进地址栏，再点一下去掉。
    onToggleSemantic: (condition: SemanticCondition) => void;
    // 截止日期行上的快捷片：点一下把这个关键字加进地址栏，再点一下去掉；同一个字段换一个关键字是替换。
    onToggleRelative: (condition: RelativeCondition) => void;
    // 全库的范围上点了哪个集合：换成那个集合的范围，条件照带。
    onCollection?: (name: string) => void;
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
  const rows = $derived(filterRows(scope, facets, hiddenField));
  // 全库的范围上从“按字段筛选”里点出来的字段：先只在这一屏上给它一行，选了值才进地址栏。
  let picked = $state<string[]>([]);
  const pickedRows = $derived(
    picked
      .filter((name) => !rows.some((row) => row.field.name === name))
      .flatMap((name) => {
        const field = fieldOf(name);
        return field === undefined ? [] : [{ kind: kindFor(field), field }];
      }),
  );
  // “按字段筛选”里能点的字段：范围里的字段去掉已经有一行的、标题（它有搜索框）、判断句和引用列表（做不成筛选片），
  // 同名不同种的也不列。
  const fieldChoices = $derived.by(() => {
    const choices: FilterChoice[] = [];
    const seen = new Set<string>();
    for (const type of scope) {
      for (const field of type.fields) {
        if (seen.has(field.name)) continue;
        seen.add(field.name);
        if (field.name === 'title' || field.type === 'refs') continue;
        if (judgmentFieldOf(type)?.name === field.name) continue;
        if (rows.some((row) => row.field.name === field.name) || picked.includes(field.name)) continue;
        if (fieldAgreement(field.name, scope) === 'conflict') continue;
        choices.push({ key: `field:${field.name}`, display: field.label, value: field.name, count: null, active: false, pick: () => pickField(field.name) });
      }
    }
    return choices;
  });
  let rowText = $state<Record<string, string>>({});

  function pickField(name: string): void {
    if (!picked.includes(name)) picked = [...picked, name];
  }

  // 一个字段在没有聚合可依赖时是什么行：按类型定，值片那行靠条件里选了的值撑着。
  function kindFor(field: FieldDef): FilterRowKind {
    if (field.type === 'enum') return 'values';
    if (field.type === 'date') return 'dates';
    if (field.type === 'ref') return facets?.fields.some((item) => item.field === field.name && item.values.length > 0) ? 'values' : 'pick';
    return 'text';
  }

  // 第一个声明这个字段的类型里的定义。
  function fieldOf(name: string): FieldDef | undefined {
    return scope.find((type) => type.fields.some((field) => field.name === name))?.fields.find((field) => field.name === name);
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
    // 枚举的取值表先列出来：一个集合时聚合里本来就有它们；范围跨了几个类型、引擎没有给这一维时，片上还有值可点，只是没有计数。
    const facetItems = facetValues(field.name);
    const counted = facetItems.length > 0;
    const offered = !counted && field.type === 'enum' ? (field.values ?? []).map((value) => ({ value, count: 0 })) : facetItems;
    for (const item of offered) {
      if (item.value === '') continue;
      listed.add(item.value);
      choices.push({
        key: `value:${item.value}`,
        display: valueLabel(field.name, item.value),
        value: item.value,
        count: counted ? item.count : null,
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
    const options = optionsOf(field, scope.find((type) => type.fields.some((item) => item.name === field.name))?.name ?? '', refOptions);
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
    expansion: (relation, direction, target) =>
      direction === 'forward'
        ? messages.list.expansionForward(relationName(relation), target)
        : messages.list.expansionReverse(relationName(relation), target),
  });

  // 关系在片上的名字：类型和字段的显示名；文件夹里的层级和正文链接用追溯里的叫法。
  function relationName(relation: string): string {
    const parts = relationParts(relation);
    if (parts === undefined) return messages.doc.trace.bodyLinks;
    if (parts.field === '@children') return messages.doc.trace.children;
    if (parts.field === '@links') return messages.doc.trace.bodyLinks;
    return `${labels(relation).holder} · ${labels(relation).field}`;
  }

  // 关系“<类型>.<字段>”里两头的显示名；类型或字段读不到时退回名字。
  function labels(relation: string): { holder: string; field: string } {
    const parts = relationParts(relation);
    const holderName = parts?.holder ?? relation;
    const fieldName = parts?.field ?? '';
    const holder = types.find((item) => item.name === holderName);
    const field = holder?.fields.find((item) => item.name === fieldName);
    return { holder: holder?.label ?? holderName, field: field?.label ?? fieldName };
  }

  // 结论条件在筛选条上的文字。关系里的类型和字段换成显示名；落在集合自己这一侧的只写字段，判断不满足不写类型。
  function judgedNaming(): FilterNaming['semantic'] {
    return {
      unreferenced: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.unreferencedBy(holder, field);
      },
      unsourced: (relation) => messages.list.unsourcedBy(labels(relation).field),
      unreached: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.unreachedBy(holder, field);
      },
      unmet: () => messages.list.unmet,
      blocked: (relation) => messages.list.blockedBy(labels(relation).field),
      pending: (relation) => {
        const { holder, field } = labels(relation);
        return messages.list.pendingBy(holder, field);
      },
      cycle: (relation) => messages.list.cycleBy(labels(relation).field),
      overlap: (relation) => messages.list.overlapBy(labels(relation).field),
    };
  }

  // “按结论筛选”一行：一个集合只列落在它的类型上的条件；全库把每个类型的都列出来，由类型声明推。
  const judgedFilters = $derived(judgedFiltersOf(types.length > 0 ? types : scope, collection?.type ?? null));

  function hasSemantic(option: SemanticCondition): boolean {
    return list.semantic.some((item) => item.kind === option.kind && item.target === option.target);
  }

  // 这个字段上选着的相对日期关键字；没选是 undefined。
  function relativeOf(field: string): RelativeKind | undefined {
    return list.relative.find((item) => item.field === field)?.kind;
  }

  const active = $derived(activeFilters(list, naming));

  // 全库的范围上按集合收窄的片：库里的每个集合一枚，类型标签打头。
  const collectionChoices = $derived(
    libraryCollections.map((entry) => {
      const label = types.find((item) => item.name === entry.type)?.label;
      return {
        key: 'collection:' + entry.name,
        display: label === undefined ? entry.name : `${label} · ${entry.name}`,
        value: entry.name,
        count: null,
        active: false,
        pick: () => onCollection?.(entry.name),
      };
    }),
  );

  // 面板里有没有东西可筛：标签、装配出来的任何一行、按结论筛选的那一行，或者全库范围上的集合行和字段选择器。
  // 一样都没有就不画筛选片；只有 refs 关系和判断字段、没有枚举的类型就只剩后一行，漏了它整个面板都打不开。
  const showPanel = $derived(
    list.tags.length > 0 ||
      (facets !== null && facets.tags.length > 0) ||
      rows.length > 0 ||
      judgedFilters.length > 0 ||
      collectionChoices.length > 0 ||
      fieldChoices.length > 0,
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

  const folders = $derived(flatten(collection?.folders ?? []));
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
    <!-- 全库的范围：按集合收窄。点一枚就换成那个集合的范围，条件照带。 -->
    {#if onCollection !== undefined && collectionChoices.length > 1}
      {@const items = collectionChoices}
      <div class="filter-row" role="group" aria-label={messages.list.collections}>
        <span class="filter-label">{messages.list.collections}</span>
        {#if usesPicker(items, tagChipLimit)}
          <FilterPicker label={messages.list.collections} choices={items} />
        {:else}
          <div class="chips">
            {#each items as item (item.key)}
              <button type="button" class="chip" onclick={item.pick}>{item.display}</button>
            {/each}
          </div>
        {/if}
      </div>
    {/if}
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

    <!-- 范围跨几个类型时共同的字段维度很少：从这里按字段加一行条件，范围随之收窄，更多的行长出来。 -->
    {#if fieldChoices.length > 0}
      <div class="filter-row">
        <span class="filter-label">{messages.list.pickField}</span>
        <FilterPicker label={messages.list.pickField} choices={fieldChoices} />
      </div>
    {/if}

    {#each [...rows, ...pickedRows] as row (row.field.name)}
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

    <!-- 按结论筛选：每一条是 lib/semantics 在本轮结论上算出来的一个编号集，和别的筛选片同时满足。 -->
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

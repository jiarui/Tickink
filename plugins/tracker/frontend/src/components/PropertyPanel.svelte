<script lang="ts">
  import type { Collection, Facets, FieldDef, FieldValue, TypeDef } from '../lib/api/types';
  import { createDoc, fetchDocs } from '../lib/api/queries';
  import { i18n } from '../lib/i18n/index.svelte';
  import { collectionsOfType } from '../lib/refs/titles';
  import { optionsOf } from '../lib/refs/targets';
  import { dropdownLimit, refOptions } from '../lib/refs/options.svelte';
  import { quickCreateTarget, type QuickTarget } from '../lib/refs/quickCreate';
  import FieldControl from './FieldControl.svelte';
  import CreateDialog from './CreateDialog.svelte';
  import TokenInput from './TokenInput.svelte';

  interface Suggestion {
    value: string;
    label: string;
  }

  let {
    type,
    values,
    tags,
    collection,
    folder,
    collections = [],
    types = [],
    facets = null,
    focusField = null,
    disabled,
    hideField = null,
    onField,
    onFieldInput,
    onTags,
    onRefCreated,
    onFocused,
  }: {
    type: TypeDef;
    values: Record<string, FieldValue>;
    tags: string[];
    collection: string;
    // 文档所在的子文件夹。引用字段就地新建、目标又是文档自己的类型时，新文档建在同一个文件夹里。
    folder: string;
    // 库里的集合。写了 of 的引用字段去它指向的类型的集合里找候选值。
    collections?: Collection[];
    // 库里的全部类型。引用字段就地新建时，按 of 找到目标类型的标签和字段。
    types?: TypeDef[];
    // 这个集合的聚合。字符串列表字段的候选值取自这里：各篇里已经出现过的取值。
    facets?: Facets | null;
    // 打开后把焦点放到这个字段上并全选。刚新建的文档用它把占位的标题交到用户手里。
    focusField?: string | null;
    disabled: boolean;
    // 标题字段在弹窗头部已经就地编辑了，这里不再列一次。
    hideField?: string | null;
    onField: (name: string, value: FieldValue) => void;
    // 键入的文字每变一次调一次，由文档弹窗防抖保存；onField 是改完就保存的那一条。
    onFieldInput?: (name: string, value: FieldValue) => void;
    onTags: (tags: string[]) => void;
    // 就地新建了一篇被引用的文档：后面的列表和候选值要马上重取。
    onRefCreated?: () => void;
    onFocused?: () => void;
  } = $props();

  const messages = $derived(i18n.messages);
  let panel = $state<HTMLElement | null>(null);

  // 只做一次：做完就告诉调用方，之后别的原因让面板重画时不会再把焦点抢回来。
  $effect(() => {
    const name = focusField;
    if (name === null || name === undefined) return;
    if (disabled) {
      onFocused?.();
      return;
    }
    const input = panel?.querySelector<HTMLInputElement>(`#field-${name}`);
    if (input === null || input === undefined) return;
    input.focus();
    input.select();
    onFocused?.();
  });

  // 字符串列表字段的候选值。datalist 里值和说明文字会并排显示，说明留空，免得同一个人出现两遍。
  function stringSuggestions(field: FieldDef): Suggestion[] {
    const found = facets?.fields.find((item) => item.field === field.name);
    return (found?.values ?? []).map((item) => ({ value: item.value, label: '' }));
  }

  // 补全是按字段的：每个引用字段指向的类型不一样，不能全面板共用一份。
  let suggesting = $state<{ field: string; items: Suggestion[] }>({ field: '', items: [] });
  let timer: ReturnType<typeof setTimeout> | null = null;
  let round = 0;

  function suggest(field: FieldDef, text: string): void {
    if (timer !== null) clearTimeout(timer);
    const query = text.trim();
    const mine = ++round;
    if (query === '') {
      suggesting = { field: '', items: [] };
      return;
    }
    timer = setTimeout(() => {
      timer = null;
      // 没写 of 的字段只在文档自己所在的集合里找。一个类型通常只有一个集合，最多问三个。
      // 指向好几个类型的，各类型的集合都问，加起来还是最多三个。
      const names =
        field.of === undefined
          ? [collection]
          : field.of.flatMap((target) => collectionsOfType(collections, target)).slice(0, 3);
      void Promise.all(
        names.map((name) =>
          fetchDocs({ collection: name, q: query, tags: [], conditions: [], semantic: [], relative: [], sort: [], page: 1 }, i18n.lang, false).catch(
            () => null,
          ),
        ),
      ).then((pages) => {
        // 之后又输入过的话这一份已经过时。
        if (mine !== round) return;
        const items: Suggestion[] = [];
        for (const page of pages) {
          for (const doc of page?.items ?? []) {
            if (items.length >= 8) break;
            if (!items.some((item) => item.value === doc.id)) items.push({ value: doc.id, label: doc.title || doc.id });
          }
        }
        suggesting = { field: field.name, items };
      });
    }, 120);
  }

  // 候选值不超过 dropdownLimit 篇时，单个引用字段用下拉框选，不用手敲编号；更多就是输入框加补全。
  // 标题重复时带上编号，不然在下拉框里分不清。
  function optionsFor(field: FieldDef): Suggestion[] | undefined {
    if (field.type !== 'ref' || field.of === undefined) return undefined;
    // 指向好几个类型时候选值是各类型的并集。
    const all = optionsOf(field, type.name, refOptions);
    if (all.length > dropdownLimit) return undefined;
    const seen = new Set<string>();
    const repeated = new Set<string>();
    for (const option of all) {
      if (seen.has(option.label)) repeated.add(option.label);
      seen.add(option.label);
    }
    return all.map((option) => ({
      value: option.value,
      label: repeated.has(option.label) ? `${option.label} (${option.value})` : option.label,
    }));
  }

  $effect(() => () => {
    if (timer !== null) clearTimeout(timer);
  });

  // 引用字段的“新建…”：记着是哪个字段、要建到哪个类型去。
  let quick = $state<{ field: FieldDef; target: QuickTarget } | null>(null);

  // 下拉框的底部一项是它；候选值太多、画成了输入框加补全时，它是输入框旁边的一个按钮。两种控件都有。
  function quickTargetFor(field: FieldDef): QuickTarget | null {
    if (disabled || field.of === undefined) return null;
    return quickCreateTarget(field, { collection, folder, type }, types, collections, i18n.lang);
  }

  // 新建的表单交回来的就是它问的那些字段（lib/refs/quickCreate.ts 的 QuickTarget.fields）。
  async function createQuick(values: Record<string, FieldValue>): Promise<void> {
    if (quick === null) throw new Error('no referenced document is being created');
    const { field, target } = quick;
    // 表单没问、但还缺值的必填字段带上占位值；引擎不接受缺必填字段的文档。
    const created = await createDoc(target.collection, target.folder, { ...target.placeholders, ...values }, i18n.lang);
    // 新文档要进候选值；字段当场设成新编号并保存；后面的列表也重取一遍。
    refOptions.invalidate(target.type.name);
    quick = null;
    onField(field.name, created.id);
    onRefCreated?.();
  }
</script>

<aside class="properties" bind:this={panel}>
  <h2 class="properties-title">{messages.doc.properties}</h2>

  {#each type.fields as field (field.name)}
    {#if field.name === hideField}
      <!-- 头部已经就地编辑这一项。 -->
    {:else}
    {@const options = optionsFor(field)}
    {@const target = quickTargetFor(field)}
    <div class="property">
      {#if field.managed !== undefined}
        <span class="property-label">
          {field.label}
          {#if field.required}<span class="required" aria-hidden="true">*</span>{/if}
        </span>
      {:else}
        <label class="property-label" for={`field-${field.name}`}>
          {field.label}
          {#if field.required}<span class="required" aria-hidden="true">*</span>{/if}
        </label>
      {/if}
      <FieldControl
        {field}
        value={values[field.name] ?? null}
        {disabled}
        {options}
        {types}
        holder={type}
        createLabel={target === null ? undefined : messages.create.refOption(target.type.label)}
        onCreate={target === null ? undefined : () => (quick = { field, target })}
        suggestions={field.type === 'strings' ? stringSuggestions(field) : suggesting.field === field.name ? suggesting.items : []}
        onChange={(value) => onField(field.name, value)}
        onInput={onFieldInput === undefined ? undefined : (value) => onFieldInput(field.name, value)}
        onSuggest={(text) => suggest(field, text)}
      />
    </div>
    {/if}
  {/each}

  <div class="property">
    <label class="property-label" for="field-tags">{messages.list.tags}</label>
    <TokenInput
      name="tags"
      value={tags}
      {disabled}
      onChange={(next) => onTags(next)}
    />
  </div>
</aside>

{#if quick !== null}
  <CreateDialog
    fields={quick.target.fields}
    initial={quick.target.placeholders}
    title={messages.create.title(quick.target.type.label)}
    onClose={() => (quick = null)}
    onCreate={createQuick}
  />
{/if}

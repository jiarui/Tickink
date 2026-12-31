<script lang="ts">
  import type { FieldValue, JudgmentShape, Quantifier, TypeDef } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import {
    formatJudgment,
    judgmentOptionsOf,
    parseJudgment,
    quantifiers,
    readDeclarations,
    settle,
    shapesOf,
    targetsOf,
    type JudgmentSpec,
  } from '../lib/semantics/index';

  // 判断字段的控件：一句话的级联下拉。查谁、量词、范围、只看和空集一行，形状、字段或关系、取值一行。
  // 候选由类型声明在本地推（只列启用了 trace/v1 的类型），改一项就拼回一句话，交给 onChange 立即保存。
  // holder 是写这个字段的类型：范围能按哪个字段限定，只能从它的字段里挑。
  let {
    value,
    disabled,
    inputId,
    holder,
    types,
    onChange,
  }: {
    value: FieldValue;
    disabled: boolean;
    // 查谁那个下拉的 id，属性的标签靠它对上。
    inputId: string;
    holder?: TypeDef;
    // 库里的全部类型：候选按它们推。
    types: TypeDef[];
    onChange: (value: FieldValue) => void;
  } = $props();

  const text = $derived(i18n.messages.doc.trace.condition);
  // 候选跟着类型走：换了语言、点了“重新读取”，类型重取回来，候选跟着重算。
  const all = $derived(judgmentOptionsOf(readDeclarations(types), holder?.name));
  // 能查的类型：至少配得出一种形状的。
  const queryable = $derived(all.filter((option) => shapesOf(option).length > 0));
  const blank: JudgmentSpec = {
    quantifier: 'all',
    type: '',
    scope: '',
    filter: '',
    filterValues: [],
    ifAny: false,
    shape: 'field',
    target: '',
    values: [],
    where: '',
    whereValues: [],
  };
  // 存着的值。切不开（形状不对，那一篇的文档问题里已经报了）或者没设时停在“不设”上，不替用户改。
  const spec = $derived(typeof value === 'string' ? parseJudgment(value) : null);
  const current = $derived(spec ?? blank);
  // 存着的类型在候选里找得到时才有下游的候选；找不到（类型后来删了，或者候选还没到）时下游只原样列出存着的名字。
  const chosen = $derived(spec === null ? undefined : all.find((option) => option.value === spec.type));
  const scopeOptions = $derived(chosen?.scopes ?? []);
  // 只看：候选就是这个类型的枚举字段，和字段形状用的是同一批。
  const filterOptions = $derived(chosen?.enums ?? []);
  const filterField = $derived(filterOptions.find((item) => item.value === current.filter));
  const shapeOptions = $derived(chosen === undefined ? [] : shapesOf(chosen));
  const targetOptions = $derived(chosen === undefined ? [] : targetsOf(chosen, current.shape));
  const field = $derived(
    current.shape === 'field' ? chosen?.enums.find((item) => item.value === current.target) : undefined,
  );
  const link = $derived(
    chosen === undefined || current.shape === 'field'
      ? undefined
      : (current.shape === 'link' ? chosen.links : chosen.incoming).find((item) => item.value === current.target),
  );
  const whereOptions = $derived(link?.wheres ?? []);
  const whereField = $derived(whereOptions.find((item) => item.value === current.where));
  // 取值的复选框：字段形状勾的是自己的取值，其余形状勾的是附加条件的取值，只看勾的是筛选的取值。

  function change(patch: Partial<JudgmentSpec>): void {
    // 换了类型时下游按新类型的候选重配；新类型在候选里找不到（还没到，或者库里没有）时只把改动合进去。
    const option = patch.type === undefined ? chosen : all.find((item) => item.value === patch.type);
    onChange(formatJudgment(settle(current, patch, option)));
  }

  // 选“不设”就清掉；选了类型，这句话的其余部分跟着定下来。
  function pickType(next: string): void {
    if (next === '') onChange(null);
    else change({ type: next });
  }

  // 取值是多选：至少留一个，取消最后一个不算。list 是勾的哪一组取值。
  function toggleValue(list: 'values' | 'whereValues' | 'filterValues', item: string, on: boolean): void {
    const rest = current[list].filter((kept) => kept !== item);
    const next = on ? [...rest, item] : rest;
    if (next.length !== 0) change({ [list]: next });
  }

  const anchorLabel = (name: string): string => holder?.fields.find((item) => item.name === name)?.label ?? name;
</script>

<span class="condition-inputs">
  <select
    id={inputId}
    {disabled}
    value={spec === null ? '' : current.type}
    title={text.hint}
    onchange={(event) => pickType(event.currentTarget.value)}
  >
    <!-- “不设”一直在：有判断的时候选它就清掉，不用到文件里删键。 -->
    <option value="">{text.none}</option>
    {#if spec !== null && chosen === undefined}<option value={current.type}>{current.type}</option>{/if}
    {#each queryable as option (option.value)}
      <option value={option.value}>{option.label}</option>
    {/each}
  </select>
  {#if spec !== null}
    <select
      {disabled}
      value={current.quantifier}
      aria-label={text.quantifier}
      title={text.hint}
      onchange={(event) => change({ quantifier: event.currentTarget.value as Quantifier })}
    >
      {#each quantifiers as item (item)}<option value={item}>{text.quantifiers[item]}</option>{/each}
    </select>
    <!-- 范围：全库，或者按这一篇的某个字段限定。这个类型一个锚点都配不上、存的又是全库时不出这一栏。 -->
    {#if scopeOptions.length > 0 || current.scope !== ''}
      <select
        {disabled}
        value={current.scope}
        aria-label={text.scope}
        title={text.scopeHint}
        onchange={(event) => change({ scope: event.currentTarget.value })}
      >
        <option value="">{text.scopeAll}</option>
        {#if current.scope !== '' && !scopeOptions.some((option) => option.value === current.scope)}
          <option value={current.scope}>{anchorLabel(current.scope)}</option>
        {/if}
        {#each scopeOptions as option (option.value)}<option value={option.value}>{option.label}</option>{/each}
      </select>
    {/if}
    <!-- 只看：这个类型一个枚举字段都没有、存的又是不限时不出这一栏。 -->
    {#if filterOptions.length > 0 || current.filter !== ''}
      <select
        {disabled}
        value={current.filter}
        aria-label={text.filter}
        title={text.filterHint}
        onchange={(event) => change({ filter: event.currentTarget.value })}
      >
        <option value="">{text.filterAll}</option>
        {#if current.filter !== '' && filterField === undefined}<option value={current.filter}>{current.filter}</option>{/if}
        {#each filterOptions as option (option.value)}<option value={option.value}>{option.label}</option>{/each}
      </select>
      {#if current.filter !== ''}
        <span class="values" role="group" aria-label={text.filterValues}>
          {#each filterField?.values ?? [] as option (option.value)}
            <label>
              <input
                type="checkbox"
                {disabled}
                checked={current.filterValues.includes(option.value)}
                onchange={(event) => toggleValue('filterValues', option.value, event.currentTarget.checked)}
              />
              {option.label}
            </label>
          {/each}
        </span>
      {/if}
    {/if}
    <label class="when-empty" title={text.ifAnyHint}>
      <input
        type="checkbox"
        {disabled}
        checked={current.ifAny}
        onchange={(event) => change({ ifAny: event.currentTarget.checked })}
      />
      {text.ifAny}
    </label>

    <select
      {disabled}
      value={current.shape}
      aria-label={text.shape}
      onchange={(event) => change({ shape: event.currentTarget.value as JudgmentShape })}
    >
      {#if !shapeOptions.includes(current.shape)}<option value={current.shape}>{text.shapes[current.shape]}</option>{/if}
      {#each shapeOptions as item (item)}<option value={item}>{text.shapes[item]}</option>{/each}
    </select>
    <select
      {disabled}
      value={current.target}
      aria-label={text.target}
      onchange={(event) => change({ target: event.currentTarget.value })}
    >
      {#if !targetOptions.some((option) => option.value === current.target)}
        <option value={current.target}>{current.target}</option>
      {/if}
      {#each targetOptions as option (option.value)}<option value={option.value}>{option.label}</option>{/each}
    </select>
    {#if current.shape === 'field'}
      <span class="values" role="group" aria-label={text.values}>
        {#each field?.values ?? [] as option (option.value)}
          <label>
            <input
              type="checkbox"
              {disabled}
              checked={current.values.includes(option.value)}
              onchange={(event) => toggleValue('values', option.value, event.currentTarget.checked)}
            />
            {option.label}
          </label>
        {/each}
      </span>
    {:else if whereOptions.length > 0}
      <select
        {disabled}
        value={current.where}
        aria-label={text.where}
        onchange={(event) => change({ where: event.currentTarget.value })}
      >
        <option value="">{text.whereNone}</option>
        {#if current.where !== '' && !whereOptions.some((option) => option.value === current.where)}
          <option value={current.where}>{current.where}</option>
        {/if}
        {#each whereOptions as option (option.value)}<option value={option.value}>{option.label}</option>{/each}
      </select>
      {#if current.where !== ''}
        <span class="values" role="group" aria-label={text.where}>
          {#each whereField?.values ?? [] as option (option.value)}
            <label>
              <input
                type="checkbox"
                {disabled}
                checked={current.whereValues.includes(option.value)}
                onchange={(event) => toggleValue('whereValues', option.value, event.currentTarget.checked)}
              />
              {option.label}
            </label>
          {/each}
        </span>
      {/if}
    {/if}
  {/if}
</span>

<style>
  /* 取值和空集这两样不是下拉：排在一行里，放不下时折到下一行，不把面板撑宽。 */
  .values,
  .when-empty {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 2px 10px;
    flex: 2 1 10rem;
    min-width: 0;
  }

  .values label {
    display: inline-flex;
    align-items: center;
    gap: 4px;
    white-space: nowrap;
  }

  /* 属性面板把 input 一律拉成整行宽，复选框要挡住这一条。 */
  .values input,
  .when-empty input {
    flex: none;
    width: auto;
    margin: 0;
  }

  .when-empty {
    flex: 1 1 7rem;
    white-space: nowrap;
  }
</style>

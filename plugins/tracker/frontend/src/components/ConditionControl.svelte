<script lang="ts">
  import type { FieldValue, JudgmentKind, TypeDef } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatJudgment, optionsFor, parseJudgment, judgmentKinds } from '../lib/trace/condition';
  import { ensureJudgmentOptions, judgmentOptionList } from '../lib/trace/options.svelte';

  // judgment 字段的控件：种类、对象、范围三个下拉并排。候选只认引擎下发的一份，选完就定，交给 onChange 立即保存。
  // holder 是写这个字段的类型：范围能按哪个字段限定，只能从它的字段里挑。
  let {
    value,
    disabled,
    inputId,
    holder,
    onChange,
  }: {
    value: FieldValue;
    disabled: boolean;
    // 种类那个下拉的 id，属性的标签靠它对上；对象和范围那两个的是它加后缀。
    inputId: string;
    holder?: TypeDef;
    onChange: (value: FieldValue) => void;
  } = $props();

  $effect(() => {
    void ensureJudgmentOptions(holder?.name);
  });

  const messages = $derived(i18n.messages);
  // 按这一篇所在的类型取的候选：对象和它能配的锚点都在里面。
  const allOptions = $derived(judgmentOptionList(holder?.name));
  // 存着的值。切不开（形状不对，那一篇的文档问题里已经报了）或者没设时三个下拉都停在第一项，不替用户改。
  const spec = $derived(typeof value === 'string' ? parseJudgment(value) : null);
  const kind = $derived(spec?.kind ?? '');
  const kindOptions = $derived(judgmentKinds.map((item) => ({ value: item, label: messages.doc.trace.condition.kind[item] })));
  const objectOptions = $derived(kind === '' ? [] : optionsFor(allOptions, kind));
  // 当前的对象不在候选里（手写错了，或者类型后来删了）：照引用字段下拉框的做法当成额外的一项列出来，不悄悄换掉。
  const knownObject = $derived(spec !== null && objectOptions.some((option) => option.value === spec.object));
  // 范围的候选是引擎给这个对象配的锚点。存着的锚点不在里面（类型后来改了）时同样原样列出来，不悄悄放宽成全库。
  const scopeOptions = $derived(objectOptions.find((option) => option.value === spec?.object)?.scopes ?? []);
  const knownScope = $derived(spec?.scope === undefined || scopeOptions.some((option) => option.value === spec.scope));

  const anchorLabel = (name: string): string => holder?.fields.find((item) => item.name === name)?.label ?? name;

  // 对象换了以后原来的范围还配不配得上：配不上就回到全库。下拉上看得见，不是悄悄放宽。
  function keptScope(picked: JudgmentKind, object: string): string {
    const scope = spec?.scope ?? '';
    const fits = allOptions.some(
      (option) => option.kind === picked && option.value === object && option.scopes?.some((item) => item.value === scope),
    );
    return fits ? scope : '';
  }

  function pickKind(select: HTMLSelectElement): void {
    const next = select.value;
    if (next === '') {
      onChange(null);
      return;
    }
    const picked = next as JudgmentKind;
    const options = optionsFor(allOptions, picked);
    // 换种类时对象能留就留（它也是新种类的候选时），否则取新种类的第一个。
    const object =
      spec !== null && options.some((option) => option.value === spec.object) ? spec.object : options[0]?.value;
    if (object === undefined) {
      // 新种类一个候选都没有：这一步不写入，值保持原样，下拉拨回去。
      select.value = kind;
      return;
    }
    onChange(formatJudgment(picked, object, keptScope(picked, object)));
  }

  function pickObject(object: string): void {
    const picked = spec?.kind ?? 'undone';
    onChange(formatJudgment(picked, object, keptScope(picked, object)));
  }
</script>

<span class="condition-inputs">
  <select
    id={inputId}
    {disabled}
    value={kind}
    title={messages.doc.trace.condition.hint}
    onchange={(event) => pickKind(event.currentTarget)}
  >
    <option value="">{messages.doc.trace.condition.none}</option>
    {#each kindOptions as option (option.value)}
      <option value={option.value}>{option.label}</option>
    {/each}
  </select>
  {#if spec !== null}
    <!-- 选了种类才有对象。 -->
    <select
      id={`${inputId}-object`}
      {disabled}
      value={spec.object}
      title={messages.doc.trace.condition.hint}
      aria-label={messages.doc.trace.condition.object}
      onchange={(event) => pickObject(event.currentTarget.value)}
    >
      {#if !knownObject}<option value={spec.object}>{spec.object}</option>{/if}
      {#each objectOptions as option (option.value)}
        <option value={option.value}>{option.label}</option>
      {/each}
    </select>
    <!-- 范围：全库，或者按这一篇的某个字段限定。这个对象一个锚点都配不上、存的又是全库时不出这一栏。 -->
    {#if scopeOptions.length > 0 || (spec.scope !== undefined && !knownScope)}
      <select
        id={`${inputId}-scope`}
        {disabled}
        value={spec.scope ?? ''}
        title={messages.doc.trace.condition.scopeHint}
        aria-label={messages.doc.trace.condition.scope}
        onchange={(event) => onChange(formatJudgment(spec?.kind ?? 'undone', spec?.object ?? '', event.currentTarget.value))}
      >
        <option value="">{messages.doc.trace.condition.scopeAll}</option>
        {#if spec.scope !== undefined && !knownScope}<option value={spec.scope}>{anchorLabel(spec.scope)}</option>{/if}
        {#each scopeOptions as option (option.value)}
          <option value={option.value}>{option.label}</option>
        {/each}
      </select>
    {/if}
  {/if}
</span>

<script lang="ts">
  import type { FieldValue, JudgmentKind } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { formatJudgment, optionsFor, parseJudgment, judgmentKinds } from '../lib/trace/condition';
  import { ensureJudgmentOptions, judgmentOptionList } from '../lib/trace/options.svelte';

  // judgment 字段的控件：种类和对象两个下拉并排。候选只认引擎下发的一份，选完就定，交给 onChange 立即保存。
  let {
    value,
    disabled,
    inputId,
    onChange,
  }: {
    value: FieldValue;
    disabled: boolean;
    // 种类那个下拉的 id，属性的标签靠它对上；对象那个下拉的是它加后缀。
    inputId: string;
    onChange: (value: FieldValue) => void;
  } = $props();

  $effect(() => {
    void ensureJudgmentOptions();
  });

  const messages = $derived(i18n.messages);
  const allOptions = $derived(judgmentOptionList());
  // 存着的值。切不开（形状不对，那一篇的文档问题里已经报了）或者没设时两个下拉都停在第一项，不替用户改。
  const spec = $derived(typeof value === 'string' ? parseJudgment(value) : null);
  const kind = $derived(spec?.kind ?? '');
  const kindOptions = $derived(judgmentKinds.map((item) => ({ value: item, label: messages.doc.trace.condition.kind[item] })));
  const objectOptions = $derived(kind === '' ? [] : optionsFor(allOptions, kind));
  // 当前的对象不在候选里（手写错了，或者类型后来删了）：照引用字段下拉框的做法当成额外的一项列出来，不悄悄换掉。
  const knownObject = $derived(spec !== null && objectOptions.some((option) => option.value === spec.object));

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
    onChange(formatJudgment(picked, object));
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
      onchange={(event) => onChange(formatJudgment(spec?.kind ?? 'undone', event.currentTarget.value))}
    >
      {#if !knownObject}<option value={spec.object}>{spec.object}</option>{/if}
      {#each objectOptions as option (option.value)}
        <option value={option.value}>{option.label}</option>
      {/each}
    </select>
  {/if}
</span>

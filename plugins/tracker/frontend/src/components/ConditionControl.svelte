<script lang="ts">
  import type { FieldValue, TypeDef } from '../lib/api/types';
  import { i18n } from '../lib/i18n/index.svelte';
  import { conditionObjects, formatCondition, judgmentKinds, parseCondition, type JudgmentKind } from '../lib/trace/condition';

  // condition 字段的控件：种类和对象两个下拉并排。选完就定，交给 onChange 立即保存，同枚举。
  // 不手敲整段文字：值的形状引擎看得严，两个下拉选不出错的形状。
  let {
    value,
    disabled,
    inputId,
    types,
    onChange,
  }: {
    value: FieldValue;
    disabled: boolean;
    // 种类那个下拉的 id，属性的标签靠它对上；对象那个下拉的是它加后缀。
    inputId: string;
    // 库里的全部类型：对象有哪些候选从这里推。
    types: TypeDef[];
    onChange: (value: FieldValue) => void;
  } = $props();

  const messages = $derived(i18n.messages);
  // 存着的值。切不开（形状不对，那一篇的文档问题里已经报了）或者没设时两个下拉都停在第一项，不替用户改。
  const target = $derived(typeof value === 'string' ? parseCondition(value) : null);
  const kind = $derived(target?.kind ?? '');
  const kindOptions = $derived(judgmentKinds.map((item) => ({ value: item, label: messages.doc.trace.condition.kind[item] })));
  const objectOptions = $derived(kind === '' ? [] : conditionObjects(kind, types));
  // 当前的对象不在候选里（手写错了，或者类型后来删了）：照引用字段下拉框的做法当成额外的一项列出来，不悄悄换掉。
  const knownObject = $derived(target !== null && objectOptions.some((option) => option.value === target.object));

  function pickKind(select: HTMLSelectElement): void {
    const next = select.value;
    if (next === '') {
      onChange(null);
      return;
    }
    const picked = next as JudgmentKind;
    const options = conditionObjects(picked, types);
    // 换种类时对象能留就留（它也是新种类的候选时），否则取新种类的第一个。
    const object =
      target !== null && options.some((option) => option.value === target.object) ? target.object : options[0]?.value;
    if (object === undefined) {
      // 新种类一个候选都没有：这一步不写入，值保持原样，下拉拨回去。
      select.value = kind;
      return;
    }
    onChange(formatCondition(picked, object));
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
  {#if target !== null}
    <!-- 选了种类才有对象。 -->
    <select
      id={`${inputId}-object`}
      {disabled}
      value={target.object}
      title={messages.doc.trace.condition.hint}
      aria-label={messages.doc.trace.condition.object}
      onchange={(event) => onChange(formatCondition(target?.kind ?? 'undone', event.currentTarget.value))}
    >
      {#if !knownObject}<option value={target.object}>{target.object}</option>{/if}
      {#each objectOptions as option (option.value)}
        <option value={option.value}>{option.label}</option>
      {/each}
    </select>
  {/if}
</span>

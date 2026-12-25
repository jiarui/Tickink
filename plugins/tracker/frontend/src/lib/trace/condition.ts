// judgment 字段的文字：怎么切、怎么拼、怎么显示。值是一句话：
//   all <类型> [of <锚点>] [if] <P>
// any <类型> [of <锚点>] [if] <P>
// P 是三种形状之一：<字段> in <取值>、has <字段> [where <字段> in <取值>]、has <类型>.<字段> [where <字段> in <取值>]。
// 这里只认文字的形状，不推断类型、字段、取值在库里对不对：对不上的由引擎报成文档的警告，求值判不了。
// 候选由引擎下发，控件照着画；级联的规则（改了上游一项，下游跟着回到还配得上的第一项）也写在这里，纯逻辑。
import type { FieldDef, JudgmentFieldOption, JudgmentOption, JudgmentShape, JudgmentTypeOption, Quantifier, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';

type Trace = Messages['doc']['trace'];

// 小写标识符：小写字母开头，其余是小写字母、数字、下划线。
const identifier = /^[a-z][a-z0-9_]*$/;
// 对面的“类型.字段”：恰好一个点，两边都是标识符。
const relation = /^[a-z][a-z0-9_]*\.[a-z][a-z0-9_]*$/;

export const quantifiers: readonly Quantifier[] = ['all', 'any'];
// 三种形状的固定顺序：下拉按它排，配不上时退回的“第一种”也按它。
export const shapes: readonly JudgmentShape[] = ['field', 'link', 'incoming'];

// 一句话切开后的样子。scope、where 没写时是空串；values、whereValues 写了就至少一项。
export interface JudgmentSpec {
  quantifier: Quantifier;
  type: string;
  scope: string;
  ifAny: boolean;
  shape: JudgmentShape;
  // field 是枚举字段名；link 是自己的引用字段名；incoming 是对面的“类型.字段”。
  target: string;
  values: string[];
  where: string;
  whereValues: string[];
}

function isQuantifier(text: string): text is Quantifier {
  return (quantifiers as readonly string[]).includes(text);
}

// 按单个空格切词。两头的空格、连续的空格、制表符都会切出空的一段，直接不算。
function wordsOf(text: string): string[] | null {
  const words = text.split(' ');
  return words.some((word) => word === '') ? null : words;
}

// 逗号隔开的取值：每一项都是标识符，没有空项。
function valuesOf(text: string): string[] | null {
  const values = text.split(',');
  return values.every((value) => identifier.test(value)) ? values : null;
}

export function parseJudgment(text: string): JudgmentSpec | null {
  // 最短的一句是 all <类型> has <字段>。
  const words = wordsOf(text);
  if (words === null || words.length < 4 || !isQuantifier(words[0]) || !identifier.test(words[1])) return null;
  const spec: JudgmentSpec = {
    quantifier: words[0],
    type: words[1],
    scope: '',
    ifAny: false,
    shape: 'field',
    target: '',
    values: [],
    where: '',
    whereValues: [],
  };
  let at = 2;
  if (words[at] === 'of') {
    ++at;
    if (at >= words.length || !identifier.test(words[at])) return null;
    spec.scope = words[at++];
  }
  // if 说的是查的那一堆有没有东西：一篇都没有算满足。字段恰好叫 if 的，第一种形状就写不出来，不特殊处理。
  if (words[at] === 'if') {
    spec.ifAny = true;
    ++at;
  }
  if (at >= words.length) return null;

  if (words[at] !== 'has') {
    // at 指着字段：后面是 in 和取值。
    at += 2;
    if (at >= words.length || !identifier.test(words[at - 2]) || words[at - 1] !== 'in') return null;
    spec.target = words[at - 2];
    spec.values = valuesOf(words[at]) ?? [];
    return at + 1 === words.length && spec.values.length > 0 ? spec : null;
  }

  // has 后面不带点是这一篇自己的引用字段；恰好一个点、两边都是标识符是“类型.字段”。
  // 第二个点留在字段那一段里，过不了标识符这一关。
  ++at;
  if (at >= words.length) return null;
  spec.target = words[at];
  const dot = spec.target.indexOf('.');
  spec.shape = dot === -1 ? 'link' : 'incoming';
  if (!(dot === -1 ? identifier : relation).test(spec.target)) return null;
  if (words[at + 1] !== 'where') return at + 1 === words.length ? spec : null;
  // where <字段> in <取值>：at 落在取值上。
  at += 4;
  if (at >= words.length || !identifier.test(words[at - 2]) || words[at - 1] !== 'in') return null;
  spec.where = words[at - 2];
  spec.whereValues = valuesOf(words[at]) ?? [];
  return at + 1 === words.length && spec.whereValues.length > 0 ? spec : null;
}

// 拼回文件里写的样子：各段之间恰好一个空格。
export function formatJudgment(spec: JudgmentSpec): string {
  const words: string[] = [spec.quantifier, spec.type];
  if (spec.scope !== '') words.push('of', spec.scope);
  if (spec.ifAny) words.push('if');
  if (spec.shape === 'field') words.push(spec.target, 'in', spec.values.join(','));
  else words.push('has', spec.target);
  if (spec.where !== '') words.push('where', spec.where, 'in', spec.whereValues.join(','));
  return words.join(' ');
}

// 这个类型配得出的形状，按 field、link、incoming 的顺序；一种候选都没有的形状不列。
export function shapesOf(option: JudgmentTypeOption): JudgmentShape[] {
  return shapes.filter((shape) => targetsOf(option, shape).length > 0);
}

// 某种形状下目标的候选：枚举字段、自己的引用字段、对面指过来的“类型.字段”。
export function targetsOf(option: JudgmentTypeOption, shape: JudgmentShape): JudgmentOption[] {
  if (shape === 'field') return option.enums;
  return shape === 'link' ? option.links : option.incoming;
}

// 默认勾选的取值：字段声明了 done 就是它，否则是第一个取值。
export function defaultValues(field: JudgmentFieldOption | undefined): string[] {
  if (field === undefined) return [];
  if (field.done !== undefined && field.done.length > 0) return [...field.done];
  return field.values.slice(0, 1).map((item) => item.value);
}

// 取值是否都还在字段的取值表里。
function fits(field: JudgmentFieldOption | undefined, values: string[]): boolean {
  return field !== undefined && values.length > 0 && values.every((value) => field.values.some((item) => item.value === value));
}

// 级联的规则：把改动合进去，再把配不上的下游各项换回这个类型里还配得上的第一项。换了类型时锚点也重新看。
// 候选还没到（或者这个类型库里没有）时只把改动合进去，原样拼回去：存着的值不替用户改。
export function settle(
  base: JudgmentSpec,
  patch: Partial<JudgmentSpec>,
  option: JudgmentTypeOption | undefined,
): JudgmentSpec {
  const next: JudgmentSpec = { ...base, ...patch };
  const available = option === undefined ? [] : shapesOf(option);
  if (option === undefined || available.length === 0) return next;
  if (patch.type !== undefined && !(option.scopes ?? []).some((item) => item.value === next.scope)) next.scope = '';
  if (!available.includes(next.shape)) next.shape = available[0];

  if (next.shape === 'field') {
    let field = option.enums.find((item) => item.value === next.target);
    if (field === undefined) {
      next.target = defaultTarget(option.enums);
      field = option.enums.find((item) => item.value === next.target);
    }
    if (!fits(field, next.values)) next.values = defaultValues(field);
    next.where = '';
    next.whereValues = [];
    return next;
  }

  const pool = next.shape === 'link' ? option.links : option.incoming;
  let link = pool.find((item) => item.value === next.target);
  if (link === undefined) {
    next.target = defaultTarget(pool);
    link = pool.find((item) => item.value === next.target);
    next.where = '';
  } else if (next.where !== '' && !link.wheres.some((item) => item.value === next.where)) {
    next.where = '';
  }
  const where = link?.wheres.find((item) => item.value === next.where);
  if (next.where === '' || !fits(where, next.whereValues)) next.whereValues = defaultValues(where);
  return next;
}

function defaultTarget(list: JudgmentOption[]): string {
  return list[0]?.value ?? '';
}

// 别处显示一句话：量词、类型、范围、条件和取值都换成显示名；找不到名字的原样显示原文。
// holder 是写这个字段的类型，范围的锚点的名字从它的字段上取。
export function judgmentLabel(text: string, types: TypeDef[], trace: Trace, holder?: TypeDef | null): string {
  const spec = parseJudgment(text);
  if (spec === null) return text;
  const typeOf = (name: string): TypeDef | undefined => types.find((item) => item.name === name);
  const fieldOf = (type: string, name: string): FieldDef | undefined =>
    typeOf(type)?.fields.find((item) => item.name === name);
  const labelOf = (type: string, name: string): string => fieldOf(type, name)?.label ?? name;
  const labelsOf = (type: string, name: string, values: string[]): string =>
    trace.condition.list(values.map((value) => fieldOf(type, name)?.labels?.[value] ?? value));

  let head = spec.quantifier === 'all' ? trace.condition.all(typeOf(spec.type)?.label ?? spec.type) : trace.condition.any(typeOf(spec.type)?.label ?? spec.type);
  if (spec.scope !== '') head = trace.condition.scoped(head, holder?.fields.find((item) => item.name === spec.scope)?.label ?? spec.scope);
  if (spec.ifAny) head = trace.condition.ifAnyText(head);

  // where 的字段在对面那一篇上：字段形状没有对面；has <字段> 的对面是这个引用指向的类型；has <类型>.<字段> 的对面写明了类型。
  let predicate: string;
  let side = spec.type;
  if (spec.shape === 'field') {
    predicate = trace.condition.fieldIn(labelOf(spec.type, spec.target), labelsOf(spec.type, spec.target, spec.values));
  } else if (spec.shape === 'link') {
    predicate = trace.condition.hasLink(labelOf(spec.type, spec.target));
    const of = fieldOf(spec.type, spec.target)?.of ?? [];
    side = of[0] ?? spec.type;
  } else {
    const [from, fromField] = spec.target.split('.');
    predicate = trace.condition.hasIncoming(typeOf(from)?.label ?? from, labelOf(from, fromField ?? ''));
    side = from;
  }
  if (spec.where !== '') {
    predicate += trace.condition.whereText(labelOf(side, spec.where), labelsOf(side, spec.where, spec.whereValues));
  }
  return `${head} ${predicate}`;
}

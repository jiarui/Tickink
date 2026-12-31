// judgment 字段的文字：怎么切、怎么拼、怎么显示。值是一句话：
//   all <类型> [of <锚点>] [where <字段> in <取值> and] [if] <P>
// any <类型> [of <锚点>] [where <字段> in <取值> and] [if] <P>
// P 是三种形状之一：<字段> in <取值>、has <字段> [where <字段> in <取值>]、has <类型>.<字段> [where <字段> in <取值>]。
// 主语后面那段 where 只查其中一部分：这个类型的文档里，枚举字段落在这些取值里的才查，其余的不进分母。
// 这里是判断句唯一的解析器和格式化器：切词只认文字的形状；句子和类型声明对不对由 conditionProblem 看，求值在 evaluate。
// 级联控件的规则（改了上游一项，下游跟着回到还配得上的第一项）和候选的推导也在这里，纯逻辑。
import type {
  FieldDef,
  JudgmentFieldOption,
  JudgmentOption,
  JudgmentProblem,
  JudgmentShape,
  JudgmentTypeOption,
  Quantifier,
  TypeDef,
} from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';
import { type Declarations, type TypeDecl, expectedTypesOf, isRefField } from './declare';

type Trace = Messages['doc']['trace'];

// 小写标识符：小写字母开头，其余是小写字母、数字、下划线。
const identifier = /^[a-z][a-z0-9_]*$/;
// 对面的“类型.字段”：恰好一个点，两边都是标识符。
const relation = /^[a-z][a-z0-9_]*\.[a-z][a-z0-9_]*$/;

export const quantifiers: readonly Quantifier[] = ['all', 'any'];
// 三种形状的固定顺序：下拉按它排，配不上时退回的“第一种”也按它。
export const shapes: readonly JudgmentShape[] = ['field', 'link', 'incoming'];

// 一句话切开后的样子。scope、filter、where 没写时是空串；values、filterValues、whereValues 写了就至少一项。
export interface JudgmentSpec {
  quantifier: Quantifier;
  type: string;
  scope: string;
  // 主语筛选：只查这个枚举字段落在 filterValues 里的文档。字段是查的那个类型自己的，和 where 看对面不是一回事。
  filter: string;
  filterValues: string[];
  ifAny: boolean;
  shape: JudgmentShape;
  // field 是枚举字段名；link 是自己的引用字段名；incoming 是对面的“类型.字段”。
  target: string;
  values: string[];
  where: string;
  whereValues: string[];
}

function isQuantifier(text: string): boolean {
  return (quantifiers as readonly string[]).includes(text);
}

// at 指着主语后面那段：where <字段> in <取值> and，五段齐全、后面还有 P 才是主语筛选。和 where 只差一个 and 的
// （all task where in done）照旧把 where 当字段读：恰好叫 where 的枚举字段在第一种形状里还写得出。
function isFilter(words: string[], at: number): boolean {
  return words[at] === 'where' && at + 4 < words.length && identifier.test(words[at + 1] ?? '') && words[at + 2] === 'in' && words[at + 4] === 'and';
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
    quantifier: words[0] as Quantifier,
    type: words[1],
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
  let at = 2;
  if (words[at] === 'of') {
    ++at;
    if (at >= words.length || !identifier.test(words[at])) return null;
    spec.scope = words[at++];
  }
  if (isFilter(words, at)) {
    spec.filter = words[at + 1];
    spec.filterValues = valuesOf(words[at + 3]) ?? [];
    if (spec.filterValues.length === 0) return null;
    at += 5;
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
  if (spec.filter !== '') words.push('where', spec.filter, 'in', spec.filterValues.join(','), 'and');
  if (spec.ifAny) words.push('if');
  if (spec.shape === 'field') words.push(spec.target, 'in', spec.values.join(','));
  else words.push('has', spec.target);
  if (spec.where !== '') words.push('where', spec.where, 'in', spec.whereValues.join(','));
  return words.join(' ');
}

// 句子和类型声明对不上：哪一类原因，点名的是哪个类型、字段或取值。missing 只在 semantics 里用：点名的类型根本不存在
// （否则是存在但没声明 semantics: trace/v1）。
export interface JudgmentMismatch {
  problem: JudgmentProblem;
  name: string;
  missing?: boolean;
}

// where 的字段在对面的每一个类型上都是枚举、取值都在取值表里才算对得上。
function whereProblem(sides: TypeDecl[], field: string, values: string[]): JudgmentMismatch | undefined {
  if (field === '') return undefined;
  for (const side of sides) {
    const declared = side.fields.find((item) => item.field.name === field);
    if (declared === undefined || declared.field.type !== 'enum') return { problem: 'target', name: field };
    const missing = values.find((value) => declared.field.values?.includes(value) !== true);
    if (missing !== undefined) return { problem: 'values', name: missing };
  }
  return undefined;
}

// 作用域的两头：锚点在持有方类型上是单个引用或枚举；查的那个类型上有同名的归属字段，引用配引用（可以是列表）、
// 枚举配枚举，并且两头连得上——引用的两头指向得上同一个类型，枚举的两头有相同的取值，不然范围永远是空的。
// 哪一条不对都是对不上：求值判不了，不退回全库。
export function scopeProblem(holder: TypeDecl | undefined, type: TypeDecl, scope: string): JudgmentMismatch | undefined {
  const anchor = holder?.fields.find((item) => item.field.name === scope);
  const own = type.fields.find((item) => item.field.name === scope);
  if (holder === undefined || anchor === undefined || own === undefined || !isRefField(anchor.field) && anchor.field.type !== 'enum') {
    return { problem: 'scope', name: scope };
  }
  if (anchor.field.type === 'enum') {
    if (own.field.type !== 'enum') return { problem: 'scope', name: scope };
    const shared = anchor.field.values?.some((value) => own.field.values?.includes(value)) === true;
    return shared ? undefined : { problem: 'scope', name: scope };
  }
  if (!isRefField(own.field)) return { problem: 'scope', name: scope };
  const mine = expectedTypesOf(holder.def, anchor.field);
  const theirs = expectedTypesOf(type.def, own.field);
  return mine.some((name) => theirs.includes(name)) ? undefined : { problem: 'scope', name: scope };
}

// 引用字段指得到的那些类型，读得出来的才算。
function pointedTypes(decl: Declarations, type: TypeDecl, field: FieldDeclLike): TypeDecl[] {
  return expectedTypesOf(type.def, field.field)
    .map((name) => decl.byName.get(name))
    .filter((item): item is TypeDecl => item !== undefined);
}

interface FieldDeclLike {
  field: FieldDef;
}

// 一句话和全库的类型声明对不对得上。判断的范围只有声明了 semantics: trace/v1 的类型：点名的类型不存在或者没声明，
// 都是 semantics（文案分清两种），绝不退回全库、不因空集算满足。
export function conditionProblem(decl: Declarations, holder: string, target: JudgmentSpec): JudgmentMismatch | undefined {
  const type = decl.byName.get(target.type);
  if (type === undefined) return { problem: 'semantics', name: target.type, missing: true };
  if (!type.enabled) return { problem: 'semantics', name: target.type };
  // 主语筛选的字段得是查的那个类型上的枚举，取值都在取值表里：对不上的话连查哪些都定不下来。
  if (target.filter !== '') {
    const field = type.fields.find((item) => item.field.name === target.filter);
    if (field === undefined || field.field.type !== 'enum') return { problem: 'target', name: target.filter };
    const missing = target.filterValues.find((value) => field.field.values?.includes(value) !== true);
    if (missing !== undefined) return { problem: 'values', name: missing };
  }
  let problem: JudgmentMismatch | undefined;
  if (target.shape === 'field') {
    const field = type.fields.find((item) => item.field.name === target.target);
    if (field === undefined || field.field.type !== 'enum') problem = { problem: 'target', name: target.target };
    else {
      const missing = target.values.find((value) => field.field.values?.includes(value) !== true);
      if (missing !== undefined) problem = { problem: 'values', name: missing };
    }
  } else if (target.shape === 'link') {
    const field = type.fields.find((item) => item.field.name === target.target);
    if (field === undefined || !isRefField(field.field)) problem = { problem: 'target', name: target.target };
    else problem = whereProblem(pointedTypes(decl, type, field), target.where, target.whereValues);
  } else {
    // 对面的引用得指向查的那个类型，不然一篇都指不过来。
    const [fromName, fromField] = target.target.split('.') as [string, string];
    const from = decl.byName.get(fromName);
    if (from === undefined) return { problem: 'semantics', name: fromName, missing: true };
    if (!from.enabled) return { problem: 'semantics', name: fromName };
    const field = from.fields.find((item) => item.field.name === fromField);
    if (field === undefined || !isRefField(field.field)) problem = { problem: 'target', name: target.target };
    else if (!expectedTypesOf(from.def, field.field).includes(type.def.name)) problem = { problem: 'relation', name: target.target };
    else problem = whereProblem([from], target.where, target.whereValues);
  }
  if (problem !== undefined) return problem;
  // 写着作用域却认不出持有方的类型，和锚点字段不存在是同一种对不上。
  return target.scope === '' ? undefined : scopeProblem(decl.byName.get(holder), type, target.scope);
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
export function settle(base: JudgmentSpec, patch: Partial<JudgmentSpec>, option: JudgmentTypeOption | undefined): JudgmentSpec {
  const next: JudgmentSpec = { ...base, ...patch };
  const available = option === undefined ? [] : shapesOf(option);
  if (option === undefined || available.length === 0) return next;
  if (patch.type !== undefined && !(option.scopes ?? []).some((item) => item.value === next.scope)) next.scope = '';
  // 主语筛选的字段也得还是这个类型上的枚举字段：换了类型配不上就清掉；字段在而取值配不上，回到默认勾选。
  const filter = next.filter === '' ? undefined : option.enums.find((item) => item.value === next.filter);
  if (next.filter !== '' && filter === undefined) next.filter = '';
  if (next.filter === '' || !fits(filter, next.filterValues)) next.filterValues = defaultValues(filter);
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
  const fieldOf = (type: string, name: string): FieldDef | undefined => typeOf(type)?.fields.find((item) => item.name === name);
  const labelOf = (type: string, name: string): string => fieldOf(type, name)?.label ?? name;
  const labelsOf = (type: string, name: string, values: string[]): string =>
    trace.condition.list(values.map((value) => fieldOf(type, name)?.labels?.[value] ?? value));

  let head = spec.quantifier === 'all' ? trace.condition.all(typeOf(spec.type)?.label ?? spec.type) : trace.condition.any(typeOf(spec.type)?.label ?? spec.type);
  if (spec.scope !== '') head = trace.condition.scoped(head, holder?.fields.find((item) => item.name === spec.scope)?.label ?? spec.scope);
  if (spec.filter !== '') head = trace.condition.filtered(head, labelOf(spec.type, spec.filter), labelsOf(spec.type, spec.filter, spec.filterValues));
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

// ---- 判断控件的候选：从类型声明本地推出来，不走接口。能查的类型只有启用了 trace/v1 的那些（判断的范围就是它们），
// 锚点只能在持有方的引用和枚举字段里挑，所以要知道持有方的类型，才谈得上每个类型能配哪些锚点。

function fieldOption(field: FieldDef, done: string[] | undefined): JudgmentFieldOption {
  return {
    value: field.name,
    label: field.label,
    done: done === undefined ? [] : [...done],
    values: (field.values ?? []).map((value) => ({ value, label: field.labels?.[value] ?? value })),
  };
}

// where 的候选：对面的每一个类型上都是枚举的字段，取值只留它们的取值表都有的那些，名字取第一个类型的。
// 两边没有一个共同的取值时，这个字段配不出一句对得上的话，不给。
function whereOptions(sides: TypeDecl[]): JudgmentFieldOption[] {
  if (sides.length === 0) return [];
  const out: JudgmentFieldOption[] = [];
  for (const item of sides[0].fields) {
    if (item.field.type !== 'enum' || item.field.values === undefined || item.field.values.length === 0) continue;
    const option = fieldOption(item.field, item.done);
    let shared = true;
    for (const side of sides.slice(1)) {
      const theirs = side.fields.find((entry) => entry.field.name === item.field.name);
      if (theirs === undefined || theirs.field.type !== 'enum') {
        shared = false;
        break;
      }
      option.values = option.values.filter((value) => theirs.field.values?.includes(value.value) === true);
      // 默认勾选的取值也得还配得上。
      option.done = (option.done ?? []).filter((value) => theirs.field.values?.includes(value) === true);
    }
    if (shared && option.values.length > 0) out.push(option);
  }
  return out;
}

export function judgmentOptionsOf(decl: Declarations, holder?: string): JudgmentTypeOption[] {
  const owner = holder === undefined ? undefined : decl.byName.get(holder);
  const out: JudgmentTypeOption[] = [];
  // 能查的类型按名字排，下拉的顺序才稳定。
  const enabled = [...decl.byName.values()].filter((type) => type.enabled).sort((a, b) => (a.def.name < b.def.name ? -1 : 1));
  for (const type of enabled) {
    const item: JudgmentTypeOption = { value: type.def.name, label: type.def.label, enums: [], links: [], incoming: [] };
    if (owner !== undefined) {
      item.scopes = [];
      for (const anchor of owner.fields) {
        if (!isRefField(anchor.field) && anchor.field.type !== 'enum') continue;
        if (scopeProblem(owner, type, anchor.field.name) !== undefined) continue;
        item.scopes.push({ value: anchor.field.name, label: anchor.field.label });
      }
    }
    for (const field of type.fields) {
      // 没有取值的枚举字段配不出一句话。
      if (field.field.type === 'enum' && field.field.values !== undefined && field.field.values.length > 0) {
        item.enums.push(fieldOption(field.field, field.done));
      }
      if (!isRefField(field.field)) continue;
      item.links.push({ value: field.field.name, label: field.field.label, wheres: whereOptions(pointedTypes(decl, type, field)) });
    }
    for (const other of enabled) {
      for (const field of other.fields) {
        if (!isRefField(field.field)) continue;
        if (!expectedTypesOf(other.def, field.field).includes(type.def.name)) continue;
        item.incoming.push({
          value: `${other.def.name}.${field.field.name}`,
          label: `${other.def.label} · ${field.field.label}`,
          wheres: whereOptions([other]),
        });
      }
    }
    out.push(item);
  }
  return out;
}

// judgment 字段的文字：怎么切、怎么拼、怎么显示。值是一段文字，按第一个空格切成“种类”和“对象”，对象后面可以再跟
// 一段“in <锚点>”，把清单限定在归属字段和这一篇的锚点字段同值的文档里。
// 这里只认文字的形状，不推断对象和锚点在库里合不合法：候选由引擎按同一份判断声明算好下发，
// 控件直接渲染，前端不再自己抄一遍规则。
import type { JudgmentKind, JudgmentOption, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';

export type { JudgmentKind };

export const judgmentKinds: readonly JudgmentKind[] = [
  'undone',
  'unpassed',
  'uncovered',
  'unset',
  'unreferenced',
  'overlap',
  'cycle',
];

export interface JudgmentSpec {
  kind: JudgmentKind;
  object: string;
  // 作用域的锚点：持有方类型上的一个字段名，只看归属字段和它同值的文档。不限范围时没有这一项。
  scope?: string;
}

// 小写标识符：小写字母开头，其余是小写字母、数字、下划线。
const identifier = /^[a-z][a-z0-9_]*$/;
// 关系“类型.字段”：恰好一个点，两边都是标识符。
const relation = /^[a-z][a-z0-9_]*\.[a-z][a-z0-9_]*$/;
// 对象和作用域之间那一段：前后各一个空格的小写 in。
const scopeSeparator = ' in ';

function isJudgmentKind(text: string): text is JudgmentKind {
  return (judgmentKinds as readonly string[]).includes(text);
}

// 按第一个空格切一刀：种类是七个之一，对象的形状按种类是类型名或“类型.字段”。
// 对象里再遇到“ in ”就是作用域，后面是锚点的字段名；再多一个“ in ”，或者不是字段名，都不算。
export function parseJudgment(text: string): JudgmentSpec | null {
  const at = text.indexOf(' ');
  if (at <= 0 || at === text.length - 1) return null;
  const kind = text.slice(0, at);
  let object = text.slice(at + 1);
  let scope: string | undefined;
  const scoped = object.indexOf(scopeSeparator);
  if (scoped !== -1) {
    const anchor = object.slice(scoped + scopeSeparator.length);
    object = object.slice(0, scoped);
    if (anchor.includes(scopeSeparator) || !identifier.test(anchor)) return null;
    scope = anchor;
  }
  if (!isJudgmentKind(kind)) return null;
  if (!(kind === 'undone' || kind === 'unpassed' ? identifier : relation).test(object)) return null;
  return scope === undefined ? { kind, object } : { kind, object, scope };
}

// 拼回文件里写的样子：种类、恰好一个空格、对象；限定了范围的再接“ in ”和锚点。
export function formatJudgment(kind: JudgmentKind, object: string, scope = ''): string {
  return `${kind} ${object}${scope === '' ? '' : `${scopeSeparator}${scope}`}`;
}

// 引擎下发的候选里挑出某一种的对象，顺序照引擎。
export function optionsFor(options: readonly JudgmentOption[], kind: JudgmentKind): JudgmentOption[] {
  return options.filter((option) => option.kind === kind);
}

// 别处显示一条判断：种类的名字、一个空格、对象的名字；限定了范围的再接一句按哪个字段限定。
// 对象和锚点找不到名字时原样显示原文。holder 是写这个字段的类型，锚点的名字从它的字段上取。
export function judgmentLabel(
  text: string,
  options: readonly JudgmentOption[],
  trace: Messages['doc']['trace'],
  holder?: TypeDef | null,
): string {
  const spec = parseJudgment(text);
  if (spec === null) return text;
  const option = options.find((item) => item.kind === spec.kind && item.value === spec.object);
  const object = `${trace.condition.kind[spec.kind]} ${option?.label ?? spec.object}`;
  if (spec.scope === undefined) return object;
  const anchor = holder?.fields.find((item) => item.name === spec.scope)?.label ?? spec.scope;
  return trace.condition.scoped(object, anchor);
}

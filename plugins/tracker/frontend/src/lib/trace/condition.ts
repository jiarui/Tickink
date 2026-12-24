// judgment 字段的文字：怎么切、怎么拼、怎么显示。值是一段文字，按第一个空格切成“种类”和“对象”。
// 这里只认文字的形状，不推断对象在库里合不合法：候选对象由引擎按同一份判断声明算好下发，
// 控件直接渲染，前端不再自己抄一遍规则。
import type { JudgmentKind, JudgmentOption } from '../api/types';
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
}

// 小写标识符：小写字母开头，其余是小写字母、数字、下划线。
const identifier = /^[a-z][a-z0-9_]*$/;
// 关系“类型.字段”：恰好一个点，两边都是标识符。
const relation = /^[a-z][a-z0-9_]*\.[a-z][a-z0-9_]*$/;

function isJudgmentKind(text: string): text is JudgmentKind {
  return (judgmentKinds as readonly string[]).includes(text);
}

// 按第一个空格切一刀：种类是七个之一，对象的形状按种类是类型名或“类型.字段”。
export function parseJudgment(text: string): JudgmentSpec | null {
  const at = text.indexOf(' ');
  if (at <= 0 || at === text.length - 1) return null;
  const kind = text.slice(0, at);
  const object = text.slice(at + 1);
  if (!isJudgmentKind(kind)) return null;
  if (!(kind === 'undone' || kind === 'unpassed' ? identifier : relation).test(object)) return null;
  return { kind, object };
}

// 拼回文件里写的样子：种类、恰好一个空格、对象。
export function formatJudgment(kind: JudgmentKind, object: string): string {
  return `${kind} ${object}`;
}

// 引擎下发的候选里挑出某一种的对象，顺序照引擎。
export function optionsFor(options: readonly JudgmentOption[], kind: JudgmentKind): JudgmentOption[] {
  return options.filter((option) => option.kind === kind);
}

// 别处显示一条判断：种类的名字、一个空格、对象的名字。对象找不到候选时原样显示原文。
export function judgmentLabel(
  text: string,
  options: readonly JudgmentOption[],
  trace: Messages['doc']['trace'],
): string {
  const spec = parseJudgment(text);
  if (spec === null) return text;
  const option = options.find((item) => item.kind === spec.kind && item.value === spec.object);
  return `${trace.condition.kind[spec.kind]} ${option?.label ?? spec.object}`;
}

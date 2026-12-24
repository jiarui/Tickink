// condition 字段的文字：怎么切、怎么拼、下拉里有哪些候选、别处怎么显示。值是一段文字，按第一个空格切成“种类”和
// “对象”：种类固定五个，对象是一个类型名（没做完）或者一条关系“类型.字段”（其余四个）。这里只看形状，和引擎认的
// 是同一条规则；对象在全库里对不对由引擎判，是那一篇的文档问题。纯逻辑，不认识 Svelte，消息表只收它的类型。
import type { FieldDef, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';
import { lifecycleFieldOf, verdictFieldOf } from './judgments';

export type JudgmentKind = 'undone' | 'unpassed' | 'uncovered' | 'unset' | 'unreferenced' | 'overlap' | 'cycle';

export const judgmentKinds: readonly JudgmentKind[] = [
  'undone',
  'unpassed',
  'uncovered',
  'unset',
  'unreferenced',
  'overlap',
  'cycle',
];

export interface ConditionTarget {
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

// 把一段文字切成种类和对象，形状不对时是 null。只切第一个空格，后面整个是对象，所以空格在两头、两个连续空格、
// 用制表符分开、种类不在五个里、大小写不对、对象的形状和种类对不上（没做完写了关系、其余四个没写关系、多于一个点），
// 都过不了。
export function parseCondition(text: string): ConditionTarget | null {
  const at = text.indexOf(' ');
  if (at <= 0 || at === text.length - 1) return null;
  const kind = text.slice(0, at);
  const object = text.slice(at + 1);
  if (!isJudgmentKind(kind)) return null;
  if (!(kind === 'undone' || kind === 'unpassed' ? identifier : relation).test(object)) return null;
  return { kind, object };
}

// 拼回文件里写的样子：种类、恰好一个空格、对象。
export function formatCondition(kind: JudgmentKind, object: string): string {
  return `${kind} ${object}`;
}

// 一种种类的全部候选对象：值是对象原文，文字是它的名字。按类型的顺序、类型里字段的顺序。
export function conditionObjects(kind: JudgmentKind, types: TypeDef[]): { value: string; label: string }[] {
  if (kind === 'undone') {
    // 没做完看显式声明的生命周期字段的 done：写了的类型才判得了，空列表也是写了。
    return types
      .filter((type) => lifecycleFieldOf(type)?.done !== undefined)
      .map((type) => ({ value: type.name, label: type.label }));
  }
  if (kind === 'unpassed') {
    // 没通过要有结论字段的 passed，也要有带 dropped 的生命周期，否则历史失败没有出口。
    return types
      .filter((type) => {
        const verdict = verdictFieldOf(type);
        const lifecycle = lifecycleFieldOf(type);
        return verdict?.passed !== undefined && lifecycle?.dropped !== undefined;
      })
      .map((type) => ({ value: type.name, label: type.label }));
  }
  // 其余五个都落在引用字段上：未设置和未被指向对关系没有要求；未覆盖只沿有效的 trace: derive；
  // 重合要写了 independent；依赖成环要是 trace: depends。
  const fits = (field: FieldDef): boolean => {
    if (field.type !== 'ref' && field.type !== 'refs') return false;
    if (kind === 'uncovered') return field.trace === 'derive' && field.evidenceInvalid !== true;
    if (kind === 'overlap') return field.independent !== undefined;
    if (kind === 'cycle') return field.trace === 'depends';
    return true;
  };
  const out: { value: string; label: string }[] = [];
  for (const type of types) {
    for (const field of type.fields) {
      if (fits(field)) out.push({ value: `${type.name}.${field.name}`, label: `${type.label} · ${field.label}` });
    }
  }
  return out;
}

// 对象的名字：类型标签，或者“类型标签 · 字段标签”，和组头上关系的名字一个写法（两张表里那个分隔符是一样的）。
// 类型或字段读不到时退回原名，手写错了的值一眼看得出是原名。
function objectLabel(object: string, types: TypeDef[]): string {
  const typeLabel = (name: string): string => types.find((item) => item.name === name)?.label ?? name;
  const dot = object.indexOf('.');
  if (dot < 0) return typeLabel(object);
  const type = types.find((item) => item.name === object.slice(0, dot));
  const fieldName = object.slice(dot + 1);
  const fieldLabel = type?.fields.find((item) => item.name === fieldName)?.label ?? fieldName;
  return `${typeLabel(object.slice(0, dot))} · ${fieldLabel}`;
}

// 别处显示一条条件：种类的名字、一个空格、对象的名字。切不开的照原值显示，那一篇的文档问题里已经报了它。
export function conditionLabel(text: string, types: TypeDef[], trace: Messages['doc']['trace']): string {
  const target = parseCondition(text);
  if (target === null) return text;
  return `${trace.condition.kind[target.kind]} ${objectLabel(target.object, types)}`;
}

// 上下文引用：从另一篇文档新建时一起带过去的引用。纯逻辑，不认识 Svelte 和消息表。
//
// 按规则带，不按字段的名字：两边的类型都声明的、名字相同、指向同一个类型的单个引用，说的是同一个归属。
// 引用是“这篇属于哪里”，其余字段是这篇文档自己的属性，所以只有引用带。它不写成类型文件里的提示：
// 带过去的只是草稿里的初值，保存之前看得见、改得掉，不像占位值那样直接写进文件。
import type { FieldDef, FieldValue, TypeDef } from '../api/types';
import { soleTargetOf } from './targets';

// 新文档从哪篇文档带上下文：它的类型，和界面上当前的值（含还没存完的改动）。
export interface ContextSource {
  type: TypeDef | null;
  fields: Record<string, FieldValue>;
}

// 能带过去的只有写了 of、并且只指向一个类型的单个引用。引用列表是“这篇和哪些篇有关系”，不是归属；没写 of 的引用
// 指向文档自己所在的集合，换个类型就对不上；指向好几个类型的分不清带过去算哪一种归属。
function carriedTarget(field: FieldDef): string | undefined {
  return field.type === 'ref' && field.of !== undefined ? soleTargetOf(field, '') : undefined;
}

// 上下文引用：目标类型的每个引用字段，源类型里有同名、指向同一个类型的，并且填了值，就带过去。
export function contextInitial(source: ContextSource, target: TypeDef | null): Record<string, FieldValue> {
  const out: Record<string, FieldValue> = {};
  const from = source.type;
  if (from === null || target === null) return out;
  for (const field of target.fields) {
    const carried = carriedTarget(field);
    // 指向源类型自己的引用不带：parent 这类字段带过去，子项的上级就成了上级的上级。
    if (carried === undefined || carried === from.name) continue;
    const origin = from.fields.find((item) => item.name === field.name);
    if (origin === undefined || carriedTarget(origin) !== carried) continue;
    const value = source.fields[field.name];
    if (typeof value === 'string' && value.trim() !== '') out[field.name] = value;
  }
  return out;
}

// 新建时草稿带着的字段：上下文引用，加上发起的地方显式给的（追溯面板里指向那个节点的引用）。
// 显式的更具体，同名时盖过上下文的。
export function buildContextInitial(
  source: ContextSource,
  target: TypeDef | null,
  explicit: Record<string, FieldValue>,
): Record<string, FieldValue> {
  return { ...contextInitial(source, target), ...explicit };
}

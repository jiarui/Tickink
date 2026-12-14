// 引用字段的候选值和标题。ref 字段的 of 写的是类型名：集合名不稳定，类型名稳定。
import type { Collection } from '../api/types';

export interface RefOption {
  value: string;
  label: string;
}

// 属于某个类型的全部集合，按库给出的顺序。
export function collectionsOfType(
  collections: Pick<Collection, 'name' | 'type'>[] | null | undefined,
  typeName: string,
): string[] {
  return (collections ?? []).filter((item) => item.type === typeName).map((item) => item.name);
}

// “编号 → 标题”的查找。只认识选项里有的编号，其余返回 undefined，调用方退回显示编号。
export function titleOf(options: RefOption[]): (id: string) => string | undefined {
  const titles = new Map(options.map((item) => [item.value, item.label]));
  return (id) => titles.get(id);
}

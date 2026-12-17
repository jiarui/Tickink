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

// 先搜再选：取值太多、筛选条上出不了一行筛选片的单个引用字段用。编号或标题里含关键字就算命中，
// 不分大小写；关键字为空时给最前面几条。最多给 limit 条。
export function searchTitles(options: RefOption[], keyword: string, limit: number): RefOption[] {
  const needle = keyword.trim().toLowerCase();
  const out: RefOption[] = [];
  for (const option of options) {
    if (needle !== '' && !option.value.toLowerCase().includes(needle) && !option.label.toLowerCase().includes(needle)) {
      continue;
    }
    out.push(option);
    if (out.length >= limit) break;
  }
  return out;
}

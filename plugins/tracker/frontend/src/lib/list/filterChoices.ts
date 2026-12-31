// 筛选面板里一个可取的选项：值片和可搜索下拉共用一份，不认识 Svelte、DOM 和接口。
// 取值多的字段（负责人、项目、标签等）可以收进下拉，这里管名单的形状、搜索匹配和分界。
import type { FieldDef } from '../api/types';

export interface FilterChoice {
  // 列表里的稳定键：面板里一行之内不重复。
  key: string;
  display: string;
  // 参与搜索的原始值：引用字段显示的是标题，编号也要能搜到。
  value?: string;
  // 库里有多少篇带着这个取值；先搜再选的引用字段拿不到计数时是 null。
  count: number | null;
  active: boolean;
  pick: () => void;
}

// 字段上没写 filter、或者写得不对时的分界：-1，永不下拉。
export const defaultFilterLimit = -1;

// 标签没有字段可挂配置，自己按这个阈值收：标签是开放的，多了会铺成墙。
export const tagChipLimit = 6;

// 字段上的 filter：正数是这一行最多直排几个候选，0 是永远下拉，-1 是永不下拉。
// 别的值（负数、小数、字符串、布尔）当作没写。
export function filterLimitOf(field: Pick<FieldDef, 'extensions'>): number {
  const raw = field.extensions?.filter;
  return typeof raw === 'number' && Number.isInteger(raw) && raw >= 0 ? raw : defaultFilterLimit;
}

// 候选是否多到一行直排不下、要收进可搜索的下拉。
export function usesPicker(choices: FilterChoice[], limit: number): boolean {
  if (limit < 0) return false;
  return choices.length > limit;
}

// 下拉里按关键字过滤：空的不过滤；标题或编号里含关键字就命中，不分大小写，顺序不变。
export function filterChoices(choices: FilterChoice[], query: string): FilterChoice[] {
  const needle = query.trim().toLowerCase();
  if (needle === '') return choices;
  return choices.filter(
    (choice) =>
      choice.display.toLowerCase().includes(needle) ||
      (choice.value !== undefined && choice.value.toLowerCase().includes(needle)),
  );
}

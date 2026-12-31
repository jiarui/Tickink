import type { Facets, FieldDef, TypeDef } from '../api/types';
import { judgmentFieldOf } from '../semantics/declare';

// 筛选面板一行的形状，按字段的类型和聚合结果装配，不含任何业务的名字：
// - values：值片，点击在条件里累积。枚举字段恒出；字符串、字符串列表和单个引用字段要聚合里有值才出。
// - dates：起止两个日期输入，日期字段恒出。
// - pick：先搜再选。引用字段的取值超过引擎聚合的上限时，聚合结果里整个没有它，从这里进。
// - text：自由输入，回车把值加进条件。字符串字段的值是运行时长出来的：还没有值、或者超过聚合上限
//   时引擎不聚合，值片出不来；但筛选对任何值都有效，值不必先存在于库里，所以给一个输入行，
//   不让这个字段从面板上消失。标题除外：它有自己的搜索框，引擎的聚合也不把它当文本字段。
export type FilterRowKind = 'values' | 'dates' | 'pick' | 'text';

export interface FilterRow {
  kind: FilterRowKind;
  field: FieldDef;
}

export function filterRows(type: TypeDef | null, facets: Facets | null, hiddenField?: string): FilterRow[] {
  const rows: FilterRow[] = [];
  if (type === null) return rows;
  // 判断字段是一句话，不是可枚举的标签：列成取值片会是几十条长句子，它的结论走“按判断筛选”那一行。
  const judgmentField = judgmentFieldOf(type)?.name;
  for (const field of type.fields) {
    if (field.name === hiddenField || field.name === judgmentField) continue;
    if (field.type === 'enum') {
      rows.push({ kind: 'values', field });
      continue;
    }
    if (field.type === 'date') {
      rows.push({ kind: 'dates', field });
      continue;
    }
    if (facets === null) continue;
    const facet = facets.fields.find((item) => item.field === field.name);
    const hasValues = (facet?.values.length ?? 0) > 0;
    if (field.type === 'string' || field.type === 'strings') {
      if (field.name === 'title') continue;
      rows.push({ kind: hasValues ? 'values' : 'text', field });
    } else if (field.type === 'ref') {
      if (hasValues) {
        rows.push({ kind: 'values', field });
      } else if (field.of !== undefined && facet === undefined) {
        rows.push({ kind: 'pick', field });
      }
    }
  }
  return rows;
}

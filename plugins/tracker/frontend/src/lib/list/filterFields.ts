import type { Facets, FieldDef, TypeDef } from '../api/types';
import { judgmentFieldOf } from '../semantics/declare';
import { fieldAgreement } from './scope';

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

// 范围里的字段，按首次出现的声明顺序；每个字段取第一个声明它的类型里的定义。范围跨几个类型时只留每个类型都有的
// 同一种字段：同名不同种的值对不上，不是每个类型都有的要等范围收窄（或者从“按字段筛选”里点出来）。判断句是
// 哪一类的字段也按第一个声明它的类型看。
function fieldsOf(types: readonly TypeDef[]): FieldDef[] {
  const out: FieldDef[] = [];
  const seen = new Set<string>();
  for (const type of types) {
    const judgmentField = judgmentFieldOf(type)?.name;
    for (const field of type.fields) {
      if (seen.has(field.name)) continue;
      seen.add(field.name);
      if (field.name === judgmentField) continue;
      if (types.length > 1 && (fieldAgreement(field.name, types) === 'conflict' || fieldAgreement(field.name, types) === 'partial')) continue;
      out.push(field);
    }
  }
  return out;
}

export function filterRows(types: readonly TypeDef[], facets: Facets | null, hiddenField?: string): FilterRow[] {
  const rows: FilterRow[] = [];
  if (types.length === 0) return rows;
  for (const field of fieldsOf(types)) {
    if (field.name === hiddenField) continue;
    if (field.type === 'enum') {
      // 取值表不同的枚举跨类型没有共同的维度，引擎不聚合它，筛选片上也就没有值可点。
      if (types.length > 1 && fieldAgreement(field.name, types) !== 'ordered') continue;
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

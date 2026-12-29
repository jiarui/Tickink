// 首页每张集合卡片上的分布：类型推出来的生命周期字段的各个取值各几篇，作废的另成一个数。纯逻辑，不认识 Svelte
// 和消息表：卡片上的文字由卡片排（显示名加篇数，“作废 N”用 doc.trace.dropped），这里只给名字、数和地址。
import type { Collection, Facets, FieldDef, TypeDef } from '../api/types';
import type { ConditionState, ListState } from '../state/listState';
import { droppedValuesOf, lifecycleFieldOf } from '../semantics/declare';
import { countOf } from '../trace/judgments';
import { tableViewHref } from '../trace/head';

// 卡片上的一枚：一个取值，或者合成一个数的“作废”。href 有就是进表格的链接，没有（那个集合没有表格视图）就只画徽章。
export interface CardHit {
  // 取值本身。“作废”那一枚是出现过的作废取值连起来，用 NUL 隔开：取值是 YAML 标量，不会含它。
  value: string;
  // 取值的显示名，没有显示名就是取值本身。“作废”那一枚是各个作废取值的显示名，用“ / ”连起来。
  label: string;
  hits: number;
  href?: string;
}

export interface CardDistribution {
  // 分布看的是哪个字段：类型推出来的生命周期字段。
  field: string;
  values: CardHit[];
  // 作废的篇数合成一枚：生命周期字段写了 dropped、并且真有作废的时才有，否则是 null。
  dropped: CardHit | null;
}

// 首页发出去的列表状态：没有关键字、标签、文件夹和排序，停在第一页。取聚合时不带条件；卡片上各项的链接带着自己的条件。
export function homeListState(collection: string, conditions: ConditionState[] = []): ListState {
  return { collection, q: '', tags: [], conditions, semantic: [], folder: undefined, sort: [], page: 1 };
}

// 生命周期字段的分布。类型没有生命周期字段（没启用 trace/v1，或者推不出来）、聚合还没到，或者聚合里对不上这个字段
//（类型刚改过）时是 null：不猜，卡片上就没有分布。
export function cardDistribution(
  collection: Pick<Collection, 'name' | 'views'>,
  type: TypeDef | null,
  facets: Facets | null | undefined,
  types: TypeDef[],
  lang: string,
): CardDistribution | null {
  const field: FieldDef | undefined = lifecycleFieldOf(type);
  if (field === undefined || facets === null || facets === undefined) return null;
  const facet = facets.fields.find((item) => item.field === field.name);
  if (facet === undefined) return null;
  const droppedValues = droppedValuesOf(type, field) ?? [];

  const labelOf = (value: string): string => field.labels?.[value] ?? value;
  // 每一枚都进那个集合的第一个可用表格视图，带着“字段等于这些取值之一”。没有表格视图时是 undefined。
  const hrefOf = (values: string[]): string | undefined =>
    tableViewHref([collection], [collection.name], type, types, lang, () =>
      homeListState(collection.name, [{ field: field.name, values, unset: false, other: false, from: '', to: '' }]),
    );

  // 取值表里出现过的取值，按声明顺序；取值表之外的（手写错了的）和没设置的不列，同追溯的组头。作废的另成一枚。
  const values: CardHit[] = [];
  for (const value of field.values ?? []) {
    const hits = countOf(facet, value);
    if (hits === 0 || droppedValues.includes(value)) continue;
    values.push({ value, label: labelOf(value), hits, href: hrefOf([value]) });
  }

  let dropped: CardHit | null = null;
  if (droppedValues.length > 0) {
    // 只算出现过的作废取值：篇数是它们加起来的，链接带的也是它们。
    const occurring = droppedValues.filter((value) => countOf(facet, value) > 0);
    if (occurring.length > 0) {
      dropped = {
        value: occurring.join('\u0000'),
        label: occurring.map(labelOf).join(' / '),
        hits: occurring.reduce((sum, value) => sum + countOf(facet, value), 0),
        href: hrefOf(occurring),
      };
    }
  }
  return { field: field.name, values, dropped };
}

// 首页每张集合卡片上的两样东西，都是纯逻辑，不认识 Svelte 和消息表：卡片上的文字由卡片排，这里只给名字、数和地址。
// - 分布：类型推出来的生命周期字段的各个取值各几篇，作废的另成一个数。
// - 截止提醒：逾期几篇、7 天内到期几篇，只数还没做完、没作废的。
import type { Collection, Facets, FieldDef, TypeDef } from '../api/types';
import type { ConditionState, ListState, RelativeCondition } from '../state/listState';
import { droppedValuesOf, doneValuesOf, lifecycleFieldOf } from '../semantics/declare';
import { deadlineFieldsOf } from '../due/due';
import { countOf } from '../trace/judgments';
import { listHref } from '../router/route';
import { withDerivedTable } from '../list/scope';
import { implementedViews, parseViews, tableViewOf } from '../views/config';

// 卡片上的一枚：一个取值，或者合成一个数的“作废”。href 有就是进表格的链接；那个集合一个可用视图都没有、
// 配置又占了 table 这个 id 时没有，就只画徽章。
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

// 卡片上的一枚截止提醒：逾期或者 7 天内到期的篇数。href 同分布的每一枚。
export interface CardDue {
  kind: 'overdue' | 'week';
  hits: number;
  href?: string;
}

// 首页发出去的列表状态：没有关键字、标签、文件夹和排序，停在第一页。取聚合时不带条件；卡片上各项的链接带着自己的
// 条件，相对日期的链接带的是关键字。
export function homeListState(
  collection: string,
  conditions: ConditionState[] = [],
  relative: RelativeCondition[] = [],
): ListState {
  return { collection, q: '', tags: [], conditions, semantic: [], relative, folder: undefined, sort: [], page: 1 };
}

// 卡片上每一枚进哪个表格视图：配置里的表格视图；没有就追加一个推出来的（表格对任何范围都在）。
// 配置里一个可用视图都没有时推出来的就是唯一的视图；有配置视图却占了 table 这个 id 时不追加，就没有链接。
function tableViewId(collection: Pick<Collection, 'name' | 'views'>, type: TypeDef | null, types: TypeDef[], lang: string): string | undefined {
  const views = withDerivedTable(parseViews(collection.views, type, implementedViews, lang, types).views, type, '');
  return tableViewOf(views)?.id;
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
  // 每一枚都进那个集合的表格视图，带着“字段等于这些取值之一”。没有可进的表格视图时是 undefined。
  const view = tableViewId(collection, type, types, lang);
  const hrefOf = (values: string[]): string | undefined =>
    view === undefined
      ? undefined
      : listHref({
          ...homeListState(collection.name, [{ field: field.name, values, unset: false, other: false, from: '', to: '' }]),
          view,
        });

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

// 截止提醒看的是哪个字段：类型里声明成截止的第一个日期字段。
export function dueFieldOf(type: TypeDef | null): FieldDef | undefined {
  return deadlineFieldsOf(type)[0];
}

// 一份带截止条件的聚合里，还没做完、没作废的有几篇：总数减去生命周期字段落在做完或作废取值上的那些。
// 聚合里对不上生命周期字段时是 null，不猜。
function openCount(facets: Facets, type: TypeDef | null, lifecycle: FieldDef): number | null {
  const facet = facets.fields.find((item) => item.field === lifecycle.name);
  if (facet === undefined) return null;
  const settled = new Set([...(doneValuesOf(type, lifecycle) ?? []), ...(droppedValuesOf(type, lifecycle) ?? [])]);
  const closed = facet.values.reduce((sum, item) => sum + (settled.has(item.value) ? item.count : 0), 0);
  return Math.max(0, facets.total - closed);
}

// 卡片上的截止提醒：逾期的一枚、7 天内到期的一枚，各自取一份带条件的聚合。哪一份还没到或者取失败就没有哪一枚。
// 只数没做完、没作废的，和行上的徽章一个口径：做完的不再是要处理的事，数进去只会让数字虚高。
// 类型没有截止字段、没有生命周期字段（没启用语义）时一枚也不给。
export function cardDue(
  collection: Pick<Collection, 'name' | 'views'>,
  type: TypeDef | null,
  overdue: Facets | null | undefined,
  week: Facets | null | undefined,
  types: TypeDef[],
  lang: string,
): CardDue[] {
  const field = dueFieldOf(type);
  const lifecycle = lifecycleFieldOf(type);
  if (field === undefined || lifecycle === undefined) return [];
  const view = tableViewId(collection, type, types, lang);
  const hrefOf = (kind: 'overdue' | 'week'): string | undefined =>
    view === undefined ? undefined : listHref({ ...homeListState(collection.name, [], [{ kind, field: field.name }]), view });
  const out: CardDue[] = [];
  for (const [kind, facets] of [
    ['overdue', overdue],
    ['week', week],
  ] as const) {
    if (facets === null || facets === undefined) continue;
    const hits = openCount(facets, type, lifecycle);
    if (hits === null) continue;
    out.push({ kind, hits, href: hrefOf(kind) });
  }
  return out;
}

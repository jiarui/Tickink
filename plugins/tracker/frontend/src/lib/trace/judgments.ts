// 追溯里的判断：进展、未覆盖、阻塞。都是显示时按取回的数据算的，不写进文件。
// 看得见不需要声明，下判断需要：只沿类型文件里声明过的关系和取值算。纯逻辑，不认识 Svelte 和消息表。
import type { DocSummary, Facets, FieldDef, FieldFacet, FieldValue, TypeDef } from '../api/types';
import type { GroupData, TraceGroup } from './relations';

// 分布看哪个字段：类型里第一个枚举字段，比如任务的状态。没有就不画分布。
export function distributionOf(type: TypeDef | null): FieldDef | undefined {
  return type?.fields.find((field) => field.type === 'enum');
}

// 聚合结果里某个取值的计数。聚合是用“除这个维度以外的其余条件”算的，所以这里是“在这一组里、并且取这个值的篇数”。
export function countOf(facets: Facets | null, field: string, value: string): number {
  const facet = facets?.fields.find((item) => item.field === field);
  return facet?.values.find((item) => item.value === value)?.count ?? 0;
}

// 进展：做完的篇数和总篇数。只在第一个枚举字段声明了 done 时才有：取值是用户定义的，哪些算做完只有人知道；
// 没声明就只给各取值的分布，不算比例。
export function progressOf(target: TypeDef | null, data: GroupData): { done: number; total: number } | undefined {
  const field = distributionOf(target);
  const done = field?.done;
  if (field === undefined || done === undefined) return undefined;
  const counts = data.facets?.fields.find((item) => item.field === field.name);
  if (counts !== undefined && data.facets !== null) {
    const finished = counts.values
      .filter((item) => done.includes(item.value))
      .reduce((sum, item) => sum + item.count, 0);
    return { done: finished, total: data.facets.total };
  }
  // 没有聚合（取失败了，或者一页装不下又没取到）：一页装得下时按取回的文档算，装不下就不知道。
  if (data.items.length < data.total) return undefined;
  return { done: data.items.filter((item) => isDone(field, item.fields[field.name])).length, total: data.total };
}

function isDone(field: FieldDef, value: FieldValue | undefined): boolean {
  return typeof value === 'string' && (field.done ?? []).includes(value);
}

// 未覆盖：trace: derive 的下游是空的，比如一条任务都没有的需求。关系没有声明成 derive 时，空的下游只是空的。
export function isUncovered(group: TraceGroup, data: GroupData): boolean {
  return group.side === 'downstream' && group.field?.trace === 'derive' && data.total === 0;
}

// 阻塞：trace: depends 的上游里有没到 done 的，比如依赖里有一篇还在做。返回还没做完的篇数，0 是都不阻塞；
// 不是这种关系、或者目标的第一个枚举字段没有声明 done 时是 undefined，这时不判。
export function blockedOf(group: TraceGroup, target: TypeDef | null, data: GroupData): number | undefined {
  if (group.side !== 'upstream' || group.field?.trace !== 'depends') return undefined;
  const progress = progressOf(target, data);
  return progress === undefined ? undefined : progress.total - progress.done;
}

// 由取回的文档算出分布：取值按声明顺序排，没出现的也在；取值表之外的排在最后；没有值的算进 unset。
// 和引擎的聚合同一个形状，判断和面板不用分两条路。
export function facetsOf(items: DocSummary[], type: TypeDef | null): Facets | null {
  if (type === null) return null;
  const fields: FieldFacet[] = [];
  for (const field of type.fields) {
    if (field.type !== 'enum') continue;
    const counts = new Map<string, number>();
    let unset = 0;
    for (const doc of items) {
      const value = doc.fields[field.name];
      if (typeof value === 'string') counts.set(value, (counts.get(value) ?? 0) + 1);
      else unset += 1;
    }
    const values = field.values ?? [];
    // 取值按声明顺序排，没出现的也在，计数是 0。
    const declared = values.map((value) => ({ value, count: counts.get(value) ?? 0 }));
    const extra = [...counts]
      .filter(([value]) => !values.includes(value))
      .sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0))
      .map(([value, count]) => ({ value, count }));
    fields.push({ field: field.name, values: [...declared, ...extra], unset });
  }
  return { total: items.length, tags: [], fields };
}

// 几份聚合并成一份：按编号取时分了几批，或者一个类型有多个集合。有一份就按那一份算，全都没有才是 null。
export function mergeFacets(list: (Facets | null)[]): Facets | null {
  const have = list.filter((item): item is Facets => item !== null);
  if (have.length === 0) return null;
  const fields = new Map<string, FieldFacet>();
  for (const facets of have) {
    for (const facet of facets.fields) {
      const values = new Map((fields.get(facet.field)?.values ?? []).map((item) => [item.value, item.count]));
      for (const item of facet.values) values.set(item.value, (values.get(item.value) ?? 0) + item.count);
      fields.set(facet.field, {
        field: facet.field,
        values: [...values].map(([value, count]) => ({ value, count })),
        unset: (fields.get(facet.field)?.unset ?? 0) + facet.unset,
      });
    }
  }
  return { total: have.reduce((sum, item) => sum + item.total, 0), tags: [], fields: [...fields.values()] };
}

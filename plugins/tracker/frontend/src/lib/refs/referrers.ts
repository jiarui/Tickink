// 被引用：哪些集合的哪个字段指向当前这一篇。纯逻辑，不认识 Svelte 和消息表。
// 不加反向引用的接口：现有的列表查询和聚合拼得出来，ref 用 in.<字段>，refs 用 has.<字段>。
import type { Collection, Facets, FieldDef, FieldValue, TypeDef } from '../api/types';

export interface ReferrerGroup {
  collection: string;
  type: TypeDef;
  field: FieldDef;
}

// 写了 of 的引用字段，去它指向的类型的各个集合里找；没写 of 的只认文档自己所在的集合（它和文档同一个类型）。
export function referrerGroups(
  docType: string,
  docCollection: string,
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type'>[],
): ReferrerGroup[] {
  const out: ReferrerGroup[] = [];
  for (const type of types) {
    for (const field of type.fields) {
      if (field.type !== 'ref' && field.type !== 'refs') continue;
      if (field.of === undefined) {
        if (type.name === docType) out.push({ collection: docCollection, type, field });
        continue;
      }
      if (field.of !== docType) continue;
      for (const collection of collections) {
        if (collection.type === type.name) out.push({ collection: collection.name, type, field });
      }
    }
  }
  return out;
}

// 这一组要查的参数。单个引用是“等于”，引用列表是“含有”。
export function referrerParams(group: ReferrerGroup, id: string): URLSearchParams {
  const params = new URLSearchParams({ name: group.collection });
  params.set((group.field.type === 'refs' ? 'has.' : 'in.') + group.field.name, id);
  return params;
}

// 分布看哪个字段：目标类型里第一个枚举字段，比如任务的“状态”。没有就不画分布。
export function distributionOf(type: TypeDef): FieldDef | undefined {
  return type.fields.find((field) => field.type === 'enum');
}

// 聚合结果里某个取值的计数。聚合是用“除这个维度以外的其余条件”算的，所以这里是“引用了这一篇、并且取这个值的篇数”。
export function countOf(facets: Facets | null, field: string, value: string): number {
  const facet = facets?.fields.find((item) => item.field === field);
  return facet?.values.find((item) => item.value === value)?.count ?? 0;
}

export interface CreateTarget {
  type: TypeDef;
  collection: string;
  folder: string;
  // 草稿一打开就带着的那个引用。
  initial: Record<string, FieldValue>;
  // 文件夹还不存在、保存时才建：子项面板的“新建”用，它的文件夹以当前文档的编号命名。
  mkdir?: boolean;
}

// 面板里的“新建”：开一篇引用当前文档的草稿，保存才建。建在哪里沿用引用字段下拉框底部那条路的规则：
// 目标类型就是文档自己的类型时建在同一个集合、同一个子文件夹；否则那个类型只有一个集合时建在它的根目录，
// 有好几个集合又分不清该建在哪个时，不给。
export function referrerCreateTarget(
  group: ReferrerGroup,
  doc: { id: string; collection: string; folder: string },
  collections: Pick<Collection, 'name' | 'type'>[],
): CreateTarget | null {
  const names = collections.filter((item) => item.type === group.type.name).map((item) => item.name);
  const same = names.includes(doc.collection);
  if (!same && names.length !== 1) return null;
  return {
    type: group.type,
    collection: same ? doc.collection : names[0],
    folder: same ? doc.folder : '',
    initial: { [group.field.name]: group.field.type === 'refs' ? [doc.id] : doc.id },
  };
}

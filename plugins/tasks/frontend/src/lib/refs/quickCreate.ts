// 引用字段下拉框底部的“新建…”：新文档建在哪个集合、哪个文件夹，小窗里问哪些字段。纯逻辑，不认识消息表。
import type { Collection, FieldDef, TypeDef } from '../api/types';
import { collectionsOfType } from './titles';

// 下拉框里“新建…”那一项的值。编号里不会有控制字符，不会和候选值撞车。
export const createOptionValue = '\u0000create';

export interface QuickTarget {
  type: TypeDef;
  collection: string;
  folder: string;
  // 小窗里问的字段，按类型里的顺序。
  fields: FieldDef[];
}

// 小窗只问随手能填的：必填的非托管字段里字符串、枚举、数字、布尔、日期这几种，再加上所有的日期字段。
// 引用和列表不问，建好之后在文档里改。
export function quickCreateFields(type: TypeDef): FieldDef[] {
  const simple = new Set<FieldDef['type']>(['string', 'enum', 'number', 'boolean', 'date']);
  return type.fields.filter(
    (field) => field.managed === undefined && ((field.required && simple.has(field.type)) || field.type === 'date'),
  );
}

// 写了 of 的引用字段指向那个类型，没写 of 的就是文档自己的类型。
// 文档所在的集合属于这个类型时，新文档建在它里面、同一个子文件夹；否则建在这个类型的第一个集合的根目录。
// 目标类型不存在、没有集合，或者有小窗问不到的必填字段（建出来会被引擎拒绝）时返回 null，下拉框里不出这一项。
export function quickCreateTarget(
  field: FieldDef,
  doc: { collection: string; folder: string; type: TypeDef },
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type'>[],
): QuickTarget | null {
  if (field.type !== 'ref') return null;
  const type = field.of === undefined ? doc.type : types.find((item) => item.name === field.of);
  if (type === undefined) return null;
  const names = collectionsOfType(collections, type.name);
  if (names.length === 0) return null;

  const fields = quickCreateFields(type);
  const askable = type.fields.every((item) => !item.required || item.managed !== undefined || fields.includes(item));
  if (!askable) return null;

  const same = names.includes(doc.collection);
  return { type, collection: same ? doc.collection : names[0], folder: same ? doc.folder : '', fields };
}

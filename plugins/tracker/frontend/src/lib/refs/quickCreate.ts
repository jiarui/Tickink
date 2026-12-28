// 引用字段下拉框底部的“新建…”：新文档建在哪个集合、哪个文件夹，表单里问哪些字段。纯逻辑，不认识消息表。
// 建好之后不打开它，所以是一个点了“创建”才建的表单；建好要打开的那几种新建开的是草稿（lib/state/draft.ts）。
import type { Collection, FieldDef, FieldValue, TypeDef } from '../api/types';
import { formFields, placeholderFields } from '../state/create';
import { collectionsOfType } from './titles';

// 下拉框里“新建…”那一项的值。编号里不会有控制字符，不会和候选值撞车。
export const createOptionValue = '\u0000create';

export interface QuickTarget {
  type: TypeDef;
  collection: string;
  folder: string;
  // 表单里问的字段（lib/state/create.ts 的 formFields）。
  fields: FieldDef[];
  // 表单不问、但还缺值的必填字段先填的占位值。建的时候要带上，不然引擎会拒绝这篇缺必填字段的文档。
  placeholders: Record<string, FieldValue>;
}

// 写了 of 的引用字段指向那个类型，没写 of 的就是文档自己的类型。
// 文档所在的集合属于这个类型时，新文档建在它里面、同一个子文件夹；否则这个类型只有一个集合时建在它的根目录。
// 目标类型不存在、没有集合时不给“新建…”。表单是空的也不给：它只会建出一篇占位的文档，而建好之后并不打开它。
export function quickCreateTarget(
  field: FieldDef,
  doc: { collection: string; folder: string; type: TypeDef },
  types: TypeDef[],
  collections: Pick<Collection, 'name' | 'type'>[],
  lang: string,
): QuickTarget | null {
  if (field.type !== 'ref') return null;
  // 指向好几个类型的分不清该建成哪一个：不给“新建…”。
  const type =
    field.of === undefined
      ? doc.type
      : field.of.length === 1
        ? (types.find((item) => item.name === field.of?.[0]) ?? null)
        : null;
  if (type === null) return null;
  const names = collectionsOfType(collections, type.name);
  const same = names.includes(doc.collection);
  // 好几个集合都是这个类型、当前集合又不在其中时，分不清该建在哪个：不到那个集合的页面上去建，就不给。
  if (!same && names.length !== 1) return null;

  const fields = formFields(type, {}, lang);
  if (fields.length === 0) return null;
  return {
    type,
    collection: same ? doc.collection : names[0],
    folder: same ? doc.folder : '',
    fields,
    placeholders: placeholderFields(type, {}, lang),
  };
}

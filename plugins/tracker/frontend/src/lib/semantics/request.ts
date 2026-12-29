// 投影请求的清单：按类型声明收集语义要用的字段和关系，前端不写死业务字段名。
// 字段收：启用了 trace/v1 的类型上的全部枚举字段（生命周期、done，和判断句里可能点名的）、全部引用字段（边要它们，
// 无来源和锚点还要原始值）、判断字段、独立性声明比的 by（在本类型上）和 from（在被指向的类型上）。一个类型一样都没有时
// 也要它的文档：它是被指向的目标，到了没到、没被指向的名单和导出都要数到它。
// 关系收：这些类型上声明的全部 ref/refs 字段。正文链接不进语义，不在这里要。

import type { TypeDef } from '../api/types';
import type { ProjectionRequest } from './projection';
import { readDeclarations } from './declare';

export function projectionRequestOf(types: TypeDef[]): ProjectionRequest {
  const decl = readDeclarations(types);
  const fieldsOf = new Map<string, Set<string>>();
  const relations: string[] = [];
  for (const type of decl.byName.values()) {
    if (!type.enabled) continue;
    const fields = new Set<string>();
    const add = (name: string | undefined): void => {
      if (name !== undefined) fields.add(name);
    };
    for (const item of type.fields) {
      if (item.field.type === 'enum' || item.field.type === 'ref' || item.field.type === 'refs' || item.judgment) add(item.field.name);
      if (item.independent !== undefined) add(item.independent.by);
      if (item.field.type === 'ref' || item.field.type === 'refs') relations.push(`${type.def.name}.${item.field.name}`);
    }
    fieldsOf.set(type.def.name, fields);
  }
  // from 是被指向的那几篇自己的字段（比如被评审那一篇的作者），加在那些类型上，不加在声明它的这一类上。
  // 被指向的类型没启用时它的文档不在投影里，没有可比的，也不向引擎要一个它可能没有的字段。
  for (const type of decl.byName.values()) {
    if (!type.enabled) continue;
    for (const item of type.fields) {
      if (item.independent === undefined) continue;
      for (const target of item.expectedTypes) fieldsOf.get(target)?.add(item.independent.from);
    }
  }
  return {
    types: Object.fromEntries([...fieldsOf].map(([name, fields]) => [name, [...fields]])),
    relations,
  };
}

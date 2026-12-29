// 投影请求的清单：按类型声明收集语义要用的字段和关系，前端不写死业务字段名。
// 字段收：启用了 trace/v1 的类型上的全部枚举字段（生命周期、done，和判断句里可能点名的）、全部引用字段（边要它们，
// 无来源和锚点还要原始值）、判断字段、独立性声明比的两个字段。一个类型一样都没有时也要它的文档：它是被指向的目标，
// 到了没到、没被指向的名单和导出都要数到它。
// 关系收：这些类型上声明的全部 ref/refs 字段。正文链接不进语义，不在这里要。

import type { TypeDef } from '../api/types';
import type { ProjectionRequest } from './projection';
import { readDeclarations } from './declare';

export function projectionRequestOf(types: TypeDef[]): ProjectionRequest {
  const decl = readDeclarations(types);
  const request: ProjectionRequest = { types: {}, relations: [] };
  for (const type of decl.byName.values()) {
    if (!type.enabled) continue;
    const fields = new Set<string>();
    const add = (name: string | undefined): void => {
      if (name !== undefined) fields.add(name);
    };
    for (const item of type.fields) {
      if (item.field.type === 'enum' || item.field.type === 'ref' || item.field.type === 'refs' || item.judgment) add(item.field.name);
      if (item.independent !== undefined) {
        add(item.independent.by);
        add(item.independent.from);
      }
      if (item.field.type === 'ref' || item.field.type === 'refs') request.relations.push(`${type.def.name}.${item.field.name}`);
    }
    request.types[type.def.name] = [...fields];
  }
  return request;
}

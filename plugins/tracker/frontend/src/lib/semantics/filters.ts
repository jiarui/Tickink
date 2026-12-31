// 一个集合能加哪些按判断的筛选：把落在它这一边的条件列出来，给筛选条的“按判断筛选”分组用。
// 只读类型声明，口径和 evaluate 的 filterTargets、组头徽章、矩阵顶上的清单一致：只看启用了 trace/v1 的类型，
// 关系两头都启用才算。纯逻辑，不认识 Svelte 和消息表。

import type { TypeDef } from '../api/types';
import type { SemanticCondition, SemanticKind } from '../state/listState';
import { type Declarations, type FieldDecl, readDeclarations } from './declare';

function usable(decl: Declarations, field: FieldDecl): boolean {
  return field.expectedTypes.every((name) => decl.byName.get(name)?.enabled === true);
}

// 筛选条上的顺序：落在当前类型的文档上的在前，别的关系指过来的在后；同一类里跟着字段和类型的声明顺序。
export function judgedFiltersOf(types: TypeDef[], collectionType: string): SemanticCondition[] {
  const decl = readDeclarations(types);
  const own = decl.byName.get(collectionType);
  if (own === undefined || !own.enabled) return [];
  const out: SemanticCondition[] = [];
  const add = (kind: SemanticKind, target: string): void => {
    if (!out.some((item) => item.kind === kind && item.target === target)) out.push({ kind, target });
  };
  // 自己这一头（持有方是这个类型的文档）：字段在它自己身上。
  for (const field of own.refFields) {
    if (!usable(decl, field)) continue;
    const relation = `${own.def.name}.${field.field.name}`;
    if (field.trace === 'derive') add('unsourced', relation);
    if (field.trace === 'depends') {
      // 阻塞和组头的徽章同一个口径：只指向一种类型、而且那一种写了 done 才判；混杂的组不下判断。
      const done = field.expectedTypes.length === 1 ? decl.byName.get(field.expectedTypes[0])?.lifecycle?.done : undefined;
      if (done !== undefined) add('blocked', relation);
      if (field.expectedTypes.includes(own.def.name)) add('cycle', relation);
    }
    if (field.independent !== undefined) add('overlap', relation);
  }
  if (own.judgment !== undefined) add('unmet', own.def.name);
  // 别的关系指过来的：落点是被指向的那一头，也就是这个集合的类型。
  for (const holder of decl.byName.values()) {
    if (!holder.enabled) continue;
    for (const field of holder.refFields) {
      if (!field.expectedTypes.includes(own.def.name) || !usable(decl, field)) continue;
      const relation = `${holder.def.name}.${field.field.name}`;
      if (field.trace === 'derive') add('unreferenced', relation);
      if (holder.judgment !== undefined) add('unreached', relation);
      if (field.trace === 'affects' && holder.lifecycle?.done !== undefined) add('pending', relation);
    }
  }
  return out;
}

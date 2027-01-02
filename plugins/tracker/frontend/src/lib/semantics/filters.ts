// 一个集合能加哪些按结论的筛选：把落在它这一边的条件列出来，给筛选条的“按结论筛选”分组用。
// 只读类型声明，口径和组头徽章、矩阵顶上的清单一致：只看启用了 trace/v1 的类型，关系两头都启用才算。
// 纯逻辑，不认识 Svelte 和消息表。

import type { TypeDef } from '../api/types';
import type { SemanticCondition, SemanticKind } from '../state/listState';
import { type Declarations, type FieldDecl, isRefField, readDeclarations } from './declare';

function usable(decl: Declarations, field: FieldDecl): boolean {
  return field.expectedTypes.every((name) => decl.byName.get(name)?.enabled === true);
}

// 八种语义条件各落在哪些类型的文档上：unreferenced、unreached、pending 落在关系的被指向方，其余落在持有方自己。
// 前提不满足时是空的。evaluate 的 filterTargets、列表拿它核对条件是不是冲着这个集合的类型来的、交接链接算去处，
// 用的都是这一份。
export function semanticTargets(decl: Declarations, kind: SemanticKind, target: string): string[] {
  const dot = target.indexOf('.');
  const holder = decl.byName.get(dot === -1 ? target : target.slice(0, dot));
  if (holder === undefined || !holder.enabled) return [];
  if (kind === 'unmet') return holder.judgment === undefined ? [] : [holder.def.name];
  const fieldName = dot === -1 ? '' : target.slice(dot + 1);
  const field = holder.fields.find((item) => item.field.name === fieldName);
  if (field === undefined || !isRefField(field.field)) return [];
  // 无来源只看持有方自己写了字段没有，关系另一头没启用也算。
  if (kind === 'unsourced') return [holder.def.name];
  if (!usable(decl, field)) return [];
  if (kind === 'blocked') {
    // 落在持有方：depends 只指向一种类型（混杂的组不下判断）、而且那一种写了 done，才谈得上阻塞。
    const judgeable =
      field.trace === 'depends' &&
      field.expectedTypes.length === 1 &&
      decl.byName.get(field.expectedTypes[0])?.lifecycle?.done !== undefined;
    return judgeable ? [holder.def.name] : [];
  }
  if (kind === 'cycle') {
    // 落在持有方：只有 depends 而且指回持有方自己的类型才可能成环。
    return field.trace === 'depends' && field.expectedTypes.includes(holder.def.name) ? [holder.def.name] : [];
  }
  if (kind === 'overlap') return field.independent === undefined ? [] : [holder.def.name];
  if (kind === 'pending') {
    // 落在被指向的那一头：关系得是 affects，持有方要有写了 done 的生命周期字段。
    const judgeable = field.trace === 'affects' && holder.lifecycle?.done !== undefined;
    return judgeable ? [...field.expectedTypes] : [];
  }
  if (kind === 'unreached' && holder.judgment === undefined) return [];
  return field.expectedTypes;
}

// 同上，直接从类型声明读。
export function semanticTargetsOf(kind: SemanticKind, target: string, types: TypeDef[]): string[] {
  return semanticTargets(readDeclarations(types), kind, target);
}

// 筛选条上的顺序：落在当前类型的文档上的在前，别的关系指过来的在后；同一类里跟着字段和类型的声明顺序。
// collectionType 是 null 时是全库的范围：每个启用了 trace/v1 的类型各按这个顺序列一遍，合起来去重。
export function judgedFiltersOf(types: TypeDef[], collectionType: string | null): SemanticCondition[] {
  const decl = readDeclarations(types);
  const enabled = [...decl.byName.values()].filter((entry) => entry.enabled);
  const ownTypes = collectionType === null ? enabled : enabled.filter((entry) => entry.def.name === collectionType);
  const out: SemanticCondition[] = [];
  const add = (kind: SemanticKind, target: string): void => {
    if (!out.some((item) => item.kind === kind && item.target === target)) out.push({ kind, target });
  };
  for (const own of ownTypes) {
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
  }
  return out;
}

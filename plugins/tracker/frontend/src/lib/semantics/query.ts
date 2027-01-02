// 列表的语义条件怎么变成查询：每个条件在本轮的语义结果上算出一个编号集，各条件求交，作为一个 ids 发给引擎。
// 四种条件都不报错：前提不满足的算出空集，冲着别的类型去的条件让列表直接空着。纯逻辑，不认识 Svelte、DOM 和接口。

import type { SemanticCondition } from '../state/listState';
import type { Semantics } from './evaluate';

// 一条冲着别的类型的文档去的条件：它的落点类型里没有当前集合的类型。全库的范围（collectionType 是 null）上没有这回事，
// 编号集来自哪里就列哪里。
export interface ElsewhereCondition {
  condition: SemanticCondition;
  // 这条条件筛的是哪些类型的文档，空时是前提不满足、哪里都落不了。
  types: string[];
}

export interface SemanticQuery {
  // 随查询发出去的编号集。undefined 是没有语义条件：不按编号过滤，照常走地址栏参数的接口；null 是语义结论还没到：
  // 调用处先不发查询（lib/api/queries 的 fetchDocs 见到它给空页）；数组是算出来的，空集就是空数组（引擎见到 ids
  // 这个键就按它过滤，空数组一篇都不列）。
  ids: string[] | null | undefined;
  // 冲着别的类型去的条件。有它时列表本地给空页，不发查询；文字和去处的材料在这里。
  elsewhere: ElsewhereCondition[];
}

export const semanticPending: SemanticQuery = { ids: null, elsewhere: [] };

export function semanticQuery(
  semantics: Semantics | null,
  conditions: readonly SemanticCondition[],
  collectionType: string | null,
): SemanticQuery {
  if (conditions.length === 0) return { ids: undefined, elsewhere: [] };
  if (semantics === null) return semanticPending;
  const elsewhere: ElsewhereCondition[] = [];
  for (const condition of conditions) {
    const types = semantics.filterTargets(condition.kind, condition.target);
    if (collectionType !== null && types.length > 0 && types.indexOf(collectionType) === -1) elsewhere.push({ condition, types });
  }
  if (elsewhere.length > 0) return { ids: [], elsewhere };
  let ids: string[] | undefined;
  for (const condition of conditions) {
    const set = semantics.filterSet(condition.kind, condition.target);
    if (ids === undefined) {
      ids = [...set];
      continue;
    }
    const keep = new Set(set);
    ids = ids.filter((id) => keep.has(id));
  }
  return { ids: ids ?? [], elsewhere };
}

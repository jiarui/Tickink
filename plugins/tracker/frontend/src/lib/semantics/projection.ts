// 投影接口（POST /api/projection）的形状：一次取齐语义要用的字段值和原始边。不分页，只取声明需要的字段，
// 给纯语义计算和行号定位用，不替代界面上的列表摘要——所以这里没有 rev、子文件夹和可编辑性。
// 值用和文档摘要相同的 FieldValue；引用连没连上、连到谁一律看 relations 里的边，语义层不自己解析编号。

import type { FieldValue } from '../api/types';

export interface ProjectionRequest {
  // 类型 → 要取的字段名。清单由声明收集器按类型文件算出来，调用处不写死字段名。
  types: Record<string, string[]>;
  // 关系写成“<类型>.<字段>”，只收 ref 和 refs 字段。
  relations: string[];
}

export interface ProjectionDoc {
  id: string;
  // 相对知识库根的路径，报文档上的语义问题时作文件名。
  path: string;
  // 没有编号的文档是空串。
  number: string;
  type: string;
  collection: string;
  // 只含请求的字段。请求了而文件里没写的给 null，不省略键。
  fields: Record<string, FieldValue>;
  // 请求的字段在 frontmatter 里的行号，从 1 数。文件里没有这个键时这一项不出现。
  fieldLines: Record<string, number>;
}

export interface ProjectionRelation {
  relation: string;
  // [持有方的 id, 被指向方的 id]。是全部解析成功的边，作废的两端也在里面：排除作废是语义层的事。
  // 同一对只出现一次。
  edges: [string, string][];
}

export interface Projection {
  docs: ProjectionDoc[];
  relations: ProjectionRelation[];
  // 引擎这份快照的投影版本令牌，不透明（形如 <epoch>:<序号>），原样存着下次请求作 since 带回去。
  // 老引擎不给，按整份处理。
  version?: string;
  // 增量：docs 只有变化了的文档（顺序照整份里的位置，id 不变），每条关系只有持有方变化了的边。
  // 增量只来自换入（保存、重扫发现已有文档改了）：没有没了的文档，没变的持有方的边也不会变。
  delta?: boolean;
}

export interface MergedDelta {
  projection: Projection;
  // 合进去之后和原来是不是不一样：变化了的文档和它们的边逐项比过，全都没动就是 false，结论可以沿用。
  changed: boolean;
}

// 两份投影里的值（字段值、行号、类型声明）按形状比：只有标量、字符串列表和对象。
export function sameValue(one: unknown, two: unknown): boolean {
  if (one === two) return true;
  if (typeof one !== typeof two || one === null || two === null) return false;
  if (Array.isArray(one) || Array.isArray(two)) {
    if (!Array.isArray(one) || !Array.isArray(two) || one.length !== two.length) return false;
    return one.every((item, at) => sameValue(item, two[at]));
  }
  if (typeof one === 'object') {
    const a = one as Record<string, unknown>;
    const b = two as Record<string, unknown>;
    const keys = Object.keys(a);
    if (keys.length !== Object.keys(b).length) return false;
    return keys.every((key) => key in b && sameValue(a[key], b[key]));
  }
  return false;
}

function sameDoc(one: ProjectionDoc, two: ProjectionDoc): boolean {
  return (
    one.type === two.type &&
    one.collection === two.collection &&
    one.path === two.path &&
    one.number === two.number &&
    sameValue(one.fields, two.fields) &&
    sameValue(one.fieldLines, two.fieldLines)
  );
}

function sameEdges(one: [string, string][], two: [string, string][]): boolean {
  return one.length === two.length && one.every((edge, at) => edge[0] === two[at][0] && edge[1] === two[at][1]);
}

// 把一份增量合进手里那份：文档按 id 在原位置换掉；每条关系里持有方变化了的旧边去掉再并入新边，
// 边按持有方在 docs 里的位置归位，合出来的顺序和引擎整份给的一样（两边各自都是那个顺序的子序列），
// 之后哪一轮取到整份，比起来才是“没变”。
// 增量里的文档不在手里那份里、或者两边关系的清单对不上，是引擎和这边对不上（请求清单变了、版本号错了），
// 合不了就给 null，调用方改取整份。
export function applyDelta(whole: Projection, delta: Projection): MergedDelta | null {
  const positionOf = new Map<string, number>(whole.docs.map((doc, at) => [doc.id, at]));
  const docs = whole.docs.slice();
  const changed = new Set<string>();
  let changedAny = false;
  for (const doc of delta.docs) {
    const at = positionOf.get(doc.id);
    if (at === undefined) return null;
    changed.add(doc.id);
    if (!sameDoc(docs[at], doc)) {
      docs[at] = doc;
      changedAny = true;
    }
  }
  if (delta.relations.length !== whole.relations.length) return null;
  const relations: ProjectionRelation[] = [];
  for (const item of delta.relations) {
    const old = whole.relations.find((relation) => relation.relation === item.relation);
    if (old === undefined) return null;
    const kept: [string, string][] = [];
    const replaced: [string, string][] = [];
    for (const edge of old.edges) (changed.has(edge[0]) ? replaced : kept).push(edge);
    // 增量里的边只能属于这次换进来的文档。混进了别的持有方的边，就是两边的清单对不上：并进去会和留下的旧边重复，
    // 宁可回退整份。
    if (item.edges.some((edge) => !changed.has(edge[0]))) return null;
    if (!sameEdges(replaced, item.edges)) changedAny = true;
    const edges: [string, string][] = [];
    let keptAt = 0;
    let newAt = 0;
    while (keptAt < kept.length || newAt < item.edges.length) {
      const takeNew = newAt < item.edges.length &&
        (keptAt >= kept.length || positionOf.get(kept[keptAt][0])! > positionOf.get(item.edges[newAt][0])!);
      edges.push(takeNew ? item.edges[newAt++] : kept[keptAt++]);
    }
    relations.push({ relation: item.relation, edges });
  }
  return { projection: { docs, relations, version: delta.version }, changed: changedAny };
}

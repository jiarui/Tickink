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
}

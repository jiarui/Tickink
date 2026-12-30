// 挑出类型声明的小节给编辑器：哪些栏是声明的、删不掉、写了才进文件。纯逻辑，不认识界面和消息表。
//
// 一个类型的几种文档可以各有各的小节，比如按种类分的几份计划，内容差别很大，共用一套空栏没有用。按取值的那一份
// 写在类型文件里引擎不认识的键 sectionsBy 里，原样透传进来，由这里挑。挑不出来（没写、写错了、这一篇还没选取值）
// 就用通用的那一份：写错了只是不生效，不报，同新建的三个提示。

import type { ExtensionValue, FieldValue, TypeDef } from '../api/types';

type Declaring = Pick<TypeDef, 'sections' | 'fields' | 'extensions'>;

export function declaredSections(
  type: Declaring | null | undefined,
  fields: Record<string, FieldValue | undefined>,
): readonly string[] {
  const fallback: readonly string[] = type?.sections ?? [];
  const spec = type?.extensions?.sectionsBy;
  if (!isRecord(spec)) return fallback;
  const name = spec.field;
  if (typeof name !== 'string') return fallback;
  const field = type?.fields.find((item) => item.name === name);
  // 只认枚举字段：取值有限，小节按取值列出来才对得上。
  if (field === undefined || field.type !== 'enum') return fallback;
  const value = fields[field.name];
  if (typeof value !== 'string') return fallback;
  const listed = isRecord(spec.values) ? spec.values[value] : undefined;
  if (!Array.isArray(listed)) return fallback;
  return listed.filter((item): item is string => typeof item === 'string');
}

function isRecord(value: ExtensionValue | undefined): value is { [key: string]: ExtensionValue } {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

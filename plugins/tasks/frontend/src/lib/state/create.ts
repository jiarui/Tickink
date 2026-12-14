// 新建文档之前要先问什么。纯逻辑，不认识消息表：占位文字由调用方给。
import type { FieldDef, FieldValue, TypeDef } from '../api/types';

// 还缺值的必填字段：类型要求必填，新建时既没给值，也没有默认值可用。托管字段由引擎在写入时补，不算。
function lacksValue(field: FieldDef, initial: Record<string, FieldValue>): boolean {
  return field.required && field.managed === undefined && field.default === undefined && !(field.name in initial);
}

// 新建之前要不要先弹小窗。引擎不接受缺必填字段的文档：缺的字段里有字符串以外的（没有默认值的枚举、
// 日期、引用……）就得先问齐，它们没有能随手填的占位值。只缺字符串（多半就一个标题）就不用问，
// 直接建，占位值见 placeholderFields。
export function needsPrompt(type: TypeDef | null, initial: Record<string, FieldValue>): boolean {
  return (type?.fields ?? []).some((field) => lacksValue(field, initial) && field.type !== 'string');
}

// 给还缺值的必填字符串字段一个占位值。文档建出来就在弹窗里改：焦点已经在这个字段上，打字就替换掉。
export function placeholderFields(
  type: TypeDef | null,
  initial: Record<string, FieldValue>,
  placeholder: string,
): Record<string, FieldValue> {
  const out: Record<string, FieldValue> = {};
  for (const field of type?.fields ?? []) {
    if (lacksValue(field, initial) && field.type === 'string') out[field.name] = placeholder;
  }
  return out;
}

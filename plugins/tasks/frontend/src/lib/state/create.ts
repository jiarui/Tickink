// 新建之前先问什么、缺的值先填什么。纯逻辑，不认识消息表。
//
// 每一条都对得到类型文件里的一行声明，这里不按字段的种类猜：没声明 ask 的不问，没声明 placeholder 的不占位，
// 没声明 focus 的不动焦点。声明得不合适的类型，退路是新建的表单，再往后是直接改文件。
import type { FieldDef, FieldValue, TypeDef } from '../api/types';

// 还缺值的必填字段：类型要求必填，新建时既没给值，也没有默认值或占位值可用。托管字段由引擎在写入时补，不算。
export function lacksValue(field: FieldDef, initial: Record<string, FieldValue>): boolean {
  return (
    field.required &&
    field.managed === undefined &&
    field.default === undefined &&
    field.placeholder === undefined &&
    !(field.name in initial)
  );
}

// 集合页点了就建，还是先弹表单：有还缺值的必填字段才弹。引擎不接受缺必填字段的文档，而这些字段没有能先填上的值。
export function needsForm(type: TypeDef | null, initial: Record<string, FieldValue>): boolean {
  return (type?.fields ?? []).some((field) => lacksValue(field, initial));
}

// 新建的表单问哪些字段，按类型里的顺序：声明了 ask 的，加上还缺值的必填字段。
// 后一半是从 required 推出来的，不是另加的规则：表单不把它们问齐，建出来的文档会被引擎拒绝。
// 集合页和引用字段下拉框底部的“新建…”用的是同一份。
export function formFields(type: TypeDef | null, initial: Record<string, FieldValue>): FieldDef[] {
  return (type?.fields ?? []).filter(
    (field) => field.managed === undefined && (field.ask === true || lacksValue(field, initial)),
  );
}

// 直接新建时缺的必填字段先填什么：字段自己声明的占位值。有默认值的轮不到它，引擎会填默认值。
export function placeholderFields(type: TypeDef | null, initial: Record<string, FieldValue>): Record<string, FieldValue> {
  const out: Record<string, FieldValue> = {};
  for (const field of type?.fields ?? []) {
    if (field.required && field.managed === undefined && field.default === undefined && !(field.name in initial)) {
      if (field.placeholder !== undefined) out[field.name] = field.placeholder;
    }
  }
  return out;
}

// 直接新建之后焦点落在哪个字段上：类型里声明了 focus 的那一个。打字就替换掉占位值。
export function focusFieldOf(type: TypeDef | null): string | null {
  return type?.fields.find((field) => field.focus === true && field.managed === undefined)?.name ?? null;
}

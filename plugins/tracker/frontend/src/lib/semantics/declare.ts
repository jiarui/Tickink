// trace/v1 的声明：类型文件里哪些类型启用了语义、各字段上写了什么、写得对不对。纯逻辑，不认识 Svelte 和消息表。
// 读声明一律先看类型有没有写 semantics: trace/v1：没写（或者写了别的版本名）就不启用，字段上的语义键当没写，
// 也不按它们猜着启用。校验和读取共用同几条判断：写错的声明只是警告、当作没写，字段照常可用。
// 行号取 extensionLines：语义问题要报到 types/x.yaml 的具体一行。

import type { ExtensionValue, FieldDef, Issue, TypeDef } from '../api/types';

export const kTraceV1 = 'trace/v1';

// 追溯里一条关系算哪一种：derive 是持有方落实被指向方（任务实现需求），depends 是持有方等被指向方
// （任务依赖任务），affects 是持有方作用于被指向方（问题报告指出需求的缺陷）。不写就是有向的关系，不下判断。
export type TraceKind = 'derive' | 'depends' | 'affects';

// 独立性声明：持有方的 by 字段和被指向方的 from 字段不该有一样的值（评审人不该是作者）。
export interface Independence {
  by: string;
  from: string;
}

export function isEnabled(type: TypeDef | null | undefined): boolean {
  return type?.extensions?.semantics === kTraceV1;
}

// 一个扩展键的值：没写、或者键后没写值（读成 null）都当没写。
function extensionOf(field: FieldDef, key: string): ExtensionValue | undefined {
  const value = field.extensions?.[key];
  return value === null || value === undefined ? undefined : value;
}

function lineOf(lines: Record<string, number> | undefined, key: string): number {
  return lines?.[key] ?? 0;
}

// 引用字段：单个的 ref 和列表的 refs。
export function isRefField(field: FieldDef): boolean {
  return field.type === 'ref' || field.type === 'refs';
}

// 小写标识符：小写字母开头，其余是小写字母、数字、下划线。类型名、字段名、枚举取值和判断句里的名字都是它。
const identifier = /^[a-z][a-z0-9_]*$/;

function isText(field: FieldDef | undefined): boolean {
  return field !== undefined && (field.type === 'string' || field.type === 'strings');
}

// 一个字段的期望类型：写了 of 是它，没写或者写错了（类型上已经报过 TYPE_FIELD_OF_INVALID）是字段所在的类型自己。
export function expectedTypesOf(holder: TypeDef, field: FieldDef): string[] {
  if (isRefField(field) && field.of !== undefined && field.of.length > 0 && !ofIsReported(holder, field.name)) return field.of;
  return [holder.name];
}

function ofIsReported(type: TypeDef, field: string): boolean {
  return type.issues.some((issue) => issue.code === 'TYPE_FIELD_OF_INVALID' && issue.params.field === field);
}

type Parsed<T> = { readonly state: 'absent' } | { readonly state: 'valid'; readonly value: T } | { readonly state: 'invalid' };

const absent: Parsed<never> = { state: 'absent' };

// 引用字段上的 trace：三个业务取值之一才算写对。
function traceOf(type: TypeDef, field: FieldDef): Parsed<TraceKind> {
  const value = extensionOf(field, 'trace');
  if (value === undefined || !isEnabled(type)) return absent;
  if (!isRefField(field)) return { state: 'invalid' };
  if (value === 'derive' || value === 'depends' || value === 'affects') return { state: 'valid', value };
  return { state: 'invalid' };
}

// 枚举字段的 done 或者 dropped：这个字段取值表的一个子集，重复的只算一次。取值表自己有问题时不查：
// 那个错误已经报过，这里也判不了取值在不在表里，当作没写。
function terminalOf(type: TypeDef, field: FieldDef, key: 'done' | 'dropped'): Parsed<string[]> {
  const value = extensionOf(field, key);
  if (value === undefined || !isEnabled(type)) return absent;
  if (field.type !== 'enum') return { state: 'invalid' };
  if (field.values === undefined || field.values.length === 0) return absent;
  if (!Array.isArray(value)) return { state: 'invalid' };
  const listed: string[] = [];
  let usable = true;
  for (const item of value) {
    const known = typeof item === 'string' && field.values.includes(item);
    if (known && !listed.includes(item)) listed.push(item);
    if (!known) usable = false;
  }
  return usable ? { state: 'valid', value: listed } : { state: 'invalid' };
}

function terminalDetail(field: FieldDef, key: 'done' | 'dropped'): string {
  if (field.type !== 'enum') return `'${key}' only belongs on enum fields`;
  const value = extensionOf(field, key);
  if (!Array.isArray(value)) return `'${key}' must be a list of this field's values`;
  const unknown = value.find((item) => !(typeof item === 'string' && field.values?.includes(item)));
  return `'${key}' lists a value that is not one of this field's values${unknown !== undefined ? `: ${String(unknown)}` : ''}`;
}

// 判断字段的标记：布尔 true，而且字段是 string。写在别的种类的字段上、或者值不是布尔，都是写错。
function judgmentOf(type: TypeDef, field: FieldDef): Parsed<true> {
  const value = extensionOf(field, 'judgment');
  if (value === undefined || !isEnabled(type)) return absent;
  if (field.type !== 'string') return { state: 'invalid' };
  if (typeof value !== 'boolean') return { state: 'invalid' };
  return value ? { state: 'valid', value: true } : absent;
}

// 独立性声明的形状：引用字段上，{by: <字段>, from: <字段>}，两个都是标识符。两个字段是不是真的字段要到
// 全部类型读齐了才判得准，留给 readType 的调用处。
function independentOf(type: TypeDef, field: FieldDef): Parsed<Independence> {
  const value = extensionOf(field, 'independent');
  if (value === undefined || !isEnabled(type)) return absent;
  if (!isRefField(field) || typeof value !== 'object' || Array.isArray(value) || value === null) return { state: 'invalid' };
  const by = value.by;
  const from = value.from;
  if (typeof by !== 'string' || typeof from !== 'string' || !identifier.test(by) || !identifier.test(from)) {
    return { state: 'invalid' };
  }
  return { state: 'valid', value: { by, from } };
}

// 一个字段读完声明后的样子。可选的各项都是“没写或者写错了，当没写”。
export interface FieldDecl {
  readonly field: FieldDef;
  trace?: TraceKind;
  done?: string[];
  dropped?: string[];
  // 是这个类型里有效的判断字段（整类只有一个时才由它下判断）。
  judgment: boolean;
  independent?: Independence;
  // 引用字段的期望类型。
  readonly expectedTypes: string[];
}

export interface TypeDecl {
  readonly def: TypeDef;
  readonly enabled: boolean;
  // 按声明的顺序。
  readonly fields: FieldDecl[];
  // 生命周期字段：推出来的，不用声明。写了 dropped 的那个枚举字段就是；没人写 dropped 时是唯一写了 done 的那个；
  // 都没写时是仅有的那个枚举字段。好几个枚举字段又都没写时推不出来。一个类型至多一个。
  lifecycle?: FieldDecl;
  // 唯一有效的判断字段；多于一个时整类不下判断，不按顺序取第一个。
  judgment?: FieldDecl;
  // 写了 done 的枚举字段，进展按它们各算一份。
  readonly progress: FieldDecl[];
  readonly refFields: FieldDecl[];
}

export interface Declarations {
  readonly types: TypeDef[];
  readonly byName: Map<string, TypeDecl>;
  // 类型声明上的语义问题，带类型文件的路径和行号。全是警告。
  readonly issues: Issue[];
}

function warning(file: string, line: number, code: string, detail: string, params: Record<string, string> = {}): Issue {
  return { severity: 'warning', file, line, code, params, detail };
}

// 读一个类型的声明，顺手校验。lookup 给别的类型的定义：没有它时独立性声明的交叉检查做不了，只看形状。
function readType(def: TypeDef, lookup: (name: string) => TypeDef | undefined): { decl: TypeDecl; issues: Issue[] } {
  const issues: Issue[] = [];
  const file = def.file ?? '';
  const enabled = isEnabled(def);
  const fieldOf = (name: string): FieldDef | undefined => def.fields.find((item) => item.name === name);

  // 没声明 semantics 的类型上写了语义键：提醒一声，但不按这些键猜着启用。一条提醒指到第一个写了的键。
  if (!enabled) {
    const semanticKeys = ['trace', 'done', 'dropped', 'independent', 'judgment'];
    const offending = def.fields.filter((field) => semanticKeys.some((key) => extensionOf(field, key) !== undefined));
    if (offending.length > 0) {
      const first = offending[0];
      const key = semanticKeys.find((item) => extensionOf(first, item) !== undefined) ?? '';
      // 写了别的版本名时指到那一行；没写时指到第一个写了语义键的地方，比行号 0 有用。
      issues.push(
        warning(
          file,
          def.extensionLines?.semantics ?? lineOf(first.extensionLines, key),
          'TYPE_SEMANTICS_MISSING',
          "type '" + def.name + "' has semantic keys but no 'semantics: trace/v1'; they are ignored",
          { type: def.name, fields: offending.map((field) => field.name).join(', ') },
        ),
      );
    }
  }

  const fields: FieldDecl[] = [];
  for (const field of def.fields) {
    const decl: FieldDecl = { field, judgment: false, expectedTypes: expectedTypesOf(def, field) };
    const trace = traceOf(def, field);
    if (trace.state === 'valid') decl.trace = trace.value;
    else if (trace.state === 'invalid') {
      issues.push(
        warning(
          file,
          lineOf(field.extensionLines, 'trace'),
          'TYPE_FIELD_TRACE_INVALID',
          isRefField(field) ? "'trace' must be derive, depends or affects" : "'trace' is only meaningful on ref and refs fields",
          { field: field.name },
        ),
      );
    }
    const done = terminalOf(def, field, 'done');
    if (done.state === 'valid') decl.done = done.value;
    else if (done.state === 'invalid') {
      issues.push(warning(file, lineOf(field.extensionLines, 'done'), 'TYPE_ENUM_DONE_INVALID', terminalDetail(field, 'done'), { field: field.name }));
    }
    const dropped = terminalOf(def, field, 'dropped');
    if (dropped.state === 'valid') decl.dropped = dropped.value;
    else if (dropped.state === 'invalid') {
      issues.push(warning(file, lineOf(field.extensionLines, 'dropped'), 'TYPE_ENUM_DROPPED_INVALID', terminalDetail(field, 'dropped'), { field: field.name }));
    }
    // 一个取值既是做完又是作废的话判断就说不清了：整份 dropped 当作没写。
    if (decl.done !== undefined && decl.dropped !== undefined) {
      const clash = decl.dropped.find((item) => decl.done?.includes(item) === true);
      if (clash !== undefined) {
        decl.dropped = undefined;
        issues.push(
          warning(
            file,
            lineOf(field.extensionLines, 'dropped'),
            'TYPE_ENUM_DROPPED_INVALID',
            "'done' and 'dropped' share the value '" + clash + "'; 'dropped' is ignored",
            { field: field.name, value: clash },
          ),
        );
      }
    }
    const judgment = judgmentOf(def, field);
    if (judgment.state === 'valid') decl.judgment = true;
    else if (judgment.state === 'invalid') {
      issues.push(
        warning(
          file,
          lineOf(field.extensionLines, 'judgment'),
          'TYPE_FIELD_JUDGMENT_INVALID',
          "'judgment' must be the boolean true on a string field; the field stays a plain string",
          { field: field.name },
        ),
      );
    }
    const independent = independentOf(def, field);
    if (independent.state === 'valid') {
      // by 得是本类型的 string 或 strings 字段，from 得是被指向的每一个类型的。of 指向的类型不存在时那条已经报过，
      // 这里不再报一遍。
      const rule = independent.value;
      const targets = field.of !== undefined && field.of.length > 0 ? field.of : [def.name];
      let detail = '';
      let which = rule.by;
      if (targets.every((target) => lookup(target) !== undefined)) {
        if (!isText(fieldOf(rule.by))) {
          detail = "'by' must be a string or strings field of the same type";
        } else {
          which = rule.from;
          if (targets.some((target) => !isText(lookup(target)?.fields.find((item) => item.name === rule.from)))) {
            detail = "'from' must be a string or strings field of every pointed-to type";
          }
        }
      }
      if (detail === '') decl.independent = rule;
      else {
        issues.push(
          warning(file, lineOf(field.extensionLines, 'independent'), 'TYPE_FIELD_INDEPENDENT_INVALID', detail, {
            field: field.name,
            independent: which,
          }),
        );
      }
    } else if (independent.state === 'invalid') {
      issues.push(
        warning(
          file,
          lineOf(field.extensionLines, 'independent'),
          'TYPE_FIELD_INDEPENDENT_INVALID',
          isRefField(field)
            ? "'independent' must be {by: <field>, from: <field>}"
            : "'independent' is only meaningful on ref and refs fields",
          { field: field.name },
        ),
      );
    }
    fields.push(decl);
  }

  // dropped 只能有一个字段写：两个字段各列各的作废取值，一篇文档算不算作废就说不清了。多于一个时都不算，各给一条警告。
  const enums = fields.filter((item) => item.field.type === 'enum');
  let withDropped = enums.filter((item) => item.dropped !== undefined);
  if (withDropped.length > 1) {
    for (const item of withDropped) {
      item.dropped = undefined;
      issues.push(
        warning(
          file,
          lineOf(item.field.extensionLines, 'dropped'),
          'TYPE_ENUM_DROPPED_INVALID',
          "more than one enum field declares 'dropped'; no field takes it",
          { field: item.field.name },
        ),
      );
    }
    withDropped = [];
  }
  const withDone = enums.filter((item) => item.dropped === undefined && item.done !== undefined);
  // 没启用的类型没有生命周期和判断字段：语义键当没写，不从枚举字段的形状上猜。
  const lifecycle =
    !enabled ? undefined : withDropped.length === 1 ? withDropped[0] : withDone.length === 1 ? withDone[0] : enums.length === 1 ? enums[0] : undefined;

  // 一个类型至多一个有效的判断字段：接口每一行、每一组只放得下一份结论，多声明时整类不下判断。
  const judgments = fields.filter((item) => item.judgment);
  if (judgments.length > 1) {
    issues.push(
      warning(file, lineOf(judgments[1].field.extensionLines, 'judgment'), 'TYPE_FIELD_JUDGMENT_MULTIPLE', 'a type may declare at most one judgment field', {
        type: def.name,
      }),
    );
  }
  return {
    decl: {
      def,
      enabled,
      fields,
      lifecycle,
      judgment: enabled && judgments.length === 1 ? judgments[0] : undefined,
      progress: fields.filter((item) => item.done !== undefined),
      refFields: fields.filter((item) => isRefField(item.field)),
    },
    issues,
  };
}

// 读齐全部的类型：类型之间才判得了的（独立性声明的两个字段、关系的目标类型有没有启用）也在这里看。
export function readDeclarations(types: TypeDef[]): Declarations {
  const lookups = new Map<string, TypeDef>(types.map((type) => [type.name, type]));
  const byName = new Map<string, TypeDecl>();
  const issues: Issue[] = [];
  for (const def of types) {
    const read = readType(def, (name) => lookups.get(name));
    byName.set(def.name, read.decl);
    issues.push(...read.issues);
  }
  // 下了判断的关系（写了 trace 的，和准则指着目标的那条）要求另一头也启用，不然算出来的结论半真半假：
  // 只展示成员、不下判断，并提醒到那一头。提醒挂在 trace 那一行；没写 trace 的准则关系没有行可指，给 0。
  for (const decl of byName.values()) {
    if (!decl.enabled) continue;
    for (const item of decl.refFields) {
      if (item.trace === undefined && decl.judgment === undefined) continue;
      for (const target of item.expectedTypes) {
        const other = byName.get(target);
        if (other?.enabled !== false) continue;
        issues.push(
          warning(
            decl.def.file ?? '',
            lineOf(item.field.extensionLines, 'trace'),
            'TYPE_SEMANTICS_MISSING',
            "the relation points at type '" + target + "', which does not declare 'semantics: trace/v1'",
            { field: item.field.name, targetType: target, reason: 'target' },
          ),
        );
      }
    }
  }
  return { types, byName, issues };
}

// ---- 单个类型的读取辅助：界面各处要“这一类的生命周期字段是谁”“这个字段算不算做完”时用，不必先有全库的类型表。
// 同一个 TypeDef 对象只读一遍。

const singleCache = new WeakMap<TypeDef, TypeDecl>();

function sole(type: TypeDef | null | undefined): TypeDecl | undefined {
  if (type === null || type === undefined) return undefined;
  let decl = singleCache.get(type);
  if (decl === undefined) {
    decl = readType(type, () => undefined).decl;
    singleCache.set(type, decl);
  }
  return decl;
}

export function typeDeclOf(type: TypeDef | null | undefined): TypeDecl | undefined {
  return sole(type);
}

// 生命周期字段；类型没启用 trace/v1 或者推不出来时是 undefined。
export function lifecycleFieldOf(type: TypeDef | null | undefined): FieldDef | undefined {
  return sole(type)?.lifecycle?.field;
}

// 唯一有效的判断字段；没有、或者多于一个时是 undefined。
export function judgmentFieldOf(type: TypeDef | null | undefined): FieldDef | undefined {
  return sole(type)?.judgment?.field;
}

export function traceKindOf(type: TypeDef | null | undefined, field: FieldDef): TraceKind | undefined {
  return sole(type)?.fields.find((item) => item.field === field)?.trace;
}

export function doneValuesOf(type: TypeDef | null | undefined, field: FieldDef): string[] | undefined {
  return sole(type)?.fields.find((item) => item.field === field)?.done;
}

export function droppedValuesOf(type: TypeDef | null | undefined, field: FieldDef): string[] | undefined {
  return sole(type)?.fields.find((item) => item.field === field)?.dropped;
}

// 引用字段上的独立性声明（评审人不该是作者）：形状和两头的字段都对得上时才有。
export function independenceOf(type: TypeDef | null | undefined, field: FieldDef): Independence | undefined {
  return sole(type)?.fields.find((item) => item.field === field)?.independent;
}

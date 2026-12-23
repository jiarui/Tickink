// 引用字段指向哪些类型。写了 of 的字段可以指向好几个：候选值取各类型的并集，凡是“要选定一个类型”的事（就地新建、
// 上下文引用、相关关系的两头并组）只认只指向一个的，指向好几个的分不清是哪个，不猜。纯逻辑，不认识 Svelte 和消息表。
import type { FieldDef } from '../api/types';
import type { RefOption } from './titles';

// 指向哪些类型：写了 of 是它们（照文件里的顺序），没写是文档自己所在的类型。
export function targetsOf(field: Pick<FieldDef, 'of'>, holder: string): string[] {
  return field.of === undefined || field.of.length === 0 ? [holder] : field.of;
}

// 只指向一个类型时它是谁；指向好几个时是 undefined。
export function soleTargetOf(field: Pick<FieldDef, 'of'>, holder: string): string | undefined {
  const targets = targetsOf(field, holder);
  return targets.length === 1 ? targets[0] : undefined;
}

// 一个引用字段的候选值：各目标类型的并集，先列完一个类型再列下一个，同一个编号只留第一次。
// options 是按类型缓存的候选值（lib/refs/options.svelte.ts 的 refOptions）。
export function optionsOf(
  field: Pick<FieldDef, 'of'>,
  holder: string,
  options: { get(typeName: string): RefOption[] },
): RefOption[] {
  const out: RefOption[] = [];
  const seen = new Set<string>();
  for (const target of targetsOf(field, holder)) {
    for (const option of options.get(target)) {
      if (seen.has(option.value)) continue;
      seen.add(option.value);
      out.push(option);
    }
  }
  return out;
}

// 按判断的条件和“在表格中查看”里写的“<类型>.<字段>”拆回两头；写法不对时是 undefined。
export function relationParts(relation: string): { holder: string; field: string } | undefined {
  const dot = relation.indexOf('.');
  if (dot <= 0 || dot === relation.length - 1) return undefined;
  return { holder: relation.slice(0, dot), field: relation.slice(dot + 1) };
}

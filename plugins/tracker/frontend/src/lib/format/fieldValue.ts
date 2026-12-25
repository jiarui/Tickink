import type { DocSummary, JudgmentOption, TypeDef } from '../api/types';
import type { Messages } from '../i18n/messages/zh-CN';
import { judgmentLabel } from '../trace/condition';
import { judgmentOptionList } from '../trace/options.svelte';
import { formatDate, formatDateTime, formatNumber } from './format';

// 按编号拿标题。只认识拿得到的，其余返回 undefined，调用方退回显示编号。
export type TitleResolver = (id: string) => string | undefined;

// 显示 condition 这类要用到全部类型和消息表的字段时给的上下文。不给就显示原值。
export interface FieldContext {
  types: TypeDef[];
  trace: Messages['doc']['trace'];
  options?: JudgmentOption[];
}

// 一列或一个字段的值怎么显示。表格的单元格和看板的卡片共用这一份，
// 免得同一个字段在两个视图里长得不一样。
// resolve 只用在单个 ref 字段上：拿得到标题就显示标题。
export function fieldText(
  doc: DocSummary,
  name: string,
  type: TypeDef | null,
  lang: string,
  resolve?: TitleResolver,
  context?: FieldContext,
): string {
  if (name === 'id') return doc.id;
  if (name === 'folder') return doc.folder;
  if (name === 'tags') return doc.tags.join(', ');
  if (name === 'created' || name === 'updated') {
    const value = doc.fields[name];
    return typeof value === 'string' ? formatDateTime(value, lang) : '';
  }

  const field = type?.fields.find((item) => item.name === name);
  const value = doc.fields[name];
  if (value === null || value === undefined || value === '') return '';
  if (typeof value === 'boolean') return value ? '✓' : '—';
  if (typeof value === 'number') return formatNumber(value, lang);
  if (Array.isArray(value)) return value.join(', ');
  if (field?.type === 'enum') return field.labels?.[value] ?? value;
  if (field?.type === 'judgment') {
    // 限定了范围的判断要写出按哪个字段限定：锚点的名字在写这个字段的类型上。
    return context === undefined
      ? value
      : judgmentLabel(value, context.options ?? judgmentOptionList(), context.trace, type);
  }
  if (field?.type === 'ref') return resolve?.(value) ?? value;
  if (field?.type === 'date') return formatDate(value, lang);
  if (field?.type === 'datetime') return formatDateTime(value, lang);
  return value;
}

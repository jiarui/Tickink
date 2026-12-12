import type { DocSummary, TypeDef } from '../api/types';
import { formatDate, formatDateTime, formatNumber } from './format';

// 一列或一个字段的值怎么显示。表格的单元格和看板的卡片共用这一份，
// 免得同一个字段在两个视图里长得不一样（设计文档 7.1、7.2）。
export function fieldText(doc: DocSummary, name: string, type: TypeDef | null, lang: string): string {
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
  if (field?.type === 'date') return formatDate(value, lang);
  if (field?.type === 'datetime') return formatDateTime(value, lang);
  return value;
}

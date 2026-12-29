// 新建集合：表单问什么、默认的视图是什么。纯逻辑，不认识 Svelte 和消息表。
// 视图归呈现管：引擎只保证 views 是合法的 YAML，默认的一套由这里给出，和种子的写法一致。
import type { FieldDef, FieldValue, TypeDef } from '../api/types';
import { lifecycleFieldOf } from '../semantics/declare';

export interface CollectionSpec {
  name: string;
  type: string;
  idPrefix: string;
  // 编号由哪几块拼成：prefix、number，或者中间再夹一个 folder。
  idFormat: string[];
  idWidth: number;
  defaultView: string;
  views: unknown[];
}

// 表单的值哪里明显不行。细的（重名、前缀已被占用、名字的可移植性）由引擎报。
export type CollectionProblem = 'badName' | 'badType' | 'badPrefix' | 'badWidth';

// 表单上的文字。
export interface CollectionFormText {
  name: string;
  type: string;
  prefix: string;
  format: string;
  formatPlain: string;
  formatFolder: string;
  width: string;
}

// 表单的字段。类型那一项的取值是类型的名字，显示名用类型的标签。
export function collectionFields(types: TypeDef[], text: CollectionFormText): FieldDef[] {
  const labels = Object.fromEntries(types.map((item) => [item.name, item.label]));
  return [
    { name: 'name', type: 'string', required: true, label: text.name },
    { name: 'type', type: 'enum', required: true, label: text.type, values: types.map((item) => item.name), labels },
    { name: 'idPrefix', type: 'string', required: true, label: text.prefix },
    {
      name: 'idFormat',
      type: 'enum',
      required: true,
      label: text.format,
      values: ['plain', 'folder'],
      labels: { plain: text.formatPlain, folder: text.formatFolder },
    },
    { name: 'idWidth', type: 'number', required: true, label: text.width },
  ];
}

// 表单一打开就选好的：不带文件夹的编号、四位的序号。类型不预选：它是打开小窗之后才取回来的，而且该由人挑。
export function collectionDefaults(): Record<string, FieldValue> {
  return { idFormat: 'plain', idWidth: 4 };
}

// 默认的视图：列表、有生命周期字段才有看板、树。看板不拿别的枚举字段顶替。视图的名字是写进配置文件的本地化文本，不是界面文案。
const viewName = (zh: string, en: string) => ({ 'zh-CN': zh, en });

export function defaultViews(type: TypeDef): unknown[] {
  const enums = type.fields.filter((field) => field.type === 'enum');
  const listed = type.fields
    .filter((field) => field.type === 'enum' || field.type === 'date' || field.type === 'ref')
    .map((field) => field.name);
  const views: unknown[] = [
    {
      view: 'table',
      id: 'list',
      name: viewName('列表', 'List'),
      columns: ['id', 'title', ...listed, 'tags'],
      sort: { by: 'id', dir: 'desc' },
    },
  ];
  const lifecycle = lifecycleFieldOf(type);
  if (lifecycle !== undefined && lifecycle.type === 'enum') {
    views.push({
      view: 'kanban',
      id: 'board',
      name: viewName('看板', 'Board'),
      groupBy: lifecycle.name,
      order: lifecycle.values ?? [],
    });
  }
  views.push({
    view: 'tree',
    id: 'tree',
    name: viewName('树', 'Tree'),
    show: enums.map((field) => field.name),
    sort: { by: 'id', dir: 'asc' },
  });
  return views;
}

// 编号带文件夹的集合一打开就是树：层级是它的重点。
export function defaultViewOf(format: string): string {
  return format === 'folder' ? 'tree' : 'list';
}

// 表单交回来的值变成接口的请求体。
export function collectionSpec(values: Record<string, FieldValue>, types: TypeDef[]): CollectionSpec | CollectionProblem {
  const name = String(values.name ?? '').trim();
  if (name === '' || name.startsWith('.') || /[\\/]|\0/.test(name) || name === 'types' || name === 'files') {
    return 'badName';
  }
  const typeName = String(values.type ?? '');
  const type = types.find((item) => item.name === typeName);
  if (type === undefined) return 'badType';
  // 和引擎的规则一致：大写字母开头，连字符分段，32 位以内。
  const prefix = String(values.idPrefix ?? '');
  if (prefix.length > 32 || !/^[A-Z][A-Z0-9]*(?:-[A-Z0-9]+)*$/.test(prefix)) return 'badPrefix';
  const width = Number(values.idWidth);
  if (!Number.isInteger(width) || width < 1 || width > 12) return 'badWidth';
  const folder = values.idFormat === 'folder';
  return {
    name,
    type: typeName,
    idPrefix: prefix,
    idFormat: folder ? ['prefix', 'folder', 'number'] : ['prefix', 'number'],
    idWidth: width,
    defaultView: defaultViewOf(String(values.idFormat ?? '')),
    views: defaultViews(type),
  };
}

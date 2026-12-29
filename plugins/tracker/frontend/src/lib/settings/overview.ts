// 设置页的纯逻辑：把库、类型和呈现清单三份数据汇总成页面要显示的行与问题。
// 不 import Svelte，也不发请求；这样跨集合汇总、片段生成都能在 Vitest 里覆盖。
import type { Collection, LibraryInfo, Presentations, TypeDef } from '../api/types';
import { lifecycleFieldOf } from '../semantics/declare';
import { targetsOf } from '../refs/targets';
import { implementedViews as frontendViews, parseViews, type ViewIssue } from '../views/config';

export interface OverviewView {
  id: string;
  name: string;
  type: string;
  isDefault: boolean;
}

export interface OverviewProblem {
  collection: string;
  code: string;
  params: Record<string, string>;
}

export type SnippetKind = 'kanban' | 'trace';

// 没有片段的原因：类型里没有枚举字段（看板的分组列没有可用的字段）；类型没有连着别的关系（追溯视图里
// 只展得开同名文件夹里的子项）；类型读不到。
export type SnippetHint = 'noEnum' | 'noRelation' | 'noType';

// 缺哪个视图时给的可复制 YAML。没有片段时只有一句说明。
export interface OverviewSnippet {
  kind: SnippetKind;
  text: string | null;
  hint: SnippetHint | null;
}

export interface OverviewCollection {
  name: string;
  type: string;
  typeLabel: string;
  idPrefix: string;
  docCount: number;
  configError: boolean;
  views: OverviewView[];
  issueCount: number;
  snippets: OverviewSnippet[];
}

export interface Overview {
  path: string;
  libraryName: string;
  docCount: number;
  collectionCount: number;
  typeCount: number;
  collections: OverviewCollection[];
  problems: OverviewProblem[];
  // false 时视图问题清单降级为“读不到类型，暂时检查不了视图配置”。
  typesAvailable: boolean;
}

// 呈现清单加载失败时退回前端自己实现的那几种，让视图检查不依赖呈现那一块。
const fallbackViews: ReadonlySet<string> = frontendViews;

export function implementedViews(presentations: Presentations | null): ReadonlySet<string> {
  if (presentations === null) return fallbackViews;
  const builtIn = presentations.presentations.find((item) => item.default);
  const source = builtIn?.views ?? presentations.presentations.flatMap((item) => item.views);
  return source.length > 0 ? new Set(source) : fallbackViews;
}

// 原始 views 里只要声明了这个类型（哪怕写坏了）就不给片段：那是修配置的事，不是补视图。
function declares(collection: Collection, kind: string): boolean {
  return (
    Array.isArray(collection.views) &&
    (collection.views as unknown[]).some(
      (item) => typeof item === 'object' && item !== null && (item as Record<string, unknown>).view === kind,
    )
  );
}

// groupBy 取推出来的生命周期字段（类型启用了 trace/v1 才有），order 列出它的全部取值。没有生命周期字段就不给片段。
// 不写 show 和 sort：不同字段该显示什么差别太大，留空最不容易写错。
export function boardSnippet(type: TypeDef | null): string | null {
  if (type === null) return null;
  const field = lifecycleFieldOf(type);
  if (field === undefined || !field.values || field.values.length === 0) return null;
  return [
    '  - view: kanban',
    '    id: board',
    '    name: { zh-CN: 看板, en: Board }',
    `    groupBy: ${field.name}`,
    `    order: [${field.values.join(', ')}]`,
  ].join('\n');
}

// 追溯视图的配置只有 show 和 sort：展开哪些关系由类型决定，不用写。show 取生命周期字段，没有就不写。
export function traceSnippet(type: TypeDef | null): string | null {
  if (type === null) return null;
  const state = lifecycleFieldOf(type);
  return [
    '  - view: trace',
    '    id: trace',
    '    name: { zh-CN: 追溯, en: Trace }',
    ...(state === undefined ? [] : [`    show: [${state.name}]`]),
    '    sort: { by: id, dir: asc }',
  ].join('\n');
}

// 追溯视图里展得开一行，靠的是类型连着别的关系：自己有引用字段，或者别的类型有引用字段指向它。
// 只靠同名文件夹里的子项也能展开，但那是树形视图已经覆盖了的层级，不值得为它多加一个视图。
export function isLinked(type: TypeDef | null, types: TypeDef[]): boolean {
  if (type === null) return false;
  const isRef = (field: TypeDef['fields'][number]): boolean => field.type === 'ref' || field.type === 'refs';
  if (type.fields.some(isRef)) return true;
  return types.some((holder) =>
    holder.fields.some((field) => isRef(field) && targetsOf(field, holder.name).includes(type.name)),
  );
}

function buildCollection(
  collection: Collection,
  type: TypeDef | null,
  types: TypeDef[] | null,
  typesAvailable: boolean,
  implemented: ReadonlySet<string>,
  lang: string,
): { row: OverviewCollection; problems: OverviewProblem[] } {
  // 类型读不到时不跑 parseViews：缺少字段定义会把所有视图都误报成未知列。
  const parsed = typesAvailable
    ? parseViews(collection.views, type, implemented, lang, types ?? [])
    : { views: [], issues: [] as ViewIssue[] };
  const views: OverviewView[] = parsed.views.map((view) => ({
    id: view.id,
    name: view.name,
    type: view.type,
    isDefault: view.id === collection.defaultView,
  }));

  const snippets: OverviewSnippet[] = [];
  if (!declares(collection, 'kanban')) {
    if (!typesAvailable) snippets.push({ kind: 'kanban', text: null, hint: 'noType' });
    else {
      const text = boardSnippet(type);
      snippets.push({ kind: 'kanban', text, hint: text === null ? 'noEnum' : null });
    }
  }
  // 呈现不提供追溯视图时不提它。
  if (implemented.has('trace') && !declares(collection, 'trace')) {
    if (!typesAvailable) snippets.push({ kind: 'trace', text: null, hint: 'noType' });
    else {
      const linked = isLinked(type, types ?? []);
      snippets.push({ kind: 'trace', text: linked ? traceSnippet(type) : null, hint: linked ? null : 'noRelation' });
    }
  }

  const problems: OverviewProblem[] = parsed.issues.map((issue) => ({
    collection: collection.name,
    code: issue.code,
    params: issue.params,
  }));

  return {
    row: {
      name: collection.name,
      type: collection.type,
      typeLabel: type?.label ?? collection.type,
      idPrefix: collection.idPrefix,
      docCount: collection.docCount,
      configError: collection.configError,
      views,
      issueCount: parsed.issues.length,
      snippets,
    },
    problems,
  };
}

export function buildOverview(
  library: LibraryInfo,
  types: TypeDef[] | null,
  presentations: Presentations | null,
  lang: string,
): Overview {
  const typesAvailable = types !== null;
  const implemented = implementedViews(presentations);
  const collections: OverviewCollection[] = [];
  const problems: OverviewProblem[] = [];
  let docCount = 0;

  for (const collection of library.collections) {
    const type = types?.find((item) => item.name === collection.type) ?? null;
    const built = buildCollection(collection, type, types, typesAvailable, implemented, lang);
    collections.push(built.row);
    problems.push(...built.problems);
    docCount += collection.docCount;
  }

  return {
    path: library.path,
    libraryName: library.name,
    docCount,
    collectionCount: library.collections.length,
    typeCount: types?.length ?? 0,
    collections,
    problems,
    typesAvailable,
  };
}

// 设置页的纯逻辑：把库、类型和呈现清单三份数据汇总成页面要显示的行与问题。
// 不 import Svelte，也不发请求；这样跨集合汇总、片段生成都能在 Vitest 里覆盖。见 docs/m5.md 第 7 节。
import type { Collection, LibraryInfo, Presentations, TypeDef } from '../api/types';
import { parseViews, type ViewIssue } from '../views/config';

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

export type BoardHint = 'missing' | 'noEnum' | 'noType' | null;

export interface OverviewCollection {
  name: string;
  type: string;
  typeLabel: string;
  idPrefix: string;
  docCount: number;
  configError: boolean;
  views: OverviewView[];
  issueCount: number;
  // 缺看板且类型有枚举时给出可复制的 YAML；boardHint 说明为什么没有片段。
  boardSnippet: string | null;
  boardHint: BoardHint;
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

// 当前前端只实现这两种视图。呈现清单加载失败时退回它，让视图检查不依赖呈现那一块。
const fallbackViews: ReadonlySet<string> = new Set(['table', 'kanban']);

function implementedViews(presentations: Presentations | null): ReadonlySet<string> {
  if (presentations === null) return fallbackViews;
  const builtIn = presentations.presentations.find((item) => item.default);
  const source = builtIn?.views ?? presentations.presentations.flatMap((item) => item.views);
  return source.length > 0 ? new Set(source) : fallbackViews;
}

// 原始 views 里只要声明了 kanban（哪怕写坏了）就不给片段：那是修配置的事，不是补视图。
function declaresKanban(collection: Collection): boolean {
  return (
    Array.isArray(collection.views) &&
    (collection.views as unknown[]).some(
      (item) => typeof item === 'object' && item !== null && (item as Record<string, unknown>).view === 'kanban',
    )
  );
}

// groupBy 取第一个 enum 字段，order 列出它的全部取值。标识符按原样写，不需要 YAML 转义。
// 不写 show 和 sort：不同字段该显示什么差别太大，留空最不容易写错。
export function boardSnippet(type: TypeDef | null): string | null {
  if (type === null) return null;
  const field = type.fields.find((item) => item.type === 'enum');
  if (field === undefined || !field.values || field.values.length === 0) return null;
  return [
    '  - view: kanban',
    '    id: board',
    '    name: { zh-CN: 看板, en: Board }',
    `    groupBy: ${field.name}`,
    `    order: [${field.values.join(', ')}]`,
  ].join('\n');
}

function buildCollection(
  collection: Collection,
  type: TypeDef | null,
  typesAvailable: boolean,
  implemented: ReadonlySet<string>,
  lang: string,
): { row: OverviewCollection; problems: OverviewProblem[] } {
  // 类型读不到时不跑 parseViews：缺少字段定义会把所有视图都误报成未知列。
  const parsed = typesAvailable
    ? parseViews(collection.views, type, implemented, lang)
    : { views: [], issues: [] as ViewIssue[] };
  const views: OverviewView[] = parsed.views.map((view) => ({
    id: view.id,
    name: view.name,
    type: view.type,
    isDefault: view.id === collection.defaultView,
  }));

  let boardSnippetText: string | null = null;
  let boardHint: BoardHint = null;
  if (typesAvailable && !declaresKanban(collection)) {
    boardSnippetText = boardSnippet(type);
    boardHint = boardSnippetText === null ? 'noEnum' : 'missing';
  } else if (!typesAvailable && !declaresKanban(collection)) {
    boardHint = 'noType';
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
      boardSnippet: boardSnippetText,
      boardHint,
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
    const built = buildCollection(collection, type, typesAvailable, implemented, lang);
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

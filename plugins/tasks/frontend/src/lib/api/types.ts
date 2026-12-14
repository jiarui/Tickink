// 引擎 JSON 的形状。字段名和 docs/m3.md 第 6 节、docs/design.md 8.7 一一对应。

export interface Issue {
  severity: 'error' | 'warning';
  file: string;
  line: number;
  code: string;
  params: Record<string, string>;
  detail: string;
}

// strings 是字符串列表（比如负责人）：和 refs 之于 ref 的关系一样，用标签输入框编辑。
export type FieldType = 'string' | 'strings' | 'number' | 'boolean' | 'date' | 'datetime' | 'enum' | 'ref' | 'refs';

export interface FieldDef {
  name: string;
  type: FieldType;
  required: boolean;
  label: string;
  default?: unknown;
  values?: string[];
  labels?: Record<string, string>;
  managed?: 'created' | 'updated';
  // ref / refs 指向的类型。选值时从这个类型的各个集合里找候选，见 docs/design.md 5.2。
  of?: string;
}

export interface TypeDef {
  name: string;
  label: string;
  valid: boolean;
  fields: FieldDef[];
  issues: Issue[];
  attachments?: string;
  bodyTemplate?: string;
  // 类型声明的小节（二级标题）：编辑器里各有一栏，写了内容才写进文件。
  sections?: string[];
}

export interface FolderInfo {
  path: string;
  docCount: number;
  children: FolderInfo[];
}

export interface Collection {
  name: string;
  type: string;
  idPrefix: string;
  storage: string;
  defaultView: string;
  views: unknown;
  render: { rawHtml: boolean };
  configError: boolean;
  docCount: number;
  folders: FolderInfo[];
  issues: Issue[];
}

export interface LibraryInfo {
  path: string;
  name: string;
  collections: Collection[];
  issues: Issue[];
}

export type FieldValue = string | number | boolean | string[] | null;

export interface DocSummary {
  id: string;
  rev: string;
  collection: string;
  folder: string;
  path: string;
  type: string;
  title: string;
  tags: string[];
  fields: Record<string, FieldValue>;
  editable: boolean;
  configError: boolean;
  hasErrors: boolean;
  issues: Issue[];
}

export interface Doc extends DocSummary {
  body: string | null;
  raw: string | null;
}

export interface PageResult {
  items: DocSummary[];
  total: number;
  page: number;
  pageSize: number;
}

export interface FacetValue {
  value: string;
  count: number;
}

export interface FieldFacet {
  field: string;
  values: FacetValue[];
  unset: number;
}

export interface Facets {
  total: number;
  tags: FacetValue[];
  fields: FieldFacet[];
}

export interface Rendered {
  html: string;
  warnings: { code: string; target: string }[];
}

// GET /api/presentations：宿主扫描到的呈现清单，运行期间不变。见 docs/m5.md 第 4 节。
export interface Presentation {
  name: string;
  version: string;
  label: string;
  prefix: string;
  views: string[];
  default: boolean;
}

export interface Presentations {
  engine: { version: string; apiVersion: number };
  presentations: Presentation[];
  warnings: string[];
}

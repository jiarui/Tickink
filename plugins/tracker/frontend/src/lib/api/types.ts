// 引擎 JSON 的形状。字段名和接口返回的一一对应。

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

// 追溯里一条关系算哪一种：derive 是持有方落实被指向方（任务实现需求），depends 是持有方等被指向方
// （任务依赖任务），related 是双向的、不分上下游（需求互相冲突）。
export type TraceKind = 'derive' | 'depends' | 'related';

export interface FieldDef {
  name: string;
  type: FieldType;
  required: boolean;
  label: string;
  default?: unknown;
  values?: string[];
  labels?: Record<string, string>;
  managed?: 'created' | 'updated';
  // ref / refs 指向的类型。选值时从这个类型的各个集合里找候选。
  of?: string;
  // 新建的三个提示，写在类型文件的字段上。引擎只校验形状，怎么用在这里定；没读到就是不问、不占位、不聚焦。
  // 新建的表单里问这个字段。
  ask?: boolean;
  // 还缺值时先填上的占位值，按界面语言解析过。只有必填的 string 字段能有它。
  placeholder?: string;
  // 直接新建之后焦点落在这一栏并全选。一个类型里最多一个字段有它。
  focus?: boolean;
  // 追溯的两个声明。没读到就是不下判断：看得见关系不需要声明。
  // ref / refs 上：这条关系在追溯里算哪一种。不写就是有向的关系，引用指向上游。
  trace?: TraceKind;
  // enum 上：哪些取值算做完。进展和阻塞只认它；空列表也是声明，没有取值算做完。
  done?: string[];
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
  // 序号至少几位，新建时也补到这么多位。
  idWidth: number;
  // 编号由哪几块拼成，按顺序：prefix、folder、number。带 folder 的集合，编号里接着所在的文件夹。
  idFormat: string[];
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

// GET /api/presentations：宿主扫描到的呈现清单，运行期间不变。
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

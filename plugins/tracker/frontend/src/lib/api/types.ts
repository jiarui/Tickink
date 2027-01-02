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
// 判断句是普通的 string 字段加字段声明上的 judgment 标记（lib/semantics 的 judgmentFieldOf 认它），不是一种字段类型。
export type FieldType = 'string' | 'strings' | 'number' | 'boolean' | 'date' | 'datetime' | 'enum' | 'ref' | 'refs';

// 判断句的量词：all 是每一篇都满足才满足，any 是至少一篇满足就满足。
export type Quantifier = 'all' | 'any';

// 判断句里 P 的三种形状：<字段> in <取值>；has <字段>；has <类型>.<字段>。后两种可以再带 where。
// 主语后面还可以带一段 where <字段> in <取值> and，只查其中一部分文档；它的候选就是字段形状的那批枚举字段。
export type JudgmentShape = 'field' | 'link' | 'incoming';

// 判断句和类型声明对不上的原因。syntax 是切不出形状；semantics 是点名的类型不存在、或者没有声明 semantics: trace/v1
// （不在判断的范围内）；其余四种是句子和字段对不上。
export type JudgmentProblem = 'syntax' | 'semantics' | 'target' | 'values' | 'relation' | 'scope';

// 扩展键的值：YAML 原样透传过来的值，标量、列表或者映射（比如 independent 的 { by, from }，还能再嵌套）。
// 引擎不解释，原样透传。
export type ExtensionValue = string | number | boolean | null | ExtensionValue[] | { [key: string]: ExtensionValue };

// 字段在引擎核心声明之外的东西都写在 extensions 里：追溯语义（semantics、trace、done、dropped、independent、judgment）
// 由 lib/semantics 解释，新建的提示（ask、placeholder、focus）由 lib/state/create 读。界面不直接读这些键。
export interface FieldDef {
  name: string;
  type: FieldType;
  required: boolean;
  label: string;
  default?: unknown;
  values?: string[];
  labels?: Record<string, string>;
  managed?: 'created' | 'updated';
  // ref / refs 指向的类型，可以有好几个（文件里只写一个时也读成一项）。选值时从这些类型的各个集合里找候选。
  // 没写时没有这一项：只在文档自己所在的集合里找。
  of?: string[];
  // ref / refs 上：这条关系不分上下游，两边互相看得见。接口恒下发，false 就是没写或者写错了；
  // 前端自己拼草稿时还没有这几项，所以类型上可选，读的时候用 ?.。
  symmetric?: boolean;
  // 类型文件里引擎不解释、原样透传的键。值是干净的 YAML 值，映射的值可能是对象；接口恒下发，空时是 {}。
  // 草稿里手拼的 FieldDef 可能没有，读的时候用 ?.
  extensions?: Record<string, ExtensionValue>;
  // extensions 里每个键在类型文件里的行号（从 1 数）：语义报问题时落到那一行。接口恒下发，空时是 {}。
  extensionLines?: Record<string, number>;
}

export interface TypeDef {
  name: string;
  label: string;
  valid: boolean;
  // 类型文件相对库根的路径，比如 types/task.yaml。语义层报声明上的问题时拿它配 extensionLines 的行号。
  // 接口恒下发；测试和草稿里手拼的 TypeDef 可能没有，读的时候用 ??。
  file?: string;
  fields: FieldDef[];
  issues: Issue[];
  attachments?: string;
  bodyTemplate?: string;
  // 类型声明的小节（二级标题）：编辑器里各有一栏，写了内容才写进文件。
  sections?: string[];
  // 类型文件里引擎不解释的一级键（semantics 这类声明），原样透传；行号同字段上的 extensionLines。
  // 接口恒下发，空时是 {}；草稿里的 TypeDef 可能还没有，读的时候用 ?.。
  extensions?: Record<string, ExtensionValue>;
  extensionLines?: Record<string, number>;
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
  // 带着错误（只有警告）的文档各有几篇。角标和横幅读它们，不必把全库的问题文档翻一遍。引擎读库信息时从快照现算，
  // 只有库信息（GET /api/library）里的集合带，单取一个集合的接口不带。
  docErrors: number;
  docWarnings: number;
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

// 一篇文档在应用里能不能改，不能改时是哪一类。库给出结论，界面不按问题种类再推。
export type DocEditability = 'editable' | 'readonly' | 'configError';

export interface DocSummary {
  // 句柄：不透明的定位串，打开、保存、删除都原样传回；界面不解析它。
  id: string;
  // 人读的编号；拿不到可用编号时为空。显示编号时用它，没有再用句柄。
  number: string;
  // 引擎给的能力：能不能有子项、子项文件夹在哪、所在文件夹是哪一篇编号命名的上级。界面不自己解析编号文法。
  canHaveChildren: boolean;
  childFolder: string;
  parentNumber: string;
  rev: string;
  collection: string;
  folder: string;
  path: string;
  type: string;
  title: string;
  tags: string[];
  fields: Record<string, FieldValue>;
  editability: DocEditability;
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

// 追溯里的三个方向。
export type TraceSide = 'upstream' | 'downstream' | 'related';

// 追溯形状的响应里的一行。紧凑的：只有编号、标题、类型、集合、子文件夹和有没有错误，不是整篇摘要。
// 行上的状态、作废、判断和到了没到由 lib/semantics 按本轮的投影算（rowBadges），引擎不给。按编号取行时显式指定了
// by 才有 value。
export interface TraceRow {
  id: string;
  number: string;
  canHaveChildren: boolean;
  childFolder: string;
  title: string;
  type: string;
  collection: string;
  folder: string;
  value?: string;
  hasErrors: boolean;
  // 这一篇自己还有没有组可展开。
  expandable: boolean;
}

// 一篇的到了没到：指着它的准则——带判断字段的类型的文档——里不作废的全部满足、而且至少一条，才是到了。
// total 是那些准则的篇数，met 是其中满足的，unjudged 是其中判不了的；其余是不满足的。没到的原因从这三个数里读：
// 一条都没有、几条判不了、几条不满足。作废的目标、没有哪种准则指着它的类型，没有这个键。
export interface ReachedResult {
  reached: boolean;
  total: number;
  met: number;
  unjudged: number;
}

// 判断控件的候选：value 是写进句子里的那段文字，label 是按界面语言排好的显示名。由声明在本地推出
//（lib/semantics 的 judgmentOptionsOf），不经接口。
export interface JudgmentOption {
  value: string;
  label: string;
}

// 一个能写进 in 或者 where 的枚举字段，和它的全部取值。done 是字段上声明了的“做完”的取值，控件拿它当默认勾选；
// 没声明没有这一项。
export interface JudgmentFieldOption extends JudgmentOption {
  values: JudgmentOption[];
  done?: string[];
}

// 一个引用和它能配的 where 字段。value 是自己的引用字段名，或者对面的“类型.字段”。
export interface JudgmentLinkOption extends JudgmentOption {
  wheres: JudgmentFieldOption[];
}

// 一个能查的类型，带三种形状各自的候选。按持有方类型取时另有 scopes：它能配的锚点字段，按字段的顺序。
export interface JudgmentTypeOption extends JudgmentOption {
  scopes?: JudgmentOption[];
  enums: JudgmentFieldOption[];
  links: JudgmentLinkOption[];
  incoming: JudgmentLinkOption[];
}

// 按条件取的那一头：到哪个集合里、按哪个类型的哪个字段找指向这一篇的文档。子项那一组没有字段，是空串。
export interface TraceInbound {
  collection: string;
  type: string;
  field: string;
}

// 一篇文档的追溯里的一组：一条关系加一串文档。引擎读的时候现算，组只取决于类型和这一篇存下去的样子。
// 这里只有结构：组从哪来、列的是谁、第一页和断链。分布、进展、未覆盖这些判断由 lib/semantics 按整条关系算
//（groupOf），不在组上。
export interface TraceGroup {
  // 这一篇之内唯一。
  key: string;
  side: TraceSide;
  // 关系由引用字段表达，由文件夹里的层级表达（上级、子项），还是由正文里的 Markdown 链接表达（正文链接、正文引用）。
  kind: 'field' | 'parent' | 'children' | 'links';
  // 关系写在哪个类型的哪个字段上；上级和子项的字段是空串。正文链接没有字段，也是空串：上游那一组列的是这一篇
  // 链出去的，holderType 是这一篇自己的类型；下游那一组列的是链到这一篇的，类型混杂，holderType 是空串。
  holderType: string;
  field: string;
  // 列的文档的类型：引用字段的 of 可以写好几个类型，所以是一个列表；不止一个时列的文档类型混杂。
  // 入向的组列的都是持有方，只有一个。
  targetTypes: string[];
  // 按编号取时，编号到哪些集合里找。
  collections: string[];
  // 按条件取：下游、子项和相关的对面那一头。相关的两头都写了时，ids 和 inbound 同时有。
  inbound: TraceInbound[];
  // 按编号取：这一篇的字段里写着哪些编号，顺序照字段里的；按条件取的组是 null。
  ids: string[] | null;
  // 一共几篇，不含找不到的编号。组头的分布和判断按整组算，不看第一页。
  total: number;
  // 第一页。
  items: TraceRow[];
  // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级。
  missing: string[];
  // 和 missing 一一对应的原因：deleted、typeMismatch、ambiguous、notFound、malformed；类型不符时带目标句柄。
  // 正文链接的断链也是这一项：原样是写下的地址，原因只有 deleted、ambiguous、notFound，target 是空串。
  missingInfo?: { ref: string; reason: string; target: string }[];
}

export interface DocumentTrace {
  // 上游、下游、相关，各按声明的顺序。
  groups: TraceGroup[];
}

// 追溯形状的响应里的一项：一个节点和它的各组。pageSize 是 0 时只有组头，组里没有行。
export interface NodeTrace {
  id: string;
  groups: TraceGroup[];
}

// 追溯形状的响应：一批节点，顺序照请求，找不到的编号不在里面。
export interface NodeTracesResult {
  items: NodeTrace[];
}

// 紧凑行的一页（列表形状带 fields: "compact"）：同 PageResult，行是 TraceRow。
export interface TracePageResult {
  items: TraceRow[];
  total: number;
  page: number;
  pageSize: number;
}

// 引用字段的候选值：只有编号和标题。
export interface TitleEntry {
  id: string;
  title: string;
}

// 标题清单形状的响应。
export interface TitlesResult {
  items: TitleEntry[];
}

// 按条件取的组（下游、子项、相关的对面那一头）怎么分：持有方的每个集合各一组，或者一条关系一组、入向的各项都列出来。
// 面板读前者，追溯视图读后者；规则只有引擎里的一份。
export type TraceGrouping = 'collection' | 'relation';

// 整条关系形状的响应：谁指向谁，只有原始的邻接。relation 的 field 写引用字段名，或者 @children（文件夹里的层级），
// 或者 @links（正文链接，relation 写“<类型>.@links”：只列这一类文档链出去的）。未覆盖、无来源、不满足这些名单和环
// 由 lib/semantics 按投影算，响应里没有。
export interface RelationTrace {
  relation: {
    type: string;
    field: string;
    // refs 是列表，ref 是单个。@children 和 @links 也是 true。
    list: boolean;
    // 指向哪些类型：写了 of 是它们，没写是关系自己的类型。@links 链到谁不定类型，是空的。
    targetTypes: string[];
  };
  // 按被指向的文档分组、排序。
  groups: {
    id: string;
    total: number;
    // 持有方的编号，按编号排：原始关联，不作废的和作废的都在。
    holders: string[];
  }[];
  // 指向不存在编号的引用。@children 没有这一项里的内容，@links 的是链不出去的正文地址（reason 只有
  // deleted、ambiguous、notFound，target 是空串）。
  missing: { id: string; ref: string; reason?: string; target?: string }[];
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

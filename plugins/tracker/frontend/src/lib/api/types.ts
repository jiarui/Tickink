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
// judgment 是一句判断“all <类型> [of <锚点>] [if] <P>”：查某个类型的文档，要求它们各自的取值、引用满足什么。
// 这一篇满足与否由引擎求值，结果挂在追溯的组和行上。
export type FieldType = 'string' | 'strings' | 'number' | 'boolean' | 'date' | 'datetime' | 'enum' | 'ref' | 'refs' | 'judgment';

// 判断句的量词：all 是每一篇都满足才满足，any 是至少一篇满足就满足。
export type Quantifier = 'all' | 'any';

// 判断句里 P 的三种形状：<字段> in <取值>；has <字段>；has <类型>.<字段>。后两种可以再带 where。
export type JudgmentShape = 'field' | 'link' | 'incoming';

// 判断句和类型声明对不上的原因。syntax 是切不出形状；semantics 是点名的类型不存在、或者没有声明 semantics: trace/v1
// （不在判断的范围内）；其余四种是句子和字段对不上。
export type JudgmentProblem = 'syntax' | 'semantics' | 'target' | 'values' | 'relation' | 'scope';

// 追溯里一条关系算哪一种：derive 是持有方落实被指向方（任务实现需求），depends 是持有方等被指向方
// （任务依赖任务），related 是双向的、不分上下游（需求互相冲突），affects 是持有方作用于被指向方
// （问题报告指出需求的缺陷）。
export type TraceKind = 'derive' | 'depends' | 'related' | 'affects';

// 扩展键的值：YAML 原样透传过来的值，标量、列表或者映射（比如 independent 的 { by, from }，还能再嵌套）。
// 引擎不解释，原样透传。
export type ExtensionValue = string | number | boolean | null | ExtensionValue[] | { [key: string]: ExtensionValue };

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
  // 新建的三个提示，写在类型文件的字段上。引擎只校验形状，怎么用在这里定；没读到就是不问、不占位、不聚焦。
  // 新建的表单里问这个字段。
  ask?: boolean;
  // 还缺值时先填上的占位值，按界面语言解析过。只有必填的 string 字段能有它。
  placeholder?: string;
  // 直接新建之后焦点落在这一栏并全选。一个类型里最多一个字段有它。
  focus?: boolean;
  // 追溯的声明。没读到就是不下判断：看得见关系不需要声明。
  // ref / refs 上：这条关系在追溯里算哪一种。不写就是有向的关系，引用指向上游。
  trace?: TraceKind;
  // enum 上：哪些取值算做完。任何枚举字段都能写，各管各的进展；进展、阻塞和还没做完只认它。
  // 空列表也是声明，没有取值算做完。
  done?: string[];
  // enum 上：哪些取值算作废。一个类型只有一个字段写它。作废的文档不参与任何判断：不在进展的分母里，
  // 不算没做完，也不替谁补上被指向。
  dropped?: string[];
  // 不是声明，是引擎推出来的生命周期字段，接口照旧下发：写了 dropped 的那个枚举字段就是，没人写 dropped 时是
  // 唯一写了 done 的那个，都没写时是仅有的那个枚举字段。界面靠它认“这一篇的状态”：行上带它、首页按它分布、
  // 矩阵默认按它着色。一个类型至多一个，推不出来时没有这一项。
  role?: 'lifecycle';
  // ref / refs 上：持有方的 by 字段和被指向方的 from 字段不该有一样的值（评审人不该是作者）。
  // 引擎分不出两个人是不是同一个人，只在追溯里数重合的篇数，提醒人来看。
  independent?: { by: string; from: string };
  // ref / refs 上：这条关系不分上下游，两边互相看得见。接口恒下发，false 就是没写或者写错了；
  // 前端自己拼草稿时还没有这几项，所以类型上可选，读的时候用 ?.（同 done、trace）。
  symmetric?: boolean;
  // 类型文件里引擎不解释、原样透传的键（trace、done、ask 这些已有的声明也在内，过渡期两处都有）。
  // 值是干净的 YAML 值，映射的值可能是对象；接口恒下发，空时是 {}。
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
  // 两样现算的求值，只有列表的每一行上有（单篇、新建这些入口不带）：这一篇自己那句判断的求值，类型里有且只有一个
  // judgment 字段时才有；和它的到了没到，有带 judgment 字段的类型指着它的类型、而且这一篇不作废时才有。
  judgment?: JudgmentResult;
  reached?: ReachedResult;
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

// 追溯接口（GET /api/doc/trace）里的一行。紧凑的：只有编号、标题、类型、集合、子文件夹、状态和有没有错误，
// 不是整篇摘要。lifecycle 是这一篇的类型里生命周期字段的取值本身，显示名按行自己的类型排；类型没有这个字段或者
// 没有值时是空串。dropped 由引擎算好。按编号取行时显式指定了 by 才有 value。
export interface TraceRow {
  id: string;
  number: string;
  canHaveChildren: boolean;
  childFolder: string;
  title: string;
  type: string;
  collection: string;
  folder: string;
  lifecycle: string;
  dropped: boolean;
  value?: string;
  hasErrors: boolean;
  // 这一篇自己还有没有组可展开。
  expandable: boolean;
  // 这一篇的判断求值，类型里有且只有一个 judgment 字段时才有。类型里没有（或有多个）judgment 字段时没有这个键。
  judgment?: JudgmentResult;
  // 这一篇是准则指着的目标、而且它不作废时才有（见 ReachedResult）。
  reached?: ReachedResult;
}

// 一篇的判断求值：met 是 true 满足、false 不满足、null 判不了（没写、切不出一句话、锚点解析不出来、
// 或者要查的一篇都没有）；total 是查了多少篇，hit 是其中满足的篇数。句子和类型声明对不上时另带 problem。
export interface JudgmentResult {
  met: boolean | null;
  total: number;
  hit: number;
  problem?: JudgmentProblem;
}

// 一篇的到了没到：指着它的准则——带 judgment 字段的类型的文档——里不作废的全部满足、而且至少一条，才是到了。
// total 是那些准则的篇数，met 是其中满足的，unjudged 是其中判不了的；其余是不满足的。没到的原因从这三个数里读：
// 一条都没有、几条判不了、几条不满足。作废的目标、没有哪种准则指着它的类型，没有这个键。引擎读的时候现算，不写进文件。
export interface ReachedResult {
  reached: boolean;
  total: number;
  met: number;
  unjudged: number;
}

// /api/judgments 的候选：value 是写进句子里的那段文字，label 是按界面语言排好的显示名。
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

// 一个能查的类型，带三种形状各自的候选。按持有方类型取（带 holder）时另有 scopes：它能配的锚点字段，按字段的顺序。
export interface JudgmentTypeOption extends JudgmentOption {
  scopes?: JudgmentOption[];
  enums: JudgmentFieldOption[];
  links: JudgmentLinkOption[];
  incoming: JudgmentLinkOption[];
}

// 依赖成环：members 是环上的文档，沿依赖顺序、从入口那一篇起、各一次；path 是从入口出发回到入口的那条走法，
// 分量不是一条简单的环时中间的文档会重复出现。
export interface TraceCycle {
  members: string[];
  path: string[];
}

// 按条件取的那一头：到哪个集合里、按哪个类型的哪个字段找指向这一篇的文档。子项那一组没有字段，是空串。
export interface TraceInbound {
  collection: string;
  type: string;
  field: string;
}

// 一篇文档的追溯里的一组：一条关系加一串文档。引擎读的时候现算，组只取决于类型和这一篇存下去的样子。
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
  // 列的文档的类型：分布、进展、阻塞看它。引用字段的 of 可以写好几个类型，所以是一个列表；不止一个时列的文档
  // 类型混杂，引擎不给分布、界面不下判断。入向的组列的都是持有方，只有一个。
  targetTypes: string[];
  // 按编号取时，编号到哪些集合里找。
  collections: string[];
  // 按条件取：下游、子项和相关的对面那一头。相关的两头都写了时，ids 和 inbound 同时有。
  inbound: TraceInbound[];
  // 按编号取：这一篇的字段里写着哪些编号，顺序照字段里的；按条件取的组是 null。
  ids: string[] | null;
  // 一共几篇，不含找不到的编号。
  total: number;
  // 其中不作废的篇数：作废的文档照实列在组里，但不参与任何判断。
  nonDropped: number;
  // 第一页。
  items: TraceRow[];
  // 生命周期字段的分布，按整组算、含作废的文档：取值按声明顺序，没出现的也在。类型没有生命周期字段时是 null。
  lifecycleDistribution: FieldFacet | null;
  // 引用指向的编号找不到：断链、指向别的类型的文档、缺上级。
  missing: string[];
  // 和 missing 一一对应的原因：deleted、typeMismatch、ambiguous、notFound、malformed；类型不符时带目标句柄。
  // 正文链接的断链也是这一项：原样是写下的地址，原因只有 deleted、ambiguous、notFound，target 是空串。
  missingInfo?: { ref: string; reason: string; target: string }[];
  // trace: depends 的上游：这一篇在环上时才有。
  cycle?: TraceCycle;
  // 字段声明了 independent 时才有：这一组里两头的字段有一样值的篇数。没有这一项就是不判。
  overlap?: number;
  // 按条件取的组、列的是带 judgment 字段的类型的文档时才有：满足、不满足、判不了的篇数，只数不作废的，
  // 三者之和等于 nonDropped；空的组是三个 0。上游的组、子项、持有方的类型里没有 judgment 字段时没有这一项。
  judged?: { met: number; unmet: number; unjudged: number };
  // 和 judged 同时给、这一篇不作废时才有：列的就是指着这一篇的准则，它们都满足了这一篇才算到了。
  reached?: ReachedResult;
  // 下面几样判断由引擎读的时候算好，界面只读、不按声明自己推。都只看列出来的文档，作废的不算；
  // 这一篇自己作废时都是零值：进展是空的，其余不成立。
  // 进展：列的文档的类型里每个写了 done 的枚举字段各一份，按声明的顺序。done 是取值算做完的篇数，total 是 nonDropped。
  // 列的文档来自好几个类型时没有单一的类型可读，是空的；空的组没有进展可说。
  progress: { field: string; done: number; total: number }[];
  // trace: derive 的下游一个不作废的持有方都没有：没有任务落实的需求。只在 derive 的下游字段组上判。
  uncovered: boolean;
  // trace: derive 的上游是空的：这一篇没有写它的来处。写了编号但都找不到的是断链，是文档问题，不算。
  unsourced: boolean;
  // trace: depends 的上游里没到 done 的篇数；列的类型的生命周期字段写了 done 才判，否则没有这一项。
  blocked?: number;
  // trace: affects 的下游里没到 done 的篇数；同上。
  pending?: number;
}

export interface DocumentTrace {
  // 上游、下游、相关，各按声明的顺序。
  groups: TraceGroup[];
}

// 一批节点的追溯里的一项（GET /api/doc/traces）：只有组头，组里没有行。
export interface NodeTrace {
  id: string;
  groups: TraceGroup[];
}

// 按条件取的组（下游、子项、相关的对面那一头）怎么分：持有方的每个集合各一组，或者一条关系一组、入向的各项都列出来。
// 面板读前者，追溯视图读后者；规则只有引擎里的一份。
export type TraceGrouping = 'collection' | 'relation';

// 整条关系（GET /api/trace）：谁指向谁。relation 的 field 写引用字段名，或者 @children（文件夹里的层级），
// 或者 @links（正文链接，relation 写“<类型>.@links”：只列这一类文档链出去的）。
export interface RelationTrace {
  relation: {
    type: string;
    field: string;
    // refs 是列表，ref 是单个。@children 和 @links 也是 true。
    list: boolean;
    // 指向哪个类型：写了 of 是它，没写是它自己的类型。
    // 指向哪些类型：写了 of 是它们，没写是关系自己的类型。@links 链到谁不定类型，是空的。
    targetTypes: string[];
    // 引用字段上写了才有；@children 和 @links 没有这一项，它们不下判断。
    trace?: TraceKind;
  };
  // 按被指向的文档分组、排序。
  groups: {
    id: string;
    total: number;
    // 持有方的编号，按编号排：原始关联，不作废的和作废的都在。
    holders: string[];
    // 只在带了 by 时有：持有方按那个枚举字段的分布。
    distribution?: FieldFacet;
  }[];
  // 字段没设置的文档，按编号排。
  unset: string[];
  // 被指向的类型里没有任何未作废文档沿这条关系指向的，按编号排。覆盖只有这一个意思，不看 trace：
  // 矩阵顶上的数、筛选和导出都读它，界面只在 trace: derive 的关系上把它叫“未覆盖”。文件夹里的层级是空的。
  unreferenced: string[];
  // 指向不存在编号的引用。@children 没有这一项里的内容，@links 的是链不出去的正文地址（reason 只有
  // deleted、ambiguous、notFound，target 是空串）。
  missing: { id: string; ref: string; reason?: string; target?: string }[];
  // 只在 depends 关系、带了 cycles=1 时有。
  cycles: TraceCycle[];
  // 关系写在带 judgment 字段的类型上时才有：持有方类型的全部文档里判断不满足的编号，不作废的才算，按编号排。
  // 文件夹里的层级没有这一项，旧引擎也不带。
  unmet?: string[];
  // 同样只在这种关系上才有：被指向的文档里没到的（准则没有全部满足，或者一条都没有），不作废的，按编号排。
  unreached?: string[];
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

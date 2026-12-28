# 引擎的最小结构内核：YAML 驱动类型语义与链接图

**这是一份提案，不是已定的设计。** `docs/design.md` 和 `docs/adr/` 描述的是现状，这个提案定下来、做完之后再改它们。本文整理多轮讨论的结论并分析架构上的利弊和改动的范围：2026-12-25 初稿，2026-12-28 两轮修订。已确定的关键边界：

- 模型保留字段类型与通用查询（第 B 层），引擎是**类型化文档图内核**。
- 正文标准 Markdown 链接纳入图（关系名 `@links`）并实现真正的反向链接；这一块独立于语义迁移，可以单独先上线。
- 命令行只留 `init` 和 `browser`（含 `<呈现> browser`），删掉 `tickink check`，把 `export` 迁到浏览器。
- 引擎的追溯/关系接口只输出**原始事实**（邻接、成员行、解析失败明细），删掉关系上的 `unreferenced`/`unset` 名单和原始环 `cycles`，让引擎里连“名单口径混用”的可能都不存在。
- 没有快照版本号：投影缓存只活一轮，轮在保存、删除、点“重新读取”时换。

文中库和宿主的行数是 2026-12-28 核对的，前端的行数是 2026-12-25 量的。行数用于估算工作量，不作架构收益的依据。

## 1. 动机

引擎里没有一行认得任务、需求、里程碑，这一点早就做到了（ADR-051、ADR-230）。但它有另一套词汇，名字中立，实质是追踪业务往上抽象了一层：

- 引用字段上的 `trace`，四个取值 `derive`、`depends`、`related`、`affects`。“持有方等被指向方”就是“任务依赖任务”。
- 枚举字段上的 `done` 和 `dropped`，以及引擎由此推出来的生命周期字段（`role: lifecycle`）。
- 判断字段（`type: judgment`）里的判断句 `all <类型> [of <锚点>] [if] <P>`：两个量词、三种形状、四类对不上的原因。

引擎用它们算进展、未覆盖、无来源、阻塞、还没做完、重合、依赖成环、准则满不满足、到了没到。这些都是对文档含义的解释，却已经渗进了引擎的各个角落：

- 普通列表查询的 `unset` 条件里专门豁免作废文档（`src/lib/src/library/query.cpp`），`dropped` 不再只是追溯的事（ADR-280 自己写明“引擎从‘从不读 `done`’变成读 `dropped`”）。
- `Library::query` 每次对当前页逐篇跑 `JudgmentEvaluator` 和 `ReachedEvaluator`，把 `judgment`、`reached` 塞进文档摘要（`query.cpp:483-492`）。
- 列表和聚合查询认三个语义条件 `unreferenced.`、`unreached.`、`unmet.`，接口形状跟着判断规则一起变。

设计上的反复集中在这一层：

| 证据 | 数字与事实 |
|---|---|
| 决策记录 | ADR-280 到 ADR-297 共 18 条，14 条是判断。ADR-283 明说“不做解析器”，隔天 ADR-294、295 就长出作用域、量词、`all/any` 句式解析器和四类对不上原因 |
| 接口 | 判断每改一次，组和行的形状跟着改，主版本升到 5，还没发布（ADR-295） |
| 代码 | `trace.cpp` 加两个 `judgment.cpp` 共 1,653 行，约占库实现的 19%；`test_trace.cpp` 2,417 行 |
| 文档 | 设计文档 7.7 节提到判断的有 42 行，5.2 节 15 行，8.7 节 13 行 |

另一面，引擎对“节点和边”的支持目前只覆盖了一半：

- 边只有 frontmatter `ref`/`refs` 和文件夹层级。正文里的标准 Markdown 链接（`[文字](T-0001.md)`）在渲染时能跳，在分配编号时只被一段手写 `](` 字符串扫描拿去钉号（`src/lib/src/library/paths.cpp:152` 的 `documentNumberLinks`），**不进关系图**。
- `/api/doc/backlinks` 是 ADR-116 为将来的笔记呈现预留的端点，现在仍返回空数组（`src/lib/src/library/library.cpp:239`）。
- `documentNumberLinks` 有两个口径毛病：代码围栏和行内代码里写的 `` `](T-0001.md)` `` 会被误当成链接钉住号码；引用式链接（`[需求][r]` 配 `[r]: T-0099.md`）不含 `](`，**漏钉号码**——下次新建分到 `T-0099` 时，本来断掉的引用式链接会悄悄指向一篇新文档，违背 ADR-022。
- 纯页内锚点 `[见下文](#验收)` 现在是坏的：`resolveTarget` 把 `#` 前截成空串交给 `resolveRelative`，而 `resolveRelative` 对空目标返回 `false`（`src/lib/src/library/paths.cpp:114`），结果预览里把它标成 `LINK_UNAVAILABLE`（附件不可用）。
- 追溯图相关的死重已经不少：`trace.cpp` 里约 240 行建图、SCC 和拼环代码算出的 `RelationTrace.cycles`，前端 `lib/trace/graph.ts` 每次对 `depends` 都请求并放进 `index.cycles`，但所有非测试源码里**没有任何一处读 `index.cycles`**。

本提案的目标是：

1. 引擎成为一个稳定的**类型化文档图内核**：保留字段类型、身份编号、通用查询（第 B 层），认识三种原始边——字段引用、文件夹层级、正文标准 Markdown 链接。追溯和关系接口只提供原始邻接与成员数据，不提供任何派生名单。
2. 业务判断语义（`trace` 的业务取值、`done`、`dropped`、`independent`、判断句、生命周期、到了没到）写成 YAML 声明，由一份纯 TS 的语义运行时 `trace/v1` 解释；界面只读结果展示。
3. 命令行只做初始化和启动服务，删掉 `check` 和 CLI `export`；校验展示集中在浏览器，导出在浏览器里由同一个语义运行时生成。

## 2. 前提与目标

这份设计从四个前提出发：

1. **单机使用。** 一个知识库一个实例，浏览器和引擎在同一台机器上，没有多用户、远程访问和鉴权的需求。
2. **浏览器是唯一使用入口。** 命令行负责初始化库（`init`）和启动服务（`browser`），不做校验报告，也不做导出。不为了保留无浏览器的 `check` 钩子或 CI 自动导出，把语义留在 C++ 里或写两份。
3. **规模有边界。** 当前以单个知识库一万篇以内为设计规模。全量语义投影和编号集往返在这个规模下是合理的默认方案，是否接受以实测为准，并在引擎投影接口做完后立刻测量。
4. **现在是在定边界。** 不为了保留现有接口、命令或 YAML 的每一个字，把不同层的职责继续混在一起。确有必要的格式迁移和行为变化明确写出来。

因此，性能和旧格式兼容都要考虑，但它们不反过来决定语义必须住在 C++ 里。

目标有七条：

- 引擎只维护文件、身份、字段结构、引用与正文链接解析、原始关系图、结构校验、通用查询、排序、分页和快照。追溯与关系接口只出原始邻接、成员行和 `missing`，**不输出任何派生的文档编号清单**（不出 `unreferenced`/`unreached`/`uncovered` 名单，也不出环清单）。
- YAML 是类型语义的唯一声明来源：引擎对语义键只做 `extensions` 值级透传（另附键的行号表 `extensionLines`），不解释，也不在引擎和前端各存一份语义规则。
- 语义解释只有一份实现：一个纯 TS 模块 `trace/v1`，不读 Svelte 状态、不碰 DOM。徽章、组头、矩阵、筛选、语义问题列表、导出内容全调它。
- 一份规则绝不留两份实现（这是 ADR-267、ADR-297 两次实测漂移换来的约束，见第 8 节）。C++ 里的语义求值和求环代码在迁移完成后彻底删除。
- 删掉 `check` 不降低问题的可见性：配置问题、文档问题、视图配置问题、正文断链、语义问题在浏览器里有一个完整的集中入口，并且带准确的 `文件:行号`。
- 正文链接的解析与渲染共用同一套规则，承诺一条精确不变量：**在同一快照下，Markdown 链接语法（`MD_SPAN_A`）渲染出的 `<a data-tickink-doc>` 内部文档链接与 `@links` 出边一一对应（纯 `#锚点` 页内跳转除外，它不产边）；渲染出的带 `data-tickink-unavailable` 的链接对应 `@links` 的断链条目。** 图片 `![...]`（`MD_SPAN_IMG`）和原始 HTML `<a>` 标签不在 `@links` 范围内（原始 HTML `<a>` 会被 md4c 当 `MD_TEXT_HTML` 原样透传，不经过 `resolveTarget`，预览里也不带 `data-tickink-doc`，点击不会打开应用内文档，所以两边口径本来就一致）。
- 语义缓存只活一轮，但不让无关编辑白算：只改正文或改了不参与语义的字段时，复用已算好的语义结论。

## 3. 三层模型与命令行边界

系统按职责分成三层。后两层随同一个呈现插件发布，但概念上不能混成一层。

| 层 | 职责 |
|---|---|
| 引擎（C++ 库与宿主） | 文件、身份编号与墓碑、字段结构与值校验、引用解析（`ref`/`refs`）与正文链接解析、三种原始边与双向邻接、结构校验、通用查询/排序/分页/facets、快照、Markdown 渲染、附件安全、HTTP 与守卫、加载插件、`init` 与 `browser` |
| 语义运行时（纯 TS，`lib/semantics/`） | 读取并校验 `trace/v1` 声明，推导生命周期、分布、进展、覆盖、无来源、阻塞、还没做完、重合、依赖环（过滤作废后求 SCC）、准则满足、到了没到，产出带行号的统一语义问题列表，生成导出的表格内容与 CSV/Markdown 文本 |
| 界面（Svelte） | 展示、编辑、导航、颜色、徽章、筛选条件、轮次协调（按轮丢弃晚到的旧响应、合并保存后的投影刷新、切片差分缓存）、把语义条件换成编号集后请求列表、集中展示全部问题、触发导出文件下载 |

边界用一句话检验：

**会影响字节如何写入、身份如何分配、引用或链接如何解析、原始邻接如何产生的归引擎；只影响派生事实、语义名单、语义问题和导出表格内容的归语义运行时；只影响怎么显示、怎么交互、怎么协调轮次、怎么下载文件的归界面。**

| 现在的概念 | 去留 | 理由 |
|---|---|---|
| 编号、句柄、集合、墓碑、重扫、按键块改写、`rev`、备份 | 引擎 | 身份和写路径只能有一份实现，写错会损坏文件 |
| 字段类型（去掉 `judgment` 后的 9 种）、`required`、`default`、`values`、`managed`、通用排序、筛选、分页、facets | 引擎（第 B 层） | 它们决定文件里写什么算合法、值怎么比较大小，不含业务方向 |
| `ref`、`refs`、`of`、六种引用解析状态 | 引擎 | 这是字段边的存在与解析事实 |
| 文件夹层级（`@children`）与上下级能力字段 | 引擎 | 文件布局事实，规则沿用现状 |
| `symmetric`（新增，替代 `trace: related`） | 引擎 | 对称性改变双向读取、相关分组和去重，是图结构属性 |
| 正文标准 Markdown 链接（`@links`，新增）、`/api/doc/backlinks`、正文 `<编号>.md` 链接钉号 | 引擎 | 提取和解析需要全库 `byPath`/身份索引；钉号决定新建分配哪个号码；链接解析必须与渲染一致 |
| `POST /api/projection`、编号集查询、`hasIssues` 结构过滤、`/api/trace` 的 `missingOnly=1` | 引擎 | 给语义运行时和界面汇总提供原始边、交集排序分页和纯结构过滤 |
| `trace` 的业务取值（`derive`/`depends`/`affects`）、`done`、`dropped`、`independent`、判断句求值、生命周期字段推导、到了没到 | 语义运行时（`trace/v1`） | 它们只改变对文档含义的解释 |
| 进展、分布结论、未覆盖、无来源、阻塞、依赖成环等一切派生名单与统计 | 语义运行时 | 从原始边和投影字段值按 `dropped` 过滤后计算；引擎不再输出这类名单 |
| `label`、`labels`、`sections` | 界面读取，本期引擎继续规范化输出 | 改动最小，前端显示名与分栏逻辑不动 |
| `ask`、`placeholder`、`focus` | 界面读取，放进字段 `extensions` 透传（行号进 `extensionLines`） | 只影响新建表单和焦点，引擎不再校验也不发问题码 |
| `views`、`defaultView`、`colors` | 界面读取，引擎继续原样透传 | 现状已经如此（ADR-106） |
| `bodyTemplate`、`attachments`、`render.rawHtml` | 引擎 | 前两个决定新建写入的正文和上传/提供目录（安全白名单），`rawHtml` 决定 md4c 解析选项 |

### 引擎只出原始事实，语义口径只在 `trace/v1` 里算

既然引擎追溯/关系接口不再输出任何派生名单，提案旧稿里“原始清单和语义清单名字相近”的风险就**从结构上消除了**：全系统只有 `trace/v1` 一处会产出“未覆盖”“无来源”“依赖成环”等语义名单。只剩两类东西需要区分清楚名字：

- **跨文档关系读取（引擎追溯/关系接口）**：只给邻接和成员——`groups`（目标 → 全部 `valid` 持有方，含作废）、`holders`、`total`、第一页 `items`、显式 `by` 指定的 `distribution`（`FieldFacet`）、解析失败的 `missing`/`missingInfo`。没有 `unreferenced`、没有 `unset` 名单、没有 `cycles`。引擎连 `components`（Tarjan SCC）都不保留。
- **单文档列表筛选与聚合（引擎通用查询）**：保留 `unset.<字段>` 条件和 `FieldFacet.unset` 计数，因为它们只是“这一篇的这个字段是不是没值（键缺失、`null`、空列表）”的单篇判断，筛选条的“未设置”片（`FilterBar.svelte`）和看板“其他”栏计数（`lib/board/board.ts`）在用。`query.cpp` 去掉 `dropped` 豁免后，作废文档字段为空也算 `unset`，所有字段类型口径一致。**注意写了不存在编号的引用字段不算 `unset`**（它有值，只是断链）。

`trace/v1` 从原始边、原始字段值和投影计算所有语义结论：

- 语义“无来源”：字段原始值为空（不是断链）且**持有方不作废**。
- 语义“未覆盖”：在排除作废持有方后没有任何有效入边的非作废目标文档。必须从原始 `holders`/边集合重算——作废的持有方可能指着目标，只看“持有方非空”会误判。
- 依赖成环：在排除 `dropped` 节点后的 `trace: depends` 有向边上做迭代 Tarjan SCC（只算自指到包含持有方自身类型的 `depends` 关系，前置条件与 ADR-293 一致）。
- 判断句里的 `has <字段>`：看有效链接边（`valid` 且两端不作废、目标在判断宇宙内），不看原始字段字符串非空；`has` 与 `unset` 因此区分干净。

`@links` 的结构口径：

- `@links` 是正文 Markdown 超链接解析到内部文档的边，**跨任意类型、跨任意集合，不看 `of`**。
- `@links` 不进 `trace/v1` 的任何判断（不算覆盖、不算进展、不算无来源、不参与依赖阻塞和依赖成环）。它是“提及与跳转”，不是声明出来的落实或依赖关系。
- `@links` 断链（写了链接但解析不到内部文档）**只挂在追溯组和 `/api/trace` 的 `missing`/`missingInfo` 里，不挂进 `doc->issues`**。原因：`doc->issues` 在 `buildDocument` 时生成，而单篇保存的快速换快照路径 `applyWritten`（`scan.cpp:504`）只换当前这一篇条目；跨文档断链放进去会在目标文件变动后过期。放在图层按当前快照现算永不过期，也和渲染时的预览结果天然一致。
- 纯页内锚点（`#小节`）在预览里解析到当前文档并正常跳转（带 `anchor`），但在图上**不产生边**（避免页内跳转变成自环）。显式写 `[自己](T-0001.md)` 指向自己的边照常保留（按一条普通边去重）。

## 4. YAML 的格式

### 4.1 类型语义有明确的解释器和版本

类型文件增加一个类型级声明：

```yaml
semantics: trace/v1
```

它表示这个类型使用哪一套语义、由哪个解释器解释。引擎把它放进类型级 `extensions` 透传，不执行它。

**启用规则（fail-closed，不猜）：**

- 没有声明 `semantics: trace/v1`（没写，或写了别的版本名）的类型，不启用 `trace/v1`：不推导生命周期、没有 `dropped`/`done` 概念、不对它字段上的语义键做解释。
- 一个类型没写 `semantics: trace/v1`，却在 `extensions` 里出现了 `trace`、`done`、`dropped`、`independent`、`judgment` 中的任何一个：语义运行时报告警告 `TYPE_SEMANTICS_MISSING`（`reason` 取默认值表示本类型缺声明），**不根据这些键猜测启用**。
- 关系级 `trace` 判断（进展、覆盖、无来源、阻塞、还没做完、重合）要求**关系的另一头（目标类型）也声明了 `semantics: trace/v1`**：若字段 `trace` 指向的 `of` 目标类型没声明 `semantics: trace/v1`（多类型 `of` 混杂组本来就按 ADR-277 不下判断；单一目标类型没声明时同理），该关系组在界面上只列原始成员和断链，不挂 `trace/v1` 判断徽章，同时语义运行时给出提醒 `TYPE_SEMANTICS_MISSING`（`reason: 'target'`，参数带 `field` 和未启用的 `targetType`，文案说明“目标类型未声明 `semantics: trace/v1`，本条关系只展示成员、不做语义判断”）。这样“一端启用、一端没启用”的半吊子配置不会算出半真半假的结论，用户也能在设置页一眼看到原因。
- **判断句求值宇宙（参与判断的文档集合）只包含声明了 `semantics: trace/v1` 的类型的文档：**
  - 判断句在 `<类型>` 位置（`all`/`any` 后）或 `has <类型>.<字段>` 里点名了一个**不存在、或存在但没声明 `semantics: trace/v1`** 的类型：报语义警告 `DOC_CONDITION_INVALID`，`problem` 取新值 **`semantics`**（文案明确区分“类型不存在”和“类型未声明 `semantics: trace/v1`”——参数里带 `name` 类型名，文案函数按 `name` 是否在类型表或在 `problem` 分支写清两种原因，统一用 `problem: 'semantics'` 配清晰文案即可），求值结果为 **`met: null`（判不了）**，绝不退回全库、绝不因空集算满足；若它指着某个目标文档，该目标的“到了没到”把这条计入“判不了”条数。
  - `has <字段>`（不带 `<类型>` 的自身引用字段）本身只要求字段是 `ref`/`refs`；沿有效边找到的目标文档若属于未声明 `semantics` 的类型，不报错，但因为它不在判断宇宙内，**不计入满足项**（例如多态引用链到一篇普通笔记，笔记不参与准则判定）。
- 另一个呈现可以忽略 `trace/v1`，也可以支持同一版本语义；不能给同一组键另起一个互相矛盾的定义。`views` 仍然是集合上的界面配置，不属于类型语义。

### 4.2 结构、语义和界面写在各自的键上

```yaml
# types/requirement.yaml
semantics: trace/v1
label: { zh-CN: 需求, en: Requirement }
fields:
  title:
    type: string
    required: true

  state:
    type: enum
    values: [draft, reviewing, accepted, released, rejected]
    done: [released]        # trace/v1：哪些取值算做完
    dropped: [rejected]     # trace/v1：哪些取值算作废

  source:
    type: ref               # 引擎：一条边，文件里存一个编号
    of: requirement         # 引擎：另一头的期望类型
    trace: derive           # trace/v1：衍生、落实、细化

  related:
    type: refs
    of: requirement
    symmetric: true         # 引擎：相互关系，写一头就够，两头都写算一条（进相关组、并组去重）

  note_ref:
    type: string
    ask: true               # 界面（extensions 透传）：就地新建表单里问这一项

  condition:
    type: string            # 引擎：普通单行字符串
    judgment: true          # trace/v1：这是判断句，按判断句文法校验和求值
```

一条 `ref` 关系仍只存一处，名字仍是“类型.字段”，反向邻接由引擎读出，不另开关系清单。正文链接 `@links` 不需要在 YAML 里声明，所有类型天然都有。

`trace` 归 `trace/v1`，只剩三个业务取值：

| 取值 | 意思 |
|---|---|
| `derive` | 持有方从被指向方衍生、落实、细化 |
| `depends` | 持有方等被指向方 |
| `affects` | 持有方作用于被指向方 |
| 不写 | 普通的有向关系，只展示关系，不附加 `trace/v1` 的方向判断 |

原来的 `trace: related` 改成 `symmetric: true` 归引擎：引擎用它做双向读取、相关组（`Related` 段）的对面字段配对、并组和去重。引擎现有 `trace: related` 的代码路径原样保留这套配对和去重算法，只把触发条件从 `field.trace == Trace::Related` 换成 `field.symmetric`（例如 `src/lib/src/library/trace.cpp:316`、`:350` 及其下游分支）。

判断字段改成结构类型加语义标记：

```yaml
condition:
  type: string
  judgment: true
```

`type` 是封闭集合（9 种），`type: stirng` 照旧是引擎结构错误 `TYPE_FIELD_TYPE_UNKNOWN`。`judgment: true` 由 `trace/v1` 校验，引擎只按单行字符串处理它：

- `judgment` 的值必须是布尔 `true`，且所在字段的 `type` 必须是 `string`。写错（`judgment: yes` 等非布尔值，或写在 `enum`/`ref` 等其他类型字段上）报语义警告 **`TYPE_FIELD_JUDGMENT_INVALID`**（行号取 `extensionLines.judgment`），该标记按未声明处理：字段退回普通字符串编辑与显示，不作判断字段求值，也不对该字段的值发 `DOC_CONDITION_INVALID`。
- 同一类型至多一个**有效的** `judgment: true` 字段；有效判断字段多于一个时报 `TYPE_FIELD_JUDGMENT_MULTIPLE` 且整类不出判断结论。

### 4.3 键的归属

引擎需要解释的核心结构键只有：

- 字段上的 `type`、`required`、`default`、`values`、`labels`、`label`、`of`、`managed`、`symmetric`；
- 类型一级的 `label`、`sections`、`attachments`、`bodyTemplate`（`label`、`sections` 继续规范化输出）；
- `collection.yaml` 的 `type`、`idPrefix`、`idFormat`、`idWidth`、`storage`、`render`，以及原样透传的 `views`、`defaultView`。

引擎放进 `extensions` 透传、自己不解释的键：

- 类型一级：`semantics`，以及除上述核心键和 `fields` 以外的其余顶层键。
- 字段一级：`trace`、`done`、`dropped`、`independent`、`judgment`、`ask`、`placeholder`、`focus`，以及字段定义里其余未被核心占用的键（未声明扩展键照旧不警告，和 ADR-058 的习惯一致）。

`bodyTemplate` 留在引擎，因为新建文档没给正文时，它直接决定写进文件的字节。`label`、`labels`、`sections` 本期继续按现状规范化输出，不挪进 `extensions`。

`trace/v1` 从 `extensions` 读取：`semantics`、`trace`、`done`、`dropped`、`independent`、`judgment`。为了让前端各处都遵守“没声明 `semantics: trace/v1` 就不生效”，`lib/semantics/` 提供一组统一的声明读取辅助函数（如 `traceKindOf`、`doneValuesOf`、`droppedValuesOf`、`judgmentFieldOf`、`lifecycleFieldOf`），内部先检查类型的 `extensions.semantics === 'trace/v1'`；界面组件不绕过这些函数直接去读 `field.extensions.trace` 这类键。

界面读取：

- 规范化的 `label`、`labels`、`sections`；
- `field.extensions` 里的 `ask`（`=== true` 生效）、`focus`（`=== true` 生效，多个取第一个）、`placeholder`（非空字符串时用于必填 `string` 的占位初值）；
- `collection.views`、`defaultView` 和视图内的 `colors` 等。

### 4.4 值透传 `extensions` 与行号表 `extensionLines`

`/api/types` 返回规范化的结构声明，并在类型和每个字段上各带两样东西：

- `extensions`：**纯 `FieldValue` 映射**（JSON 里恒为对象，没有扩展键时是 `{}`），键为 YAML 键名，值为 `fieldValueOf(const ConfigValue&)`（`convert.hpp:11`，与 `collection.yaml` `views` 同一套转换，`validate.cpp:558`）转出的 `FieldValue` 编码。不混入行号字段，前端业务逻辑拿到的就是干净的 YAML 值。
- `extensionLines`：**键名 → 行号（1 起始整数）** 的映射（C++ 里用 `std::map<std::string, int>` 或保序 `vector<pair<string, int>>`，JSON 里也是对象，空时为 `{}`）。在 `type_loader.cpp` 把某个键放进 `extensions` 的同一处，顺手写 `extensionLines[key] = Issue::toLine(childConfigValue.line)`——`ConfigValue` 本来就带 `line`（`src/lib/include/tickink/frontmatter/value.hpp:29`，0 起始，`Issue::toLine` 负责转成 1 起始，`type_loader.cpp:111` 对 `ofLine` 就是这么做的）。

`extensionLines` 就是现在 `FieldDef.ofLine`、`FieldDef.independentLine`（`types.hpp:62,85`）那种“单键行号字段”的推广：核心键 `of` 仍保留 `ofLine` 给引擎的 `TYPE_FIELD_OF_INVALID` 用；`independentLine` 删除，由 `extensionLines["independent"]` 取代。成本是每个扩展键在 JSON 里多十几字节（一个类型几个键，整份类型表只多几 KB），换来的是**语义运行时报告问题时能给出精确的 `types/task.yaml:20`，而不是行号 0**：

- `trace/v1` 报类型 YAML 里的字段级语义问题时，`line` 取 `field.extensionLines[key]`（键的准确行），`file` 取 `type.file`（如 `types/task.yaml`）；报类型级问题（如 `TYPE_SEMANTICS_MISSING` 本类型缺声明、`TYPE_FIELD_JUDGMENT_MULTIPLE`）的 `line` 取 `type.extensionLines.semantics` 或出问题判断字段的 `type.extensionLines.judgment`（取不到时才给 `0`），直接喂给现有 `<IssueList>` 组件显示。
- **文档 `.md` 里的判断句行号由投影响应提供**：`extensions`/`extensionLines` 只覆盖类型 YAML；TS 在浏览器里没有文档 frontmatter 的解析树，而引擎内部有现成的 `KeyBlock.keyLine` 和换算函数 `lineOf`（`validate.cpp:45-47`，`contentFirstLine + keyLine + 1`）。`/api/projection` 的每个文档项顺带带上 `path`（文档相对路径，作 `Issue.file`）和 `fieldLines`（本次请求字段名 → 该键在 `.md` 里的 1 起始行号，只对请求的字段算）。这样判断句问题在文档上的报错也是精确的 `tasks/T-0001.md:5`，不用在文档摘要里加全字段行号（见 6.3）。
- `extensions` 不保留 YAML 引号、注释。类型文件本身的编码合法性仍由引擎保证（`TYPE_ENCODING` 等结构问题照旧报），所以放进 JSON 的键和字符串标量都是合法 UTF-8，不会触发 `nlohmann::json::dump()` 抛异常。
- 引擎不校验 `extensions` 里的语义和界面提示，`/api/types` 的 `valid` 继续只表示**结构**是否有效。
- 界面提示 `ask`、`placeholder`、`focus` 写错时，界面按“未声明”处理（`ask`/`focus` 非 `true` 即无效，`placeholder` 非字符串即无效），不单独发问题码。

### 4.5 格式迁移与行为变化

**类型 YAML 的三项手动迁移（文件要改）：**

1. 使用追踪语义的类型文件加 `semantics: trace/v1`；
2. `trace: related` 改为 `symmetric: true`（写在引用字段上）；
3. `type: judgment`（以及兼容别名 `type: condition`）改为 `type: string` 加 `judgment: true`。引擎不再认 `judgment` 和 `condition` 字段类型 token，旧写法不迁移会被报 `TYPE_FIELD_TYPE_UNKNOWN`，所以必须同步改种子和手册。

其余文档 frontmatter 和正文内容不需要批量改写。已有库的手动迁移步骤写进 `plugins/tracker/README.md` 的“已有知识库”各节，并把 README 里所有“改完跑一次 `tickink check`”的指引改成：**在浏览器里点“重新读取”（强制 `refresh=1` 重扫）或等两秒节流重扫后，到设置页的“问题汇总”里查看全部配置、文档和语义问题**（问题后面都带 `文件:行号`）。运行中的实例改 `types/*.yaml` 后按 mtime 变化会重新加载类型，不需要重启进程。

**正文行为的两处修正（不用改已有文件，但要写进说明）：**

1. 正文里已有的标准 Markdown 链接自动成为 `@links` 边并计入 `backlinks`；以前 `trace` 面板不显示它们，升级后各文档的追溯面板/追溯视图会多出“正文链接”和“正文引用”两组（空则不画）。
2. 纯 `#锚点` 链接以前被误报为 `LINK_UNAVAILABLE`，修正后正常页内跳转、不再报该警告；行内代码/代码块里的 `](编号.md)` 不再钉住号码，引用式链接的 `<编号>.md` 目标开始正常钉号。一个库里若以前因为代码块误钉而跳过了某些号码，升级后这些号码恢复可分配，不影响已有文档。

## 5. 引擎提供什么

| 功能 | 为什么在引擎 |
|---|---|
| 编号和身份：分配序号、删除留墓碑、撞号报错、路径型句柄 | 联系靠编号表达，两处分配就会连错 |
| 重扫：按修改时间和大小的快路 | 状态在引擎 |
| 结构校验：编码、frontmatter 结构、必填、9 种字段类型的值、引用解析六种状态与类型期望 `of` | 文件会在外面被改，结构不合法时引擎不能安全改写，列表要给出结构警告与 `editability` |
| 写路径：新建、改、删，只动被改的键块，`rev`，覆盖前留副本，`managed` 时间戳，`bodyTemplate` | 写错会损坏文件。新建/保存响应本来就带完整 `DocSummary`（含 `fields`，见 10.4） |
| 通用查询：条件（`in`/`has`/`unset`/`other`/`from`/`to`/`tag`/`folder`/`keyword`）、`hasIssues`、编号集查询、排序、分页、facets | 要在有索引的一侧做；`unset` 只是单篇字段为空的判断，不含跨文档名单 |
| 原始图：字段引用边、`@children` 目录边、`@links` 正文链接边；双向邻接（目标 → `holders`、源 → 出边目标）、成员行、`missing`/`missingInfo`；`by` 显式指定的枚举 `distribution` | 要从全库索引和同一份快照上算。只出原始邻接，不出派生名单，不跑 SCC |
| 反向链接 `Library::backlinks`（`/api/doc/backlinks`） | 返回正文链接到指定文档的来源文档摘要，跨类型跨集合；也是给未来笔记呈现准备的基础能力 |
| Markdown 渲染、链接目标解析（`resolveTarget`）、正文链接提取、附件白名单与上传 | 链接解析要全库索引；md4c 已在库里，抽链接与渲染共用同一解析器和选项才一致；附件是安全边界 |
| 宿主：HTTP 和请求守卫、加载插件、静态资源、`init`、`browser`（含 `<呈现> browser`）、`--help`/`--version`、单实例 | 启动和文件初始化的薄壳 |

不再提供：

- 进展、生命周期分布、未覆盖、无来源、阻塞、还没做完、重合等一切语义结论和组头统计（改由 `trace/v1` 从投影和原始边算）；
- 准则的求值、级联候选和到了没到；
- 生命周期字段的推导（`role`）、`TraceRow.lifecycle`（行状态由界面按 `trace/v1` 给的生命周期字段名从投影取值，或调 `/api/trace/rows?by=<枚举字段>` 用现成的 `value` 字段）；
- `/api/judgments`；
- 列表和聚合参数里的 `unreferenced.`、`unreached.`、`unmet.`（`Condition::Op` 里的对应分支与 `judge()` 一并删除；这三个名字只作为前端地址栏里的语义条件词汇保留给界面自己解释，不再传给引擎）；
- **关系与追溯响应上的派生名单和环**：`RelationTrace.unreferenced`、`RelationTrace.unset`、`RelationTrace.cycles`、`TraceGroup.cycle`、`TraceCycle` 类型、`TraceService::unreferenced`、`TraceService::unreached`、`withCycles` 参数、`/api/trace` 的 `cycles` 查询参数，以及 `trace.cpp` 里只服务于它们的 `Graph`、`graphOf`、`components`（SCC）、`Dependency`、`dependenciesOf`、`cycleOf`、`cycleFrom`、`cyclesIn`（约 240 行）。`reachOf`（`trace.cpp:419-429`）只收集类型集合给 `expandable` 用，保留；
- `FieldType::Judgment` 和 `condition` 别名；`DOC_FIELD_INVALID` 不再因判断句切不出而拦截保存；
- `tickink check` 子命令（连同 `DOC_REF_CYCLE` 问题码和 CLI 的环汇总逻辑）；
- `tickink export` 子命令（表格生成和格式化搬到 TS 语义运行时，文件下载搬到界面）；
- 旧的 `documentNumberLinks` 函数和 `bodyRefs` 字段名（换成 md4c 提取的真实链接目标列表 `bodyLinks`）。

### 5.1 正文 `@links` 的处理管线

整个管线分三段，每段的缓存和一致性来源都只有一处。这一块完全独立于 `trace/v1` 语义迁移，可以单独先开发、先上线、先验收。

**第一段：提取（扫描缓存层，只在文件变化时跑）**

- 在 `render` 模块新增 `extractMarkdownLinks(std::string_view markdown, bool rawHtml)`（声明放 `src/lib/include/tickink/render/render.hpp`，实现放 `src/lib/src/render/render.cpp`）：用 md4c 解析正文，flags 与 `renderMarkdown` 完全一致（`render.cpp:520-522` 的公共标志加按集合 `render.rawHtml` 决定的 `MD_FLAG_NOHTML`），只收 `MD_SPAN_A` 的 `info->href`，经现有的 `attributeToText`（`render.cpp:107`）还原实体后收进 `std::vector<std::string>` 返回。不拼 HTML，不调 `LinkResolver`。
  - md4c 天然排除代码段、行内代码和围栏里的假链接；脚注引用是 `MD_SPAN_FOOTNOTE_REF`、图片是 `MD_SPAN_IMG`、原始 HTML `<a>` 是 `MD_TEXT_HTML`，都不是 `MD_SPAN_A`，不会被收进来；引用式链接、`<...>` 包裹带空格的目标、链接标题、百分号和实体编码都按 CommonMark 规则处理。
- `CachedFile`（`scan.cpp:34` 附近）和 `DocumentData`（`src/lib/include/tickink/model/document.hpp:36`）把 `bodyRefs` 替换为 `bodyLinks`（原始目标字符串列表，按出现顺序保留，去重在解析成边时做）。`parseDocument`（`scan.cpp:129-145`）在 `split.ok` 时用 `substr(split.bodyStart)` 提取，位置与现在调 `documentNumberLinks` 相同。
- 未改动的文件重扫直接复用 `CachedFile`（`scan.cpp:106`），**不重复跑 md4c**。`rawHtml` 属于集合配置，集合配置变化本来就走全量重建（ADR-215），所以按集合的 `rawHtml` 缓存提取结果不会失效错误。
- `applyWritten`（`scan.cpp:502`）和 `write.cpp`（约 `:848`）在正文改写后同样调 `extractMarkdownLinks` 填 `candidate->bodyLinks`。

**第二段：钉号（分配编号时，共用解析规则）**

- `pinnedIdentityKeys`（`src/lib/src/library/write.cpp:166-192`）对 `bodyLinks` 里的每个目标提取其中的 `<编号>.md` 形式（无 `/`、去 `#`/`?` 后缀、百分号解码后主干是合法 `DocNumber`），跳过这些号码。这个判定抽成一个小函数（如 `bodyNumberLinkStem(target)`），与 `resolveTarget` 第 2 步共用，保证“渲染时按编号找的链接”和“钉住号码的链接”是同一批。
- 效果：代码段里的假链接不再误钉号；引用式链接 `[r]: T-0099.md` 里的悬空编号会被正确钉住。带路径的相对链接（如 `../req/REQ-001.md`）与现状一致不单独钉号。

**第三段：解析成边（图层按当前快照现算，不建常驻反向索引）**

- 把 `src/lib/src/library/library.cpp:62` 的 `resolveTarget` 重构为一个不依赖 HTML 渲染器的纯解析函数（返回 `{ kind: LinkTarget::Kind, docIndex 或 docId, anchor, reason, pureAnchor }` 或等价小结构）：
  - 纯 `#锚点`（`#` 前部分为空、且以 `#` 开头）→ 解析为当前文档自身，`anchor` 为片段，`pureAnchor = true`，不是 `Unavailable`；
  - `Kind::Document` → 给出目标在 `state.docs` 里的下标（或句柄）与 `anchor`；
  - `Kind::Unavailable` → 给出断链原因：若原始地址是 `<编号>.md` 形式，`resolveTarget` 第 2 步调过 `resolveRef`，把 `RefResolution` 的 `NotFound`/`Deleted`/`Ambiguous` 映射成 `reason` 的 `notFound`/`deleted`/`ambiguous`；路径解析不到的统一给 `notFound`。
- `Library::render` 继续调这个函数，把 `Kind::Unavailable` 的结果转成 `RenderWarning{LINK_UNAVAILABLE, target}` 附在渲染响应里（外部链接和附件照旧，纯 `#锚点` 因不再 `Unavailable` 自然也不再报警告）。这样第 2 节的精确不变量天然成立。
- 图查询（`TraceService` 内纯结构部分）在需要 `@links` 时调同一个纯解析函数，对每个来源文档的 `bodyLinks`：
  - `Kind::Document` 且 `pureAnchor == false` → 记录一条 `(源下标 → 目标下标)` 边；按 `(源, 目标)` 去重，一篇正文链接同一目标三次只算一条边；
  - `Kind::Unavailable` → 记入来源文档的 `missing`（原始写的 `target` 字符串）和 `missingInfo`（`ref` 为原始链接地址、`reason` 为上面的原因、`target` 为空；前端显示“找不到这篇文档”并列出原始地址 `ref`）；
  - `Kind::External`、`Kind::Attachment` → 既不产文档边也不进 `missing`。
- 成本与缓存纪律：
  - 一次 `TraceService` 请求内若需要 `@links` 的反向邻接（例如批量节点 `traces` 的下游 `links` 组、`down:@links` 组、`backlinks`），**按需对快照里的 `bodyLinks` 解析一遍并建立本次请求内的反向映射，整批节点/整次请求共用**，不逐节点全库扫。
  - `/api/trace?relation=<type>.@links` 只需要 `<type>` 类型各集合里文档的出边（`holders` 限定为该类型的源文档，`groups` 按全库目标文档汇总），只解析该类型文档的 `bodyLinks`。带 `missingOnly=1` 时更省：只返回解析失败的 `missing`（`groups` 为空对象数组或空列表、`distribution` 不算），供设置页“正文断链”按需加载，不用把全库邻接拉进浏览器。
  - 不在 `LibrarySkeleton` 或跨快照缓存里常驻反向链接索引，守住 ADR-248“反向索引取决于正文内容、不进骨架”的内存纪律。外部挪动文件后路径变了，下一次快照按新路径现算，`byPath` 找不到的链接自然进 `missing`，没有过期问题。
  - `TraceRow.expandable` 继续用现有的结构判据（`reachOf` 判断有引用字段、有类型向它写引用、或有编号），不为它额外扫描全库 `@links`；无编号但自身有正文出链的节点可以把“自身 `bodyLinks` 非空”并入 `expandable`（只读自身字段，零额外扫描）。

### 为什么 `tickink check` 可以整个删掉

核对过 `runCheck`（`src/host/src/cli.cpp:380-441`）的实现后，可以确认它**没有任何一项独有的校验结果**：

| `check` 的输出 | 代码来源 | 现有浏览器接口里对应的数据 |
|---|---|---|
| 配置问题（类型 YAML、集合 YAML、`DOC_PARENT_MISSING`） | `info.issues` = `skeleton->configIssues`（`validate.cpp:614-620` 汇总全部类型和集合 `issues`，`:677` 把缺上级问题也推进来） | `GET /api/library` 的 `issues` 就是这份 `configIssues`（`library.cpp:153`），首页 `Home.svelte:160` 已经在用 `<IssueList>` 显示它 |
| 每篇文档的全部问题（含文件名错误、frontmatter 损坏、重复编号的路径句柄文档、断引用等） | 对每个集合调 `library.query` 翻页读 `doc->issues` | 正是 `/api/collection/docs` 背后的同一个 `library.query`；`matches`（`query.cpp:351`）不排除任何坏文档；引擎再加 `hasIssues=1` 后前端按 `total` 翻页即可只拉有问题的文档 |
| `trace: depends` 的循环依赖 `DOC_REF_CYCLE` | 对 `depends` 字段调 `library.relation(..., cycles=true)` | 迁移后改由 `trace/v1` 在前端算（过滤作废后的依赖环），在设置页语义问题和追溯组头直接显示 |

另外：

- CI（`.github/workflows/ci.yml`）不调用 `tickink check`；它只用 CTest 和 `npm run check`。
- `check` 从来查不了 `views` 里的视图配置（`groupBy`、矩阵 `link` 等，ADR-106、ADR-119），`design.md:662` 和 `dev_manual.md:172` 都写明这层要看界面和前端 `seed.test.ts`。所以“提交前跑一条 `check` 就把配置查全”本来就不成立。
- 保留一个“只查结构的 `check`”反而有害：用户在终端看到 `0 error(s)`，打开浏览器却看到判断句和语义声明错误，又得记“命令行的 check 只管一半”。
- 唯一真正拿它当工具用的地方是性能测量前让杀毒软件把新文件首扫一遍（`docs/dev_manual.md:148` 等）。预热改成一段直接读文件的 Python/Node/PowerShell 命令即可，不需要引擎解析 YAML。

## 6. 接口

接口是破坏性变化，但**并入尚未发布的第 5 版，`kApiVersion` 维持 `5` 不变、`manifest.json` 的 `requiresApi` 也维持 `5` 不变**（已用 git 核实：`v0.1.0` tag 里 `kApiVersion` 是 `1`，且当时还没有插件 `manifest.json`；第 5 版从未发布，旧的外部插件无论 5 还是 6 都会被 `requiresApi` 检查跳过并给警告，结果一样，所以不动版本号）。

### 6.1 删除、新增和变瘦

**删除：**

- `GET /api/judgments`（连同 `server.cpp:275` 的注册、`api.cpp:561` 分支、`Library::judgmentOptions` 及序列化）；
- GET 列表和聚合参数里的 `unreferenced.`、`unreached.`、`unmet.`（`parseQuery` 与 `Condition::Op` 同步删除）；
- `/api/trace` 的 `cycles` 查询参数，以及 `RelationTrace` 上的 `cycles`、`unreferenced`、`unset`、`unmet`、`unreached`、`trace` 字段；`TraceGroup` 上的 `cycle` 字段。

**新增：**

- `POST /api/projection`：一次取齐语义投影和原始边（见 6.3）；
- `POST /api/query/docs`、`POST /api/query/facets`：支持大编号集、普通条件、`hasIssues`、排序和分页的请求体查询（见 6.4）；
- 通用查询加 `hasIssues` 过滤（GET `hasIssues=1` 与 POST 请求体字段都支持）。

**变瘦：**

| 接口/结构 | 去掉的 | 留下的与说明 |
|---|---|---|
| `/api/doc/trace`、`/api/doc/traces` 的组（`TraceGroup`） | `nonDropped`、`lifecycleDistribution`、`judged`、`reached`、`progress`、`uncovered`、`unsourced`、`blocked`、`pending`、`overlap`、`cycle` | 纯结构字段：`key`、`side`、`kind`（新增 `Links`）、`holderType`、`field`、`targetTypes`、`ids`、`collections`、`inbound`、`total`、`items`、`missing`、`missingInfo` |
| 追溯里的行（`TraceRow`） | `lifecycle`、`dropped`、`judgment`、`reached` | `id`、`number`、标题、类型、集合、`folder`、`canHaveChildren`、`childFolder`、`hasErrors`、`value`（`by` 指定时）、`expandable` |
| `/api/trace`（`RelationTrace`） | `trace`（`std::optional<Trace>`）、`unset`、`unreferenced`、`cycles`、`unmet`、`unreached` | `type`、`field`、`list`、`targetTypes`、`groups`（`id`、`total`、`holders` 含全部 `valid` 源文档、`by` 给时的结构 `distribution`）、`missing`。`missingOnly=1` 时只返回 `missing`（`groups` 为空数组、`distribution` 不算） |
| 文档摘要（`DocSummary`） | `judgment`、`reached` | 其余结构字段不变（`fields`、`issues`、`hasErrors`、`editability`、`title`、`tags`、`number` 等照旧；`PATCH`/`create` 响应继续带完整摘要） |
| `/api/types`（`TypeDef`、`FieldDef`） | 引擎解释输出的 `trace`、`role`、`done`、`dropped`、`independent`，字段的 `ask`/`placeholder`/`focus`/`independentLine` 等顶层字段，`judgment` 字段类型值 | 规范化的核心声明（含 `symmetric` 布尔、保留 `ofLine`）+ `extensions` + `extensionLines`（后两者恒为 JSON 对象）；`valid` 只表示结构有效 |

**关于 `kind: "links"` 的 `TraceGroup` 具体填法：**

在 `model/trace.hpp` 加常量 `inline constexpr char kLinksRelation[] = "@links";`，`TraceGroup::Kind` 增加 `Links`（序列化字符串 `"links"`）：

- **上游组（本页正文链接到谁）**：`key = "up:@links"`、`side = Upstream`、`kind = Links`、`holderType` = 本篇类型、`field = ""`。
  - `items`/`total`：给本篇解析成功的出边目标行。因为正文写的是路径不是编号，**`ids` 为 `null`**（和 `down:@children` 按条件取不给 `ids` 一样），前端 `rows.ts` 现有逻辑因此不会把它显示成“未设置字段”空组文案。
  - `targetTypes`：列出的目标涉及的去重类型列表，仅作信息参考；不给分布和任何判断。
  - `inbound`：空（正文任意位置链接没法表达成单个 `in.<field>` 列表条件，不给“在表格中查看”条件）。
  - `missing` / `missingInfo`：本篇正文里没解析成内部文档的链接，`missingInfo.ref` 填原始写的链接地址，`reason` 为 `notFound`/`deleted`/`ambiguous`，`target` 为空。前端照 `ref` 断链的样子列出“找不到这篇文档”并展示原始地址 `ref`。
  - 没有有效出边目标且 `missing` 为空时不生成这一组（或生成空组由前端不画，沿用现有空组规则）。
- **下游组（谁从正文链接到本页）**：`key = "down:@links"`、`side = Downstream`、`kind = Links`、`holderType = ""`（跨类型来源）、`field = ""`。
  - `items`/`total`：列出来源文档行（跨类型跨集合混合，`total` 是全量数，`items` 仍是第一页最多 50 条）；没有入向链接时不画。
  - `ids` 为 `null`、`inbound` 为空、`missing` 为空，不给“在表格中查看”跳转（`lib/trace/relations.ts` 对 `kind === 'links'` 返回 `null`）。
- 两组都放在上游段/下游段的字段组之后（建议 `up:@links` 排在 `up:<字段>` 各组之后、`down:@links` 排在 `down:<字段>` 各组与 `down:@children` 之后，位置固定即可）。组标题不走字段 `label`，由前端 `head.ts` 按 `kind === 'links'` 和方向给本地化文案：上游“正文链接”，下游“正文引用”。

**追溯组上的语义结论和统计怎么回到界面上（不经过引擎）：**

引擎给组提供成员（第一页 `items`、`total`）和断链（`missing`），界面需要的组头分布、进展、未覆盖/无来源/阻塞/成环/重合/判断统计由 **`lib/semantics/` 在投影缓存（全量边，不是第一页 `items`）上按组的关系与节点算出**。这一点必须写死：**组头统计和比例永远按整组算，不能拿第一页最多 50 条的 `items` 去数**，否则组里超过 50 篇时比例就错了。前端数据协调层用同一个节点的 ID 和组的 `key`（如 `up:requirement`、`down:tasks:requirement`、`up:depends`）从 TS 语义结果里查出整组结论，和引擎的 `items` 合成组件视图模型。

**`/api/trace` 的 `field` 参数规则（只剩两种）：**

`field` 参数可以取字段名（`ref`/`refs` 字段）或特殊关系名 `"@children"`、`"@links"`（非这三种就是 `BAD_REQUEST`）：

- 字段名：返回该类型各集合里持有方的出边汇总 `groups`（含 `holders`）与 `missing`；`by` 若传必须是该类型的一个枚举字段，给每组持有方按 `by` 的 `distribution`。**不再计算也不返回 `unset`、`unreferenced`、`cycles`。**
- `"@children"`：沿用 ADR-259 的目录层级口径，按上级分组、持有方是子项，`missing` 为缺上级的文档，`by` 给子项分布。
- `"@links"`：在该 `type` 的全部集合里以该类型文档为源，`groups` 按被链接到的目标文档 `DocId` 分组（目标不限类型和集合），`holders` 是正文链接到它的该类型源文档句柄（去重排序）；`list` 为 `true`、`targetTypes` 为空数组（表示不限目标类型，区别于字段未写 `of` 时默认同类型）；`by` 给了该类型枚举字段时 `distribution` 照算；`missing` 为该类型文档正文链接解析失败的条目（`Missing.id` 为源文档句柄，`Missing.ref` 为原始写的链接地址，`Missing.reason` 为 `notFound`/`deleted`/`ambiguous`，`Missing.target` 为空）。
- `missingOnly=1`（可选参数，纯结构）对三种关系都合法：只扫描并返回 `missing`，`groups` 输出空数组、不计算 `distribution`。

`/api/doc/backlinks?id=<句柄>`：

- 路径、参数和响应 JSON 形状都不变（仍是文档摘要数组），从空壳改为返回正文 `@links` 入向的来源文档摘要列表；目标不存在抛 `DOC_NOT_FOUND`；支持 `refresh` 参数（`Library::backlinks` 加默认参数 `bool refresh = false` 传给 `fresh(refresh)`）。

### 6.2 投影缓存只活一轮

投影和由它算出的语义结论缓存在前端，只在当前这一轮里复用。**轮在保存、删除或点“重新读取”时更换**，用的是前端现有的轮次令牌。引擎不下发任何快照版本号，也不做任何对账；请求错误码、状态码表和文案表都不动。

**前端规则（纯 TS，可单测）：**

- 一轮开始时取一次投影（或复用本轮已取到的），在 TS 里算出这一轮要用的语义结果：徽章、组头结论、筛选编号集。
- 一轮开始时的几个请求落在同一份快照上。引擎的两秒节流保证至多第一个请求触发重扫，单个 HTTP 请求内的多步也是这样（`api.cpp:577-583`）。
- 保存、删除或点“重新读取”就换轮。旧轮的响应晚到，由轮次令牌丢弃；新结果就绪前界面保留旧结果，不闪空。
- 在别的编辑器里改了文件，或者开了第二个标签页，按产品现有的规矩点“重新读取”。没有文件监听，下拉框的候选和展开过的追溯节点今天也是这样。

一轮持续期间外部改了文件又没点“重新读取”，列表的行可能已经是新的，徽章还是上一轮的。这一点接受，记在 9.2。以后真要让界面自动发现外部改动，在响应上加一个快照版本字段即可，是纯加法，不破坏接口；本期不做，见第 11 节。

### 6.3 投影

新增通用投影接口 `POST /api/projection`：

```json
{
  "types": {
    "task": ["state", "priority", "milestone"],
    "criterion": ["milestone"]
  },
  "relations": ["task.milestone", "criterion.milestone"]
}
```

响应是指定类型的文档项列表、指定关系的**原始 `valid` 有向边**。每个文档项包含：

- `id`（文档句柄）、`path`（文档相对知识库根的路径，报语义问题时作 `Issue.file`）、`number`（规范编号，没有时空串）；
- `fields`：请求的字段及其规范化 `FieldValue` 值（只含请求的字段，含原字段缺失时的表现约定：请求字段缺值时给 `null` 或省略键，契约阶段定一种并在 TS 统一按“缺失/空”处理）；
- `fieldLines`：请求字段在 `.md` frontmatter 里的 1 起始键行号（用引擎现成的 `lineOf(*doc.frontmatter, *block)` 公式 `split.contentFirstLine + block.keyLine + 1` 计算，只对本次请求的字段生成，映射体积很小），供 TS 报 `DOC_CONDITION_INVALID` 等文档问题时填 `Issue.line` 和 `Issue.file = path`。

- 字段值采用与文档摘要相同的规范化 `FieldValue`。引用是否有效、指向哪个目标一律从 `relations` 的边读取，语义层不按字符串自行解析编号；作用域里的引用等值比较也使用解析后的边。
- `relations` 返回的是**未过滤 `dropped` 的全部 `valid` 边**（形如 `{ "relation": "task.milestone", "edges": [["<holderId>", "<targetId>"], ...] }`，具体字段名在契约阶段定死；可去重）。作废节点之间、作废与非作废之间的 `valid` 边都在里面，因为 TS 排除 `dropped` 后要自己判断覆盖、阻塞和 SCC。
- 判断句 `has <字段>` 要的是“有效链接”：TS 用 `relations` 里的边判断连没连上、连上谁，再用投影里目标类型的 `dropped` 排除作废目标。判断某字段是否 `unset` 则看投影里该字段的原始值是否缺失/空列表——“写了断链字符串”自然既不是 `unset` 也不满足 `has`。
- **请求里的 `types` 字段清单和 `relations` 清单由 `trace/v1` 根据类型 YAML 自动收集，前端不写死业务字段名**（遵守 AGENTS.md“前端里不写业务字段名”）。收集规则：
  - 各类型生命周期字段、所有声明了 `done` 的枚举字段、所有 `independent` 的 `by`/`from` 字段；
  - 所有标记了 `judgment: true` 的字段（读出字符串判断句后，TS 自己解析其中引用的字段名）；
  - 为避免“要先读到文档里的判断句才能知道再要哪些字段”的两趟往返，投影收集时**把 `trace/v1` 启用类型的枚举字段一并纳入**（每个类型的枚举字段通常 1～3 个，体积小；`trace/v1` 也在本地把启用类型的枚举字段名列表交给收集器，覆盖判断句里可能出现的枚举字段）；
  - 关系清单收 `trace/v1` 启用类型上声明的全部 `ref`/`refs` 字段关系（含 `depends`、`derive`、`affects` 和判断句 `has` 可能用到的关系），默认全收这些边最稳妥，实测体积可接受就不做精细裁剪。
- 投影不分页，只取声明需要的字段；纯语义计算与行号定位用，不替代界面列表摘要（追溯行、文档弹窗继续用引擎的 `TraceRow`/`DocSummary`，所以投影里明确**不放** `rev`、子文件夹、`editability` 等编辑字段）。
- `@links` **不进** `trace/v1` 的投影请求（不被语义判断消费），走追溯接口/`backlinks` 按需取。

### 6.4 编号集查询与 `hasIssues`

列表和聚合各增加一个接受请求体的查询入口：

- `POST /api/query/docs`；
- `POST /api/query/facets`。

请求体带 `collection`、普通结构条件（`conditions` 数组，用显式 JSON 结构表达 `Condition`，如 `{ field, op, values }`，`op` 限 `In`/`Contains`/`Unset`/`Other`/`Range` 等现有通用操作，不再出现语义 `op`）、可选 `ids`（编号/句柄字符串数组，大容量写法，内部按文档句柄集合过滤，避免 URL 长度限制）、可选 `hasIssues`（布尔）、`sort`、`page`/`pageSize`（`/facets` 不带分页）。响应形状和 GET 查询一致。

- 这两个路径不能与 `POST /api/collection/docs`（新建文档）混用，所以放在 `server.cpp` 的 `Post` 注册里，并在 `api.cpp` 的 POST 分支处理（非 JSON Content-Type 先过 `guard()` 的 403 守卫，JSON 解析失败抛 `BAD_REQUEST`）。现有 GET `/api/collection/docs` 和 `/api/collection/facets` 保留，同样支持 `hasIssues`。
- 引擎看到的编号集没有任何语义：可能是“没到里程碑的集合”“未覆盖的需求集合”“无来源文档集合”或“手选的一组 ID”。交集、排序、分页、各维度 facets 计数都在引擎的同一份快照上完成。
- **`ids` 键“存在”与“缺省”必须严格区分（防全量误返回）**：请求体里**只要带了 `ids` 键（包括 `"ids": []`）就按该集合过滤**——`ids: []` 表示不命中任何文档，返回 `total: 0`、`items: []`（`/facets` 各枚举计数自然为 0）；**只有 `ids` 键完全缺省**才不施加编号集过滤。引擎实现上用 `std::optional<...>` 保存这个过滤条件，不得用“vector 为空就跳过过滤”的写法。这是硬约束：语义筛选经常算出空集（比如所有里程碑都到了），绝不能让空集把全集合一万篇列出来。
- **多条件求交在 TS 做**：同一页叠加多个前端语义条件时，由 TS 在发送前把各条件算出的编号集求成一个交集数组，作为**唯一一个 `ids`** 传给引擎；引擎只处理一个可选 `ids` 集合，再与 `collection` 范围（引擎本来只扫该集合的文档区间）和普通 `conditions` 取交集。这样同类型多集合场景天然正确，引擎也不需要处理多组编号集。
- `hasIssues` 是纯结构条件：`!doc.issues.empty()`（错误和警告都算，和原 `check` 打印全部 `doc->issues` 的口径一致）。加在 `Query` 结构、`matches()` 里（无需字段参数，任何集合合法），与字段条件、编号集条件正常取交集。
- **`hasIssues` 分页规则**：引擎 `pageSize` 上限仍是 500（`kMaxPageSize`）。设置页“文档问题”加载器对每个集合用 `pageSize=500` 循环请求 `page = 1, 2, ...`，直到累计收到的篇数达到响应的 `total` 为止（原 `runCheck` 在 `cli.cpp:399-409` 也是这样翻页的）。同一个集合的几页在同一个轮次里连续发出，落在同一份快照上；翻页途中发生了保存就换轮重拉。`hasIssues` 通常命中的文档很少，正常一次请求就取完。

### 6.5 设置页的“问题汇总”（替代 `tickink check` 的用户入口）

砍掉 CLI `check` 后，浏览器必须能一次找全各类问题。在设置页（`routes/Settings.svelte` 与 `lib/settings/overview.ts`）在现有视图配置问题基础上扩展出完整的“问题汇总”区，问题项统一用 `{severity, file, line, code, params}` 形状喂给现有的 `<IssueList>` 组件（因此 `line` 都是真实行号），文档行支持点击打开所属集合的文档弹窗：

| 分区 | 数据来源 | 加载与展示方式 |
|---|---|---|
| 配置与视图配置问题 | `library.issues`（`configIssues`，含全部类型 YAML 和集合 YAML 的 `issues` 及 `DOC_PARENT_MISSING`）+ 现有 `overview.ts` 的 `parseViews` 问题（`VIEW_*`） | 打开设置页即加载（数据已在 `/api/library` 和现有设置请求里）。把 `library.issues` 合并进设置页——今天 `overview.ts` 只汇总了视图问题、`library.issues` 只在首页显示；首页原有提示保留 |
| 文档结构与字段问题 | 对每个集合请求 `hasIssues=1` 的文档摘要（`pageSize=500` 按 `total` 翻页拉全，不带强制 `refresh=1`；“重新读取”按钮带 `refresh=1`） | 打开设置页即加载（只拉有问题的文档，不拉全库摘要）。列出命中文档的 `issues`（`file:line`、严重级别、翻译文案）和标题/句柄，点击打开该文档 |
| 语义问题（`trace/v1`） | `lib/semantics/` 对本轮的投影和类型表做全局校验，产出带真实行号的问题列表 | 打开设置页即计算（基于本轮缓存的投影，TS 本地计算无额外请求）。包含类型级声明问题、关系目标未启用 `trace/v1` 的提醒、全库文档判断句问题（`syntax`/`semantics`/`target` 等）。**不用等打开某篇文档才发现** |
| 正文断链 | 对类型逐个请求 `/api/trace?relation=<type>.@links&missingOnly=1` 的 `missing`（响应只有 `missing` 没有 `groups`，体积很小） | **默认折叠、点击“检查正文断链”或展开该区时才懒加载**，不在打开设置页首屏时自动拉取。显示“哪篇源文档（句柄/编号）”正文里写了哪个打不开的原始地址 `ref` 及原因，点击打开源文档修改。数据来自图层当前快照，和预览链接状态一致 |

入口提示：任一已加载分区里有 `error` 级问题时，在设置页入口（或首页顶部横幅链接到设置页）给一个醒目提示，替代原 `check` 退出码“有没有错”的信号作用。`tickink init` 完成后的英文终端提示里也可顺带一句 `Open the library in your browser; issues are listed on the Settings page.`（ASCII，符合命令行输出英文约定）。

### 6.6 列表上的语义条件（前端解释，本期只做这四种）

按选项 A 收口：本期列表语义筛选只做**现有条件的平移 + 无来源对齐**，共四种。它们全部已有现成的界面入口，不加新条件种类。“阻塞”“依赖成环”“还没做完”“重合”本期只在追溯组头和徽章里照常展示结论，**不做列表筛选**（见第 11 节）。

约定记号：`<H>` 是持有方类型名，`f` 是持有方类型上的 `ref`/`refs` 字段名（`<H>.<f>` 指持有方的关系字段——沿用现有 `query.cpp:287-335` 的约定，`<类型>` 永远指持有方，不是目标类型）。

| `kind`（TS 内部名） | 地址栏参数写法 | **列表筛出哪一头的文档** | 集合定义（全部在 `trace/v1` 里按投影和原始边算） | 界面入口（全部沿用现有位置） |
|---|---|---|---|---|
| `unreferenced` | `unreferenced.<H>.<f>=1` | **目标类型**文档（`f` 的 `of` 目标；未写 `of` 时默认同类型） | 目标未作废，且排除作废持有方后沿 `H.f` 没有有效 `valid` 入边（`trace: derive` 关系上界面叫“未覆盖”，其他引用关系沿用现有“没有被……指向”文案） | 矩阵顶栏清单/数字、追溯徽章“在表格中查看全部” |
| `unsourced` | `unsourced.<H>.<f>=1` | **持有方类型 `H` 的文档** | 持有方文档未作废，且字段 `f` 原始值未设置（键缺失、`null`、空列表；**写了不存在的编号导致断链的不算无来源**） | 追溯“无来源”徽章/清单、矩阵“无来源”清单的“在表格中查看”——**替代原来拼 `unset.<字段>` 的跳转方式**，避免把作废文档也带进来 |
| `unreached` | `unreached.<H>.<f>=1`（要求 `<H>` 启用 `trace/v1` 且有唯一有效判断字段） | **`f` 的目标类型**文档（即被准则指着的里程碑等） | 目标未作废，沿 `H.f` 指着它的非作废准则里：一条都没有，或不是全部满足（有不满足或判不了的准则都算没到，与现有 `reached` 定义一致） | 现有“没到”徽章与入口 |
| `unmet` | `unmet.<H>=1`（`target` 只写类型名；要求 `<H>` 有唯一有效判断字段） | **持有方类型 `H` 的文档本身**（准则） | 文档未作废，且自己的判断求值 `met === false`（**判不了 `met: null` 不算不满足**，与现有 `unmetOf` 规则完全一致） | 矩阵顶栏“不满足”清单的“在表格中查看”等现有入口 |

**状态模型、chip 与查询执行：**

- 地址栏四个前缀固定为 `unreferenced.`、`unsourced.`、`unreached.`、`unmet.`，值统一写 `1`、解析时不看值。**这四个参数绝不放进发给引擎的 URL 或 POST `conditions`**。
- `listState.ts` 内部把 `ConditionState` 上现有的 `unreferenced`/`unreached`/`unmet` 三个布尔位抽出来，在 `ListState` 上统一为一个数组：`semantic: Array<{ kind: 'unreferenced' | 'unsourced' | 'unreached' | 'unmet'; target: string }>`（`target` 对前三种是 `<H>.<f>`，对 `unmet` 是 `<H>`）。用一张 `前缀 ↔ kind` 对照表驱动 `parseListState`、`filterParams`/`buildSearch`、`activeFilters`、`removeFilter`，四个函数不再各写一串布尔分支；普通结构条件 `ConditionState` 只保留字段筛选需要的字段（`field`/`values`/`unset`/`other`/`from`/`to`），专门映射到引擎条件。本期不注册 `blocked.`、`cycle.`、`pending.`、`overlap.` 前缀，地址栏里写了这些前缀按现有未知参数忽略规则处理。
- 筛选条 chip 行为不变：收起行常驻、显示可读名称、点 × 可去掉、地址栏可刷新/后退/分享。`FilterBar.svelte` 的 `judgedNaming()`（或重构后的语义 chip 命名映射）覆盖上述 4 个 `kind`：前三种复用现有 `unreferencedBy`/`unreachedBy` 句式，给 `unsourced` 新增 `messages.list.unsourcedBy(holder, field)` 文案（说清是哪个类型的哪个引用字段没有来源）；`unmet` 复用 `unmetBy`。
- 数据协调器（纯 TS，Vitest 覆盖）把 `state.semantic` 里每个条件映射到 `lib/semantics/` 的对应集合函数，在本轮缓存的投影上算出各条件的 ID 集合，在 TS 里求交后作为单个 `ids` 数组连同普通条件发 `POST /api/query/docs` 和 `POST /api/query/facets`。
- **错配与不适用输入一律不报错**（替代旧引擎 `judge()` 抛 `BAD_REQUEST` 400 的做法）：
  - 条件的落点类型与当前列表 `collection.typeName` 不一致（例如手把 `unreached.criterion.milestone=1` 贴到 `col=tasks` 的地址上）：chip 照常显示、可点掉；数据层直接返回空页（`total: 0`、`items: []`，不发查询请求），列表空态给一句轻提示（说明该判断条件针对哪个类型的文档，可附一个跳到该类型首个可用集合且保留该条件的链接）。
  - 条件的 `target` 字段/类型不存在、不是引用字段、不满足该语义的声明前提（例如 `unsourced` 字段不是 `ref`/`refs`，`unreached`/`unmet` 的类型没有唯一有效 `judgment` 字段，或关系目标类型未按 4.1 启用 `trace/v1`）：算出的编号集为空，发 `ids: []`（或同样本地短路返回空页），得到 `total: 0`；chip 照常显示可点掉，不白屏、不弹错误。
- **新建草稿初值隔离**：`lib/state/draft.ts` 的 `initialFromSingleRefFilters` 只从普通结构条件（单个值 `in` 引用筛选）推初值，**显式忽略 `ListState.semantic`**（`target` 形如 `task.requirement` 的字符串绝不能被当成字段名或初值带进新草稿）。

## 7. 一个例子

一个库，四种文档、六篇。类型文件都带 `semantics: trace/v1`（`task`、`requirement`、`milestone`、`criterion` 都启用 `trace/v1`，所以互相之间的 `trace` 关系和判断都正常生效），其中 `criterion`（准则）是：

```yaml
# types/criterion.yaml
semantics: trace/v1
fields:
  state:     { type: enum, values: [active, retired], dropped: [retired] }
  condition: { type: string, judgment: true }
  milestone: { type: ref, of: milestone, required: true }
```

| 文档 | 字段与正文 |
|---|---|
| REQ-001 用户登录 | state: accepted。正文里有一句 `[见下文](#验收)` 和一段代码 `` `[示例](T-0099.md)` `` |
| T-0001 登录接口 | state: done, requirement: REQ-001, milestone: MS-001 |
| T-0002 登录页面 | state: doing, requirement: REQ-001, milestone: MS-001, depends: [T-0001] |
| T-0003 对接单点登录 | state: todo, depends: [T-0002]（`requirement` 字段没填）。正文里写了 `方案参考 [旧登录](REQ-001.md)` |
| MS-001 登录功能上线 | |
| CRT-001 里程碑的任务都做完 | condition: `all task of milestone state in done`, milestone: MS-001 |

**引擎看到的原始图（没有任何语义）：**

- 字段关系 `valid` 边共 **7 条**：

| 关系 | 边（持有方 → 被指向方） |
|---|---|
| task.requirement | T-0001→REQ-001，T-0002→REQ-001 |
| task.milestone | T-0001→MS-001，T-0002→MS-001 |
| task.depends | T-0002→T-0001，T-0003→T-0002 |
| criterion.milestone | CRT-001→MS-001 |

- `@links` 正文链接边共 **1 条**：`T-0003 → REQ-001`（REQ-001 正文里的 `[见下文](#验收)` 是纯页内锚点，正常跳转但不产边；代码段里的 `T-0099.md` 被 md4c 忽略，既不产边也不钉住 `T-0099`）。

**引擎答得了的都来自这些原始事实：** `task.requirement` 字段没设置的任务（查询条件 `unset`）是 T-0003；指着 MS-001 沿 `task.milestone` 的有 T-0001、T-0002，沿 `criterion.milestone` 的有 CRT-001（`/api/trace` 的 `holders` 直接给出这些源句柄）；正文链到 REQ-001 的是 T-0003（`down:@links` 组）。引擎没有 SCC，不算环，不算 `unreferenced` 名单，不知道 `depends` 是等谁，也不知道 `done` 是做完。

**结论全是 TS 语义运行时算的。** 它读 `semantics: trace/v1` 声明，在本轮缓存的投影（字段值 + 原始 `valid` 边）上算：

| 结论 | 读了什么声明和数据 | 结果 |
|---|---|---|
| REQ-001 的任务进展（整组） | `task.requirement` 指向 REQ-001 的全部边 + `task.state` 的 `done: [done]` | 1/2（只算 T-0001、T-0002；**T-0003 正文链到 REQ-001 不会把进展变成 1/3**） |
| REQ-001 的“正文引用”组 | 引擎给的 `down:@links` 组（不经 `trace/v1` 加工） | 1 篇：T-0003（只列文档行，不挂覆盖或进展判断） |
| T-0003 阻塞 | `task.depends` 的 `trace: depends` + `task.state` 的 `done` | 阻塞（T-0002 还是 `doing`） |
| 依赖成环 | 排除 `dropped` 后 TS 在 `task.depends` 原始边上跑迭代 SCC | 无 |
| T-0003“无来源” | `task.requirement` 原始字段为空（不是写了断链）且 T-0003 未作废 | 是无来源（进无来源编号集，不传给引擎 `unset.`） |
| CRT-001 满不满足 | 它自己的判断句（按锚点 `milestone` 分桶求值） | 查 2 篇（T-0001、T-0002），满足 1 篇：不满足（`met: false`） |
| MS-001 到了没到 | 指着它的准则（`trace/v1` 判断字段 + 引用字段指着 `milestone`） | 没到，1 条不满足 |

**一次筛选。** 里程碑列表，地址栏是 `?col=milestones&unreached.criterion.milestone=1`（其中 `criterion` 是持有方准则类型、`milestone` 是它上面的引用字段，按 6.6 筛出的是 `milestone` 目标文档；地址栏词汇由前端 `listState.ts` 自己解释，引擎不认识也不接收这个前缀）。

1. 列表状态把 `unreached.criterion.milestone` 收进 `ListState.semantic`，不拼进引擎查询参数。
2. 语义运行时在本轮缓存的投影上算出“没到”的目标编号集：`[MS-001]`。
3. 数据层带着这个编号集 `ids: ["MS-001"]`、其余普通条件、`sort`、分页调 `POST /api/query/docs`（聚合调 `POST /api/query/facets`）。引擎按编号筛、排序、分页。
4. 投影和这一页同属一轮，落屏。查列表的途中发生了保存，轮就换了，这份晚到的响应由轮次令牌丢弃，新的一轮重取投影、重算编号集后再查。整个过程界面保留旧列表不闪空。列表行上的“到了/没到”徽章从 `trace/v1` 已算好的结果里按当前页 ID 贴上。

**一次保存（改状态字段）。** 把 T-0002 的 `state` 改成 `done`。`PATCH` 只改写 `state` 键块，响应带回该文档新的完整 `fields`，保存成功就换了轮。界面立刻用 `saved.fields` 更新弹窗显示（不等投影）。数据层合并去抖后重取投影，语义切片比对发现 T-0002 的 `state` 变了 → 在 TS 里重算：进展 2/2，CRT-001 满足，MS-001 到了，T-0003 不再阻塞。此时“没到”编号集算出来是空数组 `[]`，协调器带着 **`ids: []`** 再查列表，引擎按 6.4 的规则返回 `total: 0`（而不是忽略空集返回全部里程碑），里程碑那一页干净地变空。整条路没有一行引擎代码执行判断。

**一次保存（只在正文打字）。** 用户在 T-0002 正文里连续打字，自动保存触发两次 `PATCH`：每次 `PATCH` 照常只改正文、更新 `rev`，也就各换了一次轮，弹窗立即用本地内容显示。数据层把投影重取合并成一次（例如停顿后 300–500ms 取一次）：新投影回来后，TS 比对语义切片（声明收集的字段值 + 原始边）发现**完全没变** → **之前算好的进展、判断、覆盖、SCC 结果原样保留**，不重跑求值。列表行照常随新轮重取，徽章直接复用旧结论，不闪。点“重新读取”拉进来的外部改动走同一条路。

**一次手改（外部编辑器写坏判断句）。** 用户把 CRT-001 那句话改成 `all task of milestone stte in done`：

- 引擎眼里它只是普通 `string`，按普通字符串正常解析、允许保存/读取；不再有 `tickink check` 报它，也不会 422。
- TS 语义运行时解析出 `stte` 是合法标识符但 `task` 上没有这个字段（或不在匹配位置），报语义警告 `DOC_CONDITION_INVALID`（`problem: 'target'`，参数 `name: stte`），用投影文档项里的 `path` 作 `file`、`fieldLines` 里该判断字段的行号作 `line`（精确到 `.md` 里写判断句的那一行）。这一篇判断为“判不了”（`met: null`），MS-001 算“没到”（原因含判不了的准则），设置页“问题汇总”语义区同步列出。
- 如果写成 `all  task ...`（双空格）文法切不出，报 `DOC_CONDITION_INVALID` 且 `problem: 'syntax'`；如果写成 `all note state in done` 而 `note` 类型存在但没写 `semantics: trace/v1`，报 `problem: 'semantics'`（文案说明 `note` 未启用 `trace/v1`），同样 `met: null` 判不了。三种都是警告不拦保存。

## 8. 讨论定下的八件事

1. **模型下限停在类型化文档图内核（保留第 B 层），不砍成裸节点加裸边。** 字段类型（9 种）、`required`、`default`、`values`、`of`、`managed`、按类型排序、通用筛选/分页/facets 留在 C++。再往下砍就得把查询排序分页也搬去前端或让引擎按字符串乱排，不值。
2. **命令行只剩 `init` 和 `browser`（含 `<呈现> browser`），删 `check`、移走 `export`。** `check` 没有任何独有数据（见第 5 节末核实表），留半残版反而制造“0 error(s)”的假象；删掉后由设置页的“问题汇总”（6.5）给出带 `文件:行号`、能点开出错文档的完整问题视图。`export` 的数据源全是语义结论，不可能留在 C++；导出能力迁到浏览器：**由 `lib/semantics/` 生成表格内容和 CSV/Markdown 文本，界面用 Blob 下载**。明确放弃“无浏览器的脚本 `check` / CI 钩子 / 命令行直接写 CSV 文件”；将来若真有脚本化需求，给同一个纯 TS 模块加一个 Node 薄入口复用，绝不在 C++ 里重写第二份。
3. **一份规则只能有一份实现，界面组件绝不自己推语义（ADR-267、ADR-297 的教训）。** 项目已经两次因为“引擎算一份清单、前端按分布/声明再算一份结论”而实测漂移（自指 `related` 计数翻倍、多集合落错集合；组头判断与引擎清单口径漂移，见 ADR-267、ADR-297）。这次能搬去 TS 的前提就是 **C++ 那份求值和求环代码删干净、且前端各组件也不各算各的**——所有语义结论、语义名单和语义问题都从 `lib/semantics/` 出，Svelte 组件只消费合成好的视图模型。甚至引擎的追溯/关系接口也**不再提供原始 `unreferenced`/`unset` 名单或 `cycles`**，从接口层面杜绝“读到另一套名单”的可能。
4. **投影缓存只活一轮，没有快照版本号；没变化的投影不换语义结果。** 轮在保存、删除、点“重新读取”时换，用的是前端现有的轮次令牌；引擎不下发任何版本字段，也不做对账。一轮里晚到的旧响应由轮次令牌丢弃，新结果就绪前界面保留旧画面。投影缓存做语义切片差分：切片没变（只改正文最常见）就复用所有已算结论。本地 `PATCH` 响应已带 `fields`，只用来即时显示这一篇；投影仍然重取，不拿保存响应去推断整份缓存是新的。外部改动按产品现有的规矩点“重新读取”。不加请求版本参数、不加 409 错误码，错误模型和文案表零改动。
5. **对称性 `symmetric` 归引擎，方向标签 `trace` 归语义层。** `trace: related` 把“图上的对称结构”和业务标签混在一起。拆出 `symmetric: true` 由引擎处理对称读取与去重，剩下的 `derive`/`depends`/`affects` 纯业务含义交给 `trace/v1`。
6. **语义校验随解释器移动，全部默认是警告、不拦保存，且带真实行号、fail-closed。** 判断句语法切不出、目标类型未启用 `trace/v1`、声明和类型对不上，统一由 `trace/v1` 报 `DOC_CONDITION_INVALID`（`problem` 区分 `syntax`、`semantics`、`target`、`values`、`relation`、`scope`）或类型声明问题码，不拦保存；通过 `extensionLines` 拿到 YAML 键的真实行号。涉及 `trace/v1` 求值时严格检查类型是否启用，未启用一律判不了/不算满足，不猜不兜底。
7. **前端回传编号集，普通查询仍由引擎执行；本期列表语义条件只做现有四种加 `unsourced` 对齐。** 语义筛出来的集合要和其余普通条件取交集，还要排序、分页、计数和 facets，交集在引擎做（多个语义条件在 TS 先求交成单个 `ids`；`ids: []` 严格表示 0 结果）。本期列表语义条件为 `unreferenced`、`unsourced`、`unreached`、`unmet` 四种（6.6），全部沿用现有界面入口。`blocked`、`cycle`、`pending`、`overlap` 的单组计算在 `trace/v1` 里照做供徽章展示，但它们转成列表筛选和界面入口留作后续独立增强（见第 11 节，延续 ADR-275 本期不扩列表筛选入口的范围取舍）。
8. **正文标准 Markdown 链接进图（`@links`），但严格限定角色并独立先落地。** 用 md4c 抽链接、与渲染共用 `resolveTarget` 解析、与钉号共用 `<编号>.md` 判定；`@links` 作为独立的边类型和独立的关系/组呈现（上游“正文链接”、下游“正文引用”），顺手实现真正的 `/api/doc/backlinks`；不进 `trace/v1` 判断、不进 `doc->issues`；纯 `#锚点` 不产边。这一块不依赖语义迁移，按第 10.7 节排在前面独立上线。判断句保留为文件里的一段单行字符串，由 `trace/v1` 解释，界面用级联控件生成。接口版本并入未发布的第 5 版，`kApiVersion` 与 `requiresApi` 均保持 `5`。

## 9. 架构的利弊

### 9.1 好处

| 好处 | 说明 |
|---|---|
| 内核边界干净稳定 | 引擎词汇只有类型化文档（9 种字段）、身份编号、三种原始边的邻接与通用查询；追溯接口连 `unreferenced`/`unset`/`cycles` 都不出，彻底没有“原始名单与语义名单”并存的问题 |
| 引擎和宿主明显变瘦 | 删 `judgment` 四个文件（787 行）、`trace.cpp` 求环/SCC 约 240 行和组判断逻辑、`query.cpp` 每页判断求值与语义条件、`cli.cpp` 约 260 行 `check`/`export`、无新错误码 |
| 普通列表查询更快 | 引擎 `query()` 去掉每次分页后的 `JudgmentEvaluator`/`ReachedEvaluator` 扫描和 `judge()`，`unset` 恢复统一单篇判断 |
| YAML 成为完整类型语义来源 | 语义声明在 `extensions` 透传并带 `extensionLines` 行号，不编译进引擎；语义问题照样精确报到 `文件:行号` |
| 接口不再跟着判断动 | 加一种语义结论不改引擎接口、不升 `kApiVersion`；语义错误不新增请求错误码和 409 |
| 改判断与写语义测试便宜 | 判断、覆盖、环、导出全在纯 TS 里，Vite 热更新、Vitest（`environment: 'node'`）秒级反馈；判断句解析和格式化从“前端 `condition.ts` + C++ `judgment.cpp` 两份”收拢成一份 |
| 语义缓存抗打字风暴 | 正文自动保存之后，切片差分发现字段和边没变就不重算，只有改了真正参与语义的字段才重算 |
| 能力反而变多 | 任意前端算得出的语义结论都能变成编号集进列表筛选（解锁无来源准确跳转及未来的阻塞、成环等筛选）；`@links` 和真 `backlinks` 让图覆盖正文链接，为笔记呈现打底 |
| 链接口径只有一处 | 预览链接跳转（`<a data-tickink-doc>`）、正文边、断链展示、`<编号>.md` 钉号同出一源；修掉纯锚点误报不可用、代码块误钉号、引用式链接漏钉号三个现存问题，删掉无人读的 `index.cycles` 请求开销 |
| 命令行和配置心智简单 | `init` 建库、`browser` 用起来；用户在设置页看到的就是全部问题，带行号、能直接点开出错文档 |

### 9.2 代价

| 代价 | 说明 | 怎么应对 |
|---|---|---|
| 失去无浏览器的脚本检查与导出 | CI/提交钩子不能再用一条 exe 命令拦错误或导 CSV | 这是明确接受的产品取舍。设置页“问题汇总”提供完整可视化替代；将来有自动化需求用同一 TS 模块加 Node 入口 |
| 前端承担更多协调职责 | 按轮丢弃晚到的响应、投影切片差分缓存、保存后合并重取、语义结论与引擎组/行的合成 | 全部写成不依赖 Svelte/DOM 的纯 TS 数据层模块，用 Vitest 覆盖“过期轮丢弃、正文保存不重算、字段保存触发重算、保存响应不当作整份缓存”等场景 |
| 外部改动不自动反映到结论上 | 在别的编辑器里改了文件，或者开了第二个标签页，又没点“重新读取”时，列表的行可能已经是新的，徽章和组头的结论还是上一轮的 | 产品现有的规矩：没有文件监听，外面改了文件要点“重新读取”，下拉框的候选和展开过的追溯节点今天也是这样。以后要自动化，在响应上加一个快照版本字段，纯加法，不破坏接口（见 6.2） |
| 复杂度挪到 TS | 判断解析与求值、作废过滤、SCC、导出格式化都搬到 TS | 先抽共享输入夹具与 C++ 真实输出黄金结果做差分测试，对齐后再删 C++（含旧 SCC 和导出），不能只搬正常路径 |
| 前端净代码量增加 | 语义运行时、数据协调层、设置页四区问题汇总、导出交互、`extensions` 适配 | 用删除的 C++ 行数和接口稳定性对冲；切片差分和按轮缓存控制运行时开销 |
| 冷启动与全量重扫增加 md4c 提取 | 以前只在渲染单篇时跑 md4c，现在全量重建对每篇正文跑链接提取 | 提取回调不拼 HTML，开销小；未变文件重扫走 `CachedFile` 完全跳过。在 1 万篇基准库上实测冷启动和全量重扫，记录差值 |
| 裸投影链路与完整语义循环性能风险 | 拉全量投影响应 + `JSON.parse` + TS 求值比 C++ 内存内 `TraceService` 慢；若投影格式不合理，返工成本高 | **第 2 步一完成就用 Node `fetch` 量裸链路地板（Gate A），不过关先调投影格式再写 TS；第 4 步写完 `trace/v1` 再量完整循环（Gate B）**，两道门都过了再切视图 |
| `@links` 查询时解析边 | `down:@links` 组和 `backlinks` 要扫来源文档的 `bodyLinks` 并解析 | 一次请求内按需构建、整批共用，不做常驻反向索引；在 1 万篇上实测相关接口耗时 |
| 语义计算不下推存储后端 | 将来换 SQLite 时 `trace/v1` 仍取投影在 TS 算 | 单机一万篇规模下接受的上限，库更大时另评 |

### 9.3 净效果

引擎和宿主净减（估计净减 2,500 行以上 C++ 源码，且删掉整块跨文档判断与 SCC 复杂度），前端净增（约 2,000–2,800 行 TS/组件协调代码，测试另计），总代码量不一定下降。收益是职责和变化频率对齐、接口不再输出无人读的派生数据、语义规则只有一份实现、打字时的自动保存不会引发语义重算风暴。命令行回归纯粹的启动器。

## 10. 改动的范围

### 10.1 引擎（`src/lib/`，源码约 8,484 行）

**整个删除，4 个文件 787 行：**

- `src/lib/src/library/judgment.cpp`（454）
- `src/lib/include/tickink/library/judgment.hpp`（141）
- `src/lib/src/model/judgment.cpp`（135）
- `src/lib/include/tickink/model/judgment.hpp`（57）

**部分删改（下表是第 6 步迁移完成后的终态；其中 `@links`、`symmetric`、`extensions`、投影、`hasIssues` 等加法在第 2 步先落地）：**

| 文件 | 行数 | 改什么 |
|---|---|---|
| `src/lib/src/library/trace.cpp` | 1,064 | **整个删除求环相关代码**（约 240 行：`Graph`、`graphOf`、`components` SCC、`Dependency`、`dependenciesOf`、`cycleOf`、`cycleFrom`、`cyclesIn` 及 `:886-900`、`:994-996` 调用点）；保留 `reachOf`（`:419-429`）给 `expandable`；删 `isDropped`、各语义结论计算（分布、进展、未覆盖、无来源、阻塞、没做完、重合、`nonDropped`）、`unreferenced()`、`unreached()`；`groupHeaders` 的 `Related` 段改读 `field.symmetric`（沿用原 `related` 配对/并组/去重）；`allPointings`/`RelationScan` 去掉 `unset`；加 `@links`（`kLinksRelation`、`Kind::Links`、`up:@links`/`down:@links`）的组与整条关系扫描、请求内反向邻接整批构建一次共用、`missingOnly` 分支；`relation` 去掉 `withCycles` 参数与 `cycles` 计算；`TraceService::unreferenced` 与 `unreached` 两个公有方法一并删 |
| `src/lib/include/tickink/library/trace.hpp` | 70 | 删 `isDropped`、`unreferenced`、`unreached` 声明；`RelationScan` 去掉 `unset`（只剩 `holders`、`missing`）；`relation` 签名去掉 `withCycles` 并支持 `@links` 与 `missingOnly`；保留 `idsOf`、`collectionsOfType` 和快照只读视图类 |
| `src/lib/include/tickink/model/trace.hpp` | 210 | 去掉 `#include "tickink/model/judgment.hpp"`；删 `TraceCycle`、`ReachedResult`；`TraceGroup::Kind` 加 `Links`；`TraceGroup` 删 `cycle` 和全部语义字段（保留 `key`/`side`/`kind`/`holderType`/`field`/`targetTypes`/`ids`/`collections`/`inbound`/`total`/`items`/`missing`/`missingInfo`）；`TraceRow` 删 `lifecycle`/`dropped`/`judgment`/`reached`；`RelationTrace` 只留 `type`/`field`/`list`/`targetTypes`/`groups`/`missing`；加 `kLinksRelation = "@links"` |
| `src/lib/include/tickink/model/types.hpp` | 115 | `FieldType` 删 `Judgment`（`condition` 别名删除）；`FieldDef` 删 `trace`、`role`、`done`、`dropped`、`independent`、`ask`、`placeholder`、`focus`、`independentLine`，加 `bool symmetric = false`、`FieldValue extensions`、`std::map<std::string, int> extensionLines`（或保序 vector）；`TypeDef` 加 `FieldValue extensions` 和 `extensionLines`；保留 `of`/`ofLine`、`label`/`labels`/`sections`/`bodyTemplate`/`attachments`/`managed`；删 `Trace`、`Role`、`Independence` 类型及 `TypeDef::lifecycleField()` |
| `src/lib/src/model/types.cpp` | 120 | 删 `judgment`/`condition` token 映射、`traceName`/`parseTrace`、`Role`/`Independence` 转换、`lifecycleField()`/`deriveLifecycle` 相关逻辑，保留其余 9 种字段类型与显示名逻辑 |
| `src/lib/src/library/type_loader.cpp` | 548 | `parseFieldType` 只收 9 种 token；读 `symmetric`（非引用字段或非布尔给警告 `TYPE_FIELD_SYMMETRIC_INVALID` 并按 `false` 处理）；收集 `extensions`（`fieldValueOf`）与 `extensionLines`（`Issue::toLine(value->line)`）；删 `deriveLifecycle` 和 `trace`/`done`/`dropped`/`independent`/`ask`/`placeholder`/`focus` 的全部校验；`bodyTemplate`、`sections`、`attachments`、`label` 等保留现有校验 |
| `src/lib/src/library/validate.cpp` | 748 | 删 `independent` 交叉校验（约 499-538）、判断句的 `DOC_CONDITION_INVALID` 校验与汇总、`conformsToType` 中的 `judgment` 分支；保留其余结构校验、六种 `resolveRef` 状态、`configIssues` 汇总、`DOC_PARENT_MISSING` |
| `src/lib/src/library/query.cpp` 与 `src/lib/include/tickink/model/query.hpp` | 600 | `Condition::Op` 删三个语义条件及 `isJudged`/`judge()`；`query` 不再跑 `JudgmentEvaluator`/`ReachedEvaluator`；`unset` 条件去掉 `dropped` 豁免（`FieldFacet.unset` 保持计数不变）；加 `Query::hasIssues`（`!doc.issues.empty()`）和 `Query` 上的可选句柄编号集过滤（`std::optional<...>` 区分“未传”与“传了空集”：`ids` 键存在即按集合过滤，`[]` 恒不命中；`ids` 缺省不过滤，供大编号集 POST 查询用） |
| `src/lib/include/tickink/render/render.hpp` 与 `src/lib/src/render/render.cpp` | — | 导出 `extractMarkdownLinks(markdown, rawHtml)`：复用 flags 辅助函数和 `attributeToText`，只收 `MD_SPAN_A` 的 href |
| `src/lib/src/library/paths.cpp`、`paths.hpp`、`scan.cpp` | — | 删 `documentNumberLinks`；`CachedFile.bodyRefs` 换成 `bodyLinks`（`scan.cpp:34`、`:140`、`:502` 及 `validate.hpp:97`、`validate.cpp:382`、`model/document.hpp:36` 同步改）；`parseDocument` 按所在集合 `rawHtml` 调 `extractMarkdownLinks` |
| `src/lib/src/library/library.cpp` 与 `src/lib/include/tickink/library/library.hpp` | 308 / 297 | `resolveTarget` 拆出纯解析函数（支持纯 `#锚点` 指向自身、`pureAnchor` 标记和断链原因，不直接写 warnings），`Library::render` 适配并把 `Unavailable` 转成 `LINK_UNAVAILABLE`；`Library::backlinks` 实现真实 `@links` 入向查询并加 `bool refresh = false`；删 `judgmentOptions`；`relation` 去 `withCycles`；加投影（文档项带 `path` 和请求字段的 `fieldLines`，用 `lineOf` 公式计算）和编号集查询方法；**`kApiVersion`（`:36`）保持 `5` 不改** |
| `src/lib/src/library/write.cpp` | — | `pinnedIdentityKeys` 改用 `bodyLinks` 和与 `resolveTarget` 共用的 `<编号>.md` 提取函数；其余写入流水线不变（`create`/`patch` 仍返回含完整 `fields` 的 `DocumentContent`） |
| `src/lib/include/tickink/model/issue.hpp` | 145 | 从引擎 `issue_code` 删 10 个码：`TYPE_FIELD_TRACE_INVALID`、`TYPE_ENUM_DONE_INVALID`、`TYPE_ENUM_DROPPED_INVALID`、`TYPE_FIELD_INDEPENDENT_INVALID`、`TYPE_FIELD_JUDGMENT_MULTIPLE`、`DOC_CONDITION_INVALID`（这 6 个移交 TS `trace/v1` 作为语义码），以及 `DOC_REF_CYCLE`、`TYPE_FIELD_ASK_INVALID`、`TYPE_FIELD_PLACEHOLDER_INVALID`、`TYPE_FIELD_FOCUS_INVALID`（这 4 个彻底退役）；加引擎结构警告 `TYPE_FIELD_SYMMETRIC_INVALID` |
| `src/lib/CMakeLists.txt` | 39 | 删两个 `judgment.cpp` 源文件项。`error.hpp`/`error.cpp` **不改**（不新增任何请求错误码） |

### 10.2 宿主（`src/host/`）

| 文件 | 行数 | 改什么 |
|---|---|---|
| `src/host/src/cli.cpp` | 659 | 删 `kCheckPageSize`（`:39`）、`printIssue`（`:81` 起约 8 行）、`usage` 里的 `check`/`export` 三行（`:48-50`）、`runCheck`（`:379-441`）、导出结构与格式化及 `runExport`（`:443-627`）、`runCli` 里两行分发（`:644-645`）；`usage`/`runCli` 可加一句英文提示到设置页看问题（可选）。合计删约 260 行，剩余约 400 行只含 `init`、`browser`、单实例、`usage`/`failWith` |
| `src/host/src/plugin.cpp` | — | `isReservedName`（`:30`）去掉 `"check"`、`"export"` |
| `src/host/src/server.cpp` | — | GET 注册列表（`:275-277`）删 `"/api/judgments"`；`Post` 注册（`:280-284`）加 `"/api/projection"`、`"/api/query/docs"`、`"/api/query/facets"`。`/api/doc/backlinks` 已在 GET 列表里 |
| `src/host/src/api.cpp` | 637 | `parseQuery` 删 `unreferenced.`/`unreached.`/`unmet.` 和不再用的 `cycles` 参数读取，加 `hasIssues`、`missingOnly` 解析；删 `/api/judgments` 分支；加三个 POST 分支（JSON 解析错误抛 `BAD_REQUEST`）；`/api/doc/backlinks` 传 `refresh`。**`httpStatusFor` 不改（无新错误码）** |
| `src/host/src/serialize.cpp` | 416 | 删 `judgmentJson`、`reachedJson`、`TraceCycle` 序列化；`/api/types` 输出核心声明（含 `symmetric`、`ofLine`，不含已删字段）+ `extensions` + `extensionLines`；`TraceGroup.kind` 加 `"links"`；`TraceGroup`/`TraceRow`/`RelationTrace`/`DocSummary` 删上述字段；`manifest.json` 的 `requiresApi` **保持 `5` 不改** |

### 10.3 测试（`tests/` 与前端 Vitest 分工）

涉及判断的标识符在现有 C++ 测试里约出现 680 处，分布在 9 个文件。原则：**C++ 只留结构与原始图的测试；判断、语义名单、环（含 `dropped` 过滤后的 SCC）、导出内容、按轮丢弃晚到响应的协调逻辑全部移到 TS Vitest 测**。

- `test_trace.cpp`（2,417 行，26 个用例）：
  - 在删 C++ 代码之前，把判断、覆盖、无来源、进展、阻塞、没做完、重合、**依赖环（含作废不在环上、自指、跨集合、非自指 `of` 不找环）**、准则作用域和导出表格的输入整理成共享 JSON 夹具，跑出当前 C++ 真实输出存为黄金结果（供 TS Vitest 差分用）。
  - 重写 C++ 测试只测：纯结构组构成与第一页 `items`/`total`、`@children`、`symmetric` 的并组去重与对面字段配对、`@links` 组与断链 `missing`、六种引用解析状态、`expandable`；删除所有 `cycles`/`TraceCycle`/`unreferenced` 关系字段期望。
- `test_cli.cpp`（352 行）：删 `check`（85-132）和 `export`（约 240-350）共约 155 行用例；新增断言 `runCli({"check", ...})` 和 `runCli({"export", ...})` 作为未知命令返回退出码 `2`，`--help` 输出不含二者。
- `test_library.cpp:877-885`：`backlinks` 从断言空数组改为断言返回跨类型正文来源摘要（去重、按 `sortKey` 顺序、目标不存在抛 `DOC_NOT_FOUND`）。
- `test_types.cpp`：删引擎语义校验与 `judgment` 类型期望，改测 `extensions` 与 **`extensionLines` 行号准确性**（例如 `trace:` 写在第 12 行，则 `extensionLines.trace` 解析 JSON 后是 `12`，中文/多行 YAML 后行号仍准）、`symmetric` 校验与 `TYPE_FIELD_SYMMETRIC_INVALID`、`judgment`/`condition` token 报 `TYPE_FIELD_TYPE_UNKNOWN`、`ask` 等进 `extensions` 不报码。
- `test_query.cpp`：删三个语义条件测试，改测纯结构 `unset`（作废文档字段为空也命中、写了断链编号不命中）、`hasIssues=1`（含警告级 issue 的文档也命中）、可选 `ids` 集合过滤（空 `optional` 不过滤、有值空集恒不命中、非空集只命中集合内编号）与普通条件/分页/facets 的组合。
- `test_host.cpp`：**状态码表不变（不新增错误码）**；删 `/api/judgments` 与三个语义参数测试；新增：
  - `POST /api/projection` 返回指定字段与未过滤 `dropped` 的 `valid` 边（断链不进边），且文档项的 `path` 和 `fieldLines` 与实际 `.md` 文件里键所在行（含 CRLF、BOM、上方注释行情况）一致；
  - `POST /api/query/docs` 与 `POST /api/query/facets` 接受上千个大编号集 ID 且与条件/排序/分页/facets 正确取交集；**显式测 `"ids": []` 返回 `total: 0`、列表为空，而不带 `ids` 键时返回 `collection` 范围内的全部文档**，非 JSON Content-Type 被守卫拒绝（403）；
  - `/api/trace` 返回里**没有** `unreferenced`/`unset`/`cycles` 字段，`missingOnly=1` 时 `groups` 为空而 `missing` 齐全；
  - `/api/types` 含 `extensionLines` 与 `extensions`；`/api/doc/backlinks` 端到端返回来源文档。
- `test_plugin.cpp`：两套种子迁移后 `valid()` 为真、无 `TYPE_FIELD_TYPE_UNKNOWN`，`semantics: trace/v1` 在 `extensions` 里正确读出。`tools/` 预热注释改动无需 C++ 测试，但跑基准脚本验证一遍预热步骤可用。

### 10.4 前端（`plugins/tracker/frontend/src/`，源码 14,623 行，测试 7,034 行）

**要长出来的（全部为纯 TS 或薄 Svelte 壳，纯逻辑进 Vitest）：**

- `lib/semantics/`（不 import Svelte、不碰 DOM）：
  - 声明辅助读取器（`traceKindOf`、`doneValuesOf`、`droppedValuesOf`、`judgmentFieldOf`、`lifecycleFieldOf` 等，内部统一先查 `type.extensions.semantics === 'trace/v1'`）与声明校验器：产出类型/字段语义问题（`TYPE_SEMANTICS_MISSING` 含 `reason: 'target'` 分支、`TYPE_FIELD_TRACE_INVALID`、`TYPE_ENUM_DONE_INVALID`、`TYPE_ENUM_DROPPED_INVALID`、`TYPE_FIELD_INDEPENDENT_INVALID`、`TYPE_FIELD_JUDGMENT_INVALID`、`TYPE_FIELD_JUDGMENT_MULTIPLE`），`line` 一律取 `extensionLines[key]`。其中 `judgmentFieldOf` 只认写在 `type: string` 字段上的布尔 `judgment === true`；非布尔或写在其他类型字段上的标记报 `TYPE_FIELD_JUDGMENT_INVALID` 并视为未声明；
  - 判断句解析与格式化（**唯一一份解析器**，吸收前端 `lib/trace/condition.ts` 与原 C++ `model/judgment.cpp` 的规则）、文法与类型校验（`DOC_CONDITION_INVALID` 的 `problem` 分支：`syntax`/`semantics`/`target`/`values`/`relation`/`scope`）、级联控件候选本地推导（替代 `/api/judgments`）；
  - 语义求值（输入为投影字段值 + 原始 `valid` 边 + 启用类型集合，严格按 4.1 判断宇宙与目标启用规则）：
    - 排除 `dropped` 后的生命周期分布、组头 `progress`（按 `done` 字段逐个算）、覆盖（未覆盖编号集）、无来源（原始字段空且非作废，出无来源编号集）、阻塞、还没做完、依赖 SCC（迭代 Tarjan，支持自环、多集合，前置要求 `depends` 关系自指或含自身类型——与 ADR-293 口径一致，不引非自指误报）；
    - 判断句求值（按 `(holderType, 锚点值, 句子结构)` 分桶缓存，避免 ADR-295 的逐锚点全扫）、目标“到了没到”聚合（满足/不满足/未判计数，未判含 `met: null` 的判不了条数）；
    - 批量页行徽章接口：给当前页一批 `id`，返回每个 `id` 的判断结果/到了没到（供列表、看板、矩阵行调用，不逐行发请求）；
  - 6.6 的四个列表语义筛选集合函数（`unreferenced`/`unsourced`/`unreached`/`unmet`）：输入关系/类型名，按 6.6 表格定义返回句柄 `Set`；口径与追溯徽章、矩阵顶栏清单完全同源（同一内部函数出集合，`count = set.size` 处直接取 `size`）；`blocked`/`cycle`/`overlap`/`pending` 只暴露给组头徽章用的内部判断，本期不导出成列表筛选条件；
  - 全局语义问题汇总：对全部类型声明与投影内全部判断句跑上述校验，输出 `{severity, file, line, code, params}` 列表供设置页 `<IssueList>`——类型声明问题的 `file`/`line` 用 `type.file` 与 `extensionLines`，文档判断句问题的 `file`/`line` 用投影文档项的 `path` 与 `fieldLines[判断字段名]`；
  - 导出表格生成：从投影原始边 + 上述语义结果计算与旧 CLI 同口径的行（`link`/`unreferenced` 此处指未覆盖语义集合/`unmet` 或 `unset` 此处指无来源语义集合/`missing`，以及 `unreached` 行与第六列 `Met`——逐行规则与旧 `cli.cpp:584-605` 对齐，全部从 TS 算，不依赖引擎已删字段），输出 Markdown/CSV 文本（CSV 带 UTF-8 BOM、CRLF、`=`/`+`/`-`/`@` 前加 `'`；Markdown 竖线转义、换行 `<br>`、表头写库名、导出时间、引擎版本和关系）。
- 纯 TS 数据协调层（例如 `lib/semantics/session.ts` 或 `lib/state/semanticRound.ts`，全部可 Vitest）：
  - **投影缓存与切片差分**：缓存只活一轮，轮在保存、删除、点“重新读取”时换。按声明收集器算出字段/关系清单，缓存 `{ types, fieldsByDoc, edgesByRelation }` 和已算好的 `trace/v1` 结论；新投影回来时做切片比对——字段值和边未变则**保留全部已算语义结论对象引用**；变了才重跑求值并替换结果引用（Svelte 据此只在新引用时更新）；
  - **保存后的合并刷新与本地即时显示**：订阅保存成功事件，`PATCH`/`create` 响应里直接取已有的 `saved.fields` 用于弹窗/行即时显示（`DocumentDoc.svelte` 同步把 `saved.fields` 应用进本地文档状态），后台把投影重取合并去抖（如 300–500ms 窗口）；保存响应只更新这一篇，**不拿它推断整份缓存是新的**，投影仍然重取；
  - **按轮丢弃晚到的响应**：沿用现有的轮次令牌。一轮是“取投影 → 算语义结果/编号集 → 请求列表或聚合”；保存、删除或点“重新读取”就换轮，旧轮的响应晚到就丢，界面在新轮就绪前保留旧数据；设置页 `hasIssues` 的翻页也在同一个轮次里连续发出；
  - 追溯组视图模型合成：拿引擎原始 `TraceGroup`（成员 `items`/`total`、`missing`）+ `trace/v1` 在**全量投影边**上为该节点该关系算出的组头统计/判断结果，合成纯 TS 视图模型给 `TracePanel`/`TraceView`，组件只渲染不计算。
- 导出下载交互：通用“导出关系”入口（可选任意 `ref`/`refs` 字段关系 + Markdown/CSV）以及矩阵/追溯视图上的快捷入口（带入当前关系）；前端用 `Blob` + 临时 `<a download>` 下载，文件名清理非法字符（形如 `<关系>-<日期>.csv`）。

**要改的文件：**

| 位置 | 现在做什么 | 改成什么 |
|---|---|---|
| `lib/api/types.ts`、`lib/api/queries.ts`（383、211 行） | 接口类型与 fetch | `FieldType` 去 `'judgment'`；`FieldDef` 加 `symmetric: boolean`、`extensions`、`extensionLines: Record<string, number>`，删 `trace`/`role`/`done`/`dropped`/`independent`/`ask`/`placeholder`/`focus`；`TypeDef` 加 `extensions`、`extensionLines`；`DocSummary` 去 `judgment`/`reached`；`TraceGroup` 的 `kind` 加 `'links'`、删语义字段与 `cycle`；`TraceRow` 删 `lifecycle`/`dropped`/`judgment`/`reached`；`RelationTrace` 只留 `type`/`field`/`list`/`targetTypes`/`groups`/`missing`，删 `TraceCycle`；查询选项删 `cycles`，加 `hasIssues` 和 `missingOnly`；删 `/api/judgments` 请求，加 `fetchProjection`、POST 编号集查询 `queryDocs`/`queryFacets` |
| `lib/trace/graph.ts` 与 `graph.svelte.ts` | `requestOf` 对 `depends` 设 `cycles=true`；`indexRelation` 存 `cycles`/`unset`/`unreferenced` | `requestOf` 删除 `cycles`（也不再读顶层 `def.trace`；如仍需关系类型展示，通过 `trace/v1` 辅助函数读，不让组件直连原始 `extensions`）；`indexRelation` 只索引原始 `groups`/`holders` 双向映射与 `missing`（供矩阵格子、追溯关系成员展示），**删掉 `cycles`/`unset`/`unreferenced` 索引字段**；矩阵顶部“未覆盖/无来源”数字与点开清单、行旗标改由数据协调层从 `trace/v1` 结果给 `MatrixView`（`matrix.ts` 里读 `own.unreferenced`/`own.unset` 的 `matrix.ts:193-196` 改为读传入的语义清单参数） |
| `lib/trace/` 其余源码与测试 | 读引擎组头/行上的语义字段；`relations.ts` 给未覆盖/无来源拼跳转条件 | `head.ts` 对 `kind === 'links'` 按方向给“正文链接”/“正文引用”，组头判断改读协调层合成的语义结论；`relations.ts` 对 `kind === 'links'` 返回 `null`（不给“在表格中查看”）；未覆盖跳转拼前端语义条件 `unreferenced.<类型>.<字段>`，**无来源跳转改拼前端语义条件 `unsourced.<类型>.<字段>`**（不再拼引擎 `unset.<字段>`，以免把作废文档也筛进来）；测试改为以“原始组 + TS 语义结果”为输入 |
| `lib/trace/condition.ts`（216 行） | 前端自己解析/格式化判断句，候选从接口取 | 改调 `lib/semantics/` 的解析、格式化与候选函数（或只保留类型再导出），删掉重复解析实现 |
| `components/ConditionControl.svelte` | 按 `field.type === 'judgment'` 出现 | 按 `field.type === 'string'` 且 `trace/v1` 的 `judgmentFieldOf(type)?.name === field.name` 判定显示判断控件；候选从 `lib/semantics/` 本地推导；写回仍走 `saveDoc` |
| `lib/state/create.ts`、`lib/state/draft.ts` 与属性面板 `placeholder` 传参处 | 读 `field.ask`/`placeholder`/`focus`；`draft.ts` 的 `initialFromSingleRefFilters`（`:47`）从列表条件推新建草稿引用初值 | `create.ts` 改读 `field.extensions.ask === true`、`field.extensions.placeholder`（字符串时）、`field.extensions.focus === true`；`draft.ts` 的 `initialFromSingleRefFilters` **只看普通结构条件并显式忽略 `ListState.semantic`**（语义条件的 `target` 为 `<类型>.<字段>`，绝不能被当成草稿字段名或初值） |
| `lib/state/draft.ts` | 若有按 `'judgment'` 类型的特判 | 判断字段就是普通 `'string'`，初值规则按普通字符串处理 |
| `lib/home/distribution.ts` | 按 `role === 'lifecycle'` 和 `dropped` 画首页分布 | 生命周期字段与 `dropped` 列表改由 `trace/v1` 辅助函数给出；**继续用现有 `/api/collection/facets` 画首页分布，不为首页卡片拉全库语义投影** |
| `lib/views/config.ts`、`lib/collections/defaults.ts`、`lib/settings/overview.ts` 的 `boardSnippet`/`traceSnippet`/`isLinked` | 读 `field.role === 'lifecycle'` | 改调 `trace/v1` 生命周期推导辅助函数（未启用 `trace/v1` 的类型按无生命周期字段处理，矩阵 `status` 未写时报 `VIEW_STATUS_REQUIRED` 与原规则一致）；`parseViews` 其余不变；`overview.ts` 扩展出 6.5 的四区问题汇总数据组装纯逻辑（`hasIssues` 分页、`missingOnly` 懒加载、合并 `library.issues` 和语义问题列表） |
| `lib/state/listState.ts`（356 行）与 `FilterBar.svelte` | `ConditionState` 上有 `unreferenced`/`unreached`/`unmet` 三个布尔位，拼进引擎查询串；`FilterBar` 的 `judgedNaming()` 只覆盖这三种 | 按 6.6 落地：普通结构条件留在 `conditions` 供引擎查询；`ListState` 上新增 `semantic: Array<{ kind: 'unreferenced' \| 'unsourced' \| 'unreached' \| 'unmet'; target: string }>`，用 `前缀 ↔ kind` 对照表统一驱动解析、序列化、`activeFilters` 和 `removeFilter`（删掉三个布尔位在五个函数里的重复分支），**只支持这四个前缀**，不注册 `blocked.`/`cycle.`/`pending.`/`overlap.`；`FilterBar` 的语义命名映射扩到 4 种（含新增的 `unsourced` 文案），chip 常驻可点掉、随地址栏分享刷新；协调层把 `semantic` 各条件 ID 集在 TS 求交成单个 `ids` 走 `POST /api/query/docs` 与 `/api/query/facets`；类型不匹配或不适用输入按 6.6 返回空页且 chip 可正常去掉，不报 400 |
| `components/FieldControl.svelte`、`PropertyPanel.svelte` | 按 `FieldType` 选控件，引用字段展示 | `enum`/`string` 等 9 种控件照旧；`placeholder` 从 `extensions` 取；`PropertyPanel` 字段顺序仍按 `type.fields`；断引用等结构警告照旧来自 `doc.issues` |
| `DocumentDoc.svelte`、`TraceGroupHead`、`TracePanel`、`JudgmentBadges`、`MatrixView`、`TraceView`、`BoardCard`、`FilterBar`、`TableView`、`Home`、`Settings.svelte` 等 | 直接读引擎给的判断/到达/组结论；设置页只显示视图问题 | 文档弹窗保存后应用 `saved.fields` 即时显示；各组件改读协调层合成的视图模型或批量页行徽章结果；设置页加“问题汇总”四区（含正文断链折叠懒加载区和有 error 时的醒目入口提示） |
| `lib/i18n/codes.ts`、`messages/zh-CN.ts`、`messages/en.ts` | 错误码与问题码文案 | **请求错误码部分一行不改**（不新增任何请求错误码）。问题码部分**净减 1 个键**（删 4、加 3、留 6）外加 1 处文案分支扩展：<br>1. **删 4 个退役码**：`DOC_REF_CYCLE`、`TYPE_FIELD_ASK_INVALID`、`TYPE_FIELD_PLACEHOLDER_INVALID`、`TYPE_FIELD_FOCUS_INVALID`（`codes.ts` 和两张表同步删，Vitest 核对一致）；<br>2. **加 3 个新码**：引擎结构警告 `TYPE_FIELD_SYMMETRIC_INVALID`，以及两个 `trace/v1` 语义警告 `TYPE_SEMANTICS_MISSING`（文案按 `p.reason === 'target'` 区分目标未启用与自身未声明，参数带 `field`/`targetType`）和 `TYPE_FIELD_JUDGMENT_INVALID`（`judgment` 标记非布尔或写在非 `string` 字段上，参数带 `field`）。后两个常量定义在 `lib/semantics/` 并登记进 `codes.ts`；<br>3. **其余 6 个码原样保留在 `codes.ts` 和两表中**（改由 `trace/v1` 发出）：`TYPE_FIELD_TRACE_INVALID`、`TYPE_ENUM_DONE_INVALID`、`TYPE_ENUM_DROPPED_INVALID`、`TYPE_FIELD_INDEPENDENT_INVALID`、`TYPE_FIELD_JUDGMENT_MULTIPLE`、`DOC_CONDITION_INVALID`；其中 `DOC_CONDITION_INVALID` 文案函数内部按 `p.problem` 扩展 `syntax` 和 `semantics` 两个分支文案（`p.name` 参数复用），不改变函数签名形状，Vitest 照常核对 |
| `messages/zh-CN.ts`、`messages/en.ts` 的界面文案节 | `trace` 段有 `children`/`parent`；`list` 段有 `unreferencedBy`/`unreachedBy`/`unmetBy` | `trace` 段加 `bodyLinks`（正文链接）、`bodyBacklinks`（正文引用）；`list` 段加 `unsourcedBy(holder, field)`（无来源筛选片文案）与 6.6 的语义条件目标类型不匹配列表空态提示文案；加导出对话框/按钮/下载提示、设置页四区标题/空态/“检查正文断链”/“重新读取”等文案；数字用 `Intl`、单复数用 `counted()` |

`lib/save/controller.ts`、`lib/board/mover.ts` 里的 `pending`（在途请求数）与语义判断无关，不动。

新增 Vitest 重点用例（纯逻辑，无需 DOM）：

- `lib/semantics/` 差分测试：读取第 10.3 步抽出的共享夹具 + C++ 黄金结果，逐项比对进展、覆盖、无来源、阻塞、没做完、重合、依赖环（含作废过滤、自环、非自指 `depends` 不报环）、判断三态与计数、作用域、到了没到，以及导出 CSV/Markdown 除时间戳/版本行外的表格正文逐行相等。
- 4.1 的 fail-closed 规则：判断点名不存在类型（`problem: 'target'`）与未声明 `semantics` 类型（`problem: 'semantics'`）都返回 `met: null`；`has <字段>` 指向无 `semantics` 类型文档不算满足；关系目标未启用 `trace/v1` 时只出成员不出判断并给 `TYPE_SEMANTICS_MISSING`；`extensionLines` 给出的行号出现在问题对象里。`judgment` 标记写 `yes` 等非布尔或写在 `enum`/`ref` 字段上报 `TYPE_FIELD_JUDGMENT_INVALID` 并退化为普通字符串字段（不报 `DOC_CONDITION_INVALID`）。
- 6.6 列表语义筛选与 `listState`：四种前缀解析/拼装往返相等，旧的三个布尔位删除后普通条件与语义条件互不串扰；`blocked.` 等未启用前缀按未知参数忽略；多个语义条件由协调器在 TS 求交成单个 `ids` 数组（且结果为空时传 `"ids": []` 给假 API 并断言传出的是空数组而非缺省）；条件落点类型与 `col` 不匹配时返回空页且 `activeFilters`/`removeFilter` 照常显示和去掉 chip；`unsourced` 集合不含作废文档也不含写了断链编号的文档，`unmet` 集合只含 `met === false` 的非作废文档（不含判不了）；`initialFromSingleRefFilters` 忽略 `semantic`。
- 轮次令牌（模拟假 API）：保存后换轮，旧轮的响应晚到被丢弃、不覆盖新轮；新轮就绪前界面保留旧数据。
- 保存缓存策略：只改正文的模拟保存 → 新投影切片比对相等 → **复用同一个语义结果对象引用**（断言求值函数没有被再次调用）；改 `state` 字段的保存 → 结果引用更新且结论正确；本地 `saved.fields` 即时更新，不拿它推断整份缓存是新的。
- 导出格式化：BOM、CRLF、`=+@-` 前缀加单引号、竖线转义、中文标题、未判 `unjudged` 与空 `Met` 分支。

估算：前端净增约 **2,000–2,800 行 TS/Svelte 源码**（含纯 TS 语义模块、数据协调层、设置页汇总与导出交互；Vitest 测试另计）。因为没有快照版本号、也没有两套名单混用的分支，比上一版估算（2,200–3,000 行）略有收窄；C++ 侧净减更多（额外删掉 `trace.cpp` 约 240 行 SCC/环代码和关系 `unset`/`unreferenced` 计算）。

### 10.5 文档

| 文档 | 改什么 |
|---|---|
| `docs/design.md`（1,754 行） | 1.1/1.3：更新边界（引擎提取标准 Markdown 链接建图与钉号，不做双链/块 ID/正文勾选管理，不自动修复移动后的正文链接；CLI 只启动与初始化）；2 节加 `@links`；3.1（`:115-116`、`:123`）删 `check`/`export` 两行和说明段；4.4/4.5 更新钉号来源、纯 `#锚点` 解析、`@links` 与 `ref` 的分工；5.2 删 `judgment` 字段类型与引擎对 `trace`/`done`/`dropped`/`independent` 的解释（改述为 `extensions` 透传及 `trace/v1` 解释）；5.3 改为“引擎只报结构问题，语义问题由 `trace/v1` 在设置页集中展示（带 `extensionLines` 行号）”，判断句不再用 `DOC_FIELD_INVALID` 拦截；6 节（`:662`）视图问题查看位置改设置页；7.1 加 `hasIssues`、大编号集查询（含 **`ids` 键存在即过滤、空集返回 0 结果** 的规则）与 6.6 前端四种语义条件（`unreferenced.`/`unsourced.`/`unreached.`/`unmet.` 不发给引擎，含类型错配/不适用给空页、无来源排除作废且不用 `unset.` 跳转）说明；7.6（`:794`）去掉 `check` 提法；7.7 追溯整节重写（三种原始边、`symmetric`、追溯接口只出邻接与成员不出派生名单/环、`links` 两组、纯结构与语义边界、纯 TS `trace/v1` 求值与组头按整组算、投影缓存只活一轮、保存切片差分缓存、浏览器导出替代 CLI `export`、删 `:869` `check` 环输出）；8.3/8.4 不因这个提案改变（没有快照版本号，也没有对账）；8.7 接口（删 `/api/judgments` 和 `cycles` 参数，加 `POST /api/projection`、`POST /api/query/docs`、`POST /api/query/facets`，加 `hasIssues`、`missingOnly` 和各接口字段表）；8.8（含 `:1085`）保持请求错误码表不变（注明无新增请求错误码，问题码分引擎与 `trace/v1` 两组）；8.9/8.10（含 `:1225` `configCheck` 过时句）边界表更新：库加 `@links`/`backlinks`/`extractMarkdownLinks` 但明确不做语义和 SCC，宿主命令行只 `init`/`browser`，呈现负责 `trace/v1`、轮次协调、导出下载与设置页问题汇总；9.1/9.2 存储接口契约补编号集、`hasIssues`（不含语义参数）；11.4 前端数据层加纯 TS 语义模块、只活一轮的投影缓存、按轮协调与导出；13 节补导出 CSV 公式转义与 Blob 本地下载说明；14.6 加两道性能测量门槛（第 2 步后裸链路、第 4 步后完整循环）与 `@links` 基准；16 节（`:1587`、`:1595`、`:1600`、`:1615`、`:1633`）清理 `check`/`export` 相关里程碑描述与演进路线（笔记呈现可直接用 `@links` 和 `backlinks`；**16.2 里“按其余判断筛选：阻塞、循环、还没做完、重合”继续保留在演进路线**，注明本期只把已有语义筛选与无来源迁移到前端 `trace/v1` + 编号集查询，未来补筛选条入口时再开）；附录 A 分“引擎问题码”（加 `TYPE_FIELD_SYMMETRIC_INVALID`，删退役的 10 个码）和“`trace/v1` 语义问题码”（6 个保留码 + `TYPE_SEMANTICS_MISSING` + `TYPE_FIELD_JUDGMENT_INVALID` 共 8 个码，写清 `DOC_CONDITION_INVALID` 的 `problem` 取值 `syntax`/`semantics`/`target`/`values`/`relation`/`scope`）两张表 |
| `docs/adr/` | 新增一条总决策记录（三层语义边界、`@links` 与 `symmetric`、引擎只出原始邻接不出派生名单或环、纯 TS `trace/v1`、投影缓存只活一轮而不设快照版本号、保存切片差分缓存、CLI 只留 `init`/`browser`、并入未发布 API 5）。逐条标注“取代”或“调整”：<br>- 判断迁移：ADR-246、247、273、274、280、282–286、293–297 迁移/取代（语义由 `trace/v1` 解释）；ADR-287、288（种子与首页概览）调整。<br>- **求环与关系名单相关**：ADR-255（引擎按 SCC 报环）**被取代**（引擎删 SCC，环由 `trace/v1` 在过滤作废后的图上算）；ADR-257（`check` 报环）随 `check` 一并**被推翻**；ADR-263（关系响应带 `unreferenced`）**被推翻**（`RelationTrace` 不再带 `unreferenced`/`unset`/`cycles`）；ADR-275、296 中把语义筛选做成引擎查询参数（`unreferenced.`/`unreached.`/`unmet.`）的机制调整为前端语义条件 + `ids` 编号集查询（新增前端 `unsourced` 条件补齐无来源入口）；ADR-281、297 中把 `unreferenced`/`unset` 名单与组头判断放引擎响应的部分调整（通用 `unset` 筛选和 facets `unset` 计数保留为单篇结构判断）。**ADR-275 中“阻塞、循环、还没做完、重合不做成列表筛选”的决定本期明确继续有效**（标记为保留未推翻，待未来决定加筛选条入口时再立新 ADR 调整）。<br>- ADR-252（`related` 对称性）拆出 `symmetric`；ADR-251～268 逐条核对（ADR-259 的 `@children` 关系保留，仅接口去掉 `cycles` 维度；ADR-267 的“一份实现”精神继承，只是唯一实现改在 TS；ADR-268 `TraceService` 只读视图保留但只做结构）；ADR-260/264（`trace/rows` 与 `by`）保留。<br>- **CLI 相关（本轮新加）**：ADR-012、ADR-013（`tickink check` 及输出格式/退出码）明确**被推翻**，按规则移入 `part-4.md` 第 16 节，新 ADR 写明替代物是设置页四区问题汇总与各接口 `issues`；ADR-276（CLI `export`）标记被推翻/取代（导出改浏览器生成与下载；CSV BOM/CRLF/公式转义/表头规则继续有效，`--out` 不覆盖因改浏览器下载不再适用）。<br>- ADR-116（`/api/doc/backlinks` 预留）注明已实现真实语义；ADR-014（`init` 拷贝种子）、ADR-027（不做双链）、ADR-106/119（视图校验归呈现）不受影响保持有效 |
| `plugins/tracker/README.md`（约 883 行） | 清理全部 `tickink check`（`:47`、`:82`、`:165`、`:206`、`:227`、`:405`、`:524`、`:577`、`:627`、`:672`、`:694` 等）与 `tickink export`（`:403`、`:650`、`:782`）：“改完跑一次 `tickink check`”统一改为“界面点‘重新读取’后到设置页问题汇总查看（带文件和行号）”；`:782` 的 CSV 导出示例改为界面导出步骤。更新类型字段表（`symmetric`、`semantics: trace/v1`、`judgment: true`、`ask`/`placeholder`/`focus` 透传、未启用 `trace/v1` 类型的行为）；追溯一章补“正文链接/正文引用”两组、说明它们不参与覆盖/阻塞、说明追溯接口与判断结论的关系；导出一段写浏览器导出和格式规则；“已有知识库”写清三项 YAML 迁移与两处正文链接行为变化 |
| `README.md` | 命令表（`:36-37`）删 `check`/`export` 两行；说明 `init` 建库、`browser` 启动，问题在首页和设置页“问题汇总”看，追溯导出在界面下载 |
| `docs/dev_manual.md` | 第 2 节命令表（`:74-75`）删两行；第 6 节（`:148`）预热命令换成直接读文件（如 `python -c "import pathlib,sys; [p.read_bytes() for p in pathlib.Path(sys.argv[1]).rglob('*.md')]" <目录>`），并补一节“语义链路基准”：第 2 步后用 Node 22 `fetch` 脚本量投影/差分/保存循环裸地板（说明为什么不用 PowerShell `Invoke-RestMethod` 测 JSON 重的接口——避免 PowerShell JSON 解析时间混入引擎耗时，呼应 `:162` 的教训）；第 7 节（`:172`）把“因为 `tickink check` 查不到”改为“视图配置、语义问题和跨集合文档问题统一在设置页问题汇总里看” |
| `AGENTS.md` | 层次边界与编码约定段更新：引擎不管 `trace/v1` 与 `extensions` 内容，追溯接口只出原始邻接不出派生名单/环；语义集中在纯 TS `lib/semantics/`，界面组件不自己推语义结论、不读已删字段；写路径仍只有 `PATCH /api/doc`；问题码纪律写清两层（引擎码进 `model/issue.hpp`，`trace/v1` 码定义在 `lib/semantics/` 但同样必须登记进前端 `codes.ts` 和两张消息表由 Vitest 核对；请求错误码仍走 `error.hpp`、`httpStatusFor`、`test_host.cpp` 原流程） |

### 10.6 种子和工具

- 两套种子（`plugins/tracker/seed/types/*.yaml` 和 `seed-do178c/types/*.yaml`）：
  - **凡是要用 `trace/v1` 推导生命周期、做看板默认分组、首页分布或参与 `trace`/判断的类型，统一在文件顶部加 `semantics: trace/v1`**（默认种子的 `task`、`requirement`、`milestone`、`project` 四个都加；DO-178C 种子里所有写 `done`/`dropped`/`trace`/`independent`/`judgment` 或要被判断句引用的类型都加——特别是被 `criterion` 判断句点名的类型如 `task`、`hlr`、`llr` 等一个都不能漏，否则按 4.1 会触发 `TYPE_SEMANTICS_MISSING` 和判断判不了）。
  - `criterion.yaml`（及任何其他判断字段）改为 `type: string` + `judgment: true`；所有 `trace: related` 改为 `symmetric: true`（若有）。
  - 种子迁移测试（C++ `test_plugin.cpp` 结构检查 + 前端 Vitest 用 `lib/semantics/` 校验种子声明并断言零语义错误、零意外 `TYPE_SEMANTICS_MISSING`）一起加上，防止漏给某个种子类型加 `semantics`。
- 种子示例 `.md` 正文链接不用改，判断句文本不变。
- `tools/make-bench-library.py`：`TYPE_YAML` 等模板加 `semantics: trace/v1`（与种子一致）；正文生成时加入可控数量的跨文档 Markdown 链接（如每篇固定种子随机插 2～5 个 `[...](T-xxxx.md)` 或路径链接），使 `@links` 提取/解析和基准库体积有真实负载；被判断句引用的字段保持和种子类型一致。
- `tools/measure-bench.ps1`：头部注释（`:8`）和 `make-bench-library.py` 注释（`:13`）把 `tickink check` 预热改成直接读文件；脚本本身去掉 `cycles` 参数与对已删关系字段的引用，保留结构接口测量并加 `/api/trace` 的 `@links`、`missingOnly=1`、`/api/doc/backlinks` 以及 `POST /api/projection`、`POST /api/query/docs` 的测量（若某项用 PowerShell 计时口径，注明含 PowerShell 解析开销，精确链路以 Node `fetch` 基准脚本为准）。另新增一个 Node `fetch` 基准脚本（可放 `tools/measure-semantic-bench.mjs` 或前端 `scripts/` 下，不入库临时结果）：直接打本地非默认端口（带 `--no-open` 起的基准实例），跑第 10.7 节 Gate A 和 Gate B 两组测量并输出 JSON。

### 10.7 建议的顺序（带两道硬性能门槛）

1. **第 1 步：定契约、抽共享夹具与黄金结果。** 写清核心 YAML 键、`extensions` 与 `extensionLines` JSON 形状、`trace/v1` 语义规则（含 4.1 未启用类型的 fail-closed 规则）、语义问题码清单、投影与原始关系 JSON 形状（不加新错误码）。把现有 C++ 判断/覆盖/进展/环/重合/导出测试整理成机器可读输入夹具，用当前 C++ 跑出真实输出黄金文件，供 TS 差分测试用。
2. **第 2 步：引擎只做加法与链接图（不动旧语义求值）。** 引擎加 `symmetric`（暂与旧 `trace: related` 并存）、`extensionLines`、`extensions`（过渡期同时保留现有规范化字段，方便前端逐处切）、`POST /api/projection`、编号集查询 `POST /api/query/docs` 与 `POST /api/query/facets`、`hasIssues`、查询 `unset` 保持原样（留给第 6 步去豁免），`/api/trace` 支持 `@links` 和 `missingOnly`；加 md4c `extractMarkdownLinks`/`bodyLinks`，修 `resolveTarget` 纯 `#锚点`，钉号换用真实链接；图层加 `@links` 与真 `backlinks`。C++ 旧语义（含旧 SCC）这步保留。
3. **第 2 步末尾立刻跑【Gate A：裸链路地板测量】（硬门槛）。** 此时 `trace/v1` 还没写，用 Node 22 `fetch` 脚本（`.mjs`，直接用全局 `fetch`，不经过 PowerShell JSON 解析）对 1 万篇带链接基准库测量：
   - 拉 `/api/projection` + `JSON.parse` + 语义切片深比耗时（连续跑看分布与最小值）；
   - 完整模拟保存循环：`PATCH`（分“只改正文”和“改 `state` 字段”两组）→ 重取投影 → 切片差分 → `POST /api/query/docs` 带编号集查一页 + `POST /api/query/facets` 计数的端到端耗时与 JSON 字节量；
   - 同时记录引擎侧重扫、`PATCH` 自身耗时作参照，以及 `@links` 接口耗时。
   **不过关就先调投影接口形状/裁剪范围，不进入第 4 步写大规模 TS。**（第 3 步的纯结构工作不受影响，可并行先验收。）
4. **第 3 步：独立上线 `@links` 与非语义问题汇总（可独立发布验收的里程碑）。** 前端接 `kind: 'links'` 标签（`head.ts`、`relations.ts` 返回 `null`）和追溯面板/视图的“正文链接/正文引用”两组、真 `backlinks`；设置页先上线前三个纯结构分区（配置与视图问题、文档问题 `hasIssues` 分页拉全、正文断链 `missingOnly=1` 懒加载）；`create.ts` 等界面提示改读 `extensions`（若用 `extensions`，C++ 旧顶层字段可保留到第 6 步删）。此步完成时，**浏览器里已经能看全原 `tickink check` 能报的全部配置与文档结构问题（外加视图配置和正文断链）**，验收通过后可以单独发布。此时删 CLI `check` 甚至都有了前提，但为集中清理仍放第 6 步一起做。
5. **第 4 步：长出纯 TS `trace/v1`、数据协调层与导出，跑黄金差分和【Gate B】。**
   - 完成 `lib/semantics/`（含 4.1 fail-closed 规则、`extensionLines` 行号问题）与纯 TS 数据协调层（按轮丢弃晚到响应、投影切片差分缓存、保存合并刷新、设置页语义问题列表、导出格式化）。
   - 用第 1 步黄金夹具在 Vitest 里与 C++ 真实输出做**差分对齐**（进展、覆盖、无来源、阻塞、没做完、重合、依赖环、判断三态、作用域、到了没到、导出表格正文行）；协调器与缓存策略跑前述专项 Vitest。
   - **Gate B 硬门槛**：用 Node 对同一 1 万篇基准库跑完整真实链路（浏览器或 Node 加载同一 `lib/semantics/` 代码），量“自动保存（正文 vs 状态字段）→ 合并重取投影 → 切片差分（验证正文保存求值次数为 0）→ 变化时重算 → 编号集查询与页行徽章”的完整耗时。Gate B 通过才进入第 5 步切视图。
6. **第 5 步：逐个视图/功能切换。** 追溯面板与追溯视图（组头统计从全量投影边算 + 引擎 `items` 成员行）、矩阵（顶栏清单/行旗标改读 TS 语义结果，`graph.ts` 不再请求 `cycles`、不索引 `cycles`/`unset`/`unreferenced`）、首页生命周期推导（仍用 facets 画分布）、列表语义筛选（`listState` 分流 `unreferenced.`/`unreached.`/`unmet.`/`unsourced.` 到编号集查询）与页行徽章、判断控件改本地候选、设置页加“语义问题”第四区、导出按钮与 Blob 下载上线。浏览器冒烟（Edge headless + playwright-core）走通“打开 → 改正文自动保存徽章不乱闪 → 改状态自动保存进展/准则/里程碑同步更新 → 语义筛选列表与徽章数字一致 → 导出 CSV 下载且内容正确 → 手改坏类型 YAML 后设置页问题汇总带准行号报出”。
7. **第 6 步：删净旧实现、清理种子与文档。** 差分和两道 Gate 都过、界面全切完之后一次性删除：
   - C++ 语义与环：`judgment` 四个文件（787 行）、`FieldType::Judgment` 及 `condition` 别名、生命周期推导、`trace`/`done`/`dropped`/`independent`/`ask`/`placeholder`/`focus` 顶层规范化字段与全部相关校验、`independentLine`、`trace.cpp` 的 SCC/求环段（约 240 行）与组语义计算、`RelationTrace` 的 `trace`/`unset`/`unreferenced`/`cycles` 字段（前端此时已不读）、`TraceGroup`/`TraceRow`/`DocSummary` 的语义字段、`TraceService::unreferenced`/`unreached`、`/api/judgments` 路由与函数、引擎查询参数 `unreferenced.`/`unreached.`/`unmet.` 及 `query.cpp` 每页判断求值与 `unset` 的 `dropped` 豁免、`trace: related` 旧触发（统一只看 `symmetric`）；旧顶层 `ask`/`placeholder`/`focus` 序列化删除；引擎 `issue.hpp` 删 10 个码、加 `TYPE_FIELD_SYMMETRIC_INVALID`。
   - CLI：`runCheck`、`runExport` 及其全部格式化辅助、`printIssue`、`kCheckPageSize`、用法与分发两行；`plugin.cpp` 的 `"check"`/`"export"` 保留名；前端删 `DOC_REF_CYCLE` 和 3 个 UI 提示码（共 4 个码三处），加上第 5 步已验证的 `TYPE_FIELD_SYMMETRIC_INVALID`/`TYPE_SEMANTICS_MISSING` 键与文案。确认 `kApiVersion` 和 `requiresApi` 都仍是 `5`。
   - 种子与工具：两套种子按 10.6 迁移（所有应启用类型加 `semantics: trace/v1`），`make-bench-library.py` 同步，`tools/measure-bench.ps1` 更新测量项。
   - 文档：`design.md`、两份 `README`、`dev_manual.md`、`AGENTS.md` 按 10.5 回填；ADR 新增总记录并把推翻项按规则移到 `part-4.md` 第 16 节、其余标取代/调整。
   - 全量验证：Windows Debug、Windows Release、Linux `linux-release` 的构建和 CTest，前端 `npm run check && npm test` 全绿；在 1 万篇基准库上复跑 Gate B 与引擎结构基准留档。

接口第 5 版还没发布，过渡期兼容只用于差分测试与切换，不进入最终边界。

### 10.8 主要风险

- **正确性（三态、作废、断链、`has` 与 `unset` 区分、作用域等值比较、未启用类型宇宙、过滤后 SCC）**：必须用第 1 步共享夹具做 C++ 真实输出差分测试，且 TS 里只能有一个判断解析器、一个求值器和一套覆盖/无来源算法；4.1 的 fail-closed 分支各有 Vitest 用例。
- **前端协调层的并发与缓存 bug**：换轮的时机若写错，可能拿旧投影配新列表，或把只更新了一篇的保存响应当成整份新缓存。防线是第 10.4 节列的纯 TS 专项 Vitest（旧轮晚到丢弃、正文保存不重算、字段保存重算、保存响应不当作整份缓存）加上第 5 步浏览器冒烟实测连续打字场景。
- **投影链路性能不达标**：第 2 步后的 Gate A 在写大规模 TS 之前就把裸传输、`JSON.parse`、切片比对和保存循环量出来，不通过不进入重投入阶段，避免中途才发现要改接口。
- **`@links` 噪声与查询成本**：正文互链多的文档 `down:@links` 组可能很大（`total` 全量、`items` 一页 50 条，与现有组一致）；防止批量组头逐节点重扫全库 `@links`（批内建一次邻接）、设置页打开就自动拉所有 `@links` 全关系（已改 `missingOnly=1` + 懒加载）。性能测试把 `@links` 接口列入测量。
- **删掉 `check` 后用户漏看配置错误**：第 3 步先把设置页纯结构问题三区做扎实（带行号、可点开文档、有 error 给醒目入口），保证在删命令之前浏览器里的问题可见性已经超过原 CLI；种子测试保证自带 YAML 迁移不漏 `semantics`。

## 11. 不在这次范围里

- **前端接管全部普通结构查询。** 字段类型、条件筛选、排序、分页、facets 仍由引擎做（第 B 层）。投影只供语义运行时和语义筛选/徽章计算。
- **跨集合通用列表查询（`design.md` 7.4 的 `col=*`）。** 设置页文档问题汇总按集合发 `hasIssues=1` 再在前端合并，不做通用跨集合查询后端。
- **自动修复或重写正文链接。** 移动/重命名文件导致相对链接断掉时只在图和 `missing` 里如实报告，绝不批量改写其他 `.md` 正文去修链接。
- **Obsidian 双链（`[[...]]`）、块 ID、行内标签、原始 HTML `<a>` 链接解析、图片 `MD_SPAN_IMG` 进文档边。** 都不支持；`@links` 只收 `MD_SPAN_A` 标准 Markdown 链接（ADR-027 不变）。
- **矩阵视图直接画 `@links` 或 `@children` 作为 `link`。** 矩阵配置 `link` 仍限 `ref`/`refs` 字段（`parseViews` 规则不变）；`@links` 在追溯面板、追溯视图和 `/api/trace` 可用。
- **Node 版 CLI `check` 或 `export`。** 本期不交付；`lib/semantics/` 保持能脱离 Svelte/DOM 在 Node 运行的性质，未来需要脚本化时只写薄入口。
- **快照版本号。** 讨论过两种做法：响应上盖一个快照版本、由前端比对；请求带期望版本、对不上返回 409。都不做。它只为一件事服务：投影缓存跨页面保留时发现外部改动。投影缓存改成只活一轮之后，这件事交给产品现有的“重新读取”。以后真要让界面自动发现，在响应上加一个版本字段是纯加法，不破坏接口。也不为它引入任何新的请求错误码。
- **通用 YAML 规则/表达式语言。** `trace/v1` 是“固定 TS 解释器 + YAML 声明参数”，不在 YAML 里发明通用公式语言让用户自定义新种类派生规则（避免重演 ADR-283→295 的 DSL 膨胀）。
- **`label`、`labels`、`sections` 全部挪进 `extensions`。** 本期继续规范化输出，只有 `ask`/`placeholder`/`focus` 和语义键进 `extensions`。
- **把“阻塞 / 依赖成环 / 还没做完 / 重合”做成列表语义筛选（按选项 A，延续 ADR-275 和 `design.md` 16.2 的本期边界）。** 本期这四类判断照常由 `trace/v1` 计算并展示在追溯组头和徽章上（组头徽章语义不变），但**不注册 `blocked.`/`cycle.`/`pending.`/`overlap.` 地址栏筛选前缀、不做列表筛选入口**。原因：这四个今天没有现成的“在表格中查看”入口，`FilterBar` 也不直接添加语义条件；只加条件不加入口等于只能手敲 URL 的隐形功能。将来补做时，`trace/v1` 的单组/集合纯计算函数已经现成，`ListState.semantic` 数组和 6.4 的 `ids` 查询也已就位，届时只需决定入口形态（推荐在筛选条展开面板加“按判断筛选”分组，让用户直接在当前列表/看板开关，不挤追溯组头）并补前缀表与 chip 文案，不需要改引擎接口或重写语义求值。
- **SQLite 等第二存储后端的语义下推。** 需要更大规模或第二后端时另评。

## 12. 定稿确认

**本提案的待定项已全部收口，没有悬而未决的架构问题。** 最终确认结果汇总（便于执行时对照）：

- **模型与 CLI**：保留第 B 层（9 种字段类型与通用查询/排序/分页/facets 在引擎）；CLI 只剩 `init` 和 `browser`（含 `<呈现> browser`），`check` 删除、`export` 迁到浏览器（TS 生成文本 + Blob 下载）。
- **图与关系接口**：三种原始边（字段 `ref`/`refs`、`@children`、`@links`）；`symmetric: true` 接管 `trace: related`；`/api/doc/backlinks` 实现真实入向链接；追溯/关系接口只出原始邻接、成员行与 `missing`（`missingOnly=1` 支持只取断链），**不出** `unreferenced`/`unset` 派生名单和 `cycles`（引擎删除 `TraceCycle` 与全部 SCC 代码）。`@links` 不进 `trace/v1` 判断、不进 `doc->issues`、纯 `#锚点` 不产边。
- **键名与语义规则（定稿，不再改名）**：
  - 类型级语义声明键 **`semantics: trace/v1`**（存于 `TypeDef.extensions.semantics`；值格式“包名/版本”）。不用 `role`（已退役）、不用 `x-` 前缀、不用插件名 `tracker` 命名语义包。
  - 判断字段写法 **`type: string` + `judgment: true`**（布尔标记存于字段 `extensions.judgment`）。标记非布尔或写在非 `string` 字段上 → 语义警告 `TYPE_FIELD_JUDGMENT_INVALID` 并按普通字符串处理；同一类型有效判断字段超过一个 → `TYPE_FIELD_JUDGMENT_MULTIPLE` 且整类不判。
  - 其余语义键保持原名 `trace`（`derive`/`depends`/`affects`）、`done`、`dropped`、`independent`；未声明 `semantics: trace/v1` 的类型键不生效（报 `TYPE_SEMANTICS_MISSING`），判断句涉及未启用类型按 4.1 fail-closed 判不了（`met: null`）。
  - 行号来源：类型 YAML 键用 `extensionLines`，文档判断句用投影文档项的 `path` + `fieldLines`。
- **列表语义条件（选项 A）**：本期只做 `unreferenced`、`unsourced`、`unreached`、`unmet` 四种前端语义条件（6.6），`listState` 用 `ListState.semantic` 数组管理，多条件在 TS 求交成单个 `ids` 发 POST 查询；`ids` 键存在即过滤（`[]` 返回 0 条），缺省才不过滤。阻塞/成环/没做完/重合列表筛选留作后续独立增强（第 11 节）。
- **缓存**：没有快照版本号，也不做请求对账，不加 409 和任何新请求错误码。投影缓存只活一轮，轮在保存、删除、点“重新读取”时换，旧轮晚到的响应丢弃；投影做语义切片差分，正文自动保存不重算；本地 `saved.fields` 只用于即时显示。外部改动按产品现有的规矩点“重新读取”。
- **接口版本与代码规模**：并入未发布的第 5 版，`kApiVersion` 和 `manifest.json` 的 `requiresApi` 均保持 `5` 不动。前端 `codes.ts` 问题码净减 1 个（删 4、加 3、留 6），请求错误码零变化。
- **实施顺序**：按 10.7 执行——先契约与黄金夹具 → 引擎加法与 `@links` 图 → Gate A 裸链路基准 → `@links` 与非语义问题汇总独立上线 → TS `trace/v1` 与差分对齐、Gate B 完整保存循环基准 → 逐视图切换 → 删净 C++ 旧实现、迁移种子并回填文档与 ADR。

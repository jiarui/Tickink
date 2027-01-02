# 读接口收成一个查询模型：追溯、投影和列表是同一条 Query 的几种形状

**2027-01-02 落地。** M39 按本提案做完，现状以 `docs/design.md` 的 8.7、8.9 和 ADR-350 到 ADR-353 为准，本文留作来路。落地时和初稿不同的几处都改进了对应的节里：形状是六种不是七种（按编号取行并进了列表）；`*` 的邻域不分组时就是列表上的筛选，所以“列表上的展开”覆盖了反向链接和追溯组的交接；`under` 这个条件 op 随筛选的重写一起加进去了，子树统计只用它；`ids` 写成 `null` 和不认识的键都是 400。初稿写于 2027-01-02。

**同日 M40 也落地了**（ADR-354、ADR-355，现状在 `design.md` 7.1、7.4、7.7、8.7）：第 10 节写的 M40 和做出来的有四处不一样。引擎收窄而不是前端收窄：过不了条件的类型不参与排序列校验和聚合维度，首页发的就是 `scope: all` 加条件；首页是两个视图（「集合」卡片、「全部文档」表格），不是单独的跨集合页，列表页不设默认范围；`type=` 多选的键、聚合的 `type`/`collection` 维度没有做（两套种子都是类型和集合 1:1，集合片就够了）；关系上的展开当筛选在地址栏里是 `points.<关系>=<编号>` 和 `pointing.<关系>=<编号>`（`to.`/`from.` 是区间的前缀，占用了）。`both` 放开到了具名关系。

M26（ADR-298）之后引擎只出原始事实，读接口却按消费者分成了三组、十一个文档集的读端点，各自演化：列表和聚合、追溯的四个、投影、反向链接、标题清单。本提案给引擎定一个查询模型，把三组收成一条 `Query`、一个端点，按模型重组引擎的读侧，接口升到 6，旧端点退役。跨集合查询（M40）是它上面的第一个功能。

## 1. 动机

三处各自扫快照，出的问题是它们**之间**的：

- **一致。** 同一个库，追溯说这一组有 12 篇，查询按同样条件得出来也该是 12；投影里的边和追溯的边该是同一批。今天三处各算各的，没有东西保证。
- **关系扫描写了两遍。** `trace.cpp` 的 `pointingsOf` 和 `projection.cpp` 的关系循环是同一个循环体：遍历持有方类型的全部集合，取字段里的编号，按身份键解析，按被指向的文档归桶。规则两份，正是这个项目一直在避免的。
- **交接不精确。** 追溯组头的“在表格中查看”是把一个组交给列表，今天只能近似：落到第一个有表格视图的集合，编号最多带 300 个，引用列表的条件（`has.`）地址栏表达不了，两头都读的相关给不出链接。
- **回流被截断。** 投影喂语义层，语义层算出编号集回流给列表；编号集今天被单集合的范围截断，冲着别的类型去的条件只能给空页加一句提示。
- **第四个垂直切片。** 再来一个读接口，多半又是一套自己的范围解析、扫描循环和行。

| 读 | 范围怎么来 | 关系扫描 | 行 |
|---|---|---|---|
| `query`、`facets`、`titles` | `collectionRange(name)`，钉死单集合 | — | `DocSummary` |
| `traces`、`relation` | `collectionsOfType(类型)` | `pointingsOf`、`allPointings` | `TraceRow` |
| 投影的文档 | `collectionsOfType` 再自己排 | — | `ProjectionDoc` |
| 投影的关系 | `collectionsOfType` | **又写了一遍** | `edges` |

## 2. 三个问题，两个轴

三者各解决一个不同的问题，各自都挣到了自己的读法：

- **追溯**把没存的那一个方向算出来，装成一个节点的邻域。关系只存一头，反向边不在任何一篇文件里，只存在于全库索引上。
- **投影**给规则引擎一份完整、最小、带版本的快照切片。它不分页、只选字段、有版本令牌和增量，是给程序算的，不是给人看的。
- **查询**把符合条件的文档按人要的顺序列一页，跨集合只是范围放宽。

两个轴就说清它们：**问的是什么集合**（邻域 / 全量 / 符合条件），**给谁**（眼睛 / 程序）。投影在每一个取舍上都和另外两个相反，是从“给程序”来的。

## 3. 模型

所有的读都是同一份快照上的一条计划，用的算子是同一套：

| 算子 | 做什么 |
|---|---|
| Scan | 范围解析成若干段 `[begin, end)`，走一遍 |
| PointLookup | 按编号集点查 |
| Filter | 条件按类型编译，每篇判一次；`ids`、关键字、标签、`hasIssues`、`folder` 都在这里 |
| Resolve | 一个引用值按身份键全库解析成文档下标，带六种状态 |
| Expand | 一条关系的边：持有方 → 被指向方；带 `target` 时是筛选，不带时出边 |
| GroupBy / Count | 按关系、按目标、按字段分组计数 |
| Sort / Limit | 排序分页，次级键恒为 id 升序 |
| Project | 行的列清单：全字段、紧凑、选定的字段、编号、标题 |

算子之外有两块不是“选什么”：

- **Catalog（关系目录）。** 从类型声明推出来：每个类型的出向引用字段、入向引用字段、哪些是 `symmetric`、`@children`、`@links`。追溯的组头和每行能不能展开从这里来；具名关系的校验也靠它。今天散在 `groupHeaders`、`reachOf`、`expectedTypesOf`、`targetsOf` 里。
- **Sync（同步协议）。** 版本令牌和增量：epoch、日志窗口、“没有没了的文档”那条不变量（ADR-342、ADR-344）。它是套在一条计划外面的一层，今天只套投影。

**扁平不变量。** `Query` 是扁平的、字段固定的请求结构：没有递归，没有任意深度的布尔嵌套，没有多跳，没有子查询。写成测试：**Query 里没有任何字段装得下一个 Query。** 这是它和 1.3 否掉的“规则语言”的分界线——`conditions[]` 今天就是五个 op 的原子条件取交集，`expand[]` 是同一种东西。

**一条规则管 Expand 的方向。** `forward` 是从 target 沿关系走出去，`reverse` 是沿关系指进 target，`both` 只配 `*`，两头的都列、一篇只列一次。`@children` 的方向是子项 → 上级（子项用自己的文件夹名“指向”上级）。范围管的是出来的一方：筛选时管 items，出边时管持有方。

## 4. 线上

一个端点：`POST /api/query[?lang=…][&refresh=1]`。请求体是 `Query`，响应是活跃那一支领域类型自己的 JSON。

```jsonc
{
  "scope": { "collection": "tasks" },          // 或 { "type": "task" }、{ "types": ["task", "milestone"] }、{ "all": true }
  "q": "", "tag": [], "conditions": [], "ids": [], "hasIssues": false, "folder": "",   // 筛选，同今天
  "expand": [ { "relation": "task.milestone", "direction": "reverse", "target": ["M-0003"], "by": "state", "missingOnly": false } ],
  "groupBy": ["relation", "collection"],        // relation | collection | target | 字段名
  "fields": "all",                              // all | compact | ids | titles | { "<类型>": ["字段", …] }
  "sort": ["-id"], "page": 1, "pageSize": 50,   // trace 的 pageSize 是每组的行数，0 是只要组头
  "since": "",                                  // 投影：上次拿到的版本令牌
  "by": ""                                      // rows：行上另带的一个枚举列
}
```

### 4.1 六种形状

`shapeOf(Query)` 认这六种，其余 400。

| 形状 | scope | 筛选 | expand | groupBy | fields | 分页 | since | 替代的旧端点 |
|---|---|---|---|---|---|---|---|---|
| list | 任意 | 任意 | 可选一项：具名关系必带 target，或 `*` 带一组 target（不分组） | — | all（默认）或 compact；compact 可带 `by` | 页 | — | `collection/docs`、`query/docs`、`doc/backlinks`、`trace/rows` |
| facets | 任意 | 任意 | — | 字段名；省略是今天的维度 | — | — | — | `collection/facets`、`query/facets` |
| trace | all | — | 恰一项：`*`、both、target 1..500 | `["relation"]` 或 `["relation", "collection"]` | compact | pageSize 0..500，默认 50 | — | `doc/trace`、`doc/traces` |
| relation | type | — | 恰一项：具名、forward、无 target；可带 by、missingOnly | `["target"]` | ids | — | — | `trace` |
| projection | types（可省，取 fields 的键） | — | 0..n 具名、forward、无 target | — | map | — | 可选 | `projection` |
| titles | collection 或 type | — | — | — | titles | — | — | `collection/titles` |

几条细则：

- list 的 expand 是**筛选**（半连接）：reverse 时 items 是指向 target 的持有方，forward 时是 target 指向的文档，`*` + both 时是全部邻域。它和别的筛选条件取交。追溯组的“在表格中查看”从此是一条精确的 Query。
- relation 的 `scope.type` 是持有方的类型；`@children`、`@links` 也写在它下面。`missingOnly` 为真时 `groups` 是空数组、只算 `missing`。
- 按编号取行是列表的一种：`ids` 加紧凑行，`by` 指定一个枚举字段时把取值放在行的 `value` 里（文档的类型没有这个字段时那一行没有）。引擎给快照顺序的一页，顺序照请求由调用方排回去（最多 500 行，一个小请求）。引擎不再为点查立一种形状：扁平参数的形状推断里它和紧凑行的列表分不开。
- projection 的每条 expand 的持有方类型必须在 scope 的类型里（否则 400）；`fields` 里字段清单为空的类型也列出它的文档。
- titles 只列编号正常的文档，按编号排，不分页。范围只能是一个集合或一个类型。
- `*` 带一组 target 但不分组，就是列表上的筛选：全部邻域平铺成一页，和别的条件取交。追溯组的交接和反向链接都走它。
- 以后要放开的形状不在这里：分组列表（看板、树）和子树统计（`conditions` 多一个 op `under`，对 `folder` 合法）是 M39 之后的事，放开只改验证器。

### 4.2 响应

每种形状返回它那支领域类型自己的 JSON，和今天逐形状相同，不做超集：

| 形状 | 响应 |
|---|---|
| list | `{"items": [DocSummary 或 TraceRow], "total", "page", "pageSize"}` |
| facets | `{"total", "tags", "fields"}`，同今天 |
| trace | `{"items": [{"id", "groups": [TraceGroup]}]}`，顺序照请求，找不到的 target 不在里面；单篇就是一项 |
| relation | `{"relation", "groups", "missing"}`，同今天 |
| projection | `{"docs", "relations", "version", "delta"?}`，同今天 |
| titles | `{"items": [{"id", "title"}]}` |

`fields: all` 的行带显示名，按 `lang` 回退。前端的类型用重载关联请求和响应：`postQuery(q: TraceQuery): Promise<TraceResult>`。

### 4.3 错误

沿用 8.8 的码，读端点的错误行合并成一组：

| 情形 | 码 |
|---|---|
| 请求体不是 JSON 对象；键或值不是合法 UTF-8；不认识的键 | `BAD_REQUEST` |
| `scope` 缺失或形状不对；`ids` 键在但不是数组（`null` 也拒） | `BAD_REQUEST` |
| `scope.collection` 不存在 | `COLLECTION_NOT_FOUND` |
| `scope.type`、expand 的关系里的类型不存在 | `TYPE_NOT_FOUND` |
| 参数组合不是七种形状之一 | `BAD_REQUEST`，`params` 带第一个不合法的键 |
| `conditions[].op` 不是六种、条件不合字段、排序列不可排、`pageSize` 越界、`ids` 不是字符串数组、`hasIssues` 不是布尔 | `BAD_REQUEST` |
| expand 的关系不是“类型.字段”、字段不是引用字段；`by` 不是枚举字段；target 多于 500 | `BAD_REQUEST` |
| `since` 形状不对 | `BAD_REQUEST` |

读接口不再报 `DOC_NOT_FOUND`：trace 和 rows 里找不到的编号只是不在结果里，单篇追溯的调用方自己判。

## 5. 引擎重组

不是把旧的函数体搬到 `run` 后面，是按模型重切。**领域类型一个不改**：`DocSummary`、`Facets`、`TraceRow`、`TraceGroup`、`RelationTrace`、`Projection` 原样，`QueryResult` 是它们的 variant（`library.hpp`）：`Page<DocSummary>`、`Page<TraceRow>`、`Facets`、`vector<NodeTrace>`、`RelationTrace`、`Projection`、`vector<DocRef>`。

```
model/query.hpp              Query、Scope、Expand、QueryShape（请求类型）
model/trace.hpp              TraceRow、TraceGroup、RelationTrace（不动）
library/projection.hpp       ProjectionDoc、ProjectionRelation、Projection（ProjectionRequest 删掉）
library/query.hpp            QueryService：一份快照上的只读评估器，run(Query) → QueryResult；
                             公开的 idsOf、forEachId、collectionsOfType、RelationScan、allPointings
library/query/internal.hpp   算子之间的内部声明，只在 library/query/ 里用
library/query/scope.cpp      Scope → 若干段区间；类型、集合不存在的错在这里
library/query/catalog.cpp    关系目录：出向、入向、symmetric、parentOf、parseRelation、groupHeaders、reachOf
library/query/filter.cpp     按类型编译、conditionHolds、under、in.<ref> 走 Resolve、分页校验
library/query/expand.cpp     pointingsOf/allPointings 加 @children、@links；有序正向边；traceCore、expandSet
library/query/rows.cpp       紧凑行 rowOf（DocSummary 的 summarizeDocument 留在 document.cpp，写路径也用它）
library/query/facets.cpp     聚合计划：维度、位掩码、只给每个类型里一样的字段
library/query/evaluate.cpp   shapeOf、QueryService::run 按形状分发、列表和标题清单计划；列表的快路径原样保留
library/query/trace.cpp      追溯和整条关系两条计划
library/query/projection.cpp 投影计划
library/query/sync.cpp       版本令牌和增量
```

`trace.cpp`、`projection.cpp`、`query.cpp` 三个文件消失。`TraceService` 泛化成 `QueryService`：`Library::run(Query, refresh)` 取快照、带上链接图的缓存和投影日志、转发；测试可以直接拿一份手搭的快照构造 `QueryService`，不必建整库（ADR-268 的好处跟过来）。

`Library` 的九个读方法（`query`、`facets`、`titles`、`trace`、`traces`、`relation`、`traceRows`、`projection`、`backlinks`）并成 `run` 一个。`info`、`types`、`collection`、`document`、`readDocument`、`render` 和全部写路径不动。测试里用 `tests/support/queries.hpp` 的构造函数（和前端 `lib/query/` 同一份清单）加 `runAs<T>`。

横切对齐，都在算子里做一次：

- **Scope 四种**（collection / type / types / all）贯穿全部形状。单集合的配置有错误时照旧列出（`kNoType`）。
- **条件按类型编译。** 范围里有几种类型就编几份；类型没有这个字段，它的文档一律不命中，`unset` 也一样（条件把范围收窄到声明了它的类型）。声明了该字段的每个类型都得接受这个条件，否则 400。
- **`in.<引用字段>` 走 Resolve。** 按身份键比，补零位数不同算同一个编号，和 `in.id`、追溯的解析一个规矩。规范写法的编号照旧命中，只有位数不同的从“不命中”变成“命中”。
- **投影的关系走 Expand。** `RelationScan` 多带一份按扫描顺序的正向边（持有方按集合、快照顺序，目标照文件里写的先后），投影的增量只访问变化了的持有方。前端 `applyDelta` 靠“合出来和整份同序”判没变，顺序不能变。
- **快路径。** list 形状不带 expand、不排序时按快照顺序取页（ADR-348）；聚合的位掩码（ADR-337）；批组头一条关系在一个集合里只扫一遍。评估器按形状分发，“一份算子”不是一个通用循环。

## 6. 宿主

`api.cpp` 里 GET 的参数解析整个删掉，剩 `parseQuery(json) → Query`（UTF-8 检查在这里）、`handleQuery`、`std::visit` 写结果。`serialize.cpp` 现有的 `toJson` 都留着，多一个按形状的入口；`projectionToJsonText` 的直接写正文保留。

路由：删 `GET /api/collection/docs`、`GET /api/collection/facets`、`POST /api/query/docs`、`POST /api/query/facets`、`GET /api/collection/titles`、`GET /api/doc/trace`、`GET /api/doc/traces`、`GET /api/trace`、`GET /api/trace/rows`、`POST /api/projection`、`GET /api/doc/backlinks`；加 `POST /api/query`。`POST /api/collection/docs` 是新建，不动。

## 7. 前端

三层：

- `lib/api/types.ts`：`Query` 是**按形状的联合类型**（`ListQuery | FacetsQuery | TraceQuery | RelationQuery | RowsQuery | ProjectionQuery | TitlesQuery`），非法形状在编译期就拼不出来；线上仍是扁平结构。各形状的结果类型沿用今天的 `PageResult`、`Facets`、`NodeTrace`、`RelationTrace`、`TraceRow`、`Projection`、`TitleEntry`。
- `lib/query/`（新，纯逻辑，带 Vitest）：构造函数 `listQuery`、`facetsQuery`、`traceQuery`、`headsQuery`、`relationQuery`、`rowsQuery`、`projectionQuery`、`titlesQuery`、`backlinksQuery`；交接用的变换留给 M40。
- `lib/api/queries.ts`：`postQuery` 按形状重载，`fetchDocs`、`fetchFacets`、`fetchTrace`、`fetchProjection` 这些函数名和签名留着，内部换成 `postQuery(build(…))`。列表也统一走 POST。单篇追溯的 target 不在结果里时合成和今天一样的 `DOC_NOT_FOUND`，面板的错误处理不改。

调用处 16 个文件：`Collection.svelte`、`Home.svelte`、`Settings.svelte`、`BoardView`、`MatrixView`、`TraceView`、`TreeView`、`TracePanel`、`ExportDialog`、`PropertyPanel`、`refs/options.svelte.ts`、`semantics/store.svelte.ts`、`semantics/query.ts`、`settings/issues.ts`、`trace/graph.svelte.ts`、`api/queries.ts`——多数只改导入，逻辑不动。

## 8. 版本

删端点是破坏性变化，接口升到 6：`kApiVersion` 和 `manifest.json` 的 `requiresApi` 一起改，按 ADR-270、ADR-278 的先例。旧清单的插件被跳过并给一条警告；目前只有 `tracker` 一个呈现，和引擎同仓库同构建，没有东西会被跳过。语义夹具 `proposal-example` 的 `source` 字段指着已删的旧提案，是出处标注，测试不读，不动。

## 9. 测试与不变量

- **计划间不变量（永久）。** 追溯组 == 带 expand 的列表（同样的 total，同样的编号集）；投影的一条关系 == 整条关系正向的边（同序）；`in.<ref>` 的命中 == 对应 expand reverse 的命中；rows 的行 == 对应追溯组第一页里的行。
- **兼容期不变量（只在分支里）。** 第 10 节第 1 步的壳存在时：每个旧 `Library` 读方法的输出 == `run` 按对应 Query 的结果。壳删掉时这组测试一起删，换成上面的永久不变量。
- **golden 不动。** `golden.test.ts` 的 39 个夹具逐项相等；`capture-semantics-golden.mjs` 改打新端点后重采一次，采出来的必须和入库的一样。
- `test_host.cpp` 按形状重写状态码表（第 4.3 节）。
- 基准：`measure-bench.ps1`、`measure-semantic-bench.mjs` 改打新端点，重测一遍，对照 `bench-results.json` 证明 ADR-337、340、342、348 没有回退；数字重标后回填 14.6。

## 10. 里程碑

**M39（本提案）：退役、重组、升 6，语义不变。** 顺序上让不变量当安全网，每一步全绿：

1. 引擎长出 `QueryService`，旧的 `Library` 读方法**临时**改成“填 Query → run → 取那一支”。行为不变，旧测试原样绿。壳只活在分支里（实际做的时候三个边角行为在壳里补回来：批量的空编号是空结果、单篇的 `pageSize` 至少 1、按编号取行顺序照请求）。
2. 横切对齐（第 5 节）加计划间不变量。
3. 宿主加 `POST /api/query`；`test_host.cpp` 按形状重写。
4. 前端换成构造函数加 `postQuery`。
5. 一起删：旧 `Library` 读方法、十一条路由、GET 解析、分支内的壳；`kApiVersion` 升 6；文档回填。

**M40：跨集合查询。** scope 的 type / types / all 本来就在 `run` 里，聚合加 `collection`、`type` 两个维度，`collection`、`type` 成为系统列。前端是新活：`ListState.scope`（`col=` / `type=` / `col=*`）、表格按行自己的类型渲染、列并集与冲突列、筛选条只给无冲突维度、集合页按范围分支、顶栏和首页入口。交接和回流变成 Query 变换：`ListState` 加 `has.` 前缀后引用列表的组也精确；`scope: all` 让冲着别的类型去的空页和提示整个消失；设置页问题汇总变成一个 Query。

**之后。** 分组列表（`groupBy: [字段]` + 每组成员 + 每组页，看板和树各收成一个请求）；子树统计（`under`）。

## 11. 文档与工具盘点

| 位置 | 要动的 |
|---|---|
| `docs/design.md` | 8.7 接口表重写（十一条并一条，响应表按形状）；8.8 读端点的错误行合并；7.1、7.4、7.7、11.4 里的端点名；8.9 加“查询模型”小节；14.6 数字重标；16.1 加 M39 |
| `docs/adr/` | 新增 ADR-350（查询模型与扁平不变量）、ADR-351（按类型编译、`in.<ref>` 走身份键、投影走展开）、ADR-352（读侧按算子重组、`TraceService` 泛化成 `QueryService`）、ADR-353（收成一个端点、退役、升 6、响应不做超集）。ADR-268 挪进被取代；ADR-095、116、248、256、259、260、264、267、258 留在原节，性质一栏加一句注：理由仍成立，形状成了查询的形状 |
| `AGENTS.md` | 语义那一行的 `POST /api/projection`；接口版本那句（`kApiVersion` 和 `requiresApi` 都是 6） |
| `docs/dev_manual.md` | 基准一节提到的端点 |
| `plugins/tracker/README.md` | 给前端开发者的那一处端点说明 |
| `tools/` | `measure-bench.ps1`、`measure-semantic-bench.mjs`、`capture-semantics-golden.mjs` |
| 测试 | `test_host.cpp` 重写；`test_query.cpp`、`test_trace.cpp`、`test_library.cpp`、`test_write.cpp`、`test_bench.cpp` 迁到 `QueryService`；新增 `tests/support/queries.hpp` |

## 12. 没定的事

- 分组列表的每组成员上限和每组的排序，做到看板时再定。
- 列表要不要版本化：Sync 是独立的一层，套得上，但没有需求之前不动。

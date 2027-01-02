# TickInk：给代理的工作说明

本地优先的 Markdown 知识库引擎。数据是文件夹里的 `.md` 加 YAML frontmatter，引擎只读写文件，不做版本管理。一个 C++20 可执行文件（库加宿主）加目录式插件，第一个呈现是追踪（`tracker`，Svelte 5 前端），不绑定某一种业务：任务、需求、里程碑、项目都只是它的种子。

## 先读什么

| 要做的事 | 读哪里 |
|---|---|
| 改行为、加功能 | `docs/design.md` 的对应章节，它是活的设计文档 |
| 想知道为什么这么做、一个取值能不能改 | `docs/adr/`，按 `ADR-编号` 引用 |
| 构建、测试、调试、WSL、性能测量、发布 | `docs/dev_manual.md` |
| 改追踪插件的前端、种子，或者给已有的库补配置 | `plugins/tracker/README.md` |

## 文档

改了行为要回填 `docs/design.md`。定了新的技术决定，或者推翻了旧的，在 `docs/adr/` 里对应的节加一行；被推翻的挪到最后一个文件的第 16 节。

**文档怎么分文件：**

- 要按顺序通读的长文保持一个文件，再长也不拆：`design.md`、`dev_manual.md` 和各个 README 都是。
- 用来查阅的文档条目彼此独立、读者只查其中一块，超过两百行左右就拆。拆进一个以文档名命名的小写目录，文件叫 `part-<n>.md`，n 从 1 起，不留总的入口文件。决策记录就是这样：`docs/adr/part-1.md` 到 `part-4.md`。
- 按顶层章节整段地分，不从一节或一张表中间断开，相邻的章按主题归到同一个文件。第一个文件放全篇的说明和目录，写明每一节在哪个文件；其余的文件开头用一两行写明是第几部分、含哪几节。
- 别处不写 `part-<n>.md`，重新分的时候编号会变。引用稳定的东西：决策记录写 `ADR-编号`，设计文档写章节号，指整篇就写目录名。

## 目录

| 路径 | 内容 |
|---|---|
| `src/platform/` | 平台适配层，`*_posix.cpp` 和 `*_win.cpp` 成对出现。Win32 只允许出现在这里 |
| `src/lib/` | 引擎：`frontmatter/`（按键块解析与改写）、`library/`（扫描、索引、校验、写入、附件；读侧的算子和求值在 `library/query/`）、`model/`、`render/`（md4c）。不含 HTTP |
| `src/host/` | 命令行、HTTP 服务、插件加载、JSON 序列化 |
| `plugins/tracker/` | 呈现插件：`manifest.json`、`seed/`、`frontend/`（源码）。`web/` 是构建产物，不入库，不要手改 |
| `tests/` | Catch2，一个测试可执行文件，按主题分文件。只测结构和原始图；判断、语义名单、环、导出表格、按轮协调都在前端 Vitest 里（`lib/semantics/` 的黄金差分对着 `__fixtures__/*/golden.json`） |
| `tools/` | `msvc-env.cmd`；性能脚本 `make-bench-library.py`、`measure-bench.ps1`、`measure-semantic-bench.mjs`，入库的结果是 `bench-results.json`；`capture-semantics-golden.mjs` 重采夹具的投影 |
| `bucket/` | Scoop 的清单 `tickink.json`，本仓库当桶用。版本、地址和哈希在 Release 发出来之后更新，做法见 `docs/dev_manual.md` 第 9 节；压缩包的名字或顶层目录改了要连它一起改 |
| `docs/` | `design.md`、`dev_manual.md`，决策记录在 `adr/` 下 |

## 构建与测试

```bat
tools\msvc-env.cmd cmake --preset windows-release
tools\msvc-env.cmd cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

Linux 换成 `linux-release` / `linux-debug`，不用包一层。前端检查不依赖 CMake：在 `plugins/tracker/frontend` 下跑 `npm run check && npm test`。

提交之前 Windows 的 Debug 和 Release、Linux 的 `linux-release` 都要绿。只跑一部分用例、在 WSL 里构建、Git Bash 下的写法见 `docs/dev_manual.md`。在 Git Bash 里调上面第一条要写成 `cmd //c "tools\\msvc-env.cmd …"`。

## 层次边界

- 库不包含 HTTP，也不知道宿主和呈现的存在。宿主调用库，库从不调用宿主。`platform/` 不依赖库。
- 引擎只做类型化文档图的结构：字段类型、编号、引用解析、三种原始边（字段引用、`@children`、`@links`）、通用查询。它不解释语义：类型文件里的 `semantics`、`trace`、`done`、`dropped`、`independent`、`judgment` 和界面提示 `ask`、`placeholder`、`focus`、`filter`、`deadline` 原样进 `extensions`（行号进 `extensionLines`），写错了也不报，只校验 `symmetric` 的形状。查询只出原始邻接和成员，不出没被指向、没设置的清单，不找环，不下判断；`unset` 只是单篇文档的键在不在。要给引擎加“认得某个业务声明”的代码之前先停下来问。
- **文档集的读只有 `POST /api/query`。** 请求体是一条 `Query`（`model/query.hpp`），参数的组合推得出六种形状（列表、聚合、追溯、整条关系、投影、标题清单），`shapeOf` 认不出的组合是 `BAD_REQUEST`；不加判别字段，`Query` 里也没有任何字段装得下一条 `Query`。求值在 `library/query/`：范围、关系目录、筛选、展开、行、聚合各一个文件，`evaluate.cpp` 按形状分发，列表不排序时按快照顺序取页的快路径不能动。再加读接口先写计划：算子够就加一条计划，要新算子先问。前端拼查询走 `lib/query/build.ts`（纯逻辑，带 Vitest），传输只有 `lib/api/queries.ts` 的 `postQuery`（按形状重载，请求和响应的类型关联）；列表页（`components/ListPage.svelte`）不设默认范围，`ListState.collection` 可空、不写就是全库，范围里类型相关的显示规则在 `lib/list/scope.ts`，交接（追溯组、清单落到哪）只有 `lib/trace/relations.ts` 的 `groupListState`、`semanticListState` 一条规则，不要再去找“第一个有表格视图的集合”；`fetchDocs`、`fetchTrace` 这些函数名留着，不要再开第二个传输。测试里拼查询用 `tests/support/queries.hpp`，和前端同一份清单。改 `library/query/` 之前先读 `docs/design.md` 的 8.7 和 8.9。
- 引擎内部的路径一律是 UTF-8 字符串，用 `/` 分隔；只在系统接口的边界用 `platform::utf8ToPath`、`pathToUtf8`、`tryPathToUtf8` 转换。
- 库里不直接打印，也不写日志文件。请求没做成就 `throwError(码, 英文 message, params, details)`，HTTP 状态码由宿主按码决定（`httpStatusFor`）。不致命但该让人知道的事（比如本地副本写不进去）走构造时注入的 `Logger`，`browser` 命令把它接到 stderr。
- `Library` 的公开方法可以从多个线程调用，重扫在状态锁之外做。改 `scan.cpp`、`write.cpp`、`library.cpp` 之前先读 `docs/design.md` 的 8.3 和 8.4；改 frontmatter 的改写之前先读 4.3。

## 写路径与安全

- 文件归用户。改写只动被改的键块和正文，其余字节不动；不认识的键原样保留；新键追加在 frontmatter 末尾。规则在 `docs/design.md` 4.3，`tests/test_rewrite.cpp` 和 `tests/test_write.cpp` 是逐字节比对的。
- 请求守卫（Host、Origin、Content-Type）在 `src/host/src/server.cpp` 的 `guard()` 里，所有请求先过它。
- 附件的提供白名单和上传白名单是同一份表，在 `src/lib/src/library/attachments.cpp`；`/raw/` 的路径校验在 `Library::attachmentPath`。规则见设计文档 13 节。
- 前端只有一个 `{@html}` 入口（`Preview.svelte`），插入前必须过 DOMPurify。引擎的渲染结果本身不消毒。
- 只加载 exe 旁边的 `plugins/`，不加载知识库目录里的任何东西。
- nlohmann 的 `dump()` 遇到非法 UTF-8 会抛异常。来自文件系统或请求的字节（Linux 上的文件名、URL 路径）先过 `isValidUtf8` 再放进 JSON。

## 编码约定

- C++20，警告视为错误：MSVC 是 `/W4 /WX`，GCC 和 Clang 是 `-Wall -Wextra -Wpedantic -Werror`。MSVC 放过而 GCC 不放过的有：缺 `<cstdint>`、对 `const` 值用 `std::move`、聚合初始化少字段。
- 自己的头文件用 `""` 引入，第三方的用 `<>`。
- 注释用中文，写“为什么”而不是“做了什么”，密度和周围的代码一致。不做无关的格式化。
- 注释里不引用文档：不写文档的文件名、章节号，也不写 `ADR-编号`。注释自己把规则和理由说清楚；文档会挪、章节号会变，引用迟早对不上。
- 前端用 Svelte 5 的 runes 管状态，不引状态库。路由、i18n、保存控制都是自己写的，在 `src/lib/` 下。
- 前端里不写业务的名字：不出现类型名（`task`、`project`）和字段名。要按类型区别对待时，读类型文件里的声明（类型和字段上的 `extensions`，`symmetric`、`label`、`of`），或者按类型定义推（被引用、上下文引用）。实在要为一个类型单开入口，先问。
- 语义（进展、覆盖、无来源、阻塞、成环、重合、判断、到了没到）只有一份实现：纯 TS 的 `plugins/tracker/frontend/src/lib/semantics/`（`trace/v1`），不 import Svelte、不碰 DOM，吃投影查询（`POST /api/query` 的投影形状）的类型声明、字段值和边。组件只读它的结果，不自己按声明推结论，也不读引擎响应里的判断字段（已经没有了）；接口 `kApiVersion` 和 `manifest.json` 的 `requiresApi` 都是 6（M39 把文档集的读收成一个端点、退役了十一个旧端点，还没有发布）：只加不改（新增键、新增可选的请求字段）不升版本，改键名、改类型、删键这类破坏性变化要升到 7，旧清单的插件会被跳过并给一条警告。
- 文案全部进消息表。`messages/zh-CN.ts` 是键和函数签名的来源，`en.ts` 的类型由它推导。问题码分两层：引擎的结构码在 `model/issue.hpp` 的 `issue_code`，`trace/v1` 的语义码（`TYPE_SEMANTICS_MISSING`、`TYPE_FIELD_TRACE_INVALID` 这些）常量在 `lib/semantics/`，但两层都必须登记进前端 `codes.ts` 和两张消息表（Vitest 逐个核对有文案）。请求错误码走原流程：`model/error.hpp` 的 `errors::`、`httpStatusFor`、`tests/test_host.cpp` 的状态码表和设计文档 8.8；问题码进附录 A 对应的那张表。
- 数字用 `Intl` 排版，单复数用 `lib/i18n/plural.ts` 的 `counted()`。
- 写文档的接口只有 `PATCH /api/doc`，前端只经 `lib/api/queries.ts` 的 `saveDoc` 发，不要另开写入口。文档弹窗的自动保存用 `SaveController`（`lib/save/`，同一时间最多一个在途请求），看板用 `CardMover`（`lib/board/mover.ts`，每张卡片最多一个在途），两者都是把发送函数注入进来的纯逻辑。拖拽和“移到…”菜单都走 `BoardView.svelte` 的 `move()`，再进 `CardMover.move`。树里挪动文档是结构调整不是写内容，走 `POST /api/doc/move`（`moveDoc`），同样拖拽和菜单都走 `TreeView.svelte` 的 `move()` 进 `TreeMover.move`（`lib/tree/mover.ts`），不做乐观覆盖。
- 文档开在列表页（集合页、首页的表格视图）上的弹窗里，`doc` 是页面地址上的一个参数（`route.ts` 的 `docOf`、`withDoc`），不进列表状态。开关弹窗、关闭（×、Esc、遮罩、后退）都是一次导航，离开守卫原样适用，不要给关闭另开一条绕过 `router.navigate` 的路。
- Svelte 5 的 props 是 getter。在 `$derived` 和 `$effect` 里直接读 `Collection.svelte` 的 `search`、`collection` 这类来自路由的 prop，等于依赖整个路由对象，每次导航都会重算。先包成只含字符串的派生值（`listSearch`、`listCollection`），再往下用。`ListPage` 是集合页和首页表格视图共用的那一页，两边只差页头，不要为首页另抄一份列表。
- `ref`/`refs` 字段的 `of` 写的是类型名，不是集合名（集合名不稳定）。`of` 写得不对只报警告（`TYPE_FIELD_OF_INVALID`），不让类型失效。
- `.cmd` 文件里只能有 ASCII（cmd 按 OEM 代码页读批处理），`.gitattributes` 让它检出为 CRLF；`.ps1` 里有中文时要留 BOM。

## 提交

直接提交到 `main`，不开分支。标题是 `(类型): 英文标题`，正文用中文，分条写改了什么、测试数字，以及没有验证的部分。

## 容易踩的

- `plugins/tracker/web/` 由 CMake 生成。构建树里 exe 旁边还有一份暂存的插件（`build/<预设>/src/host/plugins/`），运行时用的是那一份，改了前端要重新构建才更新。
- 版本号只在 `CMakeLists.txt` 的 `project()` 里改。`plugins/tracker/manifest.json` 写的是占位符 `@TICKINK_VERSION@`，暂存插件时由 CMake 替换；`vcpkg.json` 和前端的 `package.json` 不带版本，不要加回去。
- 发布包的 `licenses/` 是随包发布的依赖的许可原文，构建时取自已装好的依赖，不要手抄。引擎新增依赖时把端口名加进 `CMakeLists.txt` 的 `TICKINK_VCPKG_DEPENDENCIES`；有新的包编进 `web/` 时加进 `tickink_stage_plugin` 的 `BUNDLED`，核对办法见 `plugins/tracker/README.md`。
- 一个知识库同一时间只有一个实例，换了端口也起不了第二个。手工起服务做探针时用非默认端口并带上 `--no-open`；要停一个在跑的实例，先看它在服务哪个库、哪个端口，确认是上一轮留下的探针服务再停，停了之后在原端口起回来。链接报 `LNK1104` 就是有实例占着构建目录下的 exe。
- 改前端时用 `npm run dev`（在 `plugins/tracker/frontend` 下，地址 http://127.0.0.1:5173/tracker/）。它把 `/api` 和 `/raw` 代理到固定的 127.0.0.1:7465，所以这时引擎要监听在 7465 上：不带 `--port`，而且 7465 没被别的实例占用。
- 读请求最多每 2 秒重扫一次。手工改了文件想马上从接口看到，请求带 `refresh=1`；新建和删除总是强制重扫，保存和读请求一样按节流。
- 筛选用例优先用 `ctest -R`。直接执行测试 exe 时名字怎么写，见 `docs/dev_manual.md` 第 2 节。
- 量性能之前先预热，并确认杀毒软件的引擎进程是闲的，否则数字不能作数；量法见 `docs/dev_manual.md` 第 6 节。`tools/make-bench-library.py` 生成的库要和种子保持一致，种子改了类型或集合，脚本的 `TYPE_YAML`、`COLLECTION_YAML` 和文档内容要跟着改。
- 正文按二级标题分栏的切分在前端 `plugins/tracker/frontend/src/lib/markdown/sections.ts`，引擎不解析正文。改规则先改那里的测试：`assemble(splitBody(x)) === x` 要一直成立，否则没动过的文档在保存时也会被改写。
- 种子的类型文件变了不会进已有的库，`tickink init` 只补缺失的文件。种子一改，就在 `plugins/tracker/README.md` 的“已有知识库”几节里写上怎么手动跟上。

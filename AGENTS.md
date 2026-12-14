# TickInk：给代理的工作说明

本地优先的 Markdown 知识库引擎。数据是文件夹里的 `.md` 加 YAML frontmatter，引擎只读写文件，不做版本管理。一个 C++20 可执行文件（库加宿主）加目录式插件，第一个呈现是任务追踪（Svelte 5 前端）。`docs/design.md` 是活的设计文档，改行为之前先读对应章节。

## 目录

| 路径 | 内容 |
|---|---|
| `src/platform/` | 平台适配层，`*_posix.cpp` 和 `*_win.cpp` 成对出现。Win32 只允许出现在这里 |
| `src/lib/` | 引擎：`frontmatter/`（按键块解析与改写）、`library/`（扫描、索引、校验、查询、写入、附件）、`model/`、`render/`（md4c）。不含 HTTP |
| `src/host/` | 命令行、HTTP 服务、插件加载、JSON 序列化 |
| `plugins/tasks/` | 呈现插件：`manifest.json`、`seed/`、`frontend/`（源码）。`web/` 是构建产物，不入库，不要手改 |
| `tests/` | Catch2，一个测试可执行文件，按主题分文件 |
| `docs/` | `design.md`；`m2.md` 到 `m6.md` 是各里程碑的实施记录；`linux.md` 是 Linux 的依赖和实机记录 |
| `tools/` | `msvc-env.cmd`；性能脚本：`make-bench-library.py` 生成一万篇的测试库，`measure-bench.ps1` 测量，入库的结果是 `bench-results.json` |

## 构建与测试

需要 `VCPKG_ROOT` 指向 vcpkg，Node 在 PATH 上（CMake 会跑 `npm ci` 和 `npm run build`）。预设用的是 Ninja 生成器，Windows 上要在 Visual Studio 的开发者环境里跑，`tools\msvc-env.cmd` 负责进入这个环境：

```bat
tools\msvc-env.cmd cmake --preset windows-release
tools\msvc-env.cmd cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

Linux 换成 `linux-release` / `linux-debug`，不需要包一层。前端检查不依赖 CMake：

```sh
cd plugins/tasks/frontend && npm run check && npm test
```

命令行：`tickink init <目录>` 生成知识库骨架（只补缺失的文件），`tickink check <目录>` 只加载和校验、不起服务（有错误时退出码 1），`tickink browser <目录>` 起服务，只监听 127.0.0.1，默认端口 7465。

只跑一部分：

```sh
ctest --preset windows-release -R "<用例名片段>"          # 正则
build/windows-release/tests/tickink_tests.exe "[bench]"   # 带 [.] 的耗时用例不进 CTest
npm test -- src/lib/save/controller.test.ts               # 单个前端测试文件，在 frontend 目录下
```

- 打包：在构建目录里执行 `cpack --config CPackConfig.cmake`，得到 `tickink-<版本>-<平台>.zip`。在别处执行会把临时目录 `_CPack_Packages` 留在当前目录。
- 只改引擎时，配置加 `-DTICKINK_BUILD_WEB=OFF`。
- 提交之前 Windows 的 Debug 和 Release、Linux 的 `linux-release` 都要绿；这台机器上 Linux 在 WSL 里跑，做法和依赖见 `docs/linux.md`。

## 层次边界

- 库不包含 HTTP，也不知道宿主和呈现的存在。宿主调用库，库从不调用宿主。`platform/` 不依赖库。
- 引擎内部的路径一律是 UTF-8 字符串，用 `/` 分隔；只在系统接口的边界用 `platform::utf8ToPath`、`pathToUtf8`、`tryPathToUtf8` 转换。
- 库里不直接打印，也不写日志文件。请求没做成就 `throwError(码, 英文 message, params, details)`，HTTP 状态码由宿主按码决定（`httpStatusFor`）。不致命但该让人知道的事（比如本地副本写不进去）走构造时注入的 `Logger`，`browser` 命令把它接到 stderr。
- `Library` 的公开方法可以从多个线程调用，重扫在状态锁之外做。改 `scan.cpp`、`write.cpp`、`library.cpp` 之前先读 `docs/design.md` 的 8.3 和 8.4。
- 集合名和文档 id 放在查询串里，不放路径段：集合名带 `/`，路径型 id 以 `~` 开头。id 是不透明字符串，不要解析它的结构。

## 写路径与安全

- 文件归用户。改写只动被改的键块和正文，其余字节不动；不认识的键原样保留；新键追加在 frontmatter 末尾。规则在 `docs/design.md` 4.3，`tests/test_rewrite.cpp` 和 `tests/test_write.cpp` 是逐字节比对的。
- 请求守卫（Host、Origin、Content-Type）在 `src/host/src/server.cpp` 的 `guard()` 里，所有请求先过它。
- 附件的提供白名单和上传白名单是同一份表，在 `src/lib/library/attachments.cpp`；`/raw/` 的路径校验在 `Library::attachmentPath`。规则见设计文档 13 节。
- 前端只有一个 `{@html}` 入口（`Preview.svelte`），插入前必须过 DOMPurify。引擎的渲染结果本身不消毒。
- 只加载 exe 旁边的 `plugins/`，不加载知识库目录里的任何东西。
- nlohmann 的 `dump()` 遇到非法 UTF-8 会抛异常。来自文件系统或请求的字节（Linux 上的文件名、URL 路径）先过 `isValidUtf8` 再放进 JSON。

## 编码约定

- C++20，警告视为错误：MSVC 是 `/W4 /WX`，GCC 和 Clang 是 `-Wall -Wextra -Wpedantic -Werror`。MSVC 放过而 GCC 不放过的有：缺 `<cstdint>`、对 `const` 值用 `std::move`、聚合初始化少字段。
- 自己的头文件用 `""` 引入，第三方的用 `<>`。
- 注释用中文，写“为什么”而不是“做了什么”，密度和周围的代码一致。不做无关的格式化。
- 前端用 Svelte 5 的 runes 管状态，不引状态库。路由、i18n、保存控制都是自己写的，在 `src/lib/` 下。
- 文案全部进消息表。`messages/zh-CN.ts` 是键和函数签名的来源，`en.ts` 的类型由它推导。新增错误码或问题码要一次改齐：`codes.ts` 和两张消息表（Vitest 逐个核对有文案）；引擎侧的常量在 `model/error.hpp` 的 `errors::` 和 `model/issue.hpp` 的 `issue_code`，请求错误码还要进 `httpStatusFor`、`tests/test_host.cpp` 的状态码表和设计文档 8.8，问题码进附录 B。
- 数字用 `Intl` 排版，单复数用 `lib/i18n/plural.ts` 的 `counted()`。
- 写文档的接口只有 `PATCH /api/doc`，前端只经 `lib/api/queries.ts` 的 `saveDoc` 发，不要另开写入口。文档弹窗的自动保存用 `SaveController`（`lib/save/`，同一时间最多一个在途请求），看板用 `CardMover`（`lib/board/mover.ts`，每张卡片最多一个在途），两者都是把发送函数注入进来的纯逻辑。拖拽和“移到…”菜单都走 `BoardView.svelte` 的 `move()`，再进 `CardMover.move`。
- 文档开在集合页上的弹窗里，`doc` 是集合页地址上的一个参数（`route.ts` 的 `docOf`、`withDoc`），不进列表状态。开关弹窗、关闭（×、Esc、遮罩、后退）都是一次导航，离开守卫原样适用，不要给关闭另开一条绕过 `router.navigate` 的路。
- Svelte 5 的 props 是 getter。在 `$derived` 和 `$effect` 里直接读 `Collection.svelte` 的 `search`、`collection` 这类来自路由的 prop，等于依赖整个路由对象，每次导航都会重算。先包成只含字符串的派生值（`listSearch`、`listCollection`），再往下用。
- `ref`/`refs` 字段的 `of` 写的是类型名，不是集合名（集合名不稳定）。`of` 写得不对只报警告（`TYPE_FIELD_OF_INVALID`），不让类型失效。
- `.cmd` 文件里只能有 ASCII（cmd 按 OEM 代码页读批处理），`.gitattributes` 让它检出为 CRLF；`.ps1` 里有中文时要留 BOM。

## 提交

直接提交到 `main`，不开分支。标题是 `(类型): 英文标题`，正文用中文，分条写改了什么、测试数字，以及没有验证的部分。仓库目前没有 remote，`.github/workflows/ci.yml` 从未执行过。

## 容易踩的

- `plugins/tasks/web/` 由 CMake 生成。构建树里 exe 旁边还有一份暂存的插件（`build/<预设>/src/host/plugins/`），运行时用的是那一份。
- 版本号只在 `CMakeLists.txt` 的 `project()` 里改。`plugins/tasks/manifest.json` 写的是占位符 `@TICKINK_VERSION@`，暂存插件时由 CMake 替换；`vcpkg.json` 和前端的 `package.json` 不带版本，不要加回去。
- 发布包的 `licenses/` 是随包发布的依赖的许可原文，构建时取自已装好的依赖（vcpkg 的 `share/<端口>/copyright`、前端的 `node_modules/`），不要手抄。引擎新增依赖时把端口名加进 `CMakeLists.txt` 的 `TICKINK_VCPKG_DEPENDENCIES`；有新的包编进 `web/` 时加进 `tickink_stage_plugin` 的 `BUNDLED`，核对办法见 `plugins/tasks/README.md`。
- 把工作区同步到 WSL 去构建时按内容比较（`rsync -rc`），不要保留修改时间：边改边构建时，源文件可能比旧的目标文件还旧，ninja 会跳过它。本机现成的脚本在 `build/wsl/`（不入库）：`wsl-env.sh` 的 `sync_source` 就是这个同步，`03-build-all.sh` 同步后构建，把所有编译错误一次列全；已经构建过、只想再跑一遍测试用 `07-ctest.sh`。
- 在 Git Bash 里调用 `tools\msvc-env.cmd` 要写成 `cmd //c "tools\\msvc-env.cmd …"`。Git Bash 会转换以 `/` 开头的参数，`taskkill /F` 要写成 `//F`。调 `wsl` 时 `/mnt/d/…` 开头的脚本路径同样会被转换，前面加 `MSYS_NO_PATHCONV=1`。不要用 `wsl bash -c '…$VAR…'`：命令先经过 WSL 的登录 shell，变量在那里就被展开成空。
- 链接报 `LNK1104: cannot open file 'src\host\tickink.exe'` 是有实例在运行，占着构建目录下的 exe。先看它在服务哪个库、哪个端口（`Get-CimInstance Win32_Process -Filter "name='tickink.exe'"` 的 `CommandLine`），确认是上一轮留下的探针服务再停，停了之后记得在原端口起回来。
- 手工起服务做探针时用非默认端口并带上 `--no-open`：`build/windows-release/src/host/tickink.exe browser <库> --no-open --port <n>`。
- 一个知识库同一时间只有一个实例：对同一个库再起一次 `browser`，换了端口也不行，只会打印 `This library is already being served` 并以 0 退出。要并排起两个服务就用两个库目录。
- 读请求最多每 2 秒重扫一次。手工改了文件想马上从接口看到，请求带 `refresh=1`；写请求总是强制重扫。
- 改前端时用 `npm run dev`（在 `plugins/tasks/frontend` 下，地址 http://127.0.0.1:5173/tasks/）。它把 `/api` 和 `/raw` 代理到固定的 127.0.0.1:7465，所以这时引擎要监听在 7465 上：不带 `--port`，而且 7465 没被别的实例占用。
- 筛选用例优先用 `ctest -R`。直接执行测试 exe 时，不带 `*` 的名字必须是全名；逗号会切断名字（写成 `\,`），`*` 跨不过空格，所以挑一段不含空格的片段，比如 `"*taken*"`。
- 性能数字都是 Windows Release 上的，见 `docs/design.md` 14.6。`tools/measure-bench.ps1` 默认把结果写到 `build/`。
- 量性能之前先预热，并确认杀毒软件的引擎进程是闲的（任务管理器里的 Antimalware Service Executable，`MsMpEng.exe`）。它忙的时候冷启动会到一分钟以上，各项都偏高，那种数字不能入库；M6 测量时十轮里只有一两轮能作数。
- `tools/make-bench-library.py` 生成的库和种子保持一致。种子改了类型或集合，这个脚本的 `TYPE_YAML`、`COLLECTION_YAML` 和文档内容要跟着改，否则性能数字对应的不是真实的样子。
- 正文按二级标题分栏的切分在前端 `plugins/tasks/frontend/src/lib/markdown/sections.ts`，引擎不解析正文。改规则先改那里的测试：`assemble(splitBody(x)) === x` 要一直成立，否则没动过的文档在保存时也会被改写。
- 种子的类型文件变了不会进已有的库，`tickink init` 只补缺失的文件。种子一改，就在 `plugins/tasks/README.md` 的“已有知识库”几节里写上怎么手动跟上。

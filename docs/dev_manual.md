# TickInk 开发手册

给改代码的人和代理：环境、构建、测试、调试、发布，以及踩过的坑。设计在 `design.md`，决定和它们的理由在 `docs/adr/`，代理必须遵守的规则在根目录的 `AGENTS.md`。

## 1. 环境

| | Windows | Linux |
|---|---|---|
| 编译器 | VS 2022 的 C++ 工具集（MSVC） | GCC 或 Clang，C++20。基线是 GCC 12 或 Clang 14，实机上跑过 GCC 15 |
| 构建 | CMake 3.24 以上、Ninja（VS 自带） | CMake 3.24 以上、Ninja |
| 依赖 | vcpkg，环境变量 `VCPKG_ROOT` 指向它 | 同左，另外要有 `zip`、`unzip`、`pkg-config` |
| 前端 | Node 22 与 npm 在 PATH 上 | 同左 |

引擎的依赖在 `vcpkg.json` 里，版本由基线锁定：cpp-httplib、nlohmann-json、md4c、yaml-cpp、catch2。预设里的 toolchain 会自动装，不用逐个装。本机的 vcpkg 克隆不能比基线旧，旧的工具读不出新基线的版本库。

Linux 上装齐：

```sh
sudo apt-get install -y ninja-build zip unzip pkg-config
git clone https://github.com/microsoft/vcpkg.git && ./vcpkg/bootstrap-vcpkg.sh
export VCPKG_ROOT="$PWD/vcpkg"
```

第一次构建要联网：vcpkg 从源码装依赖（WSL 上约 3 分钟），`npm ci` 要访问 registry。

## 2. 构建与测试

Windows 上 Ninja 要在 Visual Studio 的开发者环境里跑，`tools\msvc-env.cmd` 负责进入这个环境：

```bat
tools\msvc-env.cmd cmake --preset windows-release
tools\msvc-env.cmd cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

Debug 把 `windows-release` 换成 `windows-debug`。Linux 不用包一层：

```sh
cmake --preset linux-release
cmake --build --preset linux-release
ctest --preset linux-release --output-on-failure
```

前端的检查不依赖 CMake：

```sh
cd plugins/tracker/frontend && npm run check && npm test
```

**只跑一部分：**

```sh
ctest --preset windows-release -R "<用例名片段>"          # 正则，优先用这个
build/windows-release/tests/tickink_tests.exe "[bench]"   # 带 [.] 的耗时用例不进 CTest
npm test -- src/lib/save/controller.test.ts               # 单个前端测试文件，在 frontend 目录下
```

直接执行测试 exe 时，不带 `*` 的名字必须是全名；逗号会切断名字（写成 `\,`），`*` 跨不过空格，所以挑一段不含空格的片段，比如 `"*taken*"`。

**常用的配置选项：**

- `-DTICKINK_BUILD_WEB=OFF`：只改引擎时跳过前端构建。运行时宿主会跳过那个呈现并给一条警告。
- `-DBUILD_TESTING=OFF`：临时关掉测试。默认开着。

**提交之前**，Windows 的 Debug 和 Release、Linux 的 `linux-release` 都要绿。这台机器上 Linux 在 WSL 里跑，见第 4 节。CI（`.github/workflows/ci.yml`）在两个平台上各跑一遍构建、CTest、前端检查和打包，推送 tag 时接着发布，见第 9 节。

**打包**：在构建目录里执行 `cpack --config CPackConfig.cmake`，得到 `tickink-<版本>-<平台>.zip`。在别处执行会把临时目录 `_CPack_Packages` 留在当前目录。Linux 上解压要用 `unzip` 这类会还原可执行位的工具，Python 的 `zipfile` 不还原。

## 3. 运行与调试

| 命令 | 作用 |
|---|---|
| `tickink init <目录> [--seed <名字>]` | 生成知识库骨架：把每个已安装插件的种子拷进去，`--seed` 选每个插件的那一套，不带它拷 `default`。只补缺失的文件，可以重复执行 |
| `tickink browser <目录>` | 起服务并打开浏览器，地址是 `http://127.0.0.1:7465`。选项：`--port <n>` 指定端口（被占用就直接报错，不换端口），`--no-open` 不打开浏览器 |

命令行只有这两条（外加 `<呈现> browser`）。配置和文档的问题在界面的设置页“问题汇总”里看，追溯关系的表格在界面里导出；没有 `check` 和 `export` 命令，敲了是未知命令、退出码 2。

几条运行时的规矩：

- **一个知识库同一时间只有一个实例。** 对同一个库再起一次 `browser`，换了端口也不行，只会打印 `This library is already being served` 并以 0 退出。要并排起两个服务，就用两个库目录。
- 进程被强杀会留下 `.tickink/instance.json`。下一次启动会核对那个进程还在不在，不在就接管。
- 读请求最多每 2 秒重扫一次。手工改了文件想马上从接口看到，请求带 `refresh=1`；新建和删除总是强制重扫，保存和读请求一样按节流。
- 运行时用的插件是构建树里 exe 旁边暂存的那一份（`build/<预设>/src/host/plugins/`），不是 `plugins/tracker/web/`。改了前端要重新构建才会更新。

手工起服务做探针，用非默认端口并带上 `--no-open`，别占着 7465：

```sh
build/windows-release/src/host/tickink.exe browser <库> --no-open --port <n>
```

要停一个在跑的实例之前，先看它在服务哪个库、哪个端口：

```powershell
Get-CimInstance Win32_Process -Filter "name='tickink.exe'" | Select-Object CommandLine
```

确认是上一轮留下的探针服务再停；停了之后记得在原端口起回来。链接时报 `LNK1104: cannot open file 'src\host\tickink.exe'`，也是有实例在运行，占着构建目录下的 exe。

**改前端**用 `npm run dev`（在 `plugins/tracker/frontend` 下，地址是 http://127.0.0.1:5173/tracker/）。它把 `/api` 和 `/raw` 代理到固定的 127.0.0.1:7465，所以这时引擎要监听在 7465 上：不带 `--port`，而且 7465 没被别的实例占用。换端口要改 `vite.config.ts`。开发服务器只听 127.0.0.1（`server.host`）：Windows 上 `localhost` 先解析成 `::1`，不写这一项时上面这个地址打不开。

引擎的请求守卫要求写请求的 `Origin` 和 `Host` 同源（`design.md` 第 13 节）。代理把 `Host` 换成了引擎的地址，所以 `/api` 的代理配置同时把 `Origin` 也换成 `http://127.0.0.1:7465`（`headers`），不这么写的话 POST、PATCH 全被拒（`REQUEST_REJECTED`），保存、新建、拖拽、取投影都做不了，而读请求照常，很容易只当成界面没刷新。

## 4. 在 WSL 里构建 Linux

做法是把工作区同步到 Linux 原生目录，在那里构建。本机现成的脚本在 `build/wsl/`，不入库：

| 脚本 | 做什么 |
|---|---|
| `wsl-env.sh` | 公共环境。`sync_source` 负责同步，`run` 负责跑一条命令并留日志 |
| `03-build-all.sh` | 同步后构建，`ninja -k 0` 把所有编译错误一次列全 |
| `07-ctest.sh` | 在已经构建好的副本上再跑一遍测试，不同步、不构建 |
| `04-frontend.sh` | 在 Linux 上跑前端的 check 和 test |
| `06-probes.sh` | 用 curl 把审查时实测过的场景在 Linux 二进制上重打一遍 |

从 Git Bash 调它们时加 `MSYS_NO_PATHCONV=1`，否则 `/mnt/d/…` 开头的路径会被改写：

```sh
MSYS_NO_PATHCONV=1 wsl bash /mnt/d/Workspace/TickInk/build/wsl/03-build-all.sh
```

三条经验：

- **同步按内容比较**（`rsync -rc`），不保留修改时间。边改边构建时，源文件可能比旧的目标文件还旧，ninja 会跳过它。
- **不要用 `wsl bash -c '…$VAR…'`。** 命令先经过 WSL 的登录 shell，变量在那里就被展开成空。
- **WSL 把 Windows 的 PATH 接在后面**，40 多个 `/mnt` 下的目录。查一个不存在的命令要 0.3 秒，vcpkg 的编译器探测要做很多次这种查找，每次 configure 白等 45 秒左右。`wsl-env.sh` 把它们从 PATH 里去掉了。

环境上还有两处要留意：没有 sudo 时，`ninja`、`zip`、`unzip` 可以 `apt-get download` 之后用 `dpkg -x` 解到用户目录，`pkg-config` 带一个共享库，用 sudo 装更省事；nvm 装的 Node 只在交互 shell 的 PATH 上，脚本要自己加进去。

## 5. Git Bash 的写法

Git Bash 会改写以 `/` 开头的参数。在它里面：

- 调 `tools\msvc-env.cmd` 要写成 `cmd //c "tools\\msvc-env.cmd …"`。
- `taskkill /F` 要写成 `taskkill //F`。
- 调 `wsl` 时，`/mnt/d/…` 开头的脚本路径前面加 `MSYS_NO_PATHCONV=1`。

另外两条：

- 不要用 `sed -i` 改知识库里的文件。这台机器上 Git Bash 的 `sed -i` 会把 CRLF 改成 LF。
- `.cmd` 文件里只能有 ASCII（cmd 按 OEM 代码页读批处理），`.gitattributes` 让它检出为 CRLF。`.ps1` 里有中文时要留 BOM，Windows PowerShell 5.1 没有 BOM 会读错中文注释。

## 6. 性能测量

工具在 `tools/`：`make-bench-library.py` 生成一个 N 篇的库（只用标准库），`measure-bench.ps1` 量冷启动、重扫、列表、保存、看板、追溯、投影和编号集查询并写成 JSON。

```powershell
python tools/make-bench-library.py --path <目录> --docs 10000 --folders 20
python -c "import pathlib,sys; [p.read_bytes() for p in pathlib.Path(sys.argv[1]).rglob('*.md')]" <目录>   # 预热，读一遍就行
powershell -ExecutionPolicy Bypass -File tools/measure-bench.ps1 `
    -Exe build/windows-release/src/host/tickink.exe -Library <目录> -Port 7589
```

结果默认写到 `build/bench-results.json`，不入库。要更新入库的那一份，显式写 `-OutFile tools/bench-results.json`，并把新数字抄进 `docs/adr/` 第 13 节的实测记录。

一轮数字能不能作数，取决于四件事：

1. **用 Release 构建，并且核对它开了优化。** Debug 只用来跑测试。看构建树里 `build.ninja` 的 `FLAGS =` 行有没有 `/O2`：构建树缓存里的 `CMAKE_CXX_FLAGS*` 要是空的，CMake 每次重新配置都照用，不补回默认值，Release 就等于没开优化，引擎算的各项慢两到三倍，构建时却没有任何提示。2026-12-12 到 12-20 本地的 `build/windows-release` 就是这样。发现之后删掉那棵树里的 `CMakeCache.txt` 和 `CMakeFiles/`，用预设重新配置。`measure-bench.ps1` 遇到 `build.ninja` 里没有 `/O2` 的构建树会直接报错。
2. **先预热。** Windows 上第一次读刚写出来的文件会被杀毒软件逐个扫描，1 万篇的冷扫要近 2 分钟。
3. **确认杀毒软件的引擎进程是闲的**（任务管理器里的 Antimalware Service Executable，`MsMpEng.exe`）。它忙的时候冷启动会到 40 到 116 秒，各项都偏高，那一轮不能作数；十轮里往往只有一两轮能作数。它是受保护的进程，`Get-Process MsMpEng` 读不到它的 CPU 时间（读到的是空值，拿去运算就成了 0，看着像闲着）；要看任务管理器，或者性能计数器 `\Process(MsMpEng)\% Processor Time`。
4. **越过 2 秒的修改时间窗口。** 刚批量写过文件的 2 秒内，重扫要逐个读内容比对哈希。测重扫前等 2.5 秒。

脚本的每一项都经过 PowerShell 的 `Invoke-RestMethod`，同一个库前后两轮能差二三十毫秒。冷启动的跳动更大：同一台机器、同一个 exe 和库，一半的次数在 1.0 秒上下，另一半 1.5 秒上下，慢的那次引擎自己的 CPU 时间不变，是在等，没有查清在等什么（M10 的库上量的，数在 `docs/adr/` 第 13 节）。整条关系（追溯各项之一）的响应有 100 到 300 KB，投影有几 MB，其中 PowerShell 解析 JSON 的时间比引擎算的还多；要看引擎自己的耗时，用 `curl` 取十几次的最小值。要分辨细微的差别（比如多一个聚合维度），用 `curl` 直接计时：同一个 exe 服务两个库，交替请求，取十几次里的最小值。

两个约束：

- **生成的库必须和种子一致。** 种子改了类型或集合，`make-bench-library.py` 里的 `TYPE_YAML`、`COLLECTION_YAML` 和文档内容要跟着改，否则量出来的数字对应的不是真实的样子。入库的 `tools/bench-results.json` 是 2027-01-02 在开了优化的 Release 上量的那一轮（文件缓存的条目把配置的解析结果放到指针之后，读接口收成一条查询之前；M39 之后的复跑记在 `docs/design.md` 14.6，没有换掉这一份；杀毒空闲时量了三轮，取各项都落在低位的一轮，其余两轮的范围记在 `docs/design.md` 14.6；上一轮是 2027-01-01，工作集比它少 8.4 MB，其余各项在噪声以内），库是 `--criteria 200` 生成的 1 万篇基准库（11,231 篇，含 200 条准则和正文链接），量的时候引擎已经只剩结构（删掉了旧语义求值，`trace_cycles_ms` 一项没有了，换成了 `trace_links_ms`、`trace_missing_ms`、`backlinks_ms`、`projection_ms`、`query_ids_ms`）。更早的几轮（2026-12-13 到 12-20，M10 的库）只留在 `docs/adr/` 第 13 节的表里，和现在这一轮的库不一样，不能直接比。
- **数字只在 Windows Release 上作数。** Linux 上要用同一套脚本重量，不能套用；`measure-bench.ps1` 依赖 PowerShell 和 `Get-NetTCPConnection`，在 Linux 上不能直接跑。

语义链路（投影、保存循环、TS 求值）另有两个脚本，都不经 PowerShell，JSON 重、看毫秒的接口要用它们量：

```bat
python tools\make-bench-library.py --path <目录> --docs 10000 --folders 20 --criteria 200
python -c "import pathlib,sys; [p.read_bytes() for p in pathlib.Path(sys.argv[1]).rglob('*.md')]" <目录>   :: 预热，读一遍就行
node tools\measure-semantic-bench.mjs --exe build/windows-release/src/host/tickink.exe --library <目录> --rounds 12
build\windows-release\src\host\tickink.exe browser <目录> --port 7654 --no-open
set TICKINK_BENCH_URL=http://127.0.0.1:7654 && cd plugins\tracker\frontend && npx vitest run src\lib\semantics\gate-bench.test.ts
```

- `measure-semantic-bench.mjs` 是裸链路的地板（第一道门）：自己起实例，量投影取回加解析加工比、两类保存循环（只改正文、改状态）、`@links` 接口和几项参照，结果写 `build/semantic-bench.json`，门槛不过退出码是 1。库里已经有实例在跑时它起不来，先停掉。
- `gate-bench.test.ts` 是完整语义循环（第二道门）：平时跳过，`TICKINK_BENCH_URL` 指向一个跑在基准库上的实例才跑，在 Vitest 里用同一份 `lib/semantics/` 量全量求值、两类保存循环、编号集查询加徽章，以及保存后重取投影的耗时和回的是整份还是增量（照真的会话带 `since`）；`TICKINK_BENCH_ROUNDS` 定轮数，`TICKINK_BENCH_DOC` 定改哪一篇。实例要手工起（带 `--no-open`、非默认端口），量完停掉。
- 基准库的类型文件是新格式（`semantics: trace/v1`，判断字段是 `type: string` 加 `judgment: true`），比种子多一个 `criterion` 类型和 `criteria` 集合（`--criteria`，默认 200 条）：判断句按锚点扫任务是语义里最贵的一条路，没有它第二道门量不到。种子迁到新格式之后两边一致。
- 两道门都要在性能模式、杀毒空闲时量；数字和门槛见 `docs/design.md` 14.6。
- 引擎自己的热路径（列表、聚合、排序、整条关系、投影的生成）另有一个进程内的基准，不经 HTTP：`tests/test_bench.cpp` 带 `[bench]` 标签不进 CTest，设了 `TICKINK_BENCH_LIBRARY` 才跑，每项取 15 次的最小值。几毫秒的改动只能用它看：经 HTTP 量时同一项的最小值和离群值差十倍，杀毒实时扫描每个连接。

```bat
set TICKINK_BENCH_LIBRARY=<基准库>&& build\windows-release\tests\tickink_tests.exe "[bench]"
```

## 7. 测试怎么写

- **引擎**是 `tests/` 下的 Catch2，一个测试可执行文件，按主题分文件，用临时目录建库（`tests/support/temp_dir.*`）。`test_rewrite.cpp` 和 `test_write.cpp` 是逐字节比对的，改写规则以它们为准。耗时用例带 `[.]` 标签（比如 `[bench]`），不进 CTest。
- **种子的内容不在 Catch2 里断言。** 引擎不解释种子里的声明，断言字段、取值、小节和篇数只是把种子的数据抄进测试，种子一改测试就得跟着改。`test_plugin.cpp` 只测真实的插件才测得出的三件事：清单能加载，两套种子在真实的引擎里能干净地加载（没有问题、没有集合配置错误、每个类型和每篇示例都能读），`init` 拷出来的库和那套种子逐字节相同。透传和追溯的机制用合成的类型测（`test_types.cpp`、`test_trace.cpp`）；种子写了什么归前端。
- **前端**用 Vitest，只测纯逻辑（`src/**/*.test.ts`），`environment: 'node'`，没有 jsdom。界面行为靠浏览器冒烟或手测。`lib/views/seed.test.ts` 读种子的原文：两套种子的声明过一遍语义层（一条警告都不许有），视图配置过一遍 `parseViews`，示例准则的判断句逐条对着类型解析，示例文档的第一行是那句标记、占位的取值在取值表里；文件按路径找，种子加了类型、集合或文档不用改它。视图配置、语义问题和跨集合的文档问题统一在设置页的问题汇总里看，没有命令行入口。
- **语义的黄金差分**：`lib/semantics/__fixtures__/<场景>/` 下每个场景是一个小库，`golden.json` 是引擎里还有旧语义求值时算好冻结的结果（进展、覆盖、环、判断、导出表格），引擎删掉旧求值之后再也算不出来，差分测试一直对着它比；`projection.json` 是结构（类型声明、字段值、边），改了夹具的文档之后重采：
  ```sh
  node tools/capture-semantics-golden.mjs --exe build/windows-release/src/host/tickink.exe [--only a,b]
  ```
  采集脚本自己起实例，一次只开一个库；库里已经有实例在跑时先停掉。
- **浏览器冒烟**用 Edge headless 加 playwright-core，脚本不入库。HTML5 拖放能用 `dragAndDrop` 合成，但卡片高度不同，元素位置会在两次读取之间变化，按坐标自己发鼠标事件更稳。实在不行就用“移到…”菜单，它和拖拽是同一条写路径。
- **应用内浏览器面板有时不出帧**（`requestAnimationFrame` 不触发），合成的真实点击会超时。这时退化成在页面里直接做：按钮用 `click()`，输入框改值后派发 `input`，下拉框派发 `change`。这样测不到真实的指针、键盘导航和输入法，报告里要写明。

## 8. Linux 上的已知限制

- `xdg-open` 在没有桌面环境的机器上会失败。带 `--no-open` 时不该调用它，但打开浏览器这一步从来没有在真实桌面上验证过：WSL 里一直带着 `--no-open`。
- `/proc` 的解析在容器里可能拿不到 `exe` 链接（权限），退化成“对不上号”：表现为重复执行命令时接管了陈旧记录，而不是复用活着的实例。WSL2 里不受影响。
- 文件系统大小写敏感：`T-0001.md` 和 `t-0001.md` 是两个文件，Windows 上是一个。编号前缀是大写，正常使用不会撞；导入外部文件时要注意。
- 文件名不是合法 UTF-8 的文件和目录在扫描时跳过，不会出现在界面里。别的工具从 Windows 带过来的文件可能带着这种名字。

实机记录：2026-12-12 在 WSL2 的 Ubuntu 26.04 上从零构建并跑通了全部测试（GCC 15、CMake 4.2），第一次构建暴露的四处编译错误都是 MSVC 放过而 GCC 不放过的，见 `AGENTS.md` 的编码约定。之后的每一轮都在同一个环境里复测过。

## 9. 发布

发布包由 CI 打：两个平台的 zip 挂在 GitHub Release 上，旁边各有一份 `.sha256`。Windows 另有一条 Scoop 的安装路径，清单是仓库里的 `bucket/tickink.json`，本仓库当桶用。

**发一个版本：**

1. 改根目录 `CMakeLists.txt` 里 `project()` 的版本号，提交。清单先不动。
2. 打 tag 并推送，tag 是 `v` 加版本号，比如 `v0.1.0`。CI 照常构建和测试，两个平台都通过之后多跑一个 `release` 任务：tag 和 `project()` 的版本对不上就失败；给每个 zip 配一份 `.sha256`；建 Release 并上传四个文件。Release 不要标成 pre-release，否则 `releases/latest` 不指向它，清单里的 `checkver` 取不到版本。
3. Release 出来之后更新清单，在仓库根目录运行：

    ```powershell
    powershell -ExecutionPolicy Bypass -File "$env:USERPROFILE\scoop\apps\scoop\current\bin\checkver.ps1" tickink -Update -Dir bucket
    ```

    它按清单里的 `checkver` 和 `autoupdate` 改版本、地址和哈希，哈希取自 Release 里的 `.sha256`。然后提交推送。清单里的版本已经等于新版本时它不会动文件（第一次发布就是这样），这时加 `-ForceUpdate`。它会用 CRLF 重写整个文件，`.gitattributes` 让 `bucket/*.json` 入库时一律是 LF，提交里的 diff 只有真正改动的行。
4. 用户那边 `scoop update tickink` 就能升上来。

清单推送之前，`scoop install tickink` 会报 `Hash check failed`：读到的还是占位的全零。推送之后，已经添加过这个桶的机器要先更新桶才读得到新清单，`scoop install` 不会自己同步桶。只同步这一个桶，在 `%USERPROFILE%\scoop\buckets\tickink` 里 `git pull`；`scoop update` 会同步所有的桶，顺带升级 Scoop 和已装的应用。

哈希只能在 Release 发出来之后填：zip 里带着文件的修改时间，每次构建的哈希都不一样。清单里没填哈希时是 64 个 0，这时安装报 `Hash check failed`。是故意的：哈希留空的话 Scoop 只警告一句就跳过校验照装。

**Scoop 的布局和 TickInk 的交界处。** 2026-12-15 在 Scoop v0.6.0 上实测过，本机装的就是这个版本：

- Scoop 把应用装在 `apps\tickink\<版本>\`，`current` 是指向它的连接点，`tickink` 命令是 `shims\` 里的转发程序。宿主用 `GetModuleFileName` 找到的是 `...\current\tickink.exe`，`plugins/` 就在它旁边，引擎不用为此改任何东西。
- 引擎不往 exe 旁边写东西，本机状态都在知识库的 `.tickink\` 里，清单不需要 `persist`。起服务、`init` 前后，应用目录里的文件没有增减和改动。
- `tickink.exe` 在运行时 `scoop update tickink` 会被跳过，提示先关掉：Scoop 按进程路径判断应用在不在运行。升级也不删旧版本的目录，要 `scoop cleanup tickink`。
- 实例记录里写的是解析过连接点的真实路径（`apps\tickink\<版本>\tickink.exe`），和别处解压的另一份 TickInk 分得开。
- 清单只声明 64 位，因为三元组是 `x64-windows-static`。
- 压缩包的名字和里面那层顶层目录的名字进了清单的 `url` 和 `extract_dir`，改它们要连清单一起改。

**改了清单之后**可以先在本地装一遍再卸掉（`scoop uninstall tickink`）：把清单复制一份，`url` 指向本地能下载到的 zip（比如起一个只监听 127.0.0.1 的 HTTP 服务），`hash` 填它的 sha256，然后 `scoop install <这份清单的路径>`。想在隔离的根目录里做（`SCOOP` 指向一个临时目录），有三处要留意：

- Scoop 每次建 shim 都会把那个根目录的 `shims` 加进用户的 PATH（注册表里的用户级 PATH），实测完要去掉；卸载和 `cleanup` 不碰 PATH。
- 隔离的根目录里没有 Scoop 自己和 7-Zip。要建一个空的 `buckets\`，`apps\7zip` 用连接点指向已装的那份，再把 shim 的源文件（`apps\scoop\current\supporting\shims\kiennq\shim.exe`）拷一份进去。缺最后一项时安装会报告成功，却没有 `tickink.exe` 这个 shim。
- `scoop update <应用>` 在配置里的 `last_update` 超过三小时时会先升级 Scoop 自己和所有的桶。隔离时把 `XDG_CONFIG_HOME` 也指到临时目录，里面放一份 `scoop\config.json`，`last_update` 写当前时间。

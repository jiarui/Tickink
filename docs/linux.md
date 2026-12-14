# TickInk 在 Linux 上构建与运行

M5（2026-12-12）把构建和测试接进了 CTest，并加了 Linux CI。**2026-12-12 在 WSL2 的 Ubuntu 26.04 上从零构建并跑通了全部测试**，环境和结果记在本文末尾。在那之前这一版没有在真实 Linux 上跑过：开发机是 Windows。CI 工作流要等仓库有了 remote 才会在 Actions 页执行，目前还没有执行过；下面写的是在本机验证过的做法。

## 依赖

- CMake 3.24 以上、Ninja、GCC 或 Clang（C++20）、Git。
- Node.js 22 与 npm——前端 `plugins/tasks/frontend` 要用 Vite 构建。
- `zip`、`unzip`、`pkg-config`——vcpkg 的引导脚本要求 PATH 上有 `zip`，一部分端口脚本（比如 catch2 的）要用 `pkg-config`。Ubuntu 上和 Ninja 一起装：`sudo apt-get install -y ninja-build zip unzip pkg-config`。
- vcpkg：`vcpkg.json` 的 `builtin-baseline` 锁定依赖版本。设 `VCPKG_ROOT` 指向 vcpkg 目录。

```sh
git clone https://github.com/microsoft/vcpkg.git
./vcpkg/bootstrap-vcpkg.sh
export VCPKG_ROOT="$PWD/vcpkg"
```

依赖由预设里的 toolchain 自动装：cpp-httplib、nlohmann-json、md4c、yaml-cpp、catch2。不需要手动逐个装。

## 构建与测试

```sh
cmake --preset linux-debug      # 或 linux-release
cmake --build --preset linux-debug
ctest --preset linux-debug --output-on-failure
```

前端测试不需要 CMake：

```sh
cd plugins/tasks/frontend
npm ci
npm run check
npm test
```

只想构建引擎、不构建前端时加 `-DTICKINK_BUILD_WEB=OFF`：运行时宿主会跳过那个呈现并给一条警告。CI 里用的是默认（构建前端），因为 `actions/setup-node` 保证 npm 在 PATH 里。

临时关掉测试：`-DBUILD_TESTING=OFF`；默认开着。

打包：构建之后在构建目录里执行 `cpack --config CPackConfig.cmake`，在 `build/linux-release/` 下得到 `tickink-<版本>-linux.zip`，解压出来是 `tickink` 加 `plugins/`。解压要用 `unzip` 之类会还原可执行位的工具；Python 的 `zipfile` 不还原。

启动：`build/linux-release/src/host/tickink browser <知识库路径> --no-open`。`--no-open` 在没有桌面环境的机器上不要省，否则会去调 `xdg-open`。

## M5 做的移植工作

- 平台层在 M1 就拆开了：`src/platform/src/*_posix.cpp` 处理实例记录（`flock` + `O_EXCL`）、监听套接字（`SO_REUSEADDR`）、进程身份（`/proc/<pid>/exe` 与 `/proc/<pid>/stat` 第 22 个字段）、打开浏览器（`fork` + `xdg-open`）、信号处理（自管道技巧）。`src/platform/CMakeLists.txt` 按 `WIN32` 选文件。
- `file.cpp` 的 `renameNoReplace` 在 Linux 上用 `renameat2(RENAME_NOREPLACE)`；内核或 libc 没有这个宏时退回 `link()` + `unlink()`。
- 根 `CMakeLists.txt` 用 `include(CTest)`，`tests/CMakeLists.txt` 用 `catch_discover_tests`；`ctest --preset linux-*` 能发现并跑 Catch2 用例。
- `.github/workflows/ci.yml`：Linux 和 Windows 各一个任务，都是 Node 22 加 vcpkg，跑 CMake 构建、CTest、前端 check/test，最后打包。

## 审计清单（在 Windows 上能确认的部分）

M5 对着源码逐条查过：

- [x] `file.cpp` 里所有 `#include <Windows.h>` 都在 `#ifdef _WIN32` 内。
- [x] 路径一律 UTF-8，只在系统接口边界转换：`std::string → std::filesystem::path` 都走 `platform::utf8ToPath`，其余用 `pathToUtf8`/`tryPathToUtf8` 取回。
- [x] `displayPath` 在 POSIX 上直接返回 `native()`（约定 UTF-8）；Windows 上剥掉 `\\?\` 前缀再转。
- [x] 插件、种子和临时目录都用 `std::filesystem` 拼接，源码里没有为路径硬写 `\\`；测试里的相对路径用 `/`。
- [x] CLI 输出和日志没有 ANSI 颜色，CI 里是干净文本。
- [x] 测试用 `std::filesystem::temp_directory_path()` 建临时目录。
- [x] `TICKINK_BUILD_WEB` 用 CMake 的 `find_program` 找 `npm`，Linux 上不依赖 `npm.cmd`。

## 已知限制

- `xdg-open` 在没有桌面环境的 CI 里会失败。 `--no-open` 下不该被调用，但这一点只能在真机上确认。WSL 里跑的时候一直带着 `--no-open`，所以打开浏览器这一步仍然没有验证过。
- `/proc` 的解析在容器里可能拿不到 `exe` 链接（权限），退化成"对不上号"：表现为重复执行命令时接管了陈旧记录，而不是复用活着的实例。WSL2 里不受影响：重复启动同一个库会复用已有的实例（见下面的记录）。
- 文件系统大小写敏感：Linux 上 `T-0001.md` 和 `t-0001.md` 是两个文件，Windows 上是一个。编号前缀是大写，正常使用不会撞；导入外部文件时要注意。
- 文件名不是合法 UTF-8 的文件和目录在扫描时跳过，和 Windows 上转不成 UTF-8 的名字一样：别的工具从 Windows 带过来的文件可能带着这种名字，它们不会出现在界面里。
- 本机量到的性能数字（见 `design.md` 14.6）都是 Windows Release 上的；Linux 上要用同一套 `tools/` 脚本重量，不能套用。`measure-bench.ps1` 依赖 PowerShell 和 `Get-NetTCPConnection`，在 Linux 上不能直接跑。

## 实机运行记录（2026-12-12，WSL2）

环境：WSL2，Ubuntu 26.04.1 LTS，内核 6.18.58.1-microsoft-standard-WSL2，16 核；GCC 15.2.0；CMake 4.2.3；Ninja 1.13.2；Node 26.15.0（nvm 装的）；vcpkg 工具 2026-11-30，检出 `51bb724`（2026-12-11），依赖按基线 `9eec002d` 解析。

**用提交 `7460ec0` 的代码第一次构建，编不过。** `-Werror` 下 GCC 报了四处 MSVC 不报的问题，都在同一轮修了：

- `src/platform/src/instance_file_posix.cpp`：`closeHandle(int&)` 接不了 `intptr_t` 的成员 `handle_`。这个文件此前一次都没有编译过。
- `src/lib/src/frontmatter/parse.cpp`：对 `const` 的 `std::optional` 用 `std::move`，`-Wredundant-move`。
- `src/lib/src/model/utf8.cpp`：用了 `std::uint32_t` 却没有包含 `<cstdint>`，MSVC 会从别的头文件间接带进来。
- `tests/test_query.cpp`：`Query{"tasks"}` 这样的聚合初始化少了字段，`-Wmissing-field-initializers`。

修完之后，`linux-release` 从空的构建目录开始：

| 步骤 | 结果 |
|---|---|
| `cmake --preset linux-release` | 通过；vcpkg 从源码装 5 个依赖约 3 分钟 |
| `cmake --build --preset linux-release` | 通过，`-Werror` 下没有告警 |
| `ctest --preset linux-release --output-on-failure` | 124/124 通过 |
| `npm run check`、`npm test` | 0 错误 0 警告；11 个文件 96 个用例通过 |
| `cpack --config CPackConfig.cmake`（在构建目录里） | 生成 `tickink-0.1.0-linux.zip`；解压后可执行位还在，`--version`、`init`、起服务都正常 |
| `tickink browser <库> --no-open` | 起得来，`/api/ping` 返回 200 |
| 重复启动同一个库 | 打印 `already being served` 并以 0 退出，不起第二个服务：`/proc` 解析有效 |
| Ctrl+C | 进程以 0 退出，`.tickink/instance.json` 被删除；被强杀留下的记录由下一次启动接管 |

另外用 curl 把代码审查时实测过的场景在 Linux 二进制上重打了一遍，37 项全部通过：数字区间、百分号编码的链接、数字字符引用、alt 里的原始 HTML、`/raw/` 的路径编码和符号链接、非 UTF-8 文件名被跳过、PATCH 保留键上方的注释、备份失败的日志。Windows 的 release 二进制上同一套脚本 36 项也全部通过。

环境上有三处要留意，都不是代码的问题：

- 没有 sudo 时，`ninja`、`zip`、`unzip` 可以 `apt-get download` 之后用 `dpkg -x` 解到用户目录；`pkg-config` 带一个共享库，用 `sudo apt-get install` 装更省事。
- nvm 装的 Node 只在交互 shell 的 PATH 上，脚本要先把它加进去。
- CI 用的是 Node 22，这里是 26。

还没有在 Linux 上做的：性能实测（见上面的已知限制），以及 GitHub Actions 上的第一次运行。

## M6 之后的复测（2026-12-13，WSL2）

同一个环境，把工作区按内容同步过去之后增量构建：`cmake --build --preset linux-release` 通过，`-Werror` 下没有告警；`ctest --preset linux-release` 127/127 通过（M6 新增了聚合、`of` 和任务列表渲染的用例）。没有重新打包，也没有重打那套 curl 场景。

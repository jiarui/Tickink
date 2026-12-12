# TickInk 在 Linux 上构建与运行

M5（2026-12-12）把构建和测试接进了 CTest，并加了 Linux CI。**这一版没有在真实 Linux 上跑过**：开发机是 Windows，沙箱里没有 `wsl.exe`、Docker、GCC 或 Clang。第一次在 Linux 上构建请按下面的清单记录结果；CI 工作流第一次 push 到带 remote 的仓库后会在 Actions 页给出同样的结果。在那之前，本文说的是"应该怎么做"，不是"已经验证过"。

## 依赖

- CMake 3.24 以上、Ninja、GCC 或 Clang（C++20）、Git。
- Node.js 22 与 npm——前端 `plugins/tasks/frontend` 要用 Vite 构建。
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

启动：`build/linux-release/src/host/tickink browser <知识库路径> --no-open`。`--no-open` 在没有桌面环境的机器上不要省，否则会去调 `xdg-open`。

## M5 做的移植工作

- 平台层在 M1 就拆开了：`src/platform/src/*_posix.cpp` 处理实例记录（`flock` + `O_EXCL`）、监听套接字（`SO_REUSEADDR`）、进程身份（`/proc/<pid>/exe` 与 `/proc/<pid>/stat` 第 22 个字段）、打开浏览器（`fork` + `xdg-open`）、信号处理（自管道技巧）。`src/platform/CMakeLists.txt` 按 `WIN32` 选文件。
- `file.cpp` 的 `renameNoReplace` 在 Linux 上用 `renameat2(RENAME_NOREPLACE)`；内核或 libc 没有这个宏时退回 `link()` + `unlink()`。
- 根 `CMakeLists.txt` 用 `include(CTest)`，`tests/CMakeLists.txt` 用 `catch_discover_tests`；`ctest --preset linux-*` 能发现并跑 Catch2 用例。
- `.github/workflows/ci.yml`：ubuntu-latest + Node 22 + vcpkg，跑 CMake 构建、CTest 和前端 check/test。

## 审计清单（在 Windows 上能确认的部分）

M5 对着源码逐条查过：

- [x] `file.cpp` 里所有 `#include <Windows.h>` 都在 `#ifdef _WIN32` 内。
- [x] 路径一律 UTF-8，只在系统接口边界转换：`std::string → std::filesystem::path` 都走 `platform::utf8ToPath`，其余用 `pathToUtf8`/`tryPathToUtf8` 取回。
- [x] `displayPath` 在 POSIX 上直接返回 `native()`（约定 UTF-8）；Windows 上剥掉 `\\?\` 前缀再转。
- [x] 插件、种子和临时目录都用 `std::filesystem` 拼接，源码里没有为路径硬写 `\\`；测试里的相对路径用 `/`。
- [x] CLI 输出和日志没有 ANSI 颜色，CI 里是干净文本。
- [x] 测试用 `std::filesystem::temp_directory_path()` 建临时目录。
- [x] `TICKINK_BUILD_WEB` 用 CMake 的 `find_program` 找 `npm`，Linux 上不依赖 `npm.cmd`。

## 已知限制（未实机验证）

- `xdg-open` 在没有桌面环境的 CI 里会失败。 `--no-open` 下不该被调用，但这一点只能在真机上确认。
- `/proc` 的解析在容器里可能拿不到 `exe` 链接（权限），退化成"对不上号"：表现为重复执行命令时接管了陈旧记录，而不是复用活着的实例。
- 文件系统大小写敏感：Linux 上 `T-0001.md` 和 `t-0001.md` 是两个文件，Windows 上是一个。编号前缀是大写，正常使用不会撞；导入外部文件时要注意。
- CMake 的 `-Werror`（非 MSVC 下是 `-Wall -Wextra -Wpedantic -Werror`）可能在 GCC/Clang 下报出 MSVC 不报的告警。审计挡得住可预见的，剩下的等 CI 第一次跑。
- 本机量到的性能数字（见 `design.md` 14.6）都是 Windows Release 上的；Linux 上要用同一套 `tools/` 脚本重量，不能套用。

## 第一次跑的记录清单

请在真实 Linux 上照这个填，再回填本文件和 `docs/m5.md`：

- 发行版、内核、编译器版本、CMake 版本、vcpkg baseline。
- `cmake --preset linux-release` 的结果（尤其 `-Werror` 告警）。
- `ctest --preset linux-release` 的通过数。
- `tickink browser <库> --no-open` 是否能起、`/api/ping` 是否 200。
- 重复启动同库是否复用实例（`/proc` 解析是否生效）。
- `tools/make-bench-library.py` 生成的库在 Linux 上的冷启动、重扫、列表、PATCH 数字。

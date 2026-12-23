# TickInk

本地优先的 Markdown 知识库引擎。数据是文件夹里的 `.md` 加 YAML frontmatter，任何编辑器、备份、同步或版本管理工具都能直接用。TickInk 自己只是一个解压即用的可执行文件：启动后在浏览器里使用，只监听本机。第一个呈现叫追踪（`tracker`），有表格、看板、树形、追溯、矩阵五种视图和文档弹窗；任务、需求、里程碑、项目只是它带的种子，用引用字段连起来，类型、编号和视图都由 YAML 定义。

## 特点

- **文件归用户。** 保存时只改被改的键和正文，其余字节不动；不认识的键原样保留。引擎不做版本管理，也不假设数据在 git 上。
- **解压即用。** 一个 `tickink` 加旁边的 `plugins/` 目录，不依赖运行时，不需要 Node。
- **类型驱动。** 有哪些字段、怎么显示，写在 `types/*.yaml` 里；一个集合用哪些视图，写在它自己的 `collection.yaml` 里。界面按类型自动生成，中英双语。
- **编号和视图都由 YAML 定义。** 一个集合的编号长什么样，写在它自己的 `collection.yaml` 里：任务和里程碑是 `T-0001`，需求按文件夹分层，是 `REQ-SYS-SW-SECURITY-001`。层级靠文件夹搭，在树形视图里新建文件夹、新建文档就行；也可以在首页直接新建一个集合。任务可以有子任务：子任务有自己的编号，放在上级的同名文件夹里，树里和任务的弹窗里都能新建。需求、任务和里程碑可以挂到项目上：打开一个项目，就能看到它的需求、任务和里程碑各自的状态；从需求新建任务、从任务新建子任务时，归属的引用自动带过去，保存之前改得掉。
- **可以扩展。** 一种新的界面是 exe 旁边的一个插件目录，引擎不用改。

## 快速开始

Windows 上用 Scoop 装：

```sh
scoop bucket add tickink https://github.com/jiarui/Tickink
scoop install tickink
```

也可以从 [Releases](https://github.com/jiarui/Tickink/releases) 下载压缩包解压，或者按下面「从源码构建」自己打一个。然后：

```sh
tickink init my-library        # 生成知识库骨架，只补缺失的文件
tickink browser my-library     # 起服务并打开浏览器，默认地址 http://127.0.0.1:7465
```

## 命令行

| 命令 | 作用 |
|---|---|
| `tickink init <目录> [--seed <名字>]` | 生成知识库骨架：把每个已安装插件的种子拷进去，`--seed` 选每个插件的那一套。可以重复执行，已有文件不覆盖 |
| `tickink browser <目录>` | 起服务并打开浏览器。`--port <n>` 指定端口，`--no-open` 不打开浏览器 |
| `tickink <呈现> browser <目录>` | 同上，定位到指定的呈现 |
| `tickink check <目录>` | 只加载和校验，不起服务。全部通过退出码 0，有错误 1，只有警告 0 |
| `tickink export <目录> --relation <类型>.<字段> [--format markdown\|csv] [--out <文件>]` | 把一条追溯关系写成一张表（指向、没被指向、没设置、断链四种行），默认 Markdown、写到标准输出 |
| `tickink --version`、`--help` | 版本与帮助 |

同一个知识库同一时间只能有一个实例。手工改了文件之后，界面要等到下一次跳转或手动刷新才看到。

追踪插件带两套种子：默认的任务追踪，和按 DO-178C 的寿命周期数据配的 `do178c`（`tickink init <目录> --seed do178c`）。
类型、追溯关系和怎么裁剪的清单在 [plugins/tracker/README.md](plugins/tracker/README.md) 的最后一节。

用 Scoop 装的，升级前先停掉在跑的服务（Ctrl+C）：`tickink.exe` 在运行时 `scoop update tickink` 会被跳过。升级后 `scoop cleanup tickink` 清掉旧版本。

## 知识库长什么样

```
my-library/
├─ types/
│  ├─ task.yaml             任务类型：字段、取值、显示名
│  ├─ milestone.yaml        里程碑类型
│  ├─ requirement.yaml      需求类型
│  └─ project.yaml          项目类型：需求、任务和里程碑各用一个引用字段指向它
├─ tasks/                   任务集合
│  ├─ collection.yaml       编号前缀，树、列表和看板三种视图
│  └─ T-0001.md             一篇文档，文件名就是编号
├─ milestones/              里程碑集合
│  ├─ collection.yaml
│  └─ M-0001.md
├─ requirements/            需求集合：树、列表、看板、追溯和矩阵（行是需求，列是落实它的任务）
│  ├─ collection.yaml       编号方式写在配置里：REQ 加各级文件夹加三位序号
│  ├─ REQ-001.md
│  ├─ SYS/
│  │  └─ SW/
│  │     └─ SECURITY/
│  │        └─ REQ-SYS-SW-SECURITY-001.md
│  └─ REQ-001/              REQ-001 的子需求放在和它同名的文件夹里
│     └─ REQ-001-002.md
├─ projects/                项目集合：列表、看板、树、追溯（以项目为根，一路展开到任务）和矩阵（列是挂在项目上的任务）
│  ├─ collection.yaml
│  └─ P-0001.md
├─ files/                   附件
└─ .tickink/                引擎的本机状态：实例记录，覆盖和删除前的副本。不要同步或提交
```

一篇文档：

```markdown
---
type: task
title: 实现登录页
state: doing
priority: high
due: 2026-12-20
assignee: [jiaren, zhangsan]
tags: [frontend, auth]
milestone: M-0001
requirement: REQ-001
project: P-0001
created: 2026-12-09T05:00:00Z
---

## 描述

自由的 Markdown 正文。

## 验收标准

- [ ] 能用手机号登录

## 工作记录

- 2026-12-18：表单和校验做完，等接口联调。
```

文件格式、类型系统和视图配置的完整规则在 [docs/design.md](docs/design.md)。

## 从源码构建

需要 CMake 3.24 以上、Ninja、vcpkg（环境变量 `VCPKG_ROOT` 指向它）、Node 22 与 npm。CMake 会自动跑前端的 `npm ci` 和 `npm run build`。

Windows 上要在 Visual Studio 的开发者环境里跑，`tools\msvc-env.cmd` 负责进入这个环境：

```bat
tools\msvc-env.cmd cmake --preset windows-release
tools\msvc-env.cmd cmake --build --preset windows-release
ctest --preset windows-release --output-on-failure
```

Linux 把预设换成 `linux-release`，外面不用包一层：

```sh
cmake --preset linux-release && cmake --build --preset linux-release
ctest --preset linux-release --output-on-failure
```

前端的检查和测试不依赖 CMake，在 `plugins/tracker/frontend` 下跑 `npm run check && npm test`。打包：在构建目录里执行 `cpack --config CPackConfig.cmake`。

依赖、WSL 的做法、调试和性能测量见 [docs/dev_manual.md](docs/dev_manual.md)。

## 文档

| 文档 | 内容 |
|---|---|
| [docs/design.md](docs/design.md) | 设计文档：文件格式、类型系统、引擎、接口、安全、前端 |
| [docs/adr/](docs/adr/part-1.md) | 技术决策记录，分四个文件：为什么这么做，代价是什么，哪些决定被推翻过 |
| [docs/dev_manual.md](docs/dev_manual.md) | 开发手册：环境、构建、测试、调试、性能测量、发布 |
| [AGENTS.md](AGENTS.md) | 给代理的工作说明：必须遵守的规则 |
| [plugins/tracker/README.md](plugins/tracker/README.md) | 追踪插件（`tracker`）：构建、开发，以及已有的库怎么跟上种子的变化 |

## 许可证

Apache-2.0，全文在 [LICENSE](LICENSE)。随包发布的依赖，许可原文在发布包的 `licenses/` 里。

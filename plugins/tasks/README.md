# 任务追踪呈现

TickInk 的第一个呈现插件：首页、表格视图、看板视图、文档页和附件上传。

## 目录

```
plugins/tasks/
├─ manifest.json          宿主唯一会读的文件
├─ frontend/              前端源码（Svelte 5 + Vite + TypeScript）
├─ web/                   构建产物，宿主挂在 /tasks/ 下（不进版本库）
├─ seed/                  tickink init 拷进知识库的文件
└─ README.md
```

`web/` 由 `npm run build` 生成。`tickink init` 只拷 `seed/`，`tickink browser` 只把 `web/` 当静态资源提供。

`manifest.json` 里的 `@TICKINK_VERSION@` 是占位符：暂存插件时 CMake 把它换成 `project()` 的版本。
版本只在根目录的 `CMakeLists.txt` 里改，不要手写进清单。

编进 `web/` 的第三方包，许可文本随发布包分发，在包的 `licenses/` 里：现在是 Svelte 的运行时、它带进来的
clsx 和 DOMPurify。包名在 `src/host/CMakeLists.txt` 的 `tickink_stage_plugin(tasks BUNDLED …)` 里列着。
前端换了依赖之后要核对这份名单：编进产物的有哪些包只有构建知道。临时开 sourcemap 构建到别处，
看 `.map` 的 `sources` 里有 `node_modules/` 下的哪些包，例如 `npx vite build --outDir <临时目录> --sourcemap`。

## 构建

从仓库根目录构建时，CMake 会自动跑 `npm ci` 和 `npm run build`（`TICKINK_BUILD_WEB=ON`，默认），
并把 `manifest.json`、`seed/`、`web/` 拷到 exe 旁边。只改引擎时可以 `-DTICKINK_BUILD_WEB=OFF`，
这时插件没有 `web/`，宿主会跳过它并给一条警告。

手动构建：

```sh
cd plugins/tasks/frontend
npm ci
npm run build      # 产物写进 ../web
npm run check      # svelte-check，0 错误 0 警告
npm test           # Vitest，纯逻辑测试
```

## 开发

```sh
# 终端 1：引擎跑着，不打开浏览器
tickink browser <知识库> --no-open

# 终端 2：Vite 开发服务器，/api 和 /raw 代理到 127.0.0.1:7465
cd plugins/tasks/frontend
npm run dev        # 打开 http://127.0.0.1:5173/tasks/
```

## 范围

表格（`list`）和看板（`board`）两种视图，文档页对每个集合都有。`manifest.json` 的 `views`
声明这个呈现能渲染的视图类型，种子在 `seed/tasks/collection.yaml` 里给出两张视图的默认配置。

## 已有知识库补上看板

`tickink init` 不覆盖已有文件，`collection.yaml` 也没有写接口，所以 M4 之前建的库不会自动有看板。
在 `tasks/collection.yaml` 的 `views:` 下面加一段：

```yaml
  - view: kanban
    id: board
    name: { zh-CN: 看板, en: Board }
    groupBy: state
    order: [todo, doing, done]
    show: [priority, due, assignee]
    sort: { by: priority, dir: desc }
```

`groupBy` 必须是枚举字段；`order` 可以只写一部分，没写到的取值按取值表顺序接在后面；
`show` 是卡片上除编号、标题、标签之外要显示的字段。写错时集合页顶部会说明哪个视图配置有问题，
表格照常可用。

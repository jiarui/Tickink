# 任务追踪呈现

TickInk 的第一个呈现插件：首页、表格视图、文档页和附件上传。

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

M3 只有表格视图（`manifest.json` 的 `views` 只声明 `table`，种子也只写 `list` 这一张表）。
看板在 M4 加，届时要把 `kanban` 同时加进 manifest 和种子；`init` 不覆盖已有文件，旧库要自己补一段视图配置。

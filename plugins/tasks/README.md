# 任务追踪呈现

TickInk 的第一个呈现插件：首页、表格视图、看板视图、文档弹窗和附件上传。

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

表格（`list`）和看板（`board`）两种视图，文档弹窗对每个集合都有：点卡片或表格里的标题，文档开在集合页上，
地址是 `/tasks/c?col=…&doc=<编号>`，后退就关。`manifest.json` 的 `views` 声明这个呈现能渲染的视图类型，
种子在 `seed/` 里给出两个集合（`tasks`、`milestones`）、两个类型（`task`、`milestone`）和两张视图的默认配置。

## 已有知识库补上看板

`tickink init` 不覆盖已有文件，`collection.yaml` 也没有写接口，所以 M4 之前建的库不会自动有看板。
在 `tasks/collection.yaml` 的 `views:` 下面加一段：

```yaml
  - view: kanban
    id: board
    name: { zh-CN: 看板, en: Board }
    groupBy: state
    order: [todo, doing, done]
    colors: { todo: neutral, doing: warn, done: ok }
    show: [priority, due, assignee, milestone]
    sort: { by: priority, dir: desc }
```

`groupBy` 必须是枚举字段；`order` 可以只写一部分，没写到的取值按取值表顺序接在后面；
`colors` 给列头的计数配色，色调只能是 `neutral`、`accent`、`ok`、`warn`、`danger`，不写就是中性；
`show` 是卡片上除编号、标题、标签之外要显示的字段。写错时集合页顶部会说明哪个视图配置有问题，
表格照常可用。

`sort` 是默认排序：地址栏里没有 `sort` 时用它。列头的菜单可以临时换成别的字段，选择写在地址栏里。

看板把文档分进若干**条目**：`groupBy` 的每个取值一个，最右再加一个兜底的“其他”，收没有设置这个字段的文档，
以及取值不在取值表里的文档。空着的栏照常占一整栏，“其他”空着时不画。每个条目的显示方式和名字可以在看板视图里写，
不写的用默认（取值一直画，“其他”有卡片才画）：

```yaml
    lanes:
      done: { display: hidden }    # show：一直画；auto：有卡片才画；hidden：不画
    other: { label: { zh-CN: 其他, en: Other } }
```

`lanes` 的键要是 `groupBy` 的取值，`other` 是兜底条目。筛选条上枚举字段的最后一片也叫“其他”，和看板上是同一批文档。

## 已有知识库补上里程碑和依赖

M6 之前建的库没有这两样。要补的有三处，都在文件里改：

1. `types/milestone.yaml`，照 `seed/types/milestone.yaml` 抄一份（标题、目标日期、两个托管时间）。
2. 一个放里程碑的集合，比如 `milestones/collection.yaml`，照 `seed/milestones/collection.yaml` 抄。
   `idPrefix` 要是全库没用过的，种子里是 `M`。
3. `types/task.yaml` 的 `fields:` 下面加两个字段，`of` 写明指向哪个类型：

```yaml
  milestone:
    type: ref
    of: milestone
    label: { zh-CN: 里程碑, en: Milestone }
  depends:
    type: refs
    of: task
    label: { zh-CN: 依赖, en: Depends on }
```

想让列表和卡片上显示里程碑，再把 `milestone` 加进 `collection.yaml` 里列表视图的 `columns` 和看板的 `show`。
`of` 指向不存在的类型时 `tickink check` 会给一条警告，任务类型照常可用。

## 已有知识库：多个负责人，正文不带模板

M6 之后种子有两处变化：`assignee` 改成了字符串列表（`strings`），一个任务可以有多个人；
`task` 类型不再带正文模板，新任务的正文是空的。两样都要在 `types/task.yaml` 里手动改。

```yaml
  assignee:
    type: strings
    label: { zh-CN: 负责人, en: Assignee }
```

老任务里 `assignee: zhangsan` 这样的单个值不用动：`strings` 字段写成单个值时算一项，
`tickink check` 不会报错。下一次在界面上改这个字段，它才被写成 `[zhangsan]`。

正文模板（`bodyTemplate`）删掉就是新行为；留着的话，新建的任务正文还是模板那几行。

## 已有知识库：小节分栏，去掉更新时间

分栏编辑器和引用字段下拉框底部的“新建…”不用改任何文件，打开就有。种子另外有两处变化，要在类型文件里手动改：

1. `types/task.yaml` 的 `label:` 下面加一行，声明任务有哪些小节：

   ```yaml
   sections: [描述, 验收标准]
   ```

   声明了的小节在编辑器里各有一栏，写了内容才把 `## 标题` 写进正文。老任务里的 `## 描述`、`## 验收标准`
   照常分栏，不用迁移；模板时期建的任务（正文只有这两个空标题）打开时直接进编辑。

2. `types/task.yaml` 和 `types/milestone.yaml` 里删掉 `updated` 那一行。想让列表默认新的在前，把
   `tasks/collection.yaml` 里列表视图的 `sort` 改成 `{ by: id, dir: desc }`。

删掉 `updated` 之后，已有文档里的 `updated:` 成了类型没声明的键，每篇各有一条警告（`DOC_KEY_UNDECLARED`），
不影响编辑。想清掉就把这一行从 frontmatter 里删了。下面两条都只动 frontmatter 里以 `updated: ` 开头的行，
不改换行和 BOM，没有这一行的文件不碰，也不进 `.tickink/`。在知识库根目录下运行。

Git Bash（用 Node，16 以上自带；不要用 `sed -i`：Git Bash 里的 `sed` 会把 CRLF 改成 LF）：

```sh
node -e "
const fs = require('fs'), path = require('path');
const walk = (dir) => {
  for (const name of fs.readdirSync(dir)) {
    const file = path.join(dir, name);
    if (name === '.tickink') continue;
    if (fs.statSync(file).isDirectory()) { walk(file); continue; }
    if (!file.endsWith('.md')) continue;
    const text = fs.readFileSync(file, 'latin1');
    const next = text.replace(/^(\xEF\xBB\xBF)?---\r?\n[\s\S]*?\r?\n---(?=\r?\n|$)/, (front) => front.replace(/^updated: [^\r\n]*\r?\n/m, ''));
    if (next !== text) fs.writeFileSync(file, next, 'latin1');
  }
};
walk('.');
"
```

PowerShell：

```powershell
Get-ChildItem -Recurse -Filter *.md | Where-Object { $_.FullName -notmatch '\\\.tickink\\' } | ForEach-Object {
  $text = [Text.Encoding]::UTF8.GetString([IO.File]::ReadAllBytes($_.FullName))
  $start = if ($text.Length -gt 0 -and $text[0] -eq [char]0xFEFF) { 1 } else { 0 }
  if (-not $text.Substring($start).StartsWith('---')) { return }
  $end = $text.IndexOf("`n---", $start + 3)
  if ($end -lt 0) { return }
  $front = $text.Substring(0, $end + 1)
  $next = [regex]::Replace($front, '(?m)^updated: [^\r\n]*\r?\n', '') + $text.Substring($end + 1)
    if ($next -ne $text) { [IO.File]::WriteAllBytes($_.FullName, [Text.Encoding]::UTF8.GetBytes($next)) }
}
```

## 已有知识库：新建的提示写在类型文件里

新建时问什么、缺的值先填什么、建好之后焦点落在哪，原来是界面里的几条规则，现在是类型文件里字段上的三个属性
（`placeholder`、`focus`、`ask`）。界面不再推断，所以已有的类型文件要手动补上。不补的话新建不会坏，只是退了一步：
点“新建”先弹表单问标题；任务里里程碑下拉框底部的“新建…”不见了（它的表单里没有要问的字段）。

`types/task.yaml` 的 `title` 下面加两行：

```yaml
  title:
    type: string
    required: true
    label: { zh-CN: 标题, en: Title }
    placeholder: { zh-CN: 无标题, en: Untitled }
    focus: true
```

`types/milestone.yaml` 的 `title` 下面加三行，`due` 下面加一行：

```yaml
  title:
    type: string
    required: true
    label: { zh-CN: 标题, en: Title }
    placeholder: { zh-CN: 无标题, en: Untitled }
    focus: true
    ask: true
  due:
    type: date
    label: { zh-CN: 目标日期, en: Target date }
    ask: true
```

三个属性各管一件事，都只给新建用，规则在 `docs/design.md` 的 5.2 和 7.3：

- `placeholder`：点“新建”时这个字段还缺值，就先填它，建好之后在文档里改。只能写在必填的 `string` 字段上。
- `focus`：直接新建之后焦点落在这一栏并全选，打字就替换掉占位值。一个类型里只能有一个字段写它。
- `ask`：新建的表单里问这个字段。集合页上先弹表单的场合和引用下拉框底部的“新建…”是同一个表单、同一份字段：
  写了 `ask` 的，加上还缺值、又没有默认值和占位值的必填字段。

写错了只是警告（`TYPE_FIELD_PLACEHOLDER_INVALID`、`TYPE_FIELD_FOCUS_INVALID`、`TYPE_FIELD_ASK_INVALID`），
写错的那一个当作没写，类型照常可用。

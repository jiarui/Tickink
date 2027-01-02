# 追踪呈现

TickInk 的第一个呈现插件，名字是 `tracker`：首页、表格、看板、树形、追溯、矩阵五种视图，文档弹窗和附件上传。
它不绑定某一种业务：类型由 `types/*.yaml` 定义，编号和视图由各集合的 `collection.yaml` 定义，呈现只管按配置
画出来。种子带的是一套任务追踪的起手式：任务、里程碑、项目，任务和里程碑各自用引用字段挂到项目上。
同一个呈现另带一套 DO-178C 的种子，给按它做机载软件的项目起手，见最后一节“DO-178C 种子”。

## 目录

```
plugins/tracker/
├─ manifest.json          宿主唯一会读的文件，里面列出下面每一套种子的名字
├─ frontend/              前端源码（Svelte 5 + Vite + TypeScript）
├─ web/                   构建产物，宿主挂在 /tracker/ 下（不进版本库）
├─ seed/                  默认那一套种子：tickink init 不带 --seed 时拷进知识库的文件
├─ seed-do178c/           DO-178C 那一套种子：tickink init --seed do178c
└─ README.md
```

`web/` 由 `npm run build` 生成。`tickink init` 只拷种子，一次一套，按清单里的名字选；`tickink browser` 只把 `web/` 当静态资源提供。

`manifest.json` 里的 `@TICKINK_VERSION@` 是占位符：暂存插件时 CMake 把它换成 `project()` 的版本。
版本只在根目录的 `CMakeLists.txt` 里改，不要手写进清单。

编进 `web/` 的第三方包，许可文本随发布包分发，在包的 `licenses/` 里：现在是 Svelte 的运行时、它带进来的
clsx 和 DOMPurify。包名在 `src/host/CMakeLists.txt` 的 `tickink_stage_plugin(tracker BUNDLED …)` 里列着。
前端换了依赖之后要核对这份名单：编进产物的有哪些包只有构建知道。临时开 sourcemap 构建到别处，
看 `.map` 的 `sources` 里有 `node_modules/` 下的哪些包，例如 `npx vite build --outDir <临时目录> --sourcemap`。

## 构建

从仓库根目录构建时，CMake 会自动跑 `npm ci` 和 `npm run build`（`TICKINK_BUILD_WEB=ON`，默认），
并把 `manifest.json`、清单里列的每一套种子、`web/` 拷到 exe 旁边。只改引擎时可以 `-DTICKINK_BUILD_WEB=OFF`，
这时插件没有 `web/`，宿主会跳过它并给一条警告。

手动构建：

```sh
cd plugins/tracker/frontend
npm ci
npm run build      # 产物写进 ../web
npm run check      # svelte-check，0 错误 0 警告
npm test           # Vitest，纯逻辑测试，外加种子视图配置的检查
```

改了任何一套种子（`seed/`、`seed-do178c/`）下的 `collection.yaml` 或类型文件之后跑一遍 `npm test`：它把每一套种子的
视图配置过一遍集合页用的解析器，默认视图写坏了会红。视图配置、语义问题和跨集合的文档问题都在设置页的“问题汇总”里看，没有命令行入口。

## 开发

```sh
# 终端 1：引擎跑着，不打开浏览器
tickink browser <知识库> --no-open

# 终端 2：Vite 开发服务器，/api 和 /raw 代理到 127.0.0.1:7465
cd plugins/tracker/frontend
npm run dev        # 打开 http://127.0.0.1:5173/tracker/
```

## 范围

表格（`list`）、看板（`board`）、树（`tree`）、追溯（`trace`）和矩阵（`matrix`）五种视图，文档弹窗对每个集合都有：点卡片、行或表格里的标题，
文档开在列表页上（集合页，或者首页的「全部文档」表格视图），地址是 `/tracker/c?col=…&doc=<编号>` 或 `/tracker/home?view=table&…&doc=<编号>`，后退就关。首页有两个视图：「集合」是每个集合一张卡片，「全部文档」是全库的表格，和集合页是同一页，只是不带集合；它能搜全库、按集合收窄、按字段加条件、按结论筛选，列和筛选行随范围收窄长出来。文档弹窗的正文下面有“追溯”：这一篇的
上游、下游和相关，每一篇都能再展开。`manifest.json` 的 `views` 声明这个呈现能渲染的视图类型，
种子在 `seed/` 里给出三个集合（`tasks`、`milestones`、`projects`）、三个类型（`task`、`milestone`、`project`）
和各集合视图的默认配置。需求不在默认种子里：需求也是一个类型加一个集合，任务用引用字段指向它，
要的话照“需求管理”一节自己加（do178c 那一套的 `sysreq`、`hlr`、`llr` 就是这么做的）。项目管理也没有另做呈现：
项目是一个类型加一个集合，任务和里程碑用引用字段指向它。

编号方式也写在集合的 `collection.yaml` 里：`idPrefix`、`idFormat`、`idWidth` 三个键。种子的三个集合都是前缀加四位序号，
`T-0001`；按文件夹分层的集合写 `{prefix}-{folder}-{number}`，编号像 `REQ-SYS-SW-SECURITY-001`（见“需求管理”一节）。
规则见 `docs/design.md` 的 4.4。

点“新建”先开一篇草稿，保存才建文件；必填字段缺了不让保存，关掉没保存的草稿要先确认。首页有“新建集合”：
填名字、类型、编号前缀、编号格式和序号位数，视图按类型生成一套默认的，之后在 `collection.yaml` 里改。
每张集合卡片上也有一个“新建”，到那个集合里开一篇草稿。只做新建，改名、删除和改配置仍在文件里做。

类型里显式声明了生命周期字段、并且有文档的集合，卡片上还带着它的分布（比如各种状态各几篇），点一枚进那个集合的表格并
带上筛选；没有表格视图的集合只显示数字。规则见 `docs/design.md` 的 7.4。

## 树形视图

树按文件夹分层。一篇文档的子项放在和它同名的文件夹里：`REQ-001.md` 旁边是 `REQ-001/`。树把这样的文件夹
折叠进那一篇的行，展开它就是它的子项；别的文件夹照常是分组节点。以文档编号命名、旁边却没有那一篇的文件夹
带“缺上级”的标记，首页的提示和设置页“问题汇总”里也有一条警告（`DOC_PARENT_MISSING`）。

在任何一个集合的 `collection.yaml` 的 `views:` 下面加一段：

```yaml
  - view: tree
    id: tree
    name: { zh-CN: 树, en: Tree }
    show: [state, priority]   # 行上除编号、标题之外显示的字段
    sort: { by: id, dir: asc }
```

任务也可以有子任务，种子的任务集合就带着树视图：给 `T-0001` 新建子项，保存时建 `tasks/T-0001/`，子任务拿自己的
编号（`T-0001/T-0002.md`），和别的任务排在同一个序号里。打开任务，正文下面的“追溯”里列出它的子任务和状态，
“新建子项”开一篇草稿；列表和看板上，子任务多一行“T-0001 的子项”，点了打开上级。想让子任务的编号接在上级
后面（`T-0001-0001`），照“需求按文件夹分层编号”那一节给集合加 `idFormat`，代价是那个集合里新建文档的文件夹
只能用大写字母和数字。

- 没有筛选时逐层取：展开一个节点查一次它那个文件夹，一页 50 篇，多出来的给“在表格中查看”。
- 带着筛选时把命中的文档取完放回树里，上级画成变淡的行，最多放 2,000 篇。
- 行尾的“新建子项”开一篇草稿，保存时才建文件：放进同名文件夹，文件夹不在就先建一层（`POST /api/collection/folders`）。
  草稿带着上级的项目和里程碑，和追溯面板里子项的“新建子项”一样（见“项目管理”）。
- 集合根和文件夹行上有“新建文件夹”：问名字，然后开一篇放进这个新文件夹的草稿，保存时才建文件夹。
  文件夹行上的“新建”在这个文件夹里开一篇草稿。层级就这样在树里搭，不用去资源管理器里建目录。
  编号带文件夹的集合（`idFormat` 里有 `{folder}`），文件夹名只能用大写字母和数字，因为它要进编号。
- 挪动文档：把一篇的行拖到另一篇的行上，它就进了那一篇的同名子文件夹（没有就建一层），自己的子项跟着走；
  拖到分组文件夹的行上进那个文件夹；拖动时列表顶上多出一块“拖到这里移回顶层”，放上去就回到集合根。
  触屏和键盘用行尾的“⋯ · 移到”菜单，效果一样。编号、内容和指着它的引用都不变；正文里相对当前目录的
  链接会跟着深一层或浅一层，引擎不改写正文。跨集合挪动和改文件名仍要在资源管理器里做（`POST /api/doc/move`）。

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

`groupBy` 可以是枚举字段，也可以是单个引用字段（按引用分组见下面“任务看板按里程碑分组”一节）；`order` 可以只写一部分，没写到的取值按取值表顺序接在后面；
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

1. `types/milestone.yaml`，照 `seed/types/milestone.yaml` 抄一份（标题、目标日期和创建时间）。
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
`of` 指向不存在的类型时设置页“问题汇总”会给一条警告，任务类型照常可用。

## 需求管理

需求不在默认种子里。它就是一个类型加一个集合，任务用引用字段指向它，要的话四处都在文件里改。
这一轮之前照旧种子建出来的库已经带着需求，`tickink init` 不覆盖已有文件，留着照用；
不想要了就删 `requirements/` 目录和 `types/requirement.yaml`，再把任务类型上的 `requirement`
字段和列表列删掉，正文里的引用链接看情况清理。

1. `types/requirement.yaml`：

```yaml
semantics: trace/v1
label: { zh-CN: 需求, en: Requirement }
sections: [背景与目标, 验收标准, 评审记录]
fields:
  title:
    type: string
    required: true
    label: { zh-CN: 标题, en: Title }
    placeholder: { zh-CN: 无标题, en: Untitled }
    focus: true
  state:
    type: enum
    values: [draft, reviewing, accepted, released, rejected]
    default: draft
    done: [released]      # 已上线才算做完
    dropped: [rejected]   # “不做”的算作废：不参与任何判断
    labels:
      draft: { zh-CN: 草稿, en: Draft }
      reviewing: { zh-CN: 评审中, en: In review }
      accepted: { zh-CN: 已确认, en: Accepted }
      released: { zh-CN: 已上线, en: Released }
      rejected: { zh-CN: 不做, en: Rejected }
    label: { zh-CN: 状态, en: State }
  priority:
    type: enum
    values: [low, medium, high, urgent]
    default: medium
    ask: true             # 任务里就地新建需求时，表单里要问它
    labels:
      low: { zh-CN: 低, en: Low }
      medium: { zh-CN: 中, en: Medium }
      high: { zh-CN: 高, en: High }
      urgent: { zh-CN: 紧急, en: Urgent }
    label: { zh-CN: 优先级, en: Priority }
  source:
    type: strings
    label: { zh-CN: 来源, en: Source }
  requester:
    type: strings
    label: { zh-CN: 提出人, en: Requested by }
  project:
    type: ref
    of: project
    label: { zh-CN: 项目, en: Project }
  milestone:
    type: ref
    of: milestone
    label: { zh-CN: 目标版本, en: Target }
  created: { type: datetime, managed: created, label: { zh-CN: 创建时间, en: Created } }
```

2. `requirements/collection.yaml`，`idPrefix` 要是全库没用过的：

```yaml
type: requirement
idPrefix: REQ
idFormat: "{prefix}-{folder}-{number}"
idWidth: 3
defaultView: tree
views:
  - view: tree
    id: tree
    name: { zh-CN: 树, en: Tree }
    show: [state, priority]
    sort: { by: id, dir: asc }
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, state, priority, project, milestone, tags]
    sort: { by: id, dir: desc }
```

   在集合根新建得到 `REQ-001`，在 `SYS/SW/SECURITY` 里新建得到 `REQ-SYS-SW-SECURITY-001`，
   给 `REQ-002` 新建子项得到 `REQ-002-001`。看板、追溯和矩阵视图想要的话，照各自的章节加。
3. `types/task.yaml` 的 `fields:` 下面加一项，`of` 写明指向哪个类型：

```yaml
  requirement:
    type: ref
    of: requirement
    trace: derive         # 任务落实需求：一条任务都没有的需求是“未覆盖”
    label: { zh-CN: 需求, en: Requirement }
```

4. 想让任务列表显示需求，把 `requirement` 加进 `tasks/collection.yaml` 里列表视图的 `columns`。

补上之后需求有自己的树和列表；任务里用下拉框选需求，选值框底部有“新建需求…”；打开一条需求，
正文下面的“追溯”里列出它的任务和状态分布。

## 已有知识库：需求按文件夹分层编号

种子的需求原先编号是 `R-0001`，现在由 `collection.yaml` 里的三个键定义：

```yaml
idPrefix: REQ
idFormat: "{prefix}-{folder}-{number}"   # 编号带上所在的文件夹
idWidth: 3                                # 序号三位
```

在集合根新建得到 `REQ-001`，在 `SYS/SW/SECURITY` 里新建得到 `REQ-SYS-SW-SECURITY-001`；
给 `REQ-002` 新建子项得到 `REQ-002-001`。已有的库要跟上，有三步，都在文件里改：

1. `requirements/collection.yaml` 换成上面三行（`idPrefix` 从 `R` 换成 `REQ`），`defaultView` 想一打开就是树的话改成 `tree`。
2. 把已有的文件和子项文件夹改名：`R-0001.md` 改成 `REQ-0001.md`，`R-0002/` 改成 `REQ-0002/`。
   四位的序号不用动：位数是下限。文件夹里的子项也不用改号，它们原来的编号照样合法，只是不接在上级后面。
3. 把指向它们的引用改掉：任务的 `requirement:` 字段和正文里的 `R-0001.md` 链接。改完在顶栏点“重新读取”，再到设置页
   “问题汇总”看一遍，还有没改到的引用会报 `DOC_REF_NOT_FOUND`。

不换也行：`R-0001` 这样的编号不受影响，想按文件夹分层再改。

## 已有知识库：任务集合补上树视图

种子的任务集合带上了树视图，任务可以有子任务（见“树形视图”）。`tickink init` 不覆盖已有文件：在
`tasks/collection.yaml` 的 `views:` 下面加上“树形视图”一节里那一段就行，编号方式不用改。

## 已有知识库：多个负责人，正文不带模板

M6 之后种子有两处变化：`assignee` 改成了字符串列表（`strings`），一个任务可以有多个人；
`task` 类型不再带正文模板，新任务的正文是空的。两样都要在 `types/task.yaml` 里手动改。

```yaml
  assignee:
    type: strings
    label: { zh-CN: 负责人, en: Assignee }
```

老任务里 `assignee: zhangsan` 这样的单个值不用动：`strings` 字段写成单个值时算一项，
不是问题。下一次在界面上改这个字段，它才被写成 `[zhangsan]`。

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

新建时问什么、缺的值先填什么、草稿打开之后焦点落在哪，原来是界面里的几条规则，现在是类型文件里字段上的三个属性
（`placeholder`、`focus`、`ask`）。界面不再推断，所以已有的类型文件要手动补上。不补的话新建不会坏，只是退了一步：
点“新建”开出的草稿焦点不在标题上；任务里里程碑下拉框底部的“新建…”不见了（它的表单里没有要问的字段）。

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

- `placeholder`：引用下拉框底部的“新建…”不问这个字段，建出来的文档里先填它，之后在文档里改。
  只能写在必填的 `string` 字段上。集合页上的新建开的是草稿，草稿里不填占位值。
- `focus`：新建的草稿打开之后焦点落在这一栏，点完“新建”就能直接打字。一个类型里只能有一个字段写它。
- `ask`：引用下拉框底部的“新建…”的表单里问这个字段：写了 `ask` 的，加上还缺值、又没有默认值和占位值的必填字段。
  只有它在用这个表单，因为建好之后并不打开那篇文档；集合页、看板、树和追溯面板下游的新建都是先开草稿、保存才建。

写错了只是警告（`TYPE_FIELD_PLACEHOLDER_INVALID`、`TYPE_FIELD_FOCUS_INVALID`、`TYPE_FIELD_ASK_INVALID`），
写错的那一个当作没写，类型照常可用。

## 已有知识库：取值多的筛选行收进下拉

筛选条里每一行的取值默认都直排成一排筛选片：`enum` 字段、有聚合值的 `string`/`strings`/`ref` 字段都算。
负责人、作者、评审人、项目、里程碑这些开放字段一旦多起来，会把筛选面板铺成几行甚至一墙。字段上可以写
`filter`，指定这一行最多直排几个候选：

```yaml
  assignee:
    type: strings
    label: { zh-CN: 负责人, en: Assignee }
    filter: 6
```

- `filter: 6`：这一行最多直排 6 个候选，第 7 个起收进可搜索的多选下拉（点开有搜索框，按名称或编号找，点选项不收起，方便连续多选）。
- `filter: 0`：一直收在下拉里，哪怕只有一个候选。
- `filter: -1`：永不下拉。**不写也是这个行为**；写得不对（负数、小数、字符串）当作没写，不报错。
- 计数按这一行实际能看到的候选算：聚合出的取值，加上有计数的“未设置/其他”；零计数的兜底片本来就不显示。
- 标签行没有字段可挂配置，用内置的 6 个。
- 引用字段的取值超过引擎聚合上限（200 种）时本来就没有取值列表，仍走先搜再选的下拉，不受 `filter: -1` 影响。
- 枚举字段（状态、优先级这些）取值表固定且短，不写 `filter`，留着直排的筛选片更快。

`tickink init` 不覆盖已有文件，照新种子建的库已经写好了；已有库按下面手动补（改完点顶栏的“重新读取”）。

**默认种子**：`types/task.yaml` 的 `assignee`、`project`、`milestone`，`types/project.yaml` 的 `owner`，
`types/milestone.yaml` 的 `project`，都在 `label:` 下面加一行 `filter: 6`。

**DO-178C 种子**：在对应字段的 `label:` 下面加一行，取值按下表：

| 字段 | 写在哪些类型 | `filter` |
|---|---|---|
| 人员（`assignee`、`author`、`reviewer`、`reporter`、`auditor`） | `task`；`code_unit`、`component`、`hlr`、`index`、`llr`、`load`、`plan`、`standard`、`summary`、`test_case`、`test_procedure`、`test_result`；`review`；`problem_report`；`sqa_record` | `6` |
| 开放文本（`failure`、`document`） | `sysreq` | `6` |
| 会增长的标识（`version`、`baseline`、`reference`、`revision`） | `load`（`version`、`baseline`）、`index`（`version`）、`objective`（`reference`）、`review`（`revision`） | `6` |
| 唯一或近似唯一的标识（`path`、`checksum`） | `code_unit`（`path`）、`load`（`checksum`） | `0` |
| 会被引用的文档（`milestone`、`component`、`procedure`、`load`） | `criterion`（`milestone`、`component`）、`llr`（`component`）、`code_unit`（`component`）、`test_result`（`procedure`、`load`）、`task`（`milestone`） | `6` |

`enum` 字段（`state`、`priority`、`level`、`kind`、`evidence`、`result`、`verdict`、`method`、`category` 等）和 `refs` 字段不用补：
前者保留筛选片，后者界面上没有筛选行。规则在 `docs/design.md` 的 5.2 和 7.1。

## 追溯

文档弹窗的正文下面是“追溯”：这一篇的**上游**（它自己的引用字段指向的文档，加上文件夹里的上级）、**下游**
（引用它的文档，加上同名文件夹里的子项）和**相关**（双向的关系），每一篇都能再展开，展开出来的还是这三段。
原先的“被引用”和“子项”两个面板并进了它的下游。

关系就是引用字段，不另存：任务写着 `milestone: M-0003`，里程碑那一头就读到下游的任务。**看得见不需要声明**，
任何引用字段都进得了追溯；**下判断需要**，声明写在类型文件的字段上，而且类型自己要先声明 `semantics: trace/v1`，
不然字段上的这些声明一律不生效（设置页的“问题汇总 → 追溯规则的问题”会提醒）：

```yaml
semantics: trace/v1    # 类型级的开关：下面的 done、dropped、trace、independent、judgment 都以它为前提
fields:
  state:
    type: enum
    values: [todo, doing, done]
    done: [done]          # 哪些取值算做完：进展和阻塞只认它。任何枚举字段都能写
  requirement:
    type: ref
    of: requirement
    trace: derive         # 持有方落实被指向方：没有有效任务的需求是“未覆盖”
  depends:
    type: refs
    of: task
    trace: depends        # 持有方等被指向方：依赖里有没做完的，这个任务“阻塞”
  conflict:
    type: ref
    of: requirement
    symmetric: true       # 双向的：写一头就够，两头读到同一组（原来写作 trace: related）
  items:
    type: refs
    of: requirement
    trace: affects        # 持有方作用于被指向方（问题报告指出需求的缺陷）：指向它的报告里还有没做完的
  reviewed:
    type: refs
    of: requirement
    independent: { by: reviewer, from: author }   # 评审人不该是被评审那一篇的作者：重合的篇数提醒人来看
  result:
    type: enum
    values: [pass, fail]
    done: [pass]          # 结论也用 done：通过的记录算做完，组头上是它自己的一份进展
  condition:
    type: string          # 这一篇满足与否看一句话：all <类型> [of <锚点>] [where <字段> in <取值> and] [if] <P>，比如 all task state in done
    judgment: true        # 标记判断字段（原来写作 type: judgment）；一个类型只能有一个
```

- `semantics: trace/v1` 写在类型这一级，每个要用判断的类型各写一份（判断句点名的类型、关系的另一头也要，不然那一段不下判断）。
  不写或者写成别的名字时，字段上的 `done`、`dropped`、`trace`、`independent`、`judgment` 当没写：追溯只剩篇数和成员，行上没有
  状态和徽章，首页没有分布。引擎不解释这些声明（原样透传给界面，写错了也不报），所以只有界面看得出差别。
  两套种子的每个类型都已经写了，照种子建的库不用补；已有库怎么跟上见下面“启用追溯语义”一节。
- `trace` 只能写在 `ref`/`refs` 字段上，取值是 `derive`、`depends`、`affects` 三个；不写就是有向的关系，引用指向上游。
  双向的关系写 `symmetric: true`；原来的 `trace: related` 界面按写错处理（一条警告，这条关系当成有向的；引擎分组也只看
  `symmetric`），已有库要改过来（见下面“启用追溯语义”一节）。
- 声明只剩 `done`、`dropped`、`trace`（加上只管提醒的 `independent`）。**生命周期字段不用声明**，从启用的类型的枚举字段推出来：
  写了 `dropped` 的那个枚举字段就是；没人写 `dropped` 时是唯一写了 `done` 的那个；都没写时是类型里仅有的那个枚举字段
  （状态不一定有“做完”的取值，比如加载件）。好几个枚举字段又都没写时没有生命周期字段：行上不带状态、首页没有分布，
  进展照每个字段各算各的。位置不说明任何事。`role`、`passed`、`evidence` 不再读，留在旧类型文件里不起作用、也不报
  （怎么跟上见下面“声明收口”一节）。
- `done` 任何枚举字段都能写，各管各的进展；`dropped` 一个类型只能有一个字段写它。空列表也是声明。作废的文档不参与任何判断：
  不在进展的分母里，不算没做完，也不替谁补上被指向。结论字段上的 `fail` 是做完之后的否定结论，不是没做完；重测把旧记录的
  生命周期标成 `superseded`/`withdrawn` 让它退出有效集合，不往结论上挂 `dropped`。
- 写错了只是警告（`TYPE_FIELD_TRACE_INVALID`、`TYPE_ENUM_DONE_INVALID`、`TYPE_ENUM_DROPPED_INVALID`），写错的那个当作没写，
  类型照常可用。`dropped` 和 `done` 列了同一个取值、或者两个枚举字段都写了 `dropped` 时，整份 `dropped` 当作没写。
- `independent` 也只能写在 `ref`/`refs` 字段上，`by` 是本类型的字符串或字符串列表字段，`from` 是被指向类型的。语义层在追溯里
  数这一组里两个字段有一样值的篇数，组头上提醒；它只认字面，分不出两个人是不是同一个人，所以只提醒。写错了只是警告
  （`TYPE_FIELD_INDEPENDENT_INVALID`），当作没写。
- `of` 可以写一串类型名（`of: [requirement, design]`），表示指向其中任何一种。候选值是各类型的并集；追溯两头照常看得见，
  但混着几个类型的那个组不给分布、不下判断；就地新建、上下文引用和相关关系的两头并组只认只指向一个类型的字段。

组头上是关系的名字、篇数、生命周期字段的分布（含作废的），以及轮得到它的判断。判断由界面的语义层在本轮的投影上算
（`lib/semantics`，一个类型一份声明、一个库一份结论，面板、追溯视图、矩阵、首页、筛选、导出和设置页读的都是它）：
进展（列的类型里每个写了 `done` 的枚举字段各一句，比如“状态 2/3 完成”“判定 1/2 完成”；作废的文档照实列在分布里，组头另提醒
“作废 N”，但分母里没有它们）、未覆盖（`trace: derive` 的下游一个不作废的持有方都没有；草稿、不通过的评审也算指着它）、
无来源（`trace: derive` 的上游是空的：这一篇没写它的来处）、阻塞、还没做完（“指向它的还有 N 篇没做完”）、重合（声明了
`independent` 的组里有一样值的篇数），以及依赖成环（`trace: depends` 的上游里这一篇在环上时，列出环上的文档）。
这一篇自己作废时，组头上不再给它下判断。

指向这一篇的文档里，持有方的类型有 `judgment` 字段的那一组，组头上还有“满足 N/M”和“未判 N”；准则全部退役时组头显式画“未判”。
这些文档在行上带一枚徽章：满足、不满足、未判。

“未覆盖”和“无来源”的徽章、矩阵顶上同名的清单旁边都有“在表格中查看”：前者带着 `unreferenced.<类型>.<字段>`、后者带着
`unsourced.<类型>.<字段>` 的条件，目标只可能在一个集合里就进那个集合配置的默认视图，否则落首页的全库表格；地址栏里带着条件，
刷新、分享都能回到同一页；筛选条的常驻行里它们是能点掉的片。
同样能带出来的还有 `unreached.<类型>.<字段>`（没到的被指向文档）和 `unmet.<类型>`（自己判断不满足的准则）。这几种条件由界面
算成编号集再去查，口径和徽章、清单同源，所以数字对得上；条件冲着别的集合的类型去时列表是空的，并有一句带链接的提示，
链接带着同一条条件落到它该在的地方。
覆盖只有这一个意思：没有任何未作废的文档沿这条关系指向它，任何引用字段都行；界面上只在 `trace: derive` 的关系上把它叫
“未覆盖”。旧的 `uncovered` 条件没有了，地址栏里留着它也不再筛掉任何文档。
导出在浏览器里做：设置页和矩阵顶栏的“导出…”，选一条关系和格式（CSV 或 Markdown），浏览器把表存进下载目录。表有六列，
第六列 `Met` 是持有方那句判断的求值（`true`、`false`、`unjudged`；关系不写在带判断字段的类型上时是空的）。导出只在界面上做，
没有命令行的 `export`。

依赖成环由语义层在过滤掉作废之后的图上找：追溯面板里 `trace: depends` 的上游组头列出环上的文档；设置页“问题汇总 →
追溯规则的问题”里每个环一条，挂在入口那一篇写这个字段的地方。引擎不找环，整条关系查询（`POST /api/query` 的整条关系形状）也没有 `cycles` 了。

每一组都有“在表格中查看”和“新建”。“在表格中查看”把这一组变成一条关系上的展开当筛选：地址栏里是 `points.<类型>.<字段>=<编号>`
（这篇沿关系指向的：上游、上级、正文链接）或 `pointing.<类型>.<字段>=<编号>`（沿关系指向这篇的：下游、子项、反向链接），
同一关系的两边都写就是两头都要；精确、不限篇数，落地的篇数就是组头的数。落在哪：这一组只可能在一个集合里就带 `col=`
进那个集合，否则落首页的全库表格；正文链接不限类型，总落全库。新建有两条路：下游和相关
开一篇引用这一篇的草稿；上游的“新建…”沿用引用字段下拉框底部那条路，建好把新编号写回字段并保存，只给正在打开
的这一篇。引用指向的编号找不到时（断链、指向别的类型的文档、缺上级），那一行照样列出来。

面板走追溯查询：一个节点一个请求（`POST /api/query` 的追溯形状，按集合分组），组、篇数、第一页和断链由引擎给，判断从语义层取，只在点一下时取。
组头上的 ↑ 和 ↔ 是方向标记：上游和下游的组常常同名（任务的依赖两头都叫“任务 · 依赖”），隔着几屏也分得出是哪一头。

## 追溯视图

文档下的“追溯”是看一篇的；集合上的追溯视图（`view: trace`）是把整个集合这样看：行是集合里的文档（就是列表的一页，
筛选、排序、翻页照常），展开一行是这一篇的各组，每一篇都能再展开。以项目为根，一路展开到任务和它等的那些。
种子的 `projects` 带着这个视图；别的集合想用，在它的 `collection.yaml` 的 `views:` 下面加一段
（设置页上对缺它的集合有一段可复制的配置）：

```yaml
  - view: trace
    id: trace
    name: { zh-CN: 追溯, en: Trace }
    show: [state, priority]   # 根行上除编号、标题之外显示的字段，同树形视图
    sort: { by: id, dir: asc }
```

- 每条关系一行组头：方向标记、关系的名字、篇数、生命周期字段的分布和判断（进展、未覆盖、无来源、阻塞、依赖成环），
  和文档下的面板是同一套。上游和上级的行带 ↑，相关的带 ↔，下游和子项不带。
- 声明的关系全部可展开，不用在视图里配置：展开哪些由类型文件决定，包括同名文件夹里的上级和子项。
- 空的组不画，除非带着判断：一条任务都没有的需求展开后只剩一行“任务 · 需求 0 · 未覆盖”；没写来源的高层需求展开后
  是一行“来源 0 · 无来源”。
- 每一行各自展开，同一篇在两条分支上是两行。展开路径上已经有这一篇时只列出来、不再展开，标“绕回”。
- 展开的状态不进地址栏：点一行打开的文档就开在本页，视图不卸载；切到别的页面再回来是收起的。
- 组头上有“在表格中查看”，没有“新建”（新建在文档下的面板里）。

组的构成由引擎算、判断由语义层算，和文档下的面板是同一份规则，视图不自己拼，只差分组：这里一条关系一组，面板是每个集合一组。
取数是进来一个请求、展开一行一个请求：进视图时一次把这一页根行的组头都要回来
（追溯形状，`pageSize` 0，按关系分组），所以还没点就知道哪些行能展开；展开一行取这一行的各组，
第一页的行跟着组回来（追溯形状，按关系分组）。找不到的编号画成“找不到这篇文档”，上游的
顺序照字段里的，都和面板一样。

## 矩阵视图

追溯视图是一篇一篇顺着看的；矩阵视图（`view: matrix`）是审计用的追溯表：两个类型两两对照，读的是形状——哪行空着（未覆盖）、
哪列空着（无来源）、格子的颜色——和按编号查格子，不是读标题。行是集合里的文档（列表的一页，筛选、排序、翻页照常），列是关系的
另一头，格子是连接它们的文档，按它的状态着色。它是给 DO-178C 那样的追溯用的：那一套种子的十二个集合带着 22 个（高层需求↔低层需求、
低层需求↔源码单元、测试用例覆盖、评审记录、目标……）。默认种子不带：项目 × 任务是单个引用的关系，每列恰好一个格子，矩阵在这里
不比按项目分组的看板或项目下的追溯面板多说任何东西。别的集合想用，加一段：

```yaml
  - view: matrix
    id: matrix
    name: { zh-CN: 矩阵, en: Matrix }
    columns: task            # 列是哪个类型
    link: task.project       # 关系，写成“类型.字段”：这个集合的类型得是关系的一头，columns 是另一头
    status: state            # 格子按持有方类型的哪个枚举字段着色，不写取生命周期字段
    colors: { doing: warn }  # 可选：按取值配色，同看板。不写时 done 的取值绿色，dropped 的更淡，其余灰色
    show: [state, priority]  # 行上除编号、标题之外显示的字段
    sort: { by: id, dir: asc }
```

- 行是哪一头看集合的类型：它是关系写的那个类型（上面例子里集合要是任务，`link` 就写在任务上）时，行是持有方，格子是行自己；
  否则行是被指向的一头，格子是列那一篇。自指的关系（任务的依赖）行是持有方，行里列出它指向的；相关的关系两头都读，是对称的方阵。
- 列只跟着行走：连着看得见的行的才成列，不按别的条件再收窄。按本页的格子数从多到少排；超过一百列时其余并成一列，格子里写“+N”，
  点了到表格里看。
- 列头只写编号，横排：各列共用前缀时前缀在左上角写一次（“测试用例 TC-”），列头只剩后一段，列宽跟着编号走，列多了横向滚动。
  标题放不进一列：悬停或键盘聚焦一列的列头或格子时，这一列和列头一起亮，这一列的全文和“本页 N 个格子”紧挨着列头展开。
  行头的标题只写一行，全文在悬停的说明里。每列编号下面的小字是这一列在本页的格子数，每列都一样时不画。
- 顶上的数都是全库的：未覆盖、无来源、断链。点一个，在矩阵上方展开一份清单（每篇点得开），矩阵不动。前两个只沿 `trace: derive`
  的关系判，没有这个声明的引用顶上只有断链。网格里空着的行按语义层的清单标“未覆盖”，
  行是持有方而字段没有设置的标“无来源”；作废的文档两边都不算，格子和清单对得上。
- 关系写在带 `judgment` 字段的类型上时，格子按求值着色——满足绿色、不满足红色、未判空心——图例固定这三项，“未判”那一项的小方块也是空心；顶上多一个“不满足 N”，点开是判断还不满足的那些，清单下面有“在表格中查看”；行是持有方时格子里是行自己，手里没有求值，画成空心。按状态着色的矩阵里，图例的“没有值”那一项也画成和格子一样的空心。
- 点行头、列头、格子都打开那一篇。格子的链接不进 Tab 的顺序，键盘从行头和列头进。
- `link` 没写或不是引用字段、集合的类型不在关系的两头、`columns` 不是另一头：集合页顶上报一条，这个视图不出现。
  `status` 不是枚举字段只报，回落到生命周期字段；没写 `status` 而关系所在类型没有生命周期字段时报 `VIEW_STATUS_REQUIRED`，格子不上色。

## 项目管理

种子带一个 `project` 类型和 `projects` 集合（`P-0001`）。任务和里程碑各有一个 `project` 引用字段，两处各自独立：
改一个的“项目”，不改另一个。

项目没有自己的页面。打开一个项目，正文下面的“追溯”里按类型列出它的里程碑和任务（下游），各带状态分布和进展；
每组的“在表格中查看”带着 `pointing.task.project=<编号>` 这样的条件进到那个集合的列表，从那里切到看板和树，条件照样留着：
一个项目的任务看板就是这样看。项目、任务和
里程碑都是普通的 Markdown 文档，引用就是 frontmatter 里的一个编号。

新建时不用每次手选这些引用，它们是草稿里的初值，保存之前都改得掉：

- 在任务、里程碑的“项目”下拉框底部选“新建项目…”，表单问标题，建好后字段设成新项目。
- 打开一个项目，在“追溯”的某一组里点“新建里程碑”“新建任务”，草稿带着这个项目。
- 给任务新建子任务（树里或者“子项”面板），子任务带着上级的项目和里程碑。状态、优先级、负责人、
  依赖和标签不带，子任务有自己的。
- 列表正好按一个引用值筛着时（比如 `in.project=P-0001`），页头、列尾和树里的“新建”都带着那个值；
  多选、或者筛的是“未设置”时不带。

规则对任何类型都一样：两边的类型都声明的、同名、指向同一个类型的引用字段，从一篇新建另一篇时带过去。
指向自己这个类型的引用（比如 `parent`）和引用列表（比如 `depends`）不带。

删除项目不拦着：引用它的任务和里程碑各报一条警告（`DOC_REF_NOT_FOUND`），在各自的属性面板里改掉。
项目做完，把状态改成“已完成”就行。

“子项目”只是文件夹的嵌套：给 `P-0001` 新建子项，新项目放在 `projects/P-0001/` 里，拿自己的编号。
上级的“追溯”里不汇总子项目的任务和里程碑，整棵子树的统计以后再做。

## 已有知识库补上项目管理

M8 之前建的库没有项目。要补的都在文件里改：

1. `types/project.yaml`，照 `seed/types/project.yaml` 抄一份（标题、状态、负责人、开始日期、目标日期、健康度和创建时间）。
2. 一个放项目的集合，照 `seed/projects/collection.yaml` 抄。`idPrefix` 要是全库没用过的，种子里是 `P`。
   也可以在首页点“新建集合”，类型选“项目”：视图按类型生成一套默认的，和种子的差别只在列表的列
   （生成的默认不带 `owner`，`health` 排在日期后面），之后在 `collection.yaml` 里改。
3. `types/task.yaml`、`types/milestone.yaml` 的 `fields:` 下面各加一项，`of` 写明指向哪个类型：

   ```yaml
     project:
       type: ref
       of: project
       label: { zh-CN: 项目, en: Project }
   ```

4. 想让列表显示项目，把 `project` 加进各个 `collection.yaml` 里列表视图的 `columns`。

不做第 3 步时界面和原来完全一样。补上之后先建项目，再在它的“追溯”里新建任务和里程碑；
已有的文档打开来，在属性面板的“项目”里选一个。改完点顶栏的“重新读取”，到设置页“问题汇总”看一遍。

## 工作记录

任务的正文除了描述和验收标准，还有一栏“工作记录”。它只是 `task` 类型用 `sections` 声明的一个小节，和另外两栏并排，
写了内容才把 `## 工作记录` 写进正文。栏里是自由的 Markdown，约定俗成的写法是一条一项、以日期开头，按时间往下记：

```markdown
## 工作记录

- 2026-12-19：完成依赖关系梳理，确认矩阵只展示直接关系。
- 2026-12-19：待确认外部任务在矩阵中的呈现方式。
- 下一步：补充循环依赖的交互设计。
```

这只是写法上的约定：引擎和界面都不解析它，不要求时长、作者或记录类型，在应用外直接往文件里追加也一样。
没有另做类型、集合、接口或保存逻辑，新建、编辑、自动保存走的都是文档现成的那一条路。

## 已有知识库：任务补上工作记录

`tickink init` 不覆盖已有文件。在 `types/task.yaml` 的 `label:` 下面把 `sections` 那一行改成下面这样，没有这一行的就加上：

```yaml
sections: [描述, 验收标准, 工作记录]
```

老任务不用迁移：进编辑时多出一个空的“工作记录”栏，写了才进正文；正文里已经手写了 `## 工作记录` 的，照常分栏。
不想在编辑器里看到这个空栏的，把类型文件里 `sections` 的这一项去掉就行，已经写进正文的小节不受影响。

## 已有知识库补上追溯

“追溯”面板本身不用改任何文件，打开就有：关系就是引用字段，看得见不需要声明。要它下判断（进展、未覆盖、阻塞），
得往类型文件里手动补几行，`tickink init` 不覆盖已有文件。`types/task.yaml` 的 `state` 下面加一行，
`depends` 加一行：

```yaml
  state:
    type: enum
    values: [todo, doing, done]
    done: [done]          # 进展和阻塞只认它：已完成的才算做完
  depends:
    type: refs
    of: task
    trace: depends        # 这个任务等被指向的任务：依赖里有没做完的算阻塞
```

`types/project.yaml` 的 `state` 下面加 `done: [completed]`。

不补的话关系照样看得见、展得开，只是组头上没有比例，也不判未覆盖和阻塞。补的时候写错了，设置页“问题汇总”会给警告。

## 已有知识库补上追溯视图

追溯视图本身不用改类型文件：关系就是引用字段，`done` 和 `trace` 的声明补过没有都行，没补的只是组头上没有比例和判断。
M11 之前建的库，`projects/collection.yaml` 和 `requirements/collection.yaml` 里没有这个视图，`tickink init` 不覆盖已有文件。
想在哪个集合里用它，就在那个集合的 `collection.yaml` 的 `views:` 列表末尾加一段（缩进两个空格）：

```yaml
  - view: trace
    id: trace
    name: { zh-CN: 追溯, en: Trace }
    show: [state, health]     # projects 用这个；requirements 是 [state, priority]
    sort: { by: id, dir: asc }
```

`show` 里写那个集合的类型有的字段，认不得的只报不丢视图。设置页上对缺它的集合有“复制追溯视图配置片段”，粘过去就行。
加完刷新页面，集合页上多一个“追溯”页签。

## 已有知识库补上矩阵视图

2026-12-30 之前建的库，`projects/collection.yaml` 里有种子给的矩阵视图（行是项目，列是挂在项目上的任务）。现在的种子不再给
`projects` 配它：矩阵是审计追溯用的，项目 × 任务这种单个引用的关系没有矩阵可看。已有的库里那一段留着也能用，不想要就把
`- view: matrix` 那一段删掉，刷新页面少一个“矩阵”页签。
别的集合想加，把上面“矩阵视图”那一节的配置粘到它的 `views:` 列表末尾（缩进两个空格，`link` 写一条这个集合的类型在两头的关系）。
顶上的“未覆盖”和“无来源”要类型里有 `trace: derive` 的声明才有（见“已有知识库补上追溯”），没有也不影响格子和断链。
设置页没有矩阵的片段：它得先替人挑一条关系，不猜。

## 已有知识库补上作废

M18 之前建的库，类型文件里没有 `dropped`。`tickink init` 不覆盖已有文件，要哪个类型能“作废”，就在它的状态字段下面
（`done` 那行旁边）手动加一行：

```yaml
    dropped: [rejected]   # 这些取值算作废：作废的文档不参与任何判断
```

默认种子里没有类型带作废；DO-178C 那套里需求、组件是被撤销（`withdrawn`），
用例和规程是不采用（`rejected`），问题报告的“不成立”也算作废，里程碑的“已取消”（`cancelled`）也是。不写就全都参与判断，和从前一样。

## 已有知识库补上里程碑和准则

M19 之前建的 DO-178C 库没有里程碑、准则和任务。再跑一次 `tickink init <库> --seed do178c`：`init` 只补缺失的文件，
会补进三个类型文件（`milestone`、`criterion`、`task`）、三个集合（`milestones`、`criteria`、`tasks`）和示例
（八个里程碑、示例准则；之后几轮加的起点文档也会一并补进来）。示例是起点，不要就删掉。已有的文件一个都不会被覆盖，所以 `types/sqa_record.yaml`
要自己改：把 `concerns` 的 `of` 改成

```yaml
    of: [plan, standard, milestone]
```

**默认种子建的库不要用这个办法补。** 默认种子里的 `task`、`milestone` 和这里同名、定义不同，`init` 不会换掉它们，
示例里程碑的编号（`MS-001`）也对不上默认 `milestones` 集合的前缀（`M`）：两套先后进同一个库，设置页“问题汇总”会报
编号前缀不对的错误，示例准则的引用也跟着找不到。默认种子这一轮没有跟：想给自己的类型加上这一层，只贴
`seed-do178c/types/criterion.yaml` 和 `criteria/collection.yaml`，再给自己的某个类型加一个 `type: string` 加 `judgment: true` 的字段
（写法见“里程碑和准则”，类型自己要有 `semantics: trace/v1`，见“启用追溯语义”）；示例不要拷。

## 已有知识库：声明收口

类型文件里的声明只剩 `done`、`dropped` 和 `trace`（加上只管提醒的 `independent`）。`role`、`passed`、`evidence` 不再读：
留在文件里不起作用，也不报。`tickink init` 不覆盖已有文件，要自己改；照新种子建出来的库不用动。

1. **`role:` 行可删。** 生命周期字段现在由界面的语义层推：写了 `dropped` 的那个枚举字段就是，没人写 `dropped` 时是唯一写了 `done`
   的那个，都没写时是类型里仅有的那个枚举字段。种子的每个类型都推得出，不用补什么。好几个枚举字段又都没写的类型没有
   生命周期字段：行上不带状态、首页没有分布；想认出状态来，在它上面写 `done: []`（没有一个取值算做完，只是认出它）。
2. **结论字段的 `passed: [pass]` 改成 `done: [pass]`。** 结论并进了进展：组头上是它自己的一份（“判定 1/2 完成”），
   不再有单独的通过率。不改的话这个字段就只是一列取值，不算进展。
3. **`evidence:` 行删掉。** 覆盖只剩一个意思：没有任何未作废的文档沿这条关系指向它，草稿、不通过的评审也算指着它。
   原来靠 `evidence: settled` 表达的“已批准才算落实”，要在准则里用 `where` 说出“什么算合格”（见下一节）；
   追溯面板和筛选里的“未覆盖”不再看它。
4. **里程碑的状态去掉“已到达”。** 到了没到由界面按指着它的准则判，写在准则那一组的组头上，不再由人标。
   `types/milestone.yaml` 的 `state` 改成 `values: [planned, cancelled]`，去掉 `done: [reached]` 和 `reached` 的显示名；
   已有文档里写 `state: reached` 的改成 `planned`（不然是文档错误：取值不在取值表里）；`milestones/collection.yaml`
   里看板的 `order`、`colors` 去掉 `reached`。
5. **地址栏和导出里的 `uncovered` 换成 `unreferenced`。** 筛选条件 `uncovered.<类型>.<字段>` 没有了，同一个意思现在写作
   `unreferenced.<类型>.<字段>`，任何引用字段都行；旧的地址照样打得开，只是不再筛掉任何文档。界面导出的表里
   `uncovered` 行改名 `unreferenced`，另有关系写在带判断字段的类型上时的 `unreached` 行。

这一步之前写过的两节迁移说明（给状态字段补 `role: lifecycle`、给关系补 `evidence`）不用再做。

## 已有知识库：判断改写成一句话

判断字段（当时写 `type: judgment`，现在是 `type: string` 加 `judgment: true`，见“启用追溯语义”）的值原先是一个判断的种类加一个对象，一共七种写法，各自的准入、方向和
空集规矩都不一样，“什么算合格的持有方”还藏在关系字段的 `evidence` 声明里。现在换成**一句话**，含义全在这句话自己的文字里：

```
all <类型> [of <锚点>] [where <字段> in <取值,…> and] [if] <P>
any <类型> [of <锚点>] [where <字段> in <取值,…> and] [if] <P>
```

- `all` 是查到的每一篇都满足才满足，`any` 是至少一篇满足就算。作废的文档不查。
- `of <锚点>` 按归属限定，只看同名归属字段和这一篇的锚点同值的文档。
- `where <字段> in <取值,…> and` 只看其中一部分：只查这个枚举字段取在这些值里的文档，其余的不进分母。
- `<P>` 有三种形状：`<字段> in <取值,…>` 是枚举字段取在这些值里；`has <字段> [where <字段> in <取值,…>]` 是这一篇的引用字段
  至少有一条有效链接，可再要求对面那一篇的某个字段取在某些值里；`has <类型>.<字段> [where …]` 是至少有一篇那个类型的文档
  通过它的引用字段有效地指向这一篇。有效链接是解析得到、对面不作废。
- 一篇都没有时 `all` 是未判、`any` 是不满足；写了 `if` 的都算满足。

**旧写法现在读不懂。** 判断句对引擎只是一段普通字符串：旧值照样存得住，那一篇照常能改。但语义层解析不了它：设置页
“问题汇总 → 追溯规则的问题”里那一篇报 `DOC_CONDITION_INVALID`，这一条准则算“未判”。要先把它改对。`tickink init` 不覆盖
已有文件，要自己改。种子里的写法对照：

| 旧写法 | 新写法 |
|---|---|
| `undone plan`、`undone hlr`（及其余“没做完”的） | `all plan state in approved`、`all hlr state in approved` |
| `unpassed test_result` | `all test_result verdict in pass` |
| `unset code_unit.implements` | `all code_unit has implements` |
| `unset code_unit.component` | `all code_unit has component` |
| `unset test_result.load` | `all test_result has load` |
| `uncovered hlr.source` | `all sysreq has hlr.source where state in approved` |
| `uncovered test_procedure.cases` | `all test_case has test_procedure.cases where state in approved` |
| `uncovered test_result.procedure` | `all test_procedure has test_result.procedure` |
| `uncovered review.objectives` | `all objective has review.objectives where result in pass` |
| `uncovered test_case.objectives` | `all objective has test_case.objectives where state in approved` |
| `undone task in milestone` | `all task of milestone state in done` |

其余“没做完”的同理：取值写那个类型的状态字段里 `done` 列出的那些（`llr`、`component`、`test_case`、`test_procedure` 是 `approved`，
`code_unit` 是 `done`，`problem_report`、`sqa_record` 是 `closed`）。

原来写 `evidence: settled` 的关系，准则里要用 `where` 把“什么算合格”说出来：生命周期那一半用 `where state in <done 的取值>`，
结论那一半用 `where verdict in pass`。`overlap`（重合）和 `cycle`（依赖成环）不再是准则，只当提醒：留在追溯面板的组头上和
设置页“追溯规则的问题”的清单里。照旧种子建出来的 `CRT-019`（重合）、`CRT-020`（依赖成环）删掉；新种子里这两个编号换成了别的准则，要就照新种子补上。
`evidence` 声明本身不再读，追溯面板和筛选里的“未覆盖”也只剩“有没有未作废的文档指着它”一个意思（见上面“声明收口”）。
完整的写法见下面“里程碑和准则”。

## 已有知识库：启用追溯语义

追溯里的判断（进展、未覆盖、无来源、阻塞、成环、满足、到了没到）改由界面按类型文件里的声明算，声明写在一个类型级的开关
底下。`tickink init` 不覆盖已有文件，要自己改；照这两套种子新建的库已经是对的。改完点顶栏的“重新读取”，再到设置页的
“问题汇总 → 追溯规则的问题”看一遍：那里列出漏写的开关、写错的声明和判断句，带文件和行号。

1. **每个要用判断的类型加一行 `semantics: trace/v1`。** 写在类型级（和 `label:`、`fields:` 平级）。不加的类型，字段上的
   `done`、`dropped`、`trace`、`independent`、`judgment` 一律当没写：行上没有状态、首页没有分布、追溯只剩成员。判断句里
   点名的类型、关系的另一头也要加，不然那一段只列成员、不下判断（设置页会逐条提醒）。
2. **`type: judgment` 的字段改成 `type: string` 加 `judgment: true`。** 字段的名字、显示名和文档里的值都不变：

   ```yaml
     condition:
       type: string
       judgment: true
       label: { zh-CN: 判断, en: Condition }
   ```

3. **`trace: related` 改成 `symmetric: true`。** 两头互相看得见的相关字段（两套种子里没有，自己加过的话）把它换掉；
   不换的话界面上按写错处理，那条关系当成有向的。
4. **“在表格中查看”和书签里的 `unset.<字段>` 换成 `unsourced.<类型>.<字段>`。** 旧地址照样打得开；新的跳转带的是
   `unsourced`，作废的不算进来，和组头上的数字对得上。

引擎不解释这些声明：留着 `type: judgment` 的类型是未知的字段类型（`TYPE_FIELD_TYPE_UNKNOWN`，类型失效、集合只读），
`trace: related` 和不加开关的声明只是不起作用。改没改对，以界面上“追溯规则的问题”一节为准。

## 已有知识库：计划过程

这一轮按标准的计划过程重看了计划和标准两类，改了三个类型文件、两个集合配置，加了八篇起点文档和四条示例准则。再跑一次
`tickink init <库> --seed do178c` 只会补进原来没有的文件（`plans/` 和 `standards/` 下的八篇起点、`CRT-021` 到 `CRT-024`，
不要就删掉）；类型文件和集合配置已有，要自己改。改完点顶栏的“重新读取”。

1. **计划和标准的 `state` 去掉 `superseded`，`dropped` 那一行删掉。** 修订一份计划就是改这一篇，历史在版本管理里，
   见上面“修订与版本”。库里已经有 `state: superseded` 的计划或标准文档的：它是被新版取代的旧版，内容在版本管理里留得住，
   删掉这篇文档即可；要留着，就把状态改成“评审中”或“已批准”。不改的话它是取值表之外的值（文档错误 `DOC_FIELD_INVALID`）。
2. **`plan` 加三个字段：`level`（软件等级）、`agreement`（审定方同意）、`standards`（采用的标准）。** 照 `seed-do178c/types/plan.yaml`
   抄；`agreement` 只有软件审定计划填。`plans` 的列表列和看板卡片加了 `agreement`，看板的 `order` 和 `colors` 去掉了 `superseded`。
3. **`criterion` 加三个可选的锚点字段 `kind`、`component`、`level`**，照 `seed-do178c/types/criterion.yaml` 抄。不加也不影响
   已有的准则，只是写不了按种类、按组件、按等级限定的句子。
4. **小节按种类变。** `plan.yaml` 和 `standard.yaml` 顶部的 `sectionsBy` 照种子抄；已有的计划文档里写过的小节不受影响，
   新的空栏是那一种计划自己的。不要的话不加，编辑器照旧用通用的小节。

新加的四条准则挂在 `MS-001` 上：计划有通过的评审（`CRT-021`）、标准已批准（`CRT-022`）、标准有通过的评审（`CRT-023`）、
软件审定计划已获审定方同意（`CRT-024`，它填了 `kind: psac`）。`MS-001.md` 的说明也改了，照种子抄。

## 已有知识库：开发过程

这一轮按标准的开发过程重看了需求、架构、源码和加载件，把“编码与集成完成”拆成两个转换点，后面的里程碑顺延，所以**编号变了**。
再跑一次 `tickink init <库> --seed do178c` 只会补进原来没有的文件（`MS-005.md`、`CRT-025` 到 `CRT-029`，不要就删掉）；
改名、改指向和类型文件要自己改。改完点顶栏的“重新读取”。

1. **里程碑改名。** 先把 `milestones/MS-006.md` 改成 `MS-007.md`，再把 `MS-005.md` 改成 `MS-006.md`（顺序反了会撞名）。
   `MS-004.md` 的标题改成“源码完成”，正文照种子抄；新建的 `MS-005.md`（集成完成）`init` 会补上。
2. **准则改指向。** `CRT-009` 到 `CRT-015` 的 `milestone` 改成 `MS-006`，`CRT-016` 到 `CRT-018` 改成 `MS-007`，`CRT-019` 改成
   `MS-005`。库里别的文档指着旧编号的（任务的 `milestone`、计划正文里的链接）一起改；指向不存在的编号是断链。
3. **类型加字段。** `hlr.yaml`、`llr.yaml` 加 `handoff`（交给系统过程的进展）；`code_unit.yaml` 加 `generated`（自动生成）；
   `load.yaml` 加 `patched`（含补丁）；`component.yaml` 的 `sections` 去掉“沿用情况”、加 `sectionsBy` 按 `origin` 变，
   `origin` 加 `default: new`。都照 `seed-do178c/types/` 抄。
4. **集合加列和视图。** `hlrs`、`llrs` 的列表加 `handoff` 列，加一个“交接”看板；`code`、`loads` 的列表加 `generated`、`patched` 列。
5. 软件开发计划（`PLN-002`）的“软件生命周期”里把“源码完成”“集成完成”两个转换点链上去，照种子抄。

## 已有知识库：验证过程

这一轮按标准的验证过程重看了评审、测试和覆盖分析。编号没有变，新加的接着排：再跑一次 `tickink init <库> --seed do178c` 会补进
原来没有的文件（`CRT-030` 到 `CRT-037`，`objectives/` 下的 57 篇占位，不要就删掉）；已有的文件要自己改。改完点顶栏的“重新读取”。

1. **类型改字段。** 都照 `seed-do178c/types/` 抄：
   - `review.yaml`：`target` 的 `of` 里加 `load`。
   - `load.yaml`：`state` 加 `dropped: [retired]`；加 `author` 字段（构建人。独立性提醒要求每一类能被评审的文档都有 `author`，
     少了它整条提醒失效并报警告）。
   - `test_procedure.yaml`：加 `method`（测试方法）。
   - `code_unit.yaml`：`deactivated` 从布尔改成枚举（第一类、第二类停用代码）；库里原来写了 `deactivated: true` 的，改成其中一个取值。
   - `objective.yaml`：加 `evidence`（证据类型）、`independent`（独立验证）。
   - `criterion.yaml`：加锚点 `evidence`，和目标上的同名、同取值。
2. **准则。** `CRT-017`、`CRT-018` 的句子和正文照种子抄，各加一行 `evidence`（一条 `record`，一条 `test`）。新加的八条 `init`
   会补上；`MS-005.md`、`MS-006.md` 的正文照种子抄。
3. **目标。** 57 篇占位 `init` 会补上。先在目标集合的列表里按“最低适用等级”筛，删掉比本项目等级高的；再照手头的标准把每条的
   “目标描述”填上。原来自己填过目标的，给每篇补上 `evidence`，要独立的补上 `independent`。
4. **集合加列。** `objectives` 的列表加 `independent`、`evidence` 两列；`test_procedures` 的列表加 `method` 列，看板、追溯和两个
   矩阵跟着显示它；`code` 的列表加 `deactivated`；`loads` 的列表加 `author`。照各个 `collection.yaml` 抄。
5. 软件验证计划（`PLN-003`）的“独立性”“验证方法”“转换准则”三节照种子抄。

## 已有知识库：构管过程

这一轮按标准的构管过程重看了配置索引、问题报告和加载件。编号没有变，新加的接着排：再跑一次 `tickink init <库> --seed do178c` 会补进
原来没有的文件（`types/index.yaml`，`indexes/` 的集合配置和示例 `IDX-001.md`，`CRT-038`、`CRT-039`，`objectives/` 下的 `OBJ-058` 到
`OBJ-063`，不要就删掉）；已有的文件要自己改。改完点顶栏的“重新读取”。

1. **类型改字段。** 都照 `seed-do178c/types/` 抄：
   - `problem_report.yaml`：`state` 加 `deferred`（延后处理）；`found_in` 的 `of` 里加 `sqa_record`。
   - `load.yaml`：加 `checksum`（校验值）。
   - `review.yaml`：`target` 的 `of` 里加 `index`。
2. **准则。** `CRT-015` 的句子和正文照种子抄（`closed,deferred`，取值之间不加空格）；`MS-006.md`、`MS-007.md` 的正文照种子抄。
   库里原来停在“打开”“已解决”的延后问题，状态改成“延后处理”。
3. **目标。** `OBJ-058` 到 `OBJ-063` 六篇 `init` 会补上，照验证过程那一节的做法填“目标描述”。这六篇 A 到 D 级都适用，不用按等级删。
4. **集合加列。** `loads` 的列表加 `checksum` 列；`problem_reports` 的看板加“延后处理”一列；`indexes` 是新集合，`init` 会补上它的
   `collection.yaml` 和示例 `IDX-001.md`。照各个 `collection.yaml` 抄。
5. 软件构管计划（`PLN-004`）各节照种子抄：标签怎么做基线和发布、两类控制的对照、“构管数据”改成配置索引在库里。

## 已有知识库：质量保证过程

这一轮按标准的质量保证过程重看了质量保证记录。编号没有变，新加的接着排：再跑一次 `tickink init <库> --seed do178c` 会补进
原来没有的文件（`CRT-040` 到 `CRT-042`，`objectives/` 下的 `OBJ-064` 到 `OBJ-068`，示例 `SQA-001.md`，不要就删掉）；已有的文件
要自己改。改完点顶栏的“重新读取”。

1. **类型改字段。** 都照 `seed-do178c/types/` 抄：
   - `sqa_record.yaml`：小节按 `kind` 变（`sectionsBy`）；`concerns` 的 `of` 里加 `load`、`index`；加 `objectives`（对应目标）。
   - `objective.yaml`：`evidence` 加 `sqa`；`independent` 加 `c`、`d`。
   - `criterion.yaml`：`evidence` 加 `sqa`。
2. **准则。** `CRT-040` 到 `CRT-042` `init` 会补上，都挂在“符合性审查”上；`MS-007.md` 的正文照种子抄。
3. **目标。** `OBJ-064` 到 `OBJ-068` 五篇的证据类型填的是质量保证记录；其中三篇的最低适用等级是 C，D 级的项目删掉。
4. **集合加列。** `objectives` 加“质量保证证据”矩阵；`sqa` 的列表加 `concerns`、`objectives` 两列。照两个 `collection.yaml` 抄。
5. 软件质量保证计划（`PLN-005`）各节照种子抄：评审计划、审计的六件事、符合性审查的九条、权限里的独立性。

## 已有知识库：审定联络过程

这一轮按标准的审定联络过程重看，完成总结进了库。编号没有变，新加的接着排：再跑一次 `tickink init <库> --seed do178c` 会补进
原来没有的文件（`types/summary.yaml`，`summaries/` 的集合配置和示例 `SAS-001.md`，`CRT-043` 到 `CRT-049`，`MS-008.md`，
`objectives/` 下的 `OBJ-069` 到 `OBJ-071`，不要就删掉）；已有的文件要自己改。改完点顶栏的“重新读取”。

1. **新类型。** 完成总结是一个新类型、新集合，`init` 会补上它的类型文件和集合配置；没有的话照 `seed-do178c/summaries/collection.yaml` 抄。
2. **类型改字段。** 都照 `seed-do178c/types/` 抄：
   - `plan.yaml`：加 `objectives`（对应目标，只有软件审定计划填）。
   - `objective.yaml`、`criterion.yaml`：`evidence` 加 `psac`、`sas`。
   - `review.yaml`：`target` 的 `of` 里加 `summary`。
   - `problem_report.yaml`：`affects` 的 `of` 里加 `index`、`summary`。
   - `task.yaml`：`items` 的 `of` 里加 `index`、`summary`。
3. **准则和里程碑。** `CRT-043` 到 `CRT-049`、`MS-008.md` `init` 会补上：`CRT-043` 挂在“计划获同意”上，其余六条挂在“送审”上。
4. **目标。** `OBJ-069` 到 `OBJ-071` 三篇各级都适用，不用按等级删。
5. **集合加列。** `objectives` 加“完成总结证据”矩阵；`plans` 的列表加 `objectives` 一列。照两个 `collection.yaml` 抄。
6. **示例和计划。** `PLN-001.md` 的属性加 `objectives: [OBJ-069, OBJ-070]`，“软件生命周期数据”一节照种子抄；`IDX-001.md` 的
   “寿命周期数据”一节、`PLN-004.md` 的“问题报告”和“数据控制”两节、`CRT-015.md` 的正文照种子抄。

## 已有知识库：数据项这一轮

这一轮对照标准的寿命周期数据那一章重看了示例，类型、字段、集合配置都没有变，不用重跑 `init`，只是示例文档的话没跟上标准：
`PLN-001.md` 的“审定考虑”“软件生命周期数据”“附加考虑”三节，`PLN-003.md` 的“验证方法”开头两行，`PLN-004.md` 的“数据控制”
多出的一段，`OBJ-006.md`、`OBJ-007.md` 的“输出与证据”一句，都照种子抄。不抄也不影响任何判断。

## 已有知识库：附加考虑这一轮

这一轮对照标准的附加考虑那一章重看了计划正文，类型、字段、集合配置、准则都没有变，不用重跑 `init`。改的都是示例文档的话：
`PLN-001.md` 的“附加考虑”，`PLN-003.md` 的“验证方法”开头和“以前开发的软件”“多版本非相似软件”两节，`PLN-004.md` 的
“问题报告”，`PLN-005.md` 的“活动”，`IDX-001.md` 的“源码与沿用的软件”“环境”两节，照种子抄。不抄也不影响任何判断。

## 已有知识库：截止日期的提醒

界面上按当天的日期给截止日期标出逾期和临期：表格的行、看板的卡片、文档弹窗的头上各一枚提醒（做完、作废的不标），
筛选条的日期行多了逾期、今天、7 天内、本月四个快捷片，首页的集合卡片多一行“逾期 N、7 天内 N”。
哪个日期字段算截止由类型文件说了算，字段上写 `deadline: true`；没写的日期字段（构建日期、评审日期、开始日期）只是日期，
不标也不给快捷片。引擎不解释这个键，已有库不补也不会出错，只是没有提醒。

`tickink init` 不覆盖已有文件，照新种子建的库已经写好了；已有库在 `due`（或者你的类型里当截止用的那个日期字段）的
`type: date` 下面加一行（改完点顶栏的“重新读取”）：

```yaml
  due:
    type: date
    deadline: true
    label: { zh-CN: 截止日期, en: Due date }
```

- 只认 `date` 字段上的 `deadline: true`。写在别的种类的字段上、或者值不是 `true`，当作没写，不报错。
- 一个类型可以有几个截止字段，各标各的；首页的集合卡片只数第一个。
- 提醒的窗口是逾期（多久都标）、今天、7 天内；更远的只显示日期。做完、作废的按类型里推出来的生命周期字段算，
  没启用 `semantics: trace/v1` 的类型分不出做完没有，一律都标。
- 快捷片和首页那一行点进表格时，地址栏里写的是关键字（`overdue.due=1`、`week.due=1`、`today.due=1`、`month.due=1`），
  打开那天才按日期展开成区间，所以链接放上几天还是同一个意思。同一个字段上关键字和手填的区间互相替换。

## 已有知识库：任务看板按里程碑分组

看板的 `groupBy` 可以是单个引用字段：条目是这个字段指向的类型的全部文档，没有任务的里程碑也各成一栏，栏尾的
“在这一列新建”带着这个里程碑打开草稿。拖卡片就是改这个引用，拖到“其他”等于清掉它。

`tickink init` 不覆盖已有文件，照新种子建的库已经有这个视图；已有库在 `tasks/collection.yaml` 的 `views:` 下面加一段：

```yaml
  - view: kanban
    id: by-milestone
    name: { zh-CN: 按里程碑, en: By milestone }
    groupBy: milestone
    show: [state, priority, due]
    sort: { by: priority, dir: desc }
```

- 条目的顺序：`order` 里写到的编号排在最前面，其余按编号排。`order` 里写了库里没有的编号（里程碑删了，或者写错了），
  这一项不生效，看板顶上提一句，视图照常可用。
- 每个条目的显示方式和名字照 `lanes` 写，键是编号。做完的里程碑不想看就写 `lanes: { M-0003: { display: hidden } }`。
- “其他”在最右，只收没填里程碑的任务，有卡片才画。指向已经删掉的里程碑的任务单独成一栏，栏头显示编号，
  拖不动，打开它把引用改对。
- 把 `groupBy` 换成 `project` 就是按项目分组。条目是候选值的全体，项目多时栏也多，空栏照样画。

## DO-178C 种子

同一个呈现另带一套种子 `do178c`，给按 DO-178C 做机载软件的项目起手：

```sh
tickink init <目录> --seed do178c
```

不带 `--seed` 还是任务追踪那一套；`init` 一次只拷一套。类型和集合在 `seed-do178c/` 里，
建库之后归你改：下面每一条都是起点，不是规定。视图和默认那一套用的是同一组代码，种子只是类型和集合的配置。

**一个库就是一个项目。** 一次 `tickink init --seed do178c` 对应一个软件产品、一次审定，所以这一套没有项目类型，里程碑不挂在项目下。
软件不单独审定，是随装着它的系统或设备一起批准的；库里是申请方这一边的数据，审定方的审查和符合性判定在库外，完成总结是它看软件的总览。

**它管什么。** DO-178C 的寿命周期数据里，知识库管的是要传阅、要追溯、要评审的那一部分：需求、架构、验证、问题报告、配置索引、
质量保证记录和完成总结。代码、目标码和参数数据项本身不进来，它们在代码仓库和构建里，知识库里只有它们的索引。基线、变更历史和归档是
你自己的版本管理的事，引擎不参与（`docs/design.md` 第 10 节）；发布是在版本管理里打标签，做法见下面“构管过程怎么走”。
构管记录和参数数据项文件不进库：前者由版本管理出，后者是二进制。

### 类型

22 个数据项（标准 11.1 到 11.22）里的 19 个做成了 16 个类型（五种计划、三种标准、两种配置索引各合成一个），另加 Annex A 的目标。
再加里程碑、准则、任务三个不是数据项的类型，一共 20 个类型、20 个集合。追溯数据（11.21）不用另做类型，它就是那些引用字段。
编号都是前缀加三位序号；高层和低层需求按文件夹分层（`HLR-FPA-001`）。`plans` 和 `standards` 两个集合带着八篇起点文档（五份计划、
三种标准），每篇按标准对该数据项的要求列好了小节，各节写着一两句要回答什么；`indexes` 带着一篇软件配置索引的起点，
`sqa` 带着一篇符合性审查记录的起点，`summaries` 带着一篇完成总结的起点。`objectives` 带着 71 篇占位，只填了表里的事实，目标的文字自己填（见下面“目标”）。

**计划过程怎么走。** 写计划、评审、批准、提交审定方，每一步在库里都有对应：作者写（`task.items` 指向这篇计划），
评审人记一篇评审记录（`target` 指向它，评审人也是作者时组头上提醒），批准是把 `state` 改成“已批准”，软件审定计划另外用
`agreement` 记审定方同意的进展。“计划获同意”（`MS-001`）的六条准则把这六件事都看一遍：计划已批准、计划有通过的评审、
标准已批准、标准有通过的评审、软件审定计划已获同意、名下的工作都已完成。软件开发计划用 `standards` 指明本项目采用的
三种标准，它的“软件生命周期”一节里把里程碑和准则链过来，计划里写的转换准则和库里算的就是同一份。

**开发过程怎么走。** 需求、设计、编码、集成四个子过程，各有一个转换点：输入齐了、对输入的整体过程活动（评审）做完了，
才进下一个过程；工具和方法就位是第三样，写在计划里，库里不判。种子里一个转换点一个里程碑，准则就按前两样配
（“源码完成”和“集成完成”是两道门：源码写完、目标码还没构建出来，是进集成之前的状态，不该和“装进目标机了”混在一起）。
七个里程碑和各自的准则见下面“里程碑和准则”。按组件分头进行的项目，同一个里程碑对不同组件各写一条准则，各填自己的组件。

**派生需求要交给系统过程。** 没挂来源的高层、低层需求是派生需求（矩阵顶上的“无来源”），它是软件过程自己加出来的行为，
系统过程和安全评估过程当初没算过它。标准对它提两半：写清为什么需要它（“派生理由”小节），和把它提供给系统过程去评估。
后一半记在 `handoff` 上：交出去的改成“已送出”，系统过程回话了改成“已确认”，没填的就是还没交，不是派生的也留空。
工作队列这么走：矩阵顶上“无来源”的数点开，“在表格中查看”，再切到“交接”视图，没填的都在最后的“其他”一列，
拖空为止；每条的正文或附件里放送出去的记录和对方的答复。判断句写不出“每一条派生需求都已交”（句子没法先筛出派生的那部分），
所以这一项目前靠清单看，不进里程碑的自动判断。

**自动生成的源码和补丁。** 源码单元的“自动生成”打上勾的是自动代码生成器的产物：生成器要符合软件开发计划里写的约束，
生成器要不要鉴定看它的输出有没有另外被验证；列表按它筛出来就是查约束的清单。加载件的“含补丁”打上勾的，是不经过源码、
直接改目标码：补丁不能用来实现需求或架构的变更，只在开发环境有已知缺陷时个别用，构管过程要能跟踪、要有分析证明补过的
软件仍满足适用的目标、要在完成总结里说明理由，哪几个补丁写在“构建记录”里。

**验证过程怎么走。** 验证是三件事，证据都是人写下的记录。对开发的输出做评审和分析：记在评审记录里，`target` 指向被评审的那一篇，
`objectives` 指向它满足的目标。测试：用例说要验什么、规程说怎么做、结果说做出来什么，三条追溯链把需求、用例、规程、结果串起来；
用例分正常范围和鲁棒性，规程记测试方法和环境。覆盖分析：基于需求的覆盖看每条需求有没有用例，结构覆盖按等级做到哪一级写在
验证计划里，分析的结论记成一篇分析记录。验证过程自己的输出也要验证：用例、规程、结果都要有通过的评审记录。

“验证完成”（`MS-006`）的十四条准则把这些连成一条链：每条高层、低层需求都有已批准的用例覆盖，用例都有已批准的规程，规程都执行过、
结果都通过，用例、规程、结果都有通过的评审记录，库里至少有鲁棒性用例和在目标机上执行的规程，问题报告都已关闭。四条连起来就是
“每条需求都有一次通过的测试”，判断句不用一次写完两跳以上。两个“至少有”用的是 `any`，刚建库时它们是不满足的。三件事判断句
写不出、靠清单看：每条需求有没有鲁棒性用例（需求集合的“测试用例”矩阵按类别筛）；每条规程是不是在**最终的加载件**上通过的
（规程集合的“测试结果”矩阵对着加载件看；新加载件出来后把受影响的旧结果标成已被取代，是验证计划里的纪律，不是准则）；
结构覆盖到没到（覆盖分析的记录指向加载件或源码单元，挂在目标上作证据）。

**构管过程怎么走。** 构管过程是几件事，记录各在不一样的地方：标识是库里的编号（建出来就有）和软件配置索引；基线、变更历史和归档
由版本管理出；问题报告在库里，`affects` 指向要改的数据项，`found_in` 指向发现它的评审、测试结果、加载件或质量保证记录；状态记账是
各集合的列表、看板和导出；发布是加载件的“已发布”状态；环境控制写在软件配置索引的“环境”一节，或者单独一篇环境配置索引。
软件配置索引（`indexes`，一篇随版本改）是库的索引的索引：每次发布前更新标识符、评审（`target` 指向它）、批准，再打标签。
六条构管目标都靠评审或分析记录作证据：评审软件构管计划、软件配置索引，或者分析归档和发布设置的记录，“对应目标”指着目标。
“符合性审查”（`MS-007`）为它多两条：配置索引已批准、有通过的评审记录。

**发布就是打标签。** 用版本控制的话，“发布”这个动作就是在受控仓库上打标签，库里不另记发布人和日期。四件事做到它才成立：标签带
注解或签名（记着打标签的人、时间和说明），服务器上只有发布权限名单里的人能打，打完不能删、不能改；标签盖不住目标码和工具链，
所以配一份清单，写着目标码的校验值（加载件的 `checksum`）、工具的版本和各仓库的提交号，清单就是软件配置索引或它的附件；标签名
按件号的约定起；打完标签把标签名写进加载件的 `baseline`、状态改成“已发布”，这是回写，流水线顺手做，或者审计时对账。
库里看不见标签，所以这两个字段是声明，不是事实来源。审计时把库切到标签那一版再打开，看到的就是当时“到了没到”的判断。

**两类控制。** 标准把寿命周期数据分两类，CC1 严、CC2 松：CC1 是构管过程的全部活动（标识、基线、追溯、问题报告、变更控制、
变更评审、状态记账、检索、防未授权更改、介质、发布、保留），CC2 只有其中六项（标识、追溯、完整性、检索、防未授权更改、保留）。
按标准各表对等级的规定，A、B 级库里除四类记录（评审记录、测试结果、问题报告、质量保证记录）外都是 CC1；C 级软件审定计划以外
的四种计划、三种标准、测试用例和测试规程降到 CC2；D 级架构组件和环境配置索引也降到 CC2。软件审定计划和完成总结各级都是 CC1，
质量保证记录各级都是 CC2。目标、里程碑、准则、任务是标准没列的数据项，拿来当帮助审定的证据，至少按 CC2。
记法：会改的文档是 CC1，改了要走问题报告和变更评审；记录是 CC2，不改，只被新的取代。这和下面“修订与版本”那张表是同一件事，对照写在
软件构管计划的“数据控制”一节。

**质量保证过程怎么走。** 质量保证的输出只有一种：质量保证记录，按 `kind` 分过程审计、过程评审、会议纪要、偏离记录和符合性审查。
计划阶段评审计划和标准，留一篇过程评审；过程中按计划审计，每次一篇，审计发现的过程不符合写成问题报告、`found_in` 指回那篇
审计；每个转换点核对里程碑到了没到，审计记录的 `concerns` 指向那个里程碑；送审前对每个软件产品做一次符合性审查，一篇九栏，
检查依据指向加载件、配置索引和“符合性审查”这个里程碑。一篇记录里发现的问题都处理完才关闭，偏离记录批准了才关闭。记录为
哪些目标提供证据用 `objectives` 指向目标，和评审记录、测试用例一样。质量保证的独立是组织上的，写在质量保证计划里，库里不按
名字比；标准的五个质量保证目标在适用的每一级都要独立，目标占位的“独立验证”因此多了 `c`（A 到 C 级）和 `d`（A 到 D 级）。

**审定联络过程怎么走。** 审定联络是和审定方打交道的三件事，库里各有对应。取得同意：软件审定计划用 `agreement` 记提交和同意的
进展，每一版提交的时间、审定方的问题和处理结果写在它的“提交记录”一节，审定方提的问题走问题报告；“计划获同意”（`MS-001`）
看它，另一条看靠它作证据的两条目标（表 A-10 的前两条）。审查的安排：审定方在各处的审查由申请方安排、数据由申请方提供，写在
计划的“进度”一节，库里不判。提供符合性证据：完成总结（`summaries`）是表明符合软件审定计划的首要数据项，前七节逐节对照计划写
“和计划有什么不同”，`indexes` 链着这次送审的软件配置索引，`reports` 列着审定时还没关闭的问题报告，`submission` 记提交；它和
软件配置索引、软件审定计划一起提交，是标准要交的最少三样。“送审”（`MS-008`）的六条准则看这些。

**附加考虑。** 标准第 12 章的三件事（沿用的软件、工具鉴定、替代方法）在库里只有正文里的落点，没有字段。沿用的软件看组件的
“开发方式”（`origin`）：沿用的组件在“沿用情况”里写取自哪个基线、原来的等级和标准、改了什么、受影响的区域怎么找出来的、
怎么再验证，要回答的问题列在验证计划的“以前开发的软件”里；软件配置索引记沿用的软件和它带来的寿命周期数据取自哪一版；
符合性策略写在软件审定计划的“附加考虑”里。工具鉴定：要不要鉴定按用法逐个判断，要鉴定的在审定计划里写用途、准则和等级，
环境配置索引记工具和它们关联的鉴定数据的标识；鉴定的过程和数据按 DO-330 另行成文，DO-178C 里没有这个数据项，也不进库，
所以判断句看不见它。替代方法在审定计划里写对开发过程、对寿命周期数据的影响和理由；多版本非相似软件多出两条验证目标，
按方法适用不按等级，目标集合不带占位，用了的项目自己加两篇。产品服务历史：计划里写要写的几样，服役期的问题报告照样进库、
问题描述里多记几样，写在构管计划的“问题报告”里。

**小节按种类变。** 五种计划、三种标准的字段差不多，内容却差得远，所以合成一个类型、小节按 `kind` 变。类型文件里
引擎不认识的键 `sectionsBy` 写着按哪个字段挑、每个取值各有哪些小节；`sections` 还是通用的一套，还没选取值时用它：

```yaml
sections: [目的与范围, 过程定义, 职责与独立性, 转换准则, 工具与环境]
sectionsBy:
  field: kind
  values:
    psac: [系统概述, 软件概述, 审定考虑, 软件生命周期, 软件生命周期数据, 进度, 附加考虑, 供应商监督]
    sdp:  [标准, 软件生命周期, 软件开发环境]
```

编辑器在载入和每次进编辑时按这一篇当时的取值挑一组空栏，**替换**通用的那一套；已经写了字的小节不动。编辑途中改了取值，
空栏等下一次进编辑才换，同正文不在打字的途中重新分栏。配置索引和质量保证记录也是这么写的，自己合成一个类型的（比如按类别
分的几种记录）同样可以：`field` 得是这个类型的枚举字段，`values` 的键得在它的取值表里，否则只是不生效、回到通用的小节，没人
提醒；两套种子在 `npm test` 里核过一遍。挑出来的那份也是“删不掉的小节”认的那一份。

**TickInk 算什么工具。** 它算的是追溯分析和基于需求的覆盖分析：未覆盖、无来源、满足不满足、到了没到。按标准对工具鉴定
的规定，一个工具把某条过程消除、减少或自动化了，而它的输出没有另外被验证，这个工具才要鉴定。所以这套种子把
TickInk 的清单和徽章定位成**分析的输入**，不是验证结果：分析做完了，写一篇分析记录（`review`，方法选“分析”，`target` 指向
被分析的对象），正文写结论，清单用“导出…”导出来附上。评审记录、测试结果这些验证结果始终是人写下的记录，不是工具
算出来的。工具本身要不要鉴定，由项目按用法判断，结论写在软件审定计划的“附加考虑”和软件验证计划的“验证方法”里。

| 类型（集合） | 编号 | 数据项 | 记什么 |
|---|---|---|---|
| `plan`（`plans`） | `PLN-001` | 11.1 到 11.5 | 五种计划，`kind` 区分：审定、开发、验证、构管、质量保证。小节按种类各不相同（见下面“小节按种类变”）；软件审定计划另有 `agreement`（审定方同意）和 `objectives`（它作证据的目标） |
| `standard`（`standards`） | `STD-001` | 11.6 到 11.8 | 需求、设计、代码三种标准，小节同样按种类变 |
| `sysreq`（`sysreqs`） | `SYSREQ-001` | 11.9 a | 分配给软件的系统需求。没有状态，它归系统过程管 |
| `hlr`（`hlrs`） | `HLR-FPA-001` | 11.9 | 高层需求，`source` 指向系统需求；`handoff` 记派生需求交给系统过程的进展 |
| `llr`（`llrs`） | `LLR-FPA-001` | 11.10 | 低层需求，`source` 指向高层需求，`component` 指向所在的组件，`handoff` 同高层需求 |
| `component`（`components`） | `CMP-001` | 11.10 | 架构组件。子组件放同名文件夹；`level` 是它的软件等级；小节按 `origin` 变，沿用的才有“沿用情况” |
| `code_unit`（`code`） | `SRC-001` | 11.11 | 源码的索引：仓库路径、实现的需求、所在组件、是否自动生成、停用代码是哪一类 |
| `load`（`loads`） | `LOAD-001` | 11.12 | 可执行目标码的一个版本，`patched` 标出含补丁的，退役的算作废，`checksum` 把它和标签下发布的二进制对上。测试结果记“测的是它”，集成输出的评审记录指向它 |
| `test_case`（`test_cases`） | `TC-001` | 11.13 b | 测试用例：目的、输入、预期结果、判定准则 |
| `test_procedure`（`test_procedures`） | `TP-001` | 11.13 c | 测试规程：测试方法和环境、步骤、结果怎么记 |
| `test_result`（`test_results`） | `TR-001` | 11.14 | 一条规程的一次执行：判定、被测的加载件 |
| `review`（`reviews`） | `RVW-001` | 6.3、11.14 | 评审和分析的记录，`method` 区分；能指向十二类文档，含加载件、配置索引和完成总结。评审和分析的规程（11.13 a）写在验证计划的“验证方法”里，记录的“评审依据”引它 |
| `index`（`indexes`） | `IDX-001` | 11.15、11.16 | 软件配置索引和环境配置索引，`kind` 区分：这次发布的软件是哪些东西的哪一版，怎么重建、怎么加载。一篇随版本改，批准后打的标签就是产品基线；完成总结按它的标识和版本引用它；小节按种类各不相同 |
| `problem_report`（`problem_reports`） | `PR-001` | 11.17 | 问题报告：类别、影响对象、纠正措施；评估后决定不改的标“延后处理” |
| `sqa_record`（`sqa`） | `SQA-001` | 11.19 | 质量保证记录：过程审计、过程评审、纪要、偏离、符合性审查，小节按种类变（符合性审查是九栏）。`concerns` 是检查依据（计划、标准、里程碑、加载件、配置索引），`objectives` 指向它提供证据的目标 |
| `summary`（`summaries`） | `SAS-001` | 11.20 | 完成总结：表明符合软件审定计划的首要数据项，前七节逐节对照计划写有什么不同。一篇随版本改，批准之后提交（`submission`）；`indexes` 链软件配置索引和环境配置索引，`reports` 列审定时还没关闭的问题报告，`objectives` 指向它提供证据的目标 |
| `objective`（`objectives`） | `OBJ-001` | Annex A | 目标。种子带表 A-1 到 A-10 的 71 篇占位，不带目标的文字，见下面 |
| `milestone`（`milestones`） | `MS-001` | — | 里程碑：计划中或已取消；到了没到按指着它的准则判。见“里程碑和准则” |
| `criterion`（`criteria`） | `CRT-001` | — | 准则：属于哪个里程碑、一句话判断（`condition`）。满足与否是算出来的；可以用计划种类、组件、软件等级或证据类型限定范围 |
| `task`（`tasks`） | `TSK-001` | — | 任务：属于哪个里程碑、落在哪些数据项上、依赖哪些任务 |

没进库的两样：构管记录（11.18）和参数数据项文件（11.22）。构管记录由版本管理出，软件配置索引的“发布记录”一节是它们在库里的
索引；参数数据项是二进制。真要放进知识库的，加一个只有标题和小节的类型和一个集合就行（首页“新建集合”），完成总结就是这么
进的库。要管参数数据项的描述（结构、每个元素的属性和取值）的，给 `load` 加一个 `kind` 字段把它和可执行目标码分开，或者另开
一个类型。注意判断句的锚点按字段名共享：`criterion` 上的 `kind` 是计划种类，加载件上再叫 `kind` 就锚不上，要按它限定范围得
另起字段名、在 `criterion` 上加同名的锚点。

生命周期字段不用声明，写了 `dropped` 的那个枚举字段就是；`done` 写着哪些取值算做完，任何枚举字段都能写：需求、组件到“已批准”，问题报告到“已关闭”
（延后处理的和解决了还没关闭的不算，审定时要写进完成总结），任务到“已完成”。`dropped` 写着哪些取值算作废：
撤销的需求和组件、不采用的用例和规程、判定不成立的问题报告、撤销或取代的评审和测试结果、已退役的准则和加载件。
作废的文档不参与任何判断——撤销的需求不需要被实现，也不算未覆盖；退役的加载件不进“每个加载件都有评审记录”的分母，测试结果照样指它。
计划和标准没有作废的取值，原因见下面“修订与版本”。

测试结果和评审的判定也用 `done`：`verdict`、`result` 写着 `done: [pass]`，通过的记录算做完，组头上是它们自己的一份进展。
`fail` 是做完之后的否定结论，不是没做完；重测或复评就是再记一篇，把旧记录的生命周期标成 `superseded` 或 `withdrawn` 退出有效集合。

**修订与版本。** 库里只有此刻的状态；每一版的内容、谁在什么时候改的、改了什么，是版本管理的事，TickInk 不做也不读。
两种“取代”要分开：

| | 改了一份文档 | 多了一条记录 |
|---|---|---|
| 例子 | 计划、标准、需求改了内容 | 重测、复评、又一次审计 |
| 怎么做 | 改这一篇，历史在版本管理里 | 再记一篇，旧的标 `superseded` 或 `withdrawn` |
| 之后 | 受影响的数据项状态回到评审中，里程碑跟着回到“没到” | 新记录的结论决定进展 |

所以计划、标准、需求都**没有**“已被取代”这个取值：修订一份计划就是改这一篇，状态改回“评审中”，重新评审、重新批准；
软件审定计划出了新版本还要重新提交，把 `agreement` 改回“未提交”。“到了没到”是算出来的，这些一改，里程碑自己就回到没到。
有“取代”取值的只有记录型的类型（评审记录、测试结果）：记录本身不改，只是被新的记录取代。

**如果用版本控制。** 引擎不假设库在版本控制里，用它的话，构管过程的几件事可以照这样做，写进软件构管计划的“环境”一节
（发布的做法见上面“发布就是打标签”）：

- 基线：一个标签就是一个基线，派生自哪个基线，历史里天然有。
- 变更追溯到来源：提交说明里引用问题报告的编号。
- 变更评审：在分支上评审，合并前批准。
- 配置标识：每一篇文档的编号加上提交，就是“这一篇的哪一版”；评审记录的“受审版本”一栏写提交或标签。

变更影响哪些数据项，打开问题报告看：追溯面板里“影响对象”往下展开，低层需求、源码单元、用例、规程、结果、评审记录
一层层都在。变更评审是一篇分析记录，`target` 指向受影响的几篇，正文写影响评估。
准则的 `state` 只有 `active`/`retired` 和 `dropped: [retired]`，满足与否始终由那句判断算出来，不存进状态；退役的准则留档但不计入里程碑的检查单。

### 追溯

标准 11.21 的六条双向追溯，加上评审、目标和问题报告，都是引用字段上的一次声明。关系写一头，两头都读得出来；
判断只沿声明过的关系下。打开任何一篇，正文下面的“追溯”里就是它两头的东西，每一篇都能再展开。

| 关系（写在谁身上） | 指向 | 被指向的那一头看得到 |
|---|---|---|
| `hlr.source` | 系统需求 | 没有已批准高层需求落实的系统需求（未覆盖）；没挂来源的高层需求是派生需求（无来源） |
| `llr.source` | 高层需求 | 没有已批准低层需求细化的高层需求；没挂来源的低层需求是派生需求 |
| `code_unit.implements` | 低层需求 | 没有已完成源码单元实现的需求；没挂需求的源码是实现了没写进文档的功能 |
| `test_case.covers` | 高层需求、低层需求 | 没有已批准测试用例覆盖的需求 |
| `test_procedure.cases` | 测试用例 | 没有已批准规程的用例 |
| `test_result.procedure` | 测试规程 | 没有任何有效结果（`fail` 也算）的规程；结果的通过比例 |
| `review.target` | 两种需求、组件、源码、加载件、用例、规程、结果、计划、标准、配置索引、完成总结 | 没有任何有效评审记录的；评审的通过比例；评审人也是作者的重合提醒 |
| `review.objectives`、`test_case.objectives`、`sqa_record.objectives`、`plan.objectives`、`summary.objectives` | 目标 | 没有通过的评审 / 已批准用例 / 已关闭的质量保证记录 / 已获同意的软件审定计划 / 已提交的完成总结作为证据的目标 |
| `problem_report.affects` | 两种需求、组件、源码、用例、规程、计划、标准、配置索引、完成总结，另加系统需求 | 还有几篇问题报告没做完 |
| `problem_report.found_in` | 评审记录、测试结果、加载件、质量保证记录 | 在它里面发现的问题报告。只是来龙去脉，不下判断 |
| `criterion.milestone` | 里程碑 | 组头上写着满足了几条、几条未判，和到了没到。不写 `trace`：没有准则的里程碑不算未覆盖，但是没到 |
| `task.milestone`、`task.items` | 里程碑；十三种数据项 | 任务和做到哪了。只是归属，不下判断 |
| `task.depends` | 任务 | 阻塞和依赖成环 |
| `sqa_record.concerns` | 计划、标准、里程碑、加载件、配置索引 | 只是来龙去脉，不下判断 |
| `summary.indexes` | 配置索引 | 完成总结引用的配置索引。只是来龙去脉，不下判断；“送审”的准则看每篇都引用了软件配置索引 |
| `summary.reports` | 问题报告 | 完成总结列出的未关闭问题报告。只是来龙去脉，不下判断；“送审”的准则看每份没关闭的都被列着 |

前六条都是 `trace: derive`。“派生需求”不是一个字段：没挂来源的就是，矩阵顶上和面板里都叫“无来源”，派生理由写在正文里。

**怎么看全。** 多数集合有矩阵视图（加载件、评审记录、问题报告、质量保证记录和准则没有）：行是集合里的文档，列是上表里
指向它（或它指向的）那一类文档，格子按状态着色。`milestones` 的矩阵一行是一个里程碑、一列是一条准则，格子按条件满足不满足着色。需求集合有四个（`hlrs` 的页签是系统需求、低层需求、测试用例、评审记录）。
顶上的数点开是清单，清单下面“在表格中查看”把条件带进表格视图，之后能翻页、排序、接着筛。要一份不随库变的：设置页或
矩阵顶栏的“导出…”，选关系 `hlr.source`（或别的关系）和 CSV 或 Markdown，浏览器把表存进下载目录。

**怎么新建。** 从被评审的那一篇新建评审最省事：打开一条需求，追溯面板里“评审记录”那一组点“新建”，草稿带着
`target: [HLR-FPA-001]`。反过来在评审记录里选被评审对象，候选值是十一个类型合在一起的，按编号或标题的关键字补全；
这个字段指向好几个类型，所以它的下拉框里没有“新建…”。链上的每一环都一样：在需求里点“新建”建下一层的需求，
在用例里点“新建”建规程，在规程里点“新建”记结果，草稿都带着上游。

**独立性只提醒。** 标准说的是三种关系，库里只有第一种是自动的。第一种，评审或分析的执行人不是被评审物的作者：
`review.target` 上声明了 `independent: { by: reviewer, from: author }`，评审人和被评审那一篇的作者有一样的名字，组头上写着
“重合：几篇”。它按字面比，同一个人两种写法它认不出来，名字要统一。第二种，表里带实心圆点的目标必须独立做：目标上的
`independent` 记着哪几级要（仅 A 级、A 级和 B 级、A 到 C 级、A 到 D 级；验证过程的目标只落在前两种，质量保证的五个目标是后两种，
而且它的独立是组织上的），只给人看，安排这些目标的评审人时对着这一列，再看评审记录有没有
重合；判断句写不出“要独立的目标都由不是作者的人评过”。第三种，写低层需求测试用例的人不是按这些低层需求写代码的人，
隔着低层需求两跳，库里的提醒比不了：打开一条低层需求，追溯里覆盖它的用例和实现它的源码并排列着，比作者；或者记一篇
分析记录指向这批用例，结论写在正文里。测试用例上故意没写提醒，写一个会比错。

**变更在问题报告里。** 影响评估、纠正措施和验证记录是问题报告的小节，`affects` 指向要改的数据项，`found_in` 指向
发现它的评审、测试结果、加载件或质量保证记录（过程不符合多半是审计发现的）。评估后决定这一版不改的，状态改成“延后处理”：
它不算做完，进展里照算没做完，只是“验证完成”那一条容得下它；理由和缓解措施写在影响评估和纠正措施里，完成总结要列出它，
下一次符合性审查逐条重评。评审记录指不了问题报告（独立性提醒要求被指向的每个类型都有 `author`，问题报告的作者叫 `reporter`），
所以变更评审指向受影响的数据项，决定写回问题报告。过程里变更单另走一套记录的，加一个类型：`problem: refs of problem_report`
指回问题报告，`items: refs of [...]` 加上 `trace: affects` 指向改动的数据项，那一头就看得到“还有几篇变更没完成”。

**按等级裁剪。** 种子按 A 级、需求分两层的项目给齐了。用不上的准则不用删，把 `state` 改成 `retired`：文件留着，不再计入
里程碑的检查单。

- D 级不单独要求低层需求、派生低层需求和源码这三个目标，也不要求基于低层需求的测试、结构覆盖和对规程、结果的评审：
  退役 `CRT-004`、`CRT-006` 到 `CRT-008`、`CRT-026`、`CRT-028`、`CRT-029`、`CRT-030`、`CRT-032`、`CRT-036`、`CRT-037`。
  目标集合里删掉“最低适用等级”是 A、B、C 的 40 篇，剩 31 篇（构管那六篇、质量保证的第 2、第 5 条和审定联络的三条各级都适用）。
- B 级不要求修正条件判定覆盖：删掉“最低适用等级”是 A 级的两篇（表 A-7 的第 5、第 9 条）。C 级再不要求判定覆盖、
  和目标机兼容的评审、源码可验证：再删是 B 级的五篇（表 A-3 第 3 条，表 A-4 第 3、第 10 条，表 A-5 第 3 条，表 A-7 第 6 条）。
  验证计划“验证方法”里写的覆盖等级跟着改。
- 直接从高层需求出代码的只有一层需求，高层需求同时算低层需求：把源码单元 `implements` 的 `of` 改成 `[hlr, llr]`，
  退役 `CRT-004`、`CRT-026`、`CRT-028`、`CRT-032`，目标集合里删掉表 A-4 的第 1 到第 7 条，其余照旧。
- 要整个去掉一个类型时，删掉类型文件和集合目录，再把别的类型的 `of` 里的名字一起去掉（指向不存在的类型是警告
  `TYPE_FIELD_OF_INVALID`，`independent` 找不到字段也是警告；删掉架构组件时，`criterion` 上当锚点用的 `component` 字段也一起去掉）。
  删哪些对得上标准的哪一条，你来定。删掉一个类型时，连带删掉看它的示例准则，并把 `task` 的 `items` 里那个名字一起去掉：比如删了低层需求，`CRT-004` 就留着一条 `DOC_CONDITION_INVALID` 的警告。

**目标。** 种子带着表 A-1 到 A-10 的 71 篇占位，每篇只填表里的事实：哪张表第几条、目标的节号、所属过程、最低适用等级、
哪几级要独立验证、输出是哪份数据项。目标的文字不带（表有版权），照你手头的标准填进“目标描述”。按等级裁剪就是删掉
最低适用等级比本项目高的那些（列表按等级筛）。

`evidence` 记本项目靠什么满足这个目标：评审或分析记录、测试用例、质量保证记录，还是提交给审定方的数据项本身（软件审定计划、
完成总结）。五类文档各有 `objectives` 指向目标，目标集合的四个矩阵按它分开看；靠软件审定计划的没有矩阵（列会是全部计划，
另外四种永远是空列），看追溯视图。五条目标准则各看一份：靠记录的要有通过的评审记录，靠测试的要有已批准的用例，靠质量保证记录的
要有已关闭的质量保证记录，靠软件审定计划的要有已获同意的计划，靠完成总结的要有已提交的完成总结（`CRT-017`、`CRT-018`、
`CRT-040`、`CRT-043`、`CRT-048`，句子里的 `of evidence` 就是按它分）。不分的话，靠评审记录作证据的
目标永远过不了“都有测试用例”那一条。构管的六条也靠记录：评审软件构管计划、软件配置索引或已发布加载件的记录。质量保证的五条
靠质量保证记录自己：评审计划的过程评审、审计、检查依据指着里程碑的记录、种类是符合性审查的记录，各对着一条。审定联络的三条靠
提交的数据项自己：前两条的输出是软件审定计划，评审计划证明不了审定方同意了；第三条的输出是完成总结和软件配置索引，填完成总结。
标准自己说 Annex A 的表不该当检查单：这里记的是证据在哪，不是合规本身。

**语言。** 字段和取值的显示名中英各一份；小节和视图的名字不分语言，种子写的是中文。文档用英文写的项目，把各类型文件的
`sections` 和各集合 `collection.yaml` 里的 `name` 改成英文。

### 里程碑和准则

一个库就是一个软件产品、一次审定，所以这一套没有项目类型：里程碑不挂在项目下。里程碑是一篇文档（`milestones`），
状态只有计划中和已取消，说这一篇还做不做：“已取消”算作废。到了没到不用人标，按指着它的准则判。

一条准则回答“这个里程碑到了没有”，各是一篇文档（`criteria`）：`milestone` 指向它属于的里程碑，`condition` 是一句话：

```
all <类型> [of <锚点>] [where <字段> in <取值,…> and] [if] <P>
any <类型> [of <锚点>] [where <字段> in <取值,…> and] [if] <P>
```

这句话说的是：查某个类型的文档，要求它们各自的取值、引用满足什么。满足与否由界面算，不存进文件。

- **查哪个类型**：`all` 是这个类型的每一篇都满足才满足，`any` 是至少一篇满足就满足。作废的文档不查，不用满足，也不进分母。
- **`of <锚点>`**：按归属限定，只看同名归属字段和这一篇的锚点同值的文档；不写是全库。
- **`where <字段> in <取值,…> and`**：只看其中一部分，见下面“只看其中一部分”。
- **`if`**：一篇都没有时算满足。不写时一篇都没有是未判（`any` 是不满足），所以刚建库时示例准则全是未判，不会一上来就“满足”；
  四个 `any`（至少有一个加载件已发布、至少有一个鲁棒性测试用例、至少有一条在目标机上执行的规程、至少有一篇已关闭的符合性
  审查记录）是不满足。
- **`<P>` 的三种形状**：

```yaml
condition: all hlr state in approved                                      # 每篇高层需求的状态都在“已批准”里
condition: all code_unit has implements                                   # 每个源码单元都指向至少一条低层需求
condition: all sysreq has hlr.source where state in approved              # 每条系统需求都有高层需求在“来源”里指向它，那条需求还得是已批准
condition: all test_case has test_procedure.cases where state in approved # 每个用例都有规程在“测试用例”里指向它，那条规程还得是已批准
condition: any load state in released                                     # 至少有一个加载件已发布
condition: any sqa_record where kind in conformity and state in closed    # 只看种类是“符合性审查”的质量保证记录，其中至少一篇已关闭
condition: all problem_report state in closed,deferred                    # 每份问题报告的状态在“已关闭”或“延后处理”里；几个取值用逗号隔开，不加空格
condition: all summary has indexes where kind in sci                      # 每份完成总结的“配置索引”至少连着一条，对面那一篇的种类还得是软件配置索引
```

  第一种看这一篇自己的枚举字段：没值、出了取值表都读不出一个取值，不满足。后两种看的是**有没有有效地连上**：`has <字段>` 是这一篇的
  引用字段至少连着一条，`has <类型>.<字段>` 是至少有一篇那个类型的文档通过它的引用字段指过来。`where` 再要求对面那一篇的某个
  字段取在某些值里。有效链接是解析得到、对面不作废：断链、撞号、类型不符都不算。`where` 只能写一个字段；没有“每条链接都”
  和“一条都没有”的写法。

同一条关系两个方向各是一句：`all code_unit has implements` 是“没有实现了却没写进需求的源码”，反过来
`all llr has code_unit.implements where state in done` 是“每条低层需求都有已完成的源码单元实现”，示例没带后一句，想要就自己加一篇准则。

**限定范围。** 不写范围时一句话看全库。类型后面写 `of <锚点>`，就只看归属字段和这一篇的锚点字段同值的文档：

```yaml
condition: all task of milestone state in done     # 和这一篇的 milestone 同值的任务里，没有没做完的
condition: all task of milestone if state in done  # 同上；这个里程碑下还没有任务时算满足
condition: all llr of component state in approved  # 和这一篇的 component 同值的低层需求里，没有没批准的
condition: all plan of kind agreement in agreed    # 和这一篇的 kind 同种的计划里，每一篇都已获审定方同意
condition: all objective of evidence has review.objectives where result in pass  # 只看证据类型和这一篇同值的目标，每一个都有通过的评审记录
```

**只看其中一部分。** 主语后面写 `where <枚举字段> in <取值,…> and`，只查这个类型的文档里字段取在这些值里的，其余的不查、
也不进分母（没值的也不算）：

```yaml
condition: all problem_report where category in process and has affects  # 过程不符合的问题报告都写明了影响对象；其余类别的不查
condition: all problem_report where state in open,in_progress,resolved,deferred and has summary.reports  # 审定时还没关闭的问题报告，每一份都有完成总结列着它
```

它表达的是筛选，不是归属，也不看这一篇自己的字段。一段只筛一个枚举字段（布尔、字符串筛不了），`and` 后面还是原来的三种形状；筛完一篇都不剩
按空集算（`all` 未判、`any` 不满足、写了 `if` 满足）。它和 `has` 后面的 `where` 不是一回事：那个看对面那一篇，这个看查的
这一篇自己。

它表达的是归属，不是图上的路径。锚点只能是准则这个类型里的单个引用字段或枚举字段；被查的类型上要有一个**同名**的字段
（引用对引用或引用列表，枚举对枚举），而且两头要连得上：引用的两头指向同一个类型，枚举的两头有相同的取值。所以第一例要求
`criterion` 和 `task` 都有 `milestone`。`criterion` 上能当锚点的有五个字段：`milestone`（必填）、`component`（指向架构组件）、
`kind`、`level` 和 `evidence`（枚举），后四个都可选，只有写了那个锚点的准则才填；被查的那一头要有同名的字段，比如低层需求、
源码单元有 `component`，计划有 `kind`，架构组件有 `level`，目标有 `evidence`。按组件、按软件等级分头进行的项目，同一个
里程碑对不同组件各写一条准则，各填自己的组件。写错了是判不了，不会退回全库：锚点和被查的类型的同名字段连不上是警告
`DOC_CONDITION_INVALID`（原因 `scope`）；这一篇没填锚点、锚点指向的文档不存在，是未判。归属引用断链的任务（`milestone` 写了个
不存在的编号）不属于任何里程碑，想兜住就另写一句全库的 `all task has milestone`。

**对不上类型声明。** 句子切得开，可是它说的类型、字段、取值在库里对不上，是警告 `DOC_CONDITION_INVALID`，这一条判不了，
不说成不满足：类型或字段不存在、字段的种类不对（`target`）、取值不在取值表里（`values`）、`has <类型>.<字段>` 的那条引用
不指向被查的类型（`relation`）、锚点连不上（`scope`）。改对它多半要到别的类型文件里去，所以不挡保存。

**怎么写。** 属性面板里是级联下拉：查哪个类型、全部还是任一、范围和空集一行，形状、字段或关系、取值一行。候选由界面按类型声明推出来
（只列启用了 `trace/v1` 的类型，范围按准则这个类型能用的锚点给），改了上游一项，下游跟着换成还配得上的第一项；取值默认勾上字段上 `done`
声明的那些。不写 `condition` 的准则由人判，算未判。形状写错了是文档错误（`DOC_FIELD_INVALID`），存不进去。一个类型至多一个
`judgment` 字段，多了报类型警告且整类不下判断。

打开一个里程碑，追溯面板里“准则”那一组的组头上写着“满足 N/M”和“未判 n”：M 是有结论的准则数，未判的不进分母。
组头另判**到了没到**：指着它的准则里不作废的全部满足、而且至少一条才是到了（“到了：指着它的准则都满足”），其余是没到，
并说原因——一篇都没有、几篇不满足、几篇未判（“没到：2 篇准则不满足、1 篇准则未判”）。没到的徽章旁边有
“在表格中查看全部”，落到这个集合里所有没到的里程碑。里程碑的表格和卡片上也有“到了 / 没到”的徽章；想直接看没到的，
地址栏加 `unreached.criterion.milestone=1`；想看判断不满足的准则，`criteria` 上加 `unmet.criterion=1`（判不了的不算）。
准则全部满足就是到了，不用再把状态改成别的。
每一行准则带“满足 / 不满足 / 未判”的徽章，悬停时说查了几篇、几篇不满足。`milestones` 集合的矩阵视图一行是一个里程碑、一列是一条准则，
格子按这三种结论着色，顶上的“不满足”点开是清单，清单下面能“在表格中查看”。

准则自己也有生命周期：把 `state` 改成 `retired` 就退役了，文件留着、计算出的判断仍可查看，但不再计入组头的满足数和“不满足”清单；
全部准则都退役时组头显示“未判”，不是“全部满足”。`CRT-013` 用的是 `all test_result verdict in pass`：重测时把旧的失败结果
标成已被取代，它们退出有效集合，新结果通过后准则才满足。

种子带了八个示例里程碑（`MS-001` 到 `MS-008`）、四十九条示例准则（`CRT-001` 到 `CRT-049`）和七十一篇示例目标
（`OBJ-001` 到 `OBJ-071`），每篇正文第一行都写着“这是种子给的起点”：按本项目的情况增删、改写，不要就删掉。
`criterion.milestone` 故意不写 `trace: derive`：没有准则的里程碑不是“未覆盖”。八个里程碑各卡一道门：

| 里程碑 | 卡的是什么 | 准则 |
|---|---|---|
| `MS-001` 计划获同意 | 进入开发 | 7 条：计划、标准已批准并有通过的评审，审定计划获审定方同意，靠审定计划作证据的目标都有已获同意的审定计划，名下的工作已完成 |
| `MS-002` 高层需求基线 | 进入设计 | 3 条：高层需求已批准、都有通过的评审记录，每条系统需求都有已批准的高层需求落实 |
| `MS-003` 低层需求与架构基线 | 进入编码 | 5 条：低层需求、架构组件已批准、都有通过的评审记录，每条高层需求都有已批准的低层需求细化 |
| `MS-004` 源码完成 | 进入集成 | 4 条：源码都写完、都挂了需求和组件、都有通过的评审记录 |
| `MS-005` 集成完成 | 开始在目标机上测试 | 2 条：至少有一个加载件已发布，每个加载件都有通过的评审或分析记录 |
| `MS-006` 验证完成 | 进入符合性审查 | 14 条：每条高层、低层需求都有已批准的用例覆盖，用例、规程都批准，规程都执行过、结果都通过，用例、规程、结果都有通过的评审记录，至少有鲁棒性用例和在目标机上执行的规程，问题报告都关闭或延后处理 |
| `MS-007` 符合性审查 | 送审（写完成总结） | 8 条：质量保证记录都关闭，靠记录的目标都有通过的评审记录，靠测试的目标都有已批准的用例，靠质量保证记录的目标都有已关闭的质量保证记录，配置索引已批准、都有通过的评审记录，每个里程碑都有已关闭的质量保证记录核对过，至少有一篇已关闭的符合性审查记录 |
| `MS-008` 送审 | 审定方做符合性判定（库外） | 6 条：完成总结已批准、都有通过的评审记录、都引用了软件配置索引、都已提交，靠完成总结的目标都有已提交的完成总结，每份没关闭的问题报告都列在完成总结里 |

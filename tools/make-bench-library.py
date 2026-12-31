#!/usr/bin/env python3
"""生成一个用于性能核对的 TickInk 知识库（只用标准库）。

用法：
    python tools/make-bench-library.py --path /tmp/tickink-10k --docs 10000 --folders 20

生成的文件和种子一致：task、milestone、project 三个类型，tasks、milestones、projects 三个集合，
类型文件写新格式（semantics: trace/v1，判断是 type: string 加 judgment: true）。另有照 seed-do178c 的 criterion 写的类型和 criteria 集合：
若干条准则各指着一个小节里程碑，判断句是 all / any task of milestone state in done，判断求值、到了没到和编号集筛选才有负载可量。
任务分在若干子文件夹里，state / priority / due / assignee / tags / milestone / depends / project
按比例分配，留出 2% 没有 state 的文档，让看板的“其他”一栏有内容。
每篇任务的正文里有 2～5 个跨文档的 Markdown 链接：多数按编号写（T-00042.md 这种），
一成带相对路径，半成指向不存在的编号，正文链接的边、断链和按路径解析都有负载。已有文件不覆盖；重复运行会跳过它们。

生成之后先把文件读一遍预热（Windows 上第一次读刚写出来的文件会被杀毒软件逐个扫描），再量冷启动：
    python -c "import pathlib,sys; [p.read_bytes() for p in pathlib.Path(sys.argv[1]).rglob('*.md')]" <path>
"""

from __future__ import annotations

import argparse
import hashlib
import sys
from pathlib import Path

TYPE_YAML = """\
# 性能核对用的任务类型，字段和 plugins/tracker/seed/types/task.yaml 一致，这里先写新格式（带 semantics 声明）。
label: { zh-CN: 任务, en: Task }
semantics: trace/v1
sections: [描述, 验收标准, 工作记录]
fields:
  title:
    type: string
    required: true
    label: { zh-CN: 标题, en: Title }
    placeholder: { zh-CN: 无标题, en: Untitled }
    focus: true
  state:
    type: enum
    values: [todo, doing, done]
    default: todo
    done: [done]
    label: { zh-CN: 状态, en: State }
  priority:
    type: enum
    values: [low, medium, high, urgent]
    default: medium
    label: { zh-CN: 优先级, en: Priority }
  due: { type: date, deadline: true, label: { zh-CN: 截止日期, en: Due date } }
  assignee: { type: strings, label: { zh-CN: 负责人, en: Assignee } }
  project:
    type: ref
    of: project
    label: { zh-CN: 项目, en: Project }
  milestone:
    type: ref
    of: milestone
    label: { zh-CN: 里程碑, en: Milestone }
  depends:
    type: refs
    of: task
    trace: depends
    label: { zh-CN: 依赖, en: Depends on }
  created: { type: datetime, managed: created, label: { zh-CN: 创建时间, en: Created } }
"""

MILESTONE_TYPE_YAML = """\
# 性能核对用的里程碑类型，字段和 plugins/tracker/seed/types/milestone.yaml 一致。
label: { zh-CN: 里程碑, en: Milestone }
semantics: trace/v1
fields:
  title:
    type: string
    required: true
    label: { zh-CN: 标题, en: Title }
    placeholder: { zh-CN: 无标题, en: Untitled }
    focus: true
    ask: true
  due:
    type: date
    deadline: true
    label: { zh-CN: 目标日期, en: Target date }
    ask: true
  project:
    type: ref
    of: project
    label: { zh-CN: 项目, en: Project }
  created: { type: datetime, managed: created, label: { zh-CN: 创建时间, en: Created } }
"""

PROJECT_TYPE_YAML = """\
# 性能核对用的项目类型，字段和 plugins/tracker/seed/types/project.yaml 一致（省略了枚举的 labels 和注释）。
label: { zh-CN: 项目, en: Project }
semantics: trace/v1
sections: [目标, 范围, 交付物, 风险与决策, 复盘]
fields:
  title:
    type: string
    required: true
    label: { zh-CN: 标题, en: Title }
    focus: true
    ask: true
  state:
    type: enum
    values: [planned, active, paused, completed]
    default: planned
    done: [completed]
    label: { zh-CN: 状态, en: State }
  owner: { type: strings, label: { zh-CN: 负责人, en: Owner } }
  start: { type: date, label: { zh-CN: 开始日期, en: Start date } }
  due: { type: date, deadline: true, label: { zh-CN: 目标日期, en: Target date } }
  health:
    type: enum
    values: [on_track, at_risk, off_track]
    label: { zh-CN: 健康度, en: Health }
  created: { type: datetime, managed: created, label: { zh-CN: 创建时间, en: Created } }
"""

# 判断句是语义里最贵的一条路（每句话按锚点扫一遍任务），基准库里要有足够多的准则可量。
# 写法照 seed-do178c 的 criterion：判断字段是新格式（type: string 加 judgment: true），锚点字段带着 kind、level 两个，
# 文档都不填。种子里还有指向架构组件的 component 和按证据类型的 evidence 两个锚点，基准库没有那两个类型，不带。
CRITERION_TYPE_YAML = """\
# 性能核对用的准则类型：判断句指向任务，准则挂在里程碑上。
label: { zh-CN: 准则, en: Criterion }
semantics: trace/v1
sections: [说明]
fields:
  title:
    type: string
    required: true
    label: { zh-CN: 标题, en: Title }
  state:
    type: enum
    values: [active, retired]
    default: active
    dropped: [retired]
    label: { zh-CN: 状态, en: Status }
  condition:
    type: string
    judgment: true
    label: { zh-CN: 判断, en: Judgment }
  milestone:
    type: ref
    of: milestone
    required: true
    label: { zh-CN: 里程碑, en: Milestone }
  kind:
    type: enum
    values: [psac, sdp, svp, scm, sqa]
    label: { zh-CN: 计划种类, en: Plan kind }
  level:
    type: enum
    values: [a, b, c, d]
    label: { zh-CN: 软件等级, en: Software level }
"""

CRITERION_COLLECTION_YAML = """\
# 性能核对用的准则集合：每条准则用 milestone 指向一个里程碑。
type: criterion
idPrefix: CRT
idWidth: 4
defaultView: list
views:
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, state, milestone, condition]
    sort: { by: id, dir: asc }
  - view: trace
    id: trace
    name: { zh-CN: 追溯, en: Trace }
    show: [milestone, condition]
    sort: { by: id, dir: asc }
"""

MILESTONE_COLLECTION_YAML = """\
# 性能核对用的里程碑集合，和 plugins/tracker/seed/milestones/collection.yaml 一致。
type: milestone
idPrefix: M
defaultView: list
views:
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, due, project, tags]
    sort: { by: due, dir: asc }
"""

PROJECT_COLLECTION_YAML = """\
# 性能核对用的项目集合，和 plugins/tracker/seed/projects/collection.yaml 一致（省略了注释）。
type: project
idPrefix: P
defaultView: list
views:
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, state, health, owner, start, due, tags]
    sort: { by: id, dir: desc }
  - view: kanban
    id: board
    name: { zh-CN: 看板, en: Board }
    groupBy: state
    order: [planned, active, paused, completed]
    colors: { planned: neutral, active: accent, paused: warn, completed: ok }
    show: [health, owner, due]
    sort: { by: id, dir: desc }
  - view: tree
    id: tree
    name: { zh-CN: 树, en: Tree }
    show: [state, health]
    sort: { by: id, dir: asc }
  - view: trace
    id: trace
    name: { zh-CN: 追溯, en: Trace }
    show: [state, health]
    sort: { by: id, dir: asc }
"""

COLLECTION_YAML = """\
# 性能核对用的集合，带表格、两个看板（按状态、按里程碑）和树四个视图。
type: task
idPrefix: T
defaultView: list
views:
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, state, priority, due, project, milestone, tags]
    sort: { by: id, dir: desc }
  - view: kanban
    id: board
    name: { zh-CN: 看板, en: Board }
    groupBy: state
    order: [todo, doing, done]
    colors: { todo: neutral, doing: warn, done: ok }
    show: [priority, due, assignee, milestone]
    sort: { by: priority, dir: desc }
  - view: kanban
    id: by-milestone
    name: { zh-CN: 按里程碑, en: By milestone }
    groupBy: milestone
    show: [state, priority, due]
    sort: { by: priority, dir: desc }
  - view: tree
    id: tree
    name: { zh-CN: 树, en: Tree }
    show: [state, priority]
    sort: { by: id, dir: asc }
"""

STATES = ("todo", "doing", "done")
PRIORITIES = ("low", "medium", "high", "urgent")
ASSIGNEES = ("alice", "bob", "carol", "dave", "")
MILESTONES = 12
PROJECTS = 12
PROJECT_STATES = ("planned", "active", "paused", "completed")
PROJECT_HEALTH = ("on_track", "at_risk", "off_track")
CRITERION_STATES = ("active", "retired")
# 判断句的几种写法：按锚点扫任务的 all 和 any，带 where 的，还有一句全库范围的。同一句话只解析、扫描一遍，
# 所以句子越分散，解析和分桶的负载越真。
CONDITIONS = (
    "all task of milestone state in done",
    "any task of milestone state in done",
    "all task of milestone has milestone where state in done",
    "any task of milestone has milestone where state in doing",
    "all task state in done",
)


def body_links(seed: str, count: int, docs: int, folders: int | None) -> str:
    """正文里跨文档的 Markdown 链接，写成一行。目标按种子的哈希挑，稳定、可重现。

    folders 给了（任务在子文件夹里）时约一成写成带相对路径的地址，走到集合根再进别的集合：按路径找文档的那条路
    也要有负载。半成指向不存在的编号，正文断链要有东西可量。
    """
    digest = hashlib.sha256(f"tickink-bench-links-{seed}".encode("utf-8")).digest()
    links = []
    for i in range(count):
        kind = digest[i + 20] % 3
        if kind == 0 or (kind == 2 and docs == 0):
            label, target = "里程碑", f"M-{digest[i + 16] % MILESTONES + 1:04d}.md"
        elif kind == 1:
            label, target = "项目", f"P-{digest[i + 16] % PROJECTS + 1:04d}.md"
        else:
            label, target = "任务", f"T-{digest[i + 16] % docs + 1:05d}.md"
        if digest[i + 8] % 20 == 0:
            label, target = "没有的", f"T-{docs + 100 + digest[i + 16] % 1000:05d}.md"
        elif folders is not None and kind != 2 and digest[i + 8] % 10 == 0:
            directory = {"里程碑": "milestones", "项目": "projects"}[label]
            target = f"../../{directory}/{target}"
        links.append(f"[{label} {target.rsplit('/', 1)[-1][:-3]}]({target})")
    return "、".join(links)


def project_text(number: int) -> str:
    """生成一篇项目，字段分布稳定、可重现。"""
    digest = hashlib.sha256(f"tickink-bench-project-{number}".encode("utf-8")).digest()
    state = PROJECT_STATES[digest[0] % len(PROJECT_STATES)]
    owner = ASSIGNEES[digest[1] % 4]
    # 一半项目判断过健康度：它是没有默认值的枚举，设置过的和没设置的都要有。
    health = PROJECT_HEALTH[digest[2] % len(PROJECT_HEALTH)] if digest[3] % 2 == 0 else None
    month = digest[4] % 12 + 1

    lines = [
        "---",
        "type: project",
        f"title: 性能核对项目 {number:04d}",
        f"state: {state}",
        f"owner: [{owner}]",
        f"start: 2026-{month:02d}-01",
        f"due: 2027-{month:02d}-28",
    ]
    if health:
        lines.append(f"health: {health}")
    lines += ["---", "## 目标", "", "这是一篇用于性能核对的项目，内容重复但合法。" * 3, ""]
    return "\n".join(lines) + "\n"


def criterion_text(number: int) -> str:
    """生成一条准则：挂在一个里程碑上，判断句按种子的哈希从几种写法里挑；一成退役，作废的准则要有得可排除。"""
    digest = hashlib.sha256(f"tickink-bench-criterion-{number}".encode("utf-8")).digest()
    state = "retired" if digest[0] % 10 == 0 else "active"
    condition = CONDITIONS[digest[1] % len(CONDITIONS)]
    milestone = f"M-{digest[2] % MILESTONES + 1:04d}"
    lines = [
        "---",
        "type: criterion",
        f"title: 性能核对准则 {number:04d}",
        f"state: {state}",
        f"condition: {condition}",
        f"milestone: {milestone}",
        "---",
        "## 说明",
        "",
        "这是一条用于性能核对的准则，内容重复但合法。" * 2,
        "",
    ]
    return "\n".join(lines) + "\n"


def document_text(number: int, index: int, folders: int, docs: int) -> str:
    """生成一篇约 600 字节的任务，字段分布稳定、可重现。"""
    digest = hashlib.sha256(f"tickink-bench-{index}".encode("utf-8")).digest()
    folder = f"g{index % max(folders, 1):03d}" if folders > 0 else ""
    # 2% 没有 state，让看板的“其他”一栏有内容。
    has_state = digest[0] % 50 != 0
    state = STATES[digest[1] % len(STATES)] if has_state else None
    priority = PRIORITIES[digest[2] % len(PRIORITIES)]
    # 两成任务有两个人：字符串列表既有单项也有多项，聚合和筛选两条路都走到。
    assignees = [ASSIGNEES[digest[3] % len(ASSIGNEES)]]
    if digest[10] % 5 == 0:
        assignees.append(ASSIGNEES[digest[11] % 4])
    assignees = sorted({name for name in assignees if name})
    month = digest[4] % 12 + 1
    day = digest[5] % 28 + 1
    # 让 tags 有时为空、有时多个，覆盖筛选和 facets。
    tag_count = digest[6] % 4
    tags = [f"tag-{index % 17:02d}", f"team-{digest[7] % 5}"] if tag_count >= 2 else (["tag-%02d" % (index % 17)] if tag_count == 1 else [])
    # 七成任务挂里程碑，一成依赖下一篇：单个引用字段和引用列表都要有东西可查。
    milestone = f"M-{digest[8] % MILESTONES + 1:04d}" if digest[9] % 10 < 7 else None
    depends = [f"T-{index + 2:05d}"] if digest[9] % 10 == 0 and index + 1 < docs else []
    # 七成任务挂项目：项目是单个引用字段，聚合、筛选和“被引用”面板都要有东西可量。
    project = f"P-{digest[14] % PROJECTS + 1:04d}" if digest[15] % 10 < 7 else None

    lines = ["---", "type: task", f"title: 性能核对任务 {number:05d}"]
    if state is not None:
        lines.append(f"state: {state}")
    lines.append(f"priority: {priority}")
    lines.append(f"due: 2026-{month:02d}-{day:02d}")
    if assignees:
        lines.append("assignee: [" + ", ".join(assignees) + "]")
    if project:
        lines.append(f"project: {project}")
    if milestone:
        lines.append(f"milestone: {milestone}")
    if depends:
        lines.append("depends: [" + ", ".join(depends) + "]")
    if tags:
        lines.append("tags: [" + ", ".join(tags) + "]")
    lines.append("---")
    # 和种子一样：描述、验收标准和工作记录都是类型声明的小节，正文里各带一个二级标题。
    lines.append("## 描述")
    lines.append("")
    lines.append("这是一篇用于性能核对的文档，内容重复但合法。" * 3)
    lines.append("")
    lines.append("## 验收标准")
    lines.append("")
    lines.append("- [ ] 读取、筛选、排序都在目标时间内完成。")
    lines.append("")
    lines.append("## 工作记录")
    lines.append("")
    lines.append(f"- 2026-{month:02d}-{day:02d}：按种子的类型生成了这篇文档。")
    lines.append("- 下一步：按同一组条件再量一轮。")
    lines.append("")
    # 正文链接是第三种边：每篇 2～5 个，任务在子文件夹里，所以带路径的要走到集合根。
    lines.append("- 相关：" + body_links(f"task-{index}", 2 + digest[16] % 4, docs, folders if folders > 0 else None))
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description="生成 TickInk 性能核对用的知识库")
    parser.add_argument("--path", required=True, type=Path, help="目标知识库目录")
    parser.add_argument("--docs", type=int, default=10000, help="文档数（默认 10000）")
    parser.add_argument("--folders", type=int, default=20, help="子文件夹数（默认 20）")
    parser.add_argument("--criteria", type=int, default=200, help="准则数（默认 200）")
    args = parser.parse_args()

    if args.docs < 1:
        parser.error("--docs must be at least 1")
    if args.folders < 0:
        parser.error("--folders must not be negative")
    if args.criteria < 0:
        parser.error("--criteria must not be negative")

    root: Path = args.path
    (root / "types").mkdir(parents=True, exist_ok=True)
    (root / "tasks").mkdir(parents=True, exist_ok=True)
    (root / "milestones").mkdir(parents=True, exist_ok=True)
    (root / "projects").mkdir(parents=True, exist_ok=True)
    (root / "criteria").mkdir(parents=True, exist_ok=True)
    for relative, content in (
        ("types/task.yaml", TYPE_YAML),
        ("types/milestone.yaml", MILESTONE_TYPE_YAML),
        ("types/project.yaml", PROJECT_TYPE_YAML),
        ("types/criterion.yaml", CRITERION_TYPE_YAML),
        ("tasks/collection.yaml", COLLECTION_YAML),
        ("milestones/collection.yaml", MILESTONE_COLLECTION_YAML),
        ("projects/collection.yaml", PROJECT_COLLECTION_YAML),
        ("criteria/collection.yaml", CRITERION_COLLECTION_YAML),
    ):
        target = root / relative
        if not target.exists():
            target.write_text(content, encoding="utf-8")

    for index in range(MILESTONES):
        target = root / "milestones" / f"M-{index + 1:04d}.md"
        if target.exists():
            continue
        due = f"due: 2027-{index % 12 + 1:02d}-28\n" if index % 2 == 0 else ""
        project = f"project: P-{index % PROJECTS + 1:04d}\n" if index % 4 != 3 else ""
        target.write_text(
            f"---\ntitle: 性能核对里程碑 {index + 1:02d}\n{due}{project}---\n\n一组任务的目标。\n",
            encoding="utf-8",
            newline="\n",
        )

    for number in range(1, PROJECTS + 1):
        target = root / "projects" / f"P-{number:04d}.md"
        if target.exists():
            continue
        target.write_text(project_text(number), encoding="utf-8", newline="\n")

    for number in range(1, args.criteria + 1):
        target = root / "criteria" / f"CRT-{number:04d}.md"
        if target.exists():
            continue
        target.write_text(criterion_text(number), encoding="utf-8", newline="\n")

    written = 0
    for index in range(args.docs):
        number = index + 1
        folder = f"g{index % max(args.folders, 1):03d}" if args.folders > 0 else ""
        relative = Path("tasks") / folder / f"T-{number:05d}.md"
        target = root / relative
        if target.exists():
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(
            document_text(number, index, args.folders, args.docs), encoding="utf-8", newline="\n"
        )
        written += 1
        if (index + 1) % 2000 == 0:
            print(f"  {index + 1}/{args.docs}", file=sys.stderr)

    print(
        f"library at {root}: {written} written, {args.docs} tasks, {MILESTONES} milestones, "
        f"{PROJECTS} projects, {args.criteria} criteria, {args.folders} folders"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""生成一个用于性能核对的 TickInk 知识库（只用标准库）。

用法：
    python tools/make-bench-library.py --path /tmp/tickink-10k --docs 10000 --folders 20

生成的文件和种子一致：task 和 milestone 两个类型，tasks 和 milestones 两个集合，任务分在若干子文件夹里。
state / priority / due / assignee / tags / milestone / depends 按比例分配，留出 2% 没有 state 的文档，
让看板的“其他”一栏有内容。已有文件不覆盖；重复运行会跳过它们。

生成之后先跑一次 `tickink check <path>` 预热（Windows 上第一次读刚写出来的文件
会被杀毒软件逐个扫描），再量冷启动。
"""

from __future__ import annotations

import argparse
import hashlib
import sys
from pathlib import Path

TYPE_YAML = """\
# 性能核对用的任务类型，和 plugins/tasks/seed/types/task.yaml 一致。
label: { zh-CN: 任务, en: Task }
sections: [描述, 验收标准]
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
    label: { zh-CN: 状态, en: State }
  priority:
    type: enum
    values: [low, medium, high, urgent]
    default: medium
    label: { zh-CN: 优先级, en: Priority }
  due: { type: date, label: { zh-CN: 截止日期, en: Due date } }
  assignee: { type: strings, label: { zh-CN: 负责人, en: Assignee } }
  milestone:
    type: ref
    of: milestone
    label: { zh-CN: 里程碑, en: Milestone }
  depends:
    type: refs
    of: task
    label: { zh-CN: 依赖, en: Depends on }
  created: { type: datetime, managed: created, label: { zh-CN: 创建时间, en: Created } }
"""

MILESTONE_TYPE_YAML = """\
# 性能核对用的里程碑类型，和 plugins/tasks/seed/types/milestone.yaml 一致。
label: { zh-CN: 里程碑, en: Milestone }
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
    label: { zh-CN: 目标日期, en: Target date }
    ask: true
  created: { type: datetime, managed: created, label: { zh-CN: 创建时间, en: Created } }
"""

MILESTONE_COLLECTION_YAML = """\
# 性能核对用的里程碑集合，和 plugins/tasks/seed/milestones/collection.yaml 一致。
type: milestone
idPrefix: M
defaultView: list
views:
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, due, tags]
    sort: { by: due, dir: asc }
"""

COLLECTION_YAML = """\
# 性能核对用的集合，带表格和看板两个视图。
type: task
idPrefix: T
defaultView: list
views:
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, state, priority, due, milestone, tags]
    sort: { by: id, dir: desc }
  - view: kanban
    id: board
    name: { zh-CN: 看板, en: Board }
    groupBy: state
    order: [todo, doing, done]
    colors: { todo: neutral, doing: warn, done: ok }
    show: [priority, due, assignee, milestone]
"""

STATES = ("todo", "doing", "done")
PRIORITIES = ("low", "medium", "high", "urgent")
ASSIGNEES = ("alice", "bob", "carol", "dave", "")
MILESTONES = 12


def document_text(number: int, index: int, folders: int, docs: int) -> str:
    """生成一篇约 700 字节的任务，字段分布稳定、可重现。"""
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

    lines = ["---", "type: task", f"title: 性能核对任务 {number:05d}"]
    if state is not None:
        lines.append(f"state: {state}")
    lines.append(f"priority: {priority}")
    lines.append(f"due: 2026-{month:02d}-{day:02d}")
    if assignees:
        lines.append("assignee: [" + ", ".join(assignees) + "]")
    if milestone:
        lines.append(f"milestone: {milestone}")
    if depends:
        lines.append("depends: [" + ", ".join(depends) + "]")
    if tags:
        lines.append("tags: [" + ", ".join(tags) + "]")
    lines.append("---")
    # 和种子一样：描述和验收标准都是类型声明的小节，正文里各带一个二级标题。
    lines.append("## 描述")
    lines.append("")
    lines.append("这是一篇用于性能核对的文档，内容重复但合法。" * 3)
    lines.append("")
    lines.append("## 验收标准")
    lines.append("")
    lines.append("- [ ] 读取、筛选、排序都在目标时间内完成。")
    return "\n".join(lines) + "\n"


def main() -> int:
    parser = argparse.ArgumentParser(description="生成 TickInk 性能核对用的知识库")
    parser.add_argument("--path", required=True, type=Path, help="目标知识库目录")
    parser.add_argument("--docs", type=int, default=10000, help="文档数（默认 10000）")
    parser.add_argument("--folders", type=int, default=20, help="子文件夹数（默认 20）")
    args = parser.parse_args()

    if args.docs < 1:
        parser.error("--docs must be at least 1")
    if args.folders < 0:
        parser.error("--folders must not be negative")

    root: Path = args.path
    (root / "types").mkdir(parents=True, exist_ok=True)
    (root / "tasks").mkdir(parents=True, exist_ok=True)
    (root / "milestones").mkdir(parents=True, exist_ok=True)
    for relative, content in (
        ("types/task.yaml", TYPE_YAML),
        ("types/milestone.yaml", MILESTONE_TYPE_YAML),
        ("tasks/collection.yaml", COLLECTION_YAML),
        ("milestones/collection.yaml", MILESTONE_COLLECTION_YAML),
    ):
        target = root / relative
        if not target.exists():
            target.write_text(content, encoding="utf-8")

    for index in range(MILESTONES):
        target = root / "milestones" / f"M-{index + 1:04d}.md"
        if target.exists():
            continue
        due = f"due: 2027-{index % 12 + 1:02d}-28\n" if index % 2 == 0 else ""
        target.write_text(
            f"---\ntitle: 性能核对里程碑 {index + 1:02d}\n{due}---\n\n一组任务的目标。\n",
            encoding="utf-8",
            newline="\n",
        )

    written = 0
    for index in range(args.docs):
        number = index + 1
        folder = f"g{index % max(args.folders, 1):03d}" if args.folders > 0 else ""
        relative = Path("tasks") / folder / f"T-{number:05d}.md"
        target = root / relative
        if target.exists():
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(document_text(number, index, args.folders, args.docs), encoding="utf-8", newline="\n")
        written += 1
        if (index + 1) % 2000 == 0:
            print(f"  {index + 1}/{args.docs}", file=sys.stderr)

    print(f"library at {root}: {written} written, {args.docs} tasks, {MILESTONES} milestones, {args.folders} folders")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

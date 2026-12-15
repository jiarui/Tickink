#include "support/temp_dir.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "tickink/platform/file.hpp"
#include "tickink/platform/path.hpp"

namespace tickink::test {

const char* const kTaskType = R"yaml(label: { zh-CN: 任务, en: Task }
bodyTemplate: |
  ## 描述
sections: [描述, 验收标准]
fields:
  title:
    type: string
    required: true
    ask: true
    focus: true
    placeholder: { zh-CN: 无标题, en: Untitled }
    label: { zh-CN: 标题, en: Title }
  state:
    type: enum
    values: [todo, doing, done]
    default: todo
    labels:
      todo: { zh-CN: 待办, en: To do }
      doing: { zh-CN: 进行中, en: In progress }
      done: { zh-CN: 已完成, en: Done }
  priority:
    type: enum
    values: [low, medium, high, urgent]
    default: medium
  due:
    type: date
  assignee:
    type: string
  parent:
    type: ref
    of: task
  depends:
    type: refs
    of: task
  estimate:
    type: number
  flagged:
    type: boolean
  created: { type: datetime, managed: created }
  updated: { type: datetime, managed: updated }
)yaml";

const char* const kTasksCollection = R"yaml(type: task
idPrefix: T
defaultView: list
views:
  - view: table
    id: list
    name: { zh-CN: 列表, en: List }
    columns: [id, title, state, priority, due, tags]
    sort: { by: updated, dir: desc }
  - view: kanban
    id: board
    groupBy: state
    order: [todo, doing, done, null]
)yaml";

namespace {

std::atomic<unsigned> g_counter{0};

}  // namespace

TempDir::TempDir()
    // 名字里有时间戳和计数，并行的测试之间不会撞。
    : path(std::filesystem::temp_directory_path() / "tickink-tests" /
           (std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
            std::to_string(++g_counter))) {
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
}

TempDir::~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

std::filesystem::path TempDir::file(std::string_view rel) const {
    return path / tickink::platform::utf8ToPath(rel);
}

void TempDir::write(std::string_view rel, std::string_view content) const {
    const std::filesystem::path target = file(rel);
    std::filesystem::create_directories(target.parent_path());
    std::ofstream out(target, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

std::string TempDir::read(std::string_view rel) const {
    std::string out;
    tickink::platform::readFile(file(rel), out);
    return out;
}

void TempDir::remove(std::string_view rel) const {
    std::error_code ec;
    std::filesystem::remove(file(rel), ec);
}

void makeTaskLibrary(const TempDir& dir) {
    dir.write("types/task.yaml", kTaskType);
    dir.write("tasks/collection.yaml", kTasksCollection);
}

std::string task(std::string_view id, std::string_view fields, std::string_view body) {
    std::string out = "---\ntype: task\ntitle: 任务 ";
    out += id;
    out += '\n';
    out += fields;
    if (!fields.empty() && fields.back() != '\n') out += '\n';
    out += "---\n";
    out += body;
    return out;
}

}  // namespace tickink::test

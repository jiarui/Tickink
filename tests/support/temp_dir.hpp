#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace tickink::test {

// 测试用的临时目录，销毁时连内容一起删掉。
class TempDir {
public:
    TempDir();
    ~TempDir();
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path path;

    // 相对路径对应的绝对路径。rel 用斜杠分隔。
    std::filesystem::path file(std::string_view rel) const;

    // 写一个文件，需要的子目录会一起建出来。
    void write(std::string_view rel, std::string_view content) const;

    std::string read(std::string_view rel) const;

    void remove(std::string_view rel) const;
};

// 任务追踪呈现的种子文件，测试里照着种子的内容写。
extern const char* const kTaskType;
extern const char* const kTasksCollection;

// 建一个最小的可用知识库：task 类型和 tasks 集合。
void makeTaskLibrary(const TempDir& dir);

// 一篇任务的 frontmatter 加正文。
std::string task(std::string_view id, std::string_view fields = {}, std::string_view body = "## 描述\n\n正文");

}  // namespace tickink::test

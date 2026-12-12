#pragma once

#include <cstdint>
#include <utility>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

namespace tickink::platform {

// 单实例用的记录文件。它同时是一把锁：拿到 Owned 的进程只要还活着，别的进程就改不了、删不了这个文件。
// 进程被强杀时句柄随进程关闭，文件留在磁盘上，成为一份陈旧记录，由下一次启动的验证来识别。
class InstanceFile {
public:
    enum class Status {
        Owned,         // 记录归本进程：新建的，或者接管了一份没人持有的旧记录
        HeldByOther,   // 有活着的进程持有它，只读到了内容
        Error,
    };

    static InstanceFile take(const std::filesystem::path& path);

    InstanceFile() = default;
    InstanceFile(const InstanceFile&) = delete;
    InstanceFile& operator=(const InstanceFile&) = delete;
    InstanceFile(InstanceFile&& other) noexcept;
    InstanceFile& operator=(InstanceFile&& other) noexcept;
    ~InstanceFile();

    Status status() const { return status_; }

    // Owned 时：记录是这次新建的（true），还是接管了别人留下的（false）。接管的要先看旧内容。
    bool fresh() const { return fresh_; }

    // 文件里原有的内容，也就是别的实例留下的记录。
    const std::string& existing() const { return existing_; }

    // 截断后重写。只有 Owned 时可用。
    std::error_code write(std::string_view data);

    // 删除记录。只有 Owned 时有效，重复调用没有副作用。
    void dispose() noexcept;

private:
    std::filesystem::path path_;
    std::intptr_t handle_ = -1;  // 平台句柄，-1 表示没有
    Status status_ = Status::Error;
    bool fresh_ = false;
    std::string existing_;
};

}  // namespace tickink::platform

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace tickink {

// 附件的两套名单是同一份，区别在后果：在提供白名单里的可以内联显示，其余只能下载；
// 不在上传白名单里的直接拒收。规则由库给出，宿主只负责设置响应头。
//
// extension 是小写的扩展名，不带点。

// 提供白名单：位图、音频、视频、PDF。返回空表示这个类型只能下载。
std::optional<std::string_view> inlineAttachmentType(std::string_view extension);

// 上传白名单。能上传的就一定能内联显示。
bool isUploadableExtension(std::string_view extension);

}  // namespace tickink

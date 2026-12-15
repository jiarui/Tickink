#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/utf8.hpp"

namespace tickink {

std::string errorText(const std::error_code& ec) {
    std::string text = ec.message();
    return isValidUtf8(text) ? text : "system error " + std::to_string(ec.value());
}

Error::Error(std::string code_, std::string message_, std::vector<Issue::Param> params_,
             std::vector<Issue> details_)
    : code(std::move(code_)),
      message(std::move(message_)),
      params(std::move(params_)),
      details(std::move(details_)) {}

void throwError(std::string_view code, std::string message, std::vector<Issue::Param> params,
                std::vector<Issue> details) {
    throw Error(std::string(code), std::move(message), std::move(params), std::move(details));
}

Issue Issue::error(std::string_view code, std::string file, int line, std::string detail) {
    Issue issue;
    issue.severity = Severity::Error;
    issue.code = std::string(code);
    issue.file = std::move(file);
    issue.line = line;
    issue.detail = std::move(detail);
    return issue;
}

Issue Issue::warning(std::string_view code, std::string file, int line, std::string detail) {
    Issue issue = Issue::error(code, std::move(file), line, std::move(detail));
    issue.severity = Severity::Warning;
    return issue;
}

bool isStructuralIssue(std::string_view code) {
    using namespace issue_code;
    return code == kDocReadFailed || code == kDocEncoding || code == kDocFrontmatterMissing ||
           code == kDocFrontmatterUnterminated || code == kDocFrontmatterEmpty ||
           code == kDocFrontmatterBroken || code == kDocFrontmatterNotMapping ||
           code == kDocFrontmatterNotBlock || code == kDocKeyNotScalar || code == kDocKeyDuplicate ||
           code == kDocYamlTag || code == kDocTypeMismatch;
}

}  // namespace tickink

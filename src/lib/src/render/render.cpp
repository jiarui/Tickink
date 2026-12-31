#include "tickink/render/render.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "tickink/model/error.hpp"

#include <md4c.h>

namespace tickink::render {

namespace {

void appendCodePoint(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// 数字字符引用写出来的码点不一定存在：0、代理区和超出 U+10FFFF 的换成替换字符，和浏览器一样。
// 原样编码的话写出的是非法 UTF-8，整个渲染结果都没法序列化。
std::uint32_t existingCodePoint(std::uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0xFFFD;
    return cp;
}

// md4c 把实体原样传过来，比如 &amp;、&#x1F600;。这里还原成字符。
void appendEntity(std::string& out, std::string_view entity) {
    if (entity == "&amp;") {
        out.push_back('&');
    } else if (entity == "&lt;") {
        out.push_back('<');
    } else if (entity == "&gt;") {
        out.push_back('>');
    } else if (entity == "&quot;") {
        out.push_back('"');
    } else if (entity == "&apos;") {
        out.push_back('\'');
    } else if (entity.size() >= 4 && entity.front() == '&' && entity[1] == '#') {
        const bool hex = entity[2] == 'x' || entity[2] == 'X';
        const std::size_t digits = entity.size() - (hex ? 4 : 3);
        std::uint32_t cp = 0;
        for (std::size_t i = 0; i < digits; ++i) {
            const char c = entity[(hex ? 3 : 2) + i];
            int value;
            if (c >= '0' && c <= '9') {
                value = c - '0';
            } else if (hex && c >= 'a' && c <= 'f') {
                value = c - 'a' + 10;
            } else if (hex && c >= 'A' && c <= 'F') {
                value = c - 'A' + 10;
            } else {
                // 数字写法不完整，原样留着。
                out.append(entity);
                return;
            }
            // 位数太多时不再累加：只要过了上限，结果都是替换字符，累加还会回绕。
            if (cp <= 0x10FFFF) cp = cp * (hex ? 16u : 10u) + static_cast<std::uint32_t>(value);
        }
        appendCodePoint(out, existingCodePoint(cp));
    } else {
        // 不认识的实体原样留着。
        out.append(entity);
    }
}

void escapeHtml(std::string& out, std::string_view text) {
    for (const char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c);
        }
    }
}

// 属性值里的文字：除了 escapeHtml 的四个字符，单引号也转义。
void escapeAttribute(std::string& out, std::string_view text) {
    for (const char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out.push_back(c);
        }
    }
}

// 属性值：还原实体之后再转义，结果才是“字符对、转义也对”的写法。
std::string attributeToText(const MD_ATTRIBUTE& attribute) {
    std::string out;
    const auto* text = reinterpret_cast<const char*>(attribute.text);
    for (std::size_t i = 0; attribute.substr_offsets[i] < attribute.size; ++i) {
        const std::string_view piece(text + attribute.substr_offsets[i],
                                     attribute.substr_offsets[i + 1] - attribute.substr_offsets[i]);
        switch (attribute.substr_types[i]) {
            case MD_TEXT_ENTITY: appendEntity(out, piece); break;
            case MD_TEXT_NULLCHAR: out += "\xEF\xBF\xBD"; break;
            default: out.append(piece);
        }
    }
    return out;
}

class Renderer {
public:
    Renderer(const LinkResolver& resolve) : resolve_(resolve) {}

    void enterBlock(MD_BLOCKTYPE type, void* detail) {
        switch (type) {
            case MD_BLOCK_DOC:
            case MD_BLOCK_HTML:
                break;
            case MD_BLOCK_QUOTE:
                out_ += "<blockquote>\n";
                tightStack_.push_back(false);
                break;
            case MD_BLOCK_UL:
                out_ += "<ul>\n";
                tightStack_.push_back(static_cast<MD_BLOCK_UL_DETAIL*>(detail)->is_tight != 0);
                break;
            case MD_BLOCK_OL: {
                const auto* info = static_cast<MD_BLOCK_OL_DETAIL*>(detail);
                if (info->start != 1) {
                    out_ += "<ol start=\"";
                    out_ += std::to_string(info->start);
                    out_ += "\">\n";
                } else {
                    out_ += "<ol>\n";
                }
                tightStack_.push_back(info->is_tight != 0);
                break;
            }
            case MD_BLOCK_LI: {
                const auto* item = static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
                const bool tight = !tightStack_.empty() && tightStack_.back();
                if (item->is_task) {
                    // 任务列表是只读的：复选框带着 disabled，勾没勾在正文里改。
                    out_ += "<li class=\"task-list-item\"><input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled";
                    if (item->task_mark != ' ') out_ += " checked";
                    out_ += tight ? " />" : " />\n";
                } else {
                    // 宽松列表的条目里是块级内容，另起一行才看得清；紧凑列表不换行。
                    out_ += tight ? "<li>" : "<li>\n";
                }
                break;
            }
            case MD_BLOCK_HR:
                out_ += "<hr />\n";
                break;
            case MD_BLOCK_H:
                out_ += "<h";
                out_ += std::to_string(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level);
                out_ += '>';
                break;
            case MD_BLOCK_CODE: {
                const auto* info = static_cast<MD_BLOCK_CODE_DETAIL*>(detail);
                out_ += "<pre><code";
                if (info->lang.size > 0) {
                    out_ += " class=\"language-";
                    escapeHtml(out_, attributeToText(info->lang));
                    out_ += '"';
                }
                out_ += '>';
                break;
            }
            case MD_BLOCK_P:
                // 紧凑列表的条目、表格单元格里不套 <p>。
                if (wrapsParagraph()) out_ += "<p>";
                break;
            case MD_BLOCK_TABLE:
                out_ += "<table>\n";
                break;
            case MD_BLOCK_THEAD:
                out_ += "<thead>\n";
                break;
            case MD_BLOCK_TBODY:
                out_ += "<tbody>\n";
                break;
            case MD_BLOCK_TR:
                out_ += "<tr>\n";
                break;
            case MD_BLOCK_TH:
            case MD_BLOCK_TD: {
                const auto* info = static_cast<MD_BLOCK_TD_DETAIL*>(detail);
                out_ += type == MD_BLOCK_TH ? "<th" : "<td";
                switch (info->align) {
                    case MD_ALIGN_LEFT: out_ += " align=\"left\""; break;
                    case MD_ALIGN_CENTER: out_ += " align=\"center\""; break;
                    case MD_ALIGN_RIGHT: out_ += " align=\"right\""; break;
                    default: break;
                }
                out_ += '>';
                ++tableCellDepth_;
                break;
            }
            case MD_BLOCK_FOOTNOTE_DEF_SECTION:
                out_ += "<div class=\"footnotes\">\n<hr />\n<ol>\n";
                break;
            case MD_BLOCK_FOOTNOTE_DEF: {
                const auto* info = static_cast<MD_BLOCK_FOOTNOTE_DEF_DETAIL*>(detail);
                out_ += "<li id=\"fn-";
                out_ += std::to_string(info->id);
                out_ += "\" class=\"footnote-item\">";
                footnoteId_ = info->id;
                footnoteRefs_ = info->ref_count;
                tightStack_.push_back(false);
                break;
            }
            default:
                break;
        }
    }

    void leaveBlock(MD_BLOCKTYPE type, void* detail) {
        (void)detail;
        switch (type) {
            case MD_BLOCK_DOC:
            case MD_BLOCK_HTML:
                break;
            case MD_BLOCK_QUOTE:
                tightStack_.pop_back();
                out_ += "</blockquote>\n";
                break;
            case MD_BLOCK_UL:
                tightStack_.pop_back();
                out_ += "</ul>\n";
                break;
            case MD_BLOCK_OL:
                tightStack_.pop_back();
                out_ += "</ol>\n";
                break;
            case MD_BLOCK_LI:
                out_ += "</li>\n";
                break;
            case MD_BLOCK_HR:
                break;
            case MD_BLOCK_H:
                out_ += "</h";
                out_ += std::to_string(static_cast<MD_BLOCK_H_DETAIL*>(detail)->level);
                out_ += ">\n";
                break;
            case MD_BLOCK_CODE:
                out_ += "</code></pre>\n";
                break;
            case MD_BLOCK_P:
                if (wrapsParagraph()) out_ += "</p>\n";
                break;
            case MD_BLOCK_TABLE:
                out_ += "</table>\n";
                break;
            case MD_BLOCK_THEAD:
                out_ += "</thead>\n";
                break;
            case MD_BLOCK_TBODY:
                out_ += "</tbody>\n";
                break;
            case MD_BLOCK_TR:
                out_ += "</tr>\n";
                break;
            case MD_BLOCK_TH:
                out_ += "</th>\n";
                --tableCellDepth_;
                break;
            case MD_BLOCK_TD:
                out_ += "</td>\n";
                --tableCellDepth_;
                break;
            case MD_BLOCK_FOOTNOTE_DEF_SECTION:
                out_ += "</ol>\n</div>\n";
                break;
            case MD_BLOCK_FOOTNOTE_DEF: {
                tightStack_.pop_back();
                // 每个引用处给一个跳回去的链接。
                out_ += "&nbsp;<a href=\"#fnref-";
                out_ += std::to_string(footnoteId_);
                out_ += "\" class=\"footnote-backref\">";
                for (unsigned i = 2; i <= footnoteRefs_; ++i) {
                    out_ += "<a href=\"#fnref-";
                    out_ += std::to_string(footnoteId_);
                    out_ += '-';
                    out_ += std::to_string(i);
                    out_ += "\" class=\"footnote-backref\">";
                }
                out_ += "&#x21a9;&#xfe0e;</a>";
                for (unsigned i = 2; i <= footnoteRefs_; ++i) out_ += "</a>";
                out_ += "</li>\n";
                break;
            }
            default:
                break;
        }
    }

    void enterSpan(MD_SPANTYPE type, void* detail) {
        if (imageDepth_ > 0 && type != MD_SPAN_IMG) return;  // 图片的替代文字里不输出标签
        switch (type) {
            case MD_SPAN_EM: out_ += "<em>"; break;
            case MD_SPAN_STRONG: out_ += "<strong>"; break;
            case MD_SPAN_A: {
                const auto* info = static_cast<MD_SPAN_A_DETAIL*>(detail);
                const LinkTarget target = resolveLink(info->href);
                // href 为空是被拦下的执行脚本的协议：属性整个不写，地址一个字节也不进 HTML。
                out_ += "<a";
                if (!target.href.empty()) {
                    out_ += " href=\"";
                    escapeHtml(out_, target.href);
                    out_ += '"';
                }
                titleAttribute(info->title);
                out_ += markers(target);
                out_ += '>';
                break;
            }
            case MD_SPAN_IMG: {
                const auto* info = static_cast<MD_SPAN_IMG_DETAIL*>(detail);
                const LinkTarget target = resolveLink(info->src);
                out_ += "<img";
                if (!target.href.empty()) {
                    out_ += " src=\"";
                    escapeHtml(out_, target.href);
                    out_ += '"';
                }
                out_ += " alt=\"";
                ++imageDepth_;
                imageMarkers_ = markers(target);
                break;
            }
            case MD_SPAN_CODE: out_ += "<code>"; break;
            case MD_SPAN_DEL: out_ += "<del>"; break;
            case MD_SPAN_FOOTNOTE_REF: {
                const auto* info = static_cast<MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail);
                out_ += "<sup class=\"footnote-ref\"><a href=\"#fn-";
                out_ += std::to_string(info->id);
                out_ += "\" id=\"";
                out_ += footnoteRefId(info->id, info->ref_id);
                out_ += "\">[";
                out_ += std::to_string(info->id);
                out_ += "]</a></sup>";
                break;
            }
            default: break;
        }
    }

    void leaveSpan(MD_SPANTYPE type, void* detail) {
        (void)detail;
        switch (type) {
            case MD_SPAN_EM:
                if (imageDepth_ == 0) out_ += "</em>";
                break;
            case MD_SPAN_STRONG:
                if (imageDepth_ == 0) out_ += "</strong>";
                break;
            case MD_SPAN_A:
                if (imageDepth_ == 0) out_ += "</a>";
                break;
            case MD_SPAN_IMG:
                out_ += "\"";
                out_ += imageMarkers_;
                out_ += " />";
                --imageDepth_;
                break;
            case MD_SPAN_CODE:
                if (imageDepth_ == 0) out_ += "</code>";
                break;
            case MD_SPAN_DEL:
                if (imageDepth_ == 0) out_ += "</del>";
                break;
            default: break;
        }
    }

    void text(MD_TEXTTYPE type, const MD_CHAR* data, MD_SIZE size) {
        const std::string_view piece(data, size);
        switch (type) {
            case MD_TEXT_NORMAL:
                if (imageDepth_ > 0) {
                    // 在 alt 属性里，引号也要转义。
                    escapeAttribute(out_, piece);
                } else {
                    escapeHtml(out_, piece);
                }
                break;
            case MD_TEXT_NULLCHAR: out_ += "\xEF\xBF\xBD"; break;
            case MD_TEXT_BR:
                if (imageDepth_ == 0) out_ += "<br />\n";
                break;
            case MD_TEXT_SOFTBR:
                if (imageDepth_ == 0) out_ += '\n';
                break;
            case MD_TEXT_ENTITY:
                if (imageDepth_ > 0) {
                    // alt 是属性：实体先还原成字符，再按属性规则转义一次。
                    // 直接转义原文会把 &amp; 写成 &amp;amp;。
                    std::string decoded;
                    appendEntity(decoded, piece);
                    escapeHtml(out_, decoded);
                } else {
                    out_.append(piece);
                }
                break;
            case MD_TEXT_CODE:
            case MD_TEXT_LATEXMATH:
                escapeHtml(out_, piece);
                break;
            case MD_TEXT_HTML:
                if (imageDepth_ > 0) {
                    // 图片的 alt 是属性值：原始 HTML 自带引号，原样写进去会把属性截断。
                    escapeAttribute(out_, piece);
                } else {
                    out_.append(piece);
                }
                break;
            default: break;
        }
    }

    std::string takeHtml() { return std::move(out_); }

private:
    bool wrapsParagraph() const {
        if (tableCellDepth_ > 0) return false;
        return tightStack_.empty() || !tightStack_.back();
    }

    LinkTarget resolveLink(const MD_ATTRIBUTE& attribute) {
        // 没有解析器时原样输出。
        if (!resolve_) {
            LinkTarget target;
            target.href = attributeToText(attribute);
            return target;
        }
        return resolve_(attributeToText(attribute));
    }

    void titleAttribute(const MD_ATTRIBUTE& title) {
        if (title.size == 0) return;
        out_ += " title=\"";
        escapeHtml(out_, attributeToText(title));
        out_ += '"';
    }

    // 内部文档带 id 作标记，跳到哪由呈现决定；附件不可用的也标出来，让呈现能拦下点击并提示。
    std::string markers(const LinkTarget& target) {
        std::string out;
        if (target.kind == LinkTarget::Kind::Document) {
            out += " data-tickink-doc=\"";
            escapeHtml(out, target.docId);
            out += '"';
            if (!target.anchor.empty()) {
                out += " data-tickink-anchor=\"";
                escapeHtml(out, target.anchor);
                out += '"';
            }
        } else if (target.kind == LinkTarget::Kind::Unavailable) {
            out += " data-tickink-unavailable=\"1\"";
        }
        return out;
    }

    static std::string footnoteRefId(unsigned id, unsigned refId) {
        std::string out = "fnref-";
        out += std::to_string(id);
        if (refId > 1) {
            out += '-';
            out += std::to_string(refId);
        }
        return out;
    }

    const LinkResolver& resolve_;
    std::string out_;
    // 每一层容器是否让其中的段落省掉 <p>。
    std::vector<bool> tightStack_;
    int tableCellDepth_ = 0;
    int imageDepth_ = 0;
    std::string imageMarkers_;
    unsigned footnoteId_ = 0;
    unsigned footnoteRefs_ = 0;
};

int onEnterBlock(MD_BLOCKTYPE type, void* detail, void* userdata) {
    static_cast<Renderer*>(userdata)->enterBlock(type, detail);
    return 0;
}
int onLeaveBlock(MD_BLOCKTYPE type, void* detail, void* userdata) {
    static_cast<Renderer*>(userdata)->leaveBlock(type, detail);
    return 0;
}
int onEnterSpan(MD_SPANTYPE type, void* detail, void* userdata) {
    static_cast<Renderer*>(userdata)->enterSpan(type, detail);
    return 0;
}
int onLeaveSpan(MD_SPANTYPE type, void* detail, void* userdata) {
    static_cast<Renderer*>(userdata)->leaveSpan(type, detail);
    return 0;
}
int onText(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
    static_cast<Renderer*>(userdata)->text(type, text, size);
    return 0;
}

}  // namespace

// flags 为 0 时只遵循 CommonMark，扩展要显式打开。任务列表渲染成只读的复选框；不许原始 HTML 时连标签一起关掉，
// 那样写在尖括号里的地址就是普通文字，不成链接。渲染和抽链接必须用同一组 flags，抽出来的才是渲染时会点的那些。
unsigned parserFlags(bool rawHtml) {
    unsigned flags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_FOOTNOTES | MD_FLAG_PERMISSIVEAUTOLINKS |
                    MD_FLAG_TASKLISTS;
    if (!rawHtml) flags |= MD_FLAG_NOHTML;
    return flags;
}

namespace {

// 只收链接的目标，不拼 HTML。图片的替代文字里嵌着的链接渲染时不出标签，这里也不收，两边才对得上。
class LinkCollector {
public:
    explicit LinkCollector(std::vector<std::string>& out) : out_(out) {}

    void enterSpan(MD_SPANTYPE type, void* detail) {
        if (type == MD_SPAN_IMG) {
            ++imageDepth_;
            return;
        }
        if (type == MD_SPAN_A && imageDepth_ == 0) {
            const auto* info = static_cast<MD_SPAN_A_DETAIL*>(detail);
            out_.push_back(attributeToText(info->href));
        }
    }

    void leaveSpan(MD_SPANTYPE type) {
        if (type == MD_SPAN_IMG) --imageDepth_;
    }

private:
    std::vector<std::string>& out_;
    int imageDepth_ = 0;
};

int onCollectEnterSpan(MD_SPANTYPE type, void* detail, void* userdata) {
    static_cast<LinkCollector*>(userdata)->enterSpan(type, detail);
    return 0;
}

int onCollectLeaveSpan(MD_SPANTYPE type, void* detail, void* userdata) {
    (void)detail;
    static_cast<LinkCollector*>(userdata)->leaveSpan(type);
    return 0;
}

int onNothing(MD_BLOCKTYPE, void*, void*) { return 0; }
int onNothingText(MD_TEXTTYPE, const MD_CHAR*, MD_SIZE, void*) { return 0; }

}  // namespace

std::string renderMarkdown(std::string_view markdown, bool rawHtml, const LinkResolver& resolve) {
    if (markdown.empty()) return std::string();
    Renderer renderer(resolve);

    MD_PARSER parser{};
    parser.abi_version = 0;
    parser.flags = parserFlags(rawHtml);
    parser.enter_block = onEnterBlock;
    parser.leave_block = onLeaveBlock;
    parser.enter_span = onEnterSpan;
    parser.leave_span = onLeaveSpan;
    parser.text = onText;

    // 解析器只在内存耗尽时失败（这里的回调从不要求中止）。失败时返回的那半截 HTML 没有用处，按渲染失败报出去。
    if (md_parse(markdown.data(), static_cast<MD_SIZE>(markdown.size()), &parser, &renderer) != 0) {
        throwError(errors::kRenderError, "the markdown parser ran out of memory");
    }
    return renderer.takeHtml();
}

std::vector<std::string> extractMarkdownLinks(std::string_view markdown, bool rawHtml) {
    std::vector<std::string> out;
    if (markdown.empty()) return out;
    LinkCollector collector(out);

    MD_PARSER parser{};
    parser.abi_version = 0;
    parser.flags = parserFlags(rawHtml);
    parser.enter_block = onNothing;
    parser.leave_block = onNothing;
    parser.enter_span = onCollectEnterSpan;
    parser.leave_span = onCollectLeaveSpan;
    parser.text = onNothingText;

    // 和渲染一样只会在内存耗尽时失败。调用处都在扫描和写路径上，没有可以报给谁的请求，整篇按没有链接处理，
    // 不能把已经收到一半的链接当全量写进缓存。
    if (md_parse(markdown.data(), static_cast<MD_SIZE>(markdown.size()), &parser, &collector) != 0) return {};
    return out;
}

}  // namespace tickink::render

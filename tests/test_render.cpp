#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <vector>

#include "support/temp_dir.hpp"
#include "tickink/library/library.hpp"
#include "tickink/model/error.hpp"
#include "tickink/model/issue.hpp"
#include "tickink/model/utf8.hpp"
#include "tickink/render/render.hpp"

using namespace tickink;

namespace {

std::string md(std::string_view markdown, bool rawHtml = false) {
    return render::renderMarkdown(markdown, rawHtml, render::LinkResolver{});
}

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

}  // namespace

TEST_CASE("CommonMark plus the chosen extensions renders to html") {
    CHECK(md("# 标题\n\n一段 **粗体**、*斜体* 和 `代码`。\n") ==
          "<h1>标题</h1>\n<p>一段 <strong>粗体</strong>、<em>斜体</em> 和 <code>代码</code>。</p>\n");

    // 紧凑列表的条目不套 <p>。
    const std::string tight = md("- a\n- b\n\n1. x\n1. y\n");
    CHECK(contains(tight, "<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n"));
    CHECK(contains(tight, "<ol>\n<li>x</li>\n<li>y</li>\n</ol>\n"));
    CHECK(md("5. a\n") == "<ol start=\"5\">\n<li>a</li>\n</ol>\n");
    const std::string loose = md("- a\n\n  b\n");
    CHECK(contains(loose, "<ul>\n<li>\n<p>a</p>\n<p>b</p>\n</li>\n</ul>\n"));

    CHECK(md("```cpp\nint x = 1;\n```\n") == "<pre><code class=\"language-cpp\">int x = 1;\n</code></pre>\n");

    const std::string table = md("| a | b |\n|:--|--:|\n| 1 | 2 |\n");
    CHECK(contains(table, "<table>\n<thead>\n<tr>\n<th align=\"left\">a</th>\n<th align=\"right\">b</th>\n</tr>\n</thead>\n"
                          "<tbody>\n<tr>\n<td align=\"left\">1</td>\n<td align=\"right\">2</td>\n</tr>\n</tbody>\n</table>\n"));

    CHECK(md("~~gone~~\n") == "<p><del>gone</del></p>\n");
    CHECK(md("visit https://example.com now\n") ==
          "<p>visit <a href=\"https://example.com\">https://example.com</a> now</p>\n");
    CHECK(md("> q\n") == "<blockquote>\n<p>q</p>\n</blockquote>\n");
    CHECK(md("---\n") == "<hr />\n");
    CHECK(md("a  \nb\n") == "<p>a<br />\nb</p>\n");

    // 文字要转义；实体原样递过去。
    CHECK(md("a < b & c\n") == "<p>a &lt; b &amp; c</p>\n");
    CHECK(md("&copy;\n") == "<p>&copy;</p>\n");
    // 链接里的实体先还原再转义，地址才是对的。
    CHECK(md("[x](https://e.test/?a=1&amp;b=2)\n") == "<p><a href=\"https://e.test/?a=1&amp;b=2\">x</a></p>\n");
    // 目标里的引号也是地址的一部分。
    CHECK(md("[x](https://e.test/\"q\")\n") == "<p><a href=\"https://e.test/&quot;q&quot;\">x</a></p>\n");
    CHECK(md("![alt \"x\" <y>](https://e.test/a.png)\n") == "<p><img src=\"https://e.test/a.png\" alt=\"alt &quot;x&quot; &lt;y&gt;\" /></p>\n");
    CHECK(md("[](https://e.test/a.png \"the title\")\n") == "<p><a href=\"https://e.test/a.png\" title=\"the title\"></a></p>\n");

    const std::string notes = md("text[^1]\n\n[^1]: the note\n");
    CHECK(contains(notes, "<sup class=\"footnote-ref\"><a href=\"#fn-1\" id=\"fnref-1\">[1]</a></sup>"));
    CHECK(contains(notes, "<div class=\"footnotes\">\n<hr />\n<ol>\n"));
    // 只有一段的时候，解析器直接给出文字，不套段落。
    CHECK(contains(notes, "<li id=\"fn-1\" class=\"footnote-item\">the note&nbsp;<a href=\"#fnref-1\" class=\"footnote-backref\">"));
    CHECK(contains(notes, "</a></li>\n</ol>\n</div>\n"));

    CHECK(md("").empty());
}

TEST_CASE("raw html is a switch per collection") {
    // 默认把 HTML 当文字显示。
    CHECK(md("<mark>x</mark>\n") == "<p>&lt;mark&gt;x&lt;/mark&gt;</p>\n");
    CHECK(md("x <b>y</b> z\n") == "<p>x &lt;b&gt;y&lt;/b&gt; z</p>\n");
    CHECK(md("<div>block</div>\n") == "<p>&lt;div&gt;block&lt;/div&gt;</p>\n");
    // 打开之后原样递给前端，消毒是前端的事。
    CHECK(md("x <b>y</b> z\n", true) == "<p>x <b>y</b> z</p>\n");
    CHECK(md("<div>block</div>\n", true) == "<div>block</div>\n");
}

TEST_CASE("task lists render as read-only checkboxes") {
    // 只读：复选框带着 disabled，勾没勾在正文里改。
    const std::string out = md("- [ ] todo\n- [x] done\n");
    CHECK(contains(out, "<li class=\"task-list-item\"><input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled />"
                        "todo</li>"));
    CHECK(contains(out, "<li class=\"task-list-item\"><input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled checked />"
                        "done</li>"));

    // 宽松列表的条目里是块级内容：复选框在段落前面，各占一行。
    const std::string loose = md("- [ ] todo\n\n  more\n");
    CHECK(contains(loose, "<li class=\"task-list-item\"><input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled />\n"
                          "<p>todo"));

    // md4c 在有序列表里也认任务标记。
    CHECK(contains(md("1. [ ] x\n"),
                   "<li class=\"task-list-item\"><input type=\"checkbox\" class=\"task-list-item-checkbox\" disabled />"
                   "x</li>"));

    // 方括号后面不是空白就不是任务标记，比如链接。
    CHECK(contains(md("- [x](https://e.test)\n"), "<li><a href=\"https://e.test\">x</a></li>"));
}

TEST_CASE("link targets are resolved by the engine when rendering") {
    test::TempDir dir;
    dir.write("types/task.yaml", std::string("attachments: tasks/assets\n") + test::kTaskType);
    dir.write("tasks/collection.yaml", test::kTasksCollection);
    dir.write("tasks/T-0001.md", test::task("T-0001"));
    dir.write("tasks/T-0002.md", test::task("T-0002"));
    dir.write("tasks/sub/T-0005.md", test::task("T-0005"));
    Library library(dir.path);

    const auto renderDoc = [&](std::string_view id, std::string_view markdown) {
        return library.render(std::string(id), std::string(markdown));
    };

    SECTION("a number that exists is an internal document") {
        // 地址保持原样，带 id 作标记：跳到哪由呈现决定。
        const Rendered out = renderDoc("T-0001", "[a](T-0002.md)");
        CHECK(out.html == "<p><a href=\"T-0002.md\" data-tickink-doc=\"T-0002\">a</a></p>\n");
        CHECK(out.warnings.empty());

        const Rendered anchored = renderDoc("T-0001", "[a](T-0002.md#section)");
        CHECK(anchored.html == "<p><a href=\"T-0002.md#section\" data-tickink-doc=\"T-0002\" data-tickink-anchor=\"section\">a</a></p>\n");

        // 按编号找是全库范围的，不受子文件夹影响。
        CHECK(contains(renderDoc("T-0005", "[a](T-0001.md)").html, "data-tickink-doc=\"T-0001\""));
    }

    SECTION("attachments under an attachment directory become /raw/ links") {
        // 知识库根的 files/，根相对路径。
        const Rendered root = renderDoc("T-0001", "![](/files/\xE6\x88\xAA\xE5\x9B\xBE.png)");
        CHECK(contains(root.html, "src=\"/raw/files/%E6%88%AA%E5%9B%BE.png\""));
        CHECK(root.warnings.empty());

        // 类型声明的附件目录，相对当前文件。
        CHECK(contains(renderDoc("T-0001", "![x](assets/a.png)").html, "src=\"/raw/tasks/assets/a.png\""));
        // 锚点和查询加回去。
        CHECK(contains(renderDoc("T-0001", "[x](/files/a.pdf#page=2)").html, "href=\"/raw/files/a.pdf#page=2\""));

        // 不在附件目录里的图片：附件不可用，带着警告。
        const Rendered outside = renderDoc("T-0001", "![x](files/x.png)");
        CHECK(contains(outside.html, "src=\"files/x.png\" alt=\"x\" data-tickink-unavailable=\"1\""));
        REQUIRE(outside.warnings.size() == 1);
        CHECK(outside.warnings[0].code == issue_code::kLinkUnavailable);
        CHECK(outside.warnings[0].target == "files/x.png");
    }

    SECTION("paths are resolved against the root or the current file") {
        // 子文件夹里的文档用 ../ 走回 files/。
        CHECK(contains(renderDoc("T-0005", "[x](../../files/x.png)").html, "href=\"/raw/files/x.png\""));
        // 走出知识库的直接算不可用。
        const Rendered escape = renderDoc("T-0001", "[x](../../../etc/passwd)");
        CHECK(contains(escape.html, "data-tickink-unavailable=\"1\""));
        REQUIRE(escape.warnings.size() == 1);

        // 相对路径最后落在一篇文档上，也是内部文档。
        CHECK(contains(renderDoc("T-0001", "[x](/tasks/T-0002.md)").html, "data-tickink-doc=\"T-0002\""));
        CHECK(contains(renderDoc("T-0001", "[x](./T-0002.md)").html, "data-tickink-doc=\"T-0002\""));
        CHECK(contains(renderDoc("T-0005", "[x](../T-0001.md)").html, "data-tickink-doc=\"T-0001\""));
        // 落在不是文档的 md 上：不可用。
        const Rendered readme = renderDoc("T-0001", "[x](/README.md)");
        CHECK(contains(readme.html, "data-tickink-unavailable=\"1\""));
        REQUIRE(readme.warnings.size() == 1);
    }

    SECTION("percent-encoded targets are decoded before they are resolved") {
        // %20 是空格在地址里的写法。解析之前还原，写进地址时再编码一次，才不多不少。
        const Rendered out = renderDoc("T-0001", "[x](assets/my%20file.png)");
        CHECK(contains(out.html, "href=\"/raw/tasks/assets/my%20file.png\""));
        CHECK(out.warnings.empty());
        CHECK(contains(renderDoc("T-0001", "[x](/files/my%20file.png)").html, "href=\"/raw/files/my%20file.png\""));
        // 按编号找文档时也一样。
        CHECK(contains(renderDoc("T-0001", "[x](%54-0002.md)").html, "data-tickink-doc=\"T-0002\""));
        // 解不出合法 UTF-8 的地址指向不了一个文件：不可用，带警告。
        const Rendered broken = renderDoc("T-0001", "[x](assets/%ff.png)");
        CHECK(contains(broken.html, "data-tickink-unavailable=\"1\""));
        REQUIRE(broken.warnings.size() == 1);
        CHECK(broken.warnings[0].target == "assets/%ff.png");
    }

    SECTION("a link that names a document by its number is told by the extension whatever its case") {
        // 和扫描认文档是同一条规则：写成 T-0002.MD 也按编号找。
        CHECK(contains(renderDoc("T-0001", "[x](T-0002.MD)").html, "data-tickink-doc=\"T-0002\""));
        CHECK(contains(renderDoc("T-0001", "[x](T-0002.mD)").html, "data-tickink-doc=\"T-0002\""));
        // 别的扩展名不按编号找：接着按相对路径解析，也不是附件。
        CHECK(contains(renderDoc("T-0001", "[x](T-0002.txt)").html, "data-tickink-unavailable=\"1\""));
    }

    SECTION("targets with a scheme are left alone") {
        for (const char* target : {"https://example.com/a?b=1#c", "//example.com/x", "mailto:a@b.test", "ftp://h/x"}) {
            INFO(target);
            const Rendered out = renderDoc("T-0001", std::string("[x](") + target + ")");
            CHECK(contains(out.html, std::string("href=\"") + target + "\""));
            CHECK_FALSE(contains(out.html, "data-tickink"));
            CHECK(out.warnings.empty());
        }
    }

    SECTION("schemes that run code in the page are blocked") {
        // 浏览器认协议前会把地址里的空白和控制字符剥掉，实体又已经被还原成字符：
        // 写成 java&#9;script: 的照样是 javascript:，大小写也一样，都得拦下。
        for (const char* markdown : {"[x](javascript:alert(1))", "[x](JaVaScRiPt:alert(1))", "[x](java&#9;script:alert(1))",
                                     "[x](vbscript:msgbox)"}) {
            INFO(markdown);
            const Rendered out = renderDoc("T-0001", markdown);
            CHECK(contains(out.html, "data-tickink-unavailable=\"1\""));
            // href 整个不给：引擎的输出在插进页面前不保证有消毒，自己就得是安全的。
            CHECK_FALSE(contains(out.html, "javascript:"));
            CHECK_FALSE(contains(out.html, "vbscript:"));
            REQUIRE(out.warnings.size() == 1);
            CHECK(out.warnings[0].code == issue_code::kLinkUnavailable);
        }
        const Rendered plain = renderDoc("T-0001", "[x](javascript:alert(1))");
        CHECK(plain.html == "<p><a data-tickink-unavailable=\"1\">x</a></p>\n");
        CHECK(plain.warnings[0].target == "javascript:alert(1)");

        // data: 不拦：CSP 允许的 data: 图片要照常渲染。
        CHECK(renderDoc("T-0001", "![x](data:image/png;base64,AAAA)").html ==
              "<p><img src=\"data:image/png;base64,AAAA\" alt=\"x\" /></p>\n");

        // 抽链接不做解析：拦下的目标按原文照收，图上照样是一条断链。
        CHECK(render::extractMarkdownLinks("[x](javascript:alert(1))", false) ==
              std::vector<std::string>{"javascript:alert(1)"});
    }

    SECTION("a number that does not exist is unavailable") {
        // 形如“编号.md”但编号不存在：接着按相对路径解析，也不是附件。
        const Rendered out = renderDoc("T-0001", "[a](T-0042.md)");
        CHECK(contains(out.html, "data-tickink-unavailable=\"1\""));
        REQUIRE(out.warnings.size() == 1);
        CHECK(out.warnings[0].target == "T-0042.md");
    }

    SECTION("the collection decides whether raw html is allowed") {
        CHECK(contains(renderDoc("T-0001", "<mark>x</mark>").html, "&lt;mark&gt;"));

        dir.write("tasks/collection.yaml", std::string("render: { rawHtml: true }\n") + test::kTasksCollection);
        REQUIRE(library.document("T-0001", true) != nullptr);  // 让重扫看到新的配置
        CHECK(contains(renderDoc("T-0001", "<mark>x</mark>").html, "<mark>x</mark>"));
    }

    SECTION("without markdown the body on disk is rendered") {
        const Rendered out = library.render("T-0001", std::nullopt);
        CHECK(out.html == "<h2>\xE6\x8F\x8F\xE8\xBF\xB0</h2>\n<p>\xE6\xAD\xA3\xE6\x96\x87</p>\n");  // 描述 / 正文

        try {
            library.render("T-9999", std::nullopt);
            FAIL("a missing document must not render");
        } catch (const tickink::Error& e) {
            CHECK(e.code == errors::kDocNotFound);
        }
    }
}

TEST_CASE("entities in image alt text are escaped exactly once") {
    const std::string html = md("![&amp;](x.png)");
    CHECK(contains(html, "alt=\"&amp;\""));
    CHECK_FALSE(contains(html, "&amp;amp;"));
}

TEST_CASE("raw html inside image alt text is escaped like any other attribute value") {
    // 集合打开 rawHtml 时也一样：alt 是属性值，原始 HTML 自带的引号会把属性截断。
    const std::string html = md("![a <x a=\" onerror=alert(1) x=\"> b](/files/pic.png)\n", true);
    CHECK(contains(html, "alt=\"a &lt;x a=&quot; onerror=alert(1) x=&quot;&gt; b\""));
    CHECK(contains(html, "<img src=\"/files/pic.png\" "));
    CHECK(contains(md("![a <x a=\"1\"> `b\"c` 'd](/files/pic.png)\n", true),
                   "alt=\"a &lt;x a=&quot;1&quot;&gt; b&quot;c &#39;d\""));
    // 正文里的原始 HTML 照旧原样递给前端。
    CHECK(md("x <b>y</b> z\n", true) == "<p>x <b>y</b> z</p>\n");
}

TEST_CASE("numeric character references that are not code points become the replacement character") {
    // 属性值里的实体由引擎还原。0、代理区和超出 U+10FFFF 的码点写不出合法的 UTF-8：和浏览器一样换成替换字符，
    // 否则整个渲染结果序列化不了，一篇文档的预览都打不开。
    const std::string replacement = "\xEF\xBF\xBD";
    CHECK(md("[x](&#xD800;)\n") == "<p><a href=\"" + replacement + "\">x</a></p>\n");
    CHECK(md("[x](&#xDFFF;)\n") == "<p><a href=\"" + replacement + "\">x</a></p>\n");
    CHECK(md("[x](&#55296;)\n") == "<p><a href=\"" + replacement + "\">x</a></p>\n");
    CHECK(md("[x](a \"&#0;\")\n") == "<p><a href=\"a\" title=\"" + replacement + "\">x</a></p>\n");
    // 正常的不受影响。
    CHECK(md("[x](&#x1F600;)\n") == "<p><a href=\"\xF0\x9F\x98\x80\">x</a></p>\n");
    CHECK(md("[x](&#x10FFFF;)\n") == "<p><a href=\"\xF4\x8F\xBF\xBF\">x</a></p>\n");

    // 位数多到溢出的，结果也得是合法的 UTF-8。
    for (const char* text : {"&#x110000;", "&#x7FFFFFFF;", "&#xFFFFFFFF;", "&#99999999999999;"}) {
        INFO(text);
        const std::string html = md(std::string("[x](a\"") + text + "\")\n\n" + text + "\n");
        CHECK(isValidUtf8(html));
        CHECK(html.find('\0') == std::string::npos);
    }

    // 正文里的实体原样递给浏览器，由它解码，引擎不碰。
    CHECK(md("&#xD800;\n") == "<p>&#xD800;</p>\n");
}

TEST_CASE("body links are extracted by the same rules that rendering uses") {
    // 抽链接和渲染共用同一个解析器与同一组开关：预览里点得开的才收，其余（代码、图片、脚注、原始 HTML）都不算。
    const std::string markdown =
        "[a](T-0001.md) ![图](T-0002.md) ` [c](T-0003.md) `\n"
        "\n"
        "```\n"
        "[d](T-0004.md)\n"
        "```\n"
        "\n"
        "[e][ref] [f](<T 0005.md>) [g](https://example.com/x) <https://example.com/y>\n"
        "\n"
        "![alt with [h](T-0006.md)](x.png)\n"
        "\n"
        "<a href=\"T-0008.md\">raw</a>\n"
        "\n"
        "[ref]: T-0007.md \"title\"\n"
        "[i](&#x54;-0009.md \"title\")\n";
    const std::vector<std::string> links = render::extractMarkdownLinks(markdown, false);
    // 按正文里出现的顺序，实体还原，不去重、不解析。引用式链接的定义在文末，链接本身在前面的段落里。
    CHECK(links == std::vector<std::string>{"T-0001.md", "T-0007.md", "T 0005.md", "https://example.com/x",
                                           "https://example.com/y", "T-0009.md"});
    // 打开 rawHtml 时原始 HTML 照样不是 Markdown 链接：它不经解析器，也就不进图。
    CHECK(render::extractMarkdownLinks(markdown, true) == links);
    CHECK(render::extractMarkdownLinks("", false).empty());
    CHECK(render::extractMarkdownLinks("---\n只写 `](T-0001.md)` 不成链接\n", false).empty());
}

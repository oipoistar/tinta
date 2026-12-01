// #341: the HTML export writes a code block's tokens in spans a theme
// colours (.token.keyword and the like), where it wrote the code as plain
// text under every theme. The text of a block is what it was, a block the
// page has no colours for is written as before, and the colours are the
// page's own under a built-in theme and under a CSS theme of the user's.
#include "d2d_init.h"
#include "document.h"
#include "editor.h"
#include "export.h"
#include "render.h"
#include "syntax.h"
#include "utils.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace qmd;

int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) {
        if (failures < 60) std::cerr << "FAIL export syntax: " << message << '\n';
        ++failures;
    }
}

std::string readAll(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

std::string withoutCr(std::string text) {
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

// As the export escapes text
std::string escaped(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

std::string hex(const D2D1_COLOR_F& c) {
    char text[16];
    snprintf(text, sizeof(text), "#%02x%02x%02x", (int)(c.r * 255.0f + 0.5f), (int)(c.g * 255.0f + 0.5f),
             (int)(c.b * 255.0f + 0.5f));
    return text;
}

// The fenced blocks of the document, in order: language and code
struct Block {
    std::string language, code;
};
void collect(const ElementPtr& e, std::vector<Block>& out) {
    if (!e) return;
    if (e->type == ElementType::CodeBlock) {
        Block b;
        b.language = e->language;
        for (const auto& child : e->children) {
            if (child->type == ElementType::Text) b.code += child->text;
        }
        out.push_back(std::move(b));
        return;
    }
    for (const auto& child : e->children) collect(child, out);
}

// What is between <pre><code ...> and </code></pre>, in order
std::vector<std::string> exportedBlocks(const std::string& page) {
    std::vector<std::string> out;
    size_t at = 0;
    while ((at = page.find("<pre><code", at)) != std::string::npos) {
        const size_t open = page.find('>', at + 10);
        const size_t close = page.find("</code></pre>", open);
        if (open == std::string::npos || close == std::string::npos) break;
        out.push_back(page.substr(open + 1, close - open - 1));
        at = close;
    }
    return out;
}

std::string withoutSpans(const std::string& text) {
    std::string out;
    size_t at = 0;
    while (at < text.size()) {
        if (text.compare(at, 5, "<span") == 0) {
            at = text.find('>', at);
            if (at == std::string::npos) break;
            ++at;
        } else if (text.compare(at, 7, "</span>") == 0) {
            at += 7;
        } else {
            out += text[at++];
        }
    }
    return out;
}

// Every span opens and closes on one line, none inside another, and is of
// a class a theme can colour
bool spansAreWhole(const std::string& text, std::string& why) {
    static const char* const classes[] = {"keyword", "string", "comment", "number", "function", "class-name", "control"};
    bool open = false;
    size_t at = 0;
    while (at < text.size()) {
        if (text.compare(at, 5, "<span") == 0) {
            if (open) return why = "a span inside a span", false;
            const size_t end = text.find('>', at);
            const std::string tag = text.substr(at, end - at + 1);
            bool known = false;
            for (const char* name : classes) known = known || tag == std::string("<span class=\"token ") + name + "\">";
            if (!known) return why = "an unknown span: " + tag, false;
            open = true;
            at = end + 1;
        } else if (text.compare(at, 7, "</span>") == 0) {
            if (!open) return why = "a span closed twice", false;
            open = false;
            at += 7;
        } else {
            if (text[at] == '\n' && open) return why = "a span runs over a line's end", false;
            if (text[at] == '<') return why = "a tag that is not a span", false;
            ++at;
        }
    }
    if (open) return why = "a span left open", false;
    return true;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// The first run of the code line that starts with `phrase`: a coloured
// line's runs all carry the line's place in the text, in the order drawn
const App::LayoutTextRun* runAt(const App& app, const std::wstring& phrase) {
    const size_t at = app.docText.find(phrase);
    if (at == std::wstring::npos) return nullptr;
    for (const auto& run : app.layoutTextRuns) {
        if (run.docStart == at) return &run;
    }
    return nullptr;
}

bool sameColour(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) {
    return hex(a) == hex(b);
}

void exported(App& app, const fs::path& fixture, const fs::path& work, const std::string& theme, bool sheetExpected) {
    const std::string source = withoutCr(readAll(fixture));
    auto parsed = parseDocument(app.parser, source, fixture.wstring());
    check(parsed.success && parsed.root, "the fixture parses");
    if (!parsed.root) return;
    app.root = parsed.root;
    app.sourceText = source;
    app.currentFile = toUtf8(fixture.wstring());
    app.layoutDirty = true;
    layoutDocument(app);

    const fs::path file = work / ("syntax-" + theme + ".html");
    check(exportHtmlFile(app, file.wstring()), theme + ": the fixture exports to HTML");
    const std::string page = withoutCr(readAll(file));

    // The blocks: mermaid is a diagram, the rest are written as code
    std::vector<Block> blocks;
    collect(app.root, blocks);
    std::vector<Block> written;
    for (const Block& b : blocks) {
        if (b.language != "mermaid") written.push_back(b);
    }
    const std::vector<std::string> out = exportedBlocks(page);
    check(written.size() == 9 && out.size() == written.size(),
          theme + ": every fenced block is in the export (" + std::to_string(out.size()) + " of " +
              std::to_string(written.size()) + ")");
    check(has(page, "<div class=\"diagram\">"), theme + ": the mermaid block is still a diagram");
    if (out.size() != written.size()) return;

    int coloured = 0;
    for (size_t i = 0; i < out.size(); ++i) {
        const std::string name = theme + ", the " + (written[i].language.empty() ? "unnamed" : written[i].language) + " block";
        check(withoutSpans(out[i]) == escaped(written[i].code), name + ": its text is the code, character for character");
        std::string why;
        check(spansAreWhole(out[i], why), name + ": its spans are whole (" + why + ")");
        const bool known = detectLanguage(toWide(written[i].language)) > 0;
        check(has(out[i], "<span") == known, name + (known ? ": has its tokens in spans" : ": is written plain, as before"));
        if (known) ++coloured;
        if (!known) check(out[i] == escaped(written[i].code), name + ": is byte for byte what it was");
    }
    check(coloured == 7, theme + ": seven blocks are in languages the page colours");

    // Tokens the report and the fixture are about
    check(has(out[0], "<span class=\"token comment\"># A comment</span>"), theme + ": a YAML comment is a comment");
    check(has(out[0], "<span class=\"token number\">8080</span>") && has(out[0], "<span class=\"token string\">&quot;tinta&quot;</span>"),
          theme + ": YAML numbers and strings are numbers and strings");
    check(has(out[1], "<span class=\"token comment\">/* A comment that starts here,</span>\n"
                      "<span class=\"token comment\">   goes on over this line: int not_code = 1;</span>\n"
                      "<span class=\"token comment\">   and ends here */</span>\n"),
          theme + ": a C++ comment over three lines is a comment on each, and nothing in it is code");
    check(has(out[1], "<span class=\"token keyword\">template</span>") && has(out[1], "<span class=\"token function\">count</span>") &&
              has(out[1], "<span class=\"token class-name\">vector</span>") && has(out[1], "<span class=\"token number\">0x1F</span>"),
          theme + ": C++ keywords, functions, types and numbers have their classes");
    check(has(out[4], "<span class=\"token control\">foreach</span>") && has(out[4], "<span class=\"token control\">continue</span>"),
          theme + ": C# control flow has its class");
    check(has(out[1], "<span class=\"token comment\">// a comment with &lt;angle&gt; &amp; ampersand</span>"),
          theme + ": signs inside a token are escaped");
    check(has(out[2], "<span class=\"token keyword\">def</span> <span class=\"token function\">greet</span>") &&
              has(out[2], "<span class=\"token string\">&quot;Hello, {name}! &lt;{i}&gt; &amp; more&quot;</span>"),
          theme + ": Python keywords, functions and strings have their classes");
    check(has(out[3], "<span class=\"token comment\">&lt;!-- a comment --&gt;</span>") && !has(out[3], "<a href"),
          theme + ": an HTML block's own tags are text");

    // The colours: the page's own, by class, in the export's style block
    struct Named {
        const char* cls;
        SyntaxTokenType type;
    };
    const Named named[] = {{"keyword", SyntaxTokenType::Keyword},   {"string", SyntaxTokenType::String},
                           {"comment", SyntaxTokenType::Comment},   {"number", SyntaxTokenType::Number},
                           {"function", SyntaxTokenType::Function}, {"class-name", SyntaxTokenType::TypeName},
                           {"control", SyntaxTokenType::ControlFlow}};
    for (const Named& n : named) {
        const std::string rule = std::string(".token.") + n.cls + "{color:" + hex(getTokenColor(app.theme, n.type)) + ";}";
        check(has(page, rule), theme + ": the export colours " + n.cls + " as the page does (" + rule + ")");
    }
    // and the page does colour them so: the word "template" is a keyword's colour
    const App::LayoutTextRun* word = runAt(app, L"template <typename");
    check(word && sameColour(word->color, getTokenColor(app.theme, SyntaxTokenType::Keyword)),
          theme + ": on the page \"template\" has the keyword colour");
    const App::LayoutTextRun* remark = runAt(app, L"# A comment");
    check(remark && sameColour(remark->color, getTokenColor(app.theme, SyntaxTokenType::Comment)),
          theme + ": and the YAML comment the comment colour");
    // The rules come before a CSS theme's sheet, which may say more
    const size_t rules = page.find(".token.keyword{color:");
    const size_t sheet = page.find("/* export-syntax test theme */");
    check(sheetExpected == (sheet != std::string::npos), theme + (sheetExpected ? ": the theme's sheet is in the export"
                                                                                 : ": no sheet of a user's theme is in the export"));
    if (sheetExpected) check(rules != std::string::npos && rules < sheet, theme + ": the page's colours stand before the sheet's own rules");
    // Inline code keeps its own colour and gets no span
    check(has(page, "<code>inline code</code>"), theme + ": inline code is as it was");
}

} // namespace

int runExportSyntaxTests(const char* fixtureFile) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const fs::path fixture = fixtureFile;
    const fs::path work = fs::current_path() / "export-syntax-work";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);

    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Export syntax tests", WS_POPUP, 0, 0, 1000, 900, nullptr, nullptr, nullptr,
                               nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1000;
    app.height = 900;
    app.readingWidthPct = 100;
    updateTextFormats(app);

    applyTheme(app, 0);
    exported(app, fixture, work, "Paper", false);
    applyTheme(app, 5);
    exported(app, fixture, work, "Midnight", false);

    // A CSS theme of the user's with token colours of its own: the page
    // takes them, and so does the export
    const fs::path themes = fs::current_path() / "themes";
    fs::create_directories(themes);
    { std::ofstream(themes / "Export syntax 341.css", std::ios::binary)
          << "/* export-syntax test theme */\n"
             "body { background: #101820; color: #e0e0e0; }\n"
             "pre { background: #0a0f14; }\n"
             ".token.keyword { color: #ff00aa; }\n"
             ".token.comment { color: #00aa55; }\n"
             ".token.string { color: #ffaa00; }\n"; }
    loadCustomThemes();
    int own = -1;
    for (int i = 0; i < themeCount(); i++) {
        if (std::wstring(themeAt(i).name) == L"Export syntax 341") own = i;
    }
    check(own >= THEME_COUNT, "the user's CSS theme is listed");
    if (own >= 0) {
        applyTheme(app, own);
        check(hex(app.theme.syntaxKeyword) == "#ff00aa" && hex(app.theme.syntaxComment) == "#00aa55",
              "the page takes the theme's token colours");
        exported(app, fixture, work, "user-css", true);
        const std::string page = readAll(work / "syntax-user-css.html");
        check(has(page, ".token.keyword{color:#ff00aa;}") && has(page, ".token.comment{color:#00aa55;}") &&
                  has(page, ".token.string{color:#ffaa00;}"),
              "the export has the theme's token colours");
    }
    applyTheme(app, 0);
    fs::remove(themes / "Export syntax 341.css", ec);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Export syntax: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

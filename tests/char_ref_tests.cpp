// #352: a character reference other than &lt; &gt; &amp; &quot; &nbsp; was
// drawn as written: &emsp; &copy; &mdash; and every number (&#8195;
// &#x2003;) stood in the page as typed. Every name HTML has, and every
// number, is now the character it stands for, in Markdown text and in raw
// HTML. A name HTML does not have, code and a fenced block stay as written.
#include "d2d_init.h"
#include "document.h"
#include "editor.h"
#include "export.h"
#include "render.h"
#include "utils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>

namespace {
namespace fs = std::filesystem;
using namespace qmd;

int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) {
        if (failures < 60) std::cerr << "FAIL char refs: " << message << '\n';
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

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Every text of the tree, code included, with a space between elements
void textOf(const Element* e, std::string& out) {
    if (!e->text.empty() && (e->type == ElementType::Text || e->type == ElementType::Code)) {
        out += e->text;
        out += ' ';
    }
    for (const auto& child : e->children) textOf(child.get(), out);
}
std::string textOf(App& app, const std::string& source) {
    auto result = app.parser.parse(source);
    check(result.success && result.root, "parses: " + source);
    std::string out;
    if (result.root) textOf(result.root.get(), out);
    return out;
}
// The same without code: inline code, fenced blocks
void proseOf(const Element* e, std::string& out) {
    if (e->type == ElementType::Code || e->type == ElementType::CodeBlock) return;
    if (e->type == ElementType::Text) {
        out += e->text;
        out += ' ';
    }
    for (const auto& child : e->children) proseOf(child.get(), out);
}
bool anyOfType(const Element* e, ElementType type) {
    if (e->type == type) return true;
    for (const auto& child : e->children)
        if (anyOfType(child.get(), type)) return true;
    return false;
}

const std::string kEmsp = "\xE2\x80\x83", kEnsp = "\xE2\x80\x82", kThinsp = "\xE2\x80\x89",
                  kCopy = "\xC2\xA9", kMdash = "\xE2\x80\x94", kRarr = "\xE2\x86\x92",
                  kFffd = "\xEF\xBF\xBD", kNbsp = "\xC2\xA0";

void snippets(App& app) {
    struct Case { const char* source; std::string want; };
    const Case cases[] = {
        {"A&emsp;B\n", "A" + kEmsp + "B"},
        {"A&ensp;B\n", "A" + kEnsp + "B"},
        {"A&thinsp;B\n", "A" + kThinsp + "B"},
        {"A&#8195;B\n", "A" + kEmsp + "B"},
        {"A&#x2003;B\n", "A" + kEmsp + "B"},
        {"A&#X2003;B\n", "A" + kEmsp + "B"},
        {"&copy; &reg; &mdash;\n", kCopy + " \xC2\xAE " + kMdash},
        {"&amp; &lt; &gt; &quot;\n", "& < > \""},
        {"&CounterClockwiseContourIntegral;\n", "\xE2\x88\xB3"},
        {"&NotEqualTilde;\n", "\xE2\x89\x82\xCC\xB8"},  // two code points
        {"&#128512;\n", "\xF0\x9F\x98\x80"},
        {"&#0; &#xD800; &#1114112;\n", kFffd + " " + kFffd + " " + kFffd},
        {"&#2;\n", kFffd},  // never one of Tinta's own stand-ins
        {"&foo; &copyx;\n", "&foo; &copyx;"},
        {"**&copy;** *&rarr;*\n", kCopy + " " + kRarr},
        {"`&copy;`\n", "&copy;"},
        {"```\n&emsp;\n```\n", "&emsp;"},
    };
    for (const Case& c : cases) {
        std::string got = textOf(app, c.source);
        // The test's own separators: one space between texts
        std::string squeezed;
        for (char ch : got) if (!(ch == ' ' && !squeezed.empty() && squeezed.back() == ' ')) squeezed += ch;
        while (!squeezed.empty() && (squeezed.back() == ' ' || squeezed.back() == '\n')) squeezed.pop_back();
        check(squeezed == c.want, std::string("text of ") + c.source + "  want [" + c.want + "] got [" + squeezed + "]");
    }
    // &nbsp; in Markdown text stays the plain space it has always been
    check(textOf(app, "A&nbsp;B\n").find("A B") == 0, "&nbsp; in text is a space, as before");
    // A ~ = or ^ written as a number marks nothing
    {
        auto result = app.parser.parse("&#61;&#61;x&#61;&#61; &#126;y&#126; &#94;z&#94;\n");
        check(result.root && !anyOfType(result.root.get(), ElementType::Highlight) &&
                  !anyOfType(result.root.get(), ElementType::Subscript) &&
                  !anyOfType(result.root.get(), ElementType::Superscript),
              "a sign written as a number opens no highlight, sub or superscript");
        std::string text;
        if (result.root) textOf(result.root.get(), text);
        check(has(text, "==x== ~y~ ^z^"), "and stays the sign: " + text);
    }
    // Raw HTML decodes every name too, with &nbsp; a no-break space
    const std::string cell = textOf(app, "<table><tr><td>&emsp;x &copy; &rarr; a&nbsp;b &foo;</td></tr></table>\n");
    check(has(cell, kEmsp + "x " + kCopy + " " + kRarr + " a" + kNbsp + "b &foo;"), "raw HTML decodes them: " + cell);
}

void fixture(App& app, const fs::path& file, const fs::path& work) {
    const std::string source = withoutCr(readAll(file));
    check(!source.empty(), "the fixture is read");
    auto parsed = parseDocument(app.parser, source, file.wstring());
    check(parsed.success && parsed.root, "the fixture parses");
    if (!parsed.root) return;
    std::string text;
    textOf(parsed.root.get(), text);
    std::string prose;
    proseOf(parsed.root.get(), prose);
    for (const char* name : {"&emsp;", "&ensp;", "&thinsp;", "&hairsp;", "&numsp;", "&mdash;", "&reg;", "&trade;",
                             "&hellip;", "&rarr;", "&times;", "&ne;", "&alpha;", "&Omega;", "&#8195;", "&#x2003;",
                             "&copy;", "&NotEqualTilde;"})
        check(!has(prose, name), std::string("the fixture's ") + name + " is decoded outside code");
    check(has(text, kEmsp), "the em spaces of the table of contents are in the text");
    check(has(text, "&foo;") && has(text, "&copyx;"), "names HTML does not have stay as written");
    check(has(text, "&copy; &emsp;"), "inline code stays as written");
    check(has(text, "&copy; &emsp; &#8195; in a fenced block"), "a fenced block stays as written");

    for (int width : {1000, 360}) {
        app.root = parsed.root;
        app.sourceText = source;
        app.currentFile = toUtf8(file.wstring());
        app.width = width;
        app.layoutDirty = true;
        layoutDocument(app);
        const std::wstring& doc = app.docText;
        const std::string w = std::to_string(width);
        check(doc.find(L"A\u2003B") != std::wstring::npos, w + ": the page has A, an em space and B");
        check(doc.find(L"\u00A9 2026") != std::wstring::npos, w + ": and the copyright sign");
        check(doc.find(L"\u20035.1 Design") != std::wstring::npos, w + ": the table's entry is indented with an em space");
        check(doc.find(L"&emsp;[") == std::wstring::npos && doc.find(L"&emsp;5") == std::wstring::npos,
              w + ": no &emsp; is drawn as written");
    }

    const fs::path html = work / "html-entities-352.html";
    check(exportHtmlFile(app, html.wstring()), "the fixture exports to HTML");
    const std::string page = withoutCr(readAll(html));
    check(has(page, "A" + kEmsp + "B"), "the HTML export has the em space as a character");
    check(has(page, kCopy + " 2026"), "and the copyright sign");
    check(!has(page, "&amp;emsp;5") && !has(page, "&amp;mdash; with"), "and no reference escaped as text");
    check(has(page, "&amp;foo;"), "a name HTML does not have is escaped as text");
    check(has(page, "&lt;") || !has(page, "<foo"), "the export still escapes");

    const fs::path docx = work / "html-entities-352.docx";
    check(exportDocxFile(app, docx.wstring()), "the fixture exports to Word");
    check(fs::exists(docx) && fs::file_size(docx) > 0, "the Word file is written");
}

} // namespace

int runCharRefTests(const char* fixtureFile) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const fs::path work = fs::current_path() / "char-ref-work";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);

    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Character reference tests", WS_POPUP, 0, 0, 1000, 900, nullptr,
                               nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1000;
    app.height = 900;
    app.readingWidthPct = 100;
    updateTextFormats(app);
    applyTheme(app, 0);

    snippets(app);
    fixture(app, fixtureFile, work);
    applyTheme(app, 5);  // a dark theme lays it out and exports it too
    fixture(app, fixtureFile, work);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Character references: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

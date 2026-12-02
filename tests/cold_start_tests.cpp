// The cold-start work (PR #344) made Tinta start faster by doing less before
// the first frame. These hold it to doing the same as before in the places
// where it at first did not:
//
// - a command line is split as CommandLineToArgvW splits it;
// - a pass that is skipped when its sign is not in the file is not skipped
//   when the sign is only written another way (an inline equation's \tag, a
//   numbered character reference in an HTML block, an escaped bracket);
// - a long table or code block laid out in steps is the table or block laid
//   out in one go: the same columns, the same margins, the same everything;
// - a saved reading position inside such a block is reached before the
//   first frame;
// - the quick look at settings.ini agrees with the full reading of it, a
//   theme of the user's that carries a built-in theme's name is told apart,
//   and a theme with no font named still gets one.
#include "command_line.h"
#include "d2d_init.h"
#include "document.h"
#include "editor.h"
#include "gdi_frame1.h"
#include "render.h"
#include "settings.h"
#include "tabs.h"
#include "utils.h"

#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <tuple>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace qmd;

int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) {
        if (failures < 60) std::cerr << "FAIL cold start: " << message << '\n';
        ++failures;
    }
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // As the app reads a document: CR LF is a newline
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        out += text[i];
    }
    return out;
}

std::string narrow(const std::wstring& text) {
    std::string out;
    for (wchar_t c : text) out += c < 128 ? (char)c : '?';
    return out;
}

// --- the command line -------------------------------------------------------

std::vector<std::wstring> shellSplit(const std::wstring& line) {
    std::vector<std::wstring> out;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(line.c_str(), &argc);
    if (!argv) return out;
    for (int i = 0; i < argc; ++i) out.push_back(argv[i]);
    LocalFree(argv);
    return out;
}

std::string shown(const std::vector<std::wstring>& args) {
    std::string out;
    for (const auto& arg : args) out += "[" + narrow(arg) + "]";
    return out;
}

void commandLines() {
    const wchar_t* lines[] = {
        LR"(tinta.exe)",
        LR"(tinta.exe file.md)",
        LR"("C:\Program Files\Tinta\tinta.exe" "C:\my docs\a.md")",
        LR"("C:\Program Files\Tinta\tinta.exe" C:\docs\a.md --edit)",
        // The program's name by its own rule
        LR"( file.md)",
        LR"("C:\Program Files\Tinta\tinta.exe"file.md)",
        LR"(ti"nta.exe" file.md)",
        LR"("C:\Program Files\Tinta\tinta.exe)",
        LR"(C:\Tools\tinta.exe	tabbed.md)",
        // Backslashes before a quote
        LR"(tinta.exe "C:\my docs\")",
        LR"(tinta.exe "C:\my docs\\" --edit)",
        LR"(tinta.exe C:\my\ docs\\a.md)",
        LR"(tinta.exe a\"b.md)",
        LR"(tinta.exe a\\"b c".md)",
        LR"(tinta.exe a\\\"b.md)",
        // Quotes in a row
        LR"(tinta.exe """C:\my docs\a.md""")",
        LR"(tinta.exe "a b""c d")",
        LR"(tinta.exe "a ""b"" c.md")",
        LR"(tinta.exe "")",
        LR"(tinta.exe file.md "")",
        LR"(tinta.exe """")",
        LR"(tinta.exe a""b)",
        // An unfinished quote, blanks at the end, the app's own flags
        LR"(tinta.exe "unfinished file.md)",
        LR"(tinta.exe file.md   )",
        LR"(tinta.exe --pos -100 50 --tabbed "C:\a b\c.md")",
        LR"(tinta.exe --exporthtml "C:\out dir\a.html" "C:\in dir\a.md")",
        LR"("tinta.exe" --new --cascade)",
    };
    for (const wchar_t* line : lines) {
        const auto ours = splitCommandLine(line), theirs = shellSplit(line);
        check(ours == theirs, "the line " + narrow(line) + " is split as Windows splits it: " + shown(ours) +
                              " against " + shown(theirs));
    }
    // The same over lines made of the characters that matter, by the thousand
    std::mt19937 random(20261201);
    const wchar_t alphabet[] = L"ab \t\"\"\\\\-/.";
    const size_t letters = sizeof(alphabet) / sizeof(alphabet[0]) - 1;
    int different = 0;
    std::string first;
    for (int n = 0; n < 40000; ++n) {
        std::wstring line;
        const size_t length = 1 + random() % 22;
        for (size_t i = 0; i < length; ++i) line += alphabet[random() % letters];
        const auto ours = splitCommandLine(line.c_str()), theirs = shellSplit(line);
        if (ours != theirs) {
            if (!different++) first = narrow(line) + ": " + shown(ours) + " against " + shown(theirs);
        }
    }
    check(different == 0, std::to_string(different) + " of 40,000 made-up lines are split otherwise, the first: " + first);
    check(splitCommandLine(nullptr).empty(), "no line has no arguments");
    const auto bare = splitCommandLine(L"");
    check(bare.size() == 1 && bare[0].empty(), "an empty line has a program name and nothing else");
}

// --- the parser's skipped passes --------------------------------------------

std::string dump(const ElementPtr& e) {
    if (!e) return "null";
    std::string out = "(" + std::to_string((int)e->type);
    if (!e->text.empty()) out += " t=" + e->text;
    if (!e->url.empty()) out += " u=" + e->url;
    if (!e->language.empty()) out += " l=" + e->language;
    if (e->alertKind) out += " alert=" + std::to_string(e->alertKind);
    for (const auto& child : e->children) out += dump(child);
    return out + ")";
}

bool anyOf(const ElementPtr& e, ElementType type) {
    if (!e) return false;
    if (e->type == type) return true;
    for (const auto& child : e->children) {
        if (anyOf(child, type)) return true;
    }
    return false;
}

bool anyAlert(const ElementPtr& e) {
    if (!e) return false;
    if (e->alertKind) return true;
    for (const auto& child : e->children) {
        if (anyAlert(child)) return true;
    }
    return false;
}

void inlineTags(App& app, const fs::path& dir) {
    const fs::path file = dir / "inline-tag.md";
    const std::string text = readFile(file);
    check(!text.empty() && text.find("$$") == text.find("`$$`") + 1 && text.find('<') == std::string::npos,
          "the fixture has inline equations, no equation of its own line and no HTML");
    auto parsed = parseDocument(app.parser, text, file.wstring());
    check(parsed.success && parsed.root, "the fixture parses");
    if (!parsed.root) return;
    check((parsed.root->docFlags & DocFlagTracked) && (parsed.root->docFlags & DocFlagMathInline) &&
              !(parsed.root->docFlags & DocFlagMathDisplay),
          "an inline equation is on record for the passes that read it");
    // @eq:e and @eq:pythagoras in words: numbered by Scholar, which reads
    // inline equations too and says so when a name is nothing's
    std::string unresolved;
    for (const auto& problem : parsed.problems) unresolved += " | " + problem;
    check(parsed.problems.empty(), "Scholar finds what @eq:e and @eq:pythagoras name:" + unresolved);
    // The same with nothing else that is numbered in the document (the
    // fixture's table has Scholar number everything as it is)
    auto bare = parseDocument(app.parser, std::string("An equation $E = mc^2 \\tag{3} \\label{eq:e}$ in a line.\n\nSee @eq:e.\n"),
                              file.wstring());
    unresolved.clear();
    for (const auto& problem : bare.problems) unresolved += " | " + problem;
    check(bare.root && bare.problems.empty(), "and in a document of two paragraphs:" + unresolved);
    app.root = parsed.root;
    app.currentFile = toUtf8(file.wstring());
    app.layoutDirty = true;
    layoutDocument(app);
    check(app.mathLabels.count(L"eq:e") == 1 && app.mathLabels.count(L"eq:pythagoras") == 1,
          "the \\label of an inline equation is collected with no $$ in the document (" +
              std::to_string(app.mathLabels.size()) + " collected)");
    check(app.mathLabels.count(L"eq:none") == 0, "and a name nothing carries is not");
    if (app.mathLabels.count(L"eq:e"))
        check(app.mathLabels[L"eq:e"].find(L'3') != std::wstring::npos, "eq:e is equation 3");
    if (app.mathLabels.count(L"eq:pythagoras"))
        check(app.mathLabels[L"eq:pythagoras"].find(L'4') != std::wstring::npos, "eq:pythagoras is equation 4");
    // @eq:e in words: numbered by Scholar, which reads inline equations too
    check(app.docText.find(L"@eq:") == std::wstring::npos,
          "@eq:e and @eq:pythagoras are resolved, not left as written");
    // A document with no equation at all still skips both passes
    auto plain = parseDocument(app.parser, std::string("# Title\n\nNo equation here.\n"), file.wstring());
    check(plain.root && !(plain.root->docFlags & (DocFlagMathInline | DocFlagMathDisplay)),
          "a document without equations has neither flag");
}

// Each block of the fixture reads the same alone, where its sign is in the
// file only as a reference or behind a backslash, and beside a paragraph
// that has every sign as a character
void hiddenSigns(App& app, const fs::path& dir) {
    const fs::path file = dir / "html-signs.md";
    const std::string text = readFile(file);
    check(!text.empty(), "the fixture is read");
    const std::string signs = "\n\nx ~a~ ==b== ^c^ [[w]] @k notes.md :rocket: y\n";
    size_t at = 0;
    int blocks = 0, emoji = 0;
    while (at < text.size()) {
        size_t end = text.find("\n\n", at);
        if (end == std::string::npos) end = text.size();
        const std::string block = text.substr(at, end - at);
        at = std::min(text.size(), end + 2);
        if (block.find_first_not_of(" \n") == std::string::npos) continue;
        ++blocks;
        auto alone = parseDocument(app.parser, block + "\n", file.wstring());
        auto beside = parseDocument(app.parser, block + signs, file.wstring());
        if (!alone.root || !beside.root || alone.root->children.empty() || beside.root->children.empty()) {
            check(false, "a block of the fixture parses: " + block.substr(0, 40));
            continue;
        }
        const std::string a = dump(alone.root->children.front()), b = dump(beside.root->children.front());
        check(a == b, "the block reads the same with and without the signs elsewhere: " + block.substr(0, 48) +
                          "\n    alone:  " + a + "\n    beside: " + b);
        if (block.find("rocket") != std::string::npos && a.find(":rocket:") == std::string::npos) ++emoji;
        if (block.find("[!NOTE]") != std::string::npos)
            check(anyAlert(alone.root), "a quote nested in an HTML block's paragraph is still a callout");
        if (block.find("Escaped page") != std::string::npos || block.find("Wiki page") != std::string::npos)
            check(anyOf(alone.root, ElementType::Link), "a wiki link written with a reference or an escape is a link: " +
                                                            block.substr(0, 30));
    }
    check(blocks >= 9, "the fixture has its blocks (" + std::to_string(blocks) + ")");
    check(emoji == 1, "the emoji written with numbered colons is an emoji");
}

// --- layout in steps --------------------------------------------------------

// What a layout came to: everything a frame is drawn from and everything a
// click, a selection or a jump is answered from. Two layouts of a document
// are the same when all of it is, to a twentieth of a pixel and what a float
// loses far down a page: one layout sums the rows' heights and the other
// goes from row to row, a float 30,000 pixels down a page is 0.002 apart
// from the next, and a table of 900 lines adds that up to a fifth of a pixel
struct Signature {
    std::wstring docText;
    std::vector<App::TextRect> textRects;
    std::vector<D2D1_RECT_F> runs;
    std::vector<D2D1_COLOR_F> runColors;
    std::vector<App::LayoutRect> boxes;
    std::vector<App::LayoutLine> rules;
    std::vector<App::TableInfo> tables;
    std::vector<App::CodeBlockInfo> code;
    std::vector<App::BlockSpan> spans;
    std::vector<App::ScrollAnchor> anchors;
    float height = 0, width = 0;
};

Signature signature(const App& app) {
    Signature s;
    s.docText = app.docText;
    s.textRects = app.textRects;
    for (const auto& run : app.layoutTextRuns) {
        s.runs.push_back(run.bounds);
        s.runColors.push_back(run.color);
    }
    s.boxes = app.layoutRects;
    s.rules = app.layoutLines;
    // The rules of a table are drawn in one colour and width and cross at
    // right angles: the order they are drawn in is not seen. They are told
    // apart by where they are
    std::sort(s.rules.begin(), s.rules.end(), [](const App::LayoutLine& a, const App::LayoutLine& b) {
        auto key = [](const App::LayoutLine& l) {
            return std::tuple<long long, long long, long long, long long>(
                std::llround(l.p1.y * 4), std::llround(l.p1.x * 4), std::llround(l.p2.y * 4), std::llround(l.p2.x * 4));
        };
        return key(a) < key(b);
    });
    s.tables = app.tableRects;
    s.code = app.codeBlocks;
    s.spans = app.blockSpans;
    s.anchors = app.scrollAnchors;
    s.height = app.contentHeight;
    s.width = app.contentWidth;
    return s;
}

bool about(float a, float b) { return std::fabs(a - b) <= 0.05f + 1e-5f * std::max(std::fabs(a), std::fabs(b)); }
bool aboutBox(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
    return about(a.left, b.left) && about(a.top, b.top) && about(a.right, b.right) && about(a.bottom, b.bottom);
}
bool aboutColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) {
    return std::fabs(a.r - b.r) < 0.004f && std::fabs(a.g - b.g) < 0.004f && std::fabs(a.b - b.b) < 0.004f &&
           std::fabs(a.a - b.a) < 0.004f;
}
std::string box(const D2D1_RECT_F& r) {
    char text[120];
    snprintf(text, sizeof(text), "%.2f,%.2f-%.2f,%.2f", r.left, r.top, r.right, r.bottom);
    return text;
}

// Empty when the two are the same layout; else what differs, and where first
std::string differences(const Signature& a, const Signature& b) {
    std::string out;
    auto counted = [&](const char* what, size_t x, size_t y) {
        if (x != y) out += std::string("; ") + std::to_string(x) + " " + what + " against " + std::to_string(y);
        return x == y;
    };
    if (a.docText != b.docText) {
        size_t i = 0;
        while (i < a.docText.size() && i < b.docText.size() && a.docText[i] == b.docText[i]) ++i;
        out += "; the text parts at " + std::to_string(i) + " of " + std::to_string(a.docText.size()) + "/" +
               std::to_string(b.docText.size()) + ": \"" + narrow(a.docText.substr(i > 12 ? i - 12 : 0, 40)) + "\" against \"" +
               narrow(b.docText.substr(i > 12 ? i - 12 : 0, 40)) + "\"";
    }
    if (counted("text rects", a.textRects.size(), b.textRects.size())) {
        for (size_t i = 0; i < a.textRects.size(); ++i) {
            const auto& x = a.textRects[i];
            const auto& y = b.textRects[i];
            if (x.docStart == y.docStart && x.docLength == y.docLength && aboutBox(x.rect, y.rect)) continue;
            out += "; text rect " + std::to_string(i) + " \"" +
                   narrow(a.docText.substr(std::min(x.docStart, a.docText.size()), std::min<size_t>(x.docLength, 24))) +
                   "\": " + box(x.rect) + " against " + box(y.rect);
            break;
        }
    }
    if (counted("runs", a.runs.size(), b.runs.size())) {
        for (size_t i = 0; i < a.runs.size(); ++i) {
            if (aboutBox(a.runs[i], b.runs[i]) && aboutColor(a.runColors[i], b.runColors[i])) continue;
            out += "; run " + std::to_string(i) + ": " + box(a.runs[i]) + " against " + box(b.runs[i]);
            break;
        }
    }
    if (counted("boxes", a.boxes.size(), b.boxes.size())) {
        for (size_t i = 0; i < a.boxes.size(); ++i) {
            const auto& x = a.boxes[i];
            const auto& y = b.boxes[i];
            if (aboutBox(x.rect, y.rect) && aboutColor(x.color, y.color) && about(x.radius, y.radius) &&
                about(x.strokeWidth, y.strokeWidth))
                continue;
            out += "; box " + std::to_string(i) + ": " + box(x.rect) + " against " + box(y.rect);
            break;
        }
    }
    if (counted("rules", a.rules.size(), b.rules.size())) {
        for (size_t i = 0; i < a.rules.size(); ++i) {
            const auto& x = a.rules[i];
            const auto& y = b.rules[i];
            if (about(x.p1.x, y.p1.x) && about(x.p1.y, y.p1.y) && about(x.p2.x, y.p2.x) && about(x.p2.y, y.p2.y) &&
                about(x.stroke, y.stroke) && aboutColor(x.color, y.color))
                continue;
            out += "; rule " + std::to_string(i) + ": " + box({x.p1.x, x.p1.y, x.p2.x, x.p2.y}) + " w" +
                   std::to_string(x.stroke) + " against " + box({y.p1.x, y.p1.y, y.p2.x, y.p2.y}) + " w" +
                   std::to_string(y.stroke);
            break;
        }
    }
    if (counted("tables", a.tables.size(), b.tables.size())) {
        for (size_t i = 0; i < a.tables.size(); ++i) {
            const auto& x = a.tables[i];
            const auto& y = b.tables[i];
            if (aboutBox(x.bounds, y.bounds) && x.tsv == y.tsv && x.fitCandidate == y.fitCandidate &&
                x.fitActive == y.fitActive && x.sourceOffset == y.sourceOffset && x.fitKey == y.fitKey)
                continue;
            out += "; table " + std::to_string(i) + ": " + box(x.bounds) + " against " + box(y.bounds) +
                   (x.tsv == y.tsv ? "" : ", other text to copy") +
                   (x.fitCandidate == y.fitCandidate ? "" : ", other fit offer") + (x.fitKey == y.fitKey ? "" : ", other key");
            break;
        }
    }
    if (counted("code blocks", a.code.size(), b.code.size())) {
        for (size_t i = 0; i < a.code.size(); ++i) {
            if (aboutBox(a.code[i].bounds, b.code[i].bounds) && a.code[i].codeText == b.code[i].codeText) continue;
            out += "; code block " + std::to_string(i) + ": " + box(a.code[i].bounds) + " against " + box(b.code[i].bounds);
            break;
        }
    }
    if (counted("block spans", a.spans.size(), b.spans.size())) {
        for (size_t i = 0; i < a.spans.size(); ++i) {
            if (a.spans[i].sourceOffset == b.spans[i].sourceOffset && about(a.spans[i].top, b.spans[i].top) &&
                about(a.spans[i].bottom, b.spans[i].bottom))
                continue;
            out += "; block " + std::to_string(i) + ": " + std::to_string(a.spans[i].top) + " to " +
                   std::to_string(a.spans[i].bottom) + " against " + std::to_string(b.spans[i].top) + " to " +
                   std::to_string(b.spans[i].bottom);
            break;
        }
    }
    if (counted("anchors", a.anchors.size(), b.anchors.size())) {
        for (size_t i = 0; i < a.anchors.size(); ++i) {
            if (a.anchors[i].sourceOffset == b.anchors[i].sourceOffset && about(a.anchors[i].renderedY, b.anchors[i].renderedY))
                continue;
            out += "; anchor " + std::to_string(i) + ": " + std::to_string(a.anchors[i].renderedY) + " against " +
                   std::to_string(b.anchors[i].renderedY);
            break;
        }
    }
    if (!about(a.height, b.height)) out += "; height " + std::to_string(a.height) + " against " + std::to_string(b.height);
    if (!about(a.width, b.width)) out += "; width " + std::to_string(a.width) + " against " + std::to_string(b.width);
    return out;
}

void open(App& app, const fs::path& file) {
    const std::string text = readFile(file);
    auto parsed = parseDocument(app.parser, text, file.wstring());
    check(parsed.success && parsed.root, "the fixture parses: " + file.filename().string());
    app.root = parsed.root;
    app.currentFile = toUtf8(file.wstring());
    app.scrollY = app.targetScrollY = 0;
    app.pendingScrollRestore = -1.0f;
    app.layoutDirty = true;
}

// One go against steps, in the two ways the app takes steps: to the end at
// once (a search, a jump) and a few milliseconds at a time (the idle window)
void sameInSteps(App& app, const std::string& what) {
    app.layoutDirty = true;
    layoutDocument(app);
    const Signature whole = signature(app);
    const size_t runs = app.layoutTextRuns.size();

    app.layoutDirty = true;
    layoutDocumentViewportFirst(app);
    check(!app.layoutComplete && app.layoutTextRuns.size() < runs, what + ": the first step stops inside the long block");
    ensureLayoutComplete(app);
    std::string differs = differences(whole, signature(app));
    check(app.layoutComplete && differs.empty(), what + ": finished at once it is the one-go layout; differing:" + differs);

    app.layoutDirty = true;
    layoutDocumentViewportFirst(app);
    int steps = 0;
    while (!layoutDocumentContinue(app, 1500) && steps < 100000) ++steps;
    differs = differences(whole, signature(app));
    check(app.layoutComplete && differs.empty(),
          what + ": finished in " + std::to_string(steps) + " short steps it is the one-go layout; differing:" + differs);
}

// How many rects hold the characters of `phrase`: one when it is on one line
int rowsOf(const App& app, const std::wstring& phrase) {
    const size_t at = app.docText.find(phrase);
    if (at == std::wstring::npos) return 0;
    std::vector<long long> tops;
    for (const auto& rect : app.textRects) {
        if (rect.docStart + rect.docLength <= at || rect.docStart >= at + phrase.size()) continue;
        const long long top = std::llround(rect.rect.top);
        if (std::find(tops.begin(), tops.end(), top) == tops.end()) tops.push_back(top);
    }
    return (int)tops.size();
}

void steps(App& app, const fs::path& dir) {
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (int width : {1000, 440}) {
            app.width = width;
            const std::string where = " (theme " + std::to_string(theme) + ", " + std::to_string(width) + " wide)";
            open(app, dir / "long-table.md");
            sameInSteps(app, "the long table" + where);
            for (bool wrap : {true, false}) {
                app.wrapCode = wrap;
                open(app, dir / "long-code.md");
                sameInSteps(app, std::string("the long code block, ") + (wrap ? "wrapped" : "not wrapped") + where);
            }
            app.wrapCode = true;
        }
    }
    app.width = 1000;
    applyTheme(app, 0);

    // The cells the first sample of rows did not show: laid out in steps,
    // each is still on one line of its column
    open(app, dir / "long-table.md");
    layoutDocumentViewportFirst(app);
    check(!app.layoutComplete, "the table is laid out in steps here");
    ensureLayoutComplete(app);
    check(rowsOf(app, L"Blocked upstream") == 1, "\"Blocked upstream\" among the short states is on one line");
    check(rowsOf(app, L"see the release checklist") == 1, "the English cell among the Chinese is on one line");
    check(rowsOf(app, L"1,234,567,890.25") == 1, "the long number is on one line");
    check(rowsOf(app, L"first") == 1 && app.docText.find(L"--exporthtml out.html") != std::wstring::npos,
          "the cell with inline code is on one line");
    check(app.tableRects.size() == 2 && app.tableRects[0].bounds.right <= 1000.0f,
          "both tables are on record and the long one is inside the page");

    // A folder's tinta.css gives the long blocks margins and a width, as it
    // gives them to short ones
    const fs::path styled = dir / "styled";
    fs::create_directories(styled);
    fs::copy_file(dir / "long-table.md", styled / "long-table.md", fs::copy_options::overwrite_existing);
    fs::copy_file(dir / "long-code.md", styled / "long-code.md", fs::copy_options::overwrite_existing);
    open(app, dir / "long-code.md");
    layoutDocument(app);
    const D2D1_RECT_F plainCode = app.codeBlocks.empty() ? D2D1_RECT_F{} : app.codeBlocks[0].bounds;
    open(app, dir / "long-table.md");
    layoutDocument(app);
    const D2D1_RECT_F plainTable = app.tableRects.empty() ? D2D1_RECT_F{} : app.tableRects[0].bounds;
    { std::ofstream(styled / "tinta.css", std::ios::binary)
          << "pre { margin-left: 40px; margin-right: 24px; }\ntable { margin-left: 30px; max-width: 420px; }\n"; }
    applyTheme(app, 0);
    open(app, styled / "long-code.md");
    sameInSteps(app, "the long code block under a folder's tinta.css");
    check(app.folderSheetPath == (styled / "tinta.css").wstring(), "the folder's sheet styles the document");
    layoutDocumentViewportFirst(app);
    ensureLayoutComplete(app);
    if (!app.codeBlocks.empty()) {
        const D2D1_RECT_F box = app.codeBlocks[0].bounds;
        check(box.left > plainCode.left + 30.0f && box.right < plainCode.right - 15.0f,
              "laid out in steps the block keeps the sheet's margins: " + std::to_string(box.left) + " to " +
                  std::to_string(box.right) + " against " + std::to_string(plainCode.left) + " to " +
                  std::to_string(plainCode.right));
    } else {
        check(false, "the code block is on record");
    }
    open(app, styled / "long-table.md");
    sameInSteps(app, "the long table under a folder's tinta.css");
    layoutDocumentViewportFirst(app);
    ensureLayoutComplete(app);
    if (!app.tableRects.empty()) {
        const D2D1_RECT_F box = app.tableRects[0].bounds;
        check(box.left > plainTable.left + 20.0f && box.right - box.left < plainTable.right - plainTable.left,
              "laid out in steps the table keeps the sheet's margin and max-width: " + std::to_string(box.left) +
                  " to " + std::to_string(box.right) + " against " + std::to_string(plainTable.left) + " to " +
                  std::to_string(plainTable.right));
    } else {
        check(false, "the table is on record");
    }
    applyTheme(app, 0);

    // A reading position far inside the one long block: the first layout
    // goes on to it, so the first frame is drawn there
    open(app, dir / "long-code.md");
    layoutDocument(app);
    const float whole = app.contentHeight;
    const float place = whole * 0.6f;
    check(place > (float)app.height * 3.0f, "the place to come back to is well past the first step");
    open(app, dir / "long-code.md");
    app.pendingScrollRestore = place;
    layoutDocumentViewportFirst(app);
    check(app.layoutComplete || app.contentHeight >= place + (float)app.height,
          "the first layout reaches a saved place inside the long block: " + std::to_string(app.contentHeight) +
              " laid out, " + std::to_string(place) + " wanted");
    check(!app.layoutComplete, "without laying out the whole document for it");
    app.pendingScrollRestore = -1.0f;
    ensureLayoutComplete(app);
    check(std::fabs(app.contentHeight - whole) < 0.01f, "and the rest follows to the same height");
}

// --- settings, themes, fonts ------------------------------------------------

void settingsAgree() {
    const std::wstring path = getSettingsPath();
    check(!path.empty(), "the test has a settings.ini of its own");
    if (path.empty()) return;
    std::string kept;
    {
        std::ifstream in(fs::path(path), std::ios::binary);
        kept.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    struct Case {
        const char* text;
        bool open;
        const char* what;
    };
    const Case cases[] = {
        {"[Settings]\nopenInTabs=1\n", true, "set"},
        {"[Settings]\nopenInTabs=0\n", false, "cleared"},
        {"[Settings]\nthemeIndex=0\n", true, "not named"},
        {"[Settings]\r\nopenInTabs=0\r\n", false, "cleared, with CR LF"},
        {"[Settings]\nopenInTabs=1\nzoomFactor=1\nopenInTabs=0\n", false, "set, then cleared"},
        {"[Settings]\nopenInTabs=0\nzoomFactor=1\nopenInTabs=1\n", true, "cleared, then set"},
        {"[Settings]\nopenInTabs=0", false, "cleared on a last line without a newline"},
        {"[Settings]\nreopenInTabs=0\nopenInTabsToo=0\n", true, "named only inside other names"},
    };
    for (const Case& c : cases) {
        { std::ofstream(fs::path(path), std::ios::binary | std::ios::trunc) << c.text; }
        const bool quick = fastReadOpenInTabs(), full = loadSettings().openInTabs;
        check(quick == full && full == c.open,
              std::string("openInTabs ") + c.what + ": the quick look says " + (quick ? "1" : "0") + ", the full reading " +
                  (full ? "1" : "0"));
    }
    { std::ofstream(fs::path(path), std::ios::binary | std::ios::trunc) << kept; }
}

void themeChoices(App& app) {
    const std::string paper = themeNameAt(0), other = themeNameAt(4);
    check(!paper.empty() && !other.empty() && THEME_COUNT >= 5, "the built-in themes have names");
    check(themeChoiceIsBuiltin(paper, 0), "a built-in theme at its own index is built in");
    check(themeChoiceIsBuiltin(other, 0), "and at another built-in index, when the list was in another order");
    check(themeChoiceIsBuiltin("", 3), "and by index alone, in a file from before themes had names");
    check(!themeChoiceIsBuiltin(paper, THEME_COUNT), "a built-in theme's name at the first index past them is a theme of the user's");
    check(!themeChoiceIsBuiltin(other, THEME_COUNT + 7), "and at any index past them");
    check(!themeChoiceIsBuiltin("", THEME_COUNT), "an index past them with no name is the user's too");
    check(!themeChoiceIsBuiltin("No such theme 344", 1), "a name no built-in theme has is not built in");
    check(!themeChoiceIsBuiltin(paper, -1), "nor is a choice with no index");

    // A theme with no face named has none installed and gets the stand-ins
    const wchar_t* body = installedFace(app, L"", false);
    const wchar_t* mono = installedFace(app, L"", true);
    check(body && body[0], "a theme with an empty font gets a body face");
    check(mono && mono[0], "and one with an empty codefont a code face");
    const wchar_t* none = installedFace(app, nullptr, true);
    check(none && none[0], "as does one with none at all");
    const wchar_t* segoe = installedFace(app, L"Segoe UI", false);
    check(segoe && std::wstring(segoe) == L"Segoe UI", "an installed face is itself");
}

void gdiFrame1Path(const fs::path& dir) {
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"GDI Frame 1 tests", WS_POPUP, 0, 0, 1000, 800,
                               nullptr, nullptr, nullptr, nullptr);
    check(app.hwnd != nullptr, "GDI Frame 1 test window created");
    if (!app.hwnd) return;

    app.deferD2DInit = true;
    app.width = 1000;
    app.height = 800;
    app.readingWidthPct = 100;
    check(initD2D(app), "initD2D succeeds when D2D factory creation is deferred");
    check(app.d2dFactory == nullptr, "deferred initD2D leaves d2dFactory null");
    check(app.dwriteFactory != nullptr, "deferred initD2D creates dwriteFactory");
    check(app.renderTarget == nullptr, "deferred initD2D leaves renderTarget null");

    updateTextFormats(app);
    applyTheme(app, 0);
    tabsInit(app);

    // 1. Start Page renders via DirectWrite-to-GDI DIB without D2D
    app.currentFile.clear();
    app.root.reset();
    app.startPageShowing = true;
    app.gdiFrame1Active = true;
    check(gdiFrame1CanPaint(app), "Start Page qualifies for GDI Frame 1");
    check(gdiFrame1Render(app, nullptr), "Start Page renders via GDI Frame 1");
    check(app.d2dFactory == nullptr && app.renderTarget == nullptr,
          "Start Page GDI Frame 1 never initializes D2D");
    check(!app.startPageHits.empty() && !app.tabHits.empty(),
          "Start Page GDI Frame 1 populates interactive hit rects");
    const fs::path startPng = dir / "gdi-frame1-start.png";
    check(gdiFrame1SavePng(app, startPng) && fs::exists(startPng) && fs::file_size(startPng) > 100,
          "Start Page GDI Frame 1 exports a non-empty PNG");

    // 2. Plain Markdown reading document renders via GDI Frame 1 without D2D
    // (no emoji in it: a frame with a glyph in colour is left to Direct2D,
    // see first_frame_tests.cpp)
    const std::string docMd =
        "# Heading One\n\n"
        "A paragraph with **bold**, *italic*, `inline code` and ~~strike~~.\n\n"
        "> A callout quote with a [link](https://example.com).\n\n"
        "- First bullet\n- [x] Checked task\n\n"
        "| Col A | Col B |\n|---|---|\n| 1 | 2 |\n\n"
        "```cpp\nint main() { return 0; }\n```\n";
    auto parsed = parseDocument(app.parser, docMd, (dir / "plain.md").wstring());
    check(parsed.success && parsed.root, "plain reading fixture parses");
    app.root = parsed.root;
    app.currentFile = toUtf8((dir / "plain.md").wstring());
    app.startPageShowing = false;
    app.layoutDirty = true;
    app.scrollY = app.targetScrollY = 0;
    check(gdiFrame1CanPaint(app), "plain Markdown reading view qualifies for GDI Frame 1");
    check(gdiFrame1Render(app, nullptr), "plain Markdown renders via GDI Frame 1");
    check(app.d2dFactory == nullptr && app.renderTarget == nullptr,
          "plain Markdown GDI Frame 1 never initializes D2D");
    check(app.drawCalls > 1 && !app.tabHits.empty(),
          "plain Markdown GDI Frame 1 emits draw calls and title bar hits");
    const fs::path docPng = dir / "gdi-frame1-doc.png";
    check(gdiFrame1SavePng(app, docPng) && fs::exists(docPng) && fs::file_size(docPng) > 100,
          "plain Markdown GDI Frame 1 exports a non-empty PNG");

    // 3. Fallback gates reject unsupported modes, overlays, tabs, images, Mermaid, PlantUML
    app.editMode = true;
    check(!gdiFrame1CanPaint(app), "edit mode falls back to D2D");
    app.editMode = false;

    app.showSearch = true;
    check(!gdiFrame1CanPaint(app), "find bar overlay falls back to D2D");
    app.showSearch = false;

    app.showSettings = true;
    check(!gdiFrame1CanPaint(app), "settings overlay falls back to D2D");
    app.showSettings = false;

    app.showToc = true;
    check(!gdiFrame1CanPaint(app), "TOC side panel falls back to D2D");
    app.showToc = false;

    app.showContextMenu = true;
    check(!gdiFrame1CanPaint(app), "context menu falls back to D2D");
    app.showContextMenu = false;

    const auto savedTabs = app.tabs;
    app.tabs.resize(2);
    check(!gdiFrame1CanPaint(app), "multi-tab strip falls back to D2D");
    app.tabs = savedTabs;

    auto checkDocFallsBack = [&](const char* label, const std::string& md, uint32_t expectedFlag) {
        auto res = parseDocument(app.parser, md, (dir / "fallback.md").wstring());
        check(res.success && res.root, std::string(label) + " parses");
        if (!res.root) return;
        check((res.root->docFlags & expectedFlag) != 0, std::string(label) + " sets expected docFlag");
        app.root = res.root;
        app.layoutDirty = true;
        check(!gdiFrame1CanPaint(app), std::string(label) + " falls back to D2D");
    };
    checkDocFallsBack("image document", "![alt](pic.png)\n", DocFlagImage);
    checkDocFallsBack("Mermaid document", "```mermaid\ngraph LR\nA --> B\n```\n", DocFlagMermaid);
    checkDocFallsBack("PlantUML document", "```plantuml\n@startuml\nA -> B\n@enduml\n```\n", DocFlagPlantUml);

    // 4. Promotion to Direct2D releases GDI state and lazily creates factory + target
    gdiFrame1Release(app);
    check(!app.gdiFrame1Active && !app.gdiFrame1State, "gdiFrame1Release clears GDI state");
    check(createRenderTarget(app), "createRenderTarget lazily initializes D2D after deferred startup");
    check(app.d2dFactory != nullptr && app.renderTarget != nullptr,
          "lazy D2D promotion populates d2dFactory and renderTarget");

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
}

} // namespace

int runColdStartTests(const char* fixtureDir) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const fs::path dir = fs::current_path() / "cold-start-work";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::copy(fixtureDir, dir, fs::copy_options::recursive, ec);
    check(!ec, "the fixture folder copies");

    commandLines();
    settingsAgree();

    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Cold start tests", WS_POPUP, 0, 0, 1000, 900, nullptr, nullptr, nullptr,
                               nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1000;
    app.height = 900;
    app.readingWidthPct = 100;
    updateTextFormats(app);
    applyTheme(app, 0);

    themeChoices(app);
    inlineTags(app, dir);
    hiddenSigns(app, dir);
    steps(app, dir);
    gdiFrame1Path(dir);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Cold start: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

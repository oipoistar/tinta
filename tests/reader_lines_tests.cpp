// The optional numbers of the source lines (#374): one for each block, each
// list item and each line of code, on the row where that line's text starts
#include "d2d_init.h"
#include "document.h"
#include "folding.h"
#include "frame_preview.h"
#include "overlays.h"
#include "reader_paint.h"
#include "render.h"
#include "settings.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (ok) return;
    if (failures < 40) std::cerr << "FAIL source lines: " << message << '\n';
    ++failures;
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

// The numbers a painter is asked for
struct Recorder final : ReaderPainter {
    std::vector<std::pair<int, float>> labels;  // and the middle of each on the page
    float scroll = 0.0f;
    void fill(D2D1_RECT_F, float, D2D1_COLOR_F) override {}
    void label(const wchar_t* text, D2D1_RECT_F box, D2D1_COLOR_F) override {
        labels.push_back({_wtoi(text), (box.top + box.bottom) * 0.5f + scroll});
    }
    void mark(D2D1_ELLIPSE, bool, D2D1_COLOR_F) override {}
    void line(D2D1_POINT_2F, D2D1_POINT_2F, D2D1_COLOR_F, float) override {}
};

std::vector<std::string> linesOf(const std::string& source) {
    std::vector<std::string> lines(1);
    for (char c : source) {
        if (c == '\n') lines.emplace_back();
        else lines.back() += c;
    }
    return lines;
}

// The N of the first "Line N" in a text, or 0
int namedLine(const std::string& text) {
    const size_t at = text.find("Line ");
    return at == std::string::npos ? 0 : std::atoi(text.c_str() + at + 5);
}

// Which lines of the source have a number: those that name themselves, and
// the blank ones in a fence
std::set<int> numberedLines(const std::string& source) {
    std::set<int> expected;
    bool fenced = false, diagram = false;
    const auto lines = linesOf(source);
    for (size_t i = 0; i < lines.size(); ++i) {
        const int number = (int)i + 1;
        const size_t text = lines[i].find_first_not_of("> \t-");
        const std::string rest = text == std::string::npos ? std::string() : lines[i].substr(text);
        const bool fence = rest.rfind("```", 0) == 0 || rest.rfind("~~~", 0) == 0;
        if (fence) {
            fenced = !fenced;
            diagram = fenced && rest.find("mermaid") != std::string::npos;
        }
        const int named = namedLine(lines[i]);
        if (named) check(named == number, "the fixture's line " + std::to_string(number) + " names itself");
        if (named || (fenced && !fence && !diagram && rest.empty())) expected.insert(number);
    }
    return expected;
}

void show(App& app, const fs::path& file, const std::string& source) {
    app.sourceText = source;
    auto parsed = parseDocument(app.parser, app.sourceText, file.wstring());
    check(parsed.success && parsed.root, file.filename().string() + " parses");
    app.root = parsed.root;
    app.currentFile = toUtf8(file.wstring());
    app.startPageShowing = false;
    app.clearLayoutCache();
    app.layoutDirty = true;
    app.scrollX = app.scrollY = app.targetScrollY = 0;
}

// Every number the page shows from its top to its end
std::map<int, float> numbersOnPage(App& app, const std::string& where) {
    std::map<int, float> shown;
    for (float scroll = 0.0f;; scroll += app.height * 0.4f) {
        app.scrollY = scroll;
        Recorder recorder;
        recorder.scroll = scroll;
        paintReaderLines(app, recorder);
        float last = -1.0f;
        for (const auto& [number, y] : recorder.labels) {
            check(y > last, "numbers run down the page" + where);
            last = y;
            const auto known = shown.emplace(number, y);
            check(std::fabs(known.first->second - y) < 0.1f, "line " + std::to_string(number) + " keeps its number's place" + where);
        }
        if (scroll > app.contentHeight) break;
    }
    app.scrollY = 0.0f;
    return shown;
}

// What the page says at a height, and only its first words
std::string rowAt(const App& app, float y, std::string& opening) {
    std::wstring text;
    for (const auto& item : app.textRects) {
        if (item.rect.top > y || item.rect.bottom <= y) continue;
        const std::wstring words = app.docText.substr(item.docStart, item.docLength);
        if (text.empty()) opening = toUtf8(words);
        text += words + L" ";
    }
    while (!opening.empty() && opening.back() == ' ') opening.pop_back();
    return toUtf8(text);
}

// Whether a line of the source opens with these words, after its markers
bool opensWith(const std::string& line, const std::string& words) {
    const size_t at = words.empty() ? std::string::npos : line.find(words);
    return at != std::string::npos && line.substr(0, at).find_first_not_of(" \t>#*-|[]x.0123456789") == std::string::npos;
}

void checkPage(App& app, const std::string& where, bool all = true) {
    const auto expected = numberedLines(app.sourceText);
    const auto lines = linesOf(app.sourceText);
    const auto shown = numbersOnPage(app, where);
    for (int number : expected) {
        if (all) check(shown.count(number) == 1, "line " + std::to_string(number) + " has its number" + where);
    }
    float last = -1.0f;
    for (const auto& [number, y] : shown) {
        const std::string name = "the number of line " + std::to_string(number);
        check(expected.count(number) == 1, name + " is one to show" + where);
        check(y > last, name + " comes after the one before" + where);
        last = y;
        const std::string& line = lines[number - 1];
        if (line.find("%%") != std::string::npos || line[0] == '<') continue;  // beside a diagram and a list in HTML
        std::string opening;
        const std::string row = rowAt(app, y, opening);
        // In a narrow window the row may end before the line's name for itself
        if (namedLine(line)) {
            check(namedLine(row) == number || (!namedLine(row) && opensWith(line, opening)),
                  name + " is beside that line, not \"" + row + "\"" + where);
        } else {
            check(row.empty(), name + " is beside a blank row, not \"" + row + "\"" + where);
        }
    }
    // In the source's order, each with its line's own place
    const auto& marks = app.readerLineMarks;
    for (size_t i = 0; i < marks.size(); ++i) {
        const auto newlines = std::count(app.sourceText.begin(), app.sourceText.begin() + marks[i].sourceOffset, '\n');
        check(marks[i].sourceLine == 1 + (unsigned)newlines, "a mark's place is on its line" + where);
        check(i == 0 || (marks[i - 1].sourceLine < marks[i].sourceLine && marks[i - 1].top <= marks[i].top),
              "marks go on down the page" + where);
    }
}

bool sameMarks(const std::vector<App::ReaderLine>& a, const std::vector<App::ReaderLine>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const App::ReaderLine& x, const App::ReaderLine& y) {
        return x.sourceOffset == y.sourceOffset && x.firstRun == y.firstRun && x.sourceLine == y.sourceLine &&
               std::fabs(x.top - y.top) < 0.05f;
    });
}

// A block longer than the window is laid out in parts, by code of its own
void longBlock(App& app, const fs::path& file, const std::string& source) {
    std::string text = source + "\n## Line " + std::to_string(std::count(source.begin(), source.end(), '\n') + 2) + "\n\n";
    for (const char* fence : {"```\n", "```cpp\n"}) {
        text += fence;
        text += "\n";
        for (int i = 0; i < 400; ++i) {
            const auto number = std::to_string(1 + std::count(text.begin(), text.end(), '\n'));
            text += i % 7 == 3 ? "\n" : "// Line " + number + (i % 11 == 5 ? std::string(180, 'x') : "") + "\n";
        }
        text += "```\n\n";
    }
    text += "Line " + std::to_string(1 + std::count(text.begin(), text.end(), '\n')) + ", the end\n";
    for (int width : {1050, 430}) {
        const std::string where = " (long code, " + std::to_string(width) + ")";
        app.width = width;
        show(app, file, text);
        layoutDocument(app);
        checkPage(app, where);
        const auto whole = app.readerLineMarks;
        app.clearLayoutCache();
        app.layoutDirty = true;
        layoutDocumentViewportFirst(app);
        const size_t early = app.readerLineMarks.size();
        check(!app.layoutComplete && early > 10 && early < whole.size(), "the first frame lays out a part" + where);
        // What that part shows is where it stays
        Recorder first, later;
        paintReaderLines(app, first);
        while (!layoutDocumentContinue(app, 200)) {}
        paintReaderLines(app, later);
        check(!first.labels.empty() && first.labels == later.labels, "the first frame's numbers stay in place" + where);
        check(sameMarks(app.readerLineMarks, whole), "laid out in parts, the numbers are the same" + where);
    }
}

void otherDocuments(App& app, const fs::path& dir) {
    app.width = 1050;
    show(app, dir / "notes.txt", "\n\nLine 3 of a text file\n\n\tLine 5\n");
    layoutDocument(app);
    std::vector<int> numbers;
    for (const auto& [number, y] : numbersOnPage(app, " (text file)")) numbers.push_back(number);
    check(numbers == std::vector<int>({1, 2, 3, 4, 5}), "a text file has a number for each line from its first");
    // A diagram that cannot be drawn shows its source
    show(app, dir / "broken.mmd", "\nLine 2 is no diagram\nLine 3\n");
    layoutDocument(app);
    numbers.clear();
    for (const auto& [number, y] : numbersOnPage(app, " (diagram file)")) numbers.push_back(number);
    check(numbers == std::vector<int>({1, 2, 3}), "so does the source of a diagram that cannot be drawn");
    show(app, dir / "empty.md", "- a\n-\n\n```\n```\n\nend\n");
    layoutDocument(app);
    numbers.clear();
    for (const auto& [number, y] : numbersOnPage(app, " (empty)")) numbers.push_back(number);
    check(numbers == std::vector<int>({1, 7}), "an empty item and an empty block have no number and take none from others");
}
}  // namespace

int runReaderLinesTests(const char* fixture) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Source line tests", WS_POPUP, 0, 0, 1050, 800,
                               nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.height = 800;
    app.readerLines = true;
    app.foldSections = false;
    const fs::path file = fixture;
    const std::string source = readFile(file);

    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (float scale : {1.0f, 1.5f}) {
            for (float zoom : {1.0f, 0.7f, 1.6f}) {
                app.contentScale = scale;
                app.zoomFactor = zoom;
                updateTextFormats(app);
                for (int width : {1050, 430}) {
                    for (bool wrap : {true, false}) {
                        app.width = (int)(width * scale);
                        app.wrapCode = wrap;
                        const std::string where = " (theme " + std::to_string(theme) + ", width " + std::to_string(app.width) +
                                                  ", scale " + std::to_string(scale).substr(0, 3) + ", zoom " +
                                                  std::to_string(zoom).substr(0, 3) + (wrap ? ", wrapped)" : ")");
                        show(app, file, source);
                        layoutDocument(app);
                        checkPage(app, where);
                        if (scale != 1.0f || zoom != 1.0f || !wrap) continue;
                        for (int part = 0; part < 3; ++part) {
                            app.scrollY = part * 700.0f;
                            check(saveFramePreview(app, "numbers-" + std::to_string(theme) + "-" + std::to_string(width) + "-" +
                                                            std::to_string(part) + ".png", [&] { renderReaderLines(app); }),
                                  "the preview is saved" + where);
                        }
                        app.scrollY = 0.0f;
                    }
                }
            }
        }
    }
    app.contentScale = app.zoomFactor = 1.0f;
    app.wrapCode = true;
    updateTextFormats(app);

    // A folded section takes its numbers with it
    app.width = 1050;
    app.foldSections = true;
    show(app, file, source);
    layoutDocument(app);
    const auto open = numbersOnPage(app, " (unfolded)");
    check(app.headings.size() > 2, "the fixture has sections");
    toggleFold(app, app.headings[2].id);
    layoutDocument(app);
    const auto folded = numbersOnPage(app, " (folded)");
    check(open.count(41) && !folded.count(41) && !folded.count(57) && folded.count(38) && folded.count(60) && folded.count(102),
          "a folded section's lines have no numbers and those after it keep theirs");
    checkPage(app, " (folded)", false);
    app.foldSections = false;

    longBlock(app, file, source);
    otherDocuments(app, file.parent_path());

    // Not kept for a reader who has them off, nor while editing
    show(app, file, source);
    app.editMode = true;
    layoutDocument(app);
    check(app.readerLineMarks.empty(), "no numbers beside the editor's preview");
    app.editMode = false;
    app.readerLines = false;
    app.layoutDirty = true;
    layoutDocument(app);
    check(app.readerLineMarks.empty() && app.readerLineMarks.capacity() == 0, "nothing is kept with the numbers off");
    Recorder none;
    paintReaderLines(app, none);
    check(none.labels.empty(), "and nothing is drawn");

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Source lines: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

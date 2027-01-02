// #340: the reading view kept every run's shaped text layout for as long as
// a document was open, some 19 KB a run: a 2.9 MB file held 1.8 GB. Past a
// budget of shaped layouts, the runs far from the window now get a twin
// that DirectWrite has not shaped yet (render.h, restTextLayouts).
//
// A twin must be the layout it stands for. For every fixture, every run's
// layout is read out in full before and after (its metrics, its lines, its
// glyph runs with their glyphs, advances and offsets, its underlines, where
// its letters are) and the two readings must be the same, byte for byte.
// Then the budget: a long document keeps few shaped layouts and much less
// memory, the runs near the window are left alone, a short document is not
// touched at all, and the editor's views are left out.
#include "d2d_init.h"
#include "document.h"
#include "editor.h"
#include "frame_preview.h"
#include "render.h"
#include "utils.h"

#include <dwrite_2.h>
#include <psapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) {
        if (failures < 60) std::cerr << "FAIL text layout rest: " << message << '\n';
        ++failures;
    }
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}

std::string narrow(const std::wstring& text) {
    std::string out;
    for (wchar_t c : text) out += c >= 32 && c < 127 ? (char)c : '?';
    return out;
}

// Everything a layout draws and answers with, as bytes
class Reading final : public IDWriteTextRenderer {
public:
    std::string bytes;
    template <typename T> void put(const T& value) { bytes.append(reinterpret_cast<const char*>(&value), sizeof(T)); }
    void put(const void* data, size_t size) { bytes.append(static_cast<const char*>(data), size); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDWritePixelSnapping) || iid == __uuidof(IDWriteTextRenderer)) {
            *out = static_cast<IDWriteTextRenderer*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override {
        *disabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
        *transform = DWRITE_MATRIX{1, 0, 0, 1, 0, 0};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixels) override {
        *pixels = 1.0f;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE mode, const DWRITE_GLYPH_RUN* run,
                                           const DWRITE_GLYPH_RUN_DESCRIPTION* description, IUnknown* effect) override {
        put('G');
        put(x);
        put(y);
        put(mode);
        put(run->fontEmSize);
        put(run->glyphCount);
        put(run->isSideways);
        put(run->bidiLevel);
        put(run->glyphIndices, run->glyphCount * sizeof(UINT16));
        put(run->glyphAdvances, run->glyphCount * sizeof(FLOAT));
        if (run->glyphOffsets) put(run->glyphOffsets, run->glyphCount * sizeof(DWRITE_GLYPH_OFFSET));
        // The face, by what it is: its glyph count, its metrics and its files' count
        DWRITE_FONT_METRICS metrics{};
        run->fontFace->GetMetrics(&metrics);
        put(metrics);
        put(run->fontFace->GetGlyphCount());
        put(run->fontFace->GetSimulations());
        put(run->fontFace->GetIndex());
        put(description->textPosition);
        put(description->stringLength);
        put(description->string, description->stringLength * sizeof(wchar_t));
        put(effect != nullptr);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT x, FLOAT y, const DWRITE_UNDERLINE* line, IUnknown*) override {
        put('U');
        put(x);
        put(y);
        put(line->width);
        put(line->thickness);
        put(line->offset);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT x, FLOAT y, const DWRITE_STRIKETHROUGH* line, IUnknown*) override {
        put('S');
        put(x);
        put(y);
        put(line->width);
        put(line->thickness);
        put(line->offset);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT x, FLOAT y, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override {
        put('O');
        put(x);
        put(y);
        return S_OK;
    }
};

std::string readingOf(IDWriteTextLayout* layout) {
    Reading reading;
    if (!layout) return reading.bytes;
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    reading.put(metrics);
    DWRITE_OVERHANG_METRICS overhang{};
    layout->GetOverhangMetrics(&overhang);
    reading.put(overhang);
    UINT32 lineCount = 0;
    layout->GetLineMetrics(nullptr, 0, &lineCount);
    std::vector<DWRITE_LINE_METRICS> lines(lineCount);
    UINT32 length = 0;
    if (lineCount && SUCCEEDED(layout->GetLineMetrics(lines.data(), lineCount, &lineCount))) {
        for (const auto& line : lines) {
            reading.put(line.length);
            reading.put(line.trailingWhitespaceLength);
            reading.put(line.newlineLength);
            reading.put(line.height);
            reading.put(line.baseline);
            length += line.length;
        }
    }
    reading.put(layout->GetMaxWidth());
    reading.put(layout->GetMaxHeight());
    reading.put(layout->GetTextAlignment());
    reading.put(layout->GetParagraphAlignment());
    reading.put(layout->GetWordWrapping());
    // Where its letters are: the first, the last, and every fifth between
    for (UINT32 at = 0; at <= length; at += (at + 5 > length && at < length) ? length - at : 5) {
        FLOAT x = 0, y = 0;
        DWRITE_HIT_TEST_METRICS hit{};
        layout->HitTestTextPosition(at, FALSE, &x, &y, &hit);
        reading.put(x);
        reading.put(y);
        reading.put(hit);
        if (at == length) break;
    }
    layout->Draw(nullptr, &reading, 0.0f, 0.0f);
    return reading.bytes;
}

bool open(App& app, const fs::path& file) {
    const std::string text = readFile(file);
    auto parsed = parseDocument(app.parser, text, file.wstring());
    if (!parsed.success || !parsed.root) return false;
    app.root = parsed.root;
    app.sourceText = text;
    app.currentFile = toUtf8(file.wstring());
    app.scrollY = app.targetScrollY = 0;
    app.pendingScrollRestore = -1.0f;
    app.layoutDirty = true;
    return true;
}

size_t shapedRuns(const App& app) {
    size_t n = 0;
    for (const auto& run : app.layoutTextRuns) n += run.layout && !run.rested && !run.pinned ? 1 : 0;
    return n;
}

// `shared`: runs whose layout other runs draw with too (a code block's
// repeated pieces, an equation's), which keep it; `pinned`: any other run
// left as it is
struct Totals {
    size_t documents = 0, runs = 0, rested = 0, shared = 0, pinned = 0;
};

// Every run of the document's layout, read before and after its layout is
// swapped for a twin
void twinsOf(App& app, const std::string& name, Totals& totals) {
    // Laid out with no budget, so that every layout read first is the one
    // layout made, in a fixture longer than the budget too
    const size_t standard = app.textLayoutBudget;
    app.textLayoutBudget = SIZE_MAX;
    app.layoutDirty = true;
    layoutDocument(app);
    app.textLayoutBudget = standard;
    std::vector<std::string> before;
    before.reserve(app.layoutTextRuns.size());
    for (const auto& run : app.layoutTextRuns) before.push_back(readingOf(run.layout));
    const size_t rested = restTextLayouts(app, nullptr);
    size_t counted = 0, pinned = 0, shared = 0, different = 0;
    std::string first;
    for (size_t i = 0; i < app.layoutTextRuns.size(); ++i) {
        const auto& run = app.layoutTextRuns[i];
        if (!run.layout) continue;
        counted += run.rested ? 1 : 0;
        if (run.pinned) {
            run.layout->AddRef();
            if (run.layout->Release() > 1) ++shared;
            else ++pinned;
        }
        if (run.rested == run.pinned) {
            check(false, name + ": a run is neither rested nor left as it is, or both");
            continue;
        }
        if (readingOf(run.layout) != before[i]) {
            if (!different++) {
                first = "run " + std::to_string(i) + " \"" +
                        narrow(app.docText.substr(std::min(run.docStart, app.docText.size()), std::min<size_t>(run.docLength, 30))) +
                        "\" at y " + std::to_string(run.bounds.top);
            }
        }
    }
    check(different == 0, name + ": " + std::to_string(different) + " of " + std::to_string(counted) +
                              " twins read otherwise than the layout they stand for, the first: " + first);
    check(counted == rested, name + ": the count of rested runs is the runs rested");
    // A second pass finds nothing to do, and the readings shaped every twin again
    check(restTextLayouts(app, nullptr) == 0, name + ": resting twice rests nothing more");
    ++totals.documents;
    totals.runs += counted + shared + pinned;
    totals.rested += counted;
    totals.shared += shared;
    totals.pinned += pinned;
}

double privateMb() {
    PROCESS_MEMORY_COUNTERS_EX c{};
    c.cb = sizeof(c);
    K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&c), sizeof(c));
    return c.PrivateUsage / 1048576.0;
}

std::string longDocument(int sections) {
    std::string text;
    for (int i = 0; i < sections; ++i) {
        const std::string n = std::to_string(i);
        text += "## Section " + n + "\n\nSome paragraph text for section " + n + ", with **bold** and `code`.\n\n"
                "| A | B | C |\n| --- | --- | --- |\n| 1 | 2 | " + n + " |\n\n```\n  code line " + n + "\n```\n\n";
    }
    return text;
}

bool sameBytes(const fs::path& a, const fs::path& b) {
    const std::string x = [&] { std::ifstream in(a, std::ios::binary); return std::string((std::istreambuf_iterator<char>(in)), {}); }();
    const std::string y = [&] { std::ifstream in(b, std::ios::binary); return std::string((std::istreambuf_iterator<char>(in)), {}); }();
    return !x.empty() && x == y;
}

void budget(App& app, const fs::path& work) {
    const fs::path file = work / "long.md";
    { std::ofstream(file, std::ios::binary) << longDocument(2500); }
    const size_t standard = app.textLayoutBudget;
    check(standard >= 1024 && standard <= 16384, "the budget is some thousands of layouts");

    // In steps, as the window lays a document out: few layouts stay shaped
    check(open(app, file), "the long document parses");
    const double atStart = privateMb();
    layoutDocumentViewportFirst(app);
    int steps = 0;
    while (!layoutDocumentContinue(app, 4000) && steps < 100000) ++steps;
    const size_t runs = app.layoutTextRuns.size();
    const double bounded = privateMb() - atStart;
    check(app.layoutComplete && runs > standard * 4, "the long document has many times the budget of runs (" + std::to_string(runs) + ")");
    check(shapedRuns(app) <= standard * 2, "laid out in steps it keeps few shaped layouts: " + std::to_string(shapedRuns(app)) +
                                               " of " + std::to_string(runs));
    // The window's own runs were left alone
    size_t nearRested = 0, nearRuns = 0;
    for (const auto& run : app.layoutTextRuns) {
        if (run.bounds.top > (float)app.height) continue;
        ++nearRuns;
        nearRested += run.rested ? 1 : 0;
    }
    check(nearRuns > 10 && nearRested == 0, "the runs in the window are not rested (" + std::to_string(nearRested) + " of " +
                                                std::to_string(nearRuns) + ")");
    // A frame from the middle of the document, drawn from rested runs
    app.scrollY = app.targetScrollY = app.contentHeight * 0.5f;
    check(saveFramePreview(app, work / "middle-rested.png", [] {}), "a frame of the middle is drawn from rested runs");

    // In one go, as a search or a jump finishes it: the same bound
    app.scrollY = app.targetScrollY = 0;
    app.layoutDirty = true;
    layoutDocument(app);
    check(app.layoutTextRuns.size() == runs && shapedRuns(app) <= standard * 2,
          "laid out in one go it keeps few shaped layouts: " + std::to_string(shapedRuns(app)));

    // With no budget, as it was: every layout stays shaped, and the memory with them
    app.textLayoutBudget = SIZE_MAX;
    app.layoutDirty = true;
    const double before = privateMb();
    layoutDocument(app);
    // Both from the same start. What the process held right before is no
    // measure: on Arm it is at times 50 MB that were freed and not given back
    const double unbounded = privateMb() - atStart;
    check(app.layoutTextRuns.size() == runs && shapedRuns(app) == runs, "without a budget every layout stays shaped");
    check(unbounded > bounded + 100.0, "the budget saves memory: " + std::to_string((int)bounded) + " MB with it, " +
                                           std::to_string((int)unbounded) + " MB without it");
    std::cout << "long document: " << runs << " runs, " << (int)bounded << " MB with the budget, " << (int)(before - atStart)
              << " MB before it was lifted, " << (int)unbounded << " MB without\n";
    app.scrollY = app.targetScrollY = app.contentHeight * 0.5f;
    check(saveFramePreview(app, work / "middle-shaped.png", [] {}), "the same frame is drawn from layouts never rested");
    check(sameBytes(work / "middle-rested.png", work / "middle-shaped.png"), "and the two frames are the same picture");
    app.scrollY = app.targetScrollY = 0;

    // The editor's views read runs everywhere: nothing rests there
    app.textLayoutBudget = 0;
    app.editMode = true;
    restFarTextLayouts(app);
    check(shapedRuns(app) == runs, "in the editor nothing is rested");
    app.editMode = false;
    // and in the reading view everything out of the window does, at once
    restFarTextLayouts(app);
    check(shapedRuns(app) < runs / 10, "with no budget at all only the window's runs stay shaped: " + std::to_string(shapedRuns(app)));
    // A reading position to come back to is a window too
    app.textLayoutBudget = SIZE_MAX;
    app.layoutDirty = true;
    layoutDocument(app);
    app.textLayoutBudget = 0;
    app.pendingScrollRestore = app.contentHeight * 0.75f;
    restFarTextLayouts(app);
    size_t there = 0, thereRested = 0;
    for (const auto& run : app.layoutTextRuns) {
        if (std::fabs(run.bounds.top - app.pendingScrollRestore) > 200.0f) continue;
        ++there;
        thereRested += run.rested ? 1 : 0;
    }
    check(there > 3 && thereRested == 0, "the runs round a reading position to come back to are not rested");
    app.pendingScrollRestore = -1.0f;
    app.textLayoutBudget = standard;
}

} // namespace

int runTextLayoutRestTests(const char* fixtureDir) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const fs::path work = fs::current_path() / "text-layout-rest-work";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);

    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Text layout rest tests", WS_POPUP, 0, 0, 1000, 900, nullptr, nullptr,
                               nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1000;
    app.height = 900;
    app.readingWidthPct = 100;
    updateTextFormats(app);
    createTypography(app);  // ligatures and kerning by name, as the window sets them
    applyTheme(app, 0);

    // Every fixture, in the light theme; every fourth in a dark one and narrow too
    std::vector<fs::path> fixtures;
    for (const auto& entry : fs::directory_iterator(fixtureDir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".md") fixtures.push_back(entry.path());
    }
    for (const auto& entry : fs::recursive_directory_iterator(fs::path(fixtureDir) / "cold-start-344")) {
        if (entry.is_regular_file() && entry.path().extension() == ".md") fixtures.push_back(entry.path());
    }
    std::sort(fixtures.begin(), fixtures.end());
    check(fixtures.size() > 100, "the fixtures are found (" + std::to_string(fixtures.size()) + ")");
    Totals totals;
    for (size_t i = 0; i < fixtures.size(); ++i) {
        const std::string name = fixtures[i].filename().string();
        if (!open(app, fixtures[i])) continue;  // a fixture that is not a document
        twinsOf(app, name, totals);
        if (i % 4 == 0) {
            applyTheme(app, 5);
            app.width = 520;
            app.layoutDirty = true;
            twinsOf(app, name + " (Midnight, narrow)", totals);
            applyTheme(app, 0);
            app.width = 1000;
        }
    }
    std::cout << "twins: " << totals.documents << " layouts of documents, " << totals.runs << " runs, " << totals.rested
              << " rested, " << totals.shared << " that share a layout kept, " << totals.pinned << " others left as they are\n";
    check(totals.rested > 20000, "the fixtures' runs are rested by the thousand (" + std::to_string(totals.rested) + ")");
    check(totals.shared > 100, "runs that share a layout keep it (" + std::to_string(totals.shared) + ")");
    check(totals.pinned * 100 < totals.runs, "and hardly any other is left as it is (" + std::to_string(totals.pinned) + " of " +
                                                 std::to_string(totals.runs) + ")");

    // A sheet with letter-spacing and justified text: spacing over a whole
    // layout goes to its twin, and a layout spaced space by space stays
    const fs::path styled = work / "styled";
    fs::create_directories(styled);
    { std::ofstream(styled / "tinta.css", std::ios::binary)
          << "p { text-align: justify; }\nh1 { font-variant-caps: small-caps; }\nh2 { letter-spacing: 3px; }\n"
             "li { letter-spacing: 1px; }\n"; }
    std::string page = "# A title\n\n## A spaced heading\n\n";
    for (int i = 0; i < 6; ++i) {
        page += "A paragraph that is long enough to take several lines of the page, so that its lines are justified "
                "and the spaces between its words are of one width in a line and of another in the next one. ";
    }
    page += "\n\n- a spaced item\n- another spaced item\n";
    { std::ofstream(styled / "page.md", std::ios::binary) << page; }
    applyTheme(app, 0);
    check(open(app, styled / "page.md"), "the styled page parses");
    Totals styledTotals;
    twinsOf(app, "under letter-spacing and justified text", styledTotals);
    check(app.folderSheetPath == (styled / "tinta.css").wstring(), "the folder's sheet styles the page");
    check(styledTotals.rested > 2 && styledTotals.pinned > 2,
          "spaced headings are rested and justified lines are left as they are (" + std::to_string(styledTotals.rested) +
              " rested, " + std::to_string(styledTotals.pinned) + " left)");
    applyTheme(app, 0);

    // A document under the budget is not touched, however far from the
    // window its runs are: its layouts are the ones laid out
    if (open(app, fs::path(fixtureDir) / "cold-start-344" / "long-table.md")) {
        layoutDocument(app);
        check(app.layoutTextRuns.size() > 1000 && app.layoutTextRuns.size() < app.textLayoutBudget &&
                  app.contentHeight > (float)app.height * 8.0f,
              "the long table is many windows long and under the budget (" + std::to_string(app.layoutTextRuns.size()) + " runs)");
        std::vector<IDWriteTextLayout*> made;
        for (const auto& run : app.layoutTextRuns) made.push_back(run.layout);
        restFarTextLayouts(app);
        bool same = made.size() == app.layoutTextRuns.size();
        for (size_t i = 0; same && i < made.size(); ++i) same = made[i] == app.layoutTextRuns[i].layout && !app.layoutTextRuns[i].rested;
        check(same && !made.empty(), "a document under the budget keeps every layout it laid out");
    }

    budget(app, work);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Text layout rest: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

#include "annotations.h"
#include "overlays.h"
#include "d2d_init.h"
#include "editor.h"
#include "export.h"
#include "frame_preview.h"
#include "frontmatter_ui.h"
#include "input.h"
#include "settings_preview.h"
#include "tabs.h"
#include "touch.h"
#include "ui_scale.h"
#include "keystroke.h"
#include "render.h"
#include "selection.h"
#include "settings.h"
#include "sheet_ui.h"
#include "utils.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>

namespace {
namespace fs = std::filesystem;
int failures = 0;
void check(bool pass, const char* message) {
    if (!pass) {
        ++failures;
        std::cerr << "FAIL: " << message << '\n';
    }
}

std::string bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool closePosted(App& app) {
    MSG msg{};
    return PeekMessageW(&msg, app.hwnd, WM_CLOSE, WM_CLOSE, PM_REMOVE) != FALSE;
}

void readingKeys(App& app, const fs::path& file) {
    const auto original = bytes(file);
    app.readOnly = true;
    app.openMode = OPEN_SOURCE;
    check(!app.tabs.empty(), "the document has a tab");
    if (app.tabs.empty()) return;
    check(!openModeApplies(app), "read-only overrides the usual editor preference");
    app.hasSelection = true;
    app.selAnchor = 0;
    app.selFocus = 7;
    for (int action : {CTX_EDIT, CTX_ANNOTATE, CTX_NEW, CTX_QUICK_NOTE, CTX_SAVE, CTX_SAVE_AS, CTX_AS_SHEET})
        check(!contextMenuItemEnabled(app, action), "no document changes from the menu");
    check(contextMenuItemEnabled(app, CTX_COPY) && contextMenuItemEnabled(app, CTX_PRINT),
          "copy and print are still available");
    check(!annotationBeginCreate(app), "cannot start a review note");
    check(!exportHtmlFile(app, file.wstring()) && !exportDocxFile(app, file.wstring()) &&
              !exportPdfFile(app, file.wstring()) && bytes(file) == original,
          "an export cannot overwrite the document");
    check(exportHtmlFile(app, L"copy.html"), "a read-only document can still be exported");
    check(exportWouldOverwriteSource(app, (file.parent_path() / "." / file.filename()).wstring()),
          "another spelling of the source is protected too");
    keystroke(app, 'E');
    keystroke(app, 'E', {true});
    keystroke(app, 'H', {true});
    keystroke(app, 'N', {true});
    check(!app.editMode && !app.showSearch && !app.annotEditorOpen && app.tabs.size() == 1,
          "E, Ctrl+E, replace and quick note leave the read-only tab alone");
    check(!app.taskRects.empty(), "the fixture has a checkbox");
    if (!app.taskRects.empty()) {
        auto r = app.taskRects.front().rect;
        app.mouseX = (int)(documentViewportX(app) + (r.left + r.right) / 2 - app.scrollX);
        app.mouseY = (int)((r.top + r.bottom) / 2 - app.scrollY);
        LPARAM point = MAKELPARAM(app.mouseX, app.mouseY);
        handleMouseDown(app, app.hwnd, MK_LBUTTON, point);
        handleMouseUp(app, app.hwnd, 0, point);
        check(bytes(file) == original, "a click on a task cannot write to disk");
    }
    app.escapeToExit = false;
    keystroke(app, 'F', {true});
    check(app.showSearch, "can search while read-only");
    keystroke(app, VK_ESCAPE);
    check(!app.showSearch && !closePosted(app), "Esc closes Find with exit disabled");
    keystroke(app, VK_ESCAPE);
    check(!closePosted(app), "Esc leaves the reader open");
    keystroke(app, 'Q');
    check(closePosted(app), "Q still closes");
    app.escapeToExit = true;
    keystroke(app, VK_ESCAPE);
    check(closePosted(app), "Esc closes by default");
    app.readOnly = false;
    check(openModeApplies(app), "the ordinary window can edit the same file");
}

void checkReadOnlySheet(App& app, const fs::path& work) {
    const auto file = work / "reader.canvas";
    const std::string source = R"({"nodes":[{"id":"a","type":"text","x":0,"y":0,"width":200,"height":120,"text":"Keep"}],"edges":[]})";
    std::ofstream(file, std::ios::binary) << source;
    app.readOnly = true;
    tabOpenPath(app, app.hwnd, toUtf8(file.wstring()));
    auto* doc = activeSheet(app);
    check(doc && doc->readOnly && doc->loadError.empty() && doc->model.nodes.size() == 1,
          "a valid sheet opened in the read-only window is protected");
    if (!doc) return;
    doc->selected = {"a"};
    keystroke(app, VK_DELETE);
    keystroke(app, VK_F2);
    check(doc->model.nodes.size() == 1 && doc->editing == SheetDoc::Edit::None && !doc->dirty,
          "the reader cannot delete a card or edit its text");
    sheetLeave(app);
    check(bytes(file) == source, "the sheet file is unchanged");
}

int occurrences(const qmd::ElementPtr& node, qmd::ElementType type) {
    if (!node) return 0;
    int count = node->type == type;
    for (const auto& child : node->children) count += occurrences(child, type);
    return count;
}

void checkEmphasis() {
    using qmd::ElementType;
    qmd::MarkdownParser parser;
    // Opening and closing boundaries, CJK next to ASCII, supplementary
    // characters and variation selectors. Use UTF-8 bytes for the invisible
    // U+E0100, U+FE00, U+FE0E and (negative case) emoji U+FE0F selectors.
    for (const char* sample : {"これは**「重要」**です", "**说明（重要）**正文", "文**(ABC)**文",
                               "a**（word）**b", "a**｢word｣**b", "**마크다운(Markdown)**을",
                               "한**(예)**글", "가**(a)**", "𰻞**(word)**", "葛\xF3\xA0\x84\x80**(base)**文",
                               "大塚\xEF\xB8\x80**(word)**", "〽\xEF\xB8\x8E**(mark)**文", "文**[link](local.md)**文"}) {
        auto result = parser.parse(sample);
        check(result.success && occurrences(result.root, ElementType::Strong) == 1, sample);
    }
    const auto both = parser.parse("文***「重要」***文");
    check(both.success && occurrences(both.root, ElementType::Strong) == 1 &&
          occurrences(both.root, ElementType::Emphasis) == 1, "CJK bold italic");
    check(occurrences(parser.parse("語*「引用」*語").root, ElementType::Emphasis) == 1, "CJK italic");
    check(occurrences(parser.parse("*(*foo*)*").root, ElementType::Emphasis) == 2,
          "nested stars next to an opening bracket keep their original partners");
    // A non-CJK run must keep md4c's normal punctuation rules. In particular,
    // a filename glob must not turn into italics, even inside a mixed paragraph.
    for (const char* sample : {"**Text(example)**content", "**Text[example]**content", "**Note:**content",
                               "*Text(example)*content", "***Text(example)***content", "**Fin!»**suite",
                               "Files matching *[0-9]*report.csv", "文 Files matching *[0-9]*report.csv",
                               "**Внимание:**текст", "**تنبيه:**نص", "`文**「代码」**文`",
                               "`**Note:**code`", "__Note:__text", "**end **text", "\\*no:*text",
                               "*$*alpha.", "*(*foo)", "**(**foo)", "a**“x”**b", "語__「強調」__語",
                               "a**😀。**b", "語** 強調**語", "a**（word） **b", "〽\xEF\xB8\x8F**(emoji)**",
                               "a**〰\xEF\xB8\x8Fwave**b", "a**☰menu**b", "a**₩amount**b"}) {
        auto result = parser.parse(sample);
        check(result.success && !occurrences(result.root, ElementType::Strong) &&
              !occurrences(result.root, ElementType::Emphasis), sample);
    }
    check(occurrences(parser.parse("Intro[^a]\n\n[^a]: 文**「注」**文").root, ElementType::Strong) == 1,
          "footnotes use the same CJK boundaries");
}

void checkTable(App& app, const fm::Document& doc) {
    const auto* description = fm::find(doc, "description");
    const auto* instructions = fm::find(doc, "instructions");
    const auto* metadata = fm::find(doc, "metadata");
    check(description && description->tableText.find("description, wrap") != std::string::npos,
          "folded text reads as one paragraph");
    check(instructions && !instructions->writable &&
          instructions->tableText == "Open the log.\n# Keep this line\n- Check the tide.\n\nReturn to port.",
          "literal text keeps line breaks, hash and dash");
    check(metadata && !metadata->writable && metadata->tableText == "owner: North Pier\nlicense: MIT",
          "nested metadata stays read only");
    check(!app.frontmatter.table && frontmatterAction(app, FM_TABLE) && loadSettings().frontmatter.table,
          "the strip is still the default and table mode persists");
    const auto rows = doc.properties.size();
    float wide = 0;
    for (int width : {850, 300}) {
        app.clearLayoutCache();
        const float h = layoutFrontmatterStrip(app, doc.properties, 10, 0, (float)width, 1);
        check(rows == 6 && app.layoutLines.size() == rows + 4, "outer borders and row and column separators");
        check(app.layoutTextRuns.size() == 2 * rows, "table shows every key and value including hidden fields");
        for (size_t i = 0; i < app.layoutTextRuns.size(); ++i) {
            const auto& run = app.layoutTextRuns[i];
            DWRITE_FONT_WEIGHT weight{};
            DWRITE_TEXT_METRICS m{};
            run.layout->GetFontWeight(0, &weight);
            run.layout->GetMetrics(&m);
            check(weight == (i % 2 ? DWRITE_FONT_WEIGHT_NORMAL : DWRITE_FONT_WEIGHT_BOLD),
                  "bold keys, regular values");
            check(m.width <= run.bounds.right - run.bounds.left + 1 && run.bounds.bottom <= h &&
                  (i + 2 >= app.layoutTextRuns.size() || run.bounds.bottom < app.layoutTextRuns[i + 2].bounds.top),
                  "table text fits the cell and clears the next row");
        }
        if (wide) check(h > wide, "narrow columns wrap long values and grow the table");
        wide = h;
    }
    app.clearLayoutCache();
}

void checkContents(App& app) {
    app.width = 1000;
    app.showToc = app.tocPinned = app.tocOnLeft = true;
    app.tocAnimation = 1;
    app.tocScroll = 0;
    app.layoutDirty = true;
    layoutDocument(app);
    check(app.headings.size() == 6, "six headings in the mixed document");
    const auto list = tocListRect(app);
    const auto row = dpi(app, uiscale::rowList);
    const auto y = [&](int i) { return list.top + (i + .5f) * row; };
    const auto at = [&](int i) { return tocItemIndexAt(app, list.left + 75, y(i)); };
    const auto click = [&](float x, float y) {
        const auto pos = MAKELPARAM((int)x, (int)y);
        handleMouseDown(app, app.hwnd, MK_LBUTTON, pos);
        handleMouseUp(app, app.hwnd, 0, pos);
    };
    const auto press = [&](D2D1_RECT_F r) {
        check(r.right > r.left && r.bottom > r.top, "Contents has a footer action");
        click((r.left + r.right) / 2, (r.top + r.bottom) / 2);
    };
    const auto saved = app.docText;
    const auto height = app.contentHeight;
    check(saveFramePreview(app, "contents-open.png", [&] { renderToc(app); }), "expanded Contents preview");
    click(list.left + dpi(app, 14) + tocHeadingIndent(app, 2), y(1));
    check(app.showToc && at(2) == 3 && tocListContentHeight(app) == 5 * row,
          "collapsing a nested group hides a skipped heading level and leaves siblings");
    app.tocFilter = L"nest";
    check(at(0) == 2 && at(1) == -1, "filter finds a collapsed child");
    app.tocFilter.clear();
    check(at(2) == 3, "clearing the filter restores closed groups");
    press(app.tocCollapseRect);
    check(at(0) == 0 && at(1) == 5 && at(2) == -1, "collapse all keeps both top headings");
    click(list.left + dpi(app, 14) + tocHeadingIndent(app, 1), y(0));
    check(at(1) == 1 && at(2) == 3 && at(3) == 5, "opening a parent keeps nested groups closed");
    check(saveFramePreview(app, "contents-groups.png", [&] { renderToc(app); }), "collapsed Contents preview");
    press(app.tocExpandRect);
    check(at(5) == 5 && tocListContentHeight(app) == 6 * row, "expand all restores every heading");
    check(!app.foldAll && app.foldToggled.empty() && app.contentHeight == height && app.docText == saved,
          "Contents controls leave document folds and body untouched");
    click(list.left + dpi(app, 85), y(1));
    check(app.tocSpyOverride == 1 && app.showToc, "clicking the heading still navigates");
    tocSetAll(app, true);
    const int original = app.activeTab;
    const auto copy = fs::current_path() / "same-headings.md";
    fs::copy_file(fs::path(toWide(app.currentFile)), copy, fs::copy_options::overwrite_existing);
    tabOpenPath(app, app.hwnd, toUtf8(copy.wstring()));
    layoutDocument(app);
    check(app.activeTab != original && tocListContentHeight(app) == 6 * row,
          "another tab with the same headings opens expanded");
    tabActivate(app, app.hwnd, original);
    layoutDocument(app);
    check(tocListContentHeight(app) == 2 * row, "returning to a tab restores its outline");
    tocSetAll(app, false);
    app.showToc = app.tocPinned = false;
}

// Both Frontmatter views scroll in the same Settings panel. Check the
// painted area, gesture dispatch and end stops after changing views.
void checkPropertyPan(App& app) {
    const auto r = app.frontmatterListRect;
    POINT start{LONG((r.left + r.right) / 2), LONG((r.top + r.bottom) / 2)};
    PanelList list = PanelList::None;
    check(r.right > r.left && r.bottom > r.top &&
          touchTargetAt(app, start, list) == TouchTarget::Properties, "touch inside frontmatter");
    check(touchTargetAt(app, {start.x, LONG(r.top) - 5}, list) != TouchTarget::Properties,
          "the header does not scroll properties");
    const auto limit = app.frontmatterScrollMax;
    check(limit > 0 && app.frontmatterScroll == 0, "each short view starts at its own top");
    for (int direction : {-1, 1}) {
        const double ms = direction < 0 ? 1000 : 2000;
        const POINT end{start.x, start.y + direction * (LONG(limit) + 100)};
        check(touchDown(app, app.hwnd, 190, start, ms) &&
              touchMove(app, app.hwnd, 190, end, ms + 100) &&
              touchUp(app, app.hwnd, 190, end, ms + 400, false), "a frontmatter swipe is handled");
        touchStopFling(app, app.hwnd);
        check(app.frontmatterScroll == (direction < 0 ? limit : 0.f),
              "touch stops at the last or first property");
    }
    frontmatterScroll(app, -100);
    check(app.frontmatterScroll == limit, "wheel and touch reach the same last property");
    frontmatterScroll(app, 100);
}

void checkReaderOptions(App& app, const fs::path& fixture) {
    checkEmphasis();
    const auto file = fs::current_path() / "reader.md";
    fs::copy_file(fixture, file, fs::copy_options::overwrite_existing);
    check(openDocumentInViewer(app, file.wstring()), "opens mixed reader options fixture");
    checkTable(app, fm::parse(bytes(file)));
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (int width : {1000, 460}) {
            app.width = width;
            app.layoutDirty = true;
            layoutDocument(app);
            auto stem = "table-" + std::to_string(theme) + "-" + std::to_string(width);
            check(saveFramePreview(app, stem + ".png"), "table above the mixed body");
            app.settingsSection = 3;
            app.settingsAnimation = 1;
            app.showSettings = true;
            check(saveSettingsPreview(app, stem + "-settings.png"), "table settings preview");
            if (width == 460) {
                app.height = 550;
                check(saveSettingsPreview(app, stem + "-short.png"), "short table preview");
                checkPropertyPan(app);
                frontmatterScroll(app, -10);
                check(app.frontmatterScroll > 0 && app.frontmatterScroll == app.frontmatterScrollMax,
                      "long table preview scrolls to the last field");
                check(saveSettingsPreview(app, stem + "-end.png"), "end of table preview");
                check(frontmatterAction(app, FM_SHOWN), "switch to the rules");
                check(saveSettingsPreview(app, stem + "-rules.png"), "short strip rules");
                checkPropertyPan(app);
                check(frontmatterAction(app, FM_TABLE), "switch back to the preview");
                check(saveSettingsPreview(app, stem + "-back.png"), "table restores its own bounds");
                checkPropertyPan(app);
                app.height = 1150;
            }
            app.showSettings = false;
        }
    }
    check(exportHtmlFile(app, L"reader.html") && exportDocxFile(app, L"reader.docx"), "mixed document exports");
    const auto page = bytes("reader.html"), doc = bytes("reader.docx");
    check(page.find("**Note:**content and <strong>说明（重要）</strong>正文") != page.npos &&
          page.find("harbor-reader") == page.npos, "HTML applies CJK boundaries only where needed");
    check(doc.find("**Text[example]**content") != doc.npos && doc.find("说明（重要）") != doc.npos &&
          doc.find("**说明") == doc.npos && doc.find("harbor-reader") == doc.npos,
          "Word keeps literal stars in English and emphasis in Chinese without the property display");
    checkContents(app);
    check(frontmatterAction(app, FM_SHOWN) && !loadSettings().frontmatter.table && app.frontmatter.shown,
          "can return to the strip");
    check(bytes(file) == bytes(fixture), "reader options preserve the file");
}

void checkLayout(App& app, int theme, int width, bool strict) {
    app.strictLineBreaks = strict;
    app.width = width;
    app.layoutDirty = true;
    layoutDocument(app);
    const auto& text = app.docText;
    const auto plain = clipboardTextForRange(app, 0, text.size());
    const auto html = selectionHtmlForRange(app, 0, text.size());
    check(text.find(strict ? L"North pier South pier" : L"North pier\nSouth pier") != text.npos,
          "single Enter follows the reader setting");
    check(text.find(L"On deck\nBelow deck") != text.npos, "explicit breaks survive both modes");
    check(plain.find(L"7. Inspect sails") != plain.npos && plain.find(L"8. Fill tanks") != plain.npos &&
          plain.find(L"  2. Stern tank") != plain.npos && plain.find(L"9. Leave dock") != plain.npos,
          "plain copy includes displayed numbers, nested and starting at seven");
    check(html.find(L"<ol start=\"7\"") != html.npos && html.find(L"7. Inspect") == html.npos,
          "rich copy keeps native numbering once");
    const auto at = text.find(L"Inspect sails");
    if (at != text.npos) {
        check(clipboardTextForRange(app, at, at+7) == L"Inspect", "a single word is copied as selected");
        check(clipboardTextForRange(app, at+2, at+7) == L"spect", "inside a word there is no prefix");
        check(clipboardTextForRange(app, at, at+13) == L"7. Inspect sails", "whole-item selection");
    }
    check(plain.find(L"1. And this one") != plain.npos && text.find(L"7. Inspect") == text.npos,
          "code and search offsets stay intact");
    auto name = std::to_string(theme) + "-" + std::to_string(width) + (strict ? "-strict" : "-breaks");
    check(saveFramePreview(app, name + ".png"), "saved reading frame");
    if (width == 1000) {
        check(exportHtmlFile(app, toWide(name + ".html")), "HTML export");
        auto page = bytes(name + ".html");
        check(page.find(strict ? "North pier\nSouth pier" : "North pier<br/>\nSouth pier") != page.npos,
              "exported HTML follows line breaks");
        check(exportDocxFile(app, toWide(name + ".docx")), "Word export");
        // Word's XML is stored uncompressed in Tinta's DOCX archive.
        const auto doc = bytes(name + ".docx");
        auto north = doc.find("North pier"), south = doc.find("South pier");
        check(north < south && south != doc.npos && ((doc.find("<w:br/>", north) < south) == !strict),
              "Word has a line break between the two piers only in single-Enter mode");
    }
}
} // namespace

int runReadingOptionsTests(const char* fixture) {
    const auto work = fs::current_path();
    if (!fs::equivalent(tintaConfigDir(), work) || !fs::exists(work / "settings.ini")) return 2;
    const auto file = work / "options.md";
    fs::copy_file(fixture, file, fs::copy_options::overwrite_existing);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Reader options", WS_POPUP, 0, 0, 1000, 1150,
                               nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1000;
    app.height = 1150;
    auto settings = loadSettings();
    check(settings.strictLineBreaks && settings.escapeToExit && !settings.searchNamesOnly,
          "old settings preserve the defaults");
    settings.strictLineBreaks = settings.escapeToExit = false;
    settings.searchNamesOnly = true;
    saveSettings(settings);
    const auto saved = loadSettings();
    check(!saved.strictLineBreaks && !saved.escapeToExit && saved.searchNamesOnly, "settings round trip");
    applyKeymap(app, settings);
    applyTheme(app, 0);
    updateTextFormats(app);
    check(openDocumentInViewer(app, file.wstring()), "opens a private fixture copy");
    tabsInit(app);
    layoutDocument(app);
    readingKeys(app, file);
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (int width : {1000, 360})
            for (bool strict : {true, false}) checkLayout(app, theme, width, strict);
    }
    check(bytes(file) == bytes(fixture), "the source is unchanged");
    checkReaderOptions(app, fs::path(fixture).parent_path() / "reader-options-360-365.md");
    app.tocAnimation = 0;
    const auto mixed = fs::path(fixture).parent_path() / "cjk-emphasis.md";
    fs::copy_file(mixed, "mixed.md", fs::copy_options::overwrite_existing);
    check(openDocumentInViewer(app, fs::absolute("mixed.md").wstring()), "opens CJK fixture");
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (int width : {1000, 360}) {
            app.width = width;
            app.layoutDirty = true;
            layoutDocument(app);
            auto stem = "cjk-" + std::to_string(theme) + "-" + std::to_string(width);
            check(saveFramePreview(app, stem + ".png"), "mixed CJK preview");
        }
    }
    check(exportHtmlFile(app, L"mixed.html"), "exports mixed emphasis");
    const auto page = bytes("mixed.html");
    check(page.find("これは<strong>「重要」</strong>です") != page.npos &&
          page.find("語<em>「引用」</em>語") != page.npos &&
          page.find("**「コード」**") != page.npos &&
          page.find("*[0-9]*report.csv") != page.npos && page.find("**Note:**continued") != page.npos,
          "CJK emphasis leaves code, filename globs and non-CJK punctuation alone");
    check(bytes("mixed.md") == bytes(mixed), "CJK source unchanged");
    checkReadOnlySheet(app, work);
    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    return failures ? 1 : 0;
}

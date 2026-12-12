#include "annotations.h"
#include "overlays.h"
#include "d2d_init.h"
#include "editor.h"
#include "export.h"
#include "frame_preview.h"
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
    checkReadOnlySheet(app, work);
    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    return failures ? 1 : 0;
}

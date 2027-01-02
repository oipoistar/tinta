#include "input.h"
#include "d2d_init.h"
#include "editor.h"
#include "export.h"
#include "keystroke.h"
#include "overlays.h"
#include "render.h"
#include "settings.h"
#include "tabs.h"
#include "utils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>

namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

// A key with the character its layout types, or none: a consumed key must
// not have its WM_CHAR translated into the new editor/overlay (keystroke.h)
void stroke(App& app, unsigned vk, unsigned character = 0) {
    keystroke(app, vk, {}, (wchar_t)character);
}

// Every test types through keystroke.h (#282): a test that hands
// characters to the handler itself can pass while the app drops them
void testsTypeThroughKeystrokes() {
    const std::string direct = std::string("handleCharInput") + "(";
    int scanned = 0;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(TINTA_SOURCE_DIR) / "tests")) {
        const auto extension = entry.path().extension();
        if ((extension != ".cpp" && extension != ".h") || entry.path().filename() == "keystroke.h") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        ++scanned;
        if (text.str().find(direct) != std::string::npos) {
            std::cerr << "FAIL: tests/" << entry.path().filename().string()
                      << " calls handleCharInput itself; type with keystroke.h, which delivers a character"
                         " only when the key-down leaves it unconsumed, as the app's message loop does\n";
            ++failures;
        }
    }
    check(scanned >= 20, "the test sources are scanned for direct character input");
}

void settingsDismissal() {
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Settings input tests", WS_POPUP,
        100, 100, 1050, 900, nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) {
        check(false, "settings native renderer initializes");
        if (app.hwnd) DestroyWindow(app.hwnd);
        return;
    }
    app.currentFile = TINTA_SHORTCUT_FIXTURE;
    app.tabs.resize(1);
    app.tabs[0].path = app.currentFile;
    app.editorText = L"# Unsaved text\n\n$x^2$\n";
    app.editorDirty = true;
    app.editorCursorPos = 4;
    app.editRailAnim = 1;
    auto open = [&](int section = 0, float animation = 1.0f) {
        app.showSettings = true;
        app.settingsSection = section;
        app.settingsAnimation = animation;
        app.renderTarget->BeginDraw();
        renderSettingsOverlay(app);
        check(SUCCEEDED(app.renderTarget->EndDraw()), "settings panel renders");
    };
    auto click = [&](float x, float y) {
        LPARAM point = MAKELPARAM((int)x, (int)y);
        handleMouseDown(app, app.hwnd, MK_LBUTTON, point);
        handleMouseUp(app, app.hwnd, 0, point);
        check(app.editorText == L"# Unsaved text\n\n$x^2$\n" && app.editorCursorPos == 4 && app.editorDirty,
              "settings clicks preserve editor text, cursor and unsaved changes");
        check(!app.selecting && !app.editorSelecting && !app.createRefPending,
              "settings dismissal cannot start document selection or activate a link");
    };
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (float scale : {1.0f, 1.5f, 2.0f}) {
            app.contentScale = scale;
            updateTextFormats(app);
            for (int width : {650, 1050}) {
                app.width = width;
                app.height = width == 650 ? 600 : 900;
                for (bool edit : {false, true}) {
                    app.editMode = edit;
                    for (float animation : {0.0f, 1.0f}) {
                        open(0, animation);
                        auto panel = settingsPanelRect(app);
                        click(panel.left+8, (panel.top+panel.bottom)/2);
                        check(app.showSettings, "blank panel space does not dismiss settings");
                        const auto close = settingsCloseButtonRect(app);
                        check(close.left > panel.left && close.right < panel.right &&
                              close.top > panel.top && close.bottom < panel.bottom,
                              "close button stays inside the animated/scaled panel");
                        bool closeHit = false;
                        for (const auto& hit : app.settingsHits)
                            if (hit.second == SET_CLOSE) closeHit = true;
                        check(closeHit, "renderer registers a close-button hit target");
                        app.settingsLangOpen = app.settingsKeysOpen = true;
                        click((close.left+close.right)/2, (close.top+close.bottom)/2);
                        check(!app.showSettings && app.settingsAnimation == 0 &&
                              !app.settingsLangOpen && !app.settingsKeysOpen && app.settingsHits.empty(),
                              "close button clears transient dialog state");
                        for (const auto point : {D2D1::Point2F(panel.left-5, (panel.top+panel.bottom)/2),
                                D2D1::Point2F(panel.right+5, (panel.top+panel.bottom)/2),
                                D2D1::Point2F(app.width/2.0f, panel.top-5),
                                D2D1::Point2F(app.width/2.0f, panel.bottom+5)}) {
                            open(0, animation);
                            app.hoveredLink = "fileref-missing:must-not-be-created.md";
                            click(point.x, point.y);
                            check(!app.showSettings, "all four backdrop edges dismiss settings");
                        }
                    }
                    open();
                    // The backdrop also covers the icon and + tab control.
                    app.tabHits = {{D2D1::RectF(dpi(app, 80), 0, dpi(app, 110), dpi(app, 40)), -2}};
                    click(dpi(app, 90), dpi(app, 20));
                    check(!app.showSettings && app.tabs.size() == 1,
                          "backdrop click on + does not create a tab");
                    open();
                    click(dpi(app, 20), dpi(app, 20));
                    check(!app.showSettings && !app.showContextMenu,
                          "backdrop click on the icon does not open another menu");
                }
            }
        }
    }
    app.width = 1050;
    app.height = 900;
    app.contentScale = 1;
    updateTextFormats(app);
    open();
    const auto panel = settingsPanelRect(app);
    // A dropdown row outside the panel is still part of the dialog.
    app.settingsLangOpen = true;
    app.settingsHits.push_back({D2D1::RectF(panel.left, panel.bottom+4, panel.left+100, panel.bottom+30), SET_LANG_PICK_BASE});
    click(panel.left+30, panel.bottom+15);
    check(app.showSettings && !app.settingsLangOpen && app.languageSetting == -1,
          "an outlying language choice is selected before backdrop dismissal");
    app.settingsLangOpen = true;
    click(panel.left+8, panel.top+8);
    check(app.showSettings && !app.settingsLangOpen, "inside blank space collapses only the dropdown");
    open(1);
    const auto track = app.settingsSliderTrack[0];
    handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM((int)(track.left+10), (int)track.top));
    check(app.settingsDragSlider != 0, "reading-width slider starts dragging");
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM(5, 500));
    check(app.showSettings && !app.settingsDragSlider && GetCapture() != app.hwnd,
          "releasing a slider outside keeps settings open and releases capture");
    const int readingWidth = app.readingWidthPct;
    app.settingsLangOpen = app.settingsKeysOpen = true;
    app.settingsDragSlider = SET_SLIDER_READING;
    SetCapture(app.hwnd);
    stroke(app, VK_ESCAPE);
    check(!app.showSettings && !app.settingsLangOpen && !app.settingsKeysOpen &&
          !app.settingsDragSlider && GetCapture() != app.hwnd && app.readingWidthPct == readingWidth,
          "Escape shares close cleanup without reverting settings");
    openContextMenu(app, 4, chromeTopHeight(app), true);
    const auto& entries = contextMenuEntries(app);
    for (int row = 0; row < (int)entries.size(); ++row) {
        if (entries[row].action != CTX_SETTINGS) continue;
        click(app.contextMenuX+20, app.contextMenuY+contextMenuItemTop(app, row)+contextMenuItemHeight(app)/2);
        check(app.showSettings && !app.showContextMenu && !app.swallowNextMouseUp,
              "the icon menu's opening click cannot immediately dismiss settings");
        break;
    }
    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
}

void diagramLightboxZoom() {
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Diagram lightbox tests", WS_POPUP,
        100, 100, 1050, 900, nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) {
        check(false, "diagram lightbox renderer initializes");
        if (app.hwnd) DestroyWindow(app.hwnd);
        return;
    }
    app.width = 1050;
    app.height = 900;
    ID2D1Bitmap* bmp = renderDiagramBitmap(app, "flowchart LR\n  A[Start] --> B[End]\n", 2.0f);
    check(bmp != nullptr, "mermaid diagram rasterizes to an ID2D1Bitmap");
    if (bmp) {
        openLightbox(app, bmp);
        bmp->Release();
        check(app.showLightbox && app.lightboxZoom == 1.0f, "diagram opens in lightbox at 100%");

        // Keyboard zoom, pan, and reset
        stroke(app, VK_OEM_PLUS, '+');
        check(app.lightboxZoom > 1.2f, "lightbox + key zooms in");
        stroke(app, VK_RIGHT);
        check(app.lightboxPanX < 0.0f, "lightbox arrow key pans");
        stroke(app, '0', '0');
        check(app.lightboxZoom == 1.0f && app.lightboxPanX == 0.0f && app.lightboxPanY == 0.0f,
              "lightbox 0 key resets zoom and pan");
        stroke(app, VK_OEM_MINUS, '-');
        check(app.lightboxZoom < 0.9f, "lightbox - key zooms out");

        // Bottom HUD hit-testing and clicks
        D2D1_RECT_F pill = lightboxHudRect(app);
        float midY = (pill.top + pill.bottom) * 0.5f;
        float resetX = (pill.left + pill.right) * 0.5f - 10.0f;
        check(lightboxHudHitTest(app, pill.left + 15.0f, midY) == 1, "HUD hit-tests zoom out button");
        check(lightboxHudHitTest(app, resetX, midY) == 2, "HUD hit-tests reset button");
        check(lightboxHudHitTest(app, pill.right - 52.0f, midY) == 3, "HUD hit-tests zoom in button");
        check(lightboxHudHitTest(app, pill.right - 15.0f, midY) == 4, "HUD hit-tests close button");
        check(lightboxHudHitTest(app, 10.0f, 10.0f) == 0, "outside HUD returns 0");

        LPARAM resetPt = MAKELPARAM((int)resetX, (int)midY);
        handleMouseDown(app, app.hwnd, MK_LBUTTON, resetPt);
        handleMouseUp(app, app.hwnd, 0, resetPt);
        check(app.showLightbox && app.lightboxZoom == 1.0f, "clicking HUD reset keeps lightbox open at 100%");

        LPARAM closePt = MAKELPARAM((int)(pill.right - 15.0f), (int)midY);
        handleMouseDown(app, app.hwnd, MK_LBUTTON, closePt);
        handleMouseUp(app, app.hwnd, 0, closePt);
        check(!app.showLightbox, "clicking HUD close dismisses lightbox");
    }

    // A diagram wider than a bitmap can be still opens, drawn smaller
    std::string wide = "flowchart LR\n";
    for (int i = 0; i < 160; ++i)
        wide += "  N" + std::to_string(i) + "[Waypoint number " + std::to_string(i) + "] --> N" + std::to_string(i + 1) + "\n";
    if (ID2D1Bitmap* large = renderDiagramBitmap(app, wide)) {
        const D2D1_SIZE_U size = large->GetPixelSize();
        check(size.width > 4096 && size.width <= 16000 && (double)size.width * size.height <= 41e6,
              "a very wide diagram is drawn as large as a bitmap holds");
        large->Release();
    } else {
        check(false, "a very wide diagram is drawn");
    }

    // The page: a click on a label selects, beside it the diagram opens
    const auto path = std::filesystem::current_path() / "diagram-zoom-386.md";
    std::ofstream(path, std::ios::binary) << "# Diagram\n\n```mermaid\nflowchart LR\n  A[Startlabel] --> B[Endlabel]\n"
                                             "  B --> C[Another label] --> D[The last one]\n```\n\nText below.\n";
    Settings settings;
    settings.keyProfile = "windows";
    applyKeymap(app, settings);
    updateTextFormats(app);
    check(openDocumentInViewer(app, path.wstring()), "the diagram document opens");
    tabsInit(app);
    ensureLayoutComplete(app);
    const size_t at = app.docText.find(L"Startlabel");
    const auto label = std::find_if(app.textRects.begin(), app.textRects.end(), [&](const App::TextRect& r) {
        return at != std::wstring::npos && r.docStart <= at && at < r.docStart + r.docLength;
    });
    check(app.codeBlocks.size() == 1 && app.codeBlocks[0].isDiagram && label != app.textRects.end(),
          "the diagram and its label are laid out");
    if (app.codeBlocks.size() == 1 && label != app.textRects.end()) {
        auto click = [&](float docX, float docY) {
            const LPARAM point = MAKELPARAM((int)(documentViewportX(app) + docX - app.scrollX), (int)(docY - app.scrollY));
            handleMouseMove(app, app.hwnd, point);
            handleMouseDown(app, app.hwnd, MK_LBUTTON, point);
            handleMouseUp(app, app.hwnd, 0, point);
        };
        const float x = (label->rect.left + label->rect.right) * 0.5f, y = (label->rect.top + label->rect.bottom) * 0.5f;
        app.clickCount = 0;
        app.lastClickTime = {};
        click(x, y);
        check(!app.showLightbox, "a click on a diagram's label does not open the lightbox");
        click(x, y);
        check(!app.showLightbox && app.hasSelection && app.selFocus > app.selAnchor,
              "a double click still selects the word");
        // The diagram's corner has no text
        const D2D1_RECT_F bounds = app.codeBlocks[0].bounds;
        const float cornerX = bounds.left + 3.0f, cornerY = bounds.bottom - 3.0f;
        check(!findTextRectAt(app, (int)cornerX, (int)cornerY), "the diagram's corner is beside its text");
        app.clickCount = 0;
        app.lastClickTime = {};
        click(cornerX, cornerY);
        check(app.showLightbox, "a click beside the text opens the diagram");
        closeLightbox(app);
    }

    // With the editor open beside the preview, the lightbox takes every key
    enterEditMode(app);
    const std::wstring text = app.editorText;
    ID2D1Bitmap* again = renderDiagramBitmap(app, "flowchart LR\n  A --> B\n");
    check(app.editMode && again, "the editor is open and the diagram rasterizes");
    if (again) {
        openLightbox(app, again);
        again->Release();
        stroke(app, VK_OEM_PLUS, '+');
        stroke(app, VK_OEM_MINUS, '-');
        stroke(app, '0', '0');
        stroke(app, 'X', 'x');
        check(app.showLightbox && app.editorText == text, "keys over the lightbox type nothing into the document");
        stroke(app, VK_SPACE, ' ');
        check(!app.showLightbox && app.editorText == text && !app.editorDirty, "nor does the Space that closes it");
    }
    app.editorDirty = false;
    exitEditMode(app);
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
}
}

int runTabDropTests();
int runTabHoverCardTests();
int runDeletedTabTests();
int runFileChangeTests();
int runPinnedTabTests();
int runReopenClosedTabTests();
int runScholarAppTests(const char* fixtureDir);
int runPaperExportTests(const char* fixtureDir);
int runCitationCompletionTests(const char* fixtureDir);
int runSearchPanelTests();
int runTableInputTests();
int runDockedPreviewTests();
int runTableLayoutTests();
int runFoldingTests(const char* fixture);
int runCaseFoldTests(const char* fixtureDir);
int runLivePartsTests(const char* fixture);
int runPreviewUnsavedTests(const char* fixture);
int runReviewNoteTests(const char* fixture);
int runLinkOpenTests(const char* fixture);
int runHighlightLayoutTests();
int runWindowDragTests();
int runSearchInputTests();
int runWrappedCursorTests();
int runFileFragmentTests();
int runEditorContextTests();
int runSuperscriptTests();
int runSidePanelTests();
int runImageTests(const char* remoteBase);
int runTabDropLaunchProbe();
int runEditorFeatureTests();
int runUiFontTests();
int runMonitorTextTests(const char* fixture);
int runSettingsLayoutTests(const char* fixture);
int runUiSurfacesTests(const char* fixtures);
int runFindBarTests(const char* fixture);
int runClipboardKeysTests(const char* fixtureRoot);
int runOpenModeTests(const char* fixtureRoot);
int runReopenTabsTests(const char* fixtureRoot);
int runCodeWrapTests(const char* fixtureRoot);
int runHtmlTableTests(const char* fixtureRoot);
int runPrintExportTests();
int runScrollSyncTests(const char* file);
int runNotificationSettingTests();
int runGotoLineTests(const char* file);
int runWordDeleteTests(const char* file);
int runAutoScrollTests(const char* file);
int runTabFindKeysTests(const char* fixtureDir);
int runColdStartTests(const char* fixtureDir);
int runFirstFrameTests(const char* fixtureDir);
int runExportSyntaxTests(const char* fixtureFile);
int runCharRefTests(const char* fixtureFile);
int runReadingOptionsTests(const char* fixtureFile);
int runTextLayoutRestTests(const char* fixtureDir);
int runReadingPositionTests(const char* file);
int runSplitScrollbarTests(const char* file, const char* frontMatterFile, const char* longLinesFile, const char* wideFile);
int runReaderLinesTests(const char* file);
int runTimestampTests(const char* file);
int runEditorDragTests(const char* file);
int runTouchTests(const char* file);
int runByteOrderMarkTests(const char* file, const char* frontMatterFile);
int runSheetTests(const char* fixtureDir);
int runLiveTests(const char* fixtureDir);
int runSourceHighlightTests(const char* fixture);
int runMathMarkdownTests(const char* fixture);

int runPerformanceTests(bool benchmarks);

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--performance-tests") return runPerformanceTests(true);
    if (argc == 2 && std::string(argv[1]) == "--performance-regressions") return runPerformanceTests(false);
    if (argc == 2 && std::string(argv[1]) == "--deleted-tab-tests") return runDeletedTabTests();
    if (argc == 2 && std::string(argv[1]) == "--file-change-tests") return runFileChangeTests();
    if (argc == 2 && std::string(argv[1]) == "--pinned-tab-tests") return runPinnedTabTests();
    if (argc == 2 && std::string(argv[1]) == "--reopen-closed-tab-tests") return runReopenClosedTabTests();
    if (argc == 2 && std::string(argv[1]) == "--scholar-app-tests") return runScholarAppTests(TINTA_SCHOLAR_FIXTURE_DIR);
    if (argc == 2 && std::string(argv[1]) == "--paper-export-tests") return runPaperExportTests(TINTA_SCHOLAR_FIXTURE_DIR);
    if (argc == 2 && std::string(argv[1]) == "--citation-completion-tests")
        return runCitationCompletionTests(TINTA_SCHOLAR_FIXTURE_DIR);
    if (argc == 2 && std::string(argv[1]) == "--editor-feature-tests") return runEditorFeatureTests();
    if (argc == 2 && std::string(argv[1]) == "--ui-font-tests") return runUiFontTests();
    if (argc == 3 && std::string(argv[1]) == "--monitor-text-tests") return runMonitorTextTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--settings-layout-tests") return runSettingsLayoutTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--ui-surfaces-tests") return runUiSurfacesTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--find-bar-tests") return runFindBarTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--clipboard-keys-tests") return runClipboardKeysTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--open-mode-tests") return runOpenModeTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--reopen-tabs-tests") return runReopenTabsTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--code-wrap-tests") return runCodeWrapTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--html-table-tests") return runHtmlTableTests(argv[2]);
    if (argc == 2 && std::string(argv[1]) == "--print-export-tests") return runPrintExportTests();
    if (argc == 3 && std::string(argv[1]) == "--scroll-sync-tests") return runScrollSyncTests(argv[2]);
    if (argc == 2 && std::string(argv[1]) == "--notification-setting-tests") return runNotificationSettingTests();
    if (argc == 3 && std::string(argv[1]) == "--goto-line-tests") return runGotoLineTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--word-delete-tests") return runWordDeleteTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--autoscroll-tests") return runAutoScrollTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--tab-find-keys-tests") return runTabFindKeysTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--cold-start-tests") return runColdStartTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--first-frame-tests") return runFirstFrameTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--export-syntax-tests") return runExportSyntaxTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--char-ref-tests") return runCharRefTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--reading-options-tests") return runReadingOptionsTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--text-layout-rest-tests") return runTextLayoutRestTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--reading-position-tests") return runReadingPositionTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--reader-lines-tests") return runReaderLinesTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--timestamp-tests") return runTimestampTests(argv[2]);
    if (argc >= 3 && argc <= 6 && std::string(argv[1]) == "--split-scrollbar-tests")
        return runSplitScrollbarTests(argv[2], argc >= 4 ? argv[3] : nullptr, argc >= 5 ? argv[4] : nullptr,
                                      argc == 6 ? argv[5] : nullptr);
    if (argc == 3 && std::string(argv[1]) == "--touch-tests") return runTouchTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--editor-drag-tests") return runEditorDragTests(argv[2]);
    if (argc == 4 && std::string(argv[1]) == "--byte-order-mark-tests")
        return runByteOrderMarkTests(argv[2], argv[3]);
    if (argc == 3 && std::string(argv[1]) == "--sheet-tests") return runSheetTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--live-tests") return runLiveTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--source-highlight-tests") return runSourceHighlightTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--math-markdown-tests") return runMathMarkdownTests(argv[2]);
    if (argc == 2 && std::string(argv[1]) == "--window-drag-tests") return runWindowDragTests();
    if (argc == 2 && std::string(argv[1]) == "--table-layout-tests") return runTableLayoutTests();
    if (argc == 3 && std::string(argv[1]) == "--folding-tests") return runFoldingTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--case-fold-tests") return runCaseFoldTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--live-parts-tests") return runLivePartsTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--preview-unsaved-tests") return runPreviewUnsavedTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--review-note-tests") return runReviewNoteTests(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--link-open-tests") return runLinkOpenTests(argv[2]);
    if (argc == 2 && std::string(argv[1]) == "--highlight-layout-tests") return runHighlightLayoutTests();
    if (argc == 2 && std::string(argv[1]) == "--table-input-tests") return runTableInputTests();
    if (argc == 2 && std::string(argv[1]) == "--docked-preview-tests") return runDockedPreviewTests();
    if (argc == 2 && std::string(argv[1]) == "--editor-context-tests") return runEditorContextTests();
    if (argc == 2 && std::string(argv[1]) == "--file-fragment-tests") return runFileFragmentTests();
    if (argc == 2 && std::string(argv[1]) == "--wrapped-cursor-tests") return runWrappedCursorTests();
    if (argc == 2 && std::string(argv[1]) == "--search-input-tests") return runSearchInputTests();
    if (argc >= 2 && std::string(argv[1]) == "--image-tests")
        return runImageTests(argc > 2 ? argv[2] : nullptr);
    if (argc == 2 && std::string(argv[1]) == "--sidepanel-tests") return runSidePanelTests();
    if (argc == 2 && std::string(argv[1]) == "--superscript-tests") return runSuperscriptTests();
    if (argc == 2 && std::string(argv[1]) == "--tab-drop-tests") return runTabDropTests();
    if (argc == 2 && std::string(argv[1]) == "--tab-hover-card-tests") return runTabHoverCardTests();
    if (argc == 2 && std::string(argv[1]) == "--search-panel-tests") return runSearchPanelTests();
    if (argc == 7 && std::string(argv[1]) == "--cascade") return runTabDropLaunchProbe();
    testsTypeThroughKeystrokes();
    settingsDismissal();
    diagramLightboxZoom();
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Tinta input tests", 0,
                              0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    check(app.hwnd != nullptr, "message-only test window created");
    if (!app.hwnd) return 1;
    app.currentFile = TINTA_SHORTCUT_FIXTURE;
    app.width = 1050;
    app.height = 900;
    Settings settings;
    settings.keyProfile = "windows";
    applyKeymap(app, settings);

    stroke(app, VK_F1);
    check(app.showHelp, "F1 opens Help with no character message");
    stroke(app, VK_F1);
    check(!app.showHelp, "F1 closes Help");
    stroke(app, 'P', 'p');
    check(!app.showHelp, "P cannot open Help");

    std::wstring original;
    for (unsigned ch : {0x65, 0x0443, 0x03B5}) {
        app.editMode = false;
        stroke(app, 'E', ch);
        check(app.editMode && !app.editorDirty, "E enters a clean editor for Latin/Cyrillic/Greek input");
        check(app.editorText.rfind(L"# Shortcut regression:", 0) == 0,
              "the mode-switch key cannot prefix the Markdown heading");
        original = app.editorText;
        stroke(app, 'X', 'x');
        check(app.editorText == L"x" + original, "immediate next character is preserved without a timer");
    }
    app.editMode = false;
    stroke(app, 'E', 0x0443);
    original = app.editorText;
    stroke(app, VK_F1);
    check(app.showHelp && app.editMode, "F1 opens Help while editing");
    stroke(app, 'E', 'e');
    check(app.editorText == original, "Help captures printable input over the editor");
    stroke(app, VK_F1);
    check(!app.showHelp && app.editMode && !app.editorDirty, "Help closes over a clean editor");
    stroke(app, 'P', 'p');
    check(app.editorText == L"p" + original, "normal P typing survives in editor");

    app.editMode = false;
    app.showSearch = true;
    app.searchActive = true;
    stroke(app, 'E', 0x0443);
    check(!app.editMode && app.searchQuery == L"\x0443", "search receives non-Latin E text");
    stroke(app, VK_ESCAPE);
    app.showToc = true;
    app.tocPinned = false;
    stroke(app, 'E', 0x0443);
    check(!app.editMode && app.tocFilter == L"\x0443", "unpinned Contents receives non-Latin filter text");
    app.tocPinned = true;
    stroke(app, 'E', 0x0443);
    check(app.editMode, "pinned Contents lets E reach the document");

    app.editMode = false;
    app.showToc = false;
    app.showSettings = true;
    stroke(app, 'E', 'e');
    stroke(app, VK_F1);
    check(!app.editMode && !app.showHelp, "Settings retains modal keyboard capture");
    app.showSettings = false;
    settings.keyProfile = "vim";
    applyKeymap(app, settings);
    stroke(app, VK_OEM_2, '?');
    check(app.showHelp, "vim punctuation opens Help");
    stroke(app, VK_OEM_2, '?');
    check(!app.showHelp, "vim punctuation closes Help");
    stroke(app, VK_OEM_2, '/');
    stroke(app, 'E', 'e');
    check(app.showSearch && app.searchQuery == L"e", "vim search keeps its first query character");
    stroke(app, VK_ESCAPE);
    stroke(app, VK_OEM_1, 0xFF1A);
    check(app.editMode && !app.editorDirty, "full-width colon still enters a clean editor");

    app.editMode = false;
    settings.keyProfile = "custom";
    settings.keyOverrides = {{"edit", "F2"}, {"help", "H"}};
    applyKeymap(app, settings);
    stroke(app, 'H', 'h');
    check(app.showHelp, "custom letter Help opens only once");
    stroke(app, 'H', 'h');
    check(!app.showHelp, "custom letter Help closes without reopening");
    stroke(app, VK_F2);
    check(app.editMode && !app.editorDirty, "custom function key enters Edit");
    app.confirmExitPending = true;
    settings.keyOverrides = {{"help", "F3"}};
    applyKeymap(app, settings);
    stroke(app, VK_F3);
    check(app.confirmExitPending && !app.showHelp, "Help cannot bypass unsaved-changes confirmation");

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    std::cout << "Input shortcuts: " << failures << " failures\n";
    return failures ? 1 : 0;
}

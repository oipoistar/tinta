#include "frontmatter_ui.h"
#include "clipboard_keys.h"
#include "input.h"
#include "live_editor.h"
#include "sheet_ui.h"
#include "touch.h"
#include "link_target.h"
#include "network_path.h"
#include "annotations.h"
#include "drafts.h"
#include "editrail.h"
#include "startpage.h"
#include "tabs.h"
#include "document.h"
#include "editor.h"
#include "scholar.h"
#include "file_utils.h"
#include "utils.h"
#include "autoscroll.h"
#include "search.h"
#include "search_panel.h"
#include "d2d_init.h"
#include "settings.h"
#include "updates.h"
#include "render.h"
#include "overlays.h"
#include "sidepanels.h"
#include "signals.h"
#include "tableedit.h"
#include "pandoc.h"
#include "plantuml_app.h"
#include "print.h"
#include "export.h"
#include "folding.h"
#include "i18n.h"
#include "selection.h"
#include "timestamp.h"
#include "css.h"
#include "inspector.h"
#include "page_style.h"

#include <windowsx.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <commdlg.h>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <chrono>

// Lazily cached cursor handles: constant-initialized (no .CRT$XCU static
// constructor before WinMain/DPI awareness) and avoids calling LoadCursor()
// on every WM_MOUSEMOVE.
struct LazyCursor {
    LPCWSTR id;
    mutable HCURSOR handle = nullptr;
    operator HCURSOR() const {
        if (!handle) handle = LoadCursorW(nullptr, id);
        return handle;
    }
};
static const LazyCursor cursorArrow{IDC_ARROW};
static const LazyCursor cursorHand{IDC_HAND};
static const LazyCursor cursorIBeam{IDC_IBEAM};
static const LazyCursor cursorSizeWE{IDC_SIZEWE};

static bool tableCopyButtonAt(const App& app, int mouseX, int mouseY);
static bool tableFitButtonAt(const App& app, int mouseX, int mouseY);

static const App::TaskRect* taskRectAt(const App& app);
static void startPageInvoke(App& app, HWND hwnd, int id);
static bool tableCopyButtonAt(const App& app, int mouseX, int mouseY);
static bool diagramPngButtonAt(const App& app, int mouseX, int mouseY);
static bool tableFitButtonAt(const App& app, int mouseX, int mouseY);
static bool diagramFitButtonAt(const App& app, int mouseX, int mouseY);
static bool diagramZoomButtonAt(const App& app, int mouseX, int mouseY);
static void toggleFitBlock(App& app, HWND hwnd, unsigned key);

// Rendered diagram (Mermaid or PlantUML) under the document point, or nullptr.
// Its text is not it: a click there is for selecting, as a double click on a
// word does, and the Zoom button opens the diagram from anywhere
static const App::CodeBlockInfo* diagramBlockAt(const App& app, float docX,
                                                float docY) {
    if (findTextRectAt(app, (int)docX, (int)docY)) return nullptr;
    for (const auto& cb : app.codeBlocks) {
        if (cb.isDiagram && docX >= cb.bounds.left &&
            docX <= cb.bounds.right && docY >= cb.bounds.top &&
            docY <= cb.bounds.bottom) {
            return &cb;
        }
    }
    return nullptr;
}

// Opens a rendered UML/Mermaid diagram in the zoomable lightbox
static bool openDiagramLightbox(App& app, const App::CodeBlockInfo& cb) {
    if (!cb.isDiagram) return false;
    if (cb.isPlantuml) {
        float cx = (cb.bounds.left + cb.bounds.right) * 0.5f;
        float cy = (cb.bounds.top + cb.bounds.bottom) * 0.5f;
        for (const auto& lb : app.layoutBitmaps) {
            if (lb.bitmap && cx >= lb.destRect.left && cx <= lb.destRect.right &&
                cy >= lb.destRect.top && cy <= lb.destRect.bottom) {
                openLightbox(app, lb.bitmap.Get());
                return true;
            }
        }
        return false;
    }
    ID2D1Bitmap* bmp = renderDiagramBitmap(app, toUtf8(cb.codeText), 3.0f);
    if (!bmp) return false;
    openLightbox(app, bmp);
    bmp->Release();
    return true;
}

// Drops the link-peek popup and its rendered bitmap
static void clearLinkPeek(App& app) {
    app.linkPeekActive = false;
    app.linkPeekUrl.clear();
    if (app.linkPeekBitmap) {
        app.linkPeekBitmap->Release();
        app.linkPeekBitmap = nullptr;
    }
}

// Inline image under the document point, or nullptr (viewer lightbox)
static const App::LayoutBitmap* layoutBitmapAt(const App& app, float docX,
                                               float docY) {
    for (const auto& lb : app.layoutBitmaps) {
        if (lb.bitmap && docX >= lb.destRect.left &&
            docX <= lb.destRect.right && docY >= lb.destRect.top &&
            docY <= lb.destRect.bottom) {
            return &lb;
        }
    }
    return nullptr;
}

static bool cursorPointInRect(float x, float y, const D2D1_RECT_F& rect) {
    return x >= rect.left && x <= rect.right &&
           y >= rect.top && y <= rect.bottom;
}

static void setCursorFromHits(const std::vector<std::pair<D2D1_RECT_F, int>>& hits,
                              float x, float y, bool textFields = false,
                              bool sliders = false) {
    for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
        if (!cursorPointInRect(x, y, it->first)) continue;
        int action = it->second;
        if (sliders && (action == SET_SLIDER_READING || action == SET_SLIDER_ZEN)) {
            SetCursor(cursorSizeWE);
        } else if (textFields && action >= TE_FIELD_BG && action <= TE_FIELD_NAME) {
            SetCursor(cursorIBeam);
        } else {
            SetCursor(cursorHand);
        }
        return;
    }
    SetCursor(cursorArrow);
}

static void setPrintPreviewCursor(const App& app, float x, float y) {
    if (cursorPointInRect(x, y, app.printPreviewPrintBtn) ||
        cursorPointInRect(x, y, app.printPreviewCancelBtn)) {
        SetCursor(cursorHand);
        return;
    }
    for (int i = 0; i < PRINT_PAPER_COUNT; i++) {
        if (cursorPointInRect(x, y, app.printPreviewPaperBtn[i])) {
            SetCursor(cursorHand);
            return;
        }
    }
    for (const auto& rect : app.printPreviewOrientBtn) {
        if (cursorPointInRect(x, y, rect)) {
            SetCursor(cursorHand);
            return;
        }
    }
    for (const auto& rect : app.printPreviewMarginBtn) {
        if (cursorPointInRect(x, y, rect)) {
            SetCursor(cursorHand);
            return;
        }
    }
    for (const auto& rect : app.printPreviewOptionBtn) {
        if (cursorPointInRect(x, y, rect)) {
            SetCursor(cursorHand);
            return;
        }
    }
    SetCursor(cursorArrow);
}

// Resolve the chooser hit under a point (rects from the last paint);
// INT_MIN = nothing
static int themeChooserHitAt(const App& app, float x, float y) {
    for (const auto& hit : app.themeChooserHits) {
        if (x >= hit.first.left && x <= hit.first.right &&
            y >= hit.first.top && y <= hit.first.bottom) {
            return hit.second;
        }
    }
    return INT_MIN;
}

static void setThemeChooserCursor(const App& app, float x, float y) {
    SetCursor(themeChooserHitAt(app, x, y) != INT_MIN ? cursorHand
                                                      : cursorArrow);
}

static void setTocCursor(App& app, float x, float y) {
    // Shares the floating card's geometry (t13); the pin and close
    // controls get the hand as well
    if (cursorPointInRect(x, y, app.tocPinRect) ||
        cursorPointInRect(x, y, app.tocCloseRect) ||
        cursorPointInRect(x, y, app.tocExpandRect) ||
        cursorPointInRect(x, y, app.tocCollapseRect) ||
        tocItemIndexAt(app, x, y) >= 0) {
        SetCursor(cursorHand);
        return;
    }
    SetCursor(cursorArrow);
}

static void setFolderBrowserCursor(const App& app, float x, float y) {
    FolderBrowserMetrics g = folderBrowserMetrics(app);
    if (x < g.panelX || x > g.panelX + g.panelWidth) {
        SetCursor(cursorArrow);
        return;
    }

    bool inHeader = y >= g.headerY && y <= g.headerY + g.headerH;

    if (app.folderBrowserEditingPath) {
        SetCursor(inHeader ? cursorIBeam : cursorArrow);
        return;
    }
    if (inHeader && y >= g.btnY && y <= g.btnY + g.btnSize &&
        ((x >= g.pinBtnX && x <= g.pinBtnX + g.btnSize) ||
         (x >= g.folderBtnX && x <= g.folderBtnX + g.btnSize) ||
         (x >= g.fileBtnX && x <= g.fileBtnX + g.btnSize))) {
        SetCursor(cursorHand);
        return;
    }
    if (inHeader && x >= g.cardLeft + dpi(app, 6.0f) &&
        x < g.folderBtnX - dpi(app, 2.0f)) {
        SetCursor(cursorHand);
        return;
    }

    if (app.folderBrowserNaming != 0 &&
        y >= g.listStartY && y <= g.listStartY + g.itemHeight) {
        SetCursor(cursorIBeam);
        return;
    }
    if (folderItemIndexAt(app, x, y) >= 0) {
        SetCursor(cursorHand);
        return;
    }
    SetCursor(cursorArrow);
}

// The find bar under the pointer, with the editor's replace row: a hand
// over its buttons, the beam over what a click there would type into
// (#119), the arrow over the rest of it. False beside the bar
static bool searchBarCursor(const App& app, float x, float y) {
    auto over = [&](const D2D1_RECT_F& r) {
        return r.right > r.left && x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
    };
    const bool replaceRow = app.editMode && app.searchReplaceMode;
    if (!over(searchBarDrawRect(app)) && !(replaceRow && over(searchReplaceRowRect(app)))) return false;
    if (over(app.searchRegexButton) || (app.searchScope.available() && over(app.searchScopeButton))) {
        SetCursor(cursorHand);
        return true;
    }
    if (replaceRow) {
        for (const auto& hit : app.searchReplaceHits) {
            if (hit.second >= 3 && over(hit.first)) {
                SetCursor(cursorHand);
                return true;
            }
        }
    }
    for (int field = 0; field < (replaceRow ? 2 : 1); ++field) {
        const D2D1_RECT_F& text = app.searchFields[field].textRect;
        const D2D1_RECT_F& row = app.searchFields[field].hitRect;
        if (over(D2D1::RectF(text.left, row.top, text.right, row.bottom))) {
            SetCursor(cursorIBeam);
            return true;
        }
    }
    SetCursor(cursorArrow);
    return true;
}

// Drag auto-scroll (#83): while a selection drag sits in the edge band,
// TIMER_SELECT_SCROLL scrolls the document and drags the focus offset along
void handleSelectScrollTimer(App& app, HWND hwnd) {
    if (!app.selecting || app.selAutoScrollVel == 0.0f || app.editMode) {
        KillTimer(hwnd, TIMER_SELECT_SCROLL);
        app.selAutoScrollVel = 0.0f;
        return;
    }
    float maxScroll = std::max(0.0f, app.contentHeight - app.height);
    float next = std::clamp(app.scrollY + app.selAutoScrollVel, 0.0f, maxScroll);
    if (next == app.scrollY) return;  // pinned at an end; keep the timer for reversals
    app.scrollY = next;
    app.targetScrollY = next;

    // app.mouseX/Y hold the drag position — with mouse capture they update
    // even outside the window, and holding still keeps the last position
    float docX = ((float)app.mouseX - documentViewportX(app)) + app.scrollX;
    float docY = (float)app.mouseY + app.scrollY;
    size_t off = selectionOffsetAtPoint(app, docX, docY);
    if (app.selectionMode == App::SelectionMode::Word) {
        size_t ws, we;
        selectionWordRange(app, off, ws, we);
        app.selAnchor = std::min(app.selAnchorRangeStart, ws);
        app.selFocus = std::max(app.selAnchorRangeEnd, we);
    } else if (app.selectionMode == App::SelectionMode::Line) {
        size_t ls, le;
        if (selectionLineRange(app, off, ls, le)) {
            app.selAnchor = std::min(app.selAnchorRangeStart, ls);
            app.selFocus = std::max(app.selAnchorRangeEnd, le);
        }
    } else {
        app.selFocus = off;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void closeFolderBrowserInput(App& app);

static bool folderInputActive(const App& app) {
    return app.showFolderBrowser && (app.folderBrowserEditingPath || app.folderBrowserNaming != 0);
}

void syncCurrentFolder(App& app, bool refresh) {
    if (!app.showFolderBrowser || !app.folderFilesOnly) return;
    app.folderPreview = {};
    const auto path = absoluteFilePath(app.currentFile);
    if (path.empty()) {
        app.showFolderBrowser = app.folderFilesOnly = false;
        app.folderBrowserAnimation = 0;
        closeFolderBrowserInput(app);
        return;
    }
    const auto folder = getParentPath(path);
    const auto name = path.substr(path.find_last_of(L"\\/") + 1);
    const auto matches = [&](const App::FolderItem& item) { return samePathText(item.name, name); };
    if (!refresh && samePathText(app.folderBrowserPath, folder) &&
        std::none_of(app.folderItems.begin(), app.folderItems.end(), matches) && isSupportedDocumentPath(name)) {
        // A new sibling may have been created since the panel opened.
        const DWORD attrs = GetFileAttributesW(path.c_str());
        refresh = attrs != INVALID_FILE_ATTRIBUTES && !(attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_DIRECTORY));
    }
    if (refresh || !samePathText(app.folderBrowserPath, folder)) {
        closeFolderBrowserInput(app);
        app.folderBrowserPath = folder;
        populateFolderItems(app, true);
    }
    // Reveal the current row without jumping back to the top on each pick.
    const auto g = folderBrowserMetrics(app);
    const float room = std::max(g.itemHeight, g.listBottom - g.listStartY);
    for (int i = 0; i < (int)app.folderItems.size(); ++i) {
        if (!matches(app.folderItems[i])) continue;
        const float top = folderItemContentY(g, i);
        app.folderBrowserScroll = std::clamp(app.folderBrowserScroll,
            std::max(0.0f, top + g.itemHeight - room), top);
        break;
    }
}

// Loads a document into the viewer and resets per-document state.
// Shared by the folder browser's item clicks, path input, and new-file flow.
bool openDocumentInViewer(App& app, const std::wstring& fullPath) {
    std::ifstream file(fullPath);
    if (!file) return false;
    std::stringstream buffer;
    buffer << file.rdbuf();
    if (file.bad()) return false;
    const auto source = buffer.str();
    const auto result = parseDocument(app.parser, source, fullPath);
    if (!result.success || !result.root) return false;
    openDocumentSourceInViewer(app, fullPath, source, result);
    return true;
}

float readingPlace(const App& app) {
    // A quick run through the tabs leaves before the layout gets there
    return app.pendingScrollRestore >= 0.0f ? app.pendingScrollRestore : app.scrollY;
}

void persistLeavingPosition(App& app) {
    foldsLeave(app);  // its folds stay for the session (#316)
    if (app.currentFile.empty()) return;
    persistReadingPosition(app.currentFile, readingPlace(app), app.zoomFactor);
    app.pendingScrollRestore = -1.0f;  // it belonged to the document left
}

void openDocumentSourceInViewer(App& app, const std::wstring& fullPath,
                                const std::string& source, const qmd::ParseResult& result) {
    // Review annotations (#126): keep the raw source and derive marks from it
    app.sourceText = source;
    annotationsParseSource(app);
    if (app.annotEditorOpen) annotationEditorCancel(app);
    if (app.showLightbox) closeLightbox(app);
    clearLinkPeek(app);
    app.fitBlocks.clear();
    app.startPageEmbeddedOpen = false;  // a real document takes the view

    // Reading position memory (#77): keep the old document's position,
    // resume the new one's
    persistLeavingPosition(app);

    app.root = result.root;
    app.parseTimeUs = result.parseTimeUs;
    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, fullPath.c_str(), -1, nullptr, 0, nullptr, nullptr);
    app.currentFile.resize(utf8Len - 1);
    WideCharToMultiByte(CP_UTF8, 0, fullPath.c_str(), -1, &app.currentFile[0], utf8Len, nullptr, nullptr);
    syncCurrentFolder(app);
    // Start page recents: every open (including tab switches) refreshes
    // the document's spot at the head of the list
    persistRecentFile(app.currentFile);
    for (const auto& e : app.root->children)
        if (e->type == ElementType::Properties) observeFrontmatter(app, e->properties);
    app.scrollY = 0;
    app.scrollX = 0;
    app.targetScrollY = 0;
    app.targetScrollX = 0;
    {
        Settings stored = loadSettings();
        app.pendingScrollRestore = findReadingPosition(stored, app.currentFile);
        foldsEnter(app);  // its folds from earlier, or the setting's (#316)
        // Per-document zoom (#zoom-memory): a document remembered at a
        // different zoom reopens there
        float zoom = findReadingZoom(stored, app.currentFile);
        if (zoom > 0.0f && fabsf(zoom - app.zoomFactor) > 0.01f) {
            app.zoomFactor = zoom;
            app.appliedZoomFactor = zoom;
            updateTextFormats(app);
        }
    }
    app.focusMermaidOnNextLayout = isMermaidDocumentPath(fullPath) ||
                                   isPlantUmlDocumentPath(fullPath);
    app.contentHeight = 0;
    app.verticalScrollbarVisible = false;
    app.scrollbarContentHeight = 0.0f;
    app.docText.clear();
    std::wstring().swap(app.docTextLower);
    app.docBoldRanges.clear();
    app.docItalicRanges.clear();
    app.docLinkRanges.clear();
    app.docListItems.clear();
    app.searchMatches.clear();
    clearSelection(app);  // offsets belong to the old docText
    app.searchScope = {};
    app.layoutDirty = true;
    updateFileWriteTime(app);
    updateWindowTitle(app);
}

// Spawns a second Tinta window, offset from this one, showing the given
// document in edit mode (#74: creating a note no longer replaces the
// document you were reading)
static void launchDocumentWindow(const std::wstring& fullPath) {
    wchar_t exePath[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exePath, MAX_PATH)) return;
    std::wstring params = L"--cascade --edit \"" + fullPath + L"\"";
    ShellExecuteW(nullptr, L"open", exePath, params.c_str(), nullptr, SW_SHOWNORMAL);
}

// N key / context menu: open the folder browser with the new-file naming
// row already active
static void startNewFileFlow(App& app, HWND hwnd) {
    if (app.readOnly) return;
    if (!app.showFolderBrowser) {
        app.showFolderBrowser = true;
        app.folderBrowserAnimation = 0;
        if (!app.currentFile.empty()) {
            app.folderBrowserPath = getDirectoryFromFile(app.currentFile);
        } else {
            app.folderBrowserPath = launchDirectory();
        }
        populateFolderItems(app);
    }
    app.folderBrowserNaming = 1;  // new file
    app.folderBrowserInput.clear();
    app.folderBrowserInputSelectAll = false;
    app.folderBrowserInputError = false;
    app.folderInputJustOpened = true;
    app.folderBrowserScroll = 0.0f;
    updateBlinkTimer(app);
    resetCursorBlink(app);
    InvalidateRect(hwnd, nullptr, FALSE);
}

// --- Folder browser path/name input (#52) ---

static void closeFolderBrowserInput(App& app) {
    app.folderBrowserEditingPath = false;
    app.folderBrowserNaming = 0;
    app.folderBrowserInput.clear();
    app.folderBrowserInputSelectAll = false;
    app.folderBrowserInputError = false;
    app.folderInputJustOpened = false;
    updateBlinkTimer(app);
}

void toggleCurrentFolder(App& app, HWND hwnd) {
    if (app.editMode || app.currentFile.empty()) return;
    app.folderBrowserAnimation = 0;
    if (app.showFolderBrowser && app.folderFilesOnly) {
        app.folderPreview = {};
        app.showFolderBrowser = app.folderFilesOnly = false;
        closeFolderBrowserInput(app);
    } else {
        if (app.showSearch) closeSearchInput(app);
        if (app.showToc && !app.tocPinned) {
            app.showToc = false;
            app.tocAnimation = 0;
            app.tocFilter.clear();
        }
        app.showFolderBrowser = app.folderFilesOnly = true;
        if (verticalTabLayout(app)) app.folderBrowserAnimation = 1;
        syncCurrentFolder(app, true);
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Single-line clipboard text: newlines and tabs become spaces
std::wstring clipboardLine(HWND hwnd) {
    // Clipboard listeners can briefly own it just after a copy/cut.
    if (!openClipboard(hwnd)) return {};
    std::wstring text;
    if (HANDLE hData = GetClipboardData(CF_UNICODETEXT)) {
        if (wchar_t* ptr = (wchar_t*)GlobalLock(hData)) {
            text = ptr;
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    for (wchar_t& ch : text) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
    }
    return text;
}

// Trims whitespace and the quotes Explorer's "Copy as path" adds
static std::wstring cleanPathInput(std::wstring s) {
    auto trim = [](std::wstring& t) {
        size_t a = t.find_first_not_of(L" ");
        size_t b = t.find_last_not_of(L" ");
        t = (a == std::wstring::npos) ? L"" : t.substr(a, b - a + 1);
    };
    trim(s);
    if (s.length() >= 2 && s.front() == L'"' && s.back() == L'"') {
        s = s.substr(1, s.length() - 2);
        trim(s);
    }
    return s;
}

// Enter in the path box: a directory browses there, a file opens
static void commitFolderBrowserPath(App& app) {
    std::wstring path = cleanPathInput(app.folderBrowserInput);
    if (path.empty()) {
        closeFolderBrowserInput(app);
        return;
    }
    // The required size includes the terminator. The environment can change
    // between sizing and expansion, so never consume a short buffer.
    const DWORD capacity = ExpandEnvironmentStringsW(path.c_str(), nullptr, 0);
    std::wstring expanded(capacity, L'\0');
    const DWORD written = capacity ? ExpandEnvironmentStringsW(path.c_str(), expanded.data(), capacity) : 0;
    if (!written || written > capacity) {
        app.folderBrowserInputError = true;
        return;
    }
    expanded.resize(written - 1);
    path.swap(expanded);

    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        app.folderBrowserInputError = true;
        return;
    }
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
        // Strip a trailing separator (but keep drive roots like C:\)
        while (path.length() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
            path.pop_back();
        }
        app.folderBrowserPath = path;
        populateFolderItems(app);
        closeFolderBrowserInput(app);
        return;
    }
    if (isSupportedDropPath(path)) {
        if (app.folderFilesOnly || app.tabNewTabIntent) {
            if (!tabOpenPath(app, app.hwnd, toUtf8(path), true)) {
                app.folderBrowserInputError = true;
                return;
            }
            app.tabNewTabIntent = false;
            closeFolderBrowserInput(app);
        } else if (openDocumentInViewer(app, path)) {
            // Preview mode: the browser stays open beside the document —
            // close it by clicking the document, pressing B, or Esc. A
            // file that opens in the editor (#322) closes it, as E does
            closeFolderBrowserInput(app);
            applyOpenMode(app);
        } else {
            app.folderBrowserInputError = true;
        }
    } else {
        app.folderBrowserInputError = true;
    }
}

// Enter in the naming box: creates the file/folder in the browsed directory.
// A new folder is entered; a new file opens straight into edit mode.
static void commitFolderBrowserNaming(App& app) {
    if (app.readOnly) return;
    std::wstring name = cleanPathInput(app.folderBrowserInput);
    if (name.empty()) {
        closeFolderBrowserInput(app);
        return;
    }
    if (name.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos ||
        name == L"." || name == L"..") {
        app.folderBrowserInputError = true;
        return;
    }

    bool isFolder = app.folderBrowserNaming == 2;
    if (!isFolder && name.find(L'.') == std::wstring::npos) {
        name += L".md";
    }
    std::wstring fullPath = app.folderBrowserPath;
    if (!fullPath.empty() && fullPath.back() != L'\\' && fullPath.back() != L'/') {
        fullPath += L'\\';
    }
    fullPath += name;

    if (isFolder) {
        if (!CreateDirectoryW(fullPath.c_str(), nullptr)) {
            app.folderBrowserInputError = true;
            return;
        }
        app.folderBrowserPath = fullPath;
        populateFolderItems(app);
        closeFolderBrowserInput(app);
        return;
    }

    // CREATE_NEW fails if the file already exists instead of truncating it
    HANDLE h = CreateFileW(fullPath.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        app.folderBrowserInputError = true;
        return;
    }
    CloseHandle(h);
    // The new note opens in its own window, offset from this one, so the
    // document being read stays exactly where it is (#74)
    closeFolderBrowserInput(app);
    app.showFolderBrowser = false;
    app.folderBrowserAnimation = 0;
    launchDocumentWindow(fullPath);
    if (app.hwnd) InvalidateRect(app.hwnd, nullptr, FALSE);
}

// Ctrl+wheel zoom. The scroll anchor scales immediately, but text format
// recreation (~47 COM objects) + full relayout is applied on the leading
// tick and then coalesced via TIMER_ZOOM_APPLY while the wheel keeps spinning.
void setDocumentZoom(App& app, float zoom) {
    app.zoomFactor = std::clamp(zoom, 0.5f, 3.0f);
    if (!app.zoomApplyPending) {
        updateTextFormats(app);
        app.zoomApplyPending = true;
        SetTimer(app.hwnd, TIMER_ZOOM_APPLY, 80, nullptr);
    }
}

static void applyZoomDelta(App& app, float delta) {
    const float oldZoom = app.zoomFactor;
    setDocumentZoom(app, oldZoom + delta * 0.1f);
    const float zoomRatio = app.zoomFactor / oldZoom;
    app.scrollY *= zoomRatio;
    app.targetScrollY *= zoomRatio;
}

// --- Theme editor helpers ---

static std::wstring colorToHexW(const D2D1_COLOR_F& c) {
    wchar_t buf[8];
    swprintf_s(buf, L"%02X%02X%02X",
               (int)(c.r * 255.0f + 0.5f), (int)(c.g * 255.0f + 0.5f),
               (int)(c.b * 255.0f + 0.5f));
    return buf;
}

static bool hexToColorW(const std::wstring& s, D2D1_COLOR_F& out) {
    if (s.size() != 6) return false;
    unsigned v = 0;
    for (wchar_t ch : s) {
        v <<= 4;
        if (ch >= L'0' && ch <= L'9') v |= (unsigned)(ch - L'0');
        else if (ch >= L'a' && ch <= L'f') v |= (unsigned)(ch - L'a' + 10);
        else if (ch >= L'A' && ch <= L'F') v |= (unsigned)(ch - L'A' + 10);
        else return false;
    }
    out = hexColor(v);
    return true;
}

// The six editable slots, in TE_FIELD_* / themeEditorHex order
static D2D1_COLOR_F* themeEditorSlot(App& app, int field) {
    D2DTheme& t = app.themeEditorTheme;
    switch (field) {
        case 0: return &t.background;
        case 1: return &t.text;
        case 2: return &t.heading;
        case 3: return &t.link;
        case 4: return &t.accent;
        case 5: return &t.codeBackground;
    }
    return nullptr;
}

static std::optional<D2D1_COLOR_F>& themeEditorOverride(App& app, int field) {
    auto& t = app.themeEditorTheme;
    if (field < 12) return t.headingColors[field - 6];
    return field == 12 ? t.highlightBackground : t.highlightText;
}

// Copies a base theme's colors into the working copy and refreshes the
// hex field strings (name and focus are preserved)
static void themeEditorAdoptBase(App& app, int baseIndex) {
    app.themeEditorBase = baseIndex;
    const D2DTheme& bt = themeAt(baseIndex);
    app.themeEditorTheme = themeAsBase(baseIndex);
    app.themeEditorFont = bt.fontFamily;
    app.themeEditorHeadingFont =
        (bt.headingFontFamily && bt.headingFontFamily[0]) ? bt.headingFontFamily : L"";
    app.themeEditorCodeFont = bt.codeFontFamily ? bt.codeFontFamily : L"";
    for (int i = 0; i < 6; i++) {
        app.themeEditorHex[i] = colorToHexW(*themeEditorSlot(app, i));
    }
    for (int i = 6; i < 14; ++i) {
        const auto& color = themeEditorOverride(app, i);
        app.themeEditorHex[i] = color ? colorToHexW(*color) : L"";
    }
}

// Seeds themes.ini with a comment header if it does not exist, then opens
// it in the default editor. Shared by settings and the theme editor.
static void openThemesIniFile() {
    std::wstring p = getSettingsPath();
    size_t slash = p.find_last_of(L'\\');
    if (slash == std::wstring::npos) return;
    p = p.substr(0, slash + 1) + L"themes.ini";
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::ofstream f(p);
        f << themesIniTemplate();
    }
    ShellExecuteW(nullptr, L"open", configFilePathForShell(p).c_str(),
                  nullptr, nullptr, SW_SHOWNORMAL);
}

// The chosen themes into settings and out of them (settings.h). Here, not
// in settings.cpp or themes.cpp: some tests link one of those without the other
void settingsTakeThemes(Settings& settings, const App& app) {
    settings.themeIndex = app.currentThemeIndex;
    settings.lightThemeIndex = app.lightThemeIndex;
    settings.darkThemeIndex = app.darkThemeIndex;
    settings.themeName = themeNameAt(app.currentThemeIndex);
    settings.lightThemeName = themeNameAt(app.lightThemeIndex);
    settings.darkThemeName = themeNameAt(app.darkThemeIndex);
}

void settingsGiveThemes(const Settings& settings, int& current, int& light, int& dark) {
    // A theme that is gone gives way to the first of its kind
    auto place = [](const std::string& name, int index, int otherwise) {
        const int found = themeIndexNamed(name, index);
        return found >= 0 && found < themeCount() ? found : otherwise;
    };
    current = place(settings.themeName, settings.themeIndex, 0);
    light = place(settings.lightThemeName, settings.lightThemeIndex, 0);
    dark = place(settings.darkThemeName, settings.darkThemeIndex, 5);
}

// A theme change persists immediately: windows spawned afterwards
// (quick notes, drag-outs) read settings.ini at startup and would
// otherwise come up in the look from the previous session
void persistThemeChoice(const App& app) {
    Settings settings = loadSettings();
    settingsTakeThemes(settings, app);
    settings.followSystemTheme = app.followSystemTheme;
    saveSettings(settings);
}

// The themes for light and for dark by name, to find again after the list
// of themes changed (one saved from the editor, one imported)
struct LightAndDark { std::string light, dark; };
static LightAndDark lightAndDark(const App& app) {
    return {themeNameAt(app.lightThemeIndex), themeNameAt(app.darkThemeIndex)};
}
static void findLightAndDark(App& app, const LightAndDark& names) {
    const int light = themeIndexNamed(names.light, app.lightThemeIndex);
    const int dark = themeIndexNamed(names.dark, app.darkThemeIndex);
    if (light >= 0 && light < themeCount()) app.lightThemeIndex = light;
    if (dark >= 0 && dark < themeCount()) app.darkThemeIndex = dark;
}

// editCurrent seeds the editor with the active theme's name so saving
// updates that custom theme in place (built-ins save as a copy)
static void openThemeEditor(App& app, bool editCurrent) {
    // A CSS theme is its sheet: Edit opens that in the editor, and each
    // save restyles the window (docs/specs/theming.md)
    if (const std::wstring sheet = editCurrent ? themeSourcePath(app.currentThemeIndex) : std::wstring();
        !sheet.empty()) {
        app.showSettings = false;
        tabOpenPath(app, app.hwnd, toUtf8(sheet));
        if (!app.editMode) enterEditMode(app);
        InvalidateRect(app.hwnd, nullptr, FALSE);
        return;
    }
    enumerateSystemFontFamilies(app);
    themeEditorAdoptBase(app, app.currentThemeIndex);
    app.themeEditorName = editCurrent ? app.theme.name : tr(app, "theme.editor.default_name");
    app.themeEditorField = 14;  // name focused first
    app.themeEditorFontScroll = -1.0f;  // on the chosen face (#284)
    app.themeEditorColorScroll = 0.0f;
    app.themeEditorHeadingsOpen = false;
    app.themeEditorFontRole = 0;
    app.showSettings = false;
    app.showThemeEditor = true;
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

// Settings > Appearance > Import (docs/css-themes.md): a Typora or Obsidian
// theme's sheet made a CSS theme of Tinta's own, beside the others, with
// the font files its @font-face rules load from beside it. What could not
// come along heads the new sheet, one line each
int importThemeFrom(App& app, const std::wstring& source) {
    const size_t slash = source.find_last_of(L"\\/");
    const std::wstring from = slash == std::wstring::npos ? std::wstring() : source.substr(0, slash);
    std::wstring stem = slash == std::wstring::npos ? source : source.substr(slash + 1);
    if (const size_t dot = stem.find_last_of(L'.'); dot != std::wstring::npos) stem.resize(dot);
    std::string text;
    const std::wstring dir = tintaConfigDir().empty() ? std::wstring() : tintaConfigDir() + L"\\themes";
    auto failed = [&] {
        signalPush(app, SIG_WARN, SIGI_WARNING, tr(app, "toast.theme_import_failed"), source, source);
        if (app.hwnd) InvalidateRect(app.hwnd, nullptr, FALSE);
        return -1;
    };
    if (dir.empty() || !sheetui::readFileUtf8(source, text)) return failed();
    // A sheet the theme imports, read from beside the one importing it
    const css::ImportSource imports = [](std::string_view name, std::string_view importer, std::string& out,
                                         std::string& file) {
        std::wstring base = toWide(std::string(importer));
        const size_t cut = base.find_last_of(L"\\/");
        const std::wstring path = (cut == std::wstring::npos ? std::wstring() : base.substr(0, cut + 1)) +
                                  toWide(std::string(name));
        if (!sheetui::readFileUtf8(path, out)) return false;
        file = toUtf8(path);
        return true;
    };
    std::vector<css::Diagnostic> notes;
    const std::string converted = css::importTheme(text, css::Flavor::Detect, notes, toUtf8(source), imports);
    if (converted.empty()) return failed();
    std::string head;
    if (!notes.empty()) {
        head = "/* Imported by Tinta from " + toUtf8(stem) + ".css. Left out:\n";
        for (const auto& note : notes) {
            std::string message = note.message;
            for (size_t at = message.find("*/"); at != std::string::npos; at = message.find("*/", at)) message.replace(at, 2, "* /");
            head += " * " + (note.line > 0 ? "line " + std::to_string(note.line) + ": " : std::string()) + message + "\n";
        }
        head += " */\n\n";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring name = stem, target = dir + L"\\" + stem + L".css";
    for (int n = 2; GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES; ++n) {
        name = stem + L" " + std::to_wstring(n);
        target = dir + L"\\" + name + L".css";
    }
    {
        std::ofstream out(target, std::ios::binary);
        out << head << converted;
        if (!out.good()) return failed();
    }
    // Its fonts beside it come along, at the same places under themes
    {
        std::vector<css::Diagnostic> ignored;
        if (auto sheet = css::parse(text, toUtf8(source), css::Origin::Theme, imports, ignored)) {
            for (const auto& face : css::fontFaces(*sheet)) {
                for (const auto& file : face.sources) {
                    if (file.rfind("local:", 0) == 0) continue;
                    const std::wstring path = toWide(file);
                    if (from.empty() || _wcsnicmp(path.c_str(), (from + L"\\").c_str(), from.size() + 1) != 0) continue;
                    const std::wstring copy = dir + path.substr(from.size());
                    for (size_t at = copy.find_first_of(L"\\/", dir.size() + 1); at != std::wstring::npos;
                         at = copy.find_first_of(L"\\/", at + 1)) {
                        CreateDirectoryW(copy.substr(0, at).c_str(), nullptr);
                    }
                    CopyFileW(path.c_str(), copy.c_str(), TRUE);
                }
            }
        }
    }
    const LightAndDark chosen = lightAndDark(app);
    loadCustomThemes();
    findLightAndDark(app, chosen);
    // The chooser's preview formats grow with the list
    for (auto& pf : app.themePreviewFormats) {
        if (pf.name) pf.name->Release();
        if (pf.preview) pf.preview->Release();
        if (pf.code) pf.code->Release();
    }
    app.themePreviewFormats.clear();
    int index = -1;
    for (int i = 0; i < themeCount(); i++) {
        if (_wcsicmp(themeAt(i).name, name.c_str()) == 0 && themeSourcePath(i) == target) index = i;
    }
    if (index < 0) return failed();
    applyTheme(app, index);
    persistThemeChoice(app);
    wchar_t message[200];
    swprintf_s(message, _countof(message), tr(app, "toast.theme_imported"), name.c_str());
    std::wstring detail;
    for (const auto& note : notes) detail += toWide(note.message) + L"\n";
    signalPush(app, notes.empty() ? SIG_SUCCESS : SIG_INFO, notes.empty() ? SIGI_CHECK : SIGI_INFO, message,
               notes.empty() ? target : toWide(std::to_string(notes.size())) + L" \x2192 " + target, detail);
    app.showSettings = false;
    if (app.hwnd) InvalidateRect(app.hwnd, nullptr, FALSE);
    return index;
}

static void importThemeFile(App& app) {
    wchar_t chosen[MAX_PATH] = L"";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = app.hwnd;
    ofn.lpstrFilter = L"CSS (*.css)\0*.css\0";
    ofn.lpstrFile = chosen;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (runOpenFileDialog(ofn)) importThemeFrom(app, chosen);
}

static void closeThemeEditor(App& app, bool backToSettings) {
    app.showThemeEditor = false;
    if (backToSettings) {
        app.showSettings = true;
        app.settingsAnimation = 1.0f;  // no re-animation on return
    }
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

// Reading-width sliders: map a mouse X onto the stored track rect (#82)
static void settingsSliderApply(App& app, int which, float mx) {
    const D2D1_RECT_F& track =
        app.settingsSliderTrack[which == SET_SLIDER_ZEN ? 1 : 0];
    float t = (mx - track.left) / std::max(1.0f, track.right - track.left);
    int pct = 30 + (int)(t * 70.0f + 0.5f);
    pct = std::max(30, std::min(100, pct));
    if (which == SET_SLIDER_ZEN) app.zenWidthPct = pct;
    else app.readingWidthPct = pct;
    app.layoutDirty = true;
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

// Applies one settings-overlay action (id from app.settingsHits)
// Shortcut editor: bind the armed action to `key` and land in the custom
// profile so the change persists via [Keys]
static void shortcutAssign(App& app, KeyBinding key) {
    int row = app.shortcutEditorRow;
    if (row < 0 || row >= KEY_ACTION_COUNT) return;
    // The date and time's row waits for a key that can work while editing:
    // a function key, and not the one Help answers to there (#378)
    if (row == KA_TIMESTAMP &&
        (!timestampBinding(key) || keyBindingMatches(app.keymap[KA_HELP], key.key, key.isChar))) {
        return;
    }
    // The other actions keep the keys the dialog shows beside them. The
    // custom profile took its own for them, so that a key changed in the
    // Windows profile moved Edit from E to : and Help from F1 to ? as well
    app.keyOverrides.clear();
    for (int i = 0; i < KEY_ACTION_COUNT; ++i) {
        app.keyOverrides.push_back({KEY_ACTIONS[i].name, keyIniName(i == row ? key : app.keymap[i])});
    }
    Settings s;
    s.keyOverrides = app.keyOverrides;
    s.keyProfile = "custom";
    applyKeymap(app, s);
    app.shortcutEditorRow = -1;
}

static void closeSettings(App& app, HWND hwnd) {
    app.showSettings = false;
    app.settingsAnimation = 0;
    app.settingsLangOpen = false;
    app.settingsKeysOpen = false;
    app.settingsStampOpen = false;
    app.settingsDragSlider = 0;
    app.settingsHits.clear();
    app.frontmatterMenu = app.frontmatterDrag = app.frontmatterDrop = -1;
    if (GetCapture() == hwnd) ReleaseCapture();
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void settingsAction(App& app, HWND hwnd, int action) {
    if (frontmatterAction(app, action)) return;
    // Picks from the dropdowns' lists, the highest base first
    if (action >= SET_STAMP_PICK_BASE) {
        // The format now, for every key press from here on, and kept (#378).
        // The one settings.ini brought is a row that changes nothing
        const int pick = action - SET_STAMP_PICK_BASE;
        if (pick < TIMESTAMP_FORMAT_COUNT) {
            app.timestampFormat = TIMESTAMP_FORMATS[pick];
            persistTimestampFormat(app);
        }
        app.settingsStampOpen = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (action >= SET_KEYS_PICK_BASE) {
        int pick = action - SET_KEYS_PICK_BASE;
        const char* ids[] = {"windows", "vim", "custom"};
        if (pick >= 0 && pick < 3) {
            Settings s;
            s.keyOverrides = app.keyOverrides;  // session [Keys] for custom
            s.keyProfile = ids[pick];
            applyKeymap(app, s);  // also mirrors into app.keyProfile
        }
        app.settingsKeysOpen = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    // Language dropdown picks: 0 = Auto, then the registry languages
    if (action >= SET_LANG_PICK_BASE) {
        int pick = action - SET_LANG_PICK_BASE;
        if (pick == 0) {
            app.languageSetting = -1;
            app.currentLanguageIndex = detectSystemLanguage();
        } else if (pick - 1 < languageCount()) {
            app.languageSetting = pick - 1;
            app.currentLanguageIndex = pick - 1;
        }
        // The interface formats pick up the new language's CJK fonts
        if (app.dwriteFactory) updateOverlayFormats(app);
        app.settingsLangOpen = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (action != SET_LANG_DROPDOWN) app.settingsLangOpen = false;
    if (action != SET_KEYS_DROPDOWN) app.settingsKeysOpen = false;
    if (action != SET_STAMP_DROPDOWN) app.settingsStampOpen = false;
    switch (action) {
        case SET_CLOSE: closeSettings(app, hwnd); return;
        case SET_SECTION_GENERAL: app.settingsSection = 0; app.settingsScroll = 0.0f; break;
        case SET_SECTION_APPEARANCE: app.settingsSection = 1; app.settingsScroll = 0.0f; break;
        case SET_SECTION_EDITOR: app.settingsSection = 2; app.settingsScroll = 0.0f; app.frontmatterMenu = -1; break;
        case SET_SECTION_FRONTMATTER: app.settingsSection = 3; break;
        case SET_TOGGLE_FOLDERSEARCH:
            app.folderSearchEnabled = !app.folderSearchEnabled;
            if (!app.folderSearchEnabled) clearFolderSearch(app);
            break;
        case SET_TOGGLE_BROWSEFOCUS:
            app.browserFocusPath = !app.browserFocusPath;
            break;
        case SET_TOGGLE_OPENTABS:
            app.openInTabs = !app.openInTabs;
            // Takes effect for the very next Explorer open, no window
            // closing required; also keeps older windows' exit saves
            // from clobbering it (they no longer write this flag)
            persistOpenInTabs(app);
            break;
        case SET_TOGGLE_REOPENTABS:
            // Kept now: this window's close and the next launch both read
            // it from settings.ini (#323)
            app.reopenTabs = !app.reopenTabs;
            persistReopenTabs(app);
            break;
        case SET_TOGGLE_UPDATES:
            setUpdateChecks(app, !app.updateCheckEnabled);
            break;
        case SET_TOGGLE_NOTIFICATIONS: {
            // Persisted now and left as on disk at exit, like openInTabs:
            // other windows read it when they start (#273)
            signalSetNotifications(app, !app.showNotifications);
            Settings settings = loadSettings();
            settings.showNotifications = app.showNotifications;
            saveSettings(settings);
            break;
        }
        case SET_TOGGLE_KEEPDELETED: {
            tabsSetKeepDeleted(app, !app.keepDeletedTabs);
            Settings settings = loadSettings();
            settings.keepDeletedTabs = app.keepDeletedTabs;
            saveSettings(settings);
            break;
        }
        case SET_TOGGLE_ASSISTS:
            app.editorAssists = !app.editorAssists;
            persistEditorMode(app);
            break;
        case SET_TOGGLE_HIGHLIGHT:
            // The source's lines are laid out again, in colour or plain (#268)
            app.editorHighlight = !app.editorHighlight;
            app.clearEditorLineLayoutCache();
            persistEditorMode(app);
            break;
        case SET_TOGGLE_WORDCOUNT:
            app.showWordCount = !app.showWordCount;
            app.editorDocCountsStale = true;
            persistWordCount(app);
            break;
        case SET_TOGGLE_CLOSE_DRAFTS:
            app.closeKeepsDrafts = !app.closeKeepsDrafts;
            persistCloseKeepsDrafts(app);
            break;
        case SET_OPEN_READING:
        case SET_OPEN_LIVE:
        case SET_OPEN_SOURCE:
            // The view Markdown files open in (#322), from the next file
            // opened on; kept now, for the next window to read
            app.openMode = action == SET_OPEN_LIVE ? OPEN_LIVE
                         : action == SET_OPEN_SOURCE ? OPEN_SOURCE : OPEN_READING;
            persistOpenMode(app);
            break;
        case SET_FOLD_OFF:
        case SET_FOLD_ON:
        case SET_FOLD_FOLDED:
            // Folding sections (#316); Folded folds the page being read too
            app.foldSections = action != SET_FOLD_OFF;
            app.foldOnOpen = action == SET_FOLD_FOLDED;
            if (action == SET_FOLD_FOLDED) foldAllSections(app, true);
            app.layoutDirty = true;
            break;
        case SET_TOGGLE_VERTICAL:
            app.verticalTabs = !app.verticalTabs;
            app.verticalShownId = -1;
            app.showTabSwitcher = false;
            app.tabHits.clear();
            app.layoutDirty = true;
            break;
        case SET_TOGGLE_READERLINES:
            app.readerLines = !app.readerLines;
            app.layoutDirty = true;
            break;
        case SET_TOGGLE_HEADRULES:
            app.headingRules = !app.headingRules;
            // Layout shifts (the rule adds height), so a repaint alone
            // is not enough
            app.layoutDirty = true;
            break;
        case SET_TOGGLE_ESCAPE_EXIT:
            app.escapeToExit = !app.escapeToExit;
            break;
        case SET_TOGGLE_STRICT_BREAKS:
            app.strictLineBreaks = !app.strictLineBreaks;
            app.layoutDirty = true;
            break;
        case SET_TOGGLE_WRAPCODE:
            // Long lines in code blocks (#324): the blocks change height
            app.wrapCode = !app.wrapCode;
            app.layoutDirty = true;
            break;
        case SET_LOCATE_PANDOC: {
            wchar_t path[MAX_PATH]{};
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter =
                L"pandoc.exe\0pandoc.exe\0Programs (*.exe)\0*.exe\0\0";
            ofn.lpstrFile = path;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (runOpenFileDialog(ofn)) {
                pandocSetUserPath(app, path);
            }
            break;
        }
        case SET_LOCATE_PLANTUML: {
            // The picker accepts a plantuml.exe or a plantuml.jar; a jar
            // resolves java.exe from PATH (no second java setting).
            wchar_t path[MAX_PATH]{};
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter =
                L"PlantUML or Java (*.exe;*.jar)\0*.exe;*.jar\0"
                L"Executables (*.exe)\0*.exe\0"
                L"Java archives (*.jar)\0*.jar\0\0";
            ofn.lpstrFile = path;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            // Through the shared helper: the dialog must not move the
            // working directory (#253), where a java.exe beside the jar
            // would then be found before PATH
            if (runOpenFileDialog(ofn)) {
                plantumlSetUserPath(app, path);
            }
            break;
        }
        case SET_TOGGLE_FOLLOW:
            app.followSystemTheme = !app.followSystemTheme;
            if (app.followSystemTheme) {
                if (app.theme.isDark) app.darkThemeIndex = app.currentThemeIndex;
                else app.lightThemeIndex = app.currentThemeIndex;
                PostMessageW(hwnd, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet");
            }
            break;
        case SET_TOGGLE_WRAP:
            app.editorWordWrap = !app.editorWordWrap;
            app.clearEditorLineLayoutCache();
            break;
        case SET_TOGGLE_PREVIEW:
            app.editorShowPreview = !app.editorShowPreview;
            app.layoutDirty = true;
            break;
        case SET_OPEN_THEMES:
            app.showSettings = false;
            openThemeChooser(app);
            break;
        case SET_NEW_THEME:
            openThemeEditor(app, false);
            break;
        case SET_EDIT_THEME:
            openThemeEditor(app, true);
            break;
        case SET_IMPORT_THEME:
            importThemeFile(app);
            break;
        case SET_TOC_LEFT: app.tocOnLeft = true; break;
        case SET_LANG_DROPDOWN:
            app.settingsLangOpen = !app.settingsLangOpen;
            break;
        case SET_KEYS_DROPDOWN:
            app.settingsKeysOpen = !app.settingsKeysOpen;
            break;
        case SET_STAMP_DROPDOWN:
            app.settingsStampOpen = !app.settingsStampOpen;
            break;
        case SET_EDIT_KEYS:
            app.showSettings = false;
            app.showShortcutEditor = true;
            app.shortcutEditorRow = -1;
            break;
        case SET_TOC_RIGHT: app.tocOnLeft = false; break;
        case SET_OPEN_INI:
            ShellExecuteW(nullptr, L"open", configFilePathForShell(getSettingsPath()).c_str(),
                          nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case SET_OPEN_THEMES_INI:
            openThemesIniFile();
            break;
        case SET_OPEN_LANGS_INI:
            openLanguagesIniFile();
            break;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void handleMouseWheel(App& app, HWND hwnd, WPARAM wParam, LPARAM lParam) {
    tabHoverCardDismiss(app, hwnd);
    // Lightbox: the wheel zooms the image around the cursor
    if (app.showLightbox) {
        float delta = (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        float factor = delta > 0 ? 1.15f : 1.0f / 1.15f;
        float oldZoom = app.lightboxZoom;
        app.lightboxZoom =
            std::max(0.2f, std::min(oldZoom * factor, 10.0f));
        float ratio = app.lightboxZoom / std::max(0.0001f, oldZoom);
        float cx = (float)app.width * 0.5f;
        float cy = (chromeTopHeight(app) + (float)app.height) * 0.5f;
        app.lightboxPanX =
            (float)app.mouseX - cx - ((float)app.mouseX - cx - app.lightboxPanX) * ratio;
        app.lightboxPanY =
            (float)app.mouseY - cy - ((float)app.mouseY - cy - app.lightboxPanY) * ratio;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Scrolling moves the document under a stationary cursor: drop any
    // link peek so it cannot go stale
    if (app.linkPeekActive || !app.linkPeekUrl.empty()) {
        clearLinkPeek(app);
        KillTimer(hwnd, TIMER_LINK_PEEK);
    }

    // Theme editor: wheel scrolls the font list
    if (app.showThemeEditor) {
        float delta = (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        const auto& colors = app.themeEditorColorListRect;
        if (app.mouseX >= colors.left && app.mouseX <= colors.right &&
            app.mouseY >= colors.top && app.mouseY <= colors.bottom) {
            app.themeEditorColorScroll = std::max(0.0f, app.themeEditorColorScroll - delta * dpi(app, 78.0f));
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        const D2D1_RECT_F& list = app.themeEditorFontListRect;
        if (app.mouseX >= list.left && app.mouseX <= list.right &&
            app.mouseY >= list.top && app.mouseY <= list.bottom) {
            app.themeEditorFontScroll -= delta * dpi(app, 78.0f);
            if (app.themeEditorFontScroll < 0) app.themeEditorFontScroll = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }

    if (app.showTabSwitcher) {
        scrollTabSwitcher(app, GET_WHEEL_DELTA_WPARAM(wParam));
        return;
    }
    if (app.showThemeChooser) {
        themeChooserWheel(app, (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA);
        return;
    }

    if (app.showSettings) {
        const float notches = (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        if (!settingsWheel(app, notches)) frontmatterScroll(app, notches);
        return;
    }

    // Print preview: the wheel flips pages
    if (app.showPrintPreview) {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        printPreviewSetPage(app, app.printPreviewPage + (delta < 0 ? 1 : -1));
        return;
    }
    // A text menu goes with the page it was opened over
    liveCloseMenu(app);
    if (sheetActive(app)) sheetCloseTextMenu(app);
    // A turn that only closes a menu does nothing else over the tab strip
    const bool menuWasOpen = app.showContextMenu || app.showTabMenu;
    if (app.showContextMenu) {
        app.showContextMenu = false;
        app.contextMenuAnimation = 0;
        app.hoveredContextMenuItem = -1;
    }
    if (app.showTabMenu) closeTabMenu(app);
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    float delta = (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;

    // Over the tab strip the wheel steps through the tabs, wrapping at both
    // ends, as a turn down moves right (#272). Ctrl+wheel still zooms. A
    // touchpad's small deltas add up to a notch per tab, and a pause or a
    // change of direction starts the count afresh.
    // Empty strip space is HTCAPTION for dragging. The last client
    // mouse move can be elsewhere, or cleared by WM_MOUSELEAVE (#361).
    POINT wheel{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    if (!ctrl && !app.showTabSwitcher && !app.showHelp && app.tabs.size() > 1 &&
        tabStripVisible(app) && ScreenToClient(hwnd, &wheel) &&
        wheel.y >= 0 && wheel.y < chromeTopHeight(app) &&
        wheel.x >= appMenuButtonRect(app).right && wheel.x < captionIslandLeft(app)) {
        if (!menuWasOpen) {
            const auto now = std::chrono::steady_clock::now();
            if (now - app.tabWheelLast > std::chrono::milliseconds(400) ||
                (app.tabWheelAccum > 0.0f) != (delta > 0.0f)) {
                app.tabWheelAccum = 0.0f;
            }
            app.tabWheelLast = now;
            app.tabWheelAccum += delta;
            while (app.tabWheelAccum >= 1.0f) { tabCycle(app, hwnd, -1); app.tabWheelAccum -= 1.0f; }
            while (app.tabWheelAccum <= -1.0f) { tabCycle(app, hwnd, 1); app.tabWheelAccum += 1.0f; }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Help overlay scroll
    if (app.showHelp) {
        app.helpScroll -= delta * dpi(app, 60.0f);
        if (app.helpScroll < 0) app.helpScroll = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // A sheet: the wheel pans, Ctrl+wheel zooms about the pointer
    if (sheetActive(app) && !app.showThemeChooser &&
        sheetMouseWheel(app, hwnd, (float)GET_WHEEL_DELTA_WPARAM(wParam), false, app.mouseX, app.mouseY)) {
        return;
    }

    // Route the wheel over either pane through the same scroll handler (#77).
    if (app.editMode && !app.editorReadingPreview && !editorLiveOn(app)) {
        float sepX = app.editorShowPreview
            ? app.width * app.editorSplitRatio
            : static_cast<float>(app.width);
        if (ctrl && app.mouseX < sepX) {
            applyZoomDelta(app, delta);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (!ctrl) {
            handleEditorMouseWheel(app, hwnd, delta);
            return;
        }
        // Ctrl over the preview pane: fall through to document zoom
    }

    if (!ctrl && verticalTabsVisible(app) && app.mouseX < folderBrowserPanelWidth(app) &&
        app.mouseY >= chromeTopHeight(app)) {
        scrollVerticalTabs(app, delta);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    // Handle folder browser scroll (not when Ctrl is held — that's zoom)
    if (app.showFolderBrowser && !ctrl) {
        float panelWidth = folderBrowserPanelWidth(app);
        float panelX = -panelWidth * (1.0f - app.folderBrowserAnimation);
        if (app.mouseX >= panelX && app.mouseX <= panelX + panelWidth) {
            // Scroll folder list, as far as the card draws it: older
            // row sizes stopped short of the last rows in short folders
            app.folderBrowserScroll = std::clamp(app.folderBrowserScroll - delta * dpi(app, 60.0f),
                                                 0.0f, folderBrowserMaxScroll(app));
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
    }

    // The search results panel scrolls its own list (#246)
    if (!ctrl && searchPanelWheel(app, (float)app.mouseX, (float)app.mouseY, delta)) {
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Handle TOC scroll (not when Ctrl is held — that's zoom)
    if (app.showToc && !ctrl) {
        float panelWidth = tocPanelWidth(app);
        float panelX = tocPanelX(app, panelWidth);
        if (app.mouseX >= panelX && app.mouseX <= panelX + panelWidth) {
            app.tocScroll -= delta * dpi(app, 60.0f);
            float maxScroll = tocMaxScroll(app);
            app.tocScroll = std::max(0.0f, std::min(app.tocScroll, maxScroll));
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
    }

    if (ctrl) {
        // Zoom in/out — scale scroll position to keep content anchored
        applyZoomDelta(app, delta);
    } else if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        // Shift+wheel: horizontal scroll (wheel up = left), same as tilt wheels
        app.targetScrollX -= delta * dpi(app, 60.0f);
        float maxScrollX = std::max(
            0.0f, app.contentWidth - documentViewportWidth(app));
        app.targetScrollX = std::max(0.0f, std::min(app.targetScrollX, maxScrollX));
        app.scrollX = app.targetScrollX;
    } else {
        // Normal scroll, as far as the scrollbar goes: Live's page grows
        // with the block open in it
        app.targetScrollY -= delta * dpi(app, 60.0f);
        float maxScroll = std::max(0.0f, (editorLiveOn(app) ? livePageHeight(app) : app.contentHeight) - app.height);
        app.targetScrollY = std::max(0.0f, std::min(app.targetScrollY, maxScroll));
        app.scrollY = app.targetScrollY;
    }

    InvalidateRect(hwnd, nullptr, FALSE);
}

void handleMouseHWheel(App& app, HWND hwnd, WPARAM wParam, LPARAM) {
    tabHoverCardDismiss(app, hwnd);
    if (sheetActive(app) && !app.showThemeChooser && !app.showHelp && !app.showSettings &&
        sheetMouseWheel(app, hwnd, (float)GET_WHEEL_DELTA_WPARAM(wParam), true, app.mouseX, app.mouseY)) {
        return;
    }
    // Horizontal scroll
    float delta = (float)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * dpi(app, 60.0f);
    // Over the source, its long unwrapped lines pan (#314)
    if (app.editMode && app.mouseX < editorPaneWidth(app)) {
        editorScrollHorizontally(app, hwnd, delta);
        return;
    }
    app.targetScrollX += delta;

    float maxScrollX = std::max(
        0.0f, app.contentWidth - documentViewportWidth(app));
    app.targetScrollX = std::max(0.0f, std::min(app.targetScrollX, maxScrollX));
    app.scrollX = app.targetScrollX;

    InvalidateRect(hwnd, nullptr, FALSE);
}

// The document's scrollbars at a point: the vertical bar's band at the
// viewport's right edge, which a right-docked TOC pushes left of the
// window's, and the horizontal bar's along the foot while the content is
// wider than the viewport
static void documentScrollbarsAt(const App& app, float x, float y, bool& vertical, bool& horizontal) {
    const float band = dpi(app, 14.0f);  // hit area
    const float left = documentViewportX(app);
    const float width = documentViewportWidth(app);
    vertical = app.verticalScrollbarVisible && x >= left + width - band && x <= left + width;
    horizontal = app.contentWidth > width && y >= app.height - band && x >= left && x <= left + width;
}

// A press on a scrollbar takes its thumb; on the track, off the thumb, the
// thumb is centred there first
static void beginDocumentScrollbarDrag(App& app, HWND hwnd, bool vertical) {
    if (vertical) {
        app.scrollbarDragging = true;
        app.scrollbarDragStartY = (float)app.mouseY;
        app.scrollbarDragStartScroll = app.scrollY;
        const ScrollbarGeometry bar = documentScrollbarV(app);
        if (app.mouseY < bar.thumbStart || app.mouseY > bar.thumbStart + bar.thumbLength) {
            app.scrollY = bar.scrollForThumb((float)app.mouseY - bar.thumbLength / 2);
            app.targetScrollY = app.scrollY;
            app.scrollbarDragStartScroll = app.scrollY;
            if (app.editMode) editorFollowPreview(app);  // as for the drag (#280)
        }
    } else {
        app.hScrollbarDragging = true;
        app.hScrollbarDragStartX = (float)app.mouseX;
        app.hScrollbarDragStartScroll = app.scrollX;
        const ScrollbarGeometry bar = documentScrollbarH(app);
        if (app.mouseX < bar.thumbStart || app.mouseX > bar.thumbStart + bar.thumbLength) {
            app.scrollX = bar.scrollForThumb((float)app.mouseX - bar.thumbLength / 2);
            app.targetScrollX = app.scrollX;
            app.hScrollbarDragStartScroll = app.scrollX;
        }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

bool documentScrollbarHover(App& app, HWND hwnd, int x, int y) {
    bool vertical = false, horizontal = false;
    if ((float)y >= chromeTopHeight(app)) documentScrollbarsAt(app, (float)x, (float)y, vertical, horizontal);
    if (vertical != app.scrollbarHovered || horizontal != app.hScrollbarHovered) {
        app.scrollbarHovered = vertical;
        app.hScrollbarHovered = horizontal;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    if (!vertical && !horizontal) return false;
    SetCursor(cursorArrow);
    return true;
}

bool documentScrollbarPress(App& app, HWND hwnd, int x, int y) {
    bool vertical = false, horizontal = false;
    if ((float)y >= chromeTopHeight(app)) documentScrollbarsAt(app, (float)x, (float)y, vertical, horizontal);
    if (!vertical && !horizontal) return false;
    app.mouseDown = true;
    app.mouseX = x;
    app.mouseY = y;
    SetCapture(hwnd);
    beginDocumentScrollbarDrag(app, hwnd, vertical);
    return true;
}

static bool moveDocumentScrollbarDrag(App& app, HWND hwnd) {
    if (!app.scrollbarDragging && !app.hScrollbarDragging) return false;
    // Mouse capture owns this gesture across panels, title bars and window
    // edges. Hover routing must never intercept movement during the drag.
    SetCursor(cursorArrow);
    // The thumb moves with the pointer along the track as drawn: below the
    // tab strip, short of the other bar (#287)
    if (app.scrollbarDragging) {
        const ScrollbarGeometry bar = documentScrollbarV(app);
        const float travel = bar.trackLength - bar.thumbLength;
        if (bar.maxScroll > 0 && travel > 0) {
            const float deltaY = (float)app.mouseY - app.scrollbarDragStartY;
            app.scrollY = std::clamp(app.scrollbarDragStartScroll + deltaY / travel * bar.maxScroll,
                                     0.0f, bar.maxScroll);
            app.targetScrollY = app.scrollY;
            // Beside the editor the preview follows the editor each
            // frame, so the editor goes where the thumb is taken (#280)
            if (app.editMode) editorFollowPreview(app);
        }
    } else {
        const ScrollbarGeometry bar = documentScrollbarH(app);
        const float travel = bar.trackLength - bar.thumbLength;
        if (bar.maxScroll > 0 && travel > 0) {
            const float deltaX = (float)app.mouseX - app.hScrollbarDragStartX;
            app.scrollX = std::clamp(app.hScrollbarDragStartScroll + deltaX / travel * bar.maxScroll,
                                     0.0f, bar.maxScroll);
            app.targetScrollX = app.scrollX;
        }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

static void endDocumentScrollbarDrag(App& app, HWND hwnd, bool cancel) {
    if (!app.scrollbarDragging && !app.hScrollbarDragging) return;
    app.scrollbarDragging = app.hScrollbarDragging = false;
    app.mouseDown = app.selecting = false;
    app.swallowNextMouseUp = cancel;
    // Clear state before ReleaseCapture synchronously sends WM_CAPTURECHANGED.
    if (GetCapture() == hwnd) ReleaseCapture();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void cancelDocumentScrollbarDrag(App& app, HWND hwnd) {
    endDocumentScrollbarDrag(app, hwnd, true);
}

void cancelAppMenuPress(App& app, HWND hwnd) {
    if (!app.appMenuPressed) return;
    app.appMenuPressed = false;
    app.swallowNextMouseUp = true;
    if (GetCapture() == hwnd) ReleaseCapture();
    InvalidateRect(hwnd, nullptr, FALSE);
}

void handleMouseMove(App& app, HWND hwnd, LPARAM lParam) {
    if (app.appMenuPressed) {
        app.mouseX = GET_X_LPARAM(lParam);
        app.mouseY = GET_Y_LPARAM(lParam);
        if (!appMenuAvailable(app) || GetCapture() != hwnd) {
            cancelAppMenuPress(app, hwnd);
            return;
        }
        const UINT windowDpi = GetDpiForWindow(hwnd);
        const int thresholdX = std::max(1, GetSystemMetricsForDpi(SM_CXDRAG, windowDpi));
        const int thresholdY = std::max(1, GetSystemMetricsForDpi(SM_CYDRAG, windowDpi));
        if (std::abs(app.mouseX - app.appMenuPressPoint.x) >= thresholdX ||
            std::abs(app.mouseY - app.appMenuPressPoint.y) >= thresholdY) {
            POINT screen = app.appMenuPressPoint;
            ClientToScreen(hwnd, &screen);
            // Clear the gesture before releasing capture; the native move
            // loop then handles snapping, maximized restore and window drops.
            cancelAppMenuPress(app, hwnd);
            closeContextMenu(app);
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(screen.x, screen.y));
        }
        return;
    }
    if (tableEditMouseMove(app, static_cast<float>(GET_X_LPARAM(lParam)),
                              static_cast<float>(GET_Y_LPARAM(lParam)))) return;
    if (searchInputMouseMove(app, static_cast<float>(GET_X_LPARAM(lParam)),
                            static_cast<float>(GET_Y_LPARAM(lParam)))) return;
    bool mouseMoved = app.mouseX != GET_X_LPARAM(lParam) || app.mouseY != GET_Y_LPARAM(lParam);
    app.mouseX = GET_X_LPARAM(lParam);
    app.mouseY = GET_Y_LPARAM(lParam);
    // The preview header covers the menu and tab strip (#355).
    if (app.showPrintPreview) {
        setPrintPreviewCursor(app, (float)app.mouseX, (float)app.mouseY);
        return;
    }
    // Handle the chooser before the strip so moving back to its button
    // also ends a card preview.
    if (app.showThemeChooser) {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tracking);
        setThemeChooserCursor(app, (float)app.mouseX, (float)app.mouseY);
        const int hit = themeChooserHitAt(app, (float)app.mouseX, (float)app.mouseY);
        if (hit >= 0 && hit != app.currentThemeIndex) {
            if (app.themeChooserPreviewBase < 0) app.themeChooserPreviewBase = app.currentThemeIndex;
            applyTheme(app, hit);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (hit < 0 && app.themeChooserPreviewBase >= 0) {
            restoreThemePreview(app);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }
    // An open text menu lights its rows and has the arrow wherever the pointer goes
    if (liveMenuMouseMove(app, hwnd, app.mouseX, app.mouseY) ||
        (sheetActive(app) && sheetTextMenuMouseMove(app, hwnd, app.mouseX, app.mouseY))) {
        return;
    }
    // A press that began on a sheet keeps the pointer, over the strip too
    if (sheetActive(app) && sheetPressed(app)) {
        sheetMouseMove(app, hwnd, app.mouseX, app.mouseY);
        return;
    }

    if (app.showToc || browserSlotOpen(app)) {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tracking);
        if (mouseMoved) InvalidateRect(hwnd, nullptr, FALSE);
    }

    if (app.panelResize.panel != SidePanel::None) {
        sidePanelResizeMove(app, static_cast<float>(app.mouseX));
        SetCursor(cursorSizeWE);
        return;
    }

    if (moveDocumentScrollbarDrag(app, hwnd)) return;
    if (panelScrollbarMove(app, static_cast<float>(app.mouseY))) {
        SetCursor(cursorArrow);
        return;
    }

    // A dragged editor selection owns the pointer wherever it goes, over
    // the tab strip or the search bar too (#289)
    if (app.editMode && app.editorTextDrag.armed) {
        handleEditorMouseMove(app, hwnd, app.mouseX, app.mouseY);
        return;
    }

    bool iconHover = appMenuButtonAt(app, (float)app.mouseX, (float)app.mouseY);
    if (iconHover != app.appMenuHover) {
        app.appMenuHover = iconHover;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    if (iconHover && appMenuAvailable(app) && app.tabDragIndex < 0 &&
        !app.editorSelecting && !app.editorTextDrag.armed && !app.draggingSeparator && !app.selecting) {
        SetCursor(cursorHand);
        return;
    }
    // An armed tab drag owns the mouse until release (capture held)
    if (app.tabDragIndex >= 0) {
        tabDragMove(app, hwnd, app.mouseX, app.mouseY);
        return;
    }

    // Lightbox: drag pans the image
    if (app.showLightbox) {
        if (app.lightboxDragging) {
            int dx = app.mouseX - app.lightboxDragStartX;
            int dy = app.mouseY - app.lightboxDragStartY;
            if (abs(dx) > 3 || abs(dy) > 3) app.lightboxDragMoved = true;
            app.lightboxPanX = app.lightboxDragPanX + (float)dx;
            app.lightboxPanY = app.lightboxDragPanY + (float)dy;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        int hudHit = lightboxHudHitTest(app, (float)app.mouseX, (float)app.mouseY);
        if (hudHit != app.lightboxHudHover) {
            // Only the zoom bar's highlight follows the pointer
            app.lightboxHudHover = hudHit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        D2D1_RECT_F img = lightboxImageRect(app);
        bool over = hudHit > 0 ||
                    ((float)app.mouseX >= img.left &&
                     (float)app.mouseX <= img.right &&
                     (float)app.mouseY >= img.top &&
                     (float)app.mouseY <= img.bottom);
        SetCursor(over || app.lightboxDragging ? cursorHand : cursorArrow);
        return;
    }

    // Tab strip hover (close-button reveal) and switcher row hover
    {
        int newHover = -1;
        bool overStripButton = false;  // + and chevron want the hand too
        if ((float)app.mouseY < chromeTopHeight(app)) {
            for (const App::TabHit& hit : app.tabHits) {
                if (app.mouseX >= hit.rect.left &&
                    app.mouseX <= hit.rect.right &&
                    app.mouseY >= hit.rect.top &&
                    app.mouseY <= hit.rect.bottom) {
                    if (hit.index >= 0) {
                        newHover = hit.index;
                    } else {
                        overStripButton = true;
                    }
                    break;
                }
            }
        }
        if (newHover != app.hoveredTab) {
            app.hoveredTab = newHover;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        tabHoverCardTrack(app, hwnd, newHover);
        if (app.captionButtonHover) {
            // The pointer is back in the client area
            app.captionButtonHover = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (app.showTabSwitcher) {
            int rowHover = -1;
            for (const auto& [rect, index] : app.tabSwitcherHits) {
                if (app.mouseX >= rect.left && app.mouseX <= rect.right &&
                    app.mouseY >= rect.top && app.mouseY <= rect.bottom) {
                    rowHover = index;
                    break;
                }
            }
            if (rowHover != app.tabSwitcherHover) {
                app.tabSwitcherHover = rowHover;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            SetCursor(rowHover >= 0 ? cursorHand : cursorArrow);
            return;
        }
        if (newHover >= 0 || overStripButton) {
            SetCursor(cursorHand);
            return;
        }
    }

    // Modal overlays own the cursor while open. Their hit rectangles are
    // rebuilt during render, so cursor and mouse-up use the same geometry.
    if (app.showThemeEditor) {
        setCursorFromHits(app.themeEditorHits, (float)app.mouseX,
                          (float)app.mouseY, true);
        return;
    }
    // Tab menu open: hover tracks its items only (the menu sits above
    // every panel, like the strip that spawned it)
    if (app.showTabMenu) {
        int item = tabMenuItemAt(app, (float)app.mouseX, (float)app.mouseY);
        if (item != app.tabMenuHover) {
            app.tabMenuHover = item;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        SetCursor(item >= 0 ? cursorHand : cursorArrow);
        return;
    }
    if (app.showShortcutEditor) {
        setCursorFromHits(app.shortcutHits, (float)app.mouseX,
                          (float)app.mouseY);
        return;
    }
    if (app.editMode && app.confirmExitPending) {
        setCursorFromHits(app.confirmExitHits, (float)app.mouseX,
                          (float)app.mouseY);
        return;
    }

    // Settings: drag a slider if one is held, and show a hand over controls
    // instead of the document's text caret
    if (app.showSettings) {
        if (app.frontmatterDrag >= 0) {
            frontmatterMouseMove(app, (float)app.mouseX, (float)app.mouseY);
            SetCursor(LoadCursor(nullptr, IDC_SIZENS));
            return;
        }
        if (app.settingsDragSlider) {
            settingsSliderApply(app, app.settingsDragSlider, (float)app.mouseX);
            SetCursor(cursorSizeWE);
            return;
        }
        setCursorFromHits(app.settingsHits, (float)app.mouseX,
                          (float)app.mouseY, false, true);
        if (mouseMoved) InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Context menu open: hover tracks menu items only — document hover
    // (code-block copy button, link underline) stays suppressed underneath
    if (app.showContextMenu) {
        bool repaint = updateContextMenuHover(app, (float)app.mouseX,
                                             (float)app.mouseY, mouseMoved);
        int item = app.hoveredContextMenuItem;
        if (app.hoveredCodeBlock != -1) {
            app.hoveredCodeBlock = -1;
            repaint = true;
        }
        if (!app.hoveredLink.empty()) {
            app.hoveredLink.clear();
            repaint = true;
        }
        SetCursor(contextMenuItemEnabled(app, item) ? cursorHand : cursorArrow);
        if (repaint) InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Help overlay scrollbar dragging
    if (app.helpScrollbarDragging) {
        SetCursor(cursorArrow);
        float maxScroll = std::max(0.0f, app.helpContentHeight - app.helpVisibleHeight);
        if (maxScroll > 0) {
            float sbHeight = app.helpVisibleHeight / app.helpContentHeight * app.helpVisibleHeight;
            sbHeight = std::max(sbHeight, dpi(app, 20.0f));
            float trackHeight = app.helpVisibleHeight - sbHeight;

            float deltaY = (float)app.mouseY - app.helpScrollbarDragStartY;
            float scrollDelta = (trackHeight > 0) ? (deltaY / trackHeight) * maxScroll : 0;
            app.helpScroll = app.helpScrollbarDragStartScroll + scrollDelta;
            app.helpScroll = std::max(0.0f, std::min(app.helpScroll, maxScroll));
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }
    if (app.showHelp) {
        SetCursor(cursorArrow);
        return;
    }

    // A side panel list's scrollbar: an arrow, not a row's hand (#287),
    // and its thumb lights up
    if (panelScrollbarAt(app, static_cast<float>(app.mouseX), static_cast<float>(app.mouseY)) !=
        PanelList::None) {
        SetCursor(cursorArrow);
        if (mouseMoved) InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    if (app.showSearch) {
        // Row hover in the results panel follows the pointer (#246)
        if (app.showSearchPanel && mouseMoved) InvalidateRect(hwnd, nullptr, FALSE);
        // A selection being dragged out on the page goes on wherever the
        // pointer is: every move ended here, so with the bar open no drag
        // selected anything, in the editor or the reading view (#319)
        const bool pageDrag = app.selecting || app.editorSelecting || app.draggingSeparator || liveDragging(app);
        if (!pageDrag) {
            if (searchPanelSetCursor(app, (float)app.mouseX, (float)app.mouseY)) return;
            if (searchBarCursor(app, (float)app.mouseX, (float)app.mouseY)) return;
            // Beside the bar the editor has its own pointer: the beam over
            // the text, the rail's names, the seam. The reading view keeps
            // the arrow while it finds
            if (!app.editMode) {
                SetCursor(cursorArrow);
                return;
            }
        }
    }

    if (sidePanelResizeAt(app, static_cast<float>(app.mouseX), static_cast<float>(app.mouseY)) != SidePanel::None) {
        SetCursor(cursorSizeWE);
        if (mouseMoved) InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    if (app.showFolderBrowser) {
        FolderBrowserMetrics fbm = folderBrowserMetrics(app);
        bool inside = app.mouseX >= fbm.panelX &&
                      app.mouseX <= fbm.panelX + fbm.panelWidth;
        if (inside || !app.browserPinned) {
            setFolderBrowserCursor(app, (float)app.mouseX, (float)app.mouseY);
            if (inside) InvalidateRect(hwnd, nullptr, FALSE);  // row hover
            return;
        }
        // Pinned (#156): the document beside the panel keeps its hover
    }
    if (app.showToc) {
        float tocW = tocPanelWidth(app);
        float tocX = tocPanelX(app, tocW);
        bool inside = app.mouseX >= tocX && app.mouseX <= tocX + tocW;
        if (inside || !app.tocPinned) {
            setTocCursor(app, (float)app.mouseX, (float)app.mouseY);
            if (inside) InvalidateRect(hwnd, nullptr, FALSE);  // row hover
            return;
        }
    }

    // Annotation editor: hand over its buttons, beam over the note field
    if (app.annotEditorOpen && !app.editMode) {
        if (annotationEditorButtonAt(app, (float)app.mouseX,
                                     (float)app.mouseY) != 0) {
            SetCursor(cursorHand);
        } else if (annotationEditorContains(app, (float)app.mouseX,
                                            (float)app.mouseY)) {
            SetCursor(cursorIBeam);
        } else {
            SetCursor(cursorArrow);
        }
        return;
    }

    // A sheet: hover, cursor and its menu
    if (sheetActive(app) && sheetMouseMove(app, hwnd, app.mouseX, app.mouseY)) return;

    // Edit mode: handle separator drag, editor selection, cursor shape
    if (app.editMode) {
        // The rail's export flyout hangs over the page: it lights its rows first
        if (app.editCtxOpen && editorLiveOn(app) && editCtxMouseMove(app, app.mouseX, app.mouseY)) {
            SetCursor(cursorArrow);
            return;
        }
        // A pointer gone from the rail to Live's page leaves no name behind
        if (app.editRailHover && (float)app.mouseX >= editRailWidth(app)) {
            app.editRailHover = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        // The source's citation list lights the row under the pointer
        if (editorCompletionMouseMove(app, hwnd, app.mouseX, app.mouseY)) {
            SetCursor(cursorArrow);
            return;
        }
        if (liveMouseMove(app, hwnd, app.mouseX, app.mouseY)) return;
        handleEditorMouseMove(app, hwnd, app.mouseX, app.mouseY);
        if (app.editCtxOpen) return;
        // The Read button owns the pointer while it shows (#245)
        if (app.readButtonHover) return;
        // If mouse is in the preview pane and not dragging separator, fall through for link hover etc.
        if ((float)app.mouseX < documentViewportX(app) ||
            app.draggingSeparator || app.editorSelecting || app.editorTextDrag.armed) return;
        // Quick-note empty state: hover feedback for Open and New sheet
        if (quickNoteEmptyStateActive(app) && app.editorShowPreview) {
            auto inside = [&](const D2D1_RECT_F& r) {
                return (float)app.mouseX >= r.left && (float)app.mouseX <= r.right &&
                       (float)app.mouseY >= r.top && (float)app.mouseY <= r.bottom;
            };
            bool overOpen = inside(app.quickNoteButtonRect);
            bool overSheet = inside(app.quickNoteSheetRect);
            if (overOpen != app.quickNoteButtonHover || overSheet != app.quickNoteSheetHover) {
                app.quickNoteButtonHover = overOpen;
                app.quickNoteSheetHover = overSheet;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (overOpen || overSheet) {
                SetCursor(cursorHand);
                return;
            }
        }
        // For preview pane, adjust mouseX to be relative to preview offset
        // but we leave the existing code to work with document coordinates
    }

    float previewOffsetX = documentViewportX(app);
    float docX = (app.mouseX - previewOffsetX) + app.scrollX;
    float docY = app.mouseY + app.scrollY;
    if (!app.frontmatterOverflow.empty() && mouseMoved) InvalidateRect(hwnd, nullptr, FALSE);

    // Text selection dragging: the focus follows the caret offset under
    // the mouse; word/line modes union the current word/line with the
    // originally clicked one (#83)
    if (app.selecting) {
        // Dragging near/past the top or bottom edge scrolls the document
        // (viewer only — the edit-mode preview is slaved to the editor)
        if (!app.editMode) {
            float band = 40.0f;
            float vel = 0.0f;
            if (app.mouseY < band) {
                vel = -(band - (float)app.mouseY) * 0.35f;
            } else if ((float)app.mouseY > app.height - band) {
                vel = ((float)app.mouseY - (app.height - band)) * 0.35f;
            }
            if (vel != 0.0f && app.selAutoScrollVel == 0.0f) {
                SetTimer(hwnd, TIMER_SELECT_SCROLL, 16, nullptr);
            } else if (vel == 0.0f && app.selAutoScrollVel != 0.0f) {
                KillTimer(hwnd, TIMER_SELECT_SCROLL);
            }
            app.selAutoScrollVel = vel;
        }
        size_t off = selectionOffsetAtPoint(app, docX, docY);
        if (app.selectionMode == App::SelectionMode::Word) {
            size_t ws, we;
            selectionWordRange(app, off, ws, we);
            app.selAnchor = std::min(app.selAnchorRangeStart, ws);
            app.selFocus = std::max(app.selAnchorRangeEnd, we);
            app.hasSelection = true;
        } else if (app.selectionMode == App::SelectionMode::Line) {
            size_t ls, le;
            if (selectionLineRange(app, off, ls, le)) {
                app.selAnchor = std::min(app.selAnchorRangeStart, ls);
                app.selFocus = std::max(app.selAnchorRangeEnd, le);
                app.hasSelection = true;
            }
        } else {
            app.selFocus = off;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Check scrollbar hover
    bool wasHovered = app.scrollbarHovered;
    bool wasHHovered = app.hScrollbarHovered;
    documentScrollbarsAt(app, (float)app.mouseX, (float)app.mouseY,
                         app.scrollbarHovered, app.hScrollbarHovered);

    // Check link hover
    std::string prevHoveredLink = app.hoveredLink;
    D2D1_RECT_F hoveredLinkBounds{};
    app.hoveredLink.clear();
    for (const auto& lr : app.linkRects) {
        if (docX >= lr.bounds.left && docX <= lr.bounds.right &&
            docY >= lr.bounds.top && docY <= lr.bounds.bottom) {
            app.hoveredLink = lr.url;
            hoveredLinkBounds = lr.bounds;
            break;
        }
    }

    // Start page hover drives its row and button highlights
    if (startPageActive(app)) {
        int hit = startPageHitAt(app, (float)app.mouseX, (float)app.mouseY);
        if (hit != app.startPageHover) {
            app.startPageHover = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (app.startPageHover != 0) {
        app.startPageHover = 0;
    }

    // Link peek: dwelling on a local .md link arms the preview timer;
    // binary targets such as .pdf have nothing to preview
    if (app.hoveredLink != prevHoveredLink) {
        clearLinkPeek(app);
        bool peekable = !app.editMode &&
                        ((app.hoveredLink.rfind("fileref-ok:", 0) == 0 &&
                          !qmd::fileRefIsExternal(qmd::splitLinkTarget(
                              app.hoveredLink.substr(11)).path)) ||
                         app.hoveredLink.rfind("wiki:", 0) == 0);
        if (peekable) {
            app.linkPeekUrl = app.hoveredLink;
            app.linkPeekAnchorDoc = hoveredLinkBounds;
            SetTimer(hwnd, TIMER_LINK_PEEK, 450, nullptr);
        } else {
            KillTimer(hwnd, TIMER_LINK_PEEK);
        }
    }

    // Check if over text
    app.overText = (findTextRectAt(app, (int)docX, (int)docY) != nullptr);

    // Check if hovering over any code block (show copy button on whole block)
    int prevHoveredCodeBlock = app.hoveredCodeBlock;
    app.hoveredCodeBlock = -1;
    for (int i = 0; i < (int)app.codeBlocks.size(); i++) {
        const auto& cb = app.codeBlocks[i];
        if (docX >= cb.bounds.left && docX <= cb.bounds.right &&
            docY >= cb.bounds.top && docY <= cb.bounds.bottom) {
            app.hoveredCodeBlock = i;
            break;
        }
    }

    // The heading line under the mouse shows its fold arrow (#316)
    const int prevHoveredFold = app.hoveredFold;
    app.hoveredFold = foldLineAt(app, docX, docY);

    // Table hover (shows the copy-as-TSV button)
    int prevHoveredTable = app.hoveredTable;
    app.hoveredTable = -1;
    for (int i = 0; i < (int)app.tableRects.size(); i++) {
        const auto& tb = app.tableRects[i];
        if (docX >= tb.bounds.left && docX <= tb.bounds.right &&
            docY >= tb.bounds.top && docY <= tb.bounds.bottom) {
            app.hoveredTable = i;
            break;
        }
    }

    // Annotation hover: rail squares first, then tinted text (#126)
    int prevHoveredAnnotation = app.hoveredAnnotation;
    app.hoveredAnnotation = -1;
    if (!app.annotations.empty() && !app.editMode) {
        app.hoveredAnnotation =
            annotationRailHit(app, (float)app.mouseX, (float)app.mouseY);
        if (app.hoveredAnnotation < 0) {
            app.hoveredAnnotation = annotationAtDocPoint(app, docX, docY);
        }
    }

    // Update cursor (using cached handles)
    if (app.showFolderBrowser) {
        float panelWidth = folderBrowserPanelWidth(app);
        float panelX = -panelWidth * (1.0f - app.folderBrowserAnimation);
        bool inPanel = (app.mouseX >= panelX && app.mouseX <= panelX + panelWidth);
        if (inPanel && app.hoveredFolderIndex >= 0) {
            SetCursor(cursorHand);
        } else {
            SetCursor(cursorArrow);
        }
        // Only invalidate when mouse is over the panel (hover tracking needed)
        if (inPanel)
            InvalidateRect(hwnd, nullptr, FALSE);
    } else if (app.showToc) {
        float panelWidth = tocPanelWidth(app);
        float panelX = tocPanelX(app, panelWidth);
        bool inPanel = (app.mouseX >= panelX && app.mouseX <= panelX + panelWidth);
        if (inPanel && app.hoveredTocIndex >= 0) {
            SetCursor(cursorHand);
        } else {
            SetCursor(cursorArrow);
        }
        // Only invalidate when mouse is over the panel (hover tracking needed)
        if (inPanel)
            InvalidateRect(hwnd, nullptr, FALSE);
    } else if (app.scrollbarHovered || app.scrollbarDragging ||
        app.hScrollbarHovered || app.hScrollbarDragging) {
        SetCursor(cursorArrow);
    } else if (signalMouseMove(app, (float)app.mouseX, (float)app.mouseY)) {
        SetCursor(cursorHand);
    } else if (startPageActive(app) && app.startPageHover != 0) {
        SetCursor(cursorHand);
    } else if (!app.annotationMarks.empty() &&
               (annotationRailHit(app, (float)app.mouseX,
                                  (float)app.mouseY) >= 0 ||
                annotationCopyButtonHit(app, (float)app.mouseX,
                                        (float)app.mouseY))) {
        SetCursor(cursorHand);
    } else if (taskRectAt(app) != nullptr || foldArrowAt(app, docX, docY) >= 0) {
        SetCursor(cursorHand);
    } else if (app.hoveredCodeBlock >= 0) {
        // Show hand cursor only when over the copy button area
        const auto& cb = app.codeBlocks[app.hoveredCodeBlock];
        float btnW = dpi(app, 72.0f);
        float btnH = dpi(app, 26.0f);
        float btnPad = 8.0f * app.contentScale * app.zoomFactor;
        float rightEdge = std::min(cb.bounds.right,
                                   app.scrollX + documentViewportWidth(app));
        float btnX = rightEdge - btnW - btnPad;
        float btnY = cb.bounds.top + btnPad;
        if ((docX >= btnX && docX <= btnX + btnW &&
             docY >= btnY && docY <= btnY + btnH) ||
            diagramPngButtonAt(app, app.mouseX, app.mouseY) ||
            diagramFitButtonAt(app, app.mouseX, app.mouseY) ||
            diagramZoomButtonAt(app, app.mouseX, app.mouseY) ||
            (!app.editMode && cb.isDiagram && !app.overText)) {
            SetCursor(cursorHand);
        } else if (app.overText) {
            SetCursor(cursorIBeam);
        } else {
            SetCursor(cursorArrow);
        }
    } else if (app.hoveredTable >= 0 &&
               (tableCopyButtonAt(app, app.mouseX, app.mouseY) ||
                tableFitButtonAt(app, app.mouseX, app.mouseY))) {
        SetCursor(cursorHand);
    } else if (!app.hoveredLink.empty()) {
        SetCursor(cursorHand);
    } else if (!app.editMode && layoutBitmapAt(app, docX, docY) != nullptr) {
        SetCursor(cursorHand);
    } else if (app.overText) {
        SetCursor(cursorIBeam);
    } else {
        SetCursor(cursorArrow);
    }

    if (wasHovered != app.scrollbarHovered ||
        wasHHovered != app.hScrollbarHovered ||
        prevHoveredLink != app.hoveredLink ||
        prevHoveredCodeBlock != app.hoveredCodeBlock ||
        prevHoveredFold != app.hoveredFold ||
        prevHoveredTable != app.hoveredTable ||
        prevHoveredAnnotation != app.hoveredAnnotation) {
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}


// --- Right-click context menu ---

static void closeSearchIfOpen(App& app) {
    closeSearchInput(app);
}

static void invokeContextMenuAction(App& app, HWND hwnd, int item) {
    if (app.readOnly && !contextMenuItemEnabled(app, item)) return;
    switch (item) {
        case CTX_COPY:
            if (app.hasSelection && app.selAnchor != app.selFocus) {
                bool held = false;
                if (!copySelectionRange(app, hwnd,
                                        std::min(app.selAnchor, app.selFocus),
                                        std::max(app.selAnchor, app.selFocus), &held)) {
                    if (held) signalClipboardBusy(app);
                    break;
                }
                app.hasSelection = false;
                signalPushKey(app, SIG_INFO, SIGI_COPY, "toast.copied");
            }
            break;
        case CTX_SELECT_ALL:
            if (app.root) {
                // docText only exists for laid-out content — finish first
                ensureLayoutComplete(app);
                app.selAnchor = 0;
                app.selFocus = app.docText.size();
                app.hasSelection = true;
            }
            break;
        case CTX_ANNOTATE:
            annotationBeginCreate(app);
            break;
        case CTX_QUICK_NOTE:
            closeSearchIfOpen(app);
            if (startPageActive(app)) startPageInvoke(app, hwnd, 2);
            else tabOpenQuickNote(app, hwnd);
            break;
        case CTX_OPEN:
            openFileDialog(app, hwnd);
            break;
        case CTX_SAVE:
            if (app.editMode) saveEditorFile(app, hwnd);
            break;
        case CTX_SAVE_AS:
            saveFileAs(app, hwnd);
            break;
        case CTX_END_EDIT:
            closeEditCtxMenu(app);
            exitEditMode(app);
            break;
        case CTX_EXIT:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            break;
        case CTX_NEW:
            closeSearchIfOpen(app);
            startNewFileFlow(app, hwnd);
            break;
        case CTX_PRINT:
            closeSearchIfOpen(app);
            if (app.editMode) editorReparse(app, true);
            openPrintPreview(app, hwnd);
            break;
        case CTX_EXPORT:
            closeSearchIfOpen(app);
            if (app.editMode) editorReparse(app, true);
            exportDocumentAs(app, hwnd);
            break;
        case CTX_EDIT:
            closeSearchIfOpen(app);
            enterEditMode(app);
            break;
        case CTX_SEARCH:
            openSearchInput(app);
            break;
        case CTX_FOLD_ALL:
            foldAllSections(app, !anySectionFolded(app));
            break;
        case CTX_TOC:
            closeSearchIfOpen(app);
            ensureLayoutComplete(app);
            app.showToc = true;
            app.tocAnimation = 0;
            app.tocScroll = 0;
            app.tocFilter.clear();
            app.hoveredTocIndex = -1;
            break;
        case CTX_BROWSE:
            closeSearchIfOpen(app);
            app.showFolderBrowser = true;
            closeFolderBrowserInput(app);
            app.folderBrowserAnimation = 0;
            if (!app.currentFile.empty()) {
                app.folderBrowserPath = getDirectoryFromFile(app.currentFile);
            } else {
                app.folderBrowserPath = launchDirectory();
            }
            populateFolderItems(app);
            break;
        case CTX_COPY_PATH:
            copyFilePath(app, hwnd, app.currentFile);
            break;
        case CTX_AS_SHEET:
            if (contextMenuItemEnabled(app, CTX_AS_SHEET)) sheetui::openDocumentAsSheet(app, hwnd, toWide(app.currentFile));
            break;
        case CTX_REVEAL: {
            std::wstring fullPath = absoluteFilePath(app.currentFile);
            if (!fullPath.empty()) {
                std::wstring params = L"/select,\"" + fullPath + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", params.c_str(),
                              nullptr, SW_SHOWNORMAL);
            }
            break;
        }
        case CTX_THEME:
            closeSearchIfOpen(app);
            openThemeChooser(app);
            break;
        case CTX_SETTINGS:
            closeSearchIfOpen(app);
            app.showSettings = true;
            app.settingsAnimation = 0;
            break;
        case CTX_HELP:
            closeSearchIfOpen(app);
            app.showHelp = true;
            app.helpAnimation = 0;
            break;
    }
}

void handleContextMenu(App& app, HWND hwnd, LPARAM lParam) {
    // App panels own both mouse buttons in either reading or editing mode.
    if (app.showSettings || app.showHelp || app.showThemeChooser ||
        app.showThemeEditor || app.showShortcutEditor || app.showPrintPreview ||
        app.confirmExitPending || app.createRefPending || app.showLightbox) return;
    closeContextMenu(app);
    POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
    bool fromKeyboard = pt.x == -1 && pt.y == -1;
    if (fromKeyboard) {
        // Keyboard menu key: open near the viewport center
        pt.x = app.width / 2;
        pt.y = app.height / 2;
    } else {
        ScreenToClient(hwnd, &pt);
    }

    if (!fromKeyboard && verticalTabsVisible(app) && !app.showPrintPreview && !app.confirmExitPending &&
        pt.y >= chromeTopHeight(app) && pt.x < folderBrowserPanelWidth(app)) {
        const int i = verticalTabAt(app, (float)pt.x, (float)pt.y);
        if (i >= 0) openTabMenu(app, i, (float)pt.x, (float)pt.y);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    // A sheet has its own menu for its cards, arrows, groups and ground, and
    // a card being typed in has the text's
    if (sheetActive(app) && (fromKeyboard || (float)pt.y >= chromeTopHeight(app)) &&
        sheetContextMenu(app, hwnd, pt.x, pt.y, fromKeyboard)) return;

    // A right-click on a tab opens the tab menu (works in edit mode and
    // above panels too — the strip stays interactive there)
    if (!fromKeyboard && !app.showPrintPreview && !app.confirmExitPending &&
        (float)pt.y < chromeTopHeight(app)) {
        int index = tabContextMenuIndexAt(app, (float)pt.x, (float)pt.y);
        if (index >= 0) {
            openTabMenu(app, index, (float)pt.x, (float)pt.y);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;  // strip right-clicks never reach the document menu
    }

    // Live has its own menu on the page: the formats, the clipboard, what is
    // under the pointer, Turn into and Insert; the menu key opens it at the caret
    if (editorLiveOn(app) && !app.confirmExitPending && (fromKeyboard || (float)pt.x >= documentViewportX(app))) {
        liveContextMenu(app, hwnd, pt.x, pt.y, fromKeyboard);
        return;
    }
    // Preserve the selection on an inside right-click (#230); otherwise
    // move the caret so INSERT entries drop their Markdown at that point.
    if (app.editMode && !app.confirmExitPending &&
        !fromKeyboard && (float)pt.x >= editRailWidth(app) &&
        (float)pt.x < editorPaneWidth(app)) {
        openEditCtxMenu(app, hwnd, (float)pt.x, (float)pt.y);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // The rendered preview has its own selection/copy menu too. Never
    // route a source-pane or modal press into the document beneath it.
    const bool inPreview = app.editMode && editorPreviewVisible(app) &&
                           pt.x >= documentViewportX(app) && pt.y >= chromeTopHeight(app);
    // Document menu: viewer or preview, and never on top of a modal
    // overlay. The search bar is fine — it shares the viewport rather
    // than covering it.
    if ((app.editMode && !inPreview) || app.showThemeChooser || app.showHelp ||
        app.showPrintPreview || app.showSettings || app.showThemeEditor) {
        return;
    }
    // Side panels are not modal (#185): a right-click over the document
    // beside a PINNED panel opens the menu there, and beside an unpinned
    // one it dismisses the panel like any outside click first. Over the
    // panel itself there is no document to act on.
    if (app.showToc || app.showFolderBrowser) {
        float docLeft = documentViewportX(app);
        bool overDocument = (float)pt.x >= docLeft &&
                            (float)pt.x < docLeft + documentViewportWidth(app);
        if (!overDocument) return;
        if (app.showToc && !app.tocPinned) {
            app.showToc = false;
            app.tocAnimation = 0;
            app.tocFilter.clear();
        }
        if (app.showFolderBrowser && !app.browserPinned) {
            app.showFolderBrowser = false;
            app.folderBrowserAnimation = 0;
            closeFolderBrowserInput(app);
        }
    }
    openContextMenu(app, (float)pt.x, (float)pt.y);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void toggleApplicationMenu(App& app, HWND hwnd, bool keyboard = false) {
    if (!appMenuAvailable(app)) return;
    if (app.showContextMenu && app.applicationMenu) {
        closeContextMenu(app);
    } else {
        closeSearchIfOpen(app);
        closeTabMenu(app);
        app.showTabSwitcher = false;
        app.editCtxOpen = false;
        app.showHelp = false;
        app.showSettings = false;
        closeThemeChooser(app);
        tableEditCommit(app);
        openContextMenu(app, dpi(app, 4.0f), chromeTopHeight(app), true);
        if (keyboard) {
            app.contextMenuKeyboard = true;
            app.hoveredContextMenuItem = nextContextMenuItem(app, -1, 1);
        }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void handleMouseDown(App& app, HWND hwnd, WPARAM, LPARAM lParam, bool touchTap) {
    // A fresh press is a new gesture, even if a cancelled drag released elsewhere.
    app.swallowNextMouseUp = false;
    // Preview controls act on release. No hidden tab may take the press (#355).
    if (app.showPrintPreview) return;
    // A click elsewhere puts the go-to-line prompt away (#276); one on the
    // prompt keeps it open and stays out of the text beneath (#282)
    if (app.gotoLineOpen) {
        if (gotoLinePromptHit(app, (float)GET_X_LPARAM(lParam), (float)GET_Y_LPARAM(lParam))) {
            app.swallowNextMouseUp = true;
            return;
        }
        app.gotoLineOpen = false;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    tabHoverCardDismiss(app, hwnd);
    // The drop-down owns the release, including a second click on its button.
    if (app.showThemeChooser && app.quickThemeMenu) return;
    // An open text menu (Live's, or a sheet card's) takes the press: a row
    // runs, and anywhere else puts the menu away
    if (liveMenuMouseDown(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)) ||
        (sheetActive(app) && sheetTextMenuMouseDown(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)))) {
        return;
    }
    // Settings owns the entire click, including the title strip behind it.
    // Sliders drag from the press; dismissal and other actions use release.
    if (app.showSettings) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        if (frontmatterMouseDown(app, mx, my)) return;
        for (const auto& hit : app.settingsHits) {
            if ((hit.second == SET_SLIDER_READING || hit.second == SET_SLIDER_ZEN) &&
                cursorPointInRect(mx, my, hit.first)) {
                app.settingsDragSlider = hit.second;
                SetCapture(hwnd);
                settingsSliderApply(app, hit.second, mx);
                return;
            }
        }
        return;
    }
    if (appMenuButtonAt(app, (float)GET_X_LPARAM(lParam), (float)GET_Y_LPARAM(lParam))) {
        if (appMenuAvailable(app)) {
            app.appMenuPressed = true;
            app.appMenuPressPoint = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            SetCapture(hwnd);
        } else {
            app.swallowNextMouseUp = true;
        }
        return;
    }
    // Context menu: a click lands on an item or dismisses the menu; either
    // way the click is consumed
    if (app.showContextMenu) {
        int clickX = GET_X_LPARAM(lParam);
        int clickY = GET_Y_LPARAM(lParam);
        int item = app.touch.compactMenu ? touchMenuActionAt(app, float(clickX), float(clickY))
                                         : contextMenuItemAt(app, float(clickX), float(clickY));
        if (item == TOUCH_MORE) {
            app.touch.compactMenu = false;
            app.swallowNextMouseUp = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        closeContextMenu(app);
        app.swallowNextMouseUp = true;
        if (item >= 0 && contextMenuItemEnabled(app, item)) {
            invokeContextMenuAction(app, hwnd, item);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }


    // Title-bar tab strip and its switcher
    {
        int mx = GET_X_LPARAM(lParam);
        int my = GET_Y_LPARAM(lParam);
        // Tab context menu: a click lands on an item or dismisses it
        if (tabMenuMouseDown(app, hwnd, mx, my)) return;
        if (app.showTabSwitcher) {
            tabSwitcherMouseDown(app, hwnd, mx, my);
            app.swallowNextMouseUp = true;
            return;
        }
        if ((float)my < chromeTopHeight(app) && !app.confirmExitPending) {
            tabStripMouseDown(app, hwnd, mx, my, false);
            app.swallowNextMouseUp = true;
            return;
        }
        // The CSS inspector's card takes a press while it is open, and
        // Ctrl+Alt+click opens it on what is under the pointer
        if (inspectorMouseDown(app, hwnd, (float)mx, (float)my)) {
            app.swallowNextMouseUp = true;
            return;
        }
        if ((GetKeyState(VK_CONTROL) & 0x8000) && (GetKeyState(VK_MENU) & 0x8000) && !app.showLightbox &&
            (!app.editMode || app.editorShowPreview) && inspectorOpen(app, (float)mx, (float)my)) {
            app.swallowNextMouseUp = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
    }
    // Signal chips ride above everything: presses on a chip, the bell,
    // or the open tray act; any other press parks the draining chips
    {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        if (signalMouseDown(app, hwnd, mx, my)) {
            app.swallowNextMouseUp = true;
            return;
        }
        signalTuckPassive(app);
    }

    // Lightbox: HUD buttons zoom/reset/close; press on the image arms a pan, elsewhere closes
    if (app.showLightbox) {
        int mx = GET_X_LPARAM(lParam);
        int my = GET_Y_LPARAM(lParam);
        int hudHit = lightboxHudHitTest(app, (float)mx, (float)my);
        if (hudHit != 0) {
            if (hudHit == 1) {
                app.lightboxZoom = std::max(0.2f, app.lightboxZoom / 1.25f);
            } else if (hudHit == 2) {
                app.lightboxZoom = 1.0f;
                app.lightboxPanX = 0.0f;
                app.lightboxPanY = 0.0f;
            } else if (hudHit == 3) {
                app.lightboxZoom = std::min(10.0f, app.lightboxZoom * 1.25f);
            } else if (hudHit == 4) {
                closeLightbox(app);
            }
            app.swallowNextMouseUp = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        D2D1_RECT_F img = lightboxImageRect(app);
        if ((float)mx >= img.left && (float)mx <= img.right &&
            (float)my >= img.top && (float)my <= img.bottom) {
            app.lightboxDragging = true;
            app.lightboxDragMoved = false;
            app.lightboxDragStartX = mx;
            app.lightboxDragStartY = my;
            app.lightboxDragPanX = app.lightboxPanX;
            app.lightboxDragPanY = app.lightboxPanY;
            SetCapture(hwnd);
        } else {
            closeLightbox(app);
            // The release belongs to this dismissal: it used to reach the
            // page underneath and re-open the inline image there (#249)
            app.swallowNextMouseUp = true;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Theme and shortcut editors: everything acts on the release
    if (app.showThemeEditor || app.showShortcutEditor) return;
    // Unsaved-changes dialog is modal: buttons act on the release
    if (app.editMode && app.confirmExitPending) return;
    // Create-missing-reference dialog: buttons act on the release; the
    // press must not start a document selection underneath it
    if (app.createRefPending) return;

    // Annotation editor is modal: buttons act, outside dismisses (#126)
    if (app.annotEditorOpen && !app.editMode) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        app.swallowNextMouseUp = true;
        int btn = annotationEditorButtonAt(app, mx, my);
        if (btn == 1) {
            annotationEditorConfirm(app, hwnd);
        } else if (btn == 2) {
            annotationEditorCancel(app);
        } else if (btn == 3) {
            annotationEditorDelete(app, hwnd);
        } else if (!annotationEditorContains(app, mx, my)) {
            annotationEditorCancel(app);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Help overlay: check scrollbar click
    if (app.showHelp) {
        const auto panel = helpPanelRect(app);
        const float x = (float)GET_X_LPARAM(lParam), y = (float)GET_Y_LPARAM(lParam);
        if (!cursorPointInRect(x, y, panel)) {
            app.showHelp = false;
            app.helpAnimation = 0;
            app.swallowNextMouseUp = true;
            touchStopFling(app, hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        float maxScroll = std::max(0.0f, app.helpContentHeight - app.helpVisibleHeight);
        if (maxScroll > 0) {
            int clickX = GET_X_LPARAM(lParam);
            int clickY = GET_Y_LPARAM(lParam);
            // Scrollbar hit area: right edge of panel
            float panelWidth = std::min(dpi(app, 520.0f), app.width - dpi(app, 40.0f));
            float panelRight = (app.width + panelWidth) / 2;
            float sbHitWidth = dpi(app, 16.0f);
            if (clickX >= panelRight - sbHitWidth && clickX <= panelRight &&
                clickY >= app.helpScrollbarTop && clickY <= app.helpScrollbarTop + app.helpVisibleHeight) {
                app.helpScrollbarDragging = true;
                app.helpScrollbarDragStartY = (float)clickY;
                app.helpScrollbarDragStartScroll = app.helpScroll;
                SetCapture(hwnd);

                // Jump if clicked outside thumb
                float sbHeight = app.helpVisibleHeight / app.helpContentHeight * app.helpVisibleHeight;
                sbHeight = std::max(sbHeight, dpi(app, 20.0f));
                float sbY = app.helpScrollbarTop + (app.helpScroll / maxScroll * (app.helpVisibleHeight - sbHeight));
                if (clickY < sbY || clickY > sbY + sbHeight) {
                    float trackHeight = app.helpVisibleHeight - sbHeight;
                    float clickPos = (float)clickY - app.helpScrollbarTop - sbHeight / 2;
                    clickPos = std::max(0.0f, std::min(clickPos, trackHeight));
                    app.helpScroll = (trackHeight > 0) ? (clickPos / trackHeight) * maxScroll : 0;
                    app.helpScrollbarDragStartScroll = app.helpScroll;
                    app.helpScrollbarDragStartY = (float)clickY;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return;
    }

    // The chooser acts on release; do not place an editor caret under it.
    if (app.showThemeChooser) return;

    // Higher overlays have had their press. The preview covers the page
    // even in full screen, where the title-bar menu is unavailable.
    if (app.folderPreview.row >= 0) {
        const float x = (float)GET_X_LPARAM(lParam), y = (float)GET_Y_LPARAM(lParam);
        if (folderItemIndexAt(app, x, y) != app.folderPreview.row) {
            const auto rect = folderPreviewRect(app);
            app.folderPreview = {};
            InvalidateRect(hwnd, nullptr, FALSE);
            if (rect.right > rect.left && cursorPointInRect(x, y, rect)) {
                app.swallowNextMouseUp = true;
                return;
            }
        }
    }

    // The editor menu can cross the pane boundary. Its action or dismissal
    // consumes both halves of the click, including over preview content.
    if (app.editMode && editCtxMouseDown(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) {
        app.swallowNextMouseUp = true;
        return;
    }
    // So can the source's citation list: a row puts its key in, a press
    // elsewhere puts the list away and goes on
    if (app.editMode && editorCompletionMouseDown(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) {
        app.swallowNextMouseUp = true;
        return;
    }

    // A side panel list's scrollbar drags like the document's (#287)
    if (panelScrollbarBegin(app, hwnd, static_cast<float>(GET_X_LPARAM(lParam)),
                            static_cast<float>(GET_Y_LPARAM(lParam)))) return;

    // The search bar's results button and the results panel (#246)
    if (searchPanelMouseDown(app, hwnd, static_cast<float>(GET_X_LPARAM(lParam)),
                             static_cast<float>(GET_Y_LPARAM(lParam)))) return;
    // Search fields retain Windows' mouse promotion. Read its device source
    // before focus/capture changes; mouse, pen and unknown input stay unchanged.
    INPUT_MESSAGE_SOURCE source{};
    const bool fromTouch = GetCurrentInputMessageSource(&source) && source.deviceType == IMDT_TOUCH;
    if (searchInputMouseDown(app, hwnd, static_cast<float>(GET_X_LPARAM(lParam)),
                             static_cast<float>(GET_Y_LPARAM(lParam)), fromTouch)) return;

    if (sidePanelResizeBegin(app, hwnd, static_cast<float>(GET_X_LPARAM(lParam)),
                            static_cast<float>(GET_Y_LPARAM(lParam)))) return;

    if (verticalTabPress(app, hwnd, (float)GET_X_LPARAM(lParam), (float)GET_Y_LPARAM(lParam))) return;

    // A sheet takes presses on its canvas
    if (sheetActive(app) && sheetMouseDown(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) return;

    // Edit mode: route to editor or preview
    if (app.editMode) {
        int x = GET_X_LPARAM(lParam);
        int y = GET_Y_LPARAM(lParam);
        // The Read button only takes clicks while it shows (#245)
        auto readButton=editorReadingButtonRect(app);
        if (editorReadingButtonShown(app) && x>=readButton.left && x<=readButton.right && y>=readButton.top && y<=readButton.bottom) {
            setEditorReadingPreview(app,!app.editorReadingPreview);
            app.swallowNextMouseUp=true;
            return;
        }
        // The word count beside it is a label: a press there must not
        // drop a caret into the text hidden under it (#240)
        const D2D1_RECT_F& count = app.editorWordCountRect;
        if (count.right > count.left && x >= count.left && x <= count.right &&
            y >= count.top && y <= count.bottom) {
            app.swallowNextMouseUp = true;
            return;
        }
        // Everything left of the preview edge — pane and seam — belongs
        // to the editor handler (the seam is the split handle)
        if ((float)x < documentViewportX(app)) {
            app.hasSelection = false;  // leave the preview selection behind
            handleEditorMouseDown(app, hwnd, x, y, touchTap);
            return;
        }
        // The rail's export flyout hangs over the page: its rows come first
        if (app.editCtxOpen && editorLiveOn(app) && editCtxMouseDown(app, hwnd, x, y)) return;
        // Live: a press on the page puts the caret there
        if (liveMouseDown(app, hwnd, x, y, touchTap)) return;
        // Quick-note empty state: the Open button in the preview pane
        if (quickNoteEmptyStateActive(app) && app.editorShowPreview &&
            (float)x >= app.quickNoteButtonRect.left &&
            (float)x <= app.quickNoteButtonRect.right &&
            (float)y >= app.quickNoteButtonRect.top &&
            (float)y <= app.quickNoteButtonRect.bottom) {
            app.swallowNextMouseUp = true;
            openFileDialog(app, hwnd);
            return;
        }
        // and New sheet beside it: a Save dialog names the sheet, which
        // takes this empty tab's place
        if (quickNoteEmptyStateActive(app) && app.editorShowPreview &&
            (float)x >= app.quickNoteSheetRect.left &&
            (float)x <= app.quickNoteSheetRect.right &&
            (float)y >= app.quickNoteSheetRect.top &&
            (float)y <= app.quickNoteSheetRect.bottom) {
            app.swallowNextMouseUp = true;
            sheetCreateInteractive(app, hwnd);
            return;
        }
        // In-place table editing (#148): cells and the + affordances
        // catch preview presses before selection handling
        if (app.editorShowPreview && !app.editorReadingPreview) {
            float docX = (float)x - documentViewportX(app) + app.scrollX;
            float docY = (float)y + app.scrollY;
            // The scrollbars lie over the page: a press on one scrolls, and
            // reaches no cell or table action under it (#372)
            const bool onScrollbar = documentScrollbarHover(app, hwnd, x, y);
            // Table actions sit above cells. Resolve the press itself rather
            // than relying on a hover frame, including a finger's first tap.
            const int oldHover = app.hoveredTable;
            bool tableAction = false;
            for (int i = 0; i < (int)app.tableRects.size() && !onScrollbar; ++i) {
                app.hoveredTable = i;
                if (tableCopyButtonAt(app, x, y) || tableFitButtonAt(app, x, y)) {
                    tableAction = true;
                    break;
                }
            }
            if (tableAction) {
                tableEditCommit(app);
                app.mouseX = x;
                app.mouseY = y;
                return; // the existing release handler invokes Fit / Copy
            }
            app.hoveredTable = oldHover;
            if (!onScrollbar && tableEditMouseDown(app, hwnd, docX, docY)) {
                app.swallowNextMouseUp = true;
                if (touchTap && app.tableEditActive) {
                    editorPositionImeWindow(app, hwnd);
                    requestTouchKeyboard(hwnd);
                }
                return;
            }
            if (app.tableEditActive) {
                // A press anywhere else in the preview commits the cell
                tableEditCommit(app);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        // Fall through for preview pane clicks
    }

    // Annotation rail: squares open the note editor, the pinned button
    // copies every annotation for an agent (#126)
    if (!app.editMode && !app.showThemeChooser && !app.showHelp &&
        !app.confirmExitPending && !app.annotations.empty()) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        bool underSearchBar =
            app.showSearch && my < chromeTopHeight(app) + dpi(app, 70.0f);
        if (!underSearchBar) {
            if (annotationCopyButtonHit(app, mx, my)) {
                app.swallowNextMouseUp = true;
                annotationsCopyForAgent(app, hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
            int railIdx = annotationRailHit(app, mx, my);
            if (railIdx >= 0) {
                app.swallowNextMouseUp = true;
                // A parked square (annotation off-screen) scrolls to its
                // text; a square level with its text opens the editor
                bool onText = false;
                for (const auto& mark : app.annotationMarks) {
                    if (mark.index == railIdx) {
                        onText = mark.onText;
                        break;
                    }
                }
                if (onText) {
                    annotationOpenEditor(app, railIdx);
                } else {
                    annotationScrollTo(app, railIdx);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
        }
    }

    // Pinned side panels only claim presses inside their own envelope.
    {
        bool browserClaims = false;
        if (app.showFolderBrowser) {
            FolderBrowserMetrics fbm = folderBrowserMetrics(app);
            browserClaims = !app.browserPinned ||
                            ((float)app.mouseX >= fbm.panelX &&
                             (float)app.mouseX <= fbm.panelX + fbm.panelWidth);
        }
        bool tocClaims = false;
        if (app.showToc) {
            float tocW = tocPanelWidth(app);
            float tocX = tocPanelX(app, tocW);
            tocClaims = !app.tocPinned ||
                        ((float)app.mouseX >= tocX &&
                         (float)app.mouseX <= tocX + tocW);
        }
        if (app.showThemeChooser || browserClaims || tocClaims) {
            // The content scrollbar stays usable beside a side panel: a
            // click on it dismisses an unpinned folder browser ("back to
            // the document") and simply works alongside the TOC.
            // Recompute the band at the click: scrollbarHovered freezes
            // stale while the mouse is over a panel (its mousemove returns
            // before the hover update), and a stale true here turned panel
            // clicks into scrollbar drags bound to the mouse.
            bool vClick = false, hClick = false;
            documentScrollbarsAt(app, (float)app.mouseX, (float)app.mouseY, vClick, hClick);
            hClick = hClick && !vClick;
            if (!app.showThemeChooser && (vClick || hClick)) {
                if (app.showFolderBrowser && !app.browserPinned) {
                    app.showFolderBrowser = false;
                    closeFolderBrowserInput(app);
                }
                // The drag start below keys off the hover flags, which
                // freeze while the mouse crosses a panel - refresh them
                // from this click's own geometry
                app.scrollbarHovered = vClick;
                app.hScrollbarHovered = hClick;
                // fall through to the scrollbar handling below
            } else {
                return;
            }
        }
    }

    app.mouseDown = true;
    app.mouseX = GET_X_LPARAM(lParam);
    app.mouseY = GET_Y_LPARAM(lParam);
    SetCapture(hwnd);
    float previewOffsetX = documentViewportX(app);
    float docX = (app.mouseX - previewOffsetX) + app.scrollX;
    float docY = app.mouseY + app.scrollY;

    // Check if clicking vertical scrollbar
    if (app.scrollbarHovered && app.verticalScrollbarVisible) {
        beginDocumentScrollbarDrag(app, hwnd, true);
    }
    // Check if clicking horizontal scrollbar
    else if (app.hScrollbarHovered &&
             app.contentWidth > documentViewportWidth(app)) {
        beginDocumentScrollbarDrag(app, hwnd, false);
    } else {
        // Start page: clicks act on its controls, there is nothing to
        // select underneath. The capture from this press is let go up
        // front: the Open action runs a modal picker whose release never
        // reaches this window.
        if (startPageActive(app)) {
            if (GetCapture() == hwnd) ReleaseCapture();
            int hit = startPageHitAt(app, (float)GET_X_LPARAM(lParam),
                                     (float)GET_Y_LPARAM(lParam));
            app.swallowNextMouseUp = true;
            if (hit) startPageInvoke(app, hwnd, hit);
            return;
        }
        releaseSearchInput(app);
        // Capture the mouse for the duration of a selection drag: without
        // it, mouse events stop at the window edge and the drag can neither
        // auto-scroll past the viewport nor finalize outside the window
        SetCapture(hwnd);
        // Detect double/triple clicks
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - app.lastClickTime).count();

        // Check if this is a repeated click (within 500ms and 5px of last click)
        bool isRepeatedClick = (elapsed < 500 &&
            std::abs(app.mouseX - app.lastClickX) < 5 &&
            std::abs(app.mouseY - app.lastClickY) < 5);

        if (isRepeatedClick && foldArrowAt(app, docX, docY) < 0) {
            app.clickCount = std::min(app.clickCount + 1, 3);
        } else {
            app.clickCount = 1;
        }

        app.lastClickTime = now;
        app.lastClickX = app.mouseX;
        app.lastClickY = app.mouseY;

        // Handle based on click count
        if (app.clickCount == 2) {
            // Double-click: select the word at the caret offset
            size_t off = selectionOffsetAtPoint(app, docX, docY);
            size_t ws, we;
            selectionWordRange(app, off, ws, we);
            if (we > ws) {
                app.selectionMode = App::SelectionMode::Word;
                app.selAnchorRangeStart = ws;
                app.selAnchorRangeEnd = we;
                app.selAnchor = ws;
                app.selFocus = we;
                app.selecting = true;
                app.hasSelection = true;
            }
        } else if (app.clickCount == 3) {
            // Triple-click: select the visual line
            size_t off = selectionOffsetAtPoint(app, docX, docY);
            size_t ls, le;
            if (selectionLineRange(app, off, ls, le) && le > ls) {
                app.selectionMode = App::SelectionMode::Line;
                app.selAnchorRangeStart = ls;
                app.selAnchorRangeEnd = le;
                app.selAnchor = ls;
                app.selFocus = le;
                app.selecting = true;
                app.hasSelection = true;
            }
        } else if ((GetKeyState(VK_SHIFT) & 0x8000) && app.hasSelection) {
            // Shift+click: keep the anchor, move the focus (Typora-style
            // extension; the drag can keep adjusting it)
            app.selectionMode = App::SelectionMode::Normal;
            app.selecting = true;
            app.selShiftExtend = true;
            app.selFocus = selectionOffsetAtPoint(app, docX, docY);
        } else {
            // Single click: anchor a fresh selection at the caret offset
            app.selectionMode = App::SelectionMode::Normal;
            app.selecting = true;
            app.selAnchor = app.selFocus = selectionOffsetAtPoint(app, docX, docY);
            app.hasSelection = false;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

// Resolves an Obsidian [[wiki link]] target against the current file's
// folder and opens it: the name as written, then with .md / .markdown
// appended, then a case-insensitive scan of the directory listing.
static std::wstring wikiLinkPath(const App& app, const std::string& target);
static void markVisited(App& app, const std::wstring& target);

static bool openWikiLink(App& app, const std::string& target) {
    if (app.editMode || app.currentFile.empty()) return false;
    std::wstring path = wikiLinkPath(app, target);
    const std::string fromPath = app.currentFile;
    if (path.empty() || !openDocumentInViewer(app, path)) return false;
    // A note's link to itself goes nowhere new
    if (_stricmp(fromPath.c_str(), app.currentFile.c_str()) != 0) markVisited(app, path);
    applyOpenMode(app);  // the note opens as files do (#322)
    return true;
}

// The note a wiki link names, beside the current file
static std::wstring wikiLinkPath(const App& app, const std::string& target) {
    if (app.currentFile.empty()) return {};
    namespace fs = std::filesystem;
    std::error_code ec;
    std::wstring wideTarget = toWide(target);
    fs::path dir = fs::path(toWide(app.currentFile)).parent_path();

    // A wiki link names a note; one that reaches another computer's share
    // is not looked up (network_path.h)
    auto found = [&](const fs::path& p) {
        return qmd::mayOpenFromDocument(p.wstring(), dir.wstring()) &&
               fs::exists(p, ec) && !fs::is_directory(p, ec);
    };
    if (found(dir / wideTarget)) return (dir / wideTarget).wstring();
    if (found(dir / (wideTarget + L".md"))) return (dir / (wideTarget + L".md")).wstring();
    if (found(dir / (wideTarget + L".markdown"))) return (dir / (wideTarget + L".markdown")).wstring();

    std::wstring want = toLower(wideTarget);
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::wstring stem = toLower(entry.path().stem().wstring());
        std::wstring name = toLower(entry.path().filename().wstring());
        if (stem == want || name == want) return entry.path().wstring();
    }
    // Target doesn't exist: leave the document as-is (a viewer doesn't
    // create notes the way Obsidian would)
    return {};
}

// Link jumps remember where they came from so mouse-back (XBUTTON1) can
// return to the same document and position
void navRecordJump(App& app, const std::string& fromPath, float fromScroll) {
    if (fromPath.empty()) return;
    // A link to the current position must not discard Forward (#338).
    if (fromScroll == app.scrollY && _stricmp(fromPath.c_str(), app.currentFile.c_str()) == 0) return;
    app.navBack.push_back({fromPath, fromScroll});
    if (app.navBack.size() > 64) app.navBack.erase(app.navBack.begin());
    app.navForward.clear();
}

// --- What a document may have the shell open --------------------------------

std::function<void(const std::wstring&)>& shellOpenHook() {
    static std::function<void(const std::wstring&)> hook;
    return hook;
}

LinkOpening pathOpening(const std::wstring& fullPath, const std::wstring& documentFolder) {
    LinkOpening opening;
    opening.kind = LinkKind::Path;
    opening.target = fullPath;
    opening.remote = !qmd::mayOpenFromDocument(fullPath, documentFolder);
    // A program, a script, a shortcut: what Windows itself warns about
    const std::wstring extension = std::filesystem::path(fullPath).extension().wstring();
    opening.ask = opening.remote || (!extension.empty() && AssocIsDangerous(extension.c_str()));
    return opening;
}

LinkOpening linkOpening(const std::string& written, const std::wstring& documentFolder) {
    size_t from = 0, to = written.size();
    while (from < to && (unsigned char)written[from] <= ' ') ++from;
    while (to > from && (unsigned char)written[to - 1] <= ' ') --to;
    const std::string address = written.substr(from, to - from);
    LinkOpening opening;
    if (address.empty()) return opening;
    // A scheme is two letters or more before a colon; one letter is a drive
    size_t colon = 0;
    while (colon < address.size() && (isalnum((unsigned char)address[colon]) || address[colon] == '+' ||
                                      address[colon] == '.' || address[colon] == '-')) {
        ++colon;
    }
    const char back = (char)92;
    std::string path;
    if (colon >= 2 && colon < address.size() && address[colon] == ':' && isalpha((unsigned char)address[0])) {
        std::string scheme = address.substr(0, colon);
        for (char& c : scheme) c = (char)tolower((unsigned char)c);
        if (scheme == "http" || scheme == "https" || scheme == "mailto") {
            opening.kind = LinkKind::Web;
            opening.target = toWide(address);
            return opening;
        }
        if (scheme != "file") {
            // Some program's own address: ms-settings:, vscode://, zotero://
            // and whatever else is registered. The document picks the
            // program and what it is told, so the user is shown it first
            opening.kind = LinkKind::Address;
            opening.target = toWide(address);
            opening.ask = true;
            return opening;
        }
        // file:///C:/a%20b is a path here, file://server/share one on a server
        const std::string rest = address.substr(colon + 1, address.find('#', colon) == std::string::npos
                                                                 ? std::string::npos
                                                                 : address.find('#', colon) - colon - 1);
        size_t slashes = 0;
        while (slashes < rest.size() && (rest[slashes] == '/' || rest[slashes] == back)) ++slashes;
        const std::string tail = qmd::decodeLinkComponent(rest.substr(slashes));
        const bool drive = tail.size() >= 2 && isalpha((unsigned char)tail[0]) && tail[1] == ':';
        if (drive) path = tail;
        else if (slashes == 2 || slashes >= 4) path = std::string(2, back) + tail;
        else path = std::string(1, back) + tail;
    } else {
        path = qmd::splitLinkTarget(address).path;
    }
    if (path.empty()) return opening;
    std::filesystem::path target(toWide(path));
    if (!target.is_absolute()) {
        // A name alone is a file beside the document. The shell would look
        // for it in its own folder and along PATH, and find notepad.exe
        if (documentFolder.empty()) return opening;
        target = std::filesystem::path(documentFolder) / target;
    }
    return pathOpening(target.lexically_normal().wstring(), documentFolder);
}

// What was opened, as App::visitedLinks keeps it: a file by its full path in
// any case, an address as written
static std::string visitedKey(const std::wstring& target) {
    std::filesystem::path path(target);
    if (!path.is_absolute()) return toUtf8(target);
    path = path.lexically_normal();
    // A folder is the same with a separator after it and without
    if (!path.has_filename() && path.has_relative_path()) path = path.parent_path();
    return toUtf8(toLower(path.wstring()));
}

// Something a link led to has opened: every link to it is visited from now on
static void markVisited(App& app, const std::wstring& target) {
    if (!app.visitedLinks.insert(visitedKey(target)).second) return;
    // Only the colour changes: the text keeps its place
    app.layoutDirty = true;
    if (app.hwnd) InvalidateRect(app.hwnd, nullptr, FALSE);
}

bool linkVisited(const App& app, const std::string& url) {
    if (app.visitedLinks.empty() || url.empty() || url[0] == '#' || url.rfind("tinta:", 0) == 0 ||
        url.rfind("fileref-missing:", 0) == 0) {
        return false;
    }
    if (url.rfind("fileref-ok:", 0) == 0) {
        return app.visitedLinks.count(visitedKey(toWide(qmd::splitLinkTarget(url.substr(11)).path))) != 0;
    }
    const std::wstring folder = std::filesystem::path(toWide(app.currentFile)).parent_path().wstring();
    if (url.rfind("wiki:", 0) == 0) {
        // Finding a note can read its whole folder, and this runs for every
        // link laid out: only when a file of that name was opened there
        const std::string target = url.substr(5);
        const std::string name = visitedKey((std::filesystem::path(folder) / toWide(target)).wstring());
        const char separators[] = {'.', '/', (char)92, 0};
        for (const std::string& opened : app.visitedLinks) {
            if (opened.compare(0, name.size(), name) != 0) continue;
            if (opened.size() > name.size() &&
                (opened[name.size()] != '.' || opened.find_first_of(separators, name.size() + 1) != std::string::npos)) {
                continue;
            }
            const std::wstring path = wikiLinkPath(app, target);
            return !path.empty() && app.visitedLinks.count(visitedKey(path)) != 0;
        }
        return false;
    }
    const LinkOpening opening = linkOpening(url, folder);
    return opening.kind != LinkKind::None && app.visitedLinks.count(visitedKey(opening.target)) != 0;
}

static void shellOpen(App& app, HWND hwnd, const std::wstring& what) {
    if (shellOpenHook()) {
        shellOpenHook()(what);
        markVisited(app, what);
        return;
    }
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    info.hwnd = hwnd;
    info.lpVerb = L"open";
    info.lpFile = what.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info)) {
        DWORD error = GetLastError();
        const char* message = (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            ? "toast.file_missing" : error == ERROR_NO_ASSOCIATION
            ? "toast.file_no_app" : "toast.file_open_failed";
        signalPushKey(app, SIG_ERROR, SIGI_FILE, message, std::filesystem::path(what).filename().wstring(), what);
        return;
    }
    markVisited(app, what);
}

// Opens it, or asks first with the target in full
static void openOrAsk(App& app, HWND hwnd, LinkOpening opening) {
    if (opening.kind == LinkKind::None) return;
    if (opening.kind == LinkKind::Path && !opening.remote) {
        // A file on another server is not looked for before the user agrees:
        // looking signs in to the server
        const DWORD attributes = GetFileAttributesW(opening.target.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            signalPushKey(app, SIG_ERROR, SIGI_FILE, "toast.file_missing",
                          std::filesystem::path(opening.target).filename().wstring(), opening.target);
            return;
        }
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) opening.ask = false;  // a folder opens in Explorer
    }
    if (opening.ask) {
        app.createRefPath = toUtf8(opening.target);
        app.createRefOpens = true;
        app.createRefPending = true;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    shellOpen(app, hwnd, opening.target);
}

static bool openFileRefTarget(App& app, HWND hwnd, const std::string& url);

void openFileFromDocument(App& app, HWND hwnd, const std::wstring& fullPath, const std::wstring& documentFolder) {
    openOrAsk(app, hwnd, pathOpening(fullPath, documentFolder));
}

void openFromDocument(App& app, HWND hwnd, const std::string& address, const std::wstring& documentFolder) {
    const LinkOpening opening = linkOpening(address, documentFolder);
    std::error_code ignored;
    // Markdown on this computer joins the window as a tab, as its links do
    if (opening.kind == LinkKind::Path && !opening.remote && !sheetActive(app) &&
        qmd::fileRefIsMarkdown(toUtf8(opening.target)) && std::filesystem::is_regular_file(opening.target, ignored)) {
        const qmd::LinkTarget written = qmd::splitLinkTarget(address);
        openFileRefTarget(app, hwnd, qmd::encodeLinkTarget({toUtf8(opening.target), written.fragment, written.hasFragment}));
        return;
    }
    openOrAsk(app, hwnd, opening);
}

// A ghost reference: text files can be created on the spot; binary
// documents need an existing file from their own application.
static void offerCreateFileRef(App& app, const std::string& url) {
    if (app.readOnly) return;
    std::string path = qmd::splitLinkTarget(url).path;
    if (qmd::fileRefIsExternal(path)) {
        auto wide = toWide(path);
        signalPushKey(app, SIG_WARN, SIGI_FILE, "toast.file_missing",
                      std::filesystem::path(wide).filename().wstring(), wide);
        return;
    }
    app.createRefPath = std::move(path);
    app.createRefOpens = false;
    app.createRefPending = true;
}

// A live reference: markdown joins the window as a tab (#127), other
// files open with their registered application (#162, #237). Returns
// true when the target opened inside Tinta.
static bool openFileRefTarget(App& app, HWND hwnd, const std::string& url) {
    const auto target = qmd::splitLinkTarget(url);
    const auto& path = target.path;
    if (!qmd::fileRefIsMarkdown(path)) {
        // Its own application opens it; a program or a script asks first
        openFileFromDocument(app, hwnd, toWide(path), std::filesystem::path(toWide(app.currentFile)).parent_path().wstring());
        return false;
    }
    const auto fromPath = app.currentFile;
    const float fromScroll = app.scrollY;
    if (!tabOpenPath(app, hwnd, path, true)) return false;
    const bool changedFile = _stricmp(fromPath.c_str(), path.c_str()) != 0;
    if (changedFile) markVisited(app, toWide(path));
    bool jumped = false;
    if (target.hasFragment) {
        // An existing editor tab can contain headings that are not saved yet.
        if (app.editMode) editorReparse(app, true);
        jumped = scrollToHeadingId(app, target.fragment);
        if (jumped && app.editMode) {
            size_t offset = 0;
            float headingY = 0;
            documentTargetY(app, target.fragment, headingY);
            for (const auto& anchor : app.scrollAnchors) {
                if (anchor.renderedY > headingY) break;
                offset = anchor.sourceOffset;
            }
            editorScrollToSourceOffset(app, offset);
        }
    }
    // "this-file.md#heading" is the same jump as "#heading". A different
    // file still counts once even if its fragment could not be found.
    if (changedFile || (jumped && !app.editMode)) navRecordJump(app, fromPath, fromScroll);
    return true;
}

// Start page actions (design t7). Ids match startPageHitAt: 1 open,
// 2 new document, 3 browse, 4 clear, 5 shortcuts, 10+i recent, 20+i learn.
static void startPageInvoke(App& app, HWND hwnd, int id) {
    if (app.readOnly && (id == 2 || id == 6 || id == 23)) return;
    if (id == 1) {
        openFileDialog(app, hwnd);
    } else if (id == 2) {
        // New document: the note takes over this window (#121 semantics);
        // the keystroke's WM_CHAR must not type into the fresh editor
        app.swallowCharsUntil = std::chrono::steady_clock::now() +
                                std::chrono::milliseconds(150);
        tabsInit(app);
        enterQuickNoteMode(app);
        app.tabs[app.activeTab].title = tr(app, "title.untitled");
        updateWindowTitle(app);
    } else if (id == 3) {
        if (!app.showFolderBrowser) {
            closeSearchIfOpen(app);
            app.showFolderBrowser = true;
            app.folderBrowserAnimation = 0;
            app.folderBrowserPath = launchDirectory();
            populateFolderItems(app);
        }
    } else if (id == 4) {
        clearRecentFiles();
        app.startPageRecents.clear();
        app.startPageHover = 0;
    } else if (id == 5) {
        app.showHelp = true;
    } else if (id == 6) {
        // New sheet: a Save dialog names it; it opens in this tab
        sheetCreateInteractive(app, hwnd);
    } else if (id >= 10 && id < 20) {
        int index = id - 10;
        if (index < (int)app.startPageRecents.size()) {
            std::string path = app.startPageRecents[index].path;
            if (GetFileAttributesW(toWide(path).c_str()) ==
                INVALID_FILE_ATTRIBUTES) {
                // Vanished since it was recorded: drop the stale entry
                Settings stored = loadSettings();
                for (size_t i = 0; i < stored.recentFiles.size(); i++) {
                    if (_stricmp(stored.recentFiles[i].path.c_str(),
                                 path.c_str()) == 0) {
                        stored.recentFiles.erase(
                            stored.recentFiles.begin() + i);
                        break;
                    }
                }
                saveSettings(stored);
                app.startPageRecents.erase(
                    app.startPageRecents.begin() + index);
                app.startPageHover = 0;
            } else {
                tabsInit(app);
                int shellId = app.tabs[app.activeTab].id;
                tabOpenPath(app, hwnd, path);
                for (int i = 0; i < (int)app.tabs.size(); i++) {
                    if (app.tabs[i].id == shellId) {
                        tabCloseIndex(app, hwnd, i, TabClose::Internal);
                        break;
                    }
                }
            }
        }
    } else if (id >= 20 && id < 23) {
        startPageOpenEmbedded(app, hwnd, id - 20);
    } else if (id == 23) {
        sheetOpenTour(app, hwnd);
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Create-missing-reference dialog outcome: 1 = create the file and start
// typing in a fresh tab, 2 = cancel
static void createRefAction(App& app, HWND hwnd, int action) {
    app.createRefPending = false;
    if (app.createRefOpens) {
        // The same dialog asked whether to open a link's target
        const std::wstring target = toWide(app.createRefPath);
        app.createRefOpens = false;
        app.createRefPath.clear();
        if (action == 1 && !target.empty()) shellOpen(app, hwnd, target);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (!app.readOnly && action == 1 && !app.createRefPath.empty()) {
        std::filesystem::path target(toWide(app.createRefPath));
        std::error_code ec;
        if (target.has_parent_path()) {
            std::filesystem::create_directories(target.parent_path(), ec);
        }
        // The link read as missing when its page was laid out, and a path on
        // another server is never looked for and always reads so. A file
        // that is there by now is opened as it is: only CREATE_NEW makes a
        // file without emptying one
        HANDLE made = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        const bool created = made != INVALID_HANDLE_VALUE;
        const bool there = created || GetLastError() == ERROR_FILE_EXISTS;
        if (created) CloseHandle(made);
        if (there) {
            // The layout cached this path as missing; the ghost turns live
            app.fileRefCache.erase(app.createRefPath);
            // A markdown target opens in a tab, a new one ready to type;
            // other text files hand off to their registered application (#162)
            // (the opening may ask in this dialog: its path is no longer this one's)
            const std::string file = app.createRefPath;
            app.createRefPath.clear();
            if (openFileRefTarget(app, hwnd, qmd::encodeLinkTarget({file, {}, false})) && created) {
                enterEditMode(app);
            }
        }
    }
    if (!app.createRefPending) app.createRefPath.clear();
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Lands on entry.path with the least motion: the same document is scroll
// only, an open tab is activated, anything else replaces the current
// document; the scroll position rides the #77 deferred restore
static bool navOpenEntry(App& app, HWND hwnd, const App::NavEntry& entry) {
    if (_stricmp(app.currentFile.c_str(), entry.path.c_str()) != 0) {
        bool found = false;
        for (size_t i = 0; i < app.tabs.size(); i++) {
            const std::string& existing =
                (int)i == app.activeTab ? app.currentFile : app.tabs[i].path;
            if (_stricmp(existing.c_str(), entry.path.c_str()) == 0) {
                tabActivate(app, hwnd, (int)i);
                if (app.activeTab != (int)i) return false;
                found = true;
                break;
            }
        }
        if (!found && !openDocumentInViewer(app, toWide(entry.path))) {
            return false;  // deleted since the jump: caller tries older entries
        }
    }
    app.pendingScrollRestore = entry.scrollY;
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

void navigateBack(App& app, HWND hwnd) {
    if (app.editMode) return;
    while (!app.navBack.empty()) {
        App::NavEntry entry = app.navBack.back();
        app.navBack.pop_back();
        App::NavEntry here{app.currentFile, readingPlace(app)};
        if (navOpenEntry(app, hwnd, entry)) {
            if (!here.path.empty()) app.navForward.push_back(here);
            return;
        }
    }
}

void navigateForward(App& app, HWND hwnd) {
    if (app.editMode) return;
    while (!app.navForward.empty()) {
        App::NavEntry entry = app.navForward.back();
        app.navForward.pop_back();
        App::NavEntry here{app.currentFile, readingPlace(app)};
        if (navOpenEntry(app, hwnd, entry)) {
            if (!here.path.empty()) app.navBack.push_back(here);
            return;
        }
    }
}

// Task checkbox under the mouse, or nullptr (viewer mode only)
static const App::TaskRect* taskRectAt(const App& app) {
    if (app.readOnly) return nullptr;
    if (app.editMode) return nullptr;
    float docX = (app.mouseX - documentViewportX(app)) + app.scrollX;
    float docY = app.mouseY + app.scrollY;
    for (const auto& task : app.taskRects) {
        if (docX >= task.rect.left && docX <= task.rect.right &&
            docY >= task.rect.top && docY <= task.rect.bottom) {
            return &task;
        }
    }
    return nullptr;
}

// Flips a - [ ] / - [x] mark in the file on disk. Parse offsets were
// computed on CR-stripped text, so the position is remapped against the
// raw bytes; the neighbors are verified so a file that changed since the
// last layout is left alone. The file watcher then reloads the view.
static void toggleTaskOnDisk(App& app, HWND hwnd, size_t markOffset, bool wasChecked) {
    if (app.readOnly) return;
    if (app.currentFile.empty()) return;
    std::wstring widePath = toWide(app.currentFile);
    std::ifstream in(widePath, std::ios::binary);
    if (!in) return;
    std::string disk((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    size_t translated = 0, diskPos = std::string::npos;
    for (size_t i = 0; i < disk.size(); i++) {
        if (disk[i] == '\r') continue;
        if (translated == markOffset) { diskPos = i; break; }
        translated++;
    }
    if (diskPos == std::string::npos || diskPos == 0 || diskPos + 1 >= disk.size()) return;
    char c = disk[diskPos];
    bool checked = (c == 'x' || c == 'X');
    if (disk[diskPos - 1] != '[' || disk[diskPos + 1] != ']' ||
        checked != wasChecked || (!checked && c != ' ')) {
        return;
    }
    disk[diskPos] = checked ? ' ' : 'x';

    std::ofstream out(widePath, std::ios::binary | std::ios::trunc);
    if (!out) return;
    out.write(disk.data(), (std::streamsize)disk.size());
    out.close();
    handleFileWatchTimer(app, hwnd);  // reload immediately instead of on the timer
}

// True when (mouseX, mouseY) is on the hovered code block's copy button
static bool codeCopyButtonAt(const App& app, int mouseX, int mouseY) {
    if (app.hoveredCodeBlock < 0 ||
        app.hoveredCodeBlock >= (int)app.codeBlocks.size()) {
        return false;
    }
    const auto& cb = app.codeBlocks[app.hoveredCodeBlock];
    float previewOffsetX = documentViewportX(app);
    float docX = (mouseX - previewOffsetX) + app.scrollX;
    float docY = mouseY + app.scrollY;
    float btnW = dpi(app, 72.0f);
    float btnH = dpi(app, 26.0f);
    float btnPad = 8.0f * app.contentScale * app.zoomFactor;
    float rightEdge =
        std::min(cb.bounds.right, app.scrollX + documentViewportWidth(app));
    float btnX = rightEdge - btnW - btnPad;
    float btnY = cb.bounds.top + btnPad;
    return docX >= btnX && docX <= btnX + btnW &&
           docY >= btnY && docY <= btnY + btnH;
}

// True when (mouseX, mouseY) is on the hovered diagram's copy-as-image
// button (drawn left of the source copy button)
static bool diagramPngButtonAt(const App& app, int mouseX, int mouseY) {
    if (app.hoveredCodeBlock < 0 ||
        app.hoveredCodeBlock >= (int)app.codeBlocks.size()) {
        return false;
    }
    const auto& cb = app.codeBlocks[app.hoveredCodeBlock];
    if (!cb.isDiagram) return false;
    float previewOffsetX = documentViewportX(app);
    float docX = (mouseX - previewOffsetX) + app.scrollX;
    float docY = mouseY + app.scrollY;
    float btnW = dpi(app, 72.0f);
    float btnH = dpi(app, 26.0f);
    float btnPad = 8.0f * app.contentScale * app.zoomFactor;
    float rightEdge =
        std::min(cb.bounds.right, app.scrollX + documentViewportWidth(app));
    float copyX = rightEdge - btnW - btnPad;
    float pngW = dpi(app, 52.0f);
    float pngX = copyX - pngW - dpi(app, 6.0f);
    float btnY = cb.bounds.top + btnPad;
    return docX >= pngX && docX <= pngX + pngW &&
           docY >= btnY && docY <= btnY + btnH;
}

// True when (mouseX, mouseY) is on the hovered table's copy-as-TSV button
static bool tableCopyButtonAt(const App& app, int mouseX, int mouseY) {
    if (app.hoveredTable < 0 ||
        app.hoveredTable >= (int)app.tableRects.size()) {
        return false;
    }
    const auto& tb = app.tableRects[app.hoveredTable];
    float previewOffsetX = documentViewportX(app);
    float docX = (mouseX - previewOffsetX) + app.scrollX;
    float docY = mouseY + app.scrollY;
    float btnW = dpi(app, 88.0f);
    float btnH = dpi(app, 26.0f);
    float btnPad = 8.0f * app.contentScale * app.zoomFactor;
    float rightEdge =
        std::min(tb.bounds.right, app.scrollX + documentViewportWidth(app));
    float btnX = rightEdge - btnW - btnPad;
    float btnY = tb.bounds.top + btnPad;
    return docX >= btnX && docX <= btnX + btnW &&
           docY >= btnY && docY <= btnY + btnH;
}

// True when (mouseX, mouseY) is on the hovered diagram's fit-to-width
// toggle (drawn left of the copy-as-image button)
static bool diagramFitButtonAt(const App& app, int mouseX, int mouseY) {
    if (app.hoveredCodeBlock < 0 ||
        app.hoveredCodeBlock >= (int)app.codeBlocks.size()) {
        return false;
    }
    const auto& cb = app.codeBlocks[app.hoveredCodeBlock];
    if (!cb.isDiagram || !cb.fitCandidate) return false;
    float previewOffsetX = documentViewportX(app);
    float docX = (mouseX - previewOffsetX) + app.scrollX;
    float docY = mouseY + app.scrollY;
    float btnW = dpi(app, 72.0f);
    float btnH = dpi(app, 26.0f);
    float btnPad = 8.0f * app.contentScale * app.zoomFactor;
    float rightEdge =
        std::min(cb.bounds.right, app.scrollX + documentViewportWidth(app));
    float copyX = rightEdge - btnW - btnPad;
    float pngW = dpi(app, 52.0f);
    float pngX = copyX - pngW - dpi(app, 6.0f);
    float fitW = dpi(app, 44.0f);
    float fitX = pngX - fitW - dpi(app, 6.0f);
    float btnY = cb.bounds.top + btnPad;
    return docX >= fitX && docX <= fitX + fitW &&
           docY >= btnY && docY <= btnY + btnH;
}

// True when (mouseX, mouseY) is on the hovered diagram's Zoom button
// (drawn left of Fit when present, otherwise left of PNG)
static bool diagramZoomButtonAt(const App& app, int mouseX, int mouseY) {
    if (app.hoveredCodeBlock < 0 ||
        app.hoveredCodeBlock >= (int)app.codeBlocks.size()) {
        return false;
    }
    const auto& cb = app.codeBlocks[app.hoveredCodeBlock];
    if (!cb.isDiagram) return false;
    float previewOffsetX = documentViewportX(app);
    float docX = (mouseX - previewOffsetX) + app.scrollX;
    float docY = mouseY + app.scrollY;
    float btnW = dpi(app, 72.0f);
    float btnH = dpi(app, 26.0f);
    float btnPad = 8.0f * app.contentScale * app.zoomFactor;
    float rightEdge =
        std::min(cb.bounds.right, app.scrollX + documentViewportWidth(app));
    float copyX = rightEdge - btnW - btnPad;
    float pngW = dpi(app, 52.0f);
    float leftEdge = copyX - pngW - dpi(app, 6.0f);
    if (cb.fitCandidate) {
        float fitW = dpi(app, 44.0f);
        leftEdge = leftEdge - fitW - dpi(app, 6.0f);
    }
    float zoomW = dpi(app, 56.0f);
    float zoomX = leftEdge - zoomW - dpi(app, 6.0f);
    if (zoomX < cb.bounds.left) return false;  // no room for it: not drawn
    float btnY = cb.bounds.top + btnPad;
    return docX >= zoomX && docX <= zoomX + zoomW &&
           docY >= btnY && docY <= btnY + btnH;
}

// True when (mouseX, mouseY) is on the hovered table's fit-to-width
// toggle (drawn left of the copy-as-TSV button)
static bool tableFitButtonAt(const App& app, int mouseX, int mouseY) {
    if (app.hoveredTable < 0 ||
        app.hoveredTable >= (int)app.tableRects.size()) {
        return false;
    }
    const auto& tb = app.tableRects[app.hoveredTable];
    if (!tb.fitCandidate) return false;
    float previewOffsetX = documentViewportX(app);
    float docX = (mouseX - previewOffsetX) + app.scrollX;
    float docY = mouseY + app.scrollY;
    float btnW = dpi(app, 88.0f);
    float btnH = dpi(app, 26.0f);
    float btnPad = 8.0f * app.contentScale * app.zoomFactor;
    float rightEdge =
        std::min(tb.bounds.right, app.scrollX + documentViewportWidth(app));
    float btnX = rightEdge - btnW - btnPad;
    float fitW = dpi(app, 44.0f);
    float fitX = btnX - fitW - dpi(app, 6.0f);
    float btnY = tb.bounds.top + btnPad;
    return docX >= fitX && docX <= fitX + fitW &&
           docY >= btnY && docY <= btnY + btnH;
}

// Flip a table/diagram between natural size and fit-to-width and relayout
static void toggleFitBlock(App& app, HWND hwnd, unsigned key) {
    auto it = std::find(app.fitBlocks.begin(), app.fitBlocks.end(), key);
    if (it != app.fitBlocks.end()) {
        app.fitBlocks.erase(it);
    } else {
        app.fitBlocks.push_back(key);
    }
    app.layoutDirty = true;
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void jumpFromContents(App& app, size_t index) {
    // Closing Contents widens the page. Resolve the heading only after
    // the paragraphs above it have wrapped at the final width (#357).
    if (!app.tocPinned) {
        app.showToc = false;
        app.tocAnimation = 0;
        app.tocFilter.clear();
        const float width = documentViewportWidth(app);
        if (width != app.lastViewportWidth) {
            app.lastViewportWidth = width;
            app.layoutDirty = true;
        }
    }
    const float y = headingTargetY(app, index);
    if (index >= app.headings.size()) return;
    scrollToHeadingY(app, y);
    // Keep even the last heading active when the page cannot scroll
    // far enough to put it at the top. Scrolling hands back to the spy.
    app.tocSpyOverride = (int)index;
    app.tocSpyOverrideScroll = app.targetScrollY;
}

static void drawFolderSnapshot(App& app, const std::wstring& path) {
    auto& preview = app.folderPreview;
    preview.pendingImages.clear();
    preview.pendingDiagrams.clear();
    const float width = std::clamp(documentViewportWidth(app) - dpi(app, 20) - 2, dpi(app, 200), dpi(app, 520));
    float height = std::clamp(app.height - chromeTopHeight(app) - dpi(app, 48), dpi(app, 60), dpi(app, 460));
    preview.bitmap.Attach(renderPeekSource(app, path, preview.source, width, height, true));
    if (preview.pendingImages.empty() && preview.pendingDiagrams.empty())
        std::string().swap(preview.source);
}

void refreshFolderPreview(App& app) {
    const auto& preview = app.folderPreview;
    if (!app.showFolderBrowser || !app.folderFilesOnly || !preview.bitmap ||
        preview.generation != app.renderTargetGeneration || preview.row < 0 ||
        preview.row >= (int)app.folderItems.size()) return;
    // Worker notifications are coalesced by TIMER_IMAGE_REFLOW. A completion
    // from a previous selection is irrelevant unless this snapshot needs it.
    const auto ready = [&](const std::string& key) {
        auto it = app.imageCache.find(key);
        return it != app.imageCache.end() && !it->second.pending;
    };
    const auto rendered = [&](uint64_t key) {
        return app.plantumlQueue && app.plantumlQueue->lookup(key);
    };
    if (std::any_of(preview.pendingImages.begin(), preview.pendingImages.end(), ready) ||
        std::any_of(preview.pendingDiagrams.begin(), preview.pendingDiagrams.end(), rendered)) {
        const auto target = std::filesystem::path(app.folderBrowserPath) / app.folderItems[preview.row].name;
        drawFolderSnapshot(app, target.wstring());
    }
}

static void clickFolderFile(App& app, HWND hwnd, int row, int x, int y, const std::wstring& path) {
    auto& preview = app.folderPreview;
    // Use event time: rendering the first click can delay dispatch of the second.
    const DWORD now = (DWORD)GetMessageTime();
    const bool doubleClick = preview.row == row && now - preview.time <= GetDoubleClickTime() &&
        2 * std::abs(x - preview.click.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
        2 * std::abs(y - preview.click.y) <= GetSystemMetrics(SM_CYDOUBLECLK);
    preview = {};
    if (doubleClick || app.tabNewTabIntent || (GetKeyState(VK_CONTROL) & 0x8000)) {
        app.tabNewTabIntent = false;
        if (!tabOpenPath(app, hwnd, toUtf8(path), true)) {
            const bool missing = GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES &&
                                 GetLastError() == ERROR_FILE_NOT_FOUND;
            signalPushKey(app, SIG_ERROR, SIGI_FILE, missing ? "toast.file_missing" : "toast.file_open_failed",
                          app.folderItems[row].name, path);
            populateFolderItems(app, app.folderFilesOnly);
        }
        return;
    }
    if (!app.folderFilesOnly) {
        if (openDocumentInViewer(app, path)) applyOpenMode(app);
        return;
    }
    preview.row = row;
    preview.click = {x, y};
    preview.time = now;
    preview.generation = app.renderTargetGeneration;
    // The peek borrows the reader layout and must rebuild it before returning.
    constexpr size_t maxPeekBytes = 128 * 1024;
    const auto& name = app.folderItems[row].name;
    if (isSheetPath(path) || app.sourceText.size() > maxPeekBytes) {
        preview.openOnly = true;
        signalPushKey(app, SIG_INFO, SIGI_FILE, "browser.open_only", name, path);
        return;
    }
    // A parked tab owns its unsaved text. Use the same path comparison as
    // tabOpenPath so a single click and a double click show the same draft.
    const std::wstring* draft = nullptr;
    for (const auto& tab : app.tabs) {
        if (tab.editMode && tab.editorDirty && samePathText(absoluteFilePath(tab.path), path)) {
            draft = &tab.editorText;
            break;
        }
    }
    std::string source;
    if (draft) {
        // Reject huge buffers before conversion, then check actual UTF-8 bytes.
        if (draft->size() <= maxPeekBytes) source = toUtf8(*draft);
    } else {
        std::ifstream file(path);
        source.resize(maxPeekBytes + 1);
        file.read(source.data(), source.size());
        if (file.bad() || (file.fail() && !file.eof())) {
            signalPushKey(app, SIG_ERROR, SIGI_FILE, "toast.file_open_failed", name, path);
            return;
        }
        source.resize(file.gcount());
    }
    if ((draft && draft->size() > maxPeekBytes) || source.size() > maxPeekBytes) {
        preview.openOnly = true;
        signalPushKey(app, SIG_INFO, SIGI_FILE, "browser.open_only", name, path);
        return;
    }
    preview.source = std::move(source);
    drawFolderSnapshot(app, path);
    if (!preview.bitmap)
        signalPushKey(app, SIG_ERROR, SIGI_FILE, "toast.file_open_failed", app.folderItems[row].name, path);
}

void handleMouseUp(App& app, HWND hwnd, WPARAM, LPARAM lParam) {
    if (app.appMenuPressed) {
        const bool click = GetCapture() == hwnd && appMenuAvailable(app) &&
            appMenuButtonAt(app, (float)GET_X_LPARAM(lParam), (float)GET_Y_LPARAM(lParam));
        app.appMenuPressed = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (click) toggleApplicationMenu(app, hwnd);
        return; // never let the opening release activate the menu or document
    }
    if (app.tableEditSelecting) { tableEditMouseUp(app); return; }
    if (app.searchSelectingField >= 0) { searchInputMouseUp(app); return; }
    if (app.scrollbarDragging || app.hScrollbarDragging) {
        app.mouseX = GET_X_LPARAM(lParam);
        app.mouseY = GET_Y_LPARAM(lParam);
        moveDocumentScrollbarDrag(app, hwnd);
        endDocumentScrollbarDrag(app, hwnd, false);
        return;  // releasing over a panel must not activate its controls
    }
    if (app.panelScrollbarDrag.list != PanelList::None) {
        panelScrollbarMove(app, static_cast<float>(GET_Y_LPARAM(lParam)));
        panelScrollbarEnd(app, hwnd, false);
        return;  // the release must not open a row or close the panel
    }
    if (app.panelResize.panel != SidePanel::None) {
        sidePanelResizeMove(app, static_cast<float>(GET_X_LPARAM(lParam)));
        sidePanelResizeEnd(app, hwnd, false);
        return;  // the release must not select a heading or dismiss a panel
    }
    // Finish the property reorder before releasing capture: WM_CAPTURECHANGED
    // cancels unfinished gestures, including one interrupted by another window.
    if (app.frontmatterDrag >= 0) {
        frontmatterMouseUp(app, (float)GET_X_LPARAM(lParam), (float)GET_Y_LPARAM(lParam));
        return;
    }
    // The release of a press the sheet took, before anything lets go of the
    // mouse: a lost capture puts a moved card back and drops a new arrow
    if (sheetActive(app) && !app.createRefPending && sheetMouseUp(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) return;
    // A tab drag ends on release (its press already consumed the click)
    // A dragged editor selection lands, or a click on it places the caret,
    // while the press still holds the mouse: losing it cancels the drag
    // (#289)
    if (app.editMode && app.editorTextDrag.armed) {
        handleEditorMouseUp(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
        return;
    }
    // A selection dragged on the Live page lands
    if (liveMouseUp(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) return;
    if (app.tabDragIndex >= 0) {
        tabDragEnd(app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
    }
    // The press captured the mouse (selection drags need it); the release
    // must let go no matter which branch handles it. A branch that
    // returned early used to leak the capture, which silently killed the
    // caption buttons' non-client hit-testing until the next full click.
    if (GetCapture() == hwnd) ReleaseCapture();
    // Release belonging to a context-menu item click: already handled
    if (app.swallowNextMouseUp) {
        app.swallowNextMouseUp = false;
        return;
    }

    // Lightbox: a plain click closes, a pan drag just ends
    if (app.showLightbox) {
        if (app.lightboxDragging) {
            app.lightboxDragging = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (!app.lightboxDragMoved) closeLightbox(app);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }

    // Create-missing-reference dialog: buttons act, clicks elsewhere
    // cancel (unlike unsaved-changes, nothing is at stake)
    if (app.createRefPending) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        for (const auto& hit : app.createRefHits) {
            if (mx >= hit.first.left && mx <= hit.first.right &&
                my >= hit.first.top && my <= hit.first.bottom) {
                createRefAction(app, hwnd, hit.second);
                return;
            }
        }
        createRefAction(app, hwnd, 2);
        return;
    }

    // Unsaved-changes dialog: resolve its buttons; clicks elsewhere keep
    // the dialog up (it is modal, and dismissal must be deliberate)
    if (app.editMode && app.confirmExitPending) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        for (const auto& hit : app.confirmExitHits) {
            if (mx >= hit.first.left && mx <= hit.first.right &&
                my >= hit.first.top && my <= hit.first.bottom) {
                confirmExitAction(app, hwnd, hit.second);
                return;
            }
        }
        return;
    }

    // Shortcut editor clicks: arm a row for capture, reset, or close
    if (app.showShortcutEditor) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        for (const auto& hit : app.shortcutHits) {
            if (mx < hit.first.left || mx > hit.first.right ||
                my < hit.first.top || my > hit.first.bottom) continue;
            if (hit.second == 100) {
                // Reset: back to the stock bindings, still custom
                app.keyOverrides.clear();
                Settings s;
                s.keyProfile = "custom";
                applyKeymap(app, s);
                app.shortcutEditorRow = -1;
            } else {
                app.shortcutEditorRow = hit.second;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        // Click outside the rows: close back to settings
        app.showShortcutEditor = false;
        app.shortcutEditorRow = -1;
        app.showSettings = true;
        app.settingsAnimation = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Theme editor clicks
    if (app.showThemeEditor) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        for (const auto& hit : app.themeEditorHits) {
            if (mx < hit.first.left || mx > hit.first.right ||
                my < hit.first.top || my > hit.first.bottom) continue;
            int action = hit.second;
            if (action >= TE_FONT_BASE) {
                int idx = action - TE_FONT_BASE;
                if (idx >= 0 && idx < (int)app.systemFontFamilies.size()) {
                    std::wstring& face = app.themeEditorFontRole == 1 ? app.themeEditorHeadingFont
                                       : app.themeEditorFontRole == 2 ? app.themeEditorCodeFont
                                       : app.themeEditorFont;
                    face = app.systemFontFamilies[idx];
                }
            } else if (action == TE_FONT_SAME) {
                app.themeEditorHeadingFont.clear();
            } else if (action >= TE_FONT_TEXT && action <= TE_FONT_CODE) {
                // Switch the list to another face and scroll to its choice
                app.themeEditorFontRole = action - TE_FONT_TEXT;
                app.themeEditorFontScroll = -1.0f;
            } else if (action >= TE_FIELD_BG && action <= TE_FIELD_HIGHLIGHT_TEXT) {
                app.themeEditorField = action - TE_FIELD_BG;
            } else if (action == TE_FIELD_NAME) {
                app.themeEditorField = 14;
            } else if (action == TE_BASE_PREV || action == TE_BASE_NEXT) {
                int n = themeCount();
                int base = app.themeEditorBase + (action == TE_BASE_NEXT ? 1 : n - 1);
                themeEditorAdoptBase(app, base % n);
                app.themeEditorFontScroll = -1.0f;  // on the base's face
            } else if (action == TE_HEADINGS) {
                app.themeEditorHeadingsOpen = !app.themeEditorHeadingsOpen;
                app.themeEditorField = -1;
            } else if (action == TE_DARK) {
                app.themeEditorTheme.isDark = !app.themeEditorTheme.isDark;
            } else if (action == TE_OPEN_INI) {
                openThemesIniFile();
            } else if (action == TE_CANCEL) {
                closeThemeEditor(app, true);
                return;
            } else if (action == TE_SAVE) {
                std::wstring name = app.themeEditorName.empty()
                    ? tr(app, "theme.editor.default_name") : app.themeEditorName;
                // The heading and code faces start from the base theme's,
                // so deriving from Abyss keeps its pinned heading face. A
                // hand edit made since the themes loaded is read first, so
                // the rewrite keeps it (#310)
                const LightAndDark chosen = lightAndDark(app);
                if (customThemesChangedOnDisk()) loadCustomThemes();
                int idx = saveCustomTheme(app.themeEditorTheme, name, app.themeEditorFont,
                    app.themeEditorCodeFont, app.themeEditorHeadingFont);
                // A new section stands before the CSS themes, which move one place on
                findLightAndDark(app, chosen);
                if (idx >= 0) {
                    // Preview format cache must grow for the chooser
                    for (auto& pf : app.themePreviewFormats) {
                        if (pf.name) { pf.name->Release(); pf.name = nullptr; }
                        if (pf.preview) { pf.preview->Release(); pf.preview = nullptr; }
                        if (pf.code) { pf.code->Release(); pf.code = nullptr; }
                    }
                    app.themePreviewFormats.clear();
                    applyTheme(app, idx);
                    persistThemeChoice(app);
                }
                closeThemeEditor(app, false);
                return;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        return;
    }

    // Settings overlay: resolve against the hit rects stored during render
    if (app.showSettings) {
        if (frontmatterMouseUp(app, (float)GET_X_LPARAM(lParam), (float)GET_Y_LPARAM(lParam))) return;
        if (app.settingsDragSlider) {
            app.settingsDragSlider = 0;
            ReleaseCapture();
            return;
        }
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        // Reverse: later-drawn controls (the language popup) sit on top
        for (auto it = app.settingsHits.rbegin(); it != app.settingsHits.rend(); ++it) {
            if (mx >= it->first.left && mx <= it->first.right &&
                my >= it->first.top && my <= it->first.bottom) {
                settingsAction(app, hwnd, it->second);
                return;
            }
        }
        if (!cursorPointInRect(mx, my, settingsPanelRect(app))) {
            closeSettings(app, hwnd);
            return;
        }
        if (app.settingsLangOpen || app.settingsKeysOpen || app.settingsStampOpen) {
            app.settingsLangOpen = false;  // click elsewhere collapses them
            app.settingsKeysOpen = false;
            app.settingsStampOpen = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }

    // Print preview: buttons and format chips
    if (app.showPrintPreview) {
        float mx = (float)GET_X_LPARAM(lParam);
        float my = (float)GET_Y_LPARAM(lParam);
        auto hit = [&](const D2D1_RECT_F& r) {
            return mx >= r.left && mx <= r.right && my >= r.top && my <= r.bottom;
        };
        if (hit(app.printPreviewPrintBtn)) {
            printPreviewConfirm(app, hwnd);
            return;
        }
        if (hit(app.printPreviewCancelBtn)) {
            closePrintPreview(app, hwnd);
            return;
        }
        for (int i = 0; i < PRINT_PAPER_COUNT; i++) {
            if (hit(app.printPreviewPaperBtn[i])) {
                printPreviewSetFormat(app, i, app.printPreviewLandscape);
                return;
            }
        }
        for (int i = 0; i < PRINT_MARGIN_COUNT; i++) {
            if (hit(app.printPreviewMarginBtn[i])) {
                printPreviewSetMargin(app, PRINT_MARGINS_MM[i]);
                return;
            }
        }
        // Two columns, page numbers, running heads (paper export)
        for (int i = 0; i < PRINT_OPTION_COUNT; i++) {
            if (hit(app.printPreviewOptionBtn[i])) {
                printPreviewToggle(app, i);
                return;
            }
        }
        if (hit(app.printPreviewOrientBtn[0])) {
            printPreviewSetFormat(app, app.printPreviewPaper, false);
        } else if (hit(app.printPreviewOrientBtn[1])) {
            printPreviewSetFormat(app, app.printPreviewPaper, true);
        }
        return;
    }
    // Help scrollbar release
    if (app.helpScrollbarDragging) {
        app.helpScrollbarDragging = false;
        ReleaseCapture();
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    if (app.showHelp) return;

    // Theme chooser click handling
    if (app.showThemeChooser) {
        float clickX = (float)GET_X_LPARAM(lParam);
        float clickY = (float)GET_Y_LPARAM(lParam);
        int hit = themeChooserHitAt(app, clickX, clickY);

        if (hit == -4) {
            restoreThemePreview(app);
            const bool dark = !app.theme.isDark;
            (app.theme.isDark ? app.darkThemeIndex : app.lightThemeIndex) = app.currentThemeIndex;
            int& next = dark ? app.darkThemeIndex : app.lightThemeIndex;
            if (next < 0 || next >= themeCount() || themeAt(next).isDark != dark)
                next = dark ? 5 : 0;
            app.followSystemTheme = false;
            applyTheme(app, next);
            persistThemeChoice(app);
            openThemeChooser(app, true);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (hit == -1) {
            // "Follow Windows" toggle
            restoreThemePreview(app);
            app.followSystemTheme = !app.followSystemTheme;
            if (app.followSystemTheme) {
                // Adopt the current theme as this mode's preference, then
                // snap to whatever the system mode wants
                if (app.theme.isDark) app.darkThemeIndex = app.currentThemeIndex;
                else app.lightThemeIndex = app.currentThemeIndex;
                PostMessageW(hwnd, WM_SETTINGCHANGE, 0,
                             (LPARAM)L"ImmersiveColorSet");
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (hit == -3) {
            // Footer: open the theme editor on the committed theme
            closeThemeChooser(app);
            openThemeEditor(app, true);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (hit >= 0) {
            // Commit the pick (the hover preview already applied it)
            applyTheme(app, hit);
            app.themeChooserPreviewBase = -1;
            // While auto mode is on, picking a card records it as the
            // preference for that card's light/dark class
            if (app.followSystemTheme || app.quickThemeMenu) {
                if (themeAt(hit).isDark) app.darkThemeIndex = hit;
                else app.lightThemeIndex = hit;
            }
            // New windows spawned from here on come up in this theme
            persistThemeChoice(app);
        }
        closeThemeChooser(app);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Edit mode: route to editor
    if (app.editMode && (app.draggingSeparator || app.editorSelecting ||
                         app.editorScrollbarDragging || app.editorScrollbarHDragging)) {
        int x = GET_X_LPARAM(lParam);
        int y = GET_Y_LPARAM(lParam);
        handleEditorMouseUp(app, hwnd, x, y);
        return;
    }

    ReleaseCapture();

    // TOC click handling
    if (app.showToc) {
        int clickX = GET_X_LPARAM(lParam);
        int clickY = GET_Y_LPARAM(lParam);

        float panelWidth = tocPanelWidth(app);
        float panelX = tocPanelX(app, panelWidth);

        if (clickX >= panelX && (float)clickX <= panelX + panelWidth) {
            // Click inside panel
            // Hit-test the click's own coordinates (#114 pattern) - the
            // render-time hover can be a frame stale on fast move+click
            int hit = tocItemIndexAt(app, (float)clickX, (float)clickY);
            if (cursorPointInRect((float)clickX, (float)clickY,
                                  app.tocPinRect)) {
                // Pin toggle (#156): pinned survives document clicks
                app.tocPinned = !app.tocPinned;
            } else if (cursorPointInRect((float)clickX, (float)clickY,
                                  app.tocCloseRect)) {
                app.showToc = false;
                app.tocAnimation = 0;
                app.tocFilter.clear();
            } else if (cursorPointInRect((float)clickX, (float)clickY, app.tocExpandRect)) {
                tocSetAll(app, false);
            } else if (cursorPointInRect((float)clickX, (float)clickY, app.tocCollapseRect)) {
                tocSetAll(app, true);
            } else if (hit >= 0 && !tocToggleAt(app, hit, (float)clickX)) {
                jumpFromContents(app, (size_t)hit);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (!app.tocPinned) {
            // Click outside panel = close TOC
            app.showToc = false;
            app.tocAnimation = 0;
            app.tocFilter.clear();
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        // Pinned (#156): the click belongs to the document - fall through
    }

    // Folder browser click handling
    if (app.showFolderBrowser) {
        int clickX = GET_X_LPARAM(lParam);
        int clickY = GET_Y_LPARAM(lParam);

        // Calculate panel bounds (must match render code)
        float panelWidth = folderBrowserPanelWidth(app);
        float panelX = -panelWidth * (1.0f - app.folderBrowserAnimation);

        // Check if click is inside panel
        if (clickX >= panelX && clickX <= panelX + panelWidth) {
            // Card geometry shared with the renderer (t13)
            FolderBrowserMetrics g = folderBrowserMetrics(app);
            bool inHeader = clickY >= g.headerY && clickY <= g.headerY + g.headerH;

            // An active input keeps focus when clicked, anything else cancels it
            if (app.folderBrowserEditingPath || app.folderBrowserNaming != 0) {
                bool onInput = app.folderBrowserEditingPath
                    ? inHeader
                    : (clickY >= g.listStartY &&
                       clickY <= g.listStartY + g.itemHeight);
                if (onInput) {
                    app.folderBrowserInputSelectAll = false;
                } else {
                    closeFolderBrowserInput(app);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }

            if (cursorPointInRect((float)clickX, (float)clickY,
                                  app.folderPinRect)) {
                // Pin toggle (#156)
                app.browserPinned = !app.browserPinned;
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
            if (inHeader && clickY >= g.btnY && clickY <= g.btnY + g.btnSize &&
                clickX >= g.folderBtnX && clickX <= g.fileBtnX + g.btnSize) {
                if (app.readOnly) return;
                // + folder / + file buttons: start naming a new item
                app.folderBrowserNaming =
                    (clickX < g.folderBtnX + g.btnSize + dpi(app, 2.0f)) ? 2 : 1;
                app.folderBrowserInput.clear();
                app.folderBrowserInputSelectAll = false;
                app.folderBrowserInputError = false;
                app.folderBrowserScroll = 0.0f;
                updateBlinkTimer(app);
                resetCursorBlink(app);
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
            if (inHeader) {
                // Breadcrumb segments navigate to their ancestor folder
                for (const auto& crumb : app.folderCrumbHits) {
                    if (!cursorPointInRect((float)clickX, (float)clickY,
                                           crumb.first)) {
                        continue;
                    }
                    std::wstring rebuilt;
                    int kept = 0;
                    size_t pos = 0;
                    const std::wstring& full = app.folderBrowserPath;
                    while (pos <= full.size() && kept < crumb.second) {
                        size_t sep = full.find_first_of(L"\\/", pos);
                        std::wstring part = sep == std::wstring::npos
                                                ? full.substr(pos)
                                                : full.substr(pos, sep - pos);
                        if (!part.empty()) {
                            if (!rebuilt.empty()) rebuilt += L'\\';
                            rebuilt += part;
                            kept++;
                        }
                        if (sep == std::wstring::npos) break;
                        pos = sep + 1;
                    }
                    if (!rebuilt.empty()) {
                        if (rebuilt.back() == L':') rebuilt += L'\\';
                        app.folderBrowserPath = rebuilt;
                        populateFolderItems(app);
                        app.folderBrowserScroll = 0.0f;
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return;
                }
                // Anywhere else on the row (the pencil included) becomes an
                // edit box with everything selected, so click + paste +
                // Enter jumps straight to a new path (#52)
                app.folderBrowserEditingPath = true;
                app.folderBrowserInput = app.folderBrowserPath;
                app.folderBrowserInputSelectAll = true;
                app.folderBrowserInputError = false;
                updateBlinkTimer(app);
                resetCursorBlink(app);
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }

            // Hit-test items at the CLICK position: the render-time hover
            // index lags a paint behind the mouse, so trusting it here
            // opened the previously highlighted row on fast move-and-click
            int clickedItem = folderItemIndexAt(app, (float)clickX, (float)clickY);
            if (clickedItem >= 0 && clickedItem < (int)app.folderItems.size()) {
                const auto& item = app.folderItems[clickedItem];

                if (item.isDirectory) {
                    // Navigate into folder
                    if (item.name == L"..") {
                        // Go up to parent
                        app.folderBrowserPath = getParentPath(app.folderBrowserPath);
                    } else {
                        // Enter subdirectory
                        if (app.folderBrowserPath.back() != L'\\' && app.folderBrowserPath.back() != L'/') {
                            app.folderBrowserPath += L'\\';
                        }
                        app.folderBrowserPath += item.name;
                    }
                    populateFolderItems(app);
                } else {
                    // Open document
                    std::wstring fullPath = app.folderBrowserPath;
                    if (fullPath.back() != L'\\' && fullPath.back() != L'/') {
                        fullPath += L'\\';
                    }
                    fullPath += item.name;

                    clickFolderFile(app, hwnd, clickedItem, clickX, clickY, fullPath);
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (!app.browserPinned) {
            // Click outside panel = close browser
            closeFolderBrowserInput(app);
            app.showFolderBrowser = false;
            app.folderBrowserAnimation = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        // Pinned (#156): the click belongs to the document - fall through
    }

    if (app.scrollbarDragging || app.hScrollbarDragging) {
        endDocumentScrollbarDrag(app, hwnd, false);
        return;
    }

    // ShellExecuteEx can dispatch mouse moves while starting the browser.
    // End the gesture before any click action can reenter the window (#368).
    const bool wasSelecting = app.selecting;
    const bool shiftExtend = app.selShiftExtend;
    app.mouseDown = app.selecting = app.selShiftExtend = false;
    if (GetCapture() == hwnd) ReleaseCapture();

    if (codeCopyButtonAt(app, app.mouseX, app.mouseY)) {
        // Releasing anywhere else on a code block must NOT consume the
        // mouse-up: a drag selection ending on the block would never
        // finalize, stay "selecting", and follow the next mouse move
        bool held = false;
        if (copyToClipboard(
                hwnd, codeCopyText(app.codeBlocks[app.hoveredCodeBlock].codeText), &held)) {
            // The Copied pill keeps its code-block anchor (t13). An empty
            // block copies nothing and claims nothing; a clipboard held by
            // another program gets its warning.
            D2D1_RECT_F anchor = app.codeBlocks[app.hoveredCodeBlock].bounds;
            signalPush(app, SIG_SUCCESS, SIGI_CHECK,
                       tr(app, "codeblock.copied"), L"", L"", SIGA_NONE,
                       SIGC_NONE, true, &anchor);
        } else if (held) {
            signalClipboardBusy(app);
        }
        app.hoveredCodeBlock = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (diagramZoomButtonAt(app, app.mouseX, app.mouseY)) {
        openDiagramLightbox(app, app.codeBlocks[app.hoveredCodeBlock]);
        app.hoveredCodeBlock = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (diagramFitButtonAt(app, app.mouseX, app.mouseY)) {
        toggleFitBlock(app, hwnd,
                       app.codeBlocks[app.hoveredCodeBlock].fitKey);
    } else if (diagramPngButtonAt(app, app.mouseX, app.mouseY)) {
        // Diagram image button: 2x raster to the clipboard. A rendered
        // PlantUML diagram already has a cached PNG - copy that instead of
        // rebuilding mermaid prims; success shows the same toast as
        // mermaid, a miss or a render failure stays silent, and a clipboard
        // held by another program gets its warning.
        const App::CodeBlockInfo& block =
            app.codeBlocks[app.hoveredCodeBlock];
        bool copied = false, held = false;
        if (block.isPlantuml) {
            auto hit = app.plantumlQueue
                           ? app.plantumlQueue->lookup(block.plantumlKey)
                           : nullptr;
            copied = hit && hit->ok &&
                     copyPlantumlImageToClipboard(app, hit->filePath, &held);
        } else {
            copied = copyDiagramImage(app, hwnd, toUtf8(block.codeText), &held);
        }
        if (copied) {
            D2D1_RECT_F anchor = block.bounds;
            signalPush(app, SIG_SUCCESS, SIGI_CHECK,
                       tr(app, "diagram.copied"), L"", L"", SIGA_NONE,
                       SIGC_NONE, true, &anchor);
        } else if (held) {
            signalClipboardBusy(app);
        }
        app.hoveredCodeBlock = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (tableFitButtonAt(app, app.mouseX, app.mouseY)) {
        toggleFitBlock(app, hwnd,
                       app.tableRects[app.hoveredTable].fitKey);
    } else if (tableCopyButtonAt(app, app.mouseX, app.mouseY)) {
        // Table copy button: cells joined by tabs paste into a
        // spreadsheet as a grid. "Table copied" only when it was.
        bool held = false;
        if (copyToClipboard(hwnd, app.tableRects[app.hoveredTable].tsv, &held)) {
            D2D1_RECT_F anchor = app.tableRects[app.hoveredTable].bounds;
            signalPush(app, SIG_SUCCESS, SIGI_CHECK,
                       tr(app, "table.copied"), L"", L"", SIGA_NONE,
                       SIGC_NONE, true, &anchor);
        } else if (held) {
            signalClipboardBusy(app);
        }
        app.hoveredTable = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (wasSelecting) {
        // Edge auto-scroll ends with the drag
        if (app.selAutoScrollVel != 0.0f) {
            KillTimer(hwnd, TIMER_SELECT_SCROLL);
            app.selAutoScrollVel = 0.0f;
        }
        // Finalize selection based on mode
        if (app.selectionMode == App::SelectionMode::Word ||
            app.selectionMode == App::SelectionMode::Line) {
            // Word/Line selection: ranges were set during mouse down/move
        } else {
            // Normal selection: finalize the focus at the release point
            float previewOffsetX = documentViewportX(app);
            float docX = (app.mouseX - previewOffsetX) + app.scrollX;
            float docY = app.mouseY + app.scrollY;
            app.selFocus = selectionOffsetAtPoint(app, docX, docY);

            // Check if this was a meaningful drag (not just a click).
            // Shift+click extension counts without one.
            int dx = abs(app.mouseX - app.lastClickX);
            int dy = abs(app.mouseY - app.lastClickY);
            if ((dx > 5 || dy > 5 || shiftExtend) &&
                app.selFocus != app.selAnchor) {
                app.hasSelection = true;
            } else if (int fold = foldArrowAt(app, docX, docY); fold >= 0) {
                // The arrow beside a heading folds or opens its section (#316)
                foldArrowClick(app, fold);
                app.hasSelection = false;
            } else if (const App::TaskRect* task = taskRectAt(app)) {
                // Click on a task checkbox: flip the mark in the file
                toggleTaskOnDisk(app, hwnd, task->markOffset, task->checked);
                app.hasSelection = false;
            } else if (!app.hoveredLink.empty()) {
                // It was just a click on a link
                if (app.hoveredLink.rfind("wiki:", 0) == 0) {
                    std::string fromPath = app.currentFile;
                    float fromScroll = app.scrollY;
                    if (openWikiLink(app, app.hoveredLink.substr(5))) {
                        navRecordJump(app, fromPath, fromScroll);
                    }
                } else if (app.hoveredLink.rfind("fileref-ok:", 0) == 0) {
                    // Live .md reference (#127): join as a tab
                    openFileRefTarget(app, hwnd, app.hoveredLink.substr(11));
                } else if (app.hoveredLink.rfind("fileref-missing:", 0) ==
                           0) {
                    // Ghost reference: offer to create the target
                    offerCreateFileRef(app, app.hoveredLink.substr(16));
                } else {
                    handleLinkClick(app);
                }
                app.hasSelection = false;
            } else if (annotationAtDocPoint(app, docX, docY) >= 0) {
                // A click on annotated text opens its note editor (#126)
                annotationOpenEditor(app, annotationAtDocPoint(app, docX, docY));
                app.hasSelection = false;
            } else if (const App::LayoutBitmap* img =
                           layoutBitmapAt(app, docX, docY)) {
                // Inline image: view it full size
                openLightbox(app, img->bitmap.Get());
                app.hasSelection = false;
            } else if (const App::CodeBlockInfo* diag =
                           diagramBlockAt(app, docX, docY)) {
                // Rendered UML/Mermaid diagram: view it in the zoomable lightbox
                openDiagramLightbox(app, *diag);
                app.hasSelection = false;
            } else {
                app.hasSelection = false;
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (!app.hoveredLink.empty()) {
        // Click on link
        if (app.hoveredLink.rfind("fileref-ok:", 0) == 0) {
            openFileRefTarget(app, hwnd, app.hoveredLink.substr(11));
        } else if (app.hoveredLink.rfind("fileref-missing:", 0) == 0) {
            offerCreateFileRef(app, app.hoveredLink.substr(16));
        } else {
            handleLinkClick(app);
        }
    } else if (!app.editMode) {
        // A click on annotated text opens its note editor (#126); a
        // click on an inline image opens the lightbox
        float docX = (app.mouseX - documentViewportX(app)) + app.scrollX;
        float docY = app.mouseY + app.scrollY;
        int annotHit = annotationAtDocPoint(app, docX, docY);
        if (annotHit >= 0) {
            annotationOpenEditor(app, annotHit);
        } else if (const App::LayoutBitmap* img =
                       layoutBitmapAt(app, docX, docY)) {
            openLightbox(app, img->bitmap.Get());
        } else if (const App::CodeBlockInfo* diag =
                       diagramBlockAt(app, docX, docY)) {
            openDiagramLightbox(app, *diag);
        }
    }
}

void followDocumentLink(App& app, HWND hwnd, const std::string& url) {
    if (url.empty()) return;
    // The page's tinta.css chip turns the folder sheet off for this document, or on
    if (url == "tinta:folder-sheet") {
        page::setFolderSheetOff(app, !page::folderSheetOff(app));
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (url.rfind("wiki:", 0) == 0) {
        if (!app.editMode) {
            std::string fromPath = app.currentFile;
            float fromScroll = app.scrollY;
            if (openWikiLink(app, url.substr(5))) navRecordJump(app, fromPath, fromScroll);
            return;
        }
        // From the editor the note joins as a tab
        std::wstring path = wikiLinkPath(app, url.substr(5));
        if (!path.empty()) openFileRefTarget(app, hwnd, toUtf8(path));
        return;
    }
    if (url.rfind("fileref-ok:", 0) == 0) {
        openFileRefTarget(app, hwnd, url.substr(11));
        return;
    }
    if (url.rfind("fileref-missing:", 0) == 0) {
        offerCreateFileRef(app, url.substr(16));
        return;
    }
    // A note beside the document, written as a relative link
    if (url.find("://") == std::string::npos && url[0] != '#' && url.rfind("mailto:", 0) != 0 && !app.currentFile.empty()) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path folder = fs::path(toWide(app.currentFile)).parent_path();
        fs::path target = folder / toWide(qmd::decodeLinkComponent(qmd::splitLinkTarget(url).path));
        // (a file on another server is not looked for here: the click's own
        // route asks before it does)
        if (qmd::mayOpenFromDocument(target.wstring(), folder.wstring()) && fs::exists(target, ec) && !fs::is_directory(target, ec)) {
            openFileRefTarget(app, hwnd, toUtf8(target.wstring()));
            return;
        }
    }
    app.hoveredLink = url;
    handleLinkClick(app);
}

// Zen mode: borderless fullscreen + centered reading column (F11)
static void toggleZenMode(App& app, HWND hwnd) {
    app.zenMode = !app.zenMode;
    if (app.zenMode) {
        app.zenRestorePlacement.length = sizeof(WINDOWPLACEMENT);
        GetWindowPlacement(hwnd, &app.zenRestorePlacement);
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
        SetWindowPlacement(hwnd, &app.zenRestorePlacement);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    app.layoutDirty = true;
    InvalidateRect(hwnd, nullptr, FALSE);
}

bool handleKeyDown(App& app, HWND hwnd, WPARAM wParam) {
    // Typing, scrolling and clicking all put the tab hover card away
    tabHoverCardDismiss(app, hwnd);
    // A key ends middle-click autoscroll (#331) and then does what it
    // does; Esc only ends it. Shift, Ctrl and Alt by themselves are no key
    if (autoScrollActive(app) && wParam != VK_SHIFT && wParam != VK_CONTROL && wParam != VK_MENU) {
        autoScrollStop(app, hwnd);
        if (wParam == VK_ESCAPE) return true;
    }
    // Ctrl+Alt+Up/Down add editor carets (#251) before the AltGr guard
    if (editorAltArrowKey(app, hwnd, wParam)) return true;
    // Esc puts the CSS inspector's card away
    if (inspectorKeyDown(app, hwnd, wParam)) return true;
    if (!shortcutModifiersAllowed(static_cast<unsigned>(wParam))) return false;
    if (app.appMenuPressed) {
        if (wParam == VK_ESCAPE) cancelAppMenuPress(app, hwnd);
        return true;
    }
    if (app.panelResize.panel != SidePanel::None) {
        if (wParam == VK_ESCAPE) sidePanelResizeEnd(app, hwnd, true);
        return true;
    }
    if (app.panelScrollbarDrag.list != PanelList::None) {
        if (wParam == VK_ESCAPE) panelScrollbarEnd(app, hwnd, true);
        return true;
    }
    // A dragged selection (#289): Esc puts it back as it was, and other
    // keys wait for the release
    if (app.editorTextDrag.armed) {
        if (wParam == VK_ESCAPE) editorTextDragCancel(app, hwnd);
        return true;
    }
    float pageSize = app.height * 0.8f;
    float maxScroll = std::max(0.0f, app.contentHeight - app.height);
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;

    // Go to line (#276): the prompt takes every key while open, leaving the
    // typing ones unconsumed for their characters (#282); Ctrl+G opens it
    // over the editor or the reading view of a document
    if (app.gotoLineOpen) return gotoLineKeyDown(app, hwnd, wParam);
    if (ctrl && wParam == 'G' && !(GetKeyState(VK_SHIFT) & 0x8000) &&
        !(GetKeyState(VK_MENU) & 0x8000) && !app.showLightbox && !app.showSettings &&
        !app.showHelp && !app.showThemeChooser && !app.showPrintPreview && !app.showThemeEditor &&
        !app.showShortcutEditor && !app.annotEditorOpen && !app.confirmExitPending &&
        !app.createRefPending && !startPageActive(app) && !sheetActive(app)) {
        gotoLineOpenPrompt(app);
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }

    // Lightbox: +/-/0 zoom, arrows pan, dismiss keys close it. Every key is
    // taken: one left over goes on as a character, and with the editor open
    // beside the preview it was typed into the text under the lightbox
    if (app.showLightbox) {
        if (wParam == VK_ESCAPE || wParam == VK_RETURN ||
            wParam == VK_SPACE) {
            closeLightbox(app);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wParam == VK_OEM_PLUS || wParam == VK_ADD) {
            app.lightboxZoom = std::min(10.0f, app.lightboxZoom * 1.25f);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wParam == VK_OEM_MINUS || wParam == VK_SUBTRACT) {
            app.lightboxZoom = std::max(0.2f, app.lightboxZoom / 1.25f);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wParam == '0' || wParam == VK_NUMPAD0) {
            app.lightboxZoom = 1.0f;
            app.lightboxPanX = 0.0f;
            app.lightboxPanY = 0.0f;
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wParam == VK_LEFT || wParam == VK_RIGHT ||
                   wParam == VK_UP || wParam == VK_DOWN) {
            float step = dpi(app, 60.0f);
            if (wParam == VK_LEFT) app.lightboxPanX += step;
            if (wParam == VK_RIGHT) app.lightboxPanX -= step;
            if (wParam == VK_UP) app.lightboxPanY += step;
            if (wParam == VK_DOWN) app.lightboxPanY -= step;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return true;
    }

    // Annotation note editor owns the keyboard while open (#126)
    if (app.annotEditorOpen && !app.editMode) {
        annotationEditorKeyDown(app, hwnd, wParam, ctrl);
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;
    }

    // Create-missing-reference dialog owns the keyboard while open
    if (app.createRefPending) {
        if (wParam == 'Y' || wParam == VK_RETURN) {
            app.swallowCharsUntil = std::chrono::steady_clock::now() +
                                    std::chrono::milliseconds(150);
            createRefAction(app, hwnd, 1);
        } else if (wParam == 'N' || wParam == VK_ESCAPE) {
            app.swallowCharsUntil = std::chrono::steady_clock::now() +
                                    std::chrono::milliseconds(150);
            createRefAction(app, hwnd, 2);
        }
        return false;
    }

    // Print preview captures the whole keyboard while open
    if (app.showPrintPreview) {
        switch (wParam) {
            case VK_ESCAPE:
                closePrintPreview(app, hwnd);
                break;
            case VK_RETURN:
                printPreviewConfirm(app, hwnd);
                break;
            case 'P':  // a second Ctrl+P also proceeds to the dialog
                if (ctrl) printPreviewConfirm(app, hwnd);
                break;
            case VK_NEXT: case VK_DOWN: case VK_RIGHT: case VK_SPACE: case 'J':
                printPreviewSetPage(app, app.printPreviewPage + 1);
                break;
            case VK_PRIOR: case VK_UP: case VK_LEFT: case 'K':
                printPreviewSetPage(app, app.printPreviewPage - 1);
                break;
            case VK_HOME:
                printPreviewSetPage(app, 0);
                break;
            case VK_END:
                printPreviewSetPage(app, (int)app.printPreviewBounds.size() - 2);
                break;
        }
        return false;
    }

    if (!app.confirmExitPending && app.showContextMenu) {
        if (wParam == VK_ESCAPE || wParam == VK_F10) {
            closeContextMenu(app);
        } else if (wParam == VK_DOWN || wParam == VK_UP ||
                   wParam == VK_HOME || wParam == VK_END) {
            int current = (wParam == VK_HOME || wParam == VK_END)
                              ? -1 : app.hoveredContextMenuItem;
            app.contextMenuKeyboard = true;
            app.hoveredContextMenuItem = nextContextMenuItem(
                app, current, (wParam == VK_UP || wParam == VK_END) ? -1 : 1);
        } else if (wParam == VK_RETURN || wParam == VK_SPACE) {
            int item = app.hoveredContextMenuItem;
            closeContextMenu(app);
            app.swallowCharsUntil = std::chrono::steady_clock::now() +
                                    std::chrono::milliseconds(150);
            if (contextMenuItemEnabled(app, item)) invokeContextMenuAction(app, hwnd, item);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;
    }
    // An open text menu (Live's, or a sheet card's) takes every key
    if (!app.confirmExitPending &&
        (liveMenuKey(app, hwnd, wParam) || (sheetActive(app) && sheetTextMenuKey(app, hwnd, wParam)))) {
        return true;
    }
    // The menu key and Shift+F10 open Live's menu under the caret (the menu
    // key's release, which would ask for it again, is the window's to drop)
    if ((wParam == VK_APPS || (wParam == VK_F10 && (GetKeyState(VK_SHIFT) & 0x8000))) && editorLiveOn(app) &&
        !app.confirmExitPending && !app.showSettings && !app.showHelp && !app.showThemeChooser && !app.showThemeEditor &&
        !app.showShortcutEditor) {
        liveContextMenu(app, hwnd, 0, 0, true);
        return true;
    }
    // Shortcut editor: an armed row captures the next key; Esc cancels
    // the capture, then closes back to settings
    if (app.showShortcutEditor) {
        if (wParam == VK_ESCAPE) {
            if (app.shortcutEditorRow >= 0) {
                app.shortcutEditorRow = -1;
            } else {
                app.showShortcutEditor = false;
                app.showSettings = true;
                app.settingsAnimation = 0;
            }
        } else if (app.shortcutEditorRow >= 0) {
            unsigned key = 0;
            if (wParam == VK_TAB || wParam == VK_SPACE ||
                (wParam >= VK_F1 && wParam <= VK_F12) ||
                (wParam >= 'A' && wParam <= 'Z') ||
                (wParam >= '0' && wParam <= '9')) {
                key = (unsigned)wParam;
            }
            if (key) shortcutAssign(app, {(unsigned)key, false});
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;
    }
    // Theme editor: Esc returns to settings; text arrives via WM_CHAR
    if (app.showThemeEditor) {
        if (wParam == VK_ESCAPE) closeThemeEditor(app, true);
        return false;
    }
    // Settings overlay captures the keyboard while open
    if (app.showSettings) {
        if (wParam == VK_ESCAPE && (app.frontmatterMenu >= 0 || app.frontmatterDrag >= 0)) {
            app.frontmatterMenu = app.frontmatterDrag = app.frontmatterDrop = -1;
            if (GetCapture() == hwnd) ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            return false;
        }
        if (wParam == VK_ESCAPE || (ctrl && wParam == VK_OEM_COMMA)) {
            closeSettings(app, hwnd);
        }
        return false;
    }

    if (app.showHelp || app.showThemeChooser) {
        if (wParam == VK_ESCAPE ||
            (!ctrl && app.showHelp && keyBindingMatches(app.keymap[KA_HELP], (unsigned)wParam, false)) ||
            (!ctrl && app.showThemeChooser && keyBindingMatches(app.keymap[KA_THEME], (unsigned)wParam, false))) {
            closeThemeChooser(app);
            app.showHelp = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return true;
        } else if (app.showHelp) {
            float step = dpi(app, 60.0f);
            if (wParam == VK_NEXT || wParam == VK_PRIOR) step = app.helpVisibleHeight;
            if (wParam == VK_DOWN || wParam == VK_NEXT) app.helpScroll += step;
            if (wParam == VK_UP || wParam == VK_PRIOR) app.helpScroll -= step;
            app.helpScroll = std::max(0.0f, std::min(app.helpScroll,
                app.helpContentHeight - app.helpVisibleHeight));
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;  // punctuation Help bindings still need WM_CHAR
    }
    if (appMenuAvailable(app)) {
        if (wParam == VK_F10) {
            toggleApplicationMenu(app, hwnd, true);
            return false;
        }
        if (ctrl && wParam == 'O') {
            openFileDialog(app, hwnd);
            return false;
        }
        if (ctrl && wParam == VK_OEM_COMMA) {
            closeSearchIfOpen(app);
            app.showSettings = true;
            app.settingsAnimation = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
            return false;
        }
    }

    // Tab shortcuts work everywhere except modal capture states: Ctrl+Tab
    // cycles, Ctrl+W closes, Ctrl+T opens the browser into a new tab,
    // Ctrl+1..9 jumps (a dirty editor parks its buffer in the tab)
    if (ctrl && !app.confirmExitPending && !folderInputActive(app)) {
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (wParam == VK_TAB) {
            tabCycle(app, hwnd, shift ? -1 : 1);
            return false;
        }
        // Ctrl+PgDn and Ctrl+PgUp: the next and the previous tab, as in a
        // browser (#334). With one tab the keys are left as they were
        if ((wParam == VK_NEXT || wParam == VK_PRIOR) && !shift && app.tabs.size() > 1) {
            tabCycle(app, hwnd, wParam == VK_NEXT ? 1 : -1);
            return true;
        }
        if (wParam == 'W' && !app.editMode) {
            // In edit mode Ctrl+W keeps its documented word-wrap toggle
            tabCloseIndex(app, hwnd, app.activeTab);
            return false;
        }
        if (wParam == VK_F4) {
            // Ctrl+F4 closes the tab in BOTH modes - the reachable close
            // while editing, where Ctrl+W means word wrap (#181)
            tabCloseIndex(app, hwnd, app.activeTab);
            return false;
        }
        if (wParam == 'T') {
            // New tab = the start page (browser-style new-tab page); its
            // Open/Browse/recents land in this tab. The old open-into-a-
            // new-tab browser flow lives on as Ctrl+click in the browser.
            // With Shift, the tab closed last comes back
            if (shift) {
                tabReopenClosed(app, hwnd);
            } else {
                tabOpenStartPage(app, hwnd);
            }
            return false;
        }
        if (wParam >= '1' && wParam <= '9' && app.tabs.size() > 1) {
            int index = (int)(wParam - '1');
            if (index < (int)app.tabs.size()) tabActivate(app, hwnd, index);
            return false;
        }
    }
    if (app.showTabSwitcher && wParam == VK_ESCAPE) {
        app.showTabSwitcher = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;
    }
    // Esc aborts a tab drag in flight (ghost vanishes, tab snaps home)
    if (app.tabDragIndex >= 0 && wParam == VK_ESCAPE) {
        tabDragCancel(app, hwnd);
        return false;
    }
    // An open tab menu takes Esc before anything else (edit mode too —
    // the strip stays interactive while editing)
    if (app.showTabMenu && wParam == VK_ESCAPE) {
        closeTabMenu(app);
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;
    }

    // A sheet's keys: its text box, the arrow-key walk, the mind-map keys
    // and its commands; what it leaves goes on to the window's keys
    if (sheetActive(app) && !app.confirmExitPending && !folderInputActive(app)) {
        bool handled = false;
        bool consumed = sheetKeyDown(app, hwnd, wParam, handled);
        if (handled) return consumed;
    }

    // Function-key Help remains available while editing. Printable custom
    // bindings stay with the text editor, as do Tab and Space.
    if (app.editMode && !app.confirmExitPending && !ctrl &&
        wParam >= VK_F1 && wParam <= VK_F12 &&
        keyBindingMatches(app.keymap[KA_HELP], (unsigned)wParam, false)) {
        app.showHelp = true;
        app.helpAnimation = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }

    // Ctrl+Shift+F: the search bar with every match listed beside the page
    // (#246). The editor has no side panels, and the chord never stands in
    // for Ctrl+F (#235).
    bool shiftDown = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (ctrl && shiftDown && wParam == 'F' && !app.editMode &&
        !app.confirmExitPending) {
        openSearchPanel(app);
        return true;
    }
    // F3 and Shift+F3: the next and the previous match (#335), from the
    // bar or from the text beside it. With the bar closed F3 opens it on
    // the word searched last. A command bound to F3 keeps the key
    if (wParam == VK_F3 && !ctrl && !app.confirmExitPending &&
        translateActionKey(app.keymap, VK_F3, false) == VK_F3 &&
        !(app.editMode && !shiftDown && !(app.showSearch && app.searchActive) &&
          timestampKey(app.keymap, VK_F3))) {
        searchInputRepeat(app, hwnd, shiftDown);
        return true;
    }
    // Focus transitions precede cell keyboard capture, including Ctrl+H (#223).
    if (ctrl && !shiftDown && (wParam == 'F' || wParam == 'H') &&
        !app.confirmExitPending) {
        if (app.readOnly && wParam == 'H') return true;
        openSearchInput(app, wParam == 'H');
        return true;
    }
    if (app.showSearch && app.searchActive) {
        if (ctrl && wParam == 'S' && app.editMode) {
            if (GetKeyState(VK_SHIFT) & 0x8000) saveEditorFileAs(app, hwnd);
            else saveEditorFile(app, hwnd);
            return true;
        }
        return searchInputKeyDown(app, hwnd, wParam);
    }

    // Edit mode: Ctrl+C with preview pane selection should copy from preview
    if (app.editMode) {
        // An open table cell editor owns the keyboard (#148)
        if (tableEditKeyDown(app, hwnd, wParam)) return false;
        if (ctrl && (wParam == 'C' || wParam == VK_INSERT) && app.hasSelection &&
            app.selAnchor != app.selFocus) {
            bool held = false;
            if (!copySelectionRange(app, hwnd,
                                    std::min(app.selAnchor, app.selFocus),
                                    std::max(app.selAnchor, app.selFocus), &held)) {
                if (held) signalClipboardBusy(app);
                return false;
            }
            signalPushKey(app, SIG_INFO, SIGI_COPY, "toast.copied");
            app.hasSelection = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return false;
        }
        // Live: the page takes the keys it types with (live_editor.h)
        if (editorLiveOn(app)) {
            bool consumed = false;
            if (liveKeyDown(app, hwnd, wParam, consumed)) return consumed;
        }
        // The source's citation list takes its keys first: Enter puts a
        // key in, and no new line follows
        if (!app.confirmExitPending && editorCompletionKeyDown(app, hwnd, wParam)) return true;
        const bool wasReading=app.editorReadingPreview;
        // A key the unsaved-changes dialog takes types nothing after it:
        // Keep mine leaves the editor open under it (#311)
        const bool asking = app.confirmExitPending;
        handleEditorKeyDown(app, hwnd, wParam);
        editorCompletionFollow(app, false);
        // Save As runs a modal loop: Ctrl may already be released when it
        // returns. Do not translate its original S into newly typed text (#206).
        return asking || (ctrl && wParam == 'S') || (wasReading && !app.editorReadingPreview);
    }

    // Folder browser path/name input captures the keyboard while active
    // (printable characters arrive separately via WM_CHAR)
    if (folderInputActive(app)) {
        if ((ctrl && wParam == 'V') ||
            clipboardKeyLetter(static_cast<unsigned>(wParam), ctrl, (GetKeyState(VK_SHIFT) & 0x8000) != 0) == 'V') {
            std::wstring pasted = clipboardLine(hwnd);
            if (!pasted.empty()) {
                if (app.folderBrowserInputSelectAll) {
                    app.folderBrowserInput.clear();
                    app.folderBrowserInputSelectAll = false;
                }
                app.folderBrowserInput += pasted;
                app.folderBrowserInputError = false;
                resetCursorBlink(app);
            }
        } else if (ctrl && wParam == 'A') {
            if (!app.folderBrowserInput.empty()) app.folderBrowserInputSelectAll = true;
        } else if (!ctrl) {
            switch (wParam) {
                case VK_ESCAPE:
                    closeFolderBrowserInput(app);
                    break;
                case VK_RETURN:
                    if (app.folderBrowserEditingPath) commitFolderBrowserPath(app);
                    else commitFolderBrowserNaming(app);
                    break;
                case VK_BACK:
                    if (app.folderBrowserInputSelectAll) {
                        app.folderBrowserInput.clear();
                        app.folderBrowserInputSelectAll = false;
                    } else if (!app.folderBrowserInput.empty()) {
                        app.folderBrowserInput.pop_back();
                    }
                    app.folderBrowserInputError = false;
                    resetCursorBlink(app);
                    break;
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return false;
    }

    if (ctrl) {
        switch (wParam) {
            case 'B':
                if (!shiftDown && !app.confirmExitPending && !app.currentFile.empty()) {
                    toggleCurrentFolder(app, hwnd);
                    return true;
                }
                break;
            case 'E':
                // Ctrl+E edits, as E does; in Live the same key reads (#308)
                if (!app.showSearch && (!app.showFolderBrowser || app.browserPinned) &&
                    (!app.showToc || app.tocPinned)) {
                    enterEditMode(app);
                    return true;
                }
                break;
            case 'P':
                // Print preview (edit mode handles its own Ctrl+P in the
                // editor path)
                openPrintPreview(app, hwnd);
                break;
            case 'S':
                // Ctrl+Shift+S: save the viewed file under a new name and
                // continue there (#121); plain Ctrl+S stays a no-op in the
                // viewer — there is nothing edited to save
                if (GetKeyState(VK_SHIFT) & 0x8000) {
                    saveFileAs(app, hwnd);
                }
                break;
            case 'N':
                if (app.readOnly) return true;
                // Quick note, Notepad model: Ctrl+N stays in this window
                // (the launcher or an empty tab is taken over in place, a
                // document gets a fresh note tab); Ctrl+Shift+N spawns a
                // separate window
                if (GetKeyState(VK_SHIFT) & 0x8000) {
                    launchQuickNoteWindow();
                } else if (app.currentFile.empty()) {
                    // The keystroke's WM_CHAR must not type into the
                    // editor the takeover just opened
                    app.swallowCharsUntil =
                        std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(150);
                    tabsInit(app);
                    enterQuickNoteMode(app);
                    app.tabs[app.activeTab].title = tr(app, "title.untitled");
                    updateWindowTitle(app);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    app.swallowCharsUntil =
                        std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(150);
                    tabOpenQuickNote(app, hwnd);
                }
                break;
            case 'A': {
                // Select All - the whole docText range
                if (app.root) {
                    // docText only exists for laid-out content — finish first
                    ensureLayoutComplete(app);
                    app.selAnchor = 0;
                    app.selFocus = app.docText.size();
                    app.hasSelection = true;
                }
                break;
            }
            case VK_INSERT:  // Ctrl+Insert copies as Ctrl+C does (#320)
            case 'C': {
                // Copy - copy selected text or all text if select all was used
                bool copied = false, held = false;
                if (app.hasSelection && app.selAnchor != app.selFocus) {
                    copied = copySelectionRange(
                        app, hwnd, std::min(app.selAnchor, app.selFocus),
                        std::max(app.selAnchor, app.selFocus), &held);
                    // A copy the clipboard refused keeps its selection
                    if (copied) app.hasSelection = false;
                } else if (app.root) {
                    // With no selection, copy the rendered page, including
                    // list numbers, just as Ctrl+A then Ctrl+C does (#350).
                    ensureLayoutComplete(app);
                    copied = copyToClipboard(hwnd, clipboardTextForRange(app, 0, app.docText.size()), &held);
                }
                // "Copied!" only for what reached the clipboard
                if (copied) {
                    signalPushKey(app, SIG_INFO, SIGI_COPY, "toast.copied");
                } else if (held) {
                    signalClipboardBusy(app);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            }
            case VK_OEM_COMMA:
                // Ctrl+, opens settings (viewer mode)
                if (!app.editMode) {
                    closeSearchIfOpen(app);
                    app.showSettings = !app.showSettings;
                    app.settingsAnimation = 0;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                break;
        }
    } else {
        // TOC filter: printable keys narrow the heading list via WM_CHAR,
        // Backspace edits, Enter jumps to the first match. A pinned panel
        // hands the keyboard back to the document (#156).
        if (app.showToc && !app.editMode && !app.tocPinned) {
            if (wParam == VK_BACK) {
                if (!app.tocFilter.empty()) app.tocFilter.pop_back();
                InvalidateRect(hwnd, nullptr, FALSE);
                return false;
            }
            if (wParam == VK_RETURN) {
                std::wstring needle = toLower(app.tocFilter);
                for (size_t i = 0; i < app.headings.size(); i++) {
                    const auto& heading = app.headings[i];
                    if (needle.empty() ||
                        toLower(heading.text).find(needle) !=
                            std::wstring::npos) {
                        jumpFromContents(app, i);
                        break;
                    }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return false;
            }
            if ((wParam >= 'A' && wParam <= 'Z') ||
                (wParam >= '0' && wParam <= '9') || wParam == VK_SPACE) {
                return false;  // swallowed here; WM_CHAR feeds the filter
            }
        }

        // Start page: Ctrl+O opens the picker, 1..5 the recent files, and
        // the newfile key does what its button chip promises: a new
        // document in place (elsewhere it opens the naming-row flow).
        // B and ? keep their keymapped meanings, which the page reuses.
        if (startPageActive(app)) {
            if (ctrl && wParam == 'O') {
                startPageInvoke(app, hwnd, 1);
                return false;
            }
            if (!ctrl && keyBindingMatches(app.keymap[KA_NEWFILE], (unsigned)wParam, false)) {
                startPageInvoke(app, hwnd, 2);
                return false;
            }
            // S makes a sheet, as New sheet's chip says; the key is spent,
            // so no S reaches the sheet that opens
            if (!ctrl && wParam == 'S') {
                startPageInvoke(app, hwnd, 6);
                return true;
            }
            if (!ctrl && wParam >= '1' && wParam <= '5' &&
                (int)(wParam - '1') < (int)app.startPageRecents.size()) {
                startPageInvoke(app, hwnd, 10 + (int)(wParam - '1'));
                return false;
            }
        }

        wParam = translateActionKey(app.keymap, (unsigned)wParam, false);
        switch (wParam) {
            case ':':
            case '?':
                if (!app.showSearch &&
                    (!app.showFolderBrowser || app.browserPinned) &&
                    (!app.showToc || app.tocPinned)) {
                    if (wParam == ':') enterEditMode(app);
                    else {
                        app.showHelp = true;
                        app.helpAnimation = 0;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    // The message loop skips TranslateMessage for this
                    // keystroke, so E cannot become the first edit (#195).
                    return true;
                }
                break;
            case VK_ESCAPE:
                // Priority: ContextMenu > Help > Search > FolderBrowser > TOC > Theme chooser > Quit
                if (app.showContextMenu) {
                    app.showContextMenu = false;
                    app.contextMenuAnimation = 0;
                } else if (app.showHelp) {
                    app.showHelp = false;
                    app.helpAnimation = 0;
                } else if (app.showSearch) {
                    closeSearchInput(app);
                } else if (app.showFolderBrowser) {
                    app.folderPreview = {};
                    app.showFolderBrowser = false;
                    app.folderBrowserAnimation = 0;
                } else if (app.showToc) {
                    if (!app.tocFilter.empty()) {
                        app.tocFilter.clear();  // first Esc clears the filter
                    } else {
                        app.showToc = false;
                        app.tocAnimation = 0;
                    }
                } else if (app.showThemeChooser) {
                    closeThemeChooser(app);
                } else if (app.zenMode) {
                    toggleZenMode(app, hwnd);
                } else if (app.escapeToExit) {
                    // Through WM_CLOSE: unsaved tabs ask or become drafts
                    // (#252), and the session is saved
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);
                }
                break;
            case VK_F11:
                toggleZenMode(app, hwnd);
                break;
            case 'Q':
                // Pinned panels are part of the layout: Q still quits
                // through them (an unpinned panel's filter already
                // swallowed the key before this switch)
                if (!app.showThemeChooser && !app.showSearch &&
                    (!app.showFolderBrowser || app.browserPinned) &&
                    (!app.showToc || app.tocPinned)) {
                    PostMessageW(hwnd, WM_CLOSE, 0, 0);  // like Esc above (#252)
                }
                break;
            case 'N':
                // New file: folder browser with the naming row active (#74)
                if (!app.showSearch && !app.showThemeChooser) {
                    startNewFileFlow(app, hwnd);
                }
                break;
            case 'B':
                // B to toggle folder browser - an open TOC no longer
                // blocks it; an unpinned TOC swallows B as filter input
                // before this switch anyway
                if (!app.showSearch && !app.showThemeChooser) {
                    app.folderPreview = {};
                    app.showFolderBrowser = !app.showFolderBrowser;
                    closeFolderBrowserInput(app);
                    if (app.showFolderBrowser) {
                        app.folderBrowserAnimation = 0;
                        // Initialize to directory of current file, or the launch folder
                        if (!app.currentFile.empty()) {
                            app.folderBrowserPath = getDirectoryFromFile(app.currentFile);
                        } else {
                            app.folderBrowserPath = launchDirectory();
                        }
                        populateFolderItems(app);
                        if (app.browserFocusPath) {
                            // #81: open with the path box active and
                            // selected, so paste + Enter jumps anywhere
                            app.folderBrowserEditingPath = true;
                            app.folderBrowserInput = app.folderBrowserPath;
                            app.folderBrowserInputSelectAll = true;
                            app.folderBrowserInputError = false;
                            app.folderInputJustOpened = true;
                            updateBlinkTimer(app);
                            resetCursorBlink(app);
                        }
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                break;
            case VK_TAB:
                // The browser no longer blocks the TOC: both panels can
                // be up (and pinned) together (#156)
                if (!app.showSearch && !app.showThemeChooser) {
                    app.showToc = !app.showToc;
                    app.tocFilter.clear();
                    if (app.showToc) {
                        ensureLayoutComplete(app);  // headings list is built during layout
                        app.tocAnimation = 0;
                        app.tocScroll = 0;
                        app.hoveredTocIndex = -1;
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                break;
            case 'T':
                if (!app.showSearch) {
                    if (app.showThemeChooser) closeThemeChooser(app);
                    else openThemeChooser(app);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            case 'A':
                // Annotate the current selection (#126); pinned panels
                // pass the key through like the rest (#185)
                if (!app.showSearch && !app.showThemeChooser &&
                    (!app.showToc || app.tocPinned) &&
                    (!app.showFolderBrowser || app.browserPinned)) {
                    annotationBeginCreate(app);
                    // The keystroke that opened the editor must not leak
                    // its character into the note box (#161)
                    if (app.annotEditorOpen) {
                        app.swallowCharsUntil =
                            std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(150);
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                break;
            case 'F':
                if (!app.showThemeChooser) {
                    openSearchInput(app);
                    return true;
                }
                break;
            case VK_UP:
            case 'K':
                if (!app.showSearch) {
                    app.targetScrollY -= dpi(app, 50.0f);
                }
                break;
            case VK_LEFT:
                // Horizontal scroll for over-wide content (#77): render
                // clamps against contentWidth, so this is a no-op when
                // everything fits the window
                if (!app.showSearch) {
                    app.targetScrollX = std::max(0.0f, app.targetScrollX - dpi(app, 60.0f));
                    app.scrollX = app.targetScrollX;
                }
                break;
            case VK_RIGHT:
                if (!app.showSearch) {
                    app.targetScrollX += dpi(app, 60.0f);
                    app.scrollX = app.targetScrollX;
                }
                break;
            case VK_DOWN:
            case 'J':
                if (!app.showSearch) {
                    app.targetScrollY += dpi(app, 50.0f);
                }
                break;
            case VK_PRIOR: // Page Up
                app.targetScrollY -= pageSize;
                break;
            case VK_NEXT: // Page Down
            case VK_SPACE:
                if (!app.showSearch) {
                    app.targetScrollY += pageSize;
                }
                break;
            case VK_HOME:
                app.targetScrollY = 0;
                break;
            case VK_END:
                // Jump-to-bottom needs the final content height
                ensureLayoutComplete(app);
                maxScroll = std::max(0.0f, app.contentHeight - app.height);
                app.targetScrollY = maxScroll;
                break;
            case 'S':
                if (!app.showSearch) {
                    app.showStats = !app.showStats;
                }
                break;
        }
    }

    app.targetScrollY = std::max(0.0f, std::min(app.targetScrollY, maxScroll));
    app.scrollY = app.targetScrollY;
    InvalidateRect(hwnd, nullptr, FALSE);
    return false;
}

void handleCharInput(App& app, HWND hwnd, WPARAM wParam) {
    // The Enter that confirmed the create-reference dialog must not leak
    // a newline into the editor it just opened
    if (std::chrono::steady_clock::now() < app.swallowCharsUntil) return;

    // The go-to-line prompt takes its digits, and swallows the rest (#276)
    if (app.gotoLineOpen) {
        gotoLineChar(app, (wchar_t)wParam);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    if (app.showThemeChooser) return;

    // A sheet's text box types what the keys did not take
    if (sheetActive(app) && !folderInputActive(app) && !app.showSettings && !app.showThemeEditor && !app.showHelp &&
        sheetCharInput(app, hwnd, (wchar_t)wParam)) {
        return;
    }

    // Annotation note editor takes all typing (#126)
    if (app.annotEditorOpen && !app.editMode) {
        annotationEditorChar(app, wParam);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Print preview: all shortcuts are handled as key-downs
    if (app.showPrintPreview) return;

    // Shortcut editor: punctuation bindings arrive here (their virtual
    // keys are layout-dependent); letters/digits were taken on keydown
    if (app.showShortcutEditor) {
        wchar_t ch = (wchar_t)wParam;
        if (app.shortcutEditorRow >= 0 && ch > 32 && ch < 127 &&
            !iswalnum(ch)) {
            shortcutAssign(app, {(unsigned)ch, true});
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;  // the editor swallows all other typing
    }

    // Theme editor: route typing into the focused field
    if (app.showThemeEditor) {
        wchar_t ch = (wchar_t)wParam;
        int f = app.themeEditorField;
        if (f == 14) {  // name
            if (ch == 8) {
                if (!app.themeEditorName.empty()) app.themeEditorName.pop_back();
            } else if (ch >= 32 && ch != 127 && app.themeEditorName.size() < 24) {
                app.themeEditorName += ch;
            }
        } else if (f >= 0 && f < 14) {  // hex fields
            std::wstring& hex = app.themeEditorHex[f];
            if (ch == 8) {
                if (!hex.empty()) hex.pop_back();
            } else if (iswxdigit(ch) && hex.size() < 6) {
                hex += towupper(ch);
            }
            D2D1_COLOR_F parsed;
            if (hexToColorW(hex, parsed)) {
                if (f < 6) *themeEditorSlot(app, f) = parsed;
                else themeEditorOverride(app, f) = parsed;
            } else if (f >= 6 && hex.empty()) {
                themeEditorOverride(app, f).reset();
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    if (app.showContextMenu || app.showSettings) return;
    if (app.showHelp) {
        if (translateActionKey(app.keymap, (unsigned)wParam, true) == '?') {
            app.showHelp = false;
            app.helpAnimation = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }

    // Edit mode: ':' enters edit mode, otherwise route to editor
    if (app.editMode) {
        // An open table cell editor takes the typing (#148)
        if (app.editorReadingPreview && keyBindingMatches(app.keymap[KA_EDIT],static_cast<unsigned>(wParam),true)) {
            setEditorReadingPreview(app,false);
            return;
        }
        if (tableEditChar(app, (wchar_t)wParam)) return;
        if (editorLiveOn(app) && !app.confirmExitPending && !(app.showSearch && app.searchActive)) {
            // Enter, Tab and Backspace were keys; Ctrl and a letter type nothing
            if (wParam >= 0x20 && wParam != 0x7F) liveCharInput(app, hwnd, (wchar_t)wParam);
            return;
        }
        handleEditorCharInput(app, hwnd, wParam);
        editorCompletionFollow(app, true);  // a key typed after an @ opens the citation list
        return;
    }

    if (folderInputActive(app)) {
        if (app.folderInputJustOpened) {
            // The keystroke that opened this input must not type into it
            app.folderInputJustOpened = false;
            return;
        }
        wchar_t ch = (wchar_t)wParam;
        if (ch >= 32 && ch != 127) {
            if (app.folderBrowserInputSelectAll) {
                app.folderBrowserInput.clear();
                app.folderBrowserInputSelectAll = false;
            }
            app.folderBrowserInput += ch;
            app.folderBrowserInputError = false;
            resetCursorBlink(app);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }

    // TOC filter: typing narrows the heading list (a pinned panel leaves
    // the keyboard with the document, #156)
    if (app.showToc && !app.showSearch && !app.tocPinned) {
        wchar_t ch = (wchar_t)wParam;
        if (ch >= 0x20 && ch != 127) {
            app.tocFilter += ch;
            app.tocScroll = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return;
    }

    // ':' to enter edit mode, '?' to toggle help — when no overlay is
    // active. Pinned panels are layout, not overlays: commands still
    // reach the document through them (#185)
    if (!app.showSearch &&
        (!app.showFolderBrowser || app.browserPinned) &&
        (!app.showToc || app.tocPinned) && !app.showThemeChooser) {
        // Chinese IME full-width forms count as their ASCII keys, so the
        // shortcuts work without switching input modes (#85)
        WPARAM key = wParam;
        if (key == 0xFF1A) key = L':';  // ：
        if (key == 0xFF1F) key = L'?';  // ？
        wchar_t ch = (wchar_t)translateActionKey(app.keymap, (unsigned)key, true);
        if (ch == L':' && !app.showHelp) {
            enterEditMode(app);
            return;
        }
        if (ch == L'?') {
            app.showHelp = !app.showHelp;
            if (app.showHelp) {
                app.helpAnimation = 0;
            }
            InvalidateRect(app.hwnd, nullptr, FALSE);
            return;
        }
        if (ch == L'F' && !app.showHelp && !app.editMode) {
            // A punctuation search binding (vim '/') resolved here
            openSearchInput(app);
            return;
        }
    }

    if (app.showSearch && app.searchActive) {
        searchInputChar(app, hwnd, static_cast<wchar_t>(wParam));
    }
}

void handleDropFiles(App& app, HWND hwnd, WPARAM wParam) {
    // Dropped files open into tabs (the first one activates); a single
    // drop on a single-document window is where the tab strip first appears
    HDROP hDrop = (HDROP)wParam;
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    // Onto a sheet, files become cards where they land
    if (sheetActive(app)) {
        POINT at{};
        DragQueryPoint(hDrop, &at);
        std::vector<std::wstring> files;
        for (UINT i = 0; i < count && i < 200; i++) {
            wchar_t path[MAX_PATH * 4];
            if (DragQueryFileW(hDrop, i, path, (UINT)std::size(path))) files.push_back(path);
        }
        if ((float)at.y >= chromeTopHeight(app) && sheetDropFiles(app, hwnd, files, at.x, at.y)) {
            DragFinish(hDrop);
            return;
        }
    }
    bool activated = false;
    for (UINT i = 0; i < count; i++) {
        wchar_t wpath[MAX_PATH];
        if (!DragQueryFileW(hDrop, i, wpath, MAX_PATH) ||
            !isSupportedDropPath(wpath)) {
            continue;
        }
        int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wpath, -1, nullptr, 0,
                                          nullptr, nullptr);
        std::string filepath(utf8Len - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wpath, -1, &filepath[0], utf8Len,
                            nullptr, nullptr);
        tabOpenPath(app, hwnd, filepath, !activated);
        activated = true;
    }
    if (activated) InvalidateRect(hwnd, nullptr, FALSE);
    DragFinish(hDrop);
}

void handleLinkPeekTimer(App& app, HWND hwnd) {
    KillTimer(hwnd, TIMER_LINK_PEEK);
    if (app.linkPeekUrl.empty() || app.hoveredLink != app.linkPeekUrl) return;
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path target;
    if (app.linkPeekUrl.rfind("fileref-ok:", 0) == 0) {
        const auto path = qmd::splitLinkTarget(app.linkPeekUrl.substr(11)).path;
        if (qmd::fileRefIsExternal(path)) return;  // nothing to render for .pdf
        target = toWide(path);
    } else if (app.linkPeekUrl.rfind("wiki:", 0) == 0 &&
               !app.currentFile.empty()) {
        std::wstring t = toWide(app.linkPeekUrl.substr(5));
        fs::path dir = fs::path(toWide(app.currentFile)).parent_path();
        // Hovering never reaches another computer's share (network_path.h)
        auto found = [&](const fs::path& p) {
            return qmd::mayOpenFromDocument(p.wstring(), dir.wstring()) && fs::exists(p, ec);
        };
        if (found(dir / t)) {
            target = dir / t;
        } else if (found(dir / (t + L".md"))) {
            target = dir / (t + L".md");
        } else if (found(dir / (t + L".markdown"))) {
            target = dir / (t + L".markdown");
        }
    }
    if (target.empty() || !fs::exists(target, ec)) return;

    // Place the panel to the right of the link, never past the right
    // edge; when the link leaves no room there, right-align it instead
    float viewX = documentViewportX(app);
    float chrome = chromeTopHeight(app);
    float rightLimit = viewX + documentViewportWidth(app) - dpi(app, 22.0f);
    float anchorRight =
        app.linkPeekAnchorDoc.right - app.scrollX + viewX + dpi(app, 14.0f);
    float anchorTop = app.linkPeekAnchorDoc.top - app.scrollY;
    float maxW = dpi(app, 520.0f);
    float h = std::min(dpi(app, 460.0f),
                       (float)app.height - chrome - dpi(app, 24.0f));
    float w = rightLimit - anchorRight;
    float px;
    if (w >= dpi(app, 300.0f)) {
        w = std::min(w, maxW);
        px = anchorRight;
    } else {
        w = std::min(maxW, rightLimit - viewX - dpi(app, 22.0f));
        px = rightLimit - w;
    }
    float py = std::max(chrome + dpi(app, 10.0f),
                        std::min(anchorTop - dpi(app, 30.0f),
                                 (float)app.height - h - dpi(app, 12.0f)));
    app.linkPeekPanel = D2D1::RectF(px, py, px + w, py + h);

    float titleH = dpi(app, 22.0f);
    float contentH = h - titleH - 2.0f;
    ID2D1Bitmap* bitmap =
        renderPeekBitmap(app, target.wstring(), w - 2.0f, contentH);
    if (!bitmap) return;
    // The render may have shrunk to the target's real height
    app.linkPeekPanel.bottom = py + titleH + contentH + 2.0f;
    if (app.linkPeekBitmap) app.linkPeekBitmap->Release();
    app.linkPeekBitmap = bitmap;
    app.linkPeekTitle = target.filename().wstring();
    app.linkPeekActive = true;
    InvalidateRect(hwnd, nullptr, FALSE);
}

void reportThemeProblems(App& app) {
    // Once per set of problems: the file timer reads the sheet again only
    // when it changes, and a fixed sheet clears the record
    const std::vector<std::wstring> problems = themeProblems(app.currentThemeIndex);
    std::wstring all;
    for (const auto& problem : problems) all += problem + L"\n";
    if (all == app.themeProblemsShown) return;
    app.themeProblemsShown = all;
    if (problems.empty()) return;
    wchar_t text[160];
    swprintf_s(text, _countof(text), tr(app, "toast.theme_problems"), (int)problems.size());
    signalPush(app, SIG_WARN, SIGI_WARNING, text, problems.front(), all);
}

// The active document's bibliography or style file changed since it was
// last looked at (docs/specs/scholar.md)
static bool scholarFilesChanged(App& app) {
    if (app.currentFile.empty() || !app.root) return false;
    const std::wstring path = toWide(app.currentFile);
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring folder = slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
    bool changed = false;
    for (const auto& file : scholar::followedFiles(app.root, folder)) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data)) continue;
        auto seen = app.scholarFileTimes.emplace(file, data.ftLastWriteTime);
        if (!seen.second && CompareFileTime(&seen.first->second, &data.ftLastWriteTime) != 0) {
            seen.first->second = data.ftLastWriteTime;
            changed = true;
        }
    }
    return changed;
}

void reloadThemesIniIfChanged(App& app, HWND hwnd) {
    // The theme editor holds a theme of its own; its save reads the file first
    if (app.showThemeEditor || !customThemesChangedOnDisk()) return;
    // The old card indices become invalid when themes move or disappear.
    if (app.showThemeChooser) closeThemeChooser(app);
    // Names before the reload: the themes they point into are replaced
    auto nameOf = [](int index) {
        return index >= THEME_COUNT && index < themeCount() ? std::wstring(themeAt(index).name) : std::wstring();
    };
    const std::wstring current = nameOf(app.currentThemeIndex), light = nameOf(app.lightThemeIndex),
                       dark = nameOf(app.darkThemeIndex);
    loadCustomThemes();
    // A user theme by its name again, wherever it moved; one gone from the
    // file gives way to Paper
    auto indexOf = [](const std::wstring& name, int index) {
        if (name.empty()) return index;
        for (int i = THEME_COUNT; i < themeCount(); ++i) {
            if (_wcsicmp(themeAt(i).name, name.c_str()) == 0) return i;
        }
        return 0;
    };
    const int index = indexOf(current, app.currentThemeIndex);
    const int lightIndex = indexOf(light, app.lightThemeIndex), darkIndex = indexOf(dark, app.darkThemeIndex);
    // The chooser's previews follow the themes there are now
    for (auto& pf : app.themePreviewFormats) {
        if (pf.name) { pf.name->Release(); pf.name = nullptr; }
        if (pf.preview) { pf.preview->Release(); pf.preview = nullptr; }
        if (pf.code) { pf.code->Release(); pf.code = nullptr; }
    }
    app.themePreviewFormats.clear();
    const bool moved = index != app.currentThemeIndex || lightIndex != app.lightThemeIndex ||
                       darkIndex != app.darkThemeIndex;
    app.lightThemeIndex = lightIndex;
    app.darkThemeIndex = darkIndex;
    if (!current.empty()) applyTheme(app, index);  // its colours and faces as now written
    if (moved) persistThemeChoice(app);
    app.layoutDirty = true;
    if (hwnd) InvalidateRect(hwnd, nullptr, FALSE);
}

void handleFileWatchTimer(App& app, HWND hwnd) {
    reloadThemesIniIfChanged(app, hwnd);
    // A library saved by Zotero's auto-export, or an edited style, formats
    // the citations again: the editor parses its buffer anew, the reader
    // reads the document again below, keeping its place
    if (scholarFilesChanged(app)) {
        if (app.editMode) editorReparse(app);
        else app.lastFileWriteTime = {};
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    // A folder's tinta.css restyles its documents when it is saved
    if (!app.folderSheetPath.empty()) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (GetFileAttributesExW(app.folderSheetPath.c_str(), GetFileExInfoStandard, &data) &&
            CompareFileTime(&data.ftLastWriteTime, &app.folderSheetTime) != 0) {
            if (app.folderSheetTime.dwLowDateTime || app.folderSheetTime.dwHighDateTime) {
                app.layoutDirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            app.folderSheetTime = data.ftLastWriteTime;
        }
    }
    // A CSS theme follows its file as documents do (docs/specs/theming.md)
    if (themeReloadIfChanged(app.currentThemeIndex)) {
        applyTheme(app, app.currentThemeIndex);
        reportThemeProblems(app);
    } else if (app.themeProblemsIndex != app.currentThemeIndex) {
        app.themeProblemsIndex = app.currentThemeIndex;
        reportThemeProblems(app);
    }
    // Refresh the deleted-on-disk flags driving the red-grey tab dots
    // (runs even when the active document is untitled or being edited)
    bool missingChanged = false;
    for (auto& tab : app.tabs) {
        const std::string& path =
            (&tab == &app.tabs[app.activeTab]) ? app.currentFile : tab.path;
        bool missing =
            !path.empty() &&
            GetFileAttributesW(toWide(path).c_str()) == INVALID_FILE_ATTRIBUTES;
        if (missing != tab.fileMissing) {
            tab.fileMissing = missing;
            missingChanged = true;
        }
    }
    if (missingChanged) InvalidateRect(hwnd, nullptr, FALSE);

    // External edits to a file that has unsaved changes in some tab surface
    // immediately: jump to that tab and ask, Reload (the disk version, one
    // Ctrl+Z from yours) or Keep mine (#311)
    if (!app.confirmExitPending) {
        for (size_t i = 0; i < app.tabs.size(); i++) {
            bool isActive = (int)i == app.activeTab;
            bool dirty = isActive
                             ? app.unsavedNow()
                             : (app.tabs[i].editMode && app.tabs[i].editorDirty);
            const std::string& path =
                isActive ? app.currentFile : app.tabs[i].path;
            if (!dirty || path.empty()) continue;
            HANDLE fileHandle = CreateFileW(
                toWide(path).c_str(), GENERIC_READ,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                nullptr);
            if (fileHandle == INVALID_HANDLE_VALUE) continue;
            FILETIME current{};
            GetFileTime(fileHandle, nullptr, nullptr, &current);
            CloseHandle(fileHandle);
            FILETIME& stored =
                isActive ? app.lastFileWriteTime : app.tabs[i].lastWrite;
            if (CompareFileTime(&current, &stored) != 0) {
                if (!isActive && CompareFileTime(&current, &app.tabs[i].failedActivationWrite) == 0) continue;
                // The prompt asks over the document, not over a print preview of it
                if (app.showPrintPreview) closePrintPreview(app, hwnd);
                if (!isActive) {
                    if (!tabActivate(app, hwnd, (int)i)) {
                        app.tabs[i].failedActivationWrite = current;
                        signalPushKey(app, SIG_ERROR, SIGI_FILE, "toast.file_open_failed",
                                      app.tabs[i].title, toWide(path));
                        continue;
                    }
                }
                stored = app.lastFileWriteTime = current;  // only the active document owns the prompt
                app.confirmExitPending = true;
                app.confirmExitExternal = true;
                app.confirmExitOpenedAt = std::chrono::steady_clock::now();
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            }
        }
    }

    if (app.currentFile.empty() || !app.fileWatchEnabled) return;
    if (app.editMode && (app.editorDirty || app.confirmExitPending)) return;

    std::wstring widePath = toWide(app.currentFile);
    HANDLE h = CreateFileW(widePath.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        FILETIME ft;
        GetFileTime(h, nullptr, nullptr, &ft);
        CloseHandle(h);
        if (CompareFileTime(&ft, &app.lastFileWriteTime) != 0 && app.editMode) {
            // An editor with nothing unsaved, Source or Live, takes the new
            // text as the reader does, the caret where it was; Ctrl+Z
            // takes it back (#311)
            app.lastFileWriteTime = ft;
            if (editorReloadFromDisk(app, hwnd) && !app.tabs.empty() && app.activeTab >= 0 &&
                app.activeTab < (int)app.tabs.size()) {
                signalHint(app, SIGI_FILE, std::wstring(tr(app, "toast.reloaded")) + L" \x2014 ",
                           app.tabs[app.activeTab].title);
            }
            return;
        }
        if (CompareFileTime(&ft, &app.lastFileWriteTime) != 0) {
            app.lastFileWriteTime = ft;
            // Reload file
            std::ifstream file(widePath);
            if (file) {
                std::stringstream buffer;
                buffer << file.rdbuf();
                auto result = parseDocument(app.parser, buffer.str(), app.currentFile);
                if (result.success) {
                    float savedScroll = app.scrollY;
                    float savedTargetScroll = app.targetScrollY;
                    app.root = result.root;
                    app.parseTimeUs = result.parseTimeUs;
                    app.layoutDirty = true;
                    app.scrollY = savedScroll;
                    app.targetScrollY = savedTargetScroll;
                    // Annotations re-derive from the fresh source (#126)
                    app.sourceText = buffer.str();
                    for (const auto& e : app.root->children)
                        if (e->type == ElementType::Properties) observeFrontmatter(app, e->properties);
                    annotationsParseSource(app);
                    // An open search follows the new text, keeping its
                    // place, and the results panel lists it afresh (#246)
                    if (app.showSearch && !app.editMode && !app.searchQuery.empty()) {
                        int current = app.searchCurrentIndex;
                        performSearch(app);
                        if (current < (int)app.searchMatches.size()) {
                            app.searchCurrentIndex = current;
                        }
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
        }
    }
}

// Tabbed interface (design doc t3): Win11 Notepad-style tabs in a custom
// title bar. The strip is the caption -- the active tab lifts to the
// document surface with an accent underline, unsaved buffers show a dot,
// a chevron opens the open-files switcher when the strip is crowded.

#include "ui_paint.h"
#include "tabs.h"
#include "d2d_init.h"
#include "search.h"
#include "search_panel.h"
#include "overlays.h"

#include "document.h"
#include "drafts.h"
#include "print.h"
#include "signals.h"
#include "tableedit.h"
#include "editor.h"
#include "startpage.h"
#include "file_utils.h"
#include "i18n.h"
#include "sheet_ui.h"
#include "input.h"
#include "settings.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <shellapi.h>

namespace {

constexpr int TIMER_FILE_WATCH_ID = 1;
constexpr int TIMER_EDITOR_REPARSE_ID = 2;  // matches editor.cpp

std::optional<std::string> readViewerSource(const std::string& path) {
    if (path.empty()) return std::nullopt;
    std::ifstream file(toWide(path));
    if (!file) return std::nullopt;
    std::stringstream buffer;
    buffer << file.rdbuf();
    if (file.bad()) return std::nullopt;
    return buffer.str();
}

void cacheViewerSource(App& app, App::DocTab& tab) {
    if (!app.keepDeletedTabs) { tab.viewerSource.reset(); return; }
    if (auto source = readViewerSource(tab.path)) tab.viewerSource = std::move(source);
}

std::wstring titleForPath(App& app, const std::string& path) {
    if (path.empty()) return tr(app, "title.untitled");
    std::wstring wide = toWide(path);
    size_t lastSep = wide.find_last_of(L"\\/");
    std::wstring title = lastSep == std::wstring::npos ? wide : wide.substr(lastSep + 1);
    if (app.readOnly) title += std::wstring(L" [") + tr(app, "title.read_only") + L"]";
    return title;
}

// Keep the active tab's bookkeeping in sync with the app state (path can
// change when a quick note is saved; dirty drives the unsaved dot)
void syncActiveTab(App& app) {
    if (app.tabs.empty()) return;
    if (app.activeTab < 0 || app.activeTab >= (int)app.tabs.size()) {
        app.activeTab = 0;
    }
    App::DocTab& tab = app.tabs[app.activeTab];
    if (tab.path != app.currentFile) tab.tocCollapsed.clear();
    tab.path = app.currentFile;
    if (app.keepDeletedTabs && !app.currentFile.empty() && !app.editMode) {
        tab.viewerSource = app.sourceText;
    }
    else if (!app.keepDeletedTabs || app.currentFile.empty()) tab.viewerSource.reset();
    // A pathless viewer tab with a custom title (an embedded Learn
    // document from the start page) keeps it; quick notes re-derive
    if (!app.currentFile.empty() || tab.title.empty() || app.editMode) {
        tab.title = titleForPath(app, app.currentFile);
    }
    tab.editMode = app.editingNow();
    tab.editorDirty = app.unsavedNow();
}

// Park the active editor buffer into its tab so the switch away loses
// nothing: the teardown mirrors exitEditMode minus the dialog and reload
// (another document loads immediately after).
void parkActiveEditBuffer(App& app) {
    // A print preview is of the document being left: closed, the editor
    // it put aside is here to be parked
    if (app.showPrintPreview) closePrintPreview(app, app.hwnd);
    // A sheet being left commits its text box and saves
    sheetLeave(app);
    if (!app.editMode || app.tabs.empty()) return;
    // An open table cell belongs to this buffer, not the next tab (#148)
    tableEditCommit(app);
    App::DocTab& tab = app.tabs[app.activeTab];
    tab.editMode = true;
    tab.editorDirty = app.editorDirty;
    tab.editorText = std::move(app.editorText);
    tab.undoStack = std::move(app.undoStack);
    tab.redoStack = std::move(app.redoStack);
    tab.editorBom = app.editorBom;
    tab.editorScrollY = app.editorScrollY;
    tab.editorCursor = app.editorCursorPos;
    tab.wordWrap = app.editorWordWrap;
    tab.lastWrite = app.lastFileWriteTime;  // external-change detection

    app.editMode = false;
    app.editorReadingPreview = false;
    signalFadeHints(app);  // the edit hints leave with the buffer (#245)
    app.editorDirty = false;
    app.clearEditorLineLayoutCache();
    app.editorText.clear();
    app.editorLineStarts.clear();
    ++app.editorTextRevision;
    app.editorExtraCarets.clear();
    app.undoStack.clear();
    app.redoStack.clear();
    app.editorSearchMatches.clear();
    app.editorSearchCurrentIndex = 0;
    app.editorHasSelection = false;
    app.confirmExitPending = false;
    if (app.showSearch) closeSearchInput(app);
    KillTimer(app.hwnd, TIMER_EDITOR_REPARSE_ID);
    updateBlinkTimer(app);
    SetTimer(app.hwnd, TIMER_FILE_WATCH_ID, 500, nullptr);
}

}  // namespace

void tabsSetKeepDeleted(App& app, bool enabled) {
    app.keepDeletedTabs = enabled;
    for (auto& tab : app.tabs) cacheViewerSource(app, tab);
    if (enabled && !app.currentFile.empty() && app.activeTab >= 0 &&
        app.activeTab < (int)app.tabs.size()) {
        app.tabs[app.activeTab].viewerSource = app.sourceText;
    }
}

void tabsInit(App& app) {
    if (!app.tabs.empty()) return;
    App::DocTab tab;
    tab.id = ++app.tabIdCounter;
    tab.path = app.currentFile;
    tab.title = titleForPath(app, app.currentFile);
    if (app.keepDeletedTabs && !tab.path.empty()) tab.viewerSource = app.sourceText;
    // A pathless viewer tab is the start page, not an untitled note
    if (app.currentFile.empty() && !app.editMode) tab.title = L"Tinta";
    app.tabs.push_back(std::move(tab));
    app.activeTab = 0;
}

void tabsSeedSession(App& app, const std::vector<std::string>& paths) {
    // Rebuilds the tab row from a saved session, in order; the already
    // loaded startup document becomes the active tab (appended if it was
    // not part of the session, e.g. a file-argument launch)
    app.tabs.clear();
    app.activeTab = -1;
    for (const auto& path : paths) {
        App::DocTab tab;
        tab.id = ++app.tabIdCounter;
        tab.path = path;
        tab.title = titleForPath(app, path);
        cacheViewerSource(app, tab);
        if (app.activeTab < 0 &&
            _stricmp(path.c_str(), app.currentFile.c_str()) == 0) {
            app.activeTab = (int)app.tabs.size();
            if (app.keepDeletedTabs) tab.viewerSource = app.sourceText;
        } else {
            // The others open when they are first shown (#322); the one
            // in the window is the launch's to place
            tab.openModePending = true;
        }
        app.tabs.push_back(std::move(tab));
    }
    if (app.activeTab < 0) {
        App::DocTab tab;
        tab.id = ++app.tabIdCounter;
        tab.path = app.currentFile;
        tab.title = titleForPath(app, app.currentFile);
        if (app.keepDeletedTabs && !tab.path.empty()) tab.viewerSource = app.sourceText;
        app.tabs.push_back(std::move(tab));
        app.activeTab = (int)app.tabs.size() - 1;
    }
}

namespace {
bool sessionPins(const Settings& settings, const std::string& path) {
    for (const auto& pinned : settings.sessionPinned) {
        if (_stricmp(pinned.c_str(), path.c_str()) == 0) return true;
    }
    return false;
}
}  // namespace

// The tabs a launch brings back, in their order: the session's files that
// are still on the disk. With the setting off only the pinned ones, as a
// pinned tab stays through every other sweep (#312). The active slot
// follows its path through the filtering, and falls on the first tab when
// its own did not come back
SessionTabs sessionToReopen(const Settings& settings) {
    SessionTabs session;
    for (size_t i = 0; i < settings.sessionTabs.size(); i++) {
        const std::string& path = settings.sessionTabs[i];
        if (!settings.reopenTabs && !sessionPins(settings, path)) continue;
        if (GetFileAttributesW(toWide(path).c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if ((int)i == settings.sessionActive) session.active = (int)session.paths.size();
        session.paths.push_back(path);
    }
    return session;
}

// The tabs a closing window leaves for the next launch (untitled buffers
// have no path to come back to). `settings` is the file as it stands, so
// the setting is the one picked last in any window. Off, the paths of the
// tabs that are not pinned are not written at all
void sessionKeep(Settings& settings, const App& app) {
    settings.sessionTabs.clear();
    settings.sessionPinned.clear();
    settings.sessionActive = 0;
    for (size_t i = 0; i < app.tabs.size(); i++) {
        const std::string& path = (int)i == app.activeTab ? app.currentFile : app.tabs[i].path;
        if (path.empty()) continue;
        if (!settings.reopenTabs && !app.tabs[i].pinned) continue;
        if ((int)i == app.activeTab) settings.sessionActive = (int)settings.sessionTabs.size();
        settings.sessionTabs.push_back(path);
        if (app.tabs[i].pinned) settings.sessionPinned.push_back(path);
    }
}

int tabsPinnedCount(const App& app) {
    int count = 0;
    while (count < (int)app.tabs.size() && app.tabs[count].pinned) ++count;
    return count;
}

namespace {

// The pinned tabs first, each group in its order; the active tab stays so
void keepPinnedFirst(App& app) {
    const bool hasActive = app.activeTab >= 0 && app.activeTab < (int)app.tabs.size();
    const int activeId = hasActive ? app.tabs[app.activeTab].id : 0;
    std::stable_partition(app.tabs.begin(), app.tabs.end(),
                          [](const App::DocTab& tab) { return tab.pinned; });
    for (int i = 0; hasActive && i < (int)app.tabs.size(); ++i) {
        if (app.tabs[i].id == activeId) app.activeTab = i;
    }
}

}  // namespace

void tabSetPinned(App& app, HWND hwnd, int index, bool pinned) {
    tabsInit(app);
    if (index < 0 || index >= (int)app.tabs.size() || app.tabs[index].pinned == pinned) return;
    // Pinned, it goes after the other pinned tabs; unpinned, just after them
    App::DocTab tab = std::move(app.tabs[index]);
    app.tabs.erase(app.tabs.begin() + index);
    tab.pinned = pinned;
    const int at = tabsPinnedCount(app);
    app.tabs.insert(app.tabs.begin() + at, std::move(tab));
    if (app.activeTab == index) {
        app.activeTab = at;
    } else {
        if (app.activeTab > index) --app.activeTab;
        if (app.activeTab >= at) ++app.activeTab;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void tabsPinPaths(App& app, const std::vector<std::string>& paths) {
    for (auto& tab : app.tabs) {
        for (const auto& path : paths) {
            if (!tab.path.empty() && _stricmp(tab.path.c_str(), path.c_str()) == 0) tab.pinned = true;
        }
    }
    keepPinnedFirst(app);
}

bool windowCloseAsks(App& app, HWND hwnd) {
    // A print preview is of the document as edited. Closed, the editor it
    // put aside is whole again and the dialog has its page to ask over
    if (app.showPrintPreview) closePrintPreview(app, hwnd);
    for (size_t i = 0; i < app.tabs.size(); i++) {
        bool dirty = (int)i == app.activeTab ? app.unsavedNow() : (app.tabs[i].editMode && app.tabs[i].editorDirty);
        if (!dirty) continue;
        if ((int)i != app.activeTab && !tabActivate(app, hwnd, (int)i)) {
            app.pendingWindowClose = false;
            signalPushKey(app, SIG_ERROR, SIGI_FILE, "toast.file_open_failed",
                          app.tabs[i].title, toWide(app.tabs[i].path));
            return true;  // block WM_CLOSE without asking about the wrong document
        }
        app.pendingWindowClose = true;
        app.confirmExitPending = true;
        app.confirmExitExternal = false;
        app.confirmExitOpenedAt = std::chrono::steady_clock::now();
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    return false;
}

bool tabActivate(App& app, HWND hwnd, int index) {
    tabsInit(app);
    if (index < 0 || index >= (int)app.tabs.size()) return false;
    if (index == app.activeTab) return true;

    // Resolve the destination before leaving the current tab. A failed
    // open must not attach the previous document to the destination tab.
    App::DocTab& destination = app.tabs[index];
    auto source = readViewerSource(destination.path);
    if (!source && app.keepDeletedTabs) source = destination.viewerSource;
    if (!source && destination.editMode) source = toUtf8(destination.editorText);
    if (!destination.path.empty() && !source) return false;

    // Even a readable file can fail to parse. Keep the current editor and
    // selection intact until the destination has a usable document tree.
    const auto path = toWide(destination.path);
    const auto parsed = path.empty() ? parseDocument(app.parser, std::string(), path)
                                     : parseDocument(app.parser, *source, path);
    if (!parsed.success || !parsed.root) return false;

    // Leaving an embedded Learn document: an empty tab activated later
    // shows the launcher again
    app.startPageEmbeddedOpen = false;

    syncActiveTab(app);
    parkActiveEditBuffer(app);
    app.activeTab = index;
    App::DocTab& tab = app.tabs[index];

    if (!tab.path.empty()) {
        tab.failedActivationWrite = {};
        openDocumentSourceInViewer(app, path, *source, parsed);
        if (app.keepDeletedTabs) tab.viewerSource = std::move(source);
        tab.fileMissing = GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES;
    } else {
        // Untitled note: swap in an empty document so the preview pane
        // does not keep showing the previous tab's content. No file opens
        // to save the one being left's place on the way (#279).
        persistLeavingPosition(app);
        app.currentFile.clear();
        syncCurrentFolder(app);
        app.sourceText.clear();
        app.annotations.clear();
        app.root = parsed.root;
        app.parseTimeUs = parsed.parseTimeUs;
        app.scrollY = app.targetScrollY = 0;
        app.scrollX = app.targetScrollX = 0;
        app.layoutDirty = true;
        // An empty viewer tab in a launcher window shows the start page
        // again; its label follows suit
        if (!tab.editMode && startPageActive(app)) {
            tab.title = L"Tinta";
        }
    }
    if (tab.editMode) {
        app.editorWordWrap = tab.wordWrap;
        restoreEditBuffer(app, tab.editorText, tab.editorDirty,
                          tab.editorScrollY, tab.editorCursor, tab.editorBom);
        // Undo goes on where it was (#388). Its steps hold positions in the
        // text they were made in, so they come back to that text only
        if (app.editorText == tab.editorText) {
            app.undoStack = std::move(tab.undoStack);
            app.redoStack = std::move(tab.redoStack);
        }
        tab.editorText.clear();  // ownership moved back to the app
        tab.undoStack.clear();
        tab.redoStack.clear();
        // The buffer is the file as it was when parked: a change on disk
        // since then still reloads it or asks (#311), though the viewer
        // just read the file's time as it is now
        app.lastFileWriteTime = tab.lastWrite;
    }
    // A tab shown for the first time since its file was opened goes to
    // the view Markdown files open in (#322)
    if (tab.openModePending) {
        tab.openModePending = false;
        applyOpenMode(app);
    }
    app.showTabSwitcher = false;
    // An open search follows to the new document: its highlights, count
    // and, in the results panel, the other files from here (#246). The
    // editor has no side panels.
    if (app.editMode) closeSearchPanel(app);
    if (app.showSearch && !app.editMode && !app.searchQuery.empty()) {
        performSearch(app);
    }
    updateWindowTitle(app);
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

bool tabOpenPath(App& app, HWND hwnd, const std::string& utf8Path,
                 bool activate, int insertBefore) {
    tabsInit(app);
    const auto target = absoluteFilePath(utf8Path);
    for (size_t i = 0; i < app.tabs.size(); i++) {
        const std::string& existing =
            (int)i == app.activeTab ? app.currentFile : app.tabs[i].path;
        if (!target.empty() && samePathText(absoluteFilePath(existing), target)) {
            return !activate || tabActivate(app, hwnd, (int)i);
        }
    }
    App::DocTab tab;
    tab.id = ++app.tabIdCounter;
    tab.path = utf8Path;
    tab.title = titleForPath(app, utf8Path);
    tab.openModePending = !utf8Path.empty();  // placed when first shown (#322)
    cacheViewerSource(app, tab);
    if (!utf8Path.empty() && !tab.viewerSource && !std::ifstream(toWide(utf8Path))) return false;
    int index = insertBefore < 0 ? (int)app.tabs.size()
                               : std::min(insertBefore, (int)app.tabs.size());
    index = std::max(index, tabsPinnedCount(app));  // never among the pinned (#312)
    app.tabs.insert(app.tabs.begin() + index, std::move(tab));
    // Keep the old active document attached to its tab until activation
    // parks its editor buffer; insertion may have shifted that tab right.
    if (app.activeTab >= index) ++app.activeTab;
    if (activate) {
        if (!tabActivate(app, hwnd, index)) {
            app.tabs.erase(app.tabs.begin() + index);
            if (app.activeTab > index) --app.activeTab;
            return false;
        }
    } else {
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    return true;
}

namespace {

constexpr size_t kClosedTabsKept = 25;

// A tab the user closes, kept for Ctrl+Shift+T: its place, its pin and,
// closed in the editor, its buffer. A dirty buffer has been through the
// unsaved-changes dialog by now; what "Don't save" threw away comes back
// unsaved. The start page and an empty note leave nothing to keep
void rememberClosedTab(App& app, int index) {
    if (index < 0 || index >= (int)app.tabs.size()) return;
    const App::DocTab& tab = app.tabs[index];
    const bool active = index == app.activeTab;
    App::ClosedTab closed;
    if (app.discardedEditTabId == tab.id) {
        closed = std::move(app.discardedEdit);
        closed.editMode = true;
        closed.editorDirty = true;
    } else if (active ? app.editMode : tab.editMode) {
        closed.path = active ? app.currentFile : tab.path;
        closed.editMode = true;
        if (active) {
            closed.editorText = app.editorText;
            closed.editorBom = app.editorBom;
            closed.editorScrollY = app.editorScrollY;
            closed.editorCursor = app.editorCursorPos;
            closed.wordWrap = app.editorWordWrap;
            closed.lastWrite = app.lastFileWriteTime;
        } else {
            closed.editorText = tab.editorText;
            closed.editorBom = tab.editorBom;
            closed.editorScrollY = tab.editorScrollY;
            closed.editorCursor = tab.editorCursor;
            closed.wordWrap = tab.wordWrap;
            closed.lastWrite = tab.lastWrite;
        }
    } else {
        closed.path = active ? app.currentFile : tab.path;
    }
    app.discardedEditTabId = 0;
    app.discardedEdit = {};
    if (closed.path.empty() && closed.editorText.empty()) return;
    closed.index = index;
    if (index > 0) closed.after = index - 1 == app.activeTab ? app.currentFile : app.tabs[index - 1].path;
    closed.pinned = tab.pinned;
    closed.group = app.tabBulkCloseMode ? app.tabBulkCloseGroup : ++app.closedTabGroups;
    app.closedTabs.push_back(std::move(closed));
    if (app.closedTabs.size() > kClosedTabsKept) app.closedTabs.erase(app.closedTabs.begin());
}

void becomeStartPage(App& app, HWND hwnd);

}  // namespace

void tabKeepDiscardedEdit(App& app) {
    if (app.tabs.empty() || !app.editMode) return;
    if (app.pendingTabClose < 0 && !app.tabBulkCloseMode) return;
    App::ClosedTab& kept = app.discardedEdit;
    kept = {};
    kept.path = app.currentFile;
    kept.editorText = app.editorText;
    kept.editorBom = app.editorBom;
    kept.editorScrollY = app.editorScrollY;
    kept.editorCursor = app.editorCursorPos;
    kept.wordWrap = app.editorWordWrap;
    kept.lastWrite = app.lastFileWriteTime;
    app.discardedEditTabId = app.tabs[app.activeTab].id;
}

void tabCloseIndex(App& app, HWND hwnd, int index, TabClose how) {
    tabsInit(app);
    if (index < 0 || index >= (int)app.tabs.size()) return;
    if (index==app.activeTab) tableEditCommit(app);
    // The dialog asks over the document, not over a print preview of it
    if (app.showPrintPreview) closePrintPreview(app, hwnd);

    // A dirty buffer routes through the unsaved-changes dialog (#106):
    // activate the tab, open the dialog, and finish the close from
    // confirmExitAction once the user decides
    bool dirty = (index == app.activeTab)
                     ? app.unsavedNow()
                     : (app.tabs[index].editMode && app.tabs[index].editorDirty);
    if (dirty) {
        if (index != app.activeTab) tabActivate(app, hwnd, index);
        if (app.activeTab != index) return;
        app.pendingTabClose = index;
        app.confirmExitPending = true;
        app.confirmExitExternal = false;
        app.confirmExitOpenedAt = std::chrono::steady_clock::now();
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    if (how == TabClose::User) rememberClosedTab(app, index);
    // The closed tab's crash-recovery draft goes with it
    draftsDeleteForTab(app, app.tabs[index].id);

    if ((int)app.tabs.size() <= 1) {
        // The last tab closes into the start page instead of taking the
        // window with it; closing the start page itself closes the window
        if (startPageActive(app)) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        } else {
            becomeStartPage(app, hwnd);
        }
        return;
    }

    if (index == app.activeTab) {
        // Leave a clean edit session silently before the neighbor loads
        if (app.editMode) {
            parkActiveEditBuffer(app);
            app.tabs[index].editMode = false;
            app.tabs[index].editorText.clear();
            app.tabs[index].undoStack.clear();
            app.tabs[index].redoStack.clear();
        }
        // A deleted neighbor can refuse activation when retention is off.
        // Only erase the active tab after a surviving document took ownership.
        const int count = (int)app.tabs.size();
        for (int offset = 1; offset < count && app.activeTab == index; ++offset) {
            if (index + offset < count) tabActivate(app, hwnd, index + offset);
            if (app.activeTab == index && index - offset >= 0)
                tabActivate(app, hwnd, index - offset);
        }
        if (app.activeTab == index) {
            // Keep unavailable tabs intact; replace the closed document with
            // a launcher so no stale document or out-of-range index survives.
            becomeStartPage(app, hwnd);
            return;
        }
        int erase = index;
        app.tabs.erase(app.tabs.begin() + erase);
        if (app.activeTab > erase) app.activeTab--;
    } else {
        app.tabs.erase(app.tabs.begin() + index);
        if (app.activeTab > index) app.activeTab--;
    }
    app.hoveredTab = -1;
    InvalidateRect(hwnd, nullptr, FALSE);
}

void tabCycle(App& app, HWND hwnd, int direction) {
    tabsInit(app);
    if (app.tabs.size() < 2) return;
    const int count = (int)app.tabs.size();
    const int start = app.activeTab;
    const int step = direction < 0 ? -1 : 1;
    for (int offset = 1; offset < count; ++offset) {
        const int next = (start + step * offset + count) % count;
        tabActivate(app, hwnd, next);
        if (app.activeTab != start) return;
    }
}

// The lone surviving tab turns into the start page in place: closing
// the last document lands on the launcher instead of the window
// vanishing. Idempotent — a tab that is already the launcher stays one.
void tabBecomeStartPage(App& app, HWND hwnd) {
    tabsInit(app);
    rememberClosedTab(app, app.activeTab);
    becomeStartPage(app, hwnd);
}

namespace {

void becomeStartPage(App& app, HWND hwnd) {
    parkActiveEditBuffer(app);  // clean editor teardown if one was open
    persistLeavingPosition(app);  // reopened later, it resumes there (#279)
    App::DocTab& tab = app.tabs[app.activeTab];
    draftsDeleteForTab(app, tab.id);
    tab.path.clear();
    tab.title = L"Tinta";
    tab.editMode = false;
    tab.editorDirty = false;
    tab.editorText.clear();
    tab.undoStack.clear();
    tab.redoStack.clear();
    tab.viewerSource.reset();
    tab.fileMissing = false;
    app.sourceText.clear();
    app.annotations.clear();
    app.currentFile.clear();
    syncCurrentFolder(app);
    auto result = parseDocument(app.parser, std::string(), app.currentFile);
    if (result.success) {
        app.root = result.root;
        app.parseTimeUs = result.parseTimeUs;
    }
    app.scrollY = app.targetScrollY = 0;
    app.scrollX = app.targetScrollX = 0;
    app.layoutDirty = true;
    app.startPageEmbeddedOpen = false;
    app.hoveredTab = -1;
    updateWindowTitle(app);
    InvalidateRect(hwnd, nullptr, FALSE);
}

// One closed tab back where it stood: a file that is open already gets
// its tab activated, a file gone with no text to restore is reported. An
// editor tab comes back parked with its buffer, which activation restores
// as it does any parked tab; a reader tab reads its file and resumes at
// its reading position. The new index, or -1
int reopenClosedTab(App& app, HWND hwnd, App::ClosedTab& closed) {
    if (!closed.path.empty()) {
        for (size_t i = 0; i < app.tabs.size(); i++) {
            const std::string& open = (int)i == app.activeTab ? app.currentFile : app.tabs[i].path;
            if (_stricmp(open.c_str(), closed.path.c_str()) == 0) {
                tabActivate(app, hwnd, (int)i);
                return (int)i;
            }
        }
        std::wstring wide = toWide(closed.path);
        if (!closed.editMode && GetFileAttributesW(wide.c_str()) == INVALID_FILE_ATTRIBUTES) {
            signalPushKey(app, SIG_WARN, SIGI_FILE, "toast.file_missing",
                          titleForPath(app, closed.path), wide);
            return -1;
        }
    }
    App::DocTab tab;
    tab.id = ++app.tabIdCounter;
    tab.path = closed.path;
    tab.title = titleForPath(app, closed.path);
    tab.pinned = closed.pinned;
    tab.editMode = closed.editMode;
    tab.editorDirty = closed.editorDirty;
    tab.editorText = std::move(closed.editorText);
    tab.editorBom = closed.editorBom;
    tab.editorScrollY = closed.editorScrollY;
    tab.editorCursor = closed.editorCursor;
    tab.wordWrap = closed.wordWrap;
    tab.lastWrite = closed.lastWrite;
    if (!tab.editMode) cacheViewerSource(app, tab);
    // Beside the file that was to its left, wherever that is now; else at
    // the index it left
    int index = std::clamp(closed.index, 0, (int)app.tabs.size());
    for (size_t i = 0; !closed.after.empty() && i < app.tabs.size(); i++) {
        const std::string& open = (int)i == app.activeTab ? app.currentFile : app.tabs[i].path;
        if (_stricmp(open.c_str(), closed.after.c_str()) == 0) {
            index = (int)i + 1;
            break;
        }
    }
    const int pinned = tabsPinnedCount(app);
    index = tab.pinned ? std::min(index, pinned) : std::max(index, pinned);
    app.tabs.insert(app.tabs.begin() + index, std::move(tab));
    if (app.activeTab >= index) ++app.activeTab;
    tabActivate(app, hwnd, index);
    if (app.activeTab != index) {
        // The file could not be read after all
        app.tabs.erase(app.tabs.begin() + index);
        if (app.activeTab > index) --app.activeTab;
        return -1;
    }
    return index;
}

}  // namespace

bool tabReopenClosed(App& app, HWND hwnd, int entry) {
    tabsInit(app);
    if (app.confirmExitPending || app.pendingTabClose >= 0 || app.tabBulkCloseMode) return false;
    // An empty start page gives way, as it does to a file opened from it
    const int launcher = startPageActive(app) ? app.tabs[app.activeTab].id : 0;
    int reopened = -1;
    while (reopened < 0 && !app.closedTabs.empty()) {
        // The newest close and the rest of its sweep, newest first: each
        // goes back to the index it left, which rebuilds the old order
        std::vector<App::ClosedTab> batch;
        if (entry >= 0) {
            if (entry >= (int)app.closedTabs.size()) return false;
            batch.push_back(std::move(app.closedTabs[entry]));
            app.closedTabs.erase(app.closedTabs.begin() + entry);
        } else {
            const int group = app.closedTabs.back().group;
            while (!app.closedTabs.empty() && app.closedTabs.back().group == group) {
                batch.push_back(std::move(app.closedTabs.back()));
                app.closedTabs.pop_back();
            }
        }
        for (auto& closed : batch) {
            int index = reopenClosedTab(app, hwnd, closed);
            if (index >= 0) reopened = index;
        }
        if (entry >= 0) break;
    }
    if (reopened < 0) return false;
    if (launcher) {
        for (int i = 0; i < (int)app.tabs.size(); i++) {
            if (app.tabs[i].id == launcher && i != app.activeTab) {
                tabCloseIndex(app, hwnd, i, TabClose::Internal);
                break;
            }
        }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

// Ctrl+T: a fresh empty viewer tab, which is the start page (the
// browser-style new-tab page with recents and open actions)
void tabOpenStartPage(App& app, HWND hwnd) {
    tabsInit(app);
    syncActiveTab(app);
    parkActiveEditBuffer(app);
    persistLeavingPosition(app);  // the document's tab resumes there (#279)
    App::DocTab tab;
    tab.id = ++app.tabIdCounter;
    tab.title = L"Tinta";
    app.tabs.push_back(std::move(tab));
    app.activeTab = (int)app.tabs.size() - 1;
    app.currentFile.clear();
    syncCurrentFolder(app);
    auto result = parseDocument(app.parser, std::string(), app.currentFile);
    if (result.success) {
        app.root = result.root;
        app.parseTimeUs = result.parseTimeUs;
    }
    app.scrollY = app.targetScrollY = 0;
    app.scrollX = app.targetScrollX = 0;
    app.layoutDirty = true;
    app.startPageEmbeddedOpen = false;
    app.showTabSwitcher = false;
    updateWindowTitle(app);
    InvalidateRect(hwnd, nullptr, FALSE);
}

void tabOpenQuickNote(App& app, HWND hwnd) {
    if (app.readOnly) return;
    // Ctrl+N beside a document, in-window: a fresh untitled quick-note tab
    // straight into the editor; the first Ctrl+S runs the classic Save As
    // flow and the tab picks up the chosen name. (The + button opened one
    // too until it took to opening the start page, #336)
    tabsInit(app);
    syncActiveTab(app);
    parkActiveEditBuffer(app);
    persistLeavingPosition(app);  // the document's tab resumes there (#279)
    App::DocTab tab;
    tab.id = ++app.tabIdCounter;
    tab.title = tr(app, "title.untitled");
    app.tabs.push_back(std::move(tab));
    app.activeTab = (int)app.tabs.size() - 1;
    // The preview pane renders app.root: swap in an empty document so the
    // fresh note does not preview the previous tab's content
    app.currentFile.clear();
    syncCurrentFolder(app);
    auto result = parseDocument(app.parser, std::string(), app.currentFile);
    if (result.success) {
        app.root = result.root;
        app.parseTimeUs = result.parseTimeUs;
    }
    enterQuickNoteMode(app);
    app.showTabSwitcher = false;
    InvalidateRect(hwnd, nullptr, FALSE);
}

// --- geometry ---

namespace {

float captionButtonWidth(const App& app) {
    // Keep room for the active tab, switcher and drag gap on narrow windows.
    return dpi(app, app.width < dpi(app, 360) ? 28.0f : app.width < dpi(app, 680) ? 34.0f : 46.0f);
}
// Always-on-top pin, left of the caption buttons
float pinButtonWidth(const App& app) { return dpi(app, 34.0f); }

struct StripMetrics {
    float height = 0.0f;
    float tabsLeft = 0.0f;    // after the icon cell
    float tabsRight = 0.0f;   // before + / chevron / caption buttons
    float tabWidth = 0.0f;
    bool compressed = false;  // chevron shown
    bool showPlus = true;
    float plusX = 0.0f;
    float chevronX = 0.0f;
    int firstVisible = 0;     // the first of the other tabs in view
    int visibleCount = 0;     // how many of them
    // Pinned tabs lead the row. Hidden pins remain in the switcher.
    int pinnedCount = 0, firstPinned = 0, visiblePinned = 0;
    float pinnedWidth = 0.0f;
    float unpinnedLeft = 0.0f;
    float gap = 0.0f;
};

StripMetrics stripMetrics(const App& app) {
    StripMetrics m;
    m.height = chromeTopHeight(app);
    // Tabs clear the edit-mode tool rail instead of hiding under it
    m.tabsLeft = std::max(filesButtonRect(app).right,
                          editRailWidth(app) + dpi(app, 8.0f));
    float plusW = dpi(app, 30.0f);
    float chevronW = dpi(app, 32.0f);
    float gap = m.gap = dpi(app, 2.0f);
    m.pinnedCount = tabsPinnedCount(app);
    m.pinnedWidth = dpi(app, 40.0f);
    const int total = (int)app.tabs.size();
    const int active = std::clamp(app.activeTab, 0, std::max(total - 1, 0));
    int unpinned = total - m.pinnedCount;
    const int count = std::max(unpinned, 1);
    const float natural = dpi(app, 190.0f), minimum = dpi(app, 60.0f);
    const float pitch = m.pinnedWidth + gap;
    float room = titleDragRect(app).left - m.tabsLeft - plusW - dpi(app, 4.0f);
    const float remaining = room - pitch * m.pinnedCount;
    const float needed = unpinned > 1 ? count * dpi(app, 150) + gap * (count - 1) : (unpinned ? minimum : -gap);
    m.compressed = total > 1 && remaining < needed;
    m.visiblePinned = m.pinnedCount;
    if (m.compressed) {
        room -= chevronW + gap;
        if (room < dpi(app, 16)) {
            m.showPlus = false;
            room += plusW + gap;
        }
        const float pinRoom = room - (unpinned ? minimum : -gap);
        m.visiblePinned = std::clamp((int)(pinRoom / pitch), 0, m.pinnedCount);
        if (active < m.pinnedCount) {
            if (!m.visiblePinned) {
                m.visiblePinned = 1;
                m.pinnedWidth = std::clamp(room, 0.0f, m.pinnedWidth);
                unpinned = 0;
            }
            m.firstPinned = std::max(0, active + 1 - m.visiblePinned);
        }
    }
    m.unpinnedLeft = m.tabsLeft + (m.pinnedWidth + gap) * m.visiblePinned;
    const float available = std::max(0.0f, room - pitch * m.visiblePinned);
    // Overflow uses the existing switcher rather than covering the drag
    // region or caption buttons. Keep the active tab in the visible range.
    m.visibleCount = unpinned <= 0 ? 0 : std::min(count, std::max(1, (int)((available + gap) / (minimum + gap))));
    const int shown = std::max(m.visibleCount, 1);
    // Half-pixel widths make the active tab's one-pixel border uneven.
    m.tabWidth = std::floor(std::max(0.0f, std::min(natural, (available - gap * (shown - 1)) / shown)));
    m.firstVisible = std::clamp(app.tabFirstVisible, m.pinnedCount, std::max(m.pinnedCount, total - m.visibleCount));
    if (active >= m.pinnedCount && m.visibleCount > 0) {
        if (active < m.firstVisible) m.firstVisible = active;
        if (active >= m.firstVisible + m.visibleCount) m.firstVisible = active - m.visibleCount + 1;
    }
    m.tabsRight = m.visibleCount > 0 ? m.unpinnedLeft + (m.tabWidth + gap) * m.visibleCount - gap
                                     : m.unpinnedLeft - (m.pinnedCount > 0 ? gap : 0.0f);
    m.plusX = m.tabsRight + dpi(app, 4.0f);
    m.chevronX = m.plusX + (m.showPlus ? plusW + gap : 0);
    return m;
}

// Where tab i sits in the row as laid out above, and how wide it is
float tabLeftAt(const StripMetrics& m, int i) {
    if (i < m.pinnedCount) return m.tabsLeft + (m.pinnedWidth + m.gap) * (float)(i - m.firstPinned);
    return m.unpinnedLeft + (m.tabWidth + m.gap) * (float)(i - m.firstVisible);
}
float tabWidthAt(const StripMetrics& m, int i) { return i < m.pinnedCount ? m.pinnedWidth : m.tabWidth; }

// A pinned tab shows the first letter or digit of its name
std::wstring pinnedTabLetter(const std::wstring& title) {
    for (size_t i = 0; i < title.size(); ++i) {
        wchar_t c = title[i];
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < title.size()) return title.substr(i, 2);
        if (iswalnum(c) || c > 0x2E7F) {
            std::wstring letter(1, c);
            CharUpperBuffW(letter.data(), 1);
            return letter;
        }
    }
    return title.empty() ? std::wstring(L"?") : title.substr(0, 1);
}

}  // namespace

int tabDropInsertionIndex(const App& app, POINT clientPoint) {
    const int count = (int)app.tabs.size();
    const auto m = stripMetrics(app);
    if (!tabStripVisible(app) || clientPoint.y < 0 || clientPoint.y >= m.height ||
        clientPoint.x < 0 || clientPoint.x >= captionIslandLeft(app)) {
        return count;
    }
    // Among the other tabs, never the pinned ones (#312)
    const float step = m.tabWidth + m.gap;
    for (int i = 0; i < m.visibleCount; ++i) {
        if (clientPoint.x < m.unpinnedLeft + step * i + m.tabWidth / 2) return m.firstVisible + i;
    }
    return m.firstVisible + m.visibleCount;
}

bool tabReceiveCopyData(App& app, HWND hwnd, const COPYDATASTRUCT& data) {
    // Type 1 is the existing path-only launch message. Type 2 adds a
    // screen-space drop point, resolved using the destination's own DPI
    // and tab widths before opening the document changes its layout.
    if (!data.lpData || (data.dwData != 1 && data.dwData != 2)) return false;
    const size_t prefix = data.dwData == 2 ? sizeof(POINT) : 0;
    if (data.cbData <= prefix + 1) return false;
    const char* bytes = static_cast<const char*>(data.lpData);
    const char* path = bytes + prefix;
    const size_t length = data.cbData - prefix - 1;
    if (path[length] != '\0' || std::memchr(path, '\0', length)) return false;
    if (!std::ifstream(toWide(std::string(path, length)))) return false;
    int index = -1;
    if (data.dwData == 2) {
        POINT point;
        std::memcpy(&point, bytes, sizeof(point));
        if (!ScreenToClient(hwnd, &point)) return false;
        index = tabDropInsertionIndex(app, point);
    }
    return tabOpenPath(app, hwnd, std::string(path, length), true, index);
}

bool tabSendDrop(HWND target, const std::string& utf8Path, POINT screenPoint) {
    // This protocol transfers paths, not cached content. Keep recovery tabs
    // in their source window until the user saves them to an existing file.
    if (!std::ifstream(toWide(utf8Path))) return false;
    std::string payload(sizeof(screenPoint), '\0');
    std::memcpy(payload.data(), &screenPoint, sizeof(screenPoint));
    payload += utf8Path;
    payload += '\0';
    COPYDATASTRUCT data{};
    data.dwData = 2;
    data.cbData = (DWORD)payload.size();
    data.lpData = payload.data();
    return SendMessageW(target, WM_COPYDATA, 0, (LPARAM)&data) != FALSE;
}

D2D1_RECT_F captionButtonRect(const App& app, int button) {
    float w = captionButtonWidth(app);
    float right = (float)app.width - w * (2 - button);
    return D2D1::RectF(right - w, 0.0f, right, chromeTopHeight(app));
}

D2D1_RECT_F pinButtonRect(const App& app) {
    float right = (float)app.width - captionButtonWidth(app) * 3.0f;
    return D2D1::RectF(right - pinButtonWidth(app), 0.0f, right,
                       chromeTopHeight(app));
}

D2D1_RECT_F filesButtonRect(const App& app) {
    const float left = appMenuButtonRect(app).right;
    // Keep at least 48 DIPs for the filename as well as close and new-tab.
    const bool fits = themeButtonRect(app).left - left >= dpi(app, 32 + 4 + 48 + 74 + 32);
    const float width = app.editMode || app.currentFile.empty() || !fits ? 0 : dpi(app, 32);
    return D2D1::RectF(left, 0, left + width, chromeTopHeight(app));
}

TablessButtons tablessButtons(const App& app, float left, float textRight, float right) {
    TablessButtons result;
    const bool document = !startPageActive(app);
    const bool plus = right - left >= dpi(app, document ? 64.0f : 38.0f);
    float next = textRight + dpi(app, 10);
    if (document && right - left >= dpi(app, 20)) {
        result.closeX = std::min(next, right - dpi(app, plus ? 64.0f : 20.0f));
        next = result.closeX + dpi(app, 26);
    }
    if (plus) result.plusX = std::min(next, right - dpi(app, 38));
    return result;
}

D2D1_RECT_F themeButtonRect(const App& app) {
    const float right = pinButtonRect(app).left;
    const float left = right - pinButtonWidth(app);
    // Without the plus button, the active tab needs 16 DIPs and the
    // overflow control and its gaps need 36. T still opens the chooser.
    const float start = std::max(appMenuButtonRect(app).right, editRailWidth(app) + dpi(app, 8));
    const float minimum = tabStripVisible(app) ? 16.0f + 36 : 4.0f + 48 + 74 + 32;
    const bool fits = left - start >= dpi(app, minimum);
    return D2D1::RectF(fits ? left : right, 0, right, chromeTopHeight(app));
}

float captionIslandLeft(const App& app) {
    return themeButtonRect(app).left - dpi(app, 8.0f);
}

D2D1_RECT_F titleDragRect(const App& app) {
    float right = themeButtonRect(app).left;
    right = std::max(appMenuButtonRect(app).right, right);
    // A very narrow split pane still needs a title/tab context target and
    // room for its controls. Reduce the gap only after that space runs out.
    const float controlsLeft = std::max(filesButtonRect(app).right, editRailWidth(app) + dpi(app, 8.0f));
    const float gap = std::clamp(right - controlsLeft - dpi(app, 84.0f), 0.0f, dpi(app, 32.0f));
    return D2D1::RectF(right - gap, 0.0f, right, chromeTopHeight(app));
}

int captionHitTest(const App& app, float x, float y) {
    if (y < 0.0f || y >= chromeTopHeight(app)) return 0;
    for (int i = 0; i < 3; i++) {
        D2D1_RECT_F r = captionButtonRect(app, i);
        if (x >= r.left && x < r.right) return i + 1;
    }
    return 0;
}

// --- rendering ---

D2D1_COLOR_F tabStripBackground(const App& app) {
    // A CSS theme's --ui-background; else the page's, a shade deeper
    if (app.theme.uiBackground) return *app.theme.uiBackground;
    D2D1_COLOR_F c = app.theme.background;
    // A clear step under the page in a light theme too (it was 0.955)
    float f = app.theme.isDark ? 0.78f : 0.94f;
    c.r *= f;
    c.g *= f;
    c.b *= f;
    return c;
}

D2D1_COLOR_F tabStripEdge(const App& app) {
    // The row's ground a step towards its ink: the line under the row, the
    // chosen tab's edge and the window's own border. A CSS theme's
    // --ui-border where it gives one.
    const D2D1_COLOR_F ground = tabStripBackground(app), ink = themeUiText(app.theme);
    const float t = 0.18f;
    D2D1_COLOR_F edge = D2D1::ColorF(ground.r + (ink.r - ground.r) * t, ground.g + (ink.g - ground.g) * t,
                                     ground.b + (ink.b - ground.b) * t, 1.0f);
    edge = themeUiBorder(app.theme, edge);
    // Over the row's ground, so that it is one colour for the window's border too
    return D2D1::ColorF(ground.r + (edge.r - ground.r) * edge.a, ground.g + (edge.g - ground.g) * edge.a,
                        ground.b + (edge.b - ground.b) * edge.a, 1.0f);
}

float tabRowCentre(const App& app) {
    // Every name, the +, the window's buttons and the icon stand on this
    // line: the middle of a tab, which begins kTabTop under the window's edge
    return (chromeTopHeight(app) + dpi(app, 4.0f)) * 0.5f;
}

namespace {

D2D1_COLOR_F stripBackground(const App& app) {
    return tabStripBackground(app);
}

// Rounded-top tab body: rounded rect extended past the strip bottom, the
// caller clips to the strip so the bottom corners stay square
void fillTabBody(App& app, const D2D1_RECT_F& r, float radius,
                 const D2D1_COLOR_F& color) {
    app.brush->SetColor(color);
    app.renderTarget->FillRoundedRectangle(
        D2D1::RoundedRect(
            D2D1::RectF(r.left, r.top, r.right, r.bottom + radius * 2.0f),
            radius, radius),
        app.brush);
}

void drawCloseGlyph(App& app, float cx, float cy, float arm,
                    const D2D1_COLOR_F& color) {
    app.brush->SetColor(color);
    app.renderTarget->DrawLine(D2D1::Point2F(cx - arm, cy - arm),
                               D2D1::Point2F(cx + arm, cy + arm),
                               app.brush, dpi(app, 1.1f));
    app.renderTarget->DrawLine(D2D1::Point2F(cx - arm, cy + arm),
                               D2D1::Point2F(cx + arm, cy - arm),
                               app.brush, dpi(app, 1.1f));
}

// The + new-tab button, shared by the full strip and the tabless title
// (where it is the visible hint that the window can hold tabs)
void drawPlusButton(App& app, float plusX, float stripH,
                    const D2D1_COLOR_F& faint, const D2D1_COLOR_F& muted) {
    float plusSize = dpi(app, 28.0f);
    float plusY = tabRowCentre(app) - plusSize * 0.5f;
    (void)stripH;
    D2D1_RECT_F plusRect = D2D1::RectF(plusX, plusY, plusX + plusSize,
                                       plusY + plusSize);
    bool plusHover = app.mouseX >= plusRect.left &&
                     app.mouseX <= plusRect.right &&
                     app.mouseY >= plusRect.top &&
                     app.mouseY <= plusRect.bottom;
    if (plusHover) {
        app.brush->SetColor(faint);
        app.renderTarget->FillRoundedRectangle(
            D2D1::RoundedRect(plusRect, dpi(app, 6.0f), dpi(app, 6.0f)),
            app.brush);
    }
    app.brush->SetColor(muted);
    float pcx = (plusRect.left + plusRect.right) * 0.5f;
    float pcy = (plusRect.top + plusRect.bottom) * 0.5f;
    float parm = dpi(app, 5.0f);
    app.renderTarget->DrawLine(D2D1::Point2F(pcx - parm, pcy),
                               D2D1::Point2F(pcx + parm, pcy), app.brush,
                               dpi(app, 1.2f));
    app.renderTarget->DrawLine(D2D1::Point2F(pcx, pcy - parm),
                               D2D1::Point2F(pcx, pcy + parm), app.brush,
                               dpi(app, 1.2f));
    App::TabHit plusHit;
    plusHit.rect = plusRect;
    plusHit.index = -2;
    app.tabHits.push_back(plusHit);
}

}  // namespace

void renderTabStrip(App& app) {
    float stripH = chromeTopHeight(app);
    if (stripH <= 0.0f) return;
    tabsInit(app);
    syncActiveTab(app);

    // The strip's ink (--ui-text); the active tab wears the page's colour,
    // so it keeps the page's text
    D2D1_COLOR_F text = themeUiText(app.theme);
    D2D1_COLOR_F muted = text;
    muted.a = 0.7f;
    D2D1_COLOR_F faint = text;
    faint.a = 0.06f;

    // Strip background: the full width in every mode, the docked edit
    // preview included (#245)
    app.brush->SetColor(stripBackground(app));
    app.renderTarget->FillRectangle(
        D2D1::RectF(0, 0, (float)app.width, stripH), app.brush);
    // A hairline parts the row from the page; the chosen tab, drawn over
    // it, opens it where the tab meets the page
    const D2D1_COLOR_F edge = tabStripEdge(app);
    const float centre = tabRowCentre(app);
    app.brush->SetColor(edge);
    app.renderTarget->FillRectangle(
        D2D1::RectF(0, stripH - 1.0f, (float)app.width, stripH), app.brush);

    // App icon (16px, centered in a 40px cell)
    float iconCell = dpi(app, 40.0f);
    if (!app.titleIconBitmap && app.renderTarget) {
        app.titleIconBitmap = createAppIconBitmap(app.renderTarget, 32);
    }
    if (!app.editMode || app.editorReadingPreview) renderAppMenuButtonBackground(app);
    if (app.titleIconBitmap) {
        float iconSize = dpi(app, 16.0f);
        float ix = (iconCell - iconSize) * 0.5f;
        float iy = centre - iconSize * 0.5f;
        app.renderTarget->DrawBitmap(
            app.titleIconBitmap,
            D2D1::RectF(ix, iy, ix + iconSize, iy + iconSize));
    }

    app.tabHits.clear();
    const auto files = filesButtonRect(app);
    if (files.right > files.left) {
        const bool active = app.showFolderBrowser && app.folderFilesOnly;
        const bool hover = app.mouseX >= files.left && app.mouseX < files.right &&
                           app.mouseY >= files.top && app.mouseY < files.bottom;
        const float cx = (files.left + files.right) / 2;
        const float u = dpi(app, 1);
        const auto ink = active ? themeUiAccent(app.theme) : hover ? text : muted;
        if (active || hover)
            paint::fillRound(app, D2D1::RectF(cx - 14*u, centre - 14*u, cx + 14*u, centre + 14*u),
                             5*u, paint::alpha(ink, 0.12f));
        paint::strokeRound(app, D2D1::RectF(cx - 8*u, centre - 6*u, cx + 8*u, centre + 6*u),
                           2*u, ink, 1.4f*u);
        paint::line(app, D2D1::Point2F(cx - 3*u, centre - 6*u),
                    D2D1::Point2F(cx - 3*u, centre + 6*u), ink, 1.4f*u);
        app.tabHits.push_back({files, -6});
    }

    bool tabless = !tabStripVisible(app);
    if (tabless) {
        // Single document: the caption shows the plain window title, with
        // the + button right after it so the tab row is discoverable
        std::wstring title = L"Tinta";
        if (!app.tabs.empty() && !app.tabs[app.activeTab].title.empty() &&
            !startPageActive(app)) {
            title = app.tabs[app.activeTab].title;
            if (app.unsavedNow()) title = L"* " + title;
        }
        float textLeft = std::max(files.right + dpi(app, 4.0f),
                                  editRailWidth(app) + dpi(app, 8.0f));
        float textRight = textLeft;
        float maxRight = titleDragRect(app).left;
        float labelRight = std::max(textLeft, maxRight - dpi(app, 74.0f));
        if (app.folderBrowserFormat) {
            app.brush->SetColor(startPageActive(app) ? muted : text);
            IDWriteTextLayout* layout = nullptr;
            const float availW = std::max(1.0f, labelRight - textLeft);
            const float topY = centre - dpi(app, 9.0f);
            app.dwriteFactory->CreateTextLayout(
                title.c_str(), (UINT32)title.size(), app.folderBrowserFormat,
                availW, std::max(1.0f, stripH - topY), &layout);
            if (layout) {
                app.renderTarget->DrawTextLayout(
                    D2D1::Point2F(textLeft, topY), layout, app.brush,
                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
                DWRITE_TEXT_METRICS tm{};
                layout->GetMetrics(&tm);
                textRight += std::min(tm.width, availW);
                layout->Release();
            }
        }
        // A document's lone tab still closes: a small x after the title
        // lands on the start page. The launcher itself shows none - the
        // window's own close button is the way out there.
        const auto buttons = tablessButtons(app, textLeft, textRight, maxRight);
        if (buttons.closeX >= 0) {
            float cbSize = dpi(app, 20.0f);
            float cbX = buttons.closeX;
            float cbY = centre - cbSize * 0.5f;
            D2D1_RECT_F cb =
                D2D1::RectF(cbX, cbY, cbX + cbSize, cbY + cbSize);
            bool closeHover =
                app.mouseX >= cb.left && app.mouseX <= cb.right &&
                app.mouseY >= cb.top && app.mouseY <= cb.bottom;
            if (closeHover) {
                D2D1_COLOR_F cbBg = text;
                cbBg.a = 0.12f;
                app.brush->SetColor(cbBg);
                app.renderTarget->FillRoundedRectangle(
                    D2D1::RoundedRect(cb, dpi(app, 4.0f), dpi(app, 4.0f)),
                    app.brush);
            }
            drawCloseGlyph(app, (cb.left + cb.right) * 0.5f,
                           (cb.top + cb.bottom) * 0.5f, dpi(app, 3.6f),
                           muted);
            App::TabHit hit;
            hit.rect = cb;
            hit.index = app.activeTab;
            hit.closeRect = cb;
            hit.hasClose = true;
            hit.contextRect = D2D1::RectF(textLeft, 0, cb.right, stripH);
            app.tabHits.push_back(hit);
        }
        if (buttons.plusX >= 0) drawPlusButton(app, buttons.plusX, stripH, faint, muted);
    } else {
        StripMetrics m = stripMetrics(app);
        app.tabFirstVisible = m.firstVisible;
        float radius = dpi(app, 8.0f);
        float gap = dpi(app, 2.0f);

        // The active tab's halo reaches past its sides. Clipped at the row's
        // ends it was cut away on the outer side of the first and last tab,
        // with the body's anti-aliased edge (#271); the clip leaves room for
        // it. Labels stay inside their tabs (trimmed), and the reach stops
        // short of the app icon and the + glyph.
        const float haloReach = dpi(app, 3.0f * 2.2f) + 1.0f;
        app.renderTarget->PushAxisAlignedClip(
            D2D1::RectF(m.tabsLeft - haloReach, 0, m.tabsRight + haloReach, stripH),
            D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        std::vector<int> shown;
        for (int i = m.firstPinned; i < m.firstPinned + m.visiblePinned; i++) shown.push_back(i);
        for (int i = m.firstVisible; i < m.firstVisible + m.visibleCount; i++) shown.push_back(i);
        for (int i : shown) {
            // Pulled clear of the strip: the slot stays as a gap while
            // the tab rides along as the ghost card
            if (app.tabDragDetached && (int)i == app.tabDragIndex) continue;
            bool active = (int)i == app.activeTab;
            bool hovered = (int)i == app.hoveredTab;
            const bool pinned = i < m.pinnedCount;
            const float width = tabWidthAt(m, i);
            float x = tabLeftAt(m, i);
            if (app.tabDragging && (int)i == app.tabDragIndex) {
                // The dragged tab follows the pointer within the row, a
                // pinned one among the pinned and another among the others
                float follow = (float)app.mouseX - app.tabDragOffsetX;
                float lo = pinned ? m.tabsLeft : m.unpinnedLeft;
                float hi = pinned ? m.unpinnedLeft - gap : m.tabsRight;
                x = std::max(lo, std::min(follow, hi - width));
            }
            float top = active ? dpi(app, 4.0f) : dpi(app, 8.0f);
            D2D1_RECT_F r = D2D1::RectF(x, top, x + width, stripH);
            const D2D1_COLOR_F ink = active ? app.theme.text : text;
            D2D1_COLOR_F inkMuted = ink;
            inkMuted.a = muted.a;

            if (active) {
                // The chosen tab is the page's colour with an edge of its
                // own, which meets the line under the row at its feet (it
                // had a shadow, a smudge at this size)
                fillTabBody(app, r, radius, app.theme.background);
                app.brush->SetColor(edge);
                app.renderTarget->DrawRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom + radius * 2.0f),
                        radius, radius),
                    app.brush, 1.0f);
            } else if (hovered) {
                fillTabBody(app, r, radius, faint);
            }

            bool dirty = active ? app.unsavedNow()
                                : (app.tabs[i].editMode &&
                                   app.tabs[i].editorDirty);
            bool missing = app.tabs[i].fileMissing && !app.tabs[i].path.empty();
            bool showClose = (active || hovered) && width >= dpi(app, 48.0f);
            // Status dot: orange = unsaved changes, red-grey = the file
            // vanished from disk
            bool showDot = dirty || missing;
            D2D1_COLOR_F dotColor =
                dirty ? D2D1::ColorF(0.94f, 0.56f, 0.12f)
                      : D2D1::ColorF(0.74f, 0.36f, 0.34f);

            if (pinned) {
                // A pinned tab is its name's first letter, centred, its dot
                // in the corner and no close button; its card names it
                const std::wstring letter = pinnedTabLetter(app.tabs[i].title);
                IDWriteTextLayout* layout = nullptr;
                if (app.folderBrowserFormat) {
                    app.dwriteFactory->CreateTextLayout(letter.c_str(), (UINT32)letter.size(),
                                                        app.folderBrowserFormat, width, stripH, &layout);
                }
                if (layout) {
                    DWRITE_TEXT_METRICS tm{};
                    layout->GetMetrics(&tm);
                    app.brush->SetColor(active ? ink : muted);
                    app.renderTarget->DrawTextLayout(
                        D2D1::Point2F(r.left + (width - tm.width) * 0.5f,
                                      centre - tm.height * 0.5f),
                        layout, app.brush);
                    layout->Release();
                }
                if (showDot) {
                    app.brush->SetColor(dotColor);
                    float dotR = dpi(app, 3.0f);
                    app.renderTarget->FillEllipse(
                        D2D1::Ellipse(D2D1::Point2F(r.right - dpi(app, 8.0f), top + dpi(app, 8.0f)), dotR, dotR),
                        app.brush);
                }
                App::TabHit hit;
                hit.rect = r;
                hit.index = (int)i;
                app.tabHits.push_back(hit);
                continue;
            }

            // Label, ellipsis-trimmed, leaving room for the close/dot
            float labelRight = r.right - dpi(app, showClose ? 30.0f : 20.0f);
            if (app.folderBrowserFormat && labelRight > r.left + dpi(app, 12.0f)) {
                app.brush->SetColor(active ? ink : muted);
                app.renderTarget->DrawText(
                    app.tabs[i].title.c_str(), (UINT32)app.tabs[i].title.size(),
                    app.folderBrowserFormat,
                    D2D1::RectF(r.left + dpi(app, 12.0f),
                                centre - dpi(app, 9.0f),
                                labelRight, stripH),
                    app.brush);
            }

            App::TabHit hit;
            hit.rect = r;
            hit.index = (int)i;
            if (labelRight > r.left + dpi(app, 12.0f)) {
                hit.labelRect = D2D1::RectF(r.left + dpi(app, 12.0f), r.top,
                                            labelRight, r.bottom);
            }
            if (showClose) {
                float cbSize = dpi(app, 20.0f);
                float cbX = r.right - cbSize - dpi(app, 6.0f);
                float cbY = centre - cbSize * 0.5f;
                D2D1_RECT_F cb = D2D1::RectF(cbX, cbY, cbX + cbSize,
                                             cbY + cbSize);
                bool closeHover =
                    app.mouseX >= cb.left && app.mouseX <= cb.right &&
                    app.mouseY >= cb.top && app.mouseY <= cb.bottom;
                if (closeHover || !active) {
                    D2D1_COLOR_F cbBg = ink;
                    cbBg.a = closeHover ? 0.12f : 0.07f;
                    app.brush->SetColor(cbBg);
                    app.renderTarget->FillRoundedRectangle(
                        D2D1::RoundedRect(cb, dpi(app, 4.0f), dpi(app, 4.0f)),
                        app.brush);
                }
                if (showDot && !closeHover && !hovered) {
                    // status dot instead of x until the pointer commits
                    app.brush->SetColor(dotColor);
                    float dotR = dpi(app, 3.5f);
                    app.renderTarget->FillEllipse(
                        D2D1::Ellipse(
                            D2D1::Point2F((cb.left + cb.right) * 0.5f,
                                          (cb.top + cb.bottom) * 0.5f),
                            dotR, dotR),
                        app.brush);
                } else {
                    drawCloseGlyph(app, (cb.left + cb.right) * 0.5f,
                                   (cb.top + cb.bottom) * 0.5f,
                                   dpi(app, 3.6f), inkMuted);
                }
                hit.closeRect = cb;
                hit.hasClose = true;
            } else if (showDot) {
                app.brush->SetColor(dotColor);
                float dotR = dpi(app, 3.5f);
                float cx = r.right - dpi(app, 13.0f);
                app.renderTarget->FillEllipse(
                    D2D1::Ellipse(
                        D2D1::Point2F(cx, centre),
                        dotR, dotR),
                    app.brush);
            }
            app.tabHits.push_back(hit);
        }
        // A thin line between two tabs at rest gives each its place; none
        // beside the chosen tab, a hovered one or one being dragged
        if (!app.tabDragging) {
            D2D1_COLOR_F line = text;
            line.a = 0.16f;
            app.brush->SetColor(line);
            for (size_t k = 0; k + 1 < shown.size(); k++) {
                const int left = shown[k], right = shown[k + 1];
                const bool busy = left == app.activeTab || right == app.activeTab ||
                                  left == app.hoveredTab || right == app.hoveredTab;
                if (busy) continue;
                const float x = std::floor(tabLeftAt(m, left) + tabWidthAt(m, left) + gap * 0.5f);
                app.renderTarget->FillRectangle(
                    D2D1::RectF(x, centre - dpi(app, 8.0f), x + 1.0f, centre + dpi(app, 8.0f)), app.brush);
            }
        }
        app.renderTarget->PopAxisAlignedClip();

        // + new tab
        if (m.showPlus) drawPlusButton(app, m.plusX, stripH, faint, muted);
        float plusSize = dpi(app, 28.0f);
        float plusY = centre - plusSize * 0.5f;

        // Overflow chevron when compressed
        if (m.compressed) {
            float chW = dpi(app, 30.0f);
            D2D1_RECT_F chRect = D2D1::RectF(m.chevronX, plusY,
                                             m.chevronX + chW,
                                             plusY + plusSize);
            D2D1_COLOR_F chBg = text;
            chBg.a = 0.07f;
            app.brush->SetColor(chBg);
            app.renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(chRect, dpi(app, 6.0f), dpi(app, 6.0f)),
                app.brush);
            app.brush->SetColor(muted);
            float ccx = (chRect.left + chRect.right) * 0.5f;
            float ccy = (chRect.top + chRect.bottom) * 0.5f - dpi(app, 1.0f);
            float carm = dpi(app, 3.5f);
            app.renderTarget->DrawLine(
                D2D1::Point2F(ccx - carm, ccy),
                D2D1::Point2F(ccx, ccy + carm), app.brush, dpi(app, 1.2f));
            app.renderTarget->DrawLine(
                D2D1::Point2F(ccx, ccy + carm),
                D2D1::Point2F(ccx + carm, ccy), app.brush, dpi(app, 1.2f));
            App::TabHit chHit;
            chHit.rect = chRect;
            chHit.index = -3;
            app.tabHits.push_back(chHit);
        }
    }

    // Caption buttons: minimize, maximize/restore, close
    for (int b = 0; b < 3; b++) {
        D2D1_RECT_F r = captionButtonRect(app, b);
        bool hover = app.captionButtonHover == b + 1;
        bool pressed = app.captionButtonPressed == b + 1;
        if (hover || pressed) {
            D2D1_COLOR_F bg;
            if (b == 2) {
                bg = D2D1::ColorF(0.77f, 0.17f, 0.11f, pressed ? 0.8f : 1.0f);
            } else {
                bg = text;
                bg.a = pressed ? 0.12f : 0.07f;
            }
            app.brush->SetColor(bg);
            app.renderTarget->FillRectangle(r, app.brush);
        }
        D2D1_COLOR_F glyph = (b == 2 && (hover || pressed))
                                 ? D2D1::ColorF(1.0f, 1.0f, 1.0f)
                                 : text;
        float cx = (r.left + r.right) * 0.5f;
        float cy = centre;
        app.brush->SetColor(glyph);
        if (b == 0) {
            app.renderTarget->DrawLine(
                D2D1::Point2F(cx - dpi(app, 5.0f), cy),
                D2D1::Point2F(cx + dpi(app, 5.0f), cy), app.brush,
                dpi(app, 1.0f));
        } else if (b == 1) {
            float half = dpi(app, 4.5f);
            if (IsZoomed(app.hwnd)) {
                // restore: two offset squares
                float off = dpi(app, 2.0f);
                app.renderTarget->DrawRectangle(
                    D2D1::RectF(cx - half + off, cy - half - off + dpi(app, 1.0f),
                                cx + half + off - dpi(app, 1.0f), cy + half - off),
                    app.brush, dpi(app, 1.0f));
                app.brush->SetColor(stripBackground(app));
                app.renderTarget->FillRectangle(
                    D2D1::RectF(cx - half, cy - half, cx + half, cy + half),
                    app.brush);
                app.brush->SetColor(glyph);
            }
            app.renderTarget->DrawRectangle(
                D2D1::RectF(cx - half, cy - half, cx + half, cy + half),
                app.brush, dpi(app, 1.0f));
        } else {
            drawCloseGlyph(app, cx, cy, dpi(app, 4.5f), glyph);
        }
    }

    if (const auto r = themeButtonRect(app); r.right > r.left) {
        const bool active = app.showThemeChooser && app.quickThemeMenu;
        const bool hover = app.mouseX >= r.left && app.mouseX < r.right &&
                           app.mouseY >= r.top && app.mouseY < r.bottom;
        if (hover || active) {
            app.brush->SetColor(paint::alpha(text, 0.07f));
            app.renderTarget->FillRectangle(r, app.brush);
        }
        const float cx = (r.left + r.right) / 2;
        const float radius = dpi(app, 7);
        const auto circle = D2D1::Ellipse(D2D1::Point2F(cx, centre), radius, radius);
        app.brush->SetColor(active ? themeUiAccent(app.theme) : paint::alpha(text, hover ? 1.0f : 0.65f));
        app.renderTarget->DrawEllipse(circle, app.brush, dpi(app, 1.3f));
        app.renderTarget->PushAxisAlignedClip(D2D1::RectF(r.left, r.top, cx, r.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
        app.renderTarget->FillEllipse(circle, app.brush);
        app.renderTarget->PopAxisAlignedClip();
        App::TabHit hit;
        hit.rect = r;
        hit.index = -5;
        app.tabHits.push_back(hit);
    }
    // Always-on-top pin: an upright pushpin, accent-filled while pinned
    {
        D2D1_RECT_F r = pinButtonRect(app);
        bool hover = (float)app.mouseX >= r.left && (float)app.mouseX < r.right &&
                     (float)app.mouseY >= r.top && (float)app.mouseY < r.bottom;
        if (hover) {
            D2D1_COLOR_F bg = text;
            bg.a = 0.07f;
            app.brush->SetColor(bg);
            app.renderTarget->FillRectangle(r, app.brush);
        }
        float cx = (r.left + r.right) * 0.5f;
        float cy = centre - dpi(app, 1.0f);
        D2D1_COLOR_F pin = app.alwaysOnTop ? themeUiAccent(app.theme) : text;
        if (!app.alwaysOnTop && !hover) pin.a = 0.45f;
        app.brush->SetColor(pin);
        float bw = dpi(app, 3.0f);   // body half-width
        float bh = dpi(app, 4.0f);   // body half-height
        D2D1_RECT_F body = D2D1::RectF(cx - bw, cy - bh, cx + bw, cy + bh - 1);
        if (app.alwaysOnTop) {
            app.renderTarget->FillRectangle(body, app.brush);
        } else {
            app.renderTarget->DrawRectangle(body, app.brush, dpi(app, 1.0f));
        }
        // Head bar, flange, and needle
        app.renderTarget->DrawLine(
            D2D1::Point2F(cx - bw - dpi(app, 1.0f), cy - bh),
            D2D1::Point2F(cx + bw + dpi(app, 1.0f), cy - bh), app.brush,
            dpi(app, 1.2f));
        app.renderTarget->DrawLine(
            D2D1::Point2F(cx - bw - dpi(app, 2.0f), cy + bh - 1),
            D2D1::Point2F(cx + bw + dpi(app, 2.0f), cy + bh - 1), app.brush,
            dpi(app, 1.2f));
        app.renderTarget->DrawLine(
            D2D1::Point2F(cx, cy + bh - 1),
            D2D1::Point2F(cx, cy + bh + dpi(app, 4.0f)), app.brush,
            dpi(app, 1.2f));
        App::TabHit pinHit;
        pinHit.rect = r;
        pinHit.index = -4;
        app.tabHits.push_back(pinHit);
    }
}

static int switcherRows(const App& app) {
    const float room = app.height - chromeTopHeight(app) - dpi(app, 4 + 26 + 8 + 4);
    return std::min((int)app.tabs.size(), std::max(1, (int)(room / dpi(app, 32))));
}

void scrollTabSwitcher(App& app, int delta) {
    app.tabSwitcherWheel += delta;
    const int steps = app.tabSwitcherWheel / WHEEL_DELTA;
    app.tabSwitcherWheel %= WHEEL_DELTA;
    const int last = (int)app.tabs.size() - switcherRows(app);
    const int first = std::clamp(app.tabSwitcherFirst - steps, 0, last);
    if (first == app.tabSwitcherFirst) return;
    app.tabSwitcherFirst = first;
    app.tabSwitcherHover = -1;
    // A click can arrive before the invalidated menu repaints.
    int index = first;
    for (auto& hit : app.tabSwitcherHits) hit.second = index++;
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

void renderTabSwitcher(App& app) {
    if (!app.showTabSwitcher || app.tabs.size() < 2) return;
    float stripH = chromeTopHeight(app);
    float width = std::min(dpi(app, 280.0f), app.width - dpi(app, 16));
    float rowH = dpi(app, 32.0f);
    float headH = dpi(app, 26.0f);
    float padY = dpi(app, 4.0f);
    const int rows = switcherRows(app);
    const int last = (int)app.tabs.size() - rows;
    app.tabSwitcherFirst = std::clamp(app.tabSwitcherFirst, 0, last);
    float height = headH + padY * 2.0f + rowH * rows;
    float x = (float)app.width - captionButtonWidth(app) * 3.0f - width -
              dpi(app, 8.0f);
    if (x < dpi(app, 8.0f)) x = dpi(app, 8.0f);
    float y = stripH + dpi(app, 4.0f);

    D2D1_COLOR_F text = themeUiText(app.theme);
    D2D1_COLOR_F panel = stripBackground(app);
    panel.a = 0.97f;
    panel = themeUiPanel(app.theme, panel);
    D2D1_COLOR_F border = text;
    border.a = 0.12f;
    border = themeUiBorder(app.theme, border);

    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
        D2D1::RectF(x, y, x + width, y + height), dpi(app, 8.0f),
        dpi(app, 8.0f));
    app.brush->SetColor(panel);
    app.renderTarget->FillRoundedRectangle(rr, app.brush);
    app.brush->SetColor(border);
    app.renderTarget->DrawRoundedRectangle(rr, app.brush, 1.0f);

    app.tabSwitcherHits.clear();

    // Caps header: OPEN FILES - N
    if (app.themeHeaderFormat) {
        wchar_t header[96];
        swprintf_s(header, _countof(header), L"%ls \u2014 %d",
                   tr(app, "tabs.switcher.header"), (int)app.tabs.size());
        D2D1_COLOR_F headColor = text;
        headColor.a = 0.5f;
        app.brush->SetColor(headColor);
        app.renderTarget->DrawText(
            header, (UINT32)wcslen(header), app.themeHeaderFormat,
            D2D1::RectF(x + dpi(app, 14.0f), y + dpi(app, 9.0f), x + width,
                        y + headH),
            app.brush);
    }

    if (last > 0) {
        const float track = rowH * rows;
        const float thumb = std::max(dpi(app, 12), track * rows / (float)app.tabs.size());
        const float top = y + headH + padY + (track - thumb) * app.tabSwitcherFirst / last;
        paint::fillRound(app, D2D1::RectF(x + width - dpi(app, 5), top, x + width - dpi(app, 2), top + thumb),
                         dpi(app, 1.5f), paint::alpha(text, 0.4f));
    }
    for (int rowIndex = 0; rowIndex < rows; ++rowIndex) {
        const int i = app.tabSwitcherFirst + rowIndex;
        bool active = (int)i == app.activeTab;
        bool hovered = (int)i == app.tabSwitcherHover;
        float rowY = y + headH + padY + rowH * rowIndex;
        D2D1_RECT_F row = D2D1::RectF(x + dpi(app, 4.0f), rowY,
                                      x + width - dpi(app, 4.0f),
                                      rowY + rowH - dpi(app, 2.0f));
        if (active || hovered) {
            D2D1_COLOR_F rowBg = text;
            rowBg.a = active ? 0.09f : 0.05f;
            app.brush->SetColor(rowBg);
            app.renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(row, dpi(app, 5.0f), dpi(app, 5.0f)),
                app.brush);
        }
        if (active) {
            app.brush->SetColor(themeUiAccent(app.theme));
            app.renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(row.left, rowY + dpi(app, 7.0f),
                                row.left + dpi(app, 3.0f),
                                rowY + rowH - dpi(app, 9.0f)),
                    dpi(app, 1.5f), dpi(app, 1.5f)),
                app.brush);
        }
        // Document glyph
        D2D1_COLOR_F glyph = text;
        glyph.a = 0.55f;
        app.brush->SetColor(glyph);
        float gx = row.left + dpi(app, 12.0f);
        float gy = rowY + (rowH - dpi(app, 14.0f)) * 0.5f - dpi(app, 1.0f);
        app.renderTarget->DrawRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(gx, gy, gx + dpi(app, 11.0f), gy + dpi(app, 14.0f)),
                dpi(app, 2.0f), dpi(app, 2.0f)),
            app.brush, 1.0f);

        bool dirty = active ? app.unsavedNow()
                            : (app.tabs[i].editMode && app.tabs[i].editorDirty);
        bool missing = app.tabs[i].fileMissing && !app.tabs[i].path.empty();
        bool showDot = dirty || missing;
        float nameRight = row.right - dpi(app, showDot ? 66.0f : 56.0f);
        if (app.folderBrowserFormat) {
            D2D1_COLOR_F nameColor = text;
            if (!active) nameColor.a = 0.8f;
            app.brush->SetColor(nameColor);
            app.renderTarget->DrawText(
                app.tabs[i].title.c_str(), (UINT32)app.tabs[i].title.size(),
                app.folderBrowserFormat,
                D2D1::RectF(gx + dpi(app, 19.0f),
                            rowY + (rowH - dpi(app, 17.0f)) * 0.5f - 1.0f,
                            nameRight, rowY + rowH),
                app.brush);
        }
        if (showDot) {
            app.brush->SetColor(dirty ? D2D1::ColorF(0.94f, 0.56f, 0.12f)
                                      : D2D1::ColorF(0.74f, 0.36f, 0.34f));
            float dotR = dpi(app, 3.5f);
            app.renderTarget->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(row.right - dpi(app, 60.0f),
                                            rowY + rowH * 0.5f - 1.0f),
                              dotR, dotR),
                app.brush);
        }
        // Ctrl+1..9 hint
        if (i < 9 && app.folderBrowserFormat) {
            wchar_t hint[16];
            swprintf_s(hint, _countof(hint), L"Ctrl+%d", (int)i + 1);
            D2D1_COLOR_F hintColor = text;
            hintColor.a = 0.4f;
            app.brush->SetColor(hintColor);
            app.renderTarget->DrawText(
                hint, (UINT32)wcslen(hint), app.folderBrowserFormat,
                D2D1::RectF(row.right - dpi(app, 54.0f),
                            rowY + (rowH - dpi(app, 17.0f)) * 0.5f - 1.0f,
                            row.right - dpi(app, 4.0f), rowY + rowH),
                app.brush);
        }
        app.tabSwitcherHits.push_back({row, (int)i});
    }
}

// --- Tab hover card (#246) ---
//
// A pointer resting on a tab brings up a small card below the strip: the
// tab's whole name, the folder it lives in and, when the tab carries a
// dot, what the dot means. A name the strip cut short reads in full, and
// two README.md tabs from different projects stop looking alike. The
// first card waits for a dwell; once one has been up, gliding along the
// strip swaps cards almost at once. Suggested by Alex (@Lex987).

namespace {

constexpr UINT TAB_HOVER_CARD_DWELL_MS = 600;
constexpr UINT TAB_HOVER_CARD_WARM_MS = 60;
constexpr ULONGLONG TAB_HOVER_CARD_WARM_WINDOW_MS = 800;

const App::TabHit* tabHitFor(const App& app, int tab) {
    for (const App::TabHit& hit : app.tabHits) {
        if (hit.index == tab) return &hit;
    }
    return nullptr;
}

// Menus, dialogs and drags own the pointer: no card over them
bool tabHoverCardBlocked(const App& app) {
    return app.showTabSwitcher || app.showTabMenu || app.showContextMenu ||
           app.confirmExitPending || app.createRefPending || app.showHelp ||
           app.showSettings || app.showThemeChooser || app.showThemeEditor ||
           app.showShortcutEditor || app.showLightbox ||
           app.showPrintPreview || app.tabDragIndex >= 0;
}

// A zero-width space after each separator lets a long folder wrap
// between its parts rather than in the middle of a name
std::wstring breakablePath(const std::wstring& path) {
    std::wstring out;
    out.reserve(path.size() + path.size() / 4);
    for (wchar_t ch : path) {
        out += ch;
        if (ch == L'\\' || ch == L'/') out += wchar_t(0x200B);
    }
    return out;
}

// Wrapped to the card's width and cut to `maxLines`; a longer text ends
// in the format's ellipsis
IDWriteTextLayout* hoverCardLayout(App& app, const std::wstring& text,
                                   IDWriteTextFormat* format, float width,
                                   UINT32 maxLines, DWRITE_FONT_WEIGHT weight) {
    IDWriteTextLayout* layout = nullptr;
    if (text.empty() || !format ||
        FAILED(app.dwriteFactory->CreateTextLayout(
            text.c_str(), (UINT32)text.size(), format, width, 10000.0f,
            &layout)) ||
        !layout) {
        return nullptr;
    }
    useUiFontFallback(app, layout);
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
    layout->SetFontWeight(weight, {0, (UINT32)text.size()});
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    if (tm.lineCount > maxLines) {
        std::vector<DWRITE_LINE_METRICS> lines(tm.lineCount);
        UINT32 count = 0;
        if (SUCCEEDED(layout->GetLineMetrics(lines.data(), tm.lineCount,
                                             &count))) {
            float height = 0.0f;
            for (UINT32 i = 0; i < maxLines && i < count; i++) {
                height += lines[i].height;
            }
            layout->SetMaxHeight(height);
        }
    }
    return layout;
}

void hoverCardExtent(IDWriteTextLayout* layout, float& width, float& height) {
    width = height = 0.0f;
    if (!layout) return;
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    width = tm.width;
    height = std::min(tm.height, layout->GetMaxHeight());
}

}  // namespace

TabHoverCardText tabHoverCardText(const App& app, int tab) {
    TabHoverCardText card;
    if (tab < 0 || tab >= (int)app.tabs.size()) return card;
    const App::DocTab& doc = app.tabs[tab];
    card.name = doc.title;
    if (!doc.path.empty()) {
        std::wstring wide = toWide(doc.path);
        size_t sep = wide.find_last_of(L"\\/");
        if (sep != std::wstring::npos) {
            card.folder = wide.substr(0, sep);
            // A drive root keeps its separator: "C:\" rather than "C:"
            if (card.folder.size() == 2 && card.folder[1] == L':') {
                card.folder += L'\\';
            }
        }
    }
    bool active = tab == app.activeTab;
    card.dirty = active ? app.unsavedNow()
                        : (doc.editMode && doc.editorDirty);
    if (card.dirty) {
        card.status = tr(app, "tabs.card.unsaved");
    } else if (doc.fileMissing && !doc.path.empty()) {
        card.status = tr(app, "tabs.card.missing");
    }
    return card;
}

void tabHoverCardTrack(App& app, HWND hwnd, int tab) {
    // A card put away over a tab stays away until the pointer moves on
    if (tab != app.tabHoverCardQuiet) app.tabHoverCardQuiet = -1;
    if (tab >= 0 &&
        (tab == app.tabHoverCardTab || tab == app.tabHoverCardPending)) {
        return;
    }
    bool wasUp = app.tabHoverCardTab >= 0;
    if (wasUp) app.tabHoverCardHiddenAt = GetTickCount64();
    app.tabHoverCardTab = app.tabHoverCardPending = -1;
    KillTimer(hwnd, TIMER_TAB_HOVER_CARD);
    if (tab >= 0 && tab != app.tabHoverCardQuiet && tabStripVisible(app)) {
        bool warm = app.tabHoverCardHiddenAt != 0 &&
                    GetTickCount64() - app.tabHoverCardHiddenAt <
                        TAB_HOVER_CARD_WARM_WINDOW_MS;
        app.tabHoverCardPending = tab;
        SetTimer(hwnd, TIMER_TAB_HOVER_CARD,
                 warm ? TAB_HOVER_CARD_WARM_MS : TAB_HOVER_CARD_DWELL_MS,
                 nullptr);
        // The gaps between tabs belong to the caption: hear the pointer
        // slip out of the client area there
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
    }
    if (wasUp) InvalidateRect(hwnd, nullptr, FALSE);
}

void tabHoverCardDismiss(App& app, HWND hwnd) {
    int tab = app.tabHoverCardTab >= 0 ? app.tabHoverCardTab
                                       : app.tabHoverCardPending;
    if (tab < 0) return;
    KillTimer(hwnd, TIMER_TAB_HOVER_CARD);
    bool wasUp = app.tabHoverCardTab >= 0;
    app.tabHoverCardTab = app.tabHoverCardPending = -1;
    // Put away on purpose: no quick follow-up from the neighbours
    app.tabHoverCardQuiet = tab;
    app.tabHoverCardHiddenAt = 0;
    if (wasUp) InvalidateRect(hwnd, nullptr, FALSE);
}

void tabHoverCardLeave(App& app, HWND hwnd) {
    tabHoverCardTrack(app, hwnd, -1);
    app.tabHoverCardQuiet = -1;
    // The strip forgets its hover too, so no tab stays lit
    if (app.hoveredTab >= 0) {
        app.hoveredTab = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void handleTabHoverCardTimer(App& app, HWND hwnd) {
    KillTimer(hwnd, TIMER_TAB_HOVER_CARD);
    int tab = app.tabHoverCardPending;
    app.tabHoverCardPending = -1;
    if (tab < 0 || tab >= (int)app.tabs.size() || tab != app.hoveredTab) {
        return;
    }
    app.tabHoverCardTab = tab;
    InvalidateRect(hwnd, nullptr, FALSE);
}

void renderTabHoverCard(App& app) {
    app.tabHoverCardRect = D2D1::RectF(0, 0, 0, 0);
    int tab = app.tabHoverCardTab;
    if (tab < 0 || tab >= (int)app.tabs.size() || tab != app.hoveredTab ||
        !tabStripVisible(app) || tabHoverCardBlocked(app) ||
        !app.folderBrowserFormat || !app.tocFormat) {
        return;
    }
    // Only while the pointer is still on that tab
    const App::TabHit* hit = tabHitFor(app, tab);
    if (!hit || (float)app.mouseX < hit->rect.left ||
        (float)app.mouseX > hit->rect.right ||
        (float)app.mouseY < hit->rect.top ||
        (float)app.mouseY > hit->rect.bottom) {
        return;
    }
    TabHoverCardText card = tabHoverCardText(app, tab);
    // A tab without a file adds nothing unless the strip cut its title
    // short or it holds unsaved changes
    if (card.folder.empty() && card.status.empty()) {
        float room = hit->labelRect.right - hit->labelRect.left;
        if (room > 0.0f &&
            measureText(app, card.name, app.folderBrowserFormat) <= room) {
            return;
        }
    }

    float padX = dpi(app, 12.0f);
    float padY = dpi(app, 9.0f);
    float gap = dpi(app, 3.0f);
    float margin = dpi(app, 8.0f);
    float dotIndent = dpi(app, 13.0f);
    float textW = std::min(dpi(app, 420.0f),
                           (float)app.width - margin * 2.0f - padX * 2.0f);
    if (textW < dpi(app, 60.0f)) return;

    IDWriteTextLayout* name =
        hoverCardLayout(app, card.name, app.folderBrowserFormat, textW, 4,
                        DWRITE_FONT_WEIGHT_SEMI_BOLD);
    IDWriteTextLayout* folder =
        hoverCardLayout(app, breakablePath(card.folder), app.tocFormat, textW,
                        4, DWRITE_FONT_WEIGHT_NORMAL);
    IDWriteTextLayout* status =
        hoverCardLayout(app, card.status, app.tocFormat, textW - dotIndent, 2,
                        DWRITE_FONT_WEIGHT_NORMAL);
    float nameW, nameH, folderW, folderH, statusW, statusH;
    hoverCardExtent(name, nameW, nameH);
    hoverCardExtent(folder, folderW, folderH);
    hoverCardExtent(status, statusW, statusH);
    float contentW = std::max(nameW, folderW);
    if (status) contentW = std::max(contentW, statusW + dotIndent);
    float w = std::ceil(contentW) + padX * 2.0f;
    float h = padY * 2.0f + nameH + (folder ? gap + folderH : 0.0f) +
              (status ? gap + statusH : 0.0f);
    float x = std::max(margin,
                       std::min(hit->rect.left, (float)app.width - w - margin));
    float y = chromeTopHeight(app) + dpi(app, 6.0f);
    D2D1_RECT_F rect = D2D1::RectF(x, y, x + w, y + h);
    float radius = dpi(app, 8.0f);

    // A soft lift off the page underneath, then the strip's own surface
    float shadowAlpha = themeUiDark(app.theme) ? 0.30f : 0.10f;
    for (int ring = 2; ring >= 1; ring--) {
        float spread = dpi(app, (float)ring * 2.0f);
        app.brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f,
                                         shadowAlpha / (float)(ring * ring)));
        app.renderTarget->FillRoundedRectangle(
            D2D1::RoundedRect(
                D2D1::RectF(rect.left - spread, rect.top - spread * 0.5f,
                            rect.right + spread, rect.bottom + spread * 1.5f),
                radius + spread, radius + spread),
            app.brush);
    }
    D2D1_COLOR_F text = themeUiText(app.theme);
    D2D1_COLOR_F panel = stripBackground(app);
    panel.a = 1.0f;  // opaque: no page text ghosting through
    panel = themeUiPanel(app.theme, panel);
    D2D1_COLOR_F border = text;
    border.a = 0.12f;
    border = themeUiBorder(app.theme, border);
    D2D1_COLOR_F muted = text;
    muted.a = 0.62f;
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    app.brush->SetColor(panel);
    app.renderTarget->FillRoundedRectangle(rr, app.brush);
    app.brush->SetColor(border);
    app.renderTarget->DrawRoundedRectangle(rr, app.brush, 1.0f);

    float ty = y + padY;
    if (name) {
        app.brush->SetColor(text);
        app.renderTarget->DrawTextLayout(D2D1::Point2F(x + padX, ty), name,
                                         app.brush,
                                         D2D1_DRAW_TEXT_OPTIONS_CLIP);
        ty += nameH;
    }
    if (folder) {
        ty += gap;
        app.brush->SetColor(muted);
        app.renderTarget->DrawTextLayout(D2D1::Point2F(x + padX, ty), folder,
                                         app.brush,
                                         D2D1_DRAW_TEXT_OPTIONS_CLIP);
        ty += folderH;
    }
    if (status) {
        ty += gap;
        // The strip's dot, explained: orange unsaved, red-grey gone
        DWRITE_TEXT_METRICS tm{};
        status->GetMetrics(&tm);
        std::vector<DWRITE_LINE_METRICS> lines(std::max(1u, tm.lineCount));
        UINT32 count = 0;
        status->GetLineMetrics(lines.data(), (UINT32)lines.size(), &count);
        DWRITE_LINE_METRICS first = lines[0];
        float dotR = dpi(app, 3.5f);
        app.brush->SetColor(card.dirty ? D2D1::ColorF(0.94f, 0.56f, 0.12f)
                                       : D2D1::ColorF(0.74f, 0.36f, 0.34f));
        app.renderTarget->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(x + padX + dotR,
                                        ty + first.height * 0.5f),
                          dotR, dotR),
            app.brush);
        app.brush->SetColor(muted);
        app.renderTarget->DrawTextLayout(
            D2D1::Point2F(x + padX + dotIndent, ty), status, app.brush,
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    for (IDWriteTextLayout* layout : {name, folder, status}) {
        if (layout) layout->Release();
    }
    app.tabHoverCardRect = rect;
}

// --- input ---

bool tabStripMouseDown(App& app, HWND hwnd, int x, int y, bool middle) {
    // Middle clicks come straight here from the window, even in preview.
    if (app.showPrintPreview || (float)y >= chromeTopHeight(app)) return false;
    for (const App::TabHit& hit : app.tabHits) {
        if (x < hit.rect.left || x > hit.rect.right || y < hit.rect.top ||
            y > hit.rect.bottom) {
            continue;
        }
        if (hit.index == -6 || hit.index == -5) {
            if (middle || !appMenuAvailable(app) || app.showHelp || app.showThemeChooser) return true;
            if (hit.index == -6) {
                toggleCurrentFolder(app, hwnd);
            } else {
                openThemeChooser(app, true);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return true;
        }
        if (hit.index == -2) {
            // + = new tab on the start page, as Ctrl+T: pick a recent
            // file or press New document there (Ctrl+N for a quick note)
            if (!middle) tabOpenStartPage(app, hwnd);
            return true;
        }
        if (hit.index == -3) {
            if (!middle) {
                app.showTabSwitcher = !app.showTabSwitcher;
                app.tabSwitcherHover = -1;
                app.tabSwitcherFirst = app.tabSwitcherWheel = 0;
                app.tabSwitcherHits.clear();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return true;
        }
        if (hit.index == -4) {
            // Pin: toggle always-on-top for this window
            if (!middle) {
                app.alwaysOnTop = !app.alwaysOnTop;
                SetWindowPos(hwnd,
                             app.alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST,
                             0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                // Kept for the next window, as pressed (#312)
                persistAlwaysOnTop(app);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return true;
        }
        if (middle) {
            tabCloseIndex(app, hwnd, hit.index);
            return true;
        }
        if (hit.hasClose && x >= hit.closeRect.left &&
            x <= hit.closeRect.right && y >= hit.closeRect.top &&
            y <= hit.closeRect.bottom) {
            tabCloseIndex(app, hwnd, hit.index);
            return true;
        }
        tabActivate(app, hwnd, hit.index);
        if (app.activeTab != hit.index) return true;
        // Arm a potential drag: moving past the threshold starts
        // reordering, pulling away from the strip detaches the tab
        app.tabDragIndex = hit.index;
        app.tabDragging = false;
        app.tabDragOffsetX = (float)x - hit.rect.left;
        app.tabDragStartX = x;
        app.tabDragStartY = y;
        SetCapture(hwnd);
        return true;
    }
    return true;  // strip clicks never fall through to the document
}

bool tabStripVisible(const App& app) {
    return !verticalTabLayout(app) && (app.tabs.size() > 1 || (app.forceTabStrip && !app.tabs.empty()));
}

int tabContextMenuIndexAt(const App& app, float x, float y) {
    if (y < 0 || y >= chromeTopHeight(app)) return -1;
    for (const App::TabHit& hit : app.tabHits) {
        if (hit.index < 0 || hit.index >= (int)app.tabs.size()) continue;
        const auto& rect = hit.contextRect.right > hit.contextRect.left
                               ? hit.contextRect : hit.rect;
        if (x >= rect.left && x <= rect.right &&
            y >= rect.top && y <= rect.bottom) return hit.index;
    }
    return -1;
}

// --- tab context menu: right-click a tab for NPP-style close operations
// (close, close others, close left/right) plus path utilities ---

namespace {

enum TabMenuItem {
    TM_CLOSE = 0,
    TM_CLOSE_OTHERS,
    TM_CLOSE_LEFT,
    TM_CLOSE_RIGHT,
    TM_PIN,
    TM_COPY_PATH,
    TM_REVEAL,
    TM_REOPEN,
    TM_ITEM_COUNT,
};

struct TabMenuEntry {
    const char* key;         // translation key
    const wchar_t* shortcut;
    bool separatorAfter;
};

const TabMenuEntry TAB_MENU[TM_ITEM_COUNT] = {
    { "tab.menu.close",        L"Ctrl+W", false },
    { "tab.menu.close_others", L"",       false },
    { "tab.menu.close_left",   L"",       false },
    { "tab.menu.close_right",  L"",       true  },
    { "tab.menu.pin",          L"",       true  },
    { "tab.menu.copy_path",    L"",       false },
    { "ctx.reveal",            L"",       true  },
    { "tab.menu.reopen",       L"Ctrl+Shift+T", false },
};

// Below Reopen closed tab, the last few closed tabs by name, newest
// first: rows TM_ITEM_COUNT and on
constexpr int kTabMenuRecent = 5;

int tabMenuRows(const App& app) {
    return TM_ITEM_COUNT + std::min((int)app.closedTabs.size(), kTabMenuRecent);
}

// The closed tab a recent row names, as an index into app.closedTabs
int tabMenuClosedEntry(const App& app, int row) {
    return (int)app.closedTabs.size() - 1 - (row - TM_ITEM_COUNT);
}

float tabMenuItemHeight(const App& app) { return dpi(app, uiscale::rowMenu); }
float tabMenuSeparator(const App& app) { return dpi(app, uiscale::menuSeparator); }
float tabMenuWidth(const App& app) { return app.tabMenuW > 0 ? app.tabMenuW : dpi(app, 236.0f); }
float tabMenuPadding(const App& app) { return dpi(app, uiscale::menuPad); }

float tabMenuItemTop(const App& app, int index) {
    float y = tabMenuPadding(app);
    for (int i = 0; i < index; i++) {
        y += tabMenuItemHeight(app);
        if (i < TM_ITEM_COUNT && TAB_MENU[i].separatorAfter) y += tabMenuSeparator(app);
    }
    return y;
}

float tabMenuTotalHeight(const App& app) {
    return tabMenuItemTop(app, tabMenuRows(app)) + tabMenuPadding(app);
}

// A tab in [from, to) that the sweeps would close: pinned ones stay (#312)
bool sweepable(const App& app, int from, int to, int skip) {
    for (int i = std::max(from, 0); i < std::min(to, (int)app.tabs.size()); i++) {
        if (i != skip && !app.tabs[i].pinned) return true;
    }
    return false;
}

bool tabMenuItemEnabled(const App& app, int item) {
    int index = app.tabMenuIndex;
    if (index < 0 || index >= (int)app.tabs.size()) return false;
    if (item >= TM_ITEM_COUNT) return item < tabMenuRows(app);
    switch (item) {
        case TM_REOPEN:       return !app.closedTabs.empty();
        case TM_CLOSE:        return true;
        case TM_CLOSE_OTHERS: return sweepable(app, 0, (int)app.tabs.size(), index);
        case TM_CLOSE_LEFT:   return sweepable(app, 0, index, index);
        case TM_CLOSE_RIGHT:  return sweepable(app, index + 1, (int)app.tabs.size(), index);
        case TM_PIN:          return true;
        case TM_COPY_PATH:
        case TM_REVEAL:
            return !(index == app.activeTab ? app.currentFile : app.tabs[index].path).empty();
    }
    return false;
}

int tabIndexById(const App& app, int id) {
    for (size_t i = 0; i < app.tabs.size(); i++) {
        if (app.tabs[i].id == id) return (int)i;
    }
    return -1;
}

void tabBulkCloseBegin(App& app, HWND hwnd, int mode, int keepIndex) {
    if (keepIndex < 0 || keepIndex >= (int)app.tabs.size()) return;
    app.tabBulkCloseMode = mode;
    app.tabBulkKeepId = app.tabs[keepIndex].id;
    app.tabBulkCloseGroup = ++app.closedTabGroups;  // one Ctrl+Shift+T reopens them all
    tabBulkCloseStep(app, hwnd);
}

}  // namespace

void tabBulkCloseStep(App& app, HWND hwnd) {
    // Sweeps clean victims immediately; a dirty one opens the #106 dialog
    // and the sweep resumes from confirmExitAction (Keep editing aborts)
    while (app.tabBulkCloseMode) {
        int keep = tabIndexById(app, app.tabBulkKeepId);
        if (keep < 0) {
            app.tabBulkCloseMode = 0;
            return;
        }
        // Everything left of the kept tab, one by one, then everything to
        // its right; pinned tabs stay (#312)
        int victim = -1;
        for (int i = 0; app.tabBulkCloseMode != 3 && i < keep && victim < 0; i++) {
            if (!app.tabs[i].pinned) victim = i;
        }
        for (int i = keep + 1; app.tabBulkCloseMode != 2 && i < (int)app.tabs.size() && victim < 0; i++) {
            if (!app.tabs[i].pinned) victim = i;
        }
        if (victim < 0) {
            app.tabBulkCloseMode = 0;
            if (keep != app.activeTab) tabActivate(app, hwnd, keep);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        const size_t before = app.tabs.size();
        tabCloseIndex(app, hwnd, victim);
        if (app.confirmExitPending) return;  // waiting on the dialog
        if (app.tabs.size() >= before) {
            // A missing kept tab may leave a replacement launcher instead
            // of removing the victim. Do not repeatedly close that launcher.
            app.tabBulkCloseMode = 0;
            return;
        }
    }
}

void openTabMenu(App& app, int tabIndex, float x, float y) {
    // Wide enough for the longest label and its shortcut in the interface
    // language; a long closed file's name is trimmed instead
    float w = dpi(app, 235.0f);
    if (app.folderBrowserFormat) {
        const float inset = dpi(app, 12.0f);
        for (int i = 0; i <= TM_ITEM_COUNT; i++) {
            const char* key = i < TM_ITEM_COUNT ? TAB_MENU[i].key : "tab.menu.unpin";
            float need = measureText(app, tr(app, key), app.folderBrowserFormat);
            if (i < TM_ITEM_COUNT && TAB_MENU[i].shortcut[0]) {
                need += dpi(app, 24.0f) +
                        measureText(app, TAB_MENU[i].shortcut, app.folderBrowserFormat);
            }
            w = std::max(w, need + 2.0f * inset);
        }
    }
    app.tabMenuW = w;
    float h = tabMenuTotalHeight(app);
    app.tabMenuIndex = tabIndex;
    app.tabMenuX = std::max(0.0f, std::min(x, (float)app.width - w));
    app.tabMenuY = std::max(0.0f, std::min(y, (float)app.height - h));
    app.showTabMenu = true;
    app.tabMenuHover = -1;
    app.tabMenuAnimation = 0.0f;
    // The strip's own hover state stays quiet underneath
    app.hoveredTab = -1;
}

void closeTabMenu(App& app) {
    app.showTabMenu = false;
    app.tabMenuHover = -1;
    app.tabMenuAnimation = 0.0f;
}

int tabMenuItemAt(const App& app, float x, float y) {
    if (x < app.tabMenuX || x > app.tabMenuX + tabMenuWidth(app)) return -1;
    float rel = y - app.tabMenuY;
    for (int i = 0; i < tabMenuRows(app); i++) {
        float top = tabMenuItemTop(app, i);
        if (rel >= top && rel < top + tabMenuItemHeight(app)) return i;
    }
    return -1;
}

void renderTabMenu(App& app) {
    if (!app.showTabMenu) return;
    if (app.tabMenuIndex < 0 || app.tabMenuIndex >= (int)app.tabs.size()) {
        closeTabMenu(app);
        return;
    }
    if (app.tabMenuAnimation < 1.0f) {
        float prev = app.tabMenuAnimation;
        app.tabMenuAnimation = std::min(1.0f, app.tabMenuAnimation + 0.25f);
        if (app.tabMenuAnimation != prev)
            InvalidateRect(app.hwnd, nullptr, FALSE);
    }
    float anim = app.tabMenuAnimation;

    float x = app.tabMenuX;
    float y = app.tabMenuY;
    float w = tabMenuWidth(app);
    float h = tabMenuTotalHeight(app);
    paint::menuPanel(app, D2D1::RectF(x, y, x + w, y + h), anim);

    app.tabMenuHover = tabMenuItemAt(app, (float)app.mouseX, (float)app.mouseY);

    float pad = tabMenuPadding(app);
    float itemH = tabMenuItemHeight(app);
    for (int i = 0; i < tabMenuRows(app); i++) {
        float top = y + tabMenuItemTop(app, i);
        bool enabled = tabMenuItemEnabled(app, i);
        const D2D1_RECT_F row = D2D1::RectF(x + pad, top, x + w - pad, top + itemH);
        if (i >= TM_ITEM_COUNT) {
            // A recently closed tab: its name, set in under the command
            const App::ClosedTab& closed = app.closedTabs[tabMenuClosedEntry(app, i)];
            std::wstring name = titleForPath(app, closed.path);
            if (closed.editorDirty) name += L" \x2022";
            paint::menuRow(app, row, name.c_str(), nullptr, i == app.tabMenuHover, enabled, anim * 0.8f,
                           dpi(app, uiscale::sp16));
            continue;
        }
        const bool unpin = i == TM_PIN && app.tabs[app.tabMenuIndex].pinned;
        const wchar_t* label = tr(app, unpin ? "tab.menu.unpin" : TAB_MENU[i].key);
        paint::menuRow(app, row, label, TAB_MENU[i].shortcut, i == app.tabMenuHover, enabled, anim);
        if (TAB_MENU[i].separatorAfter) paint::menuSeparator(app, x + pad, x + w - pad, top + itemH, anim);
    }
}

bool tabMenuMouseDown(App& app, HWND hwnd, int x, int y) {
    if (!app.showTabMenu) return false;
    int item = tabMenuItemAt(app, (float)x, (float)y);
    int index = app.tabMenuIndex;
    closeTabMenu(app);
    app.swallowNextMouseUp = true;
    InvalidateRect(hwnd, nullptr, FALSE);
    if (item < 0 || index < 0 || index >= (int)app.tabs.size()) return true;
    // Re-validate against the surviving tab row (indices can shift while
    // the menu is up only via external means; the guard is cheap)
    App& a = app;
    if (item >= TM_ITEM_COUNT) {
        if (tabMenuItemEnabled(a, item)) tabReopenClosed(a, hwnd, tabMenuClosedEntry(a, item));
        return true;
    }
    const std::string& path = index == a.activeTab ? a.currentFile : a.tabs[index].path;
    switch (item) {
        case TM_REOPEN:
            tabReopenClosed(a, hwnd);
            break;
        case TM_CLOSE:
            if (tabMenuItemEnabled(a, TM_CLOSE)) tabCloseIndex(a, hwnd, index);
            break;
        case TM_CLOSE_OTHERS:
            if (tabMenuItemEnabled(a, TM_CLOSE_OTHERS)) tabBulkCloseBegin(a, hwnd, 1, index);
            break;
        case TM_CLOSE_LEFT:
            if (tabMenuItemEnabled(a, TM_CLOSE_LEFT)) tabBulkCloseBegin(a, hwnd, 2, index);
            break;
        case TM_CLOSE_RIGHT:
            if (tabMenuItemEnabled(a, TM_CLOSE_RIGHT)) tabBulkCloseBegin(a, hwnd, 3, index);
            break;
        case TM_PIN:
            tabSetPinned(a, hwnd, index, !a.tabs[index].pinned);
            break;
        case TM_COPY_PATH:
            copyFilePath(a, hwnd, path);
            break;
        case TM_REVEAL: {
            std::wstring fullPath = absoluteFilePath(path);
            if (!fullPath.empty()) {
                std::wstring params = L"/select,\"" + fullPath + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe",
                              params.c_str(), nullptr, SW_SHOWNORMAL);
            }
            break;
        }
    }
    return true;
}

// --- drag ghost: a layered popup card that follows the cursor while a
// tab is pulled clear of the strip, so the detach reads as a motion
// instead of a jump ---

namespace {

const wchar_t* kGhostClass = L"TintaTabGhost";

COLORREF toColorref(const D2D1_COLOR_F& c) {
    return RGB((BYTE)(c.r * 255.0f + 0.5f), (BYTE)(c.g * 255.0f + 0.5f),
               (BYTE)(c.b * 255.0f + 0.5f));
}

void ghostDestroy(App& app) {
    if (app.tabGhostWnd) {
        DestroyWindow(app.tabGhostWnd);
        app.tabGhostWnd = nullptr;
    }
}

// Paints the tab card into a premultiplied ARGB surface and shows it via
// UpdateLayeredWindow (GDI text writes alpha 0, so alpha is rebuilt from
// rounded-rect membership afterwards)
void ghostCreate(App& app, const std::wstring& title, int screenX,
                 int screenY) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kGhostClass;
        RegisterClassExW(&wc);
        registered = true;
    }

    int width = (int)dpi(app, 190.0f);
    int height = (int)dpi(app, 34.0f);
    float radius = dpi(app, 8.0f);

    app.tabGhostWnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
            WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        kGhostClass, L"", WS_POPUP, screenX, screenY, width, height, nullptr,
        nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!app.tabGhostWnd) return;

    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;  // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits,
                                   nullptr, 0);
    if (dib && bits) {
        HGDIOBJ oldBitmap = SelectObject(memory, dib);
        memset(bits, 0, (size_t)width * height * 4);

        // Card: strip-colored fill, subtle border
        HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1,
                                         (int)(radius * 2), (int)(radius * 2));
        HBRUSH fill = CreateSolidBrush(toColorref(tabStripBackground(app)));
        FillRgn(memory, region, fill);
        D2D1_COLOR_F borderColor = themeUiBorder(app.theme, themeUiText(app.theme));
        HBRUSH border = CreateSolidBrush(toColorref(borderColor));
        FrameRgn(memory, region, border, 1, 1);
        DeleteObject(fill);
        DeleteObject(border);
        DeleteObject(region);

        // Title
        HFONT font = CreateFontW(-(int)dpi(app, 13.0f), 0, 0, 0, FW_NORMAL,
                                 FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                 paint::uiFace());
        HGDIOBJ oldFont = SelectObject(memory, font);
        SetBkMode(memory, TRANSPARENT);
        SetTextColor(memory, toColorref(themeUiText(app.theme)));
        RECT textRect = {(int)dpi(app, 12.0f), 0,
                         width - (int)dpi(app, 10.0f), height};
        DrawTextW(memory, title.c_str(), (int)title.size(), &textRect,
                  DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                      DT_NOPREFIX);
        SelectObject(memory, oldFont);
        DeleteObject(font);

        // Rebuild alpha: opaque inside the rounded card, clear outside
        uint32_t* pixels = static_cast<uint32_t*>(bits);
        float rr = radius;
        for (int py = 0; py < height; py++) {
            for (int px = 0; px < width; px++) {
                float dx = 0.0f, dy = 0.0f;
                if (px < rr && py < rr) { dx = rr - px; dy = rr - py; }
                else if (px >= width - rr && py < rr) { dx = px - (width - 1 - rr); dy = rr - py; }
                else if (px < rr && py >= height - rr) { dx = rr - px; dy = py - (height - 1 - rr); }
                else if (px >= width - rr && py >= height - rr) { dx = px - (width - 1 - rr); dy = py - (height - 1 - rr); }
                bool inside = dx * dx + dy * dy <= rr * rr;
                uint32_t& p = pixels[(size_t)py * width + px];
                p = inside ? (p | 0xFF000000u) : 0u;
            }
        }

        POINT source = {0, 0};
        POINT position = {screenX, screenY};
        SIZE size = {width, height};
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 235, AC_SRC_ALPHA};
        UpdateLayeredWindow(app.tabGhostWnd, screen, &position, &size,
                            memory, &source, 0, &blend, ULW_ALPHA);
        SelectObject(memory, oldBitmap);
        DeleteObject(dib);
    }
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    ShowWindow(app.tabGhostWnd, SW_SHOWNOACTIVATE);
}

void ghostMoveTo(App& app, int screenX, int screenY) {
    if (!app.tabGhostWnd) return;
    SetWindowPos(app.tabGhostWnd, HWND_TOPMOST, screenX, screenY, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
}

// Close the dragged tab locally after it moved elsewhere
void dragCloseLocal(App& app, HWND hwnd, int index) {
    if (index < 0 || index >= (int)app.tabs.size()) return;
    if ((int)app.tabs.size() <= 1) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        return;
    }
    // A transferred tab is clean; use the same guarded neighbor selection
    // and launcher fallback as a normal close. It lives on elsewhere, so
    // there is nothing to reopen here
    tabCloseIndex(app, hwnd, index, TabClose::Internal);
}

}  // namespace

void tabDragMove(App& app, HWND hwnd, int x, int y) {
    if (app.tabDragIndex < 0) return;
    if (app.tabDragIndex >= (int)app.tabs.size()) {
        tabDragEnd(app, hwnd, x, y);
        return;
    }

    if (!app.tabDragging) {
        if (std::abs(x - app.tabDragStartX) < (int)dpi(app, 6.0f) &&
            std::abs(y - app.tabDragStartY) < (int)dpi(app, 6.0f)) {
            return;
        }
        app.tabDragging = true;
    }

    int index = app.tabDragIndex;
    bool active = index == app.activeTab;
    bool dirty = active ? app.unsavedNow()
                        : (app.tabs[index].editMode &&
                           app.tabs[index].editorDirty);
    const std::string& path = active ? app.currentFile : app.tabs[index].path;
    bool detachable = !app.readOnly && !dirty && !path.empty() && std::ifstream(toWide(path)).good();

    // Clear of the strip: the tab floats as a ghost card until release
    float stripH = chromeTopHeight(app);
    bool outside = (float)y > stripH + dpi(app, 48.0f) ||
                   (float)y < -dpi(app, 48.0f);
    if (outside && detachable) {
        POINT screen = {x, y};
        ClientToScreen(hwnd, &screen);
        // Keep the cursor on the card even when the tab was wider than it
        int grab = std::min((int)app.tabDragOffsetX,
                            (int)dpi(app, 166.0f));
        int ghostX = screen.x - std::max(grab, (int)dpi(app, 12.0f));
        int ghostY = screen.y - (int)dpi(app, 17.0f);
        if (!app.tabDragDetached) {
            app.tabDragDetached = true;
            ghostCreate(app, app.tabs[index].title, ghostX, ghostY);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else {
            ghostMoveTo(app, ghostX, ghostY);
        }
        return;
    }
    if (app.tabDragDetached) {
        // Back over the strip: the tab snaps home and reordering resumes
        app.tabDragDetached = false;
        ghostDestroy(app);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    // Reorder: the dragged tab claims the slot under the pointer, a pinned
    // tab among the pinned and another among the others (#312)
    StripMetrics m = stripMetrics(app);
    int slot;
    if (app.tabs[app.tabDragIndex].pinned) {
        if (!m.visiblePinned) return;
        slot = m.firstPinned + (int)(((float)x - m.tabsLeft) / (m.pinnedWidth + m.gap));
        slot = std::clamp(slot, m.firstPinned, m.firstPinned + m.visiblePinned - 1);
    } else {
        slot = m.firstVisible + (int)(((float)x - m.unpinnedLeft) / (m.tabWidth + m.gap));
        slot = std::clamp(slot, m.firstVisible, m.firstVisible + std::max(m.visibleCount, 1) - 1);
    }
    if (slot != app.tabDragIndex) {
        App::DocTab moved = std::move(app.tabs[app.tabDragIndex]);
        app.tabs.erase(app.tabs.begin() + app.tabDragIndex);
        app.tabs.insert(app.tabs.begin() + slot, std::move(moved));
        // The dragged tab is the active one (the press activated it)
        app.activeTab = slot;
        app.tabDragIndex = slot;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void tabDragEnd(App& app, HWND hwnd, int x, int y) {
    if (app.tabDragIndex < 0) return;
    int index = app.tabDragIndex;
    bool detached = app.tabDragDetached;
    app.tabDragIndex = -1;
    app.tabDragging = false;
    app.tabDragDetached = false;
    ghostDestroy(app);
    if (GetCapture() == hwnd) ReleaseCapture();

    if (detached && index < (int)app.tabs.size()) {
        bool active = index == app.activeTab;
        const std::string& path =
            active ? app.currentFile : app.tabs[index].path;
        POINT screen = {x, y};
        ClientToScreen(hwnd, &screen);
        // The file may have disappeared after the drag was armed.
        if (!std::ifstream(toWide(path))) {
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        // Dropped onto another Tinta window: the tab moves there
        HWND under = WindowFromPoint(screen);
        HWND root = under ? GetAncestor(under, GA_ROOT) : nullptr;
        wchar_t className[16] = {};
        if (root && root != hwnd &&
            GetClassNameW(root, className, _countof(className)) &&
            wcscmp(className, L"Tinta") == 0) {
            if (tabSendDrop(root, path, screen)) {
                SetForegroundWindow(root);
                dragCloseLocal(app, hwnd, index);
            }
        } else if (app.tabs.size() > 1) {
            // Once clear of the strip, releasing over our own document
            // also tears the tab off. Returning to the strip cancels the
            // detached state in tabDragMove before we reach this branch.
            wchar_t exePath[MAX_PATH];
            if (GetModuleFileNameW(nullptr, exePath, MAX_PATH)) {
                std::wstring args = L"--cascade --tabbed --pos " +
                    std::to_wstring(screen.x - (int)dpi(app, 120.0f)) + L" " +
                    std::to_wstring(screen.y - (int)dpi(app, 20.0f)) + L" \"" +
                    toWide(path) + L"\"";
                if ((INT_PTR)ShellExecuteW(nullptr, L"open", exePath, args.c_str(),
                                          nullptr, SW_SHOWNORMAL) > 32) {
                    dragCloseLocal(app, hwnd, index);
                }
            }
        }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void tabWindowDropMerge(App& app, HWND hwnd) {
    if (app.readOnly) return;
    // A tabless window dropped so the cursor lands on another Tinta
    // window's tab strip donates its document there (Notepad-style);
    // multi-tab windows hand tabs over through per-tab drags instead
    if (app.tabs.size() != 1) return;
    if (app.unsavedNow()) return;
    const std::string& path = app.currentFile;
    if (path.empty()) return;

    POINT cursor;
    if (!GetCursorPos(&cursor)) return;
    HWND target = nullptr;
    // Top-level Tinta windows in z-order; the first one under the cursor
    // (other than us) is the drop candidate
    for (HWND w = FindWindowExW(nullptr, nullptr, L"Tinta", nullptr); w;
         w = FindWindowExW(nullptr, w, L"Tinta", nullptr)) {
        if (w == hwnd || !IsWindowVisible(w) || IsIconic(w)) continue;
        RECT r;
        if (!GetWindowRect(w, &r) || !PtInRect(&r, cursor)) continue;
        // Only the strip band counts as a drop zone; anywhere lower is
        // an ordinary overlapping window placement
        UINT targetDpi = GetDpiForWindow(w);
        if (cursor.y > r.top + MulDiv(46, (int)targetDpi, 96)) break;
        target = w;
        break;
    }
    if (!target) return;

    if (tabSendDrop(target, path, cursor)) {
        SetForegroundWindow(target);
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
}

void tabDragCancel(App& app, HWND hwnd) {
    if (app.tabDragIndex < 0) return;
    app.tabDragIndex = -1;
    app.tabDragging = false;
    app.tabDragDetached = false;
    ghostDestroy(app);
    if (GetCapture() == hwnd) ReleaseCapture();
    InvalidateRect(hwnd, nullptr, FALSE);
}

bool tabSwitcherMouseDown(App& app, HWND hwnd, int x, int y) {
    if (!app.showTabSwitcher) return false;
    for (const auto& [rect, index] : app.tabSwitcherHits) {
        if (x >= rect.left && x <= rect.right && y >= rect.top &&
            y <= rect.bottom) {
            app.showTabSwitcher = false;
            tabActivate(app, hwnd, index);
            return true;
        }
    }
    app.showTabSwitcher = false;
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

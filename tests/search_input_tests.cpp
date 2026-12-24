#include "d2d_init.h"
#include "editor.h"
#include "editrail.h"
#include "input.h"
#include "keystroke.h"
#include "overlays.h"
#include "render.h"
#include "search.h"
#include "settings.h"
#include "tableedit.h"
#include "utils.h"
#include "clipboard_snapshot.h"
#include "ui_frame.h"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <memory>

namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}
void key(App& app, unsigned vk, unsigned ch = 0, bool control = false, bool shift = false) {
    keystroke(app, vk, {control, shift}, (wchar_t)ch);
}
void type(App& app, const std::wstring& text) {
    typeKeys(app, text);
}
void click(App& app, float x, float y) {
    LPARAM pt = MAKELPARAM(static_cast<int>(x), static_cast<int>(y));
    handleMouseDown(app, app.hwnd, MK_LBUTTON, pt);
    handleMouseUp(app, app.hwnd, 0, pt);
}
void paint(App& app) {
    app.searchAnimation = 1;
    app.cursorBlinkOn = true;
    app.renderTarget->BeginDraw();
    renderEditor(app, editorPaneWidth(app));
    renderSearchOverlay(app);
    check(SUCCEEDED(app.renderTarget->EndDraw()), "editor and search paint");
}
void query(App& app, const std::wstring& text) {
    focusSearchInput(app, false);
    key(app, 'A', 1, true);
    key(app, VK_BACK, 8);
    type(app, text);
}
void toggleScope(App& app) {
    paint(app);
    const auto button = app.searchScopeButton;
    check(button.right > button.left && button.right < app.searchFields[0].textRect.left,
          "Selection has its own target beside the query");
    click(app, (button.left + button.right)/2, (button.top + button.bottom)/2);
}

void selectionSearch(App& app) {
    const auto original = app.editorText;
    const auto start = original.find(L"mango MANGO");
    check(start != std::wstring::npos, "the selection fixture is present");
    if (start == std::wstring::npos) return;
    auto select = [&](size_t a, size_t b) {
        closeSearchInput(app);
        app.editorHasSelection = true;
        app.editorSelStart = a;
        app.editorSelEnd = app.editorCursorPos = b;
        app.replaceText.clear();
        key(app, 'F', 6, true);
    };
    select(start + 11, start);
    type(app, L"mango");
    check(app.editorSearchMatches.size() == 2 && app.editorSearchMatches[0].startPos == start,
          "backward selection bounds both ends, case-insensitive, in absolute offsets");
    key(app, VK_F3);
    check(app.editorCursorPos == start + 6, "next match stays inside");
    key(app, VK_F3);
    check(app.editorCursorPos == start, "next wraps within the selection");
    key(app, 'H', 8, true);
    key(app, VK_TAB, 9);
    type(app, L"pineapple");
    key(app, VK_RETURN, 13);
    check(app.editorSearchMatches.size() == 1 && app.editorSearchMatches[0].startPos == start + 10,
          "the selection grows with a longer replacement");
    key(app, 'A', 1, true);
    type(app, L"x");
    key(app, VK_RETURN, 10, true);
    check(app.editorText == std::wstring(original).replace(start, 11, L"pineapple x"),
          "Replace All preserves both sides after replacing one");
    check(app.searchScope.enabled && app.searchScope.end == start + 11, "the range contracts too");
    toggleScope(app);
    check(!app.searchScope.enabled && app.editorSearchMatches.size() > 1 && app.replaceFieldActive,
          "the whole document is one click away without losing Replace focus");
    toggleScope(app);
    check(app.searchScope.enabled && app.editorSearchMatches.empty(), "the original scope returns");

    app.editorText = L"aaaaaa";
    rebuildLineStarts(app);
    select(1, 5);
    type(app, L"aa");
    check(app.editorSearchMatches.size() == 2 && app.editorSearchMatches.front().startPos == 1 &&
          app.editorSearchMatches.back().startPos == 3, "a partial match to the left cannot consume a selected one");
    key(app, 'H', 8, true);
    key(app, VK_RETURN, 10, true);
    key(app, VK_RETURN, 10, true);
    check(app.editorText == L"aa" && app.editorSearchMatches.empty(), "an emptied range stays empty");

    app.editorText = L"aa aa aa";
    rebuildLineStarts(app);
    select(3, 5);
    type(app, L"aa");
    key(app, 'H', 8, true);
    app.editorText = L"aa";
    rebuildLineStarts(app);
    key(app, VK_RETURN, 10, true);
    check(app.editorText == L"aa" && !app.showSearch, "stale offsets cannot widen Replace All after a reload");

    app.editorText = original;
    app.editorCursorPos = 0;
    app.editorHasSelection = app.editorDirty = false;
    app.undoStack.clear();
    app.redoStack.clear();
    rebuildLineStarts(app);
    editorReparse(app);
    ensureLayoutComplete(app);
}

void fieldEditing(App& app) {
    const auto source = app.editorText;
    key(app, 'H', 8, true);
    check(app.searchActive && app.searchReplaceMode,
          "Ctrl+H focuses Find and consumes only the opening keystroke");
    type(app, L"abc"); key(app, VK_LEFT); type(app, L"X");
    check(app.searchQuery == L"abXc", "Left moves inside Find before insertion");
    key(app, VK_HOME); key(app, VK_DELETE);
    key(app, VK_END); key(app, VK_BACK, 8);
    check(app.searchQuery == L"bX", "Home/End and Delete/Backspace edit at the caret");
    key(app, VK_HOME); key(app, VK_RIGHT, 0, false, true); type(app, L"Z");
    check(app.searchQuery == L"ZX", "Shift selection is replaced by typing");
    key(app, VK_TAB, 9); type(app, L"abc"); key(app, VK_LEFT); type(app, L"X");
    check(app.replaceText == L"abXc", "Replace has independent caret editing");
    key(app, VK_TAB, 9, false, true);
    check(!app.replaceFieldActive, "Shift+Tab returns to Find");
    check(app.editorText == source, "field edits cannot leak into source");

    query(app, L"A\xd83d\xde00" L"e\x0301\x4e2d");
    key(app, VK_LEFT); key(app, VK_BACK, 8);
    check(app.searchQuery == L"A\xd83d\xde00\x4e2d", "Backspace deletes a combining cluster");
    key(app, VK_BACK, 8);
    check(app.searchQuery == L"A\x4e2d", "Backspace deletes an entire surrogate pair");
    key(app, VK_DELETE);
    check(app.searchQuery == L"A", "Delete handles a Chinese character");
    query(app, L"one two"); key(app, VK_HOME); key(app, VK_RIGHT, 0, true);
    check(app.searchFields[0].caret == 4, "Ctrl+Right moves to the next word");
    key(app, VK_BACK, 8, true);
    check(app.searchQuery == L"two", "Ctrl+Backspace removes the preceding word");

    // Preserve the user's clipboard, including non-text formats. The snapshot
    // restores it when it goes out of scope, before the check below.
    const std::wstring before = clipboardLine(app.hwnd);
    if (ClipboardSnapshot clipboard(app.hwnd); !clipboard.captured) {
        check(false, "clipboard can be preserved for editing tests");
    } else {
        query(app, L"copy me"); key(app, 'A', 1, true); key(app, 'C', 3, true);
        check(clipboardLine(app.hwnd) == L"copy me", "copy puts the selected field text on the clipboard");
        key(app, VK_END); key(app, 'V', 22, true);
        check(app.searchQuery == L"copy mecopy me", "paste inserts at the search caret");
        key(app, 'A', 1, true); key(app, 'X', 24, true);
        check(app.searchQuery.empty(), "cut removes the selected search text");
        key(app, VK_TAB); key(app, 'A', 1, true); key(app, 'V', 22, true);
        check(app.replaceText == L"copy mecopy me", "paste replaces the replacement selection");
    }
    check(clipboardLine(app.hwnd) == before, "clipboard restored");

    for (int theme : {0, 5}) for (bool wrap : {false, true})
    for (float scale : {1.0f, 1.5f})
    for (bool preview : {false, true}) for (int width : {650, 1050}) {
        app.editorWordWrap = wrap; app.contentScale = scale; applyTheme(app, theme);
        app.editorShowPreview = preview; app.width = width;
        query(app, L""); paint(app);
        D2D1_POINT_2F caret{};
        check(searchInputCaretPoint(app, caret) && !sourceEditorHasFocus(app) &&
              caret.x == app.searchFields[0].textRect.left, "empty field owns a visible caret position");
        type(app, std::wstring(150, L'W')); paint(app);
        check(app.searchFields[0].scrollX > 0 && searchInputCaretPoint(app, caret) &&
              caret.x <= app.searchFields[0].textRect.right, "long query keeps its caret inside the field");
        key(app, VK_HOME); paint(app);
        check(app.searchFields[0].scrollX == 0, "Home scrolls a long field back to its start");
        check(app.searchFields[1].textRect.right-app.searchFields[1].textRect.left > 60,
              "narrow/full editor preserves replacement input width");
    }
    app.width = 1050; app.editorShowPreview = true; app.editorWordWrap = false;
    app.contentScale = 1; applyTheme(app, 0);
    query(app, L"abcd"); paint(app);
    auto rect = app.searchFields[0].textRect;
    click(app, rect.left, rect.top+2);
    type(app, L"X");
    check(app.searchQuery == L"Xabcd", "mouse places Find caret at the start");
    paint(app); rect = app.searchFields[0].textRect;
    handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(static_cast<int>(rect.left), static_cast<int>(rect.top+2)));
    handleMouseMove(app, app.hwnd, MAKELPARAM(static_cast<int>(rect.right), static_cast<int>(rect.top+2)));
    handleMouseUp(app, app.hwnd, 0, 0);
    type(app, L"selected");
    check(app.searchQuery == L"selected" && app.searchSelectingField == -1 && GetCapture() != app.hwnd,
          "mouse drag selects text and releases capture");
    D2D1_POINT_2F imePoint{};
    check(searchInputCaretPoint(app, imePoint) && imePoint.y == app.searchFields[0].textRect.bottom,
          "IME candidate anchor follows the active Find field");
    key(app, VK_ESCAPE, 27);
    check(!app.showSearch && sourceEditorHasFocus(app), "Escape returns typing to source");
}
void touchFields(App& app) {
    const auto source = app.editorText;
    key(app, 'H', 8, true);
    for (int width : {650, 1050}) for (float scale : {1.0f, 1.5f}) {
        app.width = width; app.contentScale = scale;
        paint(app);
        for (int field : {0, 1}) {
            releaseSearchInput(app);
            const auto rect = app.searchFields[field].textRect;
            check(searchInputMouseDown(app, app.hwnd, rect.left, rect.top + 2, true),
                  "touch press is handled by the chosen search field");
            check(app.searchActive && app.replaceFieldActive == (field == 1) &&
                      app.searchFields[field].caret == 0 && app.searchSelectingField == field,
                  "touch places the Find/Replace caret before requesting the keyboard");
            searchInputMouseUp(app);
            check(app.searchSelectingField == -1 && GetCapture() != app.hwnd,
                  "touch field selection releases capture");
            const auto before = field ? app.replaceText : app.searchQuery;
            type(app, L"Z");
            check((field ? app.replaceText : app.searchQuery) == L"Z" + before &&
                      app.editorText == source,
                  "typing after a touch edits only the chosen field");
        }
        check(!searchInputMouseDown(app, app.hwnd, -20, -20, true),
              "a touch outside the inputs is not consumed as a field press");
    }
    app.width = 1050; app.contentScale = 1;
    closeSearchInput(app);
    check(!searchInputMouseDown(app, app.hwnd, 0, 0, true), "hidden Find ignores touch input");
    exitEditMode(app);
    key(app, 'F', 6, true);
    paint(app);
    const auto rect = app.searchFields[0].textRect;
    check(searchInputMouseDown(app, app.hwnd, rect.left, rect.top + 2, true) &&
              app.searchActive && !app.editMode, "viewer Find accepts touch without entering editing");
    searchInputMouseUp(app);
    closeSearchInput(app);
    enterEditMode(app);
    // The hidden harness window deliberately cannot show the actual InputPane.
    // Windows promotion and visible keyboard behavior require the device fixture.
}
void focusTransfers(App& app) {
    auto reset = [&]() {
        closeSearchInput(app); tableEditCancel(app);
        app.lastClickTime = {}; app.clickCount = 0;
        app.editMode = false; // Explicitly reload the fixture, not resume a live preview.
        enterEditMode(app); app.editorShowPreview = true; app.editorScrollY = app.scrollY = 0;
        editorReparse(app); ensureLayoutComplete(app);
    };
    auto openCell = [&]() {
        ensureLayoutComplete(app);
        for (const auto& cell : app.tableCellRects) if (cell.row == 1 && cell.col == 0) {
            auto rect = cell.rect;
            click(app, documentViewportX(app)+(rect.left+rect.right)/2-app.scrollX,
                  (rect.top+rect.bottom)/2-app.scrollY);
            key(app,VK_END,0,true); // Mouse placement now honors the clicked position (#236).
            return app.tableEditActive;
        }
        return false;
    };
    for (bool tab : {false, true}) {
        reset(); check(openCell(), "rendered body cell opens");
        type(app, L"Q");
        if (tab) { key(app, VK_TAB, 9); type(app, L"R"); }
        click(app, 180, chromeTopHeight(app)+16);
        auto source = app.editorText; size_t pos = app.editorCursorPos;
        type(app, L"X"); source.insert(pos, L"X");
        check(app.editorText == source && !app.tableEditActive && sourceEditorHasFocus(app),
              "cell/source transfer commits before hit testing, with and without Tab");
        check(app.editorText.find(L"alphaQ") != std::wstring::npos &&
              (!tab || app.editorText.find(L"betaR") != std::wstring::npos), "pending cells survive source focus transfer");
        key(app, 'Z', 26, true);
        check(app.editorText.find(L"alphaQ") != std::wstring::npos &&
              app.editorText.size()+1 == source.size(), "Undo after transfer removes source typing independently");
    }
    reset(); check(openCell(), "cell opens before search shortcut"); type(app, L"Q");
    D2D1_POINT_2F imePoint{};
    check(tableEditCaretPoint(app, imePoint) && imePoint.x > documentViewportX(app),
          "table IME anchor stays in the preview cell");
    key(app, 'H', 8, true); type(app, L"alpha");
    check(app.searchQuery == L"alpha" && !app.tableEditActive && app.editorText.find(L"alphaQ") != std::wstring::npos,
          "Ctrl+H commits the cell and routes immediate typing to Find");
    paint(app);
    click(app, 180, chromeTopHeight(app)+185);
    auto source = app.editorText; size_t pos = app.editorCursorPos; type(app, L"X"); source.insert(pos,L"X");
    check(app.editorText == source && !app.searchActive && app.showSearch,
          "source click releases Find focus while leaving it visible");
    key(app, 'F', 6, true);
    check(app.searchActive && !app.searchReplaceMode, "Ctrl+F refocuses an already visible bar");
    key(app, VK_ESCAPE);
    // The text has the keys again and the bar is still visible (#356).
    for (unsigned shortcut : {'F', 'H'}) {
        reset();
        keystroke(app, shortcut, {true});
        type(app, L"lantern");
        paint(app);
        D2D1_POINT_2F point{};
        check(editorCaretPoint(app, point), "the first match has a caret position");
        click(app, point.x + 10, point.y + 6);
        const size_t caret = app.editorCursorPos;
        const size_t start = app.editorText.find(L"lantern");
        check(app.showSearch && !app.searchActive && caret > start && caret < start + 7,
              "clicking inside the first match returns focus to the source");
        auto text = app.editorText;
        type(app, L"x");
        text.insert(caret, L"x");
        keystroke(app, VK_ESCAPE);
        check(!app.showSearch && !app.searchReplaceMode && app.editorSearchMatches.empty() &&
              app.searchLast.query == L"lantern", "Esc closes the bar and remembers the search for F3");
        check(app.editMode && !app.confirmExitPending && !app.escPressedOnce && app.editorDirty &&
              app.editorText == text && app.editorCursorPos == caret + 1,
              "Esc leaves the edit and caret in place without asking to exit");
        type(app, L"k");
        text.insert(caret + 1, L"k");
        check(app.editorText == text, "typing continues at the match");
        keystroke(app, VK_ESCAPE);
        check(app.confirmExitPending, "the next Esc still protects unsaved changes");
        confirmExitAction(app, app.hwnd, 3);
    }
    reset(); check(openCell(), "cell opens for Shift+Tab and Escape");
    key(app, VK_TAB); key(app, VK_TAB, 0, false, true);
    check(app.tableEditActive && app.tableEditRow == 1 && app.tableEditCol == 0, "table Tab/Shift+Tab remain cell navigation");
    type(app, L"cancel"); key(app, VK_ESCAPE);
    check(app.editorText.find(L"alphacancel") == std::wstring::npos, "Escape discards an uncommitted cell edit");

    // Enter still replaces literal matches with the toggle off.
    key(app, 'H', 8, true); query(app, L"beta"); key(app, VK_TAB); key(app, 'A', 1, true);
    type(app, L"replaced"); key(app, VK_RETURN, 13);
    check(app.editorText.find(L"replaced") != std::wstring::npos, "Enter replaces the current match");
    app.currentFile = std::filesystem::absolute("find-table-focus-save.md").string();
    // This checks normal-save focus, not deleted-file recovery. A missing
    // original now intentionally opens Save As; create the destination first.
    std::ofstream(app.currentFile, std::ios::binary) << toUtf8(app.editorText);
    key(app, 'S', 19, true);
    std::ifstream saved(app.currentFile, std::ios::binary);
    std::string savedText{std::istreambuf_iterator<char>(saved), std::istreambuf_iterator<char>()};
    check(!app.editorDirty && savedText == toUtf8(app.editorText) && app.searchActive,
          "Ctrl+S saves actual source while Find/Replace retains focus");
    closeSearchInput(app); app.editMode = false; app.layoutDirty = true;
    key(app, 'F', 6, true); type(app, L"abc"); key(app,VK_LEFT); type(app,L"X");
    check(app.searchQuery == L"abXc", "viewer Find shares caret editing");
    key(app,VK_ESCAPE);
}
}
// The matches are places in the text as it was searched. With the bar open
// the text still changes: a button of the rail, typing in the text, a change
// taken from the disk. A match used after that was a place past the text's
// end, which ended the program, or other words, which were replaced
void staleMatches(App& app) {
    enterEditMode(app);  // the checks before this one end in the reading view
    check(app.editMode, "the editor opens");
    auto text = [&](const std::wstring& value) {
        closeSearchInput(app);
        app.editorText = value;
        rebuildLineStarts(app);
        app.editorCursorPos = 0;
        app.editorHasSelection = false;
    };
    auto inPlace = [&] {
        const std::wstring wanted = toLower(app.searchQuery);
        for (const auto& match : app.editorSearchMatches) {
            if (match.startPos + match.length > app.editorText.size()) return false;
            if (toLower(app.editorText.substr(match.startPos, match.length)) != wanted) return false;
        }
        return true;
    };

    // A button of the rail, pressed while the bar has the keyboard
    text(L"**bold** ab");
    app.editorSelStart = 2;
    app.editorSelEnd = app.editorCursorPos = 6;
    app.editorHasSelection = true;
    key(app, 'H', 8, true);
    toggleScope(app);  // search outside the bold selection, as before #366
    query(app, L"ab");
    key(app, VK_TAB, 9);
    key(app, 'A', 1, true);  // over what the field held
    type(app, L"x");
    check(app.editorSearchMatches.size() == 1 && app.editorSearchMatches[0].startPos == 9, "the word is found at the text's end");
    editRailInvoke(app, app.hwnd, 1);
    check(app.editorText == L"bold ab", "Bold on the rail takes the selection's marks off: the text is shorter");
    key(app, VK_RETURN, 13);
    check(app.editorText == L"bold x", "Enter in Replace then replaces the word where it is now");

    // Lines put in above the match, as typing in the text does
    text(L"alpha\nbeta target gamma\n");
    key(app, 'H', 8, true);
    query(app, L"target");
    key(app, VK_TAB, 9);
    key(app, 'A', 1, true);  // over what the field held
    type(app, L"goal");
    app.editorText.insert(0, L"two more\nlines\n");
    rebuildLineStarts(app);
    paint(app);
    check(app.editorSearchMatches.size() == 1 && inPlace(), "a frame marks the word where it is after lines came in above it");
    app.editorText.insert(0, L"and one more\n");
    rebuildLineStarts(app);
    editorReplaceCurrent(app, app.hwnd);
    check(app.editorText == L"and one more\ntwo more\nlines\nalpha\nbeta goal gamma\n", "Replace changes the word, not what stands where it was");

    // The text cut short under the matches, as a change taken from the disk does
    text(L"one\ntwo\nthree\nfour\nfive\nsix tail\n");
    key(app, 'H', 8, true);
    query(app, L"tail");
    key(app, VK_TAB, 9);
    key(app, 'A', 1, true);  // over what the field held
    type(app, L"end");
    check(app.editorSearchMatches.size() == 1, "the word is found in the last line");
    app.editorText = L"one\n";
    rebuildLineStarts(app);
    key(app, VK_RETURN, 13);
    check(app.editorText == L"one\n" && app.editorSearchMatches.empty(), "Enter in Replace finds no word left and changes nothing");
    text(L"one\ntwo\nthree\nfour\nfive\nsix tail\n");
    key(app, 'F', 6, true);
    query(app, L"tail");
    app.editorScrollY = 400.0f;
    app.editorText = L"one\n";
    rebuildLineStarts(app);
    app.editorCursorPos = std::min(app.editorCursorPos, app.editorText.size());  // as a reload moves the caret
    key(app, VK_RETURN, 13);
    paint(app);
    check(app.editorCursorPos <= app.editorText.size() && app.editorSearchMatches.empty(), "Enter in Find leaves the caret in the text");
    closeSearchInput(app);
    app.editorDirty = false;
}

// Cross-check the literal scan at every alignment, including a partial
// word just outside each end of the range and overlapping candidates.
static void literalSearchRanges(App& app) {
    closeSearchInput(app);
    app.editorText = L"AbABaba aA AAaa \u010caj \u010daj \u03b1\u0391x abaXaB";
    rebuildLineStarts(app);
    app.editorSearchRevision = app.editorTextRevision;
    const auto text = toLower(app.editorText);
    for (auto queryText : {L"A", L"aa", L"ABA", L"aBaba", L"\u010daj", L"\u0391x", L"abaxAB", L"missing"}) {
        app.searchQuery = queryText;
        const auto needle = toLower(app.searchQuery);
        for (size_t i = 0; i < text.size(); ++i) {
            for (size_t j = i; j <= text.size(); ++j) {
                app.searchScope = {i, j, true};
                performEditorSearch(app);
                size_t index = 0;
                for (auto pos = text.find(needle, i); pos != std::wstring::npos && pos + needle.size() <= j;
                     pos = text.find(needle, pos + needle.size())) {
                    if (index >= app.editorSearchMatches.size() || app.editorSearchMatches[index].startPos != pos ||
                        app.editorSearchMatches[index].length != needle.size()) {
                        check(false, "literal scan differs from non-overlapping folded matches");
                        return;
                    }
                    ++index;
                }
                check(index == app.editorSearchMatches.size(), "no extra matches past the range");
            }
        }
    }
    app.searchScope = {};
    app.searchQuery.clear();
}

static void regexSearch(App& app) {
    auto begin = [&](const std::wstring& text, size_t a = 0, size_t b = 0) {
        closeSearchInput(app);
        app.editorText = text;
        rebuildLineStarts(app);
        app.editorCursorPos = b;
        app.editorSelStart = a;
        app.editorSelEnd = b;
        app.editorHasSelection = a != b;
        app.undoStack.clear();
        app.redoStack.clear();
        app.replaceText.clear();
        key(app, 'H', 8, true);
    };
    auto replacement = [&](const std::wstring& format) {
        focusSearchInput(app, true);
        key(app, 'A', 1, true);
        key(app, VK_BACK, 8);
        type(app, format);
    };
    auto toggle = [&] { key(app, 'R', 18, true); };
    const std::wstring original = L"X9 \U0001f34e a1 b222 C03 X8";
    begin(original, 3, original.size() - 3);
    query(app, L"([a-z])(\\d+)");
    check(app.editorSearchMatches.empty() && !app.searchRegex, "Find starts literal");
    paint(app);
    const auto button = app.searchRegexButton;
    check(button.left > app.searchFields[0].textRect.right, "regex button clears the field");
    click(app, (button.left+button.right)/2, (button.top+button.bottom)/2);
    check(app.searchRegexMode && app.editorSearchMatches.size() == 3 &&
          app.editorSearchMatches[0].startPos == 6 && app.editorSearchMatches[1].length == 4,
          "regex uses UTF-16 offsets after an emoji and variable match lengths");
    auto compiled = app.searchRegex;
    key(app, VK_F3);
    replacement(L"$2-$1");
    key(app, VK_RETURN, 13);
    check(app.editorText == L"X9 \U0001f34e a1 222-b C03 X8" && app.searchRegex == compiled &&
          app.editorCursorPos == app.editorText.find(L"C03"), "Replace one expands groups and finds the next match");
    const auto afterOne = app.editorText;
    replacement(L"$9");
    key(app, VK_RETURN, 10, true);
    check(app.searchReplaceInvalid && app.editorText == afterOne && app.undoStack.size() == 1,
          "bad capture is reported before changing any text");
    replacement(L"$$$2:$0");
    key(app, VK_RETURN, 10, true);
    check(app.editorText == L"X9 \U0001f34e $1:a1 222-b $03:C03 X8" &&
          app.searchScope.end == app.editorText.size() - 3, "Replace All updates the selection and preserves both sides");
    closeSearchInput(app);
    editorUndoRedo(app, false);
    check(app.editorText == afterOne, "one undo restores the entire regex Replace All");
    editorUndoRedo(app, false);
    check(app.editorText == original, "one undo restores a single regex replacement");

    begin(L"a\nb | c\nd | e\nf", 0, 3);
    query(app, L"\\n");
    toggle();
    replacement(L"");
    key(app, VK_RETURN, 10, true);
    check(app.editorText == L"ab | c\nd | e\nf" && app.editorSearchMatches.empty(),
          "remove newlines in the first range");
    focusSourceEditor(app);
    app.editorSelStart = 8;
    app.editorSelEnd = app.editorCursorPos = 5;
    app.editorHasSelection = app.editorSelecting = true;
    paint(app);
    check(app.searchScope.start == 0, "a drag does not repeatedly run the regex");
    handleEditorMouseUp(app, app.hwnd, 0, 0);
    check(app.searchScope.start == 5 && app.searchScope.end == 8 &&
          app.editorSearchMatches.size() == 1 && app.editorSearchMatches[0].startPos == 6,
          "a new backward selection refreshes Replace without reopening it");
    focusSearchInput(app, true);
    key(app, VK_RETURN, 10, true);
    const bool wrapped = app.editorWordWrap;
    for (bool wrap : {false, true}) {
        app.editorWordWrap = wrap;
        auto drawSource = [&] {
            return uiframe::draw(app, [&] { renderEditor(app, editorPaneWidth(app)); });
        };
        auto marked = drawSource();
        app.searchScope.enabled = false;
        auto unmarked = drawSource();
        app.searchScope.enabled = true;
        check(!app.editorHasSelection && !marked.empty() &&
              marked.differs(unmarked, D2D1::RectF(0, 0, editorPaneWidth(app), (float)app.height)),
              "the replace range stays visible after editing without being an editable selection");
    }
    app.editorWordWrap = wrapped;
    check(app.editorText == L"ab | cd | e\nf" && app.searchScope.enabled &&
          app.searchScope.end == 7 && app.showSearch, "repeated Replace All preserves the third range");
    focusSourceEditor(app);
    app.editorHasSelection = false;
    paint(app);
    check(app.searchScope.start == 5 && app.editorSearchMatches.empty(), "a click keeps the scope");
    app.editorSelStart = 10;
    app.editorSelEnd = app.editorCursorPos = 13;
    app.editorHasSelection = true;
    paint(app);
    check(app.searchScope.start == 10 && app.searchScope.end == 13 && app.editorSearchMatches.size() == 1,
          "selection changes without dragging also move the scope");
    toggleScope(app);
    focusSourceEditor(app);
    app.editorSelStart = 0;
    app.editorSelEnd = app.editorCursorPos = 2;
    app.editorHasSelection = true;
    paint(app);
    check(!app.searchScope.enabled && app.editorSearchMatches.size() == 1,
          "selecting text after explicitly disabling Selection leaves whole-document search on");
    begin(L"abc a.c ABC");
    query(app, L"a.c");
    check(app.editorSearchMatches.size() == 1, "a dot is literal by default");
    toggle();
    check(app.editorSearchMatches.size() == 3, "Ctrl+R applies regex immediately");
    key(app, VK_ESCAPE, 27);
    key(app, VK_F3);
    check(app.searchRegexMode && app.editorSearchMatches.size() == 3 &&
          app.editorSearchCurrentIndex == 1, "F3 restores the mode as well as the query");
    toggle();
    check(app.editorSearchMatches.size() == 1 && !app.searchRegex, "literal mode releases the compiled pattern");
    begin(L"\U0001f34e\n\u732b\nAB");
    toggle();
    query(app, L"^");
    check(app.editorSearchMatches.size() == 3 && app.editorSearchMatches.back().startPos == 5,
          "line starts match once per line, even after a surrogate pair");
    paint(app);
    replacement(L"> ");
    key(app, VK_RETURN, 10, true);
    check(app.editorText == L"> \U0001f34e\n> \u732b\n> AB", "zero-width replacements insert without consuming characters");
    query(app, L"(?-i)(ab|\\p{Han})");
    check(app.editorSearchMatches.size() == 1, "Unicode property and inline case flag");
    query(app, L"(\\p{Han})\\n> (AB)$");
    replacement(L"$2\\t$1\\n");
    key(app, VK_RETURN, 10, true);
    check(app.editorText == L"> \U0001f34e\n> AB\t\u732b\n", "a multiline replacement expands tabs, newlines and Unicode captures");
    const auto unchanged = app.editorText;
    for (auto bad : {L"[", L"(?=AB)", L"\\C"}) {
        query(app, bad);
        key(app, VK_RETURN, 10, true);
        check(app.editorSearchMatches.empty() && app.editorText == unchanged, "invalid and byte-splitting patterns never edit");
    }
    begin(L"prefix ab12 suffix", 7, 11);
    toggle();
    query(app, L"^ab[0-9]+$");
    key(app, VK_RETURN, 10, true);
    key(app, VK_RETURN, 10, true);
    check(app.editorText == L"prefix  suffix" && app.searchScope.enabled && app.editorSearchMatches.empty(),
          "anchors apply to a selection, and deleting it never widens the scope");
    closeSearchInput(app);
    app.editorDirty = false;
}

int runSearchInputTests() {
    HRESULT ole = OleInitialize(nullptr);
    if (FAILED(ole)) return 2;
    auto state = std::make_unique<App>(); App& app = *state;
    app.hwnd = CreateWindowExW(0,L"STATIC",L"Find focus tests",WS_POPUP,0,0,1050,900,nullptr,nullptr,nullptr,nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width=1050; app.height=900; updateTextFormats(app);
    // If Esc opens the save prompt unexpectedly, keep its answers in the test folder.
    const auto copy = std::filesystem::absolute("find-table-focus.md");
    std::filesystem::copy_file(TINTA_FIND_FIXTURE, copy, std::filesystem::copy_options::overwrite_existing);
    app.currentFile = toUtf8(copy.wstring());
    Settings settings; settings.keyProfile="windows"; applyKeymap(app,settings);
    enterEditMode(app); editorReparse(app); ensureLayoutComplete(app);
    check(app.tableCellRects.size()==6 && app.codeBlocks.size()==1, "mixed fixture lays out its table and code");
    selectionSearch(app);
    fieldEditing(app); touchFields(app); focusTransfers(app); staleMatches(app);
    literalSearchRanges(app);
    regexSearch(app);
    DestroyWindow(app.hwnd); app.hwnd=nullptr; state.reset(); CoUninitialize();
    OleUninitialize();
    std::cout << "Search input: " << failures << " failures\n";
    return failures ? 1 : 0;
}

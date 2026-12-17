#include "search.h"
#include "clipboard_keys.h"
#include "search_panel.h"
#include "signals.h"
#include "editor.h"
#include "input.h"
#include "tableedit.h"
#include "touch.h"
#include "utils.h"
#include <algorithm>
#include <cwctype>

namespace {
using Microsoft::WRL::ComPtr;
int activeField(const App& app) { return app.searchReplaceMode && app.replaceFieldActive ? 1 : 0; }
std::wstring& textFor(App& app, int field) { return field ? app.replaceText : app.searchQuery; }
bool inside(float x, float y, const D2D1_RECT_F& r) {
    return r.right > r.left && x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}
void clamp(App::SearchField& state, const std::wstring& text) {
    auto boundary = [&](size_t pos) {
        pos = std::min(pos, text.size());
        if (pos && pos < text.size() && text[pos] >= 0xdc00 && text[pos] <= 0xdfff &&
            text[pos-1] >= 0xd800 && text[pos-1] <= 0xdbff) --pos;
        return pos;
    };
    state.caret = boundary(state.caret);
    state.anchor = boundary(state.anchor);
}
ComPtr<IDWriteTextLayout> fieldLayout(App& app, const std::wstring& text) {
    ComPtr<IDWriteTextLayout> layout;
    if (!app.dwriteFactory || !app.searchTextFormat) return layout;
    app.dwriteFactory->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
        app.searchTextFormat, 1e7f, dpi(app, 40), layout.GetAddressOf());
    if (layout) {
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        ComPtr<IDWriteTextLayout2> fallback;
        if (app.fontFallback && SUCCEEDED(layout.As(&fallback))) fallback->SetFontFallback(app.fontFallback);
    }
    return layout;
}
// How far under its top a layout's first line has its baseline
float baselineOf(IDWriteTextLayout* layout) {
    if (!layout) return 0;
    DWRITE_LINE_METRICS first{};
    UINT32 count = 0;
    if (SUCCEEDED(layout->GetLineMetrics(&first, 1, &count))) return count ? first.baseline : 0;
    std::vector<DWRITE_LINE_METRICS> lines(count);  // a pasted line break: more lines than one
    return count && SUCCEEDED(layout->GetLineMetrics(lines.data(), count, &count)) ? lines[0].baseline : 0;
}
// A field's text stands on the line the bar's own words stand on: the
// placeholder, the count, the buttons. What is typed can come in another
// face, a Chinese word in the document's face for Chinese (cjkFont=), and
// a face with more room over its letters has its baseline lower in its
// line. Drawn from the field's top such a word stood low, with its feet
// cut off at the field's lower edge (#319). The line is moved so that its
// baseline is where the bar's own face has it
float baselineShift(App& app, IDWriteTextLayout* layout) {
    if (!layout) return 0;
    auto own = fieldLayout(app, std::wstring());
    return own ? baselineOf(own.Get()) - baselineOf(layout) : 0;
}
float caretX(IDWriteTextLayout* layout, size_t caret) {
    if (!layout || !caret) return 0;
    float x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS hit{};
    layout->HitTestTextPosition(static_cast<UINT32>(caret-1), TRUE, &x, &y, &hit);
    return x;
}
// DirectWrite clusters keep surrogate pairs and combining sequences intact.
size_t step(App& app, const std::wstring& text, size_t pos, bool forward) {
    auto layout = fieldLayout(app, text);
    if (layout) {
        UINT32 count = 0;
        layout->GetClusterMetrics(nullptr, 0, &count);
        std::vector<DWRITE_CLUSTER_METRICS> clusters(count);
        if (count && SUCCEEDED(layout->GetClusterMetrics(clusters.data(), count, &count))) {
            size_t start = 0;
            for (const auto& cluster : clusters) {
                size_t end = start + cluster.length;
                if ((forward && end > pos) || (!forward && end >= pos)) return forward ? end : start;
                start = end;
            }
        }
    }
    if (forward) {
        if (pos >= text.size()) return text.size();
        if (text[pos] >= 0xd800 && text[pos] <= 0xdbff && pos+1 < text.size() &&
            text[pos+1] >= 0xdc00 && text[pos+1] <= 0xdfff) return pos+2;
        return pos+1;
    }
    if (!pos) return 0;
    --pos;
    if (pos && text[pos] >= 0xdc00 && text[pos] <= 0xdfff &&
        text[pos-1] >= 0xd800 && text[pos-1] <= 0xdbff) --pos;
    return pos;
}
size_t wordStep(App& app, const std::wstring& text, size_t pos, bool forward) {
    auto category = [&](size_t at) { return iswspace(text[at]) ? 0 : (iswalnum(text[at]) || text[at] == L'_' ? 1 : 2); };
    if (forward) {
        if (pos == text.size()) return pos;
        int kind = category(pos);
        while (pos < text.size() && category(pos) == kind) pos = step(app, text, pos, true);
        while (pos < text.size() && !category(pos)) pos = step(app, text, pos, true);
    } else {
        while (pos && !category(pos-1)) pos = step(app, text, pos, false);
        if (!pos) return 0;
        int kind = category(pos-1);
        while (pos && category(pos-1) == kind) pos = step(app, text, pos, false);
    }
    return pos;
}
void changed(App& app, int field) {
    app.searchReplaceInvalid = false;
    if (field) return;
    if (app.editMode) {
        performEditorSearch(app);
        app.searchCurrentIndex = app.editorSearchCurrentIndex;
        scrollEditorToMatch(app);
    } else {
        performSearch(app);
        scrollToCurrentMatch(app);
    }
}
void insert(App& app, int field, const std::wstring& value) {
    auto& text = textFor(app, field);
    auto& state = app.searchFields[field];
    clamp(state, text);
    size_t start = std::min(state.caret, state.anchor), end = std::max(state.caret, state.anchor);
    text.replace(start, end-start, value);
    state.caret = state.anchor = start + value.size();
    changed(app, field);
}
size_t hitPosition(App& app, int field, float x) {
    auto& state = app.searchFields[field];
    const auto& text = textFor(app, field);
    auto layout = fieldLayout(app, text);
    if (!layout || text.empty()) return 0;
    BOOL trailing = FALSE, within = FALSE;
    DWRITE_HIT_TEST_METRICS hit{};
    layout->HitTestPoint(x-state.textRect.left+state.scrollX, 0, &trailing, &within, &hit);
    return std::min(text.size(), static_cast<size_t>(hit.textPosition) + (trailing ? hit.length : 0));
}
void followCaret(App::SearchField& state, IDWriteTextLayout* layout) {
    float width = std::max(1.0f, state.textRect.right-state.textRect.left-3);
    float x = caretX(layout, state.caret);
    if (x < state.scrollX) state.scrollX = x;
    if (x > state.scrollX+width) state.scrollX = x-width;
    DWRITE_TEXT_METRICS metrics{};
    if (layout) layout->GetMetrics(&metrics);
    state.scrollX = std::clamp(state.scrollX, 0.0f, std::max(0.0f, metrics.widthIncludingTrailingWhitespace-width));
}
}

void searchInputMouseUp(App& app) {
    if (app.searchSelectingField < 0) return;
    app.searchSelectingField = -1;
    if (GetCapture() == app.hwnd) ReleaseCapture();
}
void releaseSearchInput(App& app) {
    searchInputMouseUp(app);
    app.searchActive = false;
    resetCursorBlink(app);
}
void focusSourceEditor(App& app) {
    tableEditCommit(app);
    releaseSearchInput(app);
}
bool sourceEditorHasFocus(const App& app) {
    return app.editMode && !app.editorReadingPreview && !editorLiveOn(app) && !app.tableEditActive &&
           !(app.showSearch && app.searchActive);
}
void focusSearchInput(App& app, bool replace) {
    bool reacquire = !app.searchActive || app.tableEditActive;
    tableEditCommit(app);
    searchInputMouseUp(app);
    app.searchActive = true;
    app.replaceFieldActive = replace && app.searchReplaceMode;
    clamp(app.searchFields[activeField(app)], textFor(app, activeField(app)));
    if (reacquire) changed(app, 0);
    resetCursorBlink(app);
    updateBlinkTimer(app);
}
// A page offset is not a Markdown offset. When Ctrl+H opens the editor
// (or Find leaves a preview), transfer only an unambiguous literal span.
static bool searchInSource(App& app, const App::SearchScope& scope) {
    std::wstring selected;
    if (scope.enabled && scope.start < scope.end && scope.end <= app.docText.size()) {
        selected = app.docText.substr(scope.start, scope.end - scope.start);
        if (app.docText.find(selected) != scope.start ||
            app.docText.find(selected, scope.start + 1) != std::wstring::npos)
            selected.clear();
    }
    if (app.editorReadingPreview) setEditorReadingPreview(app, false);
    if (!app.editMode) enterEditMode(app);
    if (!app.editMode) return false;
    releaseSearchInput(app);  // recompute an open Find query against the source
    app.hasSelection = false;
    app.searchScope = {};
    if (!scope.enabled) return true;
    const size_t at = app.editorText.find(selected);
    if (selected.empty() || at == std::wstring::npos ||
        app.editorText.find(selected, at + 1) != std::wstring::npos) {
        if (app.showSearch) closeSearchInput(app);
        signalPushKey(app, SIG_INFO, SIGI_INFO, "search.select_in_editor");
        return false;
    }
    app.searchScope = {at, at + selected.size(), true};
    return true;
}

void openSearchInput(App& app, bool replace) {
    const bool page = !app.editMode || app.editorReadingPreview ||
                      (editSplitPreview(app) && app.hasSelection && !app.searchActive);
    if (!app.showSearch || !app.searchActive) {
        app.searchScope = {};
        if (!app.showSearchPanel && (page ? app.hasSelection : app.editorHasSelection)) {
            const size_t a = page ? app.selAnchor : app.editorSelStart;
            const size_t b = page ? app.selFocus : app.editorSelEnd;
            if (a != b && std::max(a, b) <= (page ? app.docText.size() : app.editorText.size()))
                app.searchScope = {std::min(a, b), std::max(a, b), true};
        }
    }
    if (page && (app.editMode || replace)) {
        const auto scope = app.searchScope;
        if (!searchInSource(app, scope)) return;
    }
    if (app.editMode && app.searchScope.enabled && !app.searchActive)
        app.editorSearchRevision = app.editorTextRevision;
    if (!app.showSearch) {
        app.searchAnimation = 0;
        app.searchQuery.clear();
        app.searchFields[0] = {};
        app.searchMatches.clear();
        app.editorSearchMatches.clear();
        app.searchCurrentIndex = app.editorSearchCurrentIndex = 0;
    }
    app.showSearch = true;
    app.searchReplaceMode = app.editMode && replace;
    focusSearchInput(app, false);
    auto& state = app.searchFields[0];
    state.caret = app.searchQuery.size();
    state.anchor = 0;
    InvalidateRect(app.hwnd, nullptr, FALSE);
}
// The match after (or before) a place in the text, round the ends
template <typename Matches>
static int matchBeside(const Matches& matches, size_t pos, bool backward) {
    const int count = static_cast<int>(matches.size());
    if (backward) {
        for (int i = count - 1; i >= 0; --i) if (matches[i].startPos < pos) return i;
        return count - 1;
    }
    for (int i = 0; i < count; ++i) if (matches[i].startPos > pos) return i;
    return 0;
}
// Enter, the arrows and F3: one match on, or one back, round the ends
static void stepMatch(App& app, bool backward) {
    int count = static_cast<int>(app.editMode ? app.editorSearchMatches.size() : app.searchMatches.size());
    int& index = app.editMode ? app.editorSearchCurrentIndex : app.searchCurrentIndex;
    if (count) index = (index + (backward ? count-1 : 1)) % count;
    if (app.editMode) { app.searchCurrentIndex = index; scrollEditorToMatch(app); }
    else scrollToCurrentMatch(app);
}
void searchInputRepeat(App& app, HWND hwnd, bool backward) {
    if (app.showSearch) {
        if (app.editMode) editorSearchRefresh(app);
        stepMatch(app, backward);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    // The bar clears its word as it closes: these are what it left
    const App::SearchMemory last = app.searchLast;
    openSearchInput(app);
    if (last.query.empty()) return;
    app.searchRegexMode = last.regex;
    app.searchQuery = last.query;
    auto& state = app.searchFields[0];
    state.caret = last.query.size();
    state.anchor = 0;  // selected, so typing starts another search
    if (app.editMode) performEditorSearch(app);
    else performSearch(app);
    // In the document and view it was closed in, on from the match it was
    // closed on; anywhere else from the first, or backwards from the last
    const bool same = last.hasPos && last.edit == app.editMode && last.file == app.currentFile;
    int& index = app.editMode ? app.editorSearchCurrentIndex : app.searchCurrentIndex;
    const int count = static_cast<int>(app.editMode ? app.editorSearchMatches.size() : app.searchMatches.size());
    if (count) {
        if (!same) index = backward ? count - 1 : 0;
        else if (app.editMode) index = matchBeside(app.editorSearchMatches, last.pos, backward);
        else index = matchBeside(app.searchMatches, last.pos, backward);
    }
    if (app.editMode) { app.searchCurrentIndex = index; scrollEditorToMatch(app); }
    else scrollToCurrentMatch(app);
    InvalidateRect(hwnd, nullptr, FALSE);
}
void closeSearchInput(App& app) {
    // What F3 opens the bar on again (#335)
    if (!app.searchQuery.empty()) {
        auto& last = app.searchLast;
        last.regex = app.searchRegexMode;
        last.query = app.searchQuery;
        last.edit = app.editMode;
        last.file = app.currentFile;
        const int index = app.editMode ? app.editorSearchCurrentIndex : app.searchCurrentIndex;
        const int count = static_cast<int>(app.editMode ? app.editorSearchMatches.size() : app.searchMatches.size());
        last.hasPos = index >= 0 && index < count;
        if (last.hasPos) last.pos = app.editMode ? app.editorSearchMatches[index].startPos : app.searchMatches[index].startPos;
    }
    releaseSearchInput(app);
    app.showSearch = false;
    app.searchScope = {};
    app.searchScopeButton = {};
    app.searchRegexButton = {};
    app.searchRegexMode = app.searchReplaceInvalid = false;
    app.searchRegex.reset();
    closeSearchPanel(app);  // the results panel lives with the bar (#246)
    app.searchQuery.clear();
    app.searchFields[0] = {};
    app.searchMatches.clear();
    app.editorSearchMatches.clear();
    app.searchReplaceMode = app.replaceFieldActive = false;
    app.searchCurrentIndex = app.editorSearchCurrentIndex = 0;
    app.searchReplaceHits.clear();
    app.searchAnimation = 0;
    std::wstring().swap(app.docTextLower);
    clearFolderSearch(app);
    updateBlinkTimer(app);
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

bool searchInputKeyDown(App& app, HWND hwnd, WPARAM key) {
    if (app.editMode) editorSearchRefresh(app);
    if (!shortcutModifiersAllowed(static_cast<unsigned>(key))) return false;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    takeClipboardKey(key, ctrl, shift);  // Ctrl+Insert, Shift+Insert, Shift+Delete (#320)
    int field = activeField(app);
    auto& text = textFor(app, field);
    auto& state = app.searchFields[field];
    clamp(state, text);
    if (ctrl && key == 'R') {
        app.searchRegexMode = !app.searchRegexMode;
        changed(app, 0);
    } else if (ctrl && (key == 'A' || key == 'C' || key == 'X' || key == 'V')) {
        size_t start = std::min(state.caret, state.anchor), end = std::max(state.caret, state.anchor);
        if (key == 'A') { state.anchor = 0; state.caret = text.size(); }
        if ((key == 'C' || key == 'X') && start != end) {
            // Cut removes only what reached the clipboard
            bool held = false;
            if (copyToClipboard(hwnd, text.substr(start, end-start), &held)) {
                if (key == 'X') insert(app, field, L"");
            } else if (held) {
                signalClipboardBusy(app);
            }
        }
        if (key == 'V') {
            auto pasted = clipboardLine(hwnd);
            if (!pasted.empty()) insert(app, field, pasted);
        }
    } else if (key == VK_ESCAPE) {
        closeSearchInput(app);
    } else if (key == VK_TAB) {
        if (app.searchReplaceMode) focusSearchInput(app, !app.replaceFieldActive);
    } else if (key == VK_RETURN || key == VK_UP || key == VK_DOWN) {
        if (key == VK_RETURN && app.searchReplaceMode && ctrl) editorReplaceAll(app, hwnd);
        else if (key == VK_RETURN && field) editorReplaceCurrent(app, hwnd);
        else if (key == VK_RETURN && app.showSearchPanel && app.searchNamesOnly)
            searchPanelOpenFile(app, hwnd, 0, -1);
        else stepMatch(app, key == VK_UP || (key == VK_RETURN && shift));
    } else if (key == VK_LEFT || key == VK_RIGHT || key == VK_HOME || key == VK_END) {
        bool forward = key == VK_RIGHT;
        if (key == VK_HOME) state.caret = 0;
        else if (key == VK_END) state.caret = text.size();
        else if (!shift && state.caret != state.anchor) state.caret = forward ? std::max(state.caret, state.anchor) : std::min(state.caret, state.anchor);
        else {
            state.caret = ctrl ? wordStep(app, text, state.caret, forward) : step(app, text, state.caret, forward);
        }
        if (!shift) state.anchor = state.caret;
    } else if (key == VK_BACK || key == VK_DELETE) {
        if (state.caret == state.anchor) state.anchor = ctrl ? wordStep(app, text, state.caret, key == VK_DELETE) : step(app, text, state.caret, key == VK_DELETE);
        if (state.caret != state.anchor) insert(app, field, L"");
    } else return ctrl; // Printable keys still translate to WM_CHAR; Ctrl chords cannot edit the source.
    resetCursorBlink(app);
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}
void searchInputChar(App& app, HWND hwnd, wchar_t ch) {
    if (ch >= 32 && ch != 127) {
        insert(app, activeField(app), std::wstring(1, ch));
        resetCursorBlink(app);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}
bool searchInputMouseDown(App& app, HWND hwnd, float x, float y, bool fromTouch) {
    if (app.editMode) editorSearchRefresh(app);
    if (!app.showSearch) return false;
    const bool regex = inside(x, y, app.searchRegexButton);
    if (regex || (app.searchScope.available() && inside(x, y, app.searchScopeButton))) {
        if (regex) app.searchRegexMode = !app.searchRegexMode;
        else app.searchScope.enabled = !app.searchScope.enabled;
        const bool active = app.searchActive;
        focusSearchInput(app, app.replaceFieldActive);
        if (active) changed(app, 0);
        app.swallowNextMouseUp = true;
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    if (app.editMode && app.searchReplaceMode) {
        for (const auto& hit : app.searchReplaceHits) {
            if (hit.second < 3 || !inside(x, y, hit.first)) continue;
            focusSearchInput(app, true);
            if (hit.second == 3) editorReplaceCurrent(app, hwnd);
            else editorReplaceAll(app, hwnd);
            app.swallowNextMouseUp = true;
            return true;
        }
    }
    for (int field = 0; field < (app.searchReplaceMode ? 2 : 1); ++field) {
        auto& state = app.searchFields[field];
        if (!inside(x, y, state.hitRect)) continue;
        focusSearchInput(app, field != 0);
        state.caret = hitPosition(app, field, x);
        if (!(GetKeyState(VK_SHIFT) & 0x8000)) state.anchor = state.caret;
        app.searchSelectingField = field;
        SetCapture(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        if (fromTouch) {
            editorPositionImeWindow(app, hwnd);
            requestTouchKeyboard(hwnd);
        }
        return true;
    }
    return false;
}
bool searchInputMouseMove(App& app, float x, float) {
    if (app.searchSelectingField < 0) return false;
    int field = app.searchSelectingField;
    auto& state = app.searchFields[field];
    if (x < state.textRect.left) state.scrollX = std::max(0.0f, state.scrollX-dpi(app, 16));
    if (x > state.textRect.right) state.scrollX += dpi(app, 16);
    state.caret = hitPosition(app, field, x);
    resetCursorBlink(app);
    InvalidateRect(app.hwnd, nullptr, FALSE);
    return true;
}

void renderSearchField(App& app, int field, const D2D1_RECT_F& textRect,
                       const D2D1_RECT_F& hitRect, const wchar_t* placeholder, float alpha) {
    auto& state = app.searchFields[field];
    const auto& text = textFor(app, field);
    state.textRect = textRect; state.hitRect = hitRect;
    clamp(state, text);
    auto layout = fieldLayout(app, text);
    followCaret(state, layout.Get());
    bool active = app.searchActive && activeField(app) == field;
    D2D1_POINT_2F origin = D2D1::Point2F(textRect.left-state.scrollX,
                                         textRect.top + (text.empty() ? 0.0f : baselineShift(app, layout.Get())));
    // The field ends the text at its sides. Over and under it the bar has
    // room, which a tall letter may reach into
    const float room = dpi(app, 10);
    app.renderTarget->PushAxisAlignedClip(
        D2D1::RectF(textRect.left, textRect.top-room, textRect.right, textRect.bottom+room),
        D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (active && state.anchor != state.caret && layout) {
        UINT32 count = 0;
        UINT32 start = static_cast<UINT32>(std::min(state.caret, state.anchor));
        UINT32 length = static_cast<UINT32>(std::max(state.caret, state.anchor)-start);
        layout->HitTestTextRange(start, length, origin.x, origin.y, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> hits(count);
        if (count && SUCCEEDED(layout->HitTestTextRange(start, length, origin.x, origin.y, hits.data(), count, &count))) {
            auto color = themeUiAccent(app.theme); color.a = 0.25f * alpha; app.brush->SetColor(color);
            // As tall as the field, whatever the height of the face's line
            for (const auto& hit : hits) app.renderTarget->FillRectangle(
                D2D1::RectF(hit.left, textRect.top, hit.left+hit.width, textRect.bottom), app.brush);
        }
    }
    auto color = themeUiText(app.theme); color.a = (text.empty() ? 0.4f : 1.0f) * alpha;
    app.brush->SetColor(color);
    if (text.empty()) app.renderTarget->DrawText(placeholder, static_cast<UINT32>(wcslen(placeholder)), app.searchTextFormat, textRect, app.brush);
    else if (layout) app.renderTarget->DrawTextLayout(origin, layout.Get(), app.brush);
    if (active && app.cursorBlinkOn) {
        color.a = alpha; app.brush->SetColor(color);
        float x = origin.x + caretX(layout.Get(), state.caret);
        app.renderTarget->DrawLine(D2D1::Point2F(x, textRect.top), D2D1::Point2F(x, textRect.bottom), app.brush, dpi(app, 1.5f));
    }
    app.renderTarget->PopAxisAlignedClip();
}
bool searchInputCaretPoint(App& app, D2D1_POINT_2F& point) {
    if (!app.showSearch || !app.searchActive) return false;
    int field = activeField(app);
    auto& state = app.searchFields[field];
    clamp(state, textFor(app, field));
    auto layout = fieldLayout(app, textFor(app, field));
    followCaret(state, layout.Get());
    point = D2D1::Point2F(state.textRect.left-state.scrollX+caretX(layout.Get(), state.caret), state.textRect.bottom);
    return true;
}

// #286: on a touchscreen a finger pans what it lands on instead of
// selecting text, a flick carries on, a tap clicks, a double tap selects a
// word, and a held press selects and then opens the context menu. Touches
// the window leaves to Windows' mouse emulation and the mouse itself are
// unchanged.
#include "d2d_init.h"
#include "editor.h"
#include "editrail.h"
#include "frame_preview.h"
#include "input.h"
#include "keystroke.h"
#include "overlays.h"
#include "render.h"
#include "selection.h"
#include "settings.h"
#include "sidepanels.h"
#include "touch.h"
#include "tableedit.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>

namespace {
int failures = 0;
void check(bool ok, const std::string& message) {
    if (!ok) { if (failures < 60) std::cerr << "FAIL touch: " << message << '\n'; ++failures; }
}

double ms = 1000.0;  // the gestures' own clock

// The middle of a word on screen at the current scroll
POINT wordPoint(App& app, const std::wstring& word) {
    POINT pt{-100, -100};
    const size_t at = app.docText.find(word);
    std::vector<D2D1_RECT_F> rects;
    if (at != std::wstring::npos) selectionHighlightRects(app, at, at + word.size(), rects);
    if (rects.empty()) { check(false, "the fixture shows the word"); return pt; }
    pt.x = (LONG)((rects[0].left + rects[0].right) / 2 + documentViewportX(app) - app.scrollX);
    pt.y = (LONG)((rects[0].top + rects[0].bottom) / 2 - app.scrollY);
    return pt;
}

std::wstring selected(const App& app) {
    if (!app.hasSelection) return L"";
    return selectionTextForRange(app, std::min(app.selAnchor, app.selFocus),
                                 std::max(app.selAnchor, app.selFocus));
}

POINT shifted(POINT p, int dx, int dy) { return POINT{p.x + dx, p.y + dy}; }

POINT grip(const TouchHandle& h) {
    return {LONG(std::lround(h.center.x)), LONG(std::lround(h.center.y))};
}

POINT gripOver(const TouchHandle& h, POINT word) {
    return shifted(grip(h), int(std::lround(word.x - h.x)), int(std::lround(word.y - (h.top + h.bottom) * 0.5f)));
}

void handleScenario(App& app, POINT before, POINT after, const std::string& where) {
    const auto pair = touchSelectionHandles(app);
    check(pair.start.visible && pair.end.visible, "both ends have handles" + where);
    if (!pair.start.visible || !pair.end.visible) return;
    check(app.touch.compactMenu && app.touch.menuHits.size() >= 3,
          "a held selection gets compact actions" + where);
    for (const auto& [box, action] : app.touch.menuHits) {
        const int x = int((box.left + box.right) / 2), y = int((box.top + box.bottom) / 2);
        check(touchMenuActionAt(app, float(x), float(y)) == action &&
              (box.bottom < std::min(pair.start.center.y, pair.end.center.y) ||
               box.top > std::max(pair.start.center.y, pair.end.center.y)),
              "the painted toolbar routes actions and clears both grips" + where);
        if (action == TOUCH_MORE) {
            handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(x, y));
            handleMouseUp(app, app.hwnd, 0, MAKELPARAM(x, y));
            check(app.showContextMenu && !app.touch.compactMenu && app.hasSelection,
                  "the ellipsis opens the full menu without clearing the selection" + where);
        }
    }
    const float y = app.scrollY;
    const size_t fixed = pair.end.offset;
    check(touchDown(app, app.hwnd, 110, grip(pair.start), ms += 1000) &&
          app.touch.phase == App::TouchGesture::Adjusting && !app.showContextMenu,
          "the start handle takes the press through the menu" + where);
    touchMove(app, app.hwnd, 110, gripOver(pair.start, before), ms += 60);
    check(app.selAnchor == fixed && app.selFocus < pair.start.offset && app.hasSelection,
          "only the grabbed end moves across lines" + where);
    const POINT crossed = gripOver(pair.start, after);
    touchMove(app, app.hwnd, 110, crossed, ms += 60);
    check(app.selAnchor == fixed && app.selFocus > fixed && app.hasSelection,
          "the moving handle can cross its anchor without losing the selection" + where);
    touchUp(app, app.hwnd, 110, crossed, ms += 50, false);
    check(app.showContextMenu && contextMenuItemEnabled(app, CTX_COPY) && !app.touch.flinging &&
          app.scrollY == y && !app.selecting, "adjusting opens Copy and never pans or follows a link" + where);
    auto next = touchSelectionHandles(app);
    check(next.end.visible && next.end.offset == app.selFocus, "the crossed end is now the trailing handle" + where);
    touchDown(app, app.hwnd, 111, grip(next.end), ms += 900);
    touchMove(app, app.hwnd, 111, gripOver(next.end, before), ms += 60);
    const auto kept = selected(app);
    touchUp(app, app.hwnd, 111, grip(next.end), ms += 60, true);
    check(!kept.empty() && kept == selected(app) && !app.showContextMenu && !app.touch.active,
          "cancel keeps the adjusted range without a click" + where);
}

// A finger from a point along a straight line: steps of (dx, dy) every
// `every` ms, then a rest of `rest` ms before it lifts
void swipe(App& app, UINT32 id, POINT from, int dx, int dy, int steps, double every, double rest) {
    check(touchDown(app, app.hwnd, id, from, ms), "the finger is taken");
    for (int i = 1; i <= steps; i++)
        touchMove(app, app.hwnd, id, shifted(from, dx * i, dy * i), ms += every);
    touchUp(app, app.hwnd, id, shifted(from, dx * steps, dy * steps), ms += rest, false);
}

void tapAt(App& app, UINT32 id, POINT at) {
    check(touchDown(app, app.hwnd, id, at, ms += 400), "the tap is taken");
    touchUp(app, app.hwnd, id, at, ms += 60, false);
}

// A frame in edit mode: the editor paints (its scrollable height comes
// from that) and the preview follows it, as each paint does
void editFrame(App& app) {
    ensureLayoutComplete(app);
    app.renderTarget->BeginDraw();
    renderEditor(app, editorPaneWidth(app));
    check(SUCCEEDED(app.renderTarget->EndDraw()), "the editor paints");
    syncPreviewToEditor(app);
}

void controlRoutingScenario(App& app) {
    PanelList list;
    app.showSearch = app.searchReplaceMode = true;
    for (float animation : {0.4f, 1.0f}) {
        app.searchAnimation = animation;
        app.renderTarget->BeginDraw();
        renderSearchOverlay(app);
        check(SUCCEEDED(app.renderTarget->EndDraw()), "replace bar paints");
        check(!app.searchReplaceHits.empty(), "replace controls have painted hit regions");
        for (const auto& hit : app.searchReplaceHits) {
            const auto& r = hit.first;
            POINT p{(LONG)((r.left + r.right) / 2), (LONG)((r.top + r.bottom) / 2)};
            check(touchTargetAt(app, p, list) == TouchTarget::None,
                  "every painted replace control keeps mouse emulation, including stacked buttons");
        }
    }
    app.showSearch = app.searchReplaceMode = false;
    const POINT preview{(LONG)(documentViewportX(app) + dpi(app, 12)), app.height / 2};
    openEditCtxMenu(app, app.hwnd, (float)preview.x, (float)preview.y);
    app.renderTarget->BeginDraw();
    renderEditCtxMenu(app);
    check(SUCCEEDED(app.renderTarget->EndDraw()), "editor menu paints across the pane boundary");
    POINT submenu{-1, -1};
    for (const auto& hit : app.editCtxHits) {
        if (hit.second == 110) submenu = {(LONG)((hit.first.left + hit.first.right) / 2),
                                        (LONG)((hit.first.top + hit.first.bottom) / 2)};
    }
    check(submenu.x >= documentViewportX(app), "the table menu entry is over the preview");
    check(!touchDown(app, app.hwnd, 60, submenu, ms += 1000), "an editor menu touch goes to mouse emulation");
    const auto source = app.editorText;
    const auto caret = app.editorCursorPos;
    handleMouseMove(app, app.hwnd, MAKELPARAM(submenu.x, submenu.y));
    handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(submenu.x, submenu.y));
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM(submenu.x, submenu.y));
    check(app.editCtxOpen && app.editCtxSub == 1 && app.editorText == source && app.editorCursorPos == caret,
          "the menu opens its submenu over the preview without changing source or caret");
    const POINT outside{app.width - (LONG)dpi(app, 24), (LONG)(chromeTopHeight(app) + dpi(app, 20))};
    handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(outside.x, outside.y));
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM(outside.x, outside.y));
    check(!app.editCtxOpen && !app.selecting && app.editorText == source && app.editorCursorPos == caret,
          "dismissing the editor menu consumes the click over the preview");
}

void editorHoldScenario(App& app) {
    app.editorScrollY = 0;
    editFrame(app);
    const auto original = app.editorText;
    const bool dirty = app.editorDirty;
    auto point = [&](const std::wstring& word) {
        const size_t at = app.editorText.find(word);
        check(at != std::wstring::npos, "editor hold fixture word exists");
        app.editorCursorPos = at + 1;
        D2D1_POINT_2F p{};
        check(editorCaretPoint(app, p), "editor hold word has a screen position");
        return POINT{(LONG)(p.x + dpi(app, 1)), (LONG)(p.y + dpi(app, 6))};
    };
    const POINT alpha = point(L"alpha"), beta = point(L"beta"), gamma = point(L"gamma");
    const POINT chinese = point(L"\u4e2d\u6587\u9009\u62e9\u6d4b\u8bd5");
    auto selection = [&]() {
        return app.editorText.substr(app.editorSelStart, app.editorSelEnd - app.editorSelStart);
    };
    check(touchDown(app, app.hwnd, 50, beta, ms += 1000), "editor held press is taken");
    touchHold(app, app.hwnd);
    check(selection() == L"beta" && !app.editorTextDrag.armed, "editor hold selects a word without arming text drag");
    touchMove(app, app.hwnd, 50, gamma, ms += 100);
    check(selection() == L"beta gamma", "editor hold grows forward by whole words");
    touchMove(app, app.hwnd, 50, alpha, ms += 100);
    check(selection() == L"alpha beta", "editor hold reverses around its original word");
    touchMove(app, app.hwnd, 50, chinese, ms += 100);
    check(selection() == L"beta gamma\n\u4e2d\u6587\u9009\u62e9\u6d4b\u8bd5", "editor hold extends across lines and CJK runs");
    const auto grown = selection();
    touchUp(app, app.hwnd, 50, chinese, ms += 50, false);
    check(app.editCtxOpen && selection() == grown && !app.editorSelecting,
          "editor lift opens its menu and preserves the expanded selection");
    auto handles = touchSelectionHandles(app);
    check(handles.start.visible && handles.end.visible, "source selection exposes both handles");
    if (handles.end.visible) {
        const auto fixed = handles.start.offset;
        const POINT at = gripOver(handles.end, gamma);
        touchDown(app, app.hwnd, 113, grip(handles.end), ms += 600);
        touchUp(app, app.hwnd, 113, at, ms += 100, false);
        check(app.editCtxOpen && app.editorSelStart == fixed && app.editorSelEnd < handles.end.offset &&
              app.editorSelEnd > fixed && !app.editorTextDrag.armed && app.editorText == original,
              "the source handle shrinks the range without dragging text");
    }
    closeEditCtxMenu(app);
    check(touchDown(app, app.hwnd, 51, beta, ms += 1000), "a hold on selected source is taken");
    touchHold(app, app.hwnd);
    touchCancel(app, app.hwnd);
    check(!app.editCtxOpen && selection() == L"beta" && !app.editorTextDrag.armed,
          "canceling an editor hold keeps its word without moving text or opening a menu");
    check(app.editorText == original && app.editorDirty == dirty, "touch selection never edits the source");
}

void scenario(App& app, const char* path, int width, float scale) {
    const std::string where = " (" + std::to_string(width) + ", " + std::to_string(scale).substr(0, 3) + "x)";
    app.contentScale = scale;
    app.width = (int)(width * scale);
    app.height = (int)(800 * scale);
    updateTextFormats(app);
    app.wrapCode = false;  // the long code line on one row, for a page that pans sideways (#324)
    check(openDocumentInViewer(app, toWide(path)), "the fixture opens" + where);
    ensureLayoutComplete(app);
    app.verticalScrollbarVisible = app.contentHeight > app.height;
    app.scrollX = app.targetScrollX = app.scrollY = app.targetScrollY = 0;
    app.hasSelection = app.selecting = false;
    const float maxY = app.contentHeight - app.height;
    check(maxY > 2000, "the page is several screens long" + where);
    PanelList list = PanelList::None;

    // What a finger drives where it lands
    const POINT middle{app.width / 2, app.height / 2};
    check(touchTargetAt(app, middle, list) == TouchTarget::Document, "a finger on the page drives the page" + where);
    check(touchTargetAt(app, POINT{app.width / 2, (LONG)(chromeTopHeight(app) / 2)}, list) == TouchTarget::None &&
              touchTargetAt(app, POINT{app.width - (LONG)dpi(app, 4), app.height / 2}, list) == TouchTarget::None,
          "the tab strip and the scrollbar keep Windows' mouse emulation" + where);
    app.showSettings = true;
    check(touchTargetAt(app, middle, list) == TouchTarget::None, "an open overlay keeps its mouse emulation" + where);
    app.showSettings = false;
    const POINT strip{app.width / 2, (LONG)(chromeTopHeight(app) / 2)};
    check(!touchDown(app, app.hwnd, 90, strip, ms) && !touchMove(app, app.hwnd, 90, shifted(strip, 40, 0), ms + 16) &&
              !touchUp(app, app.hwnd, 90, shifted(strip, 40, 0), ms + 32, false),
          "a touch on the tab strip goes on to Windows" + where);

    // A pan: within the slop nothing moves, then the page follows the
    // finger and nothing is selected; resting before lifting, no fling
    const POINT low{app.width / 2, app.height * 3 / 4};
    touchDown(app, app.hwnd, 103, low, ms += 800);
    touchUp(app, app.hwnd, 103, shifted(low, 0, -85), ms += 200, false);
    check(app.scrollY == 85 && !app.hasSelection && !app.touch.flinging,
          "a swipe with no intermediate message still pans" + where);
    app.scrollY = app.targetScrollY = 0;
    touchDown(app, app.hwnd, 102, low, ms += 800);
    check(handlePointerMessage(app, app.hwnd, WM_POINTERUPDATE,
          MAKEWPARAM(102, POINTER_MESSAGE_FLAG_CANCELED), 0) && !app.touch.active && !app.touch.flinging,
          "a cancelled pointer update ends a pending hold before its timer" + where);
    touchHold(app, app.hwnd);
    check(!app.selecting && !app.showContextMenu, "no hold after system cancellation" + where);
    check(touchDown(app, app.hwnd, 1, low, ms += 500), "the pan's finger is taken" + where);
    touchMove(app, app.hwnd, 1, shifted(low, 0, -(int)dpi(app, 6)), ms += 16);
    check(app.scrollY == 0 && !app.selecting && !app.hasSelection, "a finger within a few pixels moves nothing" + where);
    for (int i = 1; i <= 15; i++) touchMove(app, app.hwnd, 1, shifted(low, 0, -20 * i), ms += 16);
    check(std::fabs(app.scrollY - 300) < 1, "the page moves with the finger" + where + ": " + std::to_string(app.scrollY));
    check(!app.selecting && !app.hasSelection, "a finger's drag selects nothing" + where);
    touchUp(app, app.hwnd, 1, shifted(low, 0, -300), ms += 200, false);
    check(!app.touch.flinging && std::fabs(app.scrollY - 300) < 1,
          "a finger that rests before lifting leaves the page there" + where);

    // A flick at 3 px/ms carries on about 3 x 325 px, slowing every step
    app.scrollY = app.targetScrollY = 0;
    swipe(app, 2, low, 0, -30, 8, 10, 5);
    check(app.touch.flinging && std::fabs(app.scrollY - 240) < 1, "a flick goes on after the finger lifts" + where);
    const float released = app.scrollY;
    float lastStep = 1e9f;
    bool slowing = true;
    int steps = 0;
    while (app.touch.flinging && steps < 1000) {
        const float before = app.scrollY;
        touchFlingStep(app, app.hwnd, ms += 16);
        const float step = app.scrollY - before;
        if (step > lastStep + 0.01f) slowing = false;
        lastStep = step;
        steps++;
    }
    const float carried = app.scrollY - released;
    check(!app.touch.flinging && slowing && carried > 3 * 325 * 0.9f && carried < 3 * 325 * 1.01f,
          "the fling slows step by step and stops, about speed x 325 ms on" + where + ": " +
              std::to_string(carried));
    // ... and stops at the page's end; a new touch stops it at once
    app.scrollY = app.targetScrollY = maxY - 100;
    swipe(app, 3, low, 0, -30, 8, 10, 5);
    for (int i = 0; i < 200 && app.touch.flinging; i++) touchFlingStep(app, app.hwnd, ms += 16);
    check(!app.touch.flinging && std::fabs(app.scrollY - maxY) < 0.5f, "a fling stops at the page's end" + where);
    app.scrollY = app.targetScrollY = 0;
    swipe(app, 4, low, 0, -30, 8, 10, 5);
    const float caught = app.scrollY;
    check(app.touch.flinging, "a second flick flings");
    touchDown(app, app.hwnd, 5, middle, ms += 16);
    touchFlingStep(app, app.hwnd, ms += 16);
    check(!app.touch.flinging && app.scrollY == caught, "a finger coming down stops the fling" + where);
    touchUp(app, app.hwnd, 5, middle, ms += 300, true);

    // A tap follows a link, and leaves no hover behind
    app.scrollY = app.targetScrollY = 0;
    swipe(app, 52, low, 0, -10, 2, 10, 5);
    check(app.touch.flinging, "the page is flinging before a braking tap");
    const POINT brakeLink = wordPoint(app, L"jump to the end");
    const float brakeY = app.scrollY;
    touchDown(app, app.hwnd, 53, brakeLink, ms += 16);
    touchHold(app, app.hwnd); // even a queued timer must not select
    touchUp(app, app.hwnd, 53, brakeLink, ms += 600, false);
    check(!app.touch.flinging && app.scrollY == brakeY && !app.hasSelection && !app.showContextMenu,
          "catching a fling over a link only stops it, even if held");
    tapAt(app, 54, brakeLink);
    check(app.scrollY > maxY - dpi(app, 400), "the next deliberate tap follows the link");
    app.scrollY = app.targetScrollY = 0;
    swipe(app, 55, low, 0, -20, 4, 10, 5);
    const float beforeDrag = app.scrollY;
    swipe(app, 56, middle, 0, -20, 4, 16, 200);
    check(!app.touch.flinging && std::fabs(app.scrollY - beforeDrag - 80) < 1,
          "a braking press can continue directly into another pan");
    app.scrollY = app.targetScrollY = 0;
    tapAt(app, 6, wordPoint(app, L"jump to the end"));
    check(app.scrollY > maxY - dpi(app, 400) && !app.hasSelection && app.mouseX == -1 && app.hoveredLink.empty(),
          "a tap follows a link" + where + ": " + std::to_string(app.scrollY));

    // A double tap selects a word, the second tap a little off the first
    app.scrollY = app.targetScrollY = 0;
    const POINT marigold = wordPoint(app, L"marigold");
    tapAt(app, 7, marigold);
    check(!app.hasSelection, "one tap on a word selects nothing" + where);
    check(touchDown(app, app.hwnd, 8, shifted(marigold, 6, 5), ms += 150), "the second tap is taken");
    touchUp(app, app.hwnd, 8, shifted(marigold, 6, 5), ms += 60, false);
    check(selected(app) == L"marigold", "a double tap selects the word" + where);
    const auto wordHandles = touchSelectionHandles(app);
    check(wordHandles.start.visible && wordHandles.end.visible && wordHandles.start.x < wordHandles.end.x,
          "a double tap shows two distinct word handles" + where);
    check(touchDown(app, app.hwnd, 20, shifted(marigold, -4, 3), ms += 150), "the third tap is taken");
    touchUp(app, app.hwnd, 20, shifted(marigold, -4, 3), ms += 60, false);
    const std::wstring line = selected(app);
    check(app.selectionMode == App::SelectionMode::Line && line.size() > 20 &&
              line.find(L"marigold") != std::wstring::npos,
          "a third tap selects the line" + where);
    tapAt(app, 9, middle);
    check(!app.hasSelection, "a tap elsewhere puts the selection away" + where);

    // A held press selects the word, sliding on extends it, and the menu
    // opens where the finger lifts
    const POINT lavender = wordPoint(app, L"lavender"), rosemary = wordPoint(app, L"rosemary");
    check(touchDown(app, app.hwnd, 10, lavender, ms += 1000), "the held finger is taken");
    touchHold(app, app.hwnd);
    check(app.selecting && selected(app) == L"lavender", "a held press selects the word under it" + where);
    touchMove(app, app.hwnd, 10, shifted(lavender, 3, 2), ms += 100);
    check(selected(app) == L"lavender", "a held finger's tremor keeps the word" + where);
    touchMove(app, app.hwnd, 10, rosemary, ms += 200);
    const std::wstring grown = selected(app);
    check(grown.rfind(L"lavender", 0) == 0 && grown.size() > 16 &&
              grown.compare(grown.size() - 8, 8, L"rosemary") == 0 && app.scrollY == 0,
          "sliding on extends the selection word by word, without panning" + where);
    touchUp(app, app.hwnd, 10, rosemary, ms += 50, false);
    check(app.showContextMenu && !app.selecting && selected(app) == grown,
          "the context menu opens where the finger lifts, over the selection" + where);
    const std::string shot = "touch-" + std::to_string(width) + "-" +
        std::to_string(int(scale * 100)) + (app.theme.isDark ? "-dark.png" : "-light.png");
    app.contextMenuAnimation = 1;
    check(saveFramePreview(app, shot, [&] {
        std::vector<D2D1_RECT_F> bars;
        selectionHighlightRects(app, app.selAnchor, app.selFocus, 0, float(app.height), bars);
        app.brush->SetColor(themeSelectionColor(app.theme, D2D1::ColorF(0.2f, 0.4f, 0.9f, 0.35f)));
        for (auto r : bars) app.renderTarget->FillRectangle(selectionBarOnScreen(r, app.scrollX, app.scrollY), app.brush);
        renderTouchHandles(app);
        renderContextMenu(app);
    }), "touch handles and their menu paint" + where);
    handleScenario(app, marigold, wordPoint(app, L"between"), where);
    closeContextMenu(app);
    // Lost capture mid-hold keeps the word without the menu
    check(touchDown(app, app.hwnd, 11, marigold, ms += 1000), "another held finger is taken");
    touchHold(app, app.hwnd);
    touchCancel(app, app.hwnd);
    check(!app.selecting && !app.showContextMenu && selected(app) == L"marigold" && !app.touch.active,
          "a hold that loses its capture keeps the word, without the menu" + where);
    check(!touchUp(app, app.hwnd, 11, marigold, ms += 50, false), "its later lift is not taken");

    // A second finger: the first one's lift no longer taps
    app.scrollY = app.targetScrollY = 0;
    app.hasSelection = false;
    const POINT link = wordPoint(app, L"jump to the end");
    check(touchDown(app, app.hwnd, 12, link, ms += 1000) && touchDown(app, app.hwnd, 13, shifted(link, 0, 120), ms += 20),
          "a second finger is taken too");
    touchUp(app, app.hwnd, 13, shifted(link, 0, 120), ms += 40, false);
    touchUp(app, app.hwnd, 12, link, ms += 10, false);
    check(app.scrollY == 0, "with a second finger down, the first one's tap does not follow the link" + where);

    const float zoom = app.zoomFactor;
    touchDown(app, app.hwnd, 104, shifted(middle, -80, 0), ms += 700);
    touchDown(app, app.hwnd, 105, shifted(middle, 80, 0), ms += 10);
    touchMove(app, app.hwnd, 105, shifted(middle, 120, 0), ms += 20);
    check(std::fabs(app.zoomFactor - zoom * 1.25f) < 0.001f, "spreading two fingers zooms the page" + where);
    touchMove(app, app.hwnd, 105, shifted(middle, 80, 0), ms += 30);
    touchUp(app, app.hwnd, 104, shifted(middle, -80, 0), ms += 10, false);
    touchUp(app, app.hwnd, 105, shifted(middle, 80, 0), ms += 10, false);
    check(!app.touch.active && !app.touch.flinging && !app.hasSelection &&
          std::fabs(app.zoomFactor - zoom) < 0.001f, "the first finger can lift before the second" + where);
    updateTextFormats(app);
    ensureLayoutComplete(app);
    app.scrollY = app.targetScrollY = app.scrollX = app.targetScrollX = 0;

    // Sideways: the wide table and code line pan across, held to that way
    const float across = app.contentWidth - documentViewportWidth(app);
    check(across > dpi(app, 100), "the wide table and code line give the page a sideways scroll" + where);
    swipe(app, 14, middle, -20, -2, 10, 16, 200);
    check(std::fabs(app.scrollX - std::min(200.0f, across)) < 1 && app.scrollY == 0,
          "a sideways pan moves the page across, and only across" + where);
    app.scrollX = app.targetScrollX = 0;

    // The Contents: the list pans under the finger, the page stays, and a
    // tap on a row opens its section
    app.showToc = true;
    app.tocAnimation = 1;
    app.tocScroll = 0;
    app.tocPinned = false;
    app.tocFilter.clear();
    app.tocSpyOverride = -1;
    const D2D1_RECT_F rows = tocListRect(app);
    const bool wasLeft = app.tocOnLeft;
    for (bool left : {false, true}) {
        app.tocOnLeft = left;
        const POINT edge{(LONG)sidePanelResizeEdge(app, SidePanel::Contents), app.height / 2};
        check(touchTargetAt(app, edge, list) == TouchTarget::None,
              "both Contents resize edges keep mouse emulation instead of panning the list");
    }
    app.tocOnLeft = wasLeft;
    const POINT inList{(LONG)(rows.left + dpi(app, 40)), (LONG)(rows.bottom - dpi(app, 60))};
    check(touchTargetAt(app, inList, list) == TouchTarget::List && list == PanelList::Contents,
          "a finger on the Contents drives its list" + where);
    swipe(app, 15, inList, 0, -20, 10, 16, 200);
    check(std::fabs(app.tocScroll - 200) < 1 && app.scrollY == 0, "the Contents list moves with the finger" + where);
    const POINT top{(LONG)(rows.left + dpi(app, 40)), (LONG)(rows.top + dpi(app, 13))};
    const int heading = tocItemIndexAt(app, (float)top.x, (float)top.y);
    tapAt(app, 16, top);
    check(heading > 0 && app.tocSpyOverride == heading && !app.showToc && app.scrollY > 0,
          "a tap on a Contents row opens its section" + where);
    app.showToc = false;

    // Adjacent rows can be closer than the forgiving text double-tap radius.
    // Each list tap must still use the finger's actual landing point.
    app.showToc = true;
    app.tocAnimation = 1;
    app.tocScroll = 0;
    const auto listRect = tocListRect(app);
    const LONG rowX = (LONG)(listRect.left + dpi(app, 40));
    bool adjacent = false;
    for (LONG y = (LONG)listRect.top + 1; y < listRect.bottom - 1; ++y) {
        const int first = tocItemIndexAt(app, (float)rowX, (float)y);
        const int second = tocItemIndexAt(app, (float)rowX, (float)(y + 1));
        if (first < 0 || second <= first) continue;
        tapAt(app, 61, POINT{rowX, y});
        app.showToc = true;
        app.tocAnimation = 1;
        app.tocScroll = 0;
        touchDown(app, app.hwnd, 62, POINT{rowX, y + 1}, ms += 30);
        touchUp(app, app.hwnd, 62, POINT{rowX, y + 1}, ms += 40, false);
        check(app.tocSpyOverride == second, "nearby taps on adjacent rows activate the actual second row");
        adjacent = true;
        break;
    }
    check(adjacent, "the Contents has adjacent rows to test");
    app.showToc = false;

    app.scrollY = app.targetScrollY = 0;
    const POINT freshWord = wordPoint(app, L"marigold");
    tapAt(app, 63, freshWord);
    touchDown(app, app.hwnd, 64, freshWord, ms += 10);
    touchMove(app, app.hwnd, 64, shifted(freshWord, 0, (int)dpi(app, 20)), ms += 20);
    touchUp(app, app.hwnd, 64, shifted(freshWord, 0, (int)dpi(app, 20)), ms += 100, false);
    touchDown(app, app.hwnd, 65, freshWord, ms += 10);
    touchUp(app, app.hwnd, 65, freshWord, ms += 30, false);
    check(!app.hasSelection, "a tap after a pan starts a new click chain");
    touchDown(app, app.hwnd, 66, freshWord, ms += 10);
    touchUp(app, app.hwnd, 66, freshWord, ms += 30, true);
    touchDown(app, app.hwnd, 67, freshWord, ms += 10);
    touchUp(app, app.hwnd, 67, freshWord, ms += 30, false);
    check(!app.hasSelection, "a canceled contact resets the text tap chain");

    touchDown(app, app.hwnd, 68, freshWord, ms += 10);
    enterEditMode(app);
    touchHold(app, app.hwnd);
    check(!app.touch.active && !app.editorHasSelection && !app.editCtxOpen,
          "a delayed hold cannot select text after changing mode");
    exitEditMode(app);
    ensureLayoutComplete(app);
    swipe(app, 69, low, 0, -20, 4, 10, 5);
    check(app.touch.flinging && !app.touch.active, "a released gesture can still be flinging");
    const float idleY = app.scrollY;
    touchCancel(app, app.hwnd);
    touchFlingStep(app, app.hwnd, ms += 100);
    check(!app.touch.flinging && app.scrollY == idleY, "canceling without an active finger stops inertia too");

    // A mouse drag still selects
    app.scrollY = app.targetScrollY = 0;
    app.hasSelection = false;
    const POINT from = wordPoint(app, L"marigold"), to = wordPoint(app, L"rosemary");
    handleMouseMove(app, app.hwnd, MAKELPARAM(from.x, from.y));
    handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(from.x, from.y));
    handleMouseMove(app, app.hwnd, MAKELPARAM(to.x, to.y));
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM(to.x, to.y));
    check(app.hasSelection && selected(app).size() > 20 && app.scrollY == 0, "a mouse drag still selects text" + where);
    app.hasSelection = false;

    const float pageBeforeHelp = app.scrollY;
    app.showHelp = true;
    app.helpAnimation = 1;
    app.helpScroll = 0;
    app.renderTarget->BeginDraw();
    renderHelpOverlay(app);
    check(SUCCEEDED(app.renderTarget->EndDraw()), "help paints at the current width and scale");
    const auto help = helpPanelRect(app);
    const POINT helpPoint{(LONG)((help.left + help.right) / 2),
                          (LONG)(app.helpScrollbarTop + app.helpVisibleHeight - dpi(app, 40))};
    check(touchTargetAt(app, helpPoint, list) == TouchTarget::Help, "help text owns its touch scrolling");
    swipe(app, 73, helpPoint, 0, -20, 8, 16, 200);
    check(app.helpScroll > 0 && app.scrollY == pageBeforeHelp && app.showHelp,
          "help scrolls without moving or closing the document");
    swipe(app, 74, helpPoint, 0, -10, 3, 10, 5);
    check(app.touch.flinging, "help supports inertial scrolling");
    for (bool right : {false, true}) {
        app.showHelp = true;
        app.helpAnimation = 1;
        const POINT outside{(LONG)(right ? help.right + dpi(app, 8) : help.left - dpi(app, 8)), app.height / 2};
        check(!touchDown(app, app.hwnd, 75, outside, ms += 1000), "help backdrop leaves its tap to mouse emulation");
        handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(outside.x, outside.y));
        handleMouseUp(app, app.hwnd, 0, MAKELPARAM(outside.x, outside.y));
        check(!app.showHelp && !app.touch.flinging && app.scrollY == pageBeforeHelp,
              "either side closes help and consumes the click");
    }

    // Edit mode: the editor's text pans, a tap places the caret, and a pan
    // on the preview takes the editor along
    enterEditMode(app);
    app.editorShowPreview = true;
    app.editorScrollY = 0;
    editFrame(app);
    const float textX = editRailWidth(app) + (editorPaneWidth(app) - editRailWidth(app)) / 2;
    const POINT inEditor{(LONG)textX, app.height / 2};
    check(touchTargetAt(app, inEditor, list) == TouchTarget::Editor, "a finger on the editor's text drives the editor" + where);
    check(touchTargetAt(app, POINT{(LONG)(editorPaneWidth(app) - dpi(app, 6)), app.height / 2}, list) == TouchTarget::None,
          "the editor's scrollbar and seam keep the mouse emulation" + where);
    const auto savedCaret = app.editorCursorPos;
    const auto savedText = app.editorText;
    const float savedPreviewX = app.scrollX;
    const auto hBar = editorScrollbarH(app);
    check(hBar.maxScroll > 0, "an unwrapped fixture line overflows the source pane" + where);
    const POINT scrollbar{(LONG)(hBar.trackStart + hBar.trackLength / 2), app.height - 3};
    check(touchTargetAt(app, scrollbar, list) == TouchTarget::None,
          "the horizontal thumb keeps native mouse promotion" + where);
    swipe(app, 86, inEditor, -24, 0, 4, 16, 200);
    check(std::fabs(app.editorScrollX - std::min(96.0f, hBar.maxScroll)) < 1 &&
          app.editorScrollY == 0 && app.scrollX == savedPreviewX &&
          app.editorCursorPos == savedCaret && app.editorText == savedText,
          "a horizontal swipe pans only the source viewport" + where);
    swipe(app, 87, inEditor, 24, 0, 5, 16, 200);
    check(app.editorScrollX == 0, "horizontal panning stops at the left edge" + where);
    swipe(app, 88, inEditor, -16, 0, 3, 16, 5);
    const float beforeFling = app.editorScrollX;
    check(app.touch.flinging, "an unwrapped horizontal flick starts inertia" + where);
    touchFlingStep(app, app.hwnd, ms + 16);
    check(app.editorScrollX > beforeFling, "horizontal inertia pans source" + where);
    touchStopFling(app, app.hwnd);
    app.editorScrollX = 0;
    app.editorWordWrap = true;
    editFrame(app);
    swipe(app, 89, inEditor, -20, 0, 4, 16, 200);
    check(app.editorScrollX == 0 && !app.touch.flinging,
          "wrapped source does not pan horizontally" + where);
    app.editorWordWrap = false;
    editFrame(app);
    swipe(app, 17, inEditor, 0, -20, 15, 16, 200);
    check(std::fabs(app.editorScrollY - 300) < 1, "the editor's text moves with the finger" + where);
    const size_t caret = app.editorCursorPos;
    tapAt(app, 18, POINT{(LONG)textX, (LONG)(chromeTopHeight(app) + dpi(app, 80))});
    check(app.editorCursorPos != caret && !app.editorSelecting && !app.editorHasSelection,
          "a tap in the editor places the caret" + where);
    app.editorScrollY = 0;
    editFrame(app);
    const POINT inPreview{(LONG)(documentViewportX(app) + documentViewportWidth(app) / 2), app.height / 2};
    check(touchTargetAt(app, inPreview, list) == TouchTarget::Document, "a finger on the preview drives the page" + where);
    swipe(app, 19, inPreview, 0, -20, 15, 16, 200);
    editFrame(app);
    // The panes line up by source line (#280), so the page settles within
    // a line or so of where the finger took it
    check(app.editorScrollY > 0 && std::fabs(app.scrollY - 300) <= dpi(app, 90),
          "a pan on the preview takes the editor along" + where + ": page " + std::to_string(app.scrollY) +
              ", editor " + std::to_string(app.editorScrollY));
    // A preview link must survive the following frames' source-to-preview sync.
    app.editorScrollY = 0;
    editFrame(app);
    const auto sourceBeforeJump = app.editorText;
    const bool dirtyBeforeJump = app.editorDirty;
    const size_t caretBeforeJump = app.editorCursorPos;
    tapAt(app, 70, wordPoint(app, L"jump to the end"));
    check(app.editorScrollY > 0, "a preview anchor jump also moves the source viewport" + where);
    editFrame(app);
    editFrame(app);
    check(app.scrollY > app.height && app.editorScrollY > 0,
          "a preview anchor jump stays at its destination after repaint" + where);
    check(app.editorText == sourceBeforeJump && app.editorDirty == dirtyBeforeJump &&
              app.editorCursorPos == caretBeforeJump,
          "preview link navigation does not edit source or move its caret" + where);
    controlRoutingScenario(app);
    editorHoldScenario(app);
    app.editorScrollY = 0;
    editFrame(app);
    const auto sourceBeforeHold = app.editorText;
    const POINT previewFrom = wordPoint(app, L"lavender"), previewTo = wordPoint(app, L"rosemary");
    touchDown(app, app.hwnd, 71, previewFrom, ms += 1000);
    touchHold(app, app.hwnd);
    check(selected(app) == L"lavender", "split-preview hold selects rendered text");
    touchMove(app, app.hwnd, 71, previewTo, ms += 100);
    const auto previewSelection = selected(app);
    check(previewSelection.find(L"lavender") == 0 && previewSelection.find(L"rosemary") != std::wstring::npos,
          "split-preview hold extends through whole words");
    touchUp(app, app.hwnd, 71, previewTo, ms += 100, false);
    check(app.showContextMenu && !app.editCtxOpen && !app.selecting && selected(app) == previewSelection,
          "preview lift opens its copy menu and keeps the selection");
    check(contextMenuItemEnabled(app, CTX_COPY) && app.editorText == sourceBeforeHold,
          "preview copy is enabled without modifying source");
    auto previewHandles = touchSelectionHandles(app);
    check(previewHandles.start.visible && previewHandles.end.visible &&
          previewHandles.start.center.x >= documentViewportX(app), "both preview grips use pane coordinates");
    closeContextMenu(app);
    check(!app.tableCellRects.empty(), "preview hold fixture contains table cells");
    if (!app.tableCellRects.empty()) {
        const auto cell = app.tableCellRects.front();
        app.scrollY = app.targetScrollY = cell.rect.top - chromeTopHeight(app) - dpi(app, 80);
        const POINT p{(LONG)(documentViewportX(app) + cell.rect.left + dpi(app, 12)),
                      (LONG)(cell.rect.top - app.scrollY + dpi(app, 12))};
        touchDown(app, app.hwnd, 72, p, ms += 1000);
        touchHold(app, app.hwnd);
        check(!app.tableEditActive && app.selecting, "holding a preview cell selects instead of opening its editor");
        touchUp(app, app.hwnd, 72, p, ms += 100, false);
        check(app.showContextMenu && !app.tableEditActive, "table hold opens the preview copy menu");
        closeContextMenu(app);
    }
    // The existing application menu provides a touch exit without bypassing
    // the same unsaved-changes guard used by Esc.
    auto exitThroughMenu = [&] {
        openContextMenu(app, dpi(app, 4), chromeTopHeight(app), true);
        const auto& entries = contextMenuEntries(app);
        int row = -1;
        for (int i = 0; i < (int)entries.size(); ++i)
            if (entries[i].action == CTX_END_EDIT) row = i;
        check(row >= 0, "editing application menu offers Exit editing");
        if (row < 0) return;
        const int x = (int)(app.contextMenuX + dpi(app, 20));
        const int y = (int)(app.contextMenuY + contextMenuItemTop(app, row) + contextMenuItemHeight(app) / 2);
        handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(x, y));
        handleMouseUp(app, app.hwnd, 0, MAKELPARAM(x, y));
    };
    const auto pathBeforeExit = app.currentFile;
    keystroke(app, 'X', {}, L'x');
    const auto changedText = app.editorText;
    check(app.editorDirty, "the exit-menu fixture has an unsaved edit");
    exitThroughMenu();
    check(app.editMode && app.confirmExitPending && app.editorText == changedText,
          "Exit editing asks before discarding unsaved source");
    confirmExitAction(app, app.hwnd, 3);
    check(app.editMode && app.editorDirty && !app.confirmExitPending,
          "Keep editing cancels the menu exit");
    exitThroughMenu();
    confirmExitAction(app, app.hwnd, 2);
    check(!app.editMode && app.currentFile == pathBeforeExit, "discard returns to the same document's reader");
    enterEditMode(app);
    exitThroughMenu();
    check(!app.editMode && !app.confirmExitPending && app.currentFile == pathBeforeExit,
          "a clean editor closes directly from the application menu");
}
}  // namespace

int runTouchTests(const char* path) {
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Touch tests", WS_POPUP, 0, 0, 1050, 800,
                               nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    check(!requestTouchKeyboard(nullptr), "a missing window never requests the system keyboard");
    check(!requestTouchKeyboard(app.hwnd), "a hidden test window cannot take over the system keyboard");
    Settings settings;
    settings.keyProfile = "windows";
    applyKeymap(app, settings);
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (int width : {1050, 650})
            for (float scale : {1.0f, 1.5f}) scenario(app, path, width, scale);
    }
    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Touch gestures: " << failures << " failures\n";
    return failures ? 1 : 0;
}

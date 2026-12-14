#include "touch.h"

#include "editor.h"
#include "editrail.h"
#include "i18n.h"
#include "live_editor.h"
#include "overlays.h"
#include "selection.h"
#include "sheet_ui.h"
#include "ui_paint.h"

#include <algorithm>
#include <cmath>

namespace {
using Phase = App::TouchGesture::Phase;

// Only measure the two ends, even for Select all. In a table the visual
// order of wrapped cells is not necessarily their order in docText.
void pageEnds(const App& app, TouchHandles& pair) {
    const App::TextRect *first = nullptr, *last = nullptr;
    for (const auto& r : app.textRects) {
        if (!r.docLength || r.docStart >= pair.end.offset ||
            r.docStart + r.docLength <= pair.start.offset) continue;
        if (!first || r.docStart < first->docStart) first = &r;
        if (!last || r.docStart + r.docLength > last->docStart + last->docLength) last = &r;
    }
    auto edge = [&](TouchHandle& h, const App::TextRect* r, bool trailing) {
        if (!r || r->rect.bottom < app.scrollY || r->rect.top > app.scrollY + app.height) return;
        D2D1_RECT_F bar{};
        if (!selectionRangeRect(app, *r, pair.start.offset, pair.end.offset, bar)) return;
        float x = trailing ? bar.right : bar.left;
        // A trailing edge can be to the left of a glyph (RTL), and the
        // space between two words can belong to the run but neither rect.
        if (r->runIndex < app.layoutTextRuns.size()) {
            const auto& run = app.layoutTextRuns[r->runIndex];
            const size_t at = h.offset - (trailing ? 1 : 0);
            if (run.layout && at >= run.docStart && at - run.docStart < run.docLength) {
                DWRITE_HIT_TEST_METRICS m{};
                float dx, dy;
                if (SUCCEEDED(run.layout->HitTestTextPosition(UINT32(at - run.docStart), trailing, &dx, &dy, &m)))
                    x = run.pos.x + dx;
            }
        }
        h.x = x + documentViewportX(app) - app.scrollX;
        h.top = bar.top - app.scrollY;
        h.bottom = bar.bottom - app.scrollY;
    };
    edge(pair.start, first, false);
    edge(pair.end, last, true);
}

void editorEnds(App& app, TouchHandles& pair) {
    for (auto* h : {&pair.start, &pair.end}) {
        D2D1_POINT_2F p{};
        float height = 0;
        const bool trailing = h == &pair.end;
        if (editorLiveOn(app)) {
            if (!liveCaretClientPointAt(app, h->offset, trailing, p, height)) continue;
        } else {
            if (!editorCaretPointAt(app, h->offset, trailing, p)) continue;
            height = app.editorTextFormat->GetFontSize() * 1.5f;
        }
        h->x = p.x;
        h->top = p.y;
        h->bottom = p.y + height;
    }
}

void cardEnds(App& app, SheetDoc& doc, TouchHandles& pair) {
    D2D1_RECT_F r{};
    float scale;
    if (!sheetui::editRect(app, doc, r, scale)) return;
    const auto* layout = sheetui::editLayout(app, doc, (r.right - r.left) / scale);
    for (auto* h : {&pair.start, &pair.end}) {
        float x, y, height;
        if (!live::caretPoint(layout, 0, h->offset, x, y, height, h == &pair.end)) continue;
        h->x = r.left + x * scale;
        h->top = r.top + (y - doc.edit.scrollY) * scale;
        h->bottom = h->top + height * scale;
        if (h->bottom <= r.top || h->top >= r.bottom) h->bottom = h->top;
    }
}

D2D1_RECT_F pane(const App& app) {
    const bool source = app.touch.handles == TouchTarget::Editor;
    const float left = source ? editRailWidth(app) : documentViewportX(app);
    const float right = source ? editorPaneWidth(app) : left + documentViewportWidth(app);
    return {left, chromeTopHeight(app), right, float(app.height)};
}

void adjust(App& app, POINT pt) {
    const auto& t = app.touch;
    const auto area = pane(app);
    const float x = std::clamp(pt.x + t.grab.x, area.left, std::max(area.left, area.right - 1));
    const float y = std::clamp(pt.y + t.grab.y, area.top, std::max(area.top, area.bottom - 1));
    if (t.handles == TouchTarget::Editor) {
        editorMoveTouchHandle(app, t.fixedEnd, int(x), int(y));
    } else if (t.handles == TouchTarget::Sheet) {
        SheetDoc* doc = activeSheet(app);
        D2D1_RECT_F r{};
        float scale;
        if (!doc || !sheetui::editRect(app, *doc, r, scale) || t.fixedEnd > doc->edit.text.size()) return;
        const auto* layout = sheetui::editLayout(app, *doc, (r.right - r.left) / scale);
        if (!layout) return;
        size_t at = live::positionAt(layout, 0, doc->edit.text.size(), (x - r.left) / scale,
                                     (y - r.top) / scale + doc->edit.scrollY);
        if (at == t.fixedEnd) return;
        doc->edit.anchor = t.fixedEnd;
        doc->edit.caret = at;
        doc->edit.preferredX = -1;
    } else if (editorLiveOn(app)) {
        liveMoveTouchHandle(app, t.fixedEnd, int(x), int(y));
    } else {
        const size_t at = selectionOffsetAtPoint(app, x - documentViewportX(app) + app.scrollX, y + app.scrollY);
        if (at == t.fixedEnd || t.fixedEnd > app.docText.size()) return;
        app.selAnchor = t.fixedEnd;
        app.selFocus = at;
        app.selectionMode = App::SelectionMode::Normal;
        app.hasSelection = true;
    }
    InvalidateRect(app.hwnd, nullptr, FALSE);
}
}  // namespace

TouchHandles touchSelectionHandles(App& app) {
    const auto target = app.touch.handles;
    TouchHandles pair;
    if (target == TouchTarget::None || !touchViewUnchanged(app) || app.showHelp || app.showLightbox ||
        app.showSettings || app.showThemeEditor || app.showShortcutEditor || app.showThemeChooser ||
        app.showPrintPreview || app.confirmExitPending || app.createRefPending || app.annotEditorOpen ||
        app.showTabSwitcher || app.showTabMenu || app.gotoLineOpen || app.signalTrayOpen ||
        (app.showContextMenu && app.applicationMenu) || app.editCtxRailOnly || app.tableEditActive) return pair;
    if (target == TouchTarget::Sheet) {
        SheetDoc* doc = activeSheet(app);
        if (!doc || doc->menuOpen || doc->editing == SheetDoc::Edit::None || !doc->edit.hasSelection()) return pair;
        pair.start.offset = doc->edit.selStart();
        pair.end.offset = doc->edit.selEnd();
        cardEnds(app, *doc, pair);
    } else if (target == TouchTarget::Editor || editorLiveOn(app)) {
        if (!app.editorHasSelection || !app.editorExtraCarets.empty()) return pair;
        pair.start.offset = std::min(app.editorSelStart, app.editorSelEnd);
        pair.end.offset = std::max(app.editorSelStart, app.editorSelEnd);
        if (pair.start.offset == pair.end.offset || pair.end.offset > app.editorText.size()) return pair;
        editorEnds(app, pair);
    } else {
        if (!app.hasSelection) return pair;
        pair.start.offset = std::min(app.selAnchor, app.selFocus);
        pair.end.offset = std::max(app.selAnchor, app.selFocus);
        if (pair.start.offset == pair.end.offset || pair.end.offset > app.docText.size()) return pair;
        pageEnds(app, pair);
    }
    const auto area = pane(app);
    const float pad = dpi(app, 10);
    if (area.right - area.left < pad * 2 || area.bottom - area.top < pad * 2) return pair;
    for (auto* h : {&pair.start, &pair.end}) {
        if (h->bottom <= h->top || h->bottom <= area.top || h->top >= area.bottom ||
            h->x < area.left || h->x > area.right) continue;
        h->top = std::max(area.top, h->top);
        h->bottom = std::min(area.bottom, h->bottom);
        // Put the discs on opposite sides of the line so even a single
        // selected glyph has two distinct targets. Flip at a viewport edge.
        bool above = h == &pair.start;
        if (h->top < area.top + 2 * pad) above = false;
        if (h->bottom > area.bottom - 2 * pad) above = true;
        h->center.x = std::clamp(h->x, area.left + pad, area.right - pad);
        h->center.y = std::clamp(above ? h->top - pad : h->bottom + pad, area.top + pad, area.bottom - pad);
        h->visible = true;
    }
    if (pair.start.visible && pair.end.visible &&
        std::hypot(pair.start.center.x - pair.end.center.x, pair.start.center.y - pair.end.center.y) < 2 * pad) {
        pair.start.center.x = std::max(area.left + pad, pair.start.center.x - pad);
        pair.end.center.x = std::min(area.right - pad, std::max(pair.end.center.x + pad, pair.start.center.x + 2 * pad));
        pair.start.center.x = std::max(area.left + pad, pair.end.center.x - 2 * pad);
    }
    return pair;
}

void renderTouchHandles(App& app) {
    if (!app.brush || !app.renderTarget || app.touch.handles == TouchTarget::None) return;
    const auto pair = touchSelectionHandles(app);
    auto ink = themeUiAccent(app.theme);
    ink.a = 1.0f;
    for (const auto* h : {&pair.start, &pair.end}) {
        if (!h->visible) continue;
        const bool active = app.touch.phase == Phase::Adjusting && h->offset != app.touch.fixedEnd;
        const float r = dpi(app, active ? 9.0f : 7.5f);
        const auto disc = D2D1::Ellipse(h->center, r, r);
        const auto top = D2D1::Point2F(h->x, h->top), bottom = D2D1::Point2F(h->x, h->bottom);
        app.brush->SetColor(ink);
        app.renderTarget->DrawLine(top, bottom, app.brush, dpi(app, 2));
        app.renderTarget->DrawLine(h->center.y < h->top ? top : bottom, h->center, app.brush, dpi(app, 2));
        app.renderTarget->FillEllipse(disc, app.brush);
        app.brush->SetColor(D2D1::ColorF(app.theme.isDark ? 0x191919 : 0xffffff));
        app.renderTarget->DrawEllipse(disc, app.brush, dpi(app, 1.5f));
    }
}

bool touchHandlePress(App& app, POINT pt) {
    auto& t = app.touch;
    const auto pair = touchSelectionHandles(app);
    const TouchHandle* hit = nullptr;
    float closest = dpi(app, 22);
    for (const auto* h : {&pair.start, &pair.end}) {
        if (!h->visible) continue;
        const float d = std::hypot(h->center.x - pt.x, h->center.y - pt.y);
        // Leave taps on the word itself available for a triple tap.
        if (d >= closest || (pt.y >= h->top && pt.y <= h->bottom && d > dpi(app, 10))) continue;
        hit = h;
        closest = d;
    }
    if (!hit) return false;
    t.fixedEnd = hit == &pair.start ? pair.end.offset : pair.start.offset;
    t.grab = {hit->x - pt.x, (hit->top + hit->bottom) * 0.5f - pt.y};
    closeContextMenu(app);
    closeEditCtxMenu(app);
    if (editorLiveOn(app)) liveCloseMenu(app);
    if (t.handles == TouchTarget::Sheet) sheetCloseTextMenu(app);
    InvalidateRect(app.hwnd, nullptr, FALSE);
    return true;
}

void touchHandleMove(App& app, POINT pt) {
    adjust(app, pt);
    const auto r = pane(app);
    const float band = dpi(app, 28);
    if (pt.y < r.top + band || pt.y > r.bottom - band || pt.x < r.left + band || pt.x > r.right - band)
        SetTimer(app.hwnd, TIMER_TOUCH_SELECTION, 25, nullptr);
    else KillTimer(app.hwnd, TIMER_TOUCH_SELECTION);
}

void touchSelectionScroll(App& app, HWND hwnd) {
    auto& t = app.touch;
    if (t.phase != Phase::Adjusting || !touchViewUnchanged(app)) {
        KillTimer(hwnd, TIMER_TOUCH_SELECTION);
        return;
    }
    const auto r = pane(app);
    const float band = dpi(app, 28);
    auto step = [band](float p, float lo, float hi) {
        return std::clamp(p - std::clamp(p, lo + band, std::max(lo + band, hi - band)), -band, band) * 0.6f;
    };
    float x, y;
    touchScrollPosition(app, t.target, t.list, x, y);
    x += step(float(t.last.x), r.left, r.right);
    y += step(float(t.last.y), r.top, r.bottom);
    if (touchScrollTo(app, t.target, t.list, x, y)) adjust(app, t.last);
    else KillTimer(hwnd, TIMER_TOUCH_SELECTION);
}

// Keep the popup clear of both handles. Tall menus can sit beside a word
// even when they cannot fit above or below it.
void placeTouchMenu(App& app, float width, float height, float& x, float& y) {
    const auto pair = touchSelectionHandles(app);
    if (!pair.start.visible && !pair.end.visible) return;
    const auto a = pair.start.visible ? pair.start.center : pair.end.center;
    const auto b = pair.end.visible ? pair.end.center : a;
    const float pad = dpi(app, 24), edge = dpi(app, 8);
    const float left = std::min(a.x, b.x), right = std::max(a.x, b.x);
    const float above = std::min(a.y, b.y) - height - pad, below = std::max(a.y, b.y) + pad;
    const float top = chromeTopHeight(app) + edge;
    x = (left + right - width) * 0.5f;
    if (above >= top) y = above;
    else if (below + height <= app.height - edge) y = below;
    else {
        x = right + pad + width <= app.width - edge ? right + pad : left - width - pad;
        y = (a.y + b.y - height) * 0.5f;
    }
    x = std::clamp(x, edge, std::max(edge, app.width - width - edge));
    y = std::clamp(y, top, std::max(top, app.height - height - edge));
}

// Present the existing commands in one row. The ellipsis expands the
// original menu, including formatting, insertion and document actions.
bool renderTouchMenu(App& app) {
    auto& t = app.touch;
    if (!t.compactMenu || t.handles == TouchTarget::None) return false;
    const bool source = t.handles == TouchTarget::Editor;
    const bool liveText = editorLiveOn(app) || t.handles == TouchTarget::Sheet;
    const float shift = editorLiveOn(app) ? documentViewportX(app) : 0;
    struct Button { int id; const wchar_t* text; float width; };
    std::vector<Button> buttons;
    float width = 0;
    auto add = [&](int id, const wchar_t* label) {
        const float w = std::max(dpi(app, 44), paint::labelWidth(app, label, uiscale::Type::Body) + dpi(app, 26));
        buttons.push_back({id, label, w});
        width += w;
    };
    if (source || liveText) {
        add(source ? 100 : live::CMD_CUT, tr(app, "ectx.cut"));
        add(source ? 101 : live::CMD_COPY, tr(app, "ectx.copy"));
        if (IsClipboardFormatAvailable(CF_UNICODETEXT))
            add(source ? 102 : live::CMD_PASTE, tr(app, "ectx.paste"));
    } else {
        add(CTX_COPY, tr(app, "ctx.copy"));
        add(CTX_SELECT_ALL, tr(app, "ctx.select_all"));
        if (contextMenuItemEnabled(app, CTX_ANNOTATE)) add(CTX_ANNOTATE, tr(app, "ctx.annotate"));
    }
    if (source || liveText || !app.editMode) add(TOUCH_MORE, L"\u2026");
    const float height = dpi(app, 44);
    const float fit = std::min(1.0f, std::max(1.0f, app.width - shift - dpi(app, 16)) / width);
    float x = dpi(app, 8), y = chromeTopHeight(app) + dpi(app, 8);
    placeTouchMenu(app, width * fit, height, x, y);
    x = std::max(dpi(app, 8), x - shift);
    const auto surface = paint::surface(app);
    paint::menuPanel(app, {x, y, x + width * fit, y + height});
    t.menuHits.clear();
    for (const auto& button : buttons) {
        const D2D1_RECT_F r{x, y, x + button.width * fit, y + height};
        if (!t.menuHits.empty())
            paint::line(app, {x, y + dpi(app, 12)}, {x, y + height - dpi(app, 12)}, surface.border, dpi(app, 1));
        auto label = r;
        label.top = paint::lineTop(app, r.top, height, uiscale::Type::Body);
        paint::label(app, button.text, uiscale::Type::Body, label, surface.text, DWRITE_TEXT_ALIGNMENT_CENTER);
        t.menuHits.emplace_back(r, button.id);
        x = r.right;
    }
    return true;
}

int touchMenuActionAt(const App& app, float x, float y) {
    for (const auto& [r, id] : app.touch.menuHits)
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return id;
    return -1;
}

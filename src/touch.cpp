// Touch (#286): a finger pans instead of selecting, taps click, and a held
// press selects. Suggested by @SHM-white. See touch.h.
// Include WinRT before app.h imports qmd names (including Color).
#include <inputpaneinterop.h>
#include <windows.ui.viewmanagement.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>
#include "touch.h"

#include "editor.h"
#include "editrail.h"
#include "frontmatter_ui.h"
#include "input.h"
#include "live_editor.h"
#include "overlays.h"
#include "render.h"
#include "search.h"
#include "selection.h"
#include "sheet_ui.h"
#include "sidepanels.h"
#include "tableedit.h"
#include "startpage.h"
#include "tabs.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr UINT kHoldMs = 500;          // a press held this long selects
constexpr double kSpeedWindowMs = 100;  // a flick's speed is taken over this
constexpr double kRestMs = 80;          // still this long before lifting: no fling
constexpr double kFlingTauMs = 325;     // a fling slows by 1/e in this time

using Phase = App::TouchGesture::Phase;
using View = App::TouchGesture::View;

// Movement under this is still a tap or a hold
float slop(const App& app) { return dpi(app, 10.0f); }

bool holds(TouchTarget target) {
    return target == TouchTarget::Document || target == TouchTarget::Editor || target == TouchTarget::Sheet;
}

View currentView(const App& app) {
    if (!app.editMode) return sheetActive(app) ? View::Sheet : View::Reader;
    if (app.editorReadingPreview) return View::Preview;
    if (editorLiveOn(app)) return View::Live;
    return editSplitPreview(app) ? View::Split : View::Source;
}

bool inside(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

void resetTap(App& app) {
    app.touch.tapMs = 0;
    app.touch.tapTarget = TouchTarget::None;
    app.lastClickTime = {};
    app.clickCount = 0;
}

bool isExtra(const App::TouchGesture& t, UINT32 pointer) {
    return std::find(t.extra.begin(), t.extra.end(), pointer) != t.extra.end();
}

// A sheet's menu, or the text menu of a card being typed in
bool sheetMenuUp(const App& app) {
    const SheetDoc* doc = activeSheet(const_cast<App&>(app));
    return doc && (doc->menuOpen || doc->edit.menu.open);
}

// Menus and modal prompts take their own touches through the mouse.
bool overlayUp(const App& app) {
    return app.showShortcutEditor || app.showPrintPreview ||
           app.showContextMenu || app.editCtxOpen || app.showTabMenu || app.showTabSwitcher ||
           liveMenuOpen(app) || sheetMenuUp(app) ||
           app.confirmExitPending || app.createRefPending ||
           (app.annotEditorOpen && !app.editMode) || app.signalTrayOpen || app.gotoLineOpen ||
           app.appMenuPressed;
}

// Never give a delayed press, release or fling to a different view. The
// editor can change between Source, Live and Read without leaving edit mode.
bool sameContext(const App& app) {
    const auto& t = app.touch;
    if (!touchViewUnchanged(app) || overlayUp(app)) return false;
    if (app.showLightbox || t.target == TouchTarget::Lightbox)
        return app.showLightbox && t.target == TouchTarget::Lightbox;
    if (app.showThemeEditor || t.target == TouchTarget::Colors || t.target == TouchTarget::Fonts)
        return app.showThemeEditor && (t.target == TouchTarget::Colors || t.target == TouchTarget::Fonts);
    if (app.showThemeChooser || t.target == TouchTarget::Themes)
        return app.showThemeChooser && t.target == TouchTarget::Themes;
    if (app.showSettings || t.target == TouchTarget::Settings || t.target == TouchTarget::Properties)
        return app.showSettings && app.settingsSection == t.settingsSection &&
               (t.target == TouchTarget::Settings || t.target == TouchTarget::Properties);
    if (app.showHelp || t.target == TouchTarget::Help)
        return app.showHelp && t.target == TouchTarget::Help;
    if (t.target == TouchTarget::List) {
        PanelListView view;
        return panelListView(app, t.list, view);
    }
    return !startPageActive(app);
}

bool onSidePanel(const App& app, float x) {
    if (app.editMode) return false;
    if (app.showFolderBrowser) {
        const FolderBrowserMetrics g = folderBrowserMetrics(app);
        if (x >= g.cardLeft && x <= g.cardRight) return true;
    }
    if (contentsSlotOpen(app)) {
        const float width = tocPanelWidth(app);
        const float left = tocPanelX(app, width);
        if (x >= left && x <= left + width) return true;
    }
    return false;
}

bool onSearchBar(const App& app, float x, float y) {
    if (!app.showSearch) return false;
    D2D1_RECT_F bar = searchBarDrawRect(app);
    // The replace row sits under the find row
    if (app.editMode && app.searchReplaceMode) bar.bottom = searchReplaceRowRect(app).bottom;
    const float margin = dpi(app, 8.0f);
    return x >= bar.left - margin && x <= bar.right + margin && y >= bar.top - margin &&
           y <= bar.bottom + margin;
}

// Where a target scrolls to, and how far each way it can go
void scrollOf(const App& app, TouchTarget target, PanelList list, float& x, float& y) {
    x = y = 0;
    switch (target) {
        case TouchTarget::Document: x = app.scrollX; y = app.scrollY; break;
        case TouchTarget::Editor: x = app.editorScrollX; y = app.editorScrollY; break;
        case TouchTarget::Sheet:
            // A sheet's camera, in pixels so a finger's travel moves it
            if (SheetDoc* doc = activeSheet(const_cast<App&>(app))) {
                x = doc->camX * sheetui::scale(app, *doc);
                y = doc->camY * sheetui::scale(app, *doc);
            }
            break;
        case TouchTarget::Help: y = app.helpScroll; break;
        case TouchTarget::Lightbox: x = -app.lightboxPanX; y = -app.lightboxPanY; break;
        case TouchTarget::Settings: y = app.settingsScroll; break;
        case TouchTarget::Properties: y = app.frontmatterScroll; break;
        case TouchTarget::Themes: y = app.themeChooserScroll; break;
        case TouchTarget::Fonts: y = app.themeEditorFontScroll; break;
        case TouchTarget::Colors: y = app.themeEditorColorScroll; break;
        case TouchTarget::List: {
            PanelListView view;
            if (panelListView(app, list, view)) y = view.scroll;
            break;
        }
        default: break;
    }
}

void scrollRange(const App& app, TouchTarget target, PanelList list, float& maxX, float& maxY) {
    maxX = maxY = 0;
    switch (target) {
        case TouchTarget::Help:
            maxY = app.showHelp ? std::max(0.0f, app.helpContentHeight - app.helpVisibleHeight) : 0;
            break;
        case TouchTarget::Document:
            maxX = std::max(0.0f, app.contentWidth - documentViewportWidth(app));
            maxY = std::max(0.0f, (editorLiveOn(app) ? livePageHeight(app) : app.contentHeight) - app.height);
            break;
        case TouchTarget::Settings: maxY = app.settingsScrollMax; break;
        case TouchTarget::Properties: maxY = app.frontmatterScrollMax; break;
        case TouchTarget::Themes: maxY = app.themeChooserScrollMax; break;
        case TouchTarget::Fonts: maxY = app.themeEditorFontScrollMax; break;
        case TouchTarget::Colors: maxY = app.themeEditorColorScrollMax; break;
        case TouchTarget::Editor:
            maxX = editorScrollbarH(app).maxScroll;
            maxY = std::max(0.0f, app.editorContentHeight - static_cast<float>(app.height));
            break;
        case TouchTarget::Lightbox:
        case TouchTarget::Sheet:
            // A canvas can pan in either direction from the origin
            maxX = maxY = 1e9f;
            break;
        case TouchTarget::List: {
            PanelListView view;
            if (panelListView(app, list, view)) maxY = panelListScrollbar(app, view).maxScroll;
            break;
        }
        default: break;
    }
}

// Scrolls a target to a position, kept within its range (written back);
// true when it moved
bool scrollTo(App& app, TouchTarget target, PanelList list, float& x, float& y) {
    float maxX, maxY, oldX, oldY;
    scrollRange(app, target, list, maxX, maxY);
    scrollOf(app, target, list, oldX, oldY);
    if (target != TouchTarget::Sheet && target != TouchTarget::Lightbox) {
        x = std::clamp(x, 0.0f, maxX);
        y = std::clamp(y, 0.0f, maxY);
    }
    if (std::fabs(x - oldX) < 0.01f && std::fabs(y - oldY) < 0.01f) return false;
    switch (target) {
        case TouchTarget::Document:
            app.scrollX = app.targetScrollX = x;
            app.scrollY = app.targetScrollY = y;
            // Beside the editor, the editor goes where the page is taken,
            // as for a drag on the preview's scrollbar (#280)
            if (app.editMode) editorFollowPreview(app);
            break;
        case TouchTarget::Editor: app.editorScrollX = x; app.editorScrollY = y; break;
        case TouchTarget::Help: app.helpScroll = y; break;
        case TouchTarget::Lightbox: app.lightboxPanX = -x; app.lightboxPanY = -y; break;
        case TouchTarget::Settings: settingsScrollTo(app, y); break;
        case TouchTarget::Properties: app.frontmatterScroll = y; break;
        case TouchTarget::Themes: themeChooserScrollTo(app, y); break;
        case TouchTarget::Fonts: app.themeEditorFontScroll = y; break;
        case TouchTarget::Colors: app.themeEditorColorScroll = y; break;
        case TouchTarget::List: setPanelListScroll(app, list, y); break;
        case TouchTarget::Sheet:
            if (SheetDoc* doc = activeSheet(app)) {
                float s = sheetui::scale(app, *doc);
                doc->camX = x / s;
                doc->camY = y / s;
                doc->flight.active = false;
                doc->placed = true;
            }
            break;
        default: break;
    }
    InvalidateRect(app.hwnd, nullptr, FALSE);
    return true;
}

bool pansAcross(const App& app, TouchTarget target) {
    if (target == TouchTarget::Editor) return editorScrollbarH(app).maxScroll > 0;
    return target == TouchTarget::Document && app.contentWidth > documentViewportWidth(app);
}

bool drives(const App::TouchGesture& t, UINT32 id) {
    return t.active && (id == t.pointer || (t.phase == Phase::Pinching && id == t.partner));
}

float distance(POINT a, POINT b) {
    return std::hypot(float(a.x - b.x), float(a.y - b.y));
}

D2D1_POINT_2F midpoint(POINT a, POINT b) {
    return {(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
}

// Keep the content between the two fingers under their moving centre.
// Scale from the last accepted span so reversing at a zoom limit works
// immediately. Two nearly coincident contacts must never divide by zero.
void pinch(App& app) {
    auto& t = app.touch;
    const auto center = midpoint(t.last, t.partnerPoint);
    const auto before = t.pinchCenter;
    const float span = std::max(slop(app), distance(t.last, t.partnerPoint));
    if (!t.pinchMoved && std::fabs(span - t.pinchSpan) < slop(app) &&
        std::hypot(center.x - before.x, center.y - before.y) < slop(app)) return;
    t.pinchMoved = true;
    const float factor = span / t.pinchSpan;
    t.pinchSpan = span;
    t.pinchCenter = center;
    if (t.target == TouchTarget::Sheet) {
        if (SheetDoc* doc = activeSheet(app)) {
            const auto anchor = sheetui::toSheet(app, *doc, before.x, before.y);
            doc->zoom = std::clamp(doc->zoom * factor, 0.05f, 4.0f);
            const auto after = sheetui::toSheet(app, *doc, center.x, center.y);
            doc->camX += anchor.x - after.x;
            doc->camY += anchor.y - after.y;
            doc->flight.active = false;
            doc->placed = true;
            doc->zoomChangedMs = sheetui::nowMs();
            sheetui::ensureTimer(app);
        }
    } else if (t.target == TouchTarget::Lightbox) {
        const float old = app.lightboxZoom;
        app.lightboxZoom = std::clamp(old * factor, 0.2f, 10.0f);
        const float ratio = app.lightboxZoom / old;
        const float cx = app.width * 0.5f, cy = (app.height + chromeTopHeight(app)) * 0.5f;
        app.lightboxPanX = center.x - cx - (before.x - cx - app.lightboxPanX) * ratio;
        app.lightboxPanY = center.y - cy - (before.y - cy - app.lightboxPanY) * ratio;
    } else {
        const float old = app.zoomFactor;
        if (factor != 1.0f) setDocumentZoom(app, old * factor);
        const float ratio = app.zoomFactor / old;
        const float top = chromeTopHeight(app);
        auto anchored = [ratio](float scroll, float from, float to, float edge) {
            return std::max(0.0f, (scroll + from - edge) * ratio - (to - edge));
        };
        if (t.target == TouchTarget::Editor) {
            const float maxY = std::max(0.0f, app.editorContentHeight * ratio - app.height);
            app.editorScrollY = std::min(maxY, anchored(app.editorScrollY, before.y, center.y, top));
            if (!editorWrapOn(app))
                app.editorScrollX = std::min(editorScrollbarH(app).maxScroll,
                    anchored(app.editorScrollX, before.x, center.x, editRailWidth(app) + editorGutterWidth(app)));
        } else {
            app.scrollY = app.targetScrollY = anchored(app.scrollY, before.y, center.y, top);
            const float maxX = std::max(0.0f, app.contentWidth - documentViewportWidth(app));
            app.scrollX = app.targetScrollX = std::min(maxX,
                anchored(app.scrollX, before.x, center.x, documentViewportX(app)));
            if (editSplitPreview(app)) editorFollowPreview(app);
        }
    }
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

// A finger leaves no hover behind: no underlined link, no link peek
void pointerAway(App& app, HWND hwnd) {
    handleMouseMove(app, hwnd, MAKELPARAM(-1, -1));
    app.mouseX = app.mouseY = -1;
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Select rendered text without sending a click to a link, a task, a fold
// arrow or an editable cell under the finger. Live owns its own text.
bool renderedText(const App& app, TouchTarget target) {
    return target == TouchTarget::Document && !editorLiveOn(app);
}

void holdSelection(App& app, POINT pt, bool begin) {
    if (begin) releaseSearchInput(app);
    if (begin && app.tableEditActive) {
        tableEditCommit(app);
        editorReparse(app, true);
    }
    ensureLayoutComplete(app);
    const size_t at = selectionOffsetAtPoint(app, pt.x - documentViewportX(app) + app.scrollX,
                                             pt.y + app.scrollY);
    size_t first, last;
    selectionWordRange(app, at, first, last);
    if (begin) {
        app.selAnchorRangeStart = first;
        app.selAnchorRangeEnd = last;
        app.selectionMode = App::SelectionMode::Word;
    }
    app.selAnchor = std::min(first, app.selAnchorRangeStart);
    app.selFocus = std::max(last, app.selAnchorRangeEnd);
    app.selecting = true;
    app.hasSelection = app.selAnchor != app.selFocus;
    InvalidateRect(app.hwnd, nullptr, FALSE);
}

// A tap is a click at the point, through the mouse handlers, so links,
// rows, buttons, check boxes and the editor's caret all take it
void click(App& app, HWND hwnd, POINT at, bool touchTap) {
    const LPARAM point = MAKELPARAM(at.x, at.y);
    handleMouseMove(app, hwnd, point);
    handleMouseDown(app, hwnd, MK_LBUTTON, point, touchTap);
    handleMouseUp(app, hwnd, 0, point);
    pointerAway(app, hwnd);
}

void tap(App& app, HWND hwnd, POINT pt, double ms, TouchTarget target) {
    auto& t = app.touch;
    t.handles = TouchTarget::None;
    // A list's rows lie closer together than a second tap strays, so each
    // tap there is its own; text and a sheet take double taps
    const bool doubles = holds(target) && !t.sheetControl;
    const bool again = doubles && t.tapMs > 0 && ms >= t.tapMs &&
                       ms - t.tapMs <= GetDoubleClickTime() && t.tapTarget == target &&
                       std::hypot(float(pt.x - t.tapPoint.x), float(pt.y - t.tapPoint.y)) <=
                           dpi(app, 24.0f);
    // A finger's second tap lands a little off the first: it clicks where
    // the first did, so the click handlers count the double-click it is
    const POINT at = again ? t.tapPoint : pt;
    if (!again) resetTap(app);
    else app.lastClickTime = std::chrono::steady_clock::now();
    t.tapPoint = at;
    t.tapMs = doubles ? ms : 0;
    t.tapTarget = target;
    if (target == TouchTarget::Sheet && !again) {
        // Cards and the canvas keep separate mouse double-click clocks.
        if (SheetDoc* doc = activeSheet(app)) doc->lastClickMs = doc->edit.lastClickMs = 0;
    }
    click(app, hwnd, at, !again);
    if (again && touchViewUnchanged(app)) {
        if (target == TouchTarget::Sheet) {
            if (SheetDoc* doc = activeSheet(app); doc && doc->edit.hasSelection()) t.handles = target;
        } else if (target == TouchTarget::Editor || editorLiveOn(app)) {
            if (app.editorHasSelection) t.handles = target;
        } else if (app.hasSelection) t.handles = target;
    }
}

// The finger's speed over its last moves before it lifted at `ms`, in
// pixels per millisecond; none when it rested before lifting
void releaseSpeed(const App::TouchGesture& t, double ms, float& vx, float& vy) {
    vx = vy = 0;
    if (t.samples.size() < 2) return;
    const auto& last = t.samples.back();
    if (ms - last.ms > kRestMs) return;
    const App::TouchGesture::Sample* first = &t.samples.front();
    for (const auto& s : t.samples) {
        if (last.ms - s.ms <= kSpeedWindowMs) { first = &s; break; }
    }
    const double span = last.ms - first->ms;
    if (span < 5) return;
    vx = static_cast<float>((last.x - first->x) / span);
    vy = static_cast<float>((last.y - first->y) / span);
}

void startFling(App& app, HWND hwnd, float vx, float vy, double ms) {
    auto& t = app.touch;
    if (t.axis == 1) vx = 0;
    if (t.axis == 2) vy = 0;
    const float speed = std::hypot(vx, vy);
    if (speed < dpi(app, 0.25f)) return;
    const float cap = dpi(app, 6.0f);
    if (speed > cap) {
        vx *= cap / speed;
        vy *= cap / speed;
    }
    t.flinging = true;
    t.flingTarget = t.target;
    t.flingList = t.list;
    scrollOf(app, t.target, t.list, t.flingX, t.flingY);
    t.flingVX = vx;
    t.flingVY = vy;
    t.flingMs = ms;
    SetTimer(hwnd, TIMER_TOUCH_FLING, 16, nullptr);
}

void endGesture(App::TouchGesture& t) {
    t.active = false;
    t.phase = Phase::Idle;
    t.partner = 0;
    t.multi = false;
    t.braking = false;
    t.samples.clear();
}

}  // namespace

bool touchViewUnchanged(const App& app) {
    return app.activeTab == app.touch.contextTab && app.currentFile == app.touch.contextFile &&
           currentView(app) == app.touch.contextView;
}

double touchClockMs() {
    static const double perMs = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return static_cast<double>(f.QuadPart) / 1000.0;
    }();
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) / perMs;
}

void touchScrollPosition(const App& app, TouchTarget target, PanelList list, float& x, float& y) {
    scrollOf(app, target, list, x, y);
}

void touchScrollRange(const App& app, TouchTarget target, PanelList list, float& maxX, float& maxY) {
    scrollRange(app, target, list, maxX, maxY);
}

bool touchScrollTo(App& app, TouchTarget target, PanelList list, float& x, float& y) {
    return scrollTo(app, target, list, x, y);
}

bool requestTouchKeyboard(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) ||
        GetForegroundWindow() != GetAncestor(hwnd, GA_ROOT)) return false;
    // Tinta draws its own editor, so Windows has no native EDIT control
    // to detect. Use the documented desktop InputPane interop instead.
    Microsoft::WRL::Wrappers::RoInitializeWrapper runtime(RO_INIT_SINGLETHREADED);
    if (FAILED(runtime)) return false;
    Microsoft::WRL::ComPtr<IInputPaneInterop> factory;
    HRESULT hr = RoGetActivationFactory(
        Microsoft::WRL::Wrappers::HStringReference(RuntimeClass_Windows_UI_ViewManagement_InputPane).Get(),
        IID_PPV_ARGS(&factory));
    if (FAILED(hr)) return false;
    Microsoft::WRL::ComPtr<ABI::Windows::UI::ViewManagement::IInputPane2> pane;
    hr = factory->GetForWindow(GetAncestor(hwnd, GA_ROOT), IID_PPV_ARGS(&pane));
    if (FAILED(hr)) return false;
    SetFocus(hwnd);
    boolean accepted = false;
    return SUCCEEDED(pane->TryShow(&accepted)) && accepted;
}

TouchTarget touchTargetAt(const App& app, POINT pt, PanelList& list) {
    list = PanelList::None;
    const float x = static_cast<float>(pt.x), y = static_cast<float>(pt.y);
    if (overlayUp(app) || x < 0 || y < chromeTopHeight(app) || x >= app.width || y >= app.height)
        return TouchTarget::None;
    if (app.showLightbox) return TouchTarget::Lightbox;
    if (app.showThemeEditor) {
        if (inside(app.themeEditorFontListRect, x, y)) return TouchTarget::Fonts;
        if (inside(app.themeEditorColorListRect, x, y)) return TouchTarget::Colors;
        return TouchTarget::None;
    }
    if (app.showThemeChooser)
        return inside(app.themeChooserViewport, x, y) ? TouchTarget::Themes : TouchTarget::None;
    if (app.showSettings) {
        // Sliders, property reorder grips and open popups keep native drags.
        if (app.settingsLangOpen || app.settingsKeysOpen || app.settingsStampOpen || app.frontmatterMenu >= 0)
            return TouchTarget::None;
        for (const auto& [r, id] : app.settingsHits) {
            if (inside(r, x, y) && (id == SET_SLIDER_READING || id == SET_SLIDER_ZEN ||
                                    (id >= FM_ROW && (id - FM_ROW) % 8 == 0)))
                return TouchTarget::None;
        }
        if (app.settingsSection == 3)
            return inside(app.frontmatterListRect, x, y) ? TouchTarget::Properties : TouchTarget::None;
        return inside(app.settingsViewport, x, y) ? TouchTarget::Settings : TouchTarget::None;
    }
    if (app.showHelp) {
        const auto panel = helpPanelRect(app);
        return x >= panel.left && x < panel.right - dpi(app, 16) &&
               y >= app.helpScrollbarTop && y < app.helpScrollbarTop + app.helpVisibleHeight
                   ? TouchTarget::Help : TouchTarget::None;
    }
    if (sidePanelResizeAt(app, x, y) != SidePanel::None || onSearchBar(app, x, y)) return TouchTarget::None;
    // A side panel's list; its scrollbar drags as with the mouse
    for (PanelList which : {PanelList::Search, PanelList::Contents, PanelList::Browser}) {
        PanelListView view;
        if (!panelListView(app, which, view) || x < view.list.left || x > view.cardRight ||
            y < view.list.top || y > view.list.bottom) continue;
        if (panelScrollbarAt(app, x, y) != PanelList::None) return TouchTarget::None;
        list = which;
        return TouchTarget::List;
    }
    // A panel's header, buttons and footer, and the search bar, take clicks
    if (onSidePanel(app, x) || startPageActive(app)) return TouchTarget::None;
    const float left = documentViewportX(app);
    // A sheet's canvas pans under the finger; taps reach its buttons
    if (sheetActive(app) && x >= left) return TouchTarget::Sheet;
    if (app.editMode && x < left) {
        // The editor's text, short of the rail, its scrollbar and the seam
        const ScrollbarGeometry across = editorScrollbarH(app);
        if (across.maxScroll > 0 && y >= app.height - dpi(app, 14.0f) &&
            x >= across.trackStart && x <= across.trackStart + across.trackLength)
            return TouchTarget::None;
        return x >= editRailWidth(app) && x < editorPaneWidth(app) - dpi(app, 16.0f)
                   ? TouchTarget::Editor
                   : TouchTarget::None;
    }
    // The page, short of its scrollbars
    const float width = documentViewportWidth(app);
    if (x < left || x >= left + width) return TouchTarget::None;
    if (app.verticalScrollbarVisible && x >= left + width - dpi(app, 14.0f)) return TouchTarget::None;
    if (app.contentWidth > width && y >= app.height - dpi(app, 14.0f)) return TouchTarget::None;
    return TouchTarget::Document;
}

bool touchDown(App& app, HWND hwnd, UINT32 pointer, POINT pt, double ms) {
    auto& t = app.touch;
    if (!touchViewUnchanged(app)) t.handles = TouchTarget::None;
    PanelList list = PanelList::None;
    const bool adjusting = !t.active && touchHandlePress(app, pt);
    const TouchTarget target = adjusting ? t.handles : touchTargetAt(app, pt, list);
    if (t.active && !sameContext(app)) touchCancel(app, hwnd);
    if (drives(t, pointer) || isExtra(t, pointer)) return true;
    if (t.active) {
        t.multi = true;
        resetTap(app);
        KillTimer(hwnd, TIMER_TOUCH_HOLD);
        if ((t.phase == Phase::Pending || t.phase == Phase::Panning || t.phase == Phase::SheetDrag) &&
            target == t.target && !t.sheetControl &&
            (holds(target) || target == TouchTarget::Lightbox)) {
            if (t.phase == Phase::SheetDrag) sheetCaptureLost(app, hwnd);
            t.phase = Phase::Pinching;
            t.partner = pointer;
            t.partnerPoint = pt;
            t.pinchSpan = std::max(slop(app), distance(t.last, pt));
            t.pinchCenter = midpoint(t.last, pt);
            t.pinchMoved = false;
            t.samples.clear();
        } else {
            t.extra.push_back(pointer);
        }
        return true;
    }
    const bool same = sameContext(app);
    const bool braking = t.flinging && same && target == t.flingTarget && list == t.flingList;
    touchStopFling(app, hwnd);
    if (!same || braking || adjusting || target == TouchTarget::None) resetTap(app);
    if (target == TouchTarget::None) return false;
    endGesture(t);
    t.active = true;
    t.braking = braking;
    t.pointer = pointer;
    t.phase = adjusting ? Phase::Adjusting : Phase::Pending;
    t.target = target;
    t.list = list;
    t.start = t.last = pt;
    t.contextTab = app.activeTab;
    t.contextFile = app.currentFile;
    t.contextView = currentView(app);
    t.settingsSection = app.settingsSection;
    t.sheetControl = target == TouchTarget::Sheet && !adjusting && sheetTouchControlAt(app, pt);
    if (target == TouchTarget::Sheet) {
        if (auto* doc = activeSheet(app)) {
            doc->flight.active = false;
            doc->touchTools = true;
        }
    }
    t.axis = 0;
    t.samples.push_back({ms, static_cast<float>(pt.x), static_cast<float>(pt.y)});
    if (holds(target) && !braking && !adjusting && !t.sheetControl)
        SetTimer(hwnd, TIMER_TOUCH_HOLD, kHoldMs, nullptr);
    return true;
}

bool touchMove(App& app, HWND hwnd, UINT32 pointer, POINT pt, double ms) {
    auto& t = app.touch;
    if (!drives(t, pointer)) return isExtra(t, pointer);
    if (!sameContext(app)) { touchCancel(app, hwnd); return true; }
    if (t.phase == Phase::Adjusting) {
        t.last = pt;
        touchHandleMove(app, pt);
        return true;
    }
    if (t.phase == Phase::Pinching) {
        (pointer == t.partner ? t.partnerPoint : t.last) = pt;
        pinch(app);
        return true;
    }
    t.samples.push_back({ms, static_cast<float>(pt.x), static_cast<float>(pt.y)});
    while (t.samples.size() > 2 && ms - t.samples[1].ms > kSpeedWindowMs * 2)
        t.samples.erase(t.samples.begin());
    const float dx = static_cast<float>(pt.x - t.start.x);
    const float dy = static_cast<float>(pt.y - t.start.y);
    const bool heldSheet = t.phase == Phase::Holding && t.target == TouchTarget::Sheet &&
                           t.handles == TouchTarget::None;
    if ((t.phase == Phase::Pending || heldSheet) && std::hypot(dx, dy) >= slop(app)) {
        // Moving now: a pan, along the way it set out unless the target
        // also pans across
        KillTimer(hwnd, TIMER_TOUCH_HOLD);
        t.phase = Phase::Panning;
        resetTap(app);
        // A canvas or an enlarged image pans freely.
        t.axis = (t.target == TouchTarget::Sheet || t.target == TouchTarget::Lightbox) ? 3
                 : std::fabs(dx) > std::fabs(dy) && pansAcross(app, t.target) ? 2 : 1;
        scrollOf(app, t.target, t.list, t.originX, t.originY);
        tabHoverCardDismiss(app, hwnd);
        if (t.target == TouchTarget::Sheet && !t.braking && !t.multi &&
            (sheetBeginTouchDrag(app, t.start, heldSheet) || t.sheetControl))
            t.phase = Phase::SheetDrag;
    }
    if (t.phase == Phase::SheetDrag) {
        if (sheetPressed(app)) sheetMouseMove(app, hwnd, pt.x, pt.y);
    } else if (t.phase == Phase::Panning) {
        // The content moves with the finger from where the pan began
        float x = t.originX - (t.axis >= 2 ? dx : 0.0f);
        float y = t.originY - (t.axis != 2 ? dy : 0.0f);
        scrollTo(app, t.target, t.list, x, y);
    } else if (t.phase == Phase::Holding) {
        // The selection grows word by word, as a double-click's drag does
        if (t.target == TouchTarget::Editor) editorTouchSelection(app, pt.x, pt.y, false);
        else if (renderedText(app, t.target)) holdSelection(app, pt, false);
        else if (t.target == TouchTarget::Sheet) sheetMouseMove(app, hwnd, pt.x, pt.y);
        else liveMouseMove(app, hwnd, pt.x, pt.y);
    }
    t.last = pt;
    return true;
}

bool touchUp(App& app, HWND hwnd, UINT32 pointer, POINT pt, double ms, bool canceled) {
    auto& t = app.touch;
    if (!drives(t, pointer)) {
        auto it = std::find(t.extra.begin(), t.extra.end(), pointer);
        if (it == t.extra.end()) return false;
        t.extra.erase(it);
        return true;
    }
    if (canceled || !sameContext(app)) { touchCancel(app, hwnd); return true; }
    KillTimer(hwnd, TIMER_TOUCH_HOLD);
    // A short swipe can arrive as just DOWN and UP. Account for the last
    // segment, but don't add a stationary sample after a rest or a flick.
    const POINT last = pointer == t.pointer ? t.last : t.partnerPoint;
    if (pt.x != last.x || pt.y != last.y) touchMove(app, hwnd, pointer, pt, ms);
    if (!t.active) return true;
    if (t.phase == Phase::Pinching) {
        // Whichever finger remains can pan from here. A stationary lift
        // after a pinch cannot click or inherit the pre-pinch velocity.
        if (pointer == t.pointer) {
            t.pointer = t.partner;
            t.last = t.partnerPoint;
        }
        t.partner = 0;
        t.start = t.last;
        t.phase = Phase::Pending;
        t.samples.push_back({ms, float(t.last.x), float(t.last.y)});
        return true;
    }
    const Phase phase = t.phase;
    const TouchTarget target = t.target;
    PanelList list;
    if (phase == Phase::SheetDrag) {
        // A rectangle or card can end over the minimap. The original
        // gesture owns that release, and no button underneath is clicked.
        if (t.multi || pt.y < chromeTopHeight(app) || pt.y >= app.height ||
            pt.x < documentViewportX(app) || pt.x >= app.width)
            sheetCaptureLost(app, hwnd);
        else if (sheetPressed(app)) sheetMouseUp(app, hwnd, pt.x, pt.y);
        pointerAway(app, hwnd);
    } else if (phase == Phase::Holding || phase == Phase::Adjusting) {
        KillTimer(hwnd, TIMER_TOUCH_SELECTION);
        if (t.multi) {
            touchCancel(app, hwnd);
            return true;
        }
        if (target == TouchTarget::Editor) {
            openEditCtxMenu(app, hwnd, float(pt.x), float(pt.y), true);
        } else if (phase == Phase::Adjusting && target == TouchTarget::Sheet) {
            sheetContextMenu(app, hwnd, pt.x, pt.y, true);
        } else if (phase == Phase::Adjusting && editorLiveOn(app)) {
            liveContextMenu(app, hwnd, pt.x, pt.y, true);
        } else {
            if (renderedText(app, target)) app.selecting = false;
            else if (target == TouchTarget::Sheet) sheetMouseUp(app, hwnd, pt.x, pt.y);
            else liveMouseUp(app, hwnd, pt.x, pt.y);
            // A selection dragged across the split still belongs to the
            // pane where it began. Never open a tab menu on its release.
            pt.x = std::max(pt.x, LONG(std::ceil(documentViewportX(app))));
            pt.y = std::max(pt.y, LONG(std::ceil(chromeTopHeight(app))));
            POINT screen = pt;
            ClientToScreen(hwnd, &screen);
            handleContextMenu(app, hwnd, MAKELPARAM(screen.x, screen.y));
            if (app.showContextMenu && app.hasSelection)
                placeTouchMenu(app, contextMenuWidth(app), contextMenuHeight(app),
                               app.contextMenuX, app.contextMenuY);
        }
        const auto pair = touchSelectionHandles(app);
        t.compactMenu = pair.start.visible || pair.end.visible;
        t.menuHits.clear();
        pointerAway(app, hwnd);
    } else if (phase == Phase::Panning && target != TouchTarget::Lightbox) {
        float vx, vy;
        releaseSpeed(t, ms, vx, vy);
        startFling(app, hwnd, vx, vy, ms);
    } else if (phase == Phase::Pending && !t.multi && !t.braking &&
               touchTargetAt(app, pt, list) == target && list == t.list) {
        // A little drift at lift shouldn't choose the next line or row.
        tap(app, hwnd, t.start, ms, target);
    }
    endGesture(t);
    return true;
}

void touchHold(App& app, HWND hwnd) {
    KillTimer(hwnd, TIMER_TOUCH_HOLD);
    auto& t = app.touch;
    if (!t.active || t.phase != Phase::Pending || t.multi || t.braking) return;
    if (!holds(t.target) || t.sheetControl) return;
    if (!sameContext(app)) { touchCancel(app, hwnd); return; }
    resetTap(app);
    t.phase = Phase::Holding;
    t.handles = t.target;
    if (t.target == TouchTarget::Editor) {
        editorTouchSelection(app, t.start.x, t.start.y, true);
        return;
    }
    if (renderedText(app, t.target)) {
        holdSelection(app, t.start, true);
        return;
    }
    // On open sheet ground the hold only opens the menu on release.
    // A Live control gets a slow tap without a selection or a second action.
    if (t.target == TouchTarget::Sheet) {
        if (!sheetTouchHold(app, hwnd, t.start.x, t.start.y)) t.handles = TouchTarget::None;
    } else if (!liveTouchHold(app, hwnd, t.start.x, t.start.y)) {
        t.handles = TouchTarget::None;
        t.phase = Phase::Pending;
    }
}

bool touchFlingStep(App& app, HWND hwnd, double ms) {
    auto& t = app.touch;
    if (!t.flinging) return false;
    if (!sameContext(app)) {
        touchStopFling(app, hwnd);
        return false;
    }
    const double dt = std::min(ms - t.flingMs, 100.0);
    if (dt <= 0) return true;
    t.flingMs = ms;
    const double decay = std::exp(-dt / kFlingTauMs);
    const float travel = static_cast<float>(kFlingTauMs * (1.0 - decay));
    t.flingX -= t.flingVX * travel;
    t.flingY -= t.flingVY * travel;
    t.flingVX *= static_cast<float>(decay);
    t.flingVY *= static_cast<float>(decay);
    const bool moved = scrollTo(app, t.flingTarget, t.flingList, t.flingX, t.flingY);
    // It stops at the end, or once it has slowed to a crawl
    if (!moved || std::hypot(t.flingVX, t.flingVY) < dpi(app, 0.02f)) {
        touchStopFling(app, hwnd);
        return false;
    }
    return true;
}

void touchStopFling(App& app, HWND hwnd) {
    if (!app.touch.flinging) return;
    app.touch.flinging = false;
    KillTimer(hwnd, TIMER_TOUCH_FLING);
}

void touchCancel(App& app, HWND hwnd) {
    auto& t = app.touch;
    KillTimer(hwnd, TIMER_TOUCH_HOLD);
    KillTimer(hwnd, TIMER_TOUCH_SELECTION);
    t.compactMenu = false;
    touchStopFling(app, hwnd);
    resetTap(app);
    if (t.active && t.phase == Phase::SheetDrag) sheetCaptureLost(app, hwnd);
    // A selection under way keeps what it has, without the menu
    if (t.active && t.phase == Phase::Holding) {
        // Cancel the owned selection directly; a new modal must not receive
        // a synthetic release that could activate one of its controls.
        if (t.target == TouchTarget::Editor) handleEditorMouseUp(app, hwnd, t.last.x, t.last.y);
        else if (t.target == TouchTarget::Sheet) sheetCaptureLost(app, hwnd);
        else {
            app.selecting = false;
            liveCaptureLost(app);
        }
        pointerAway(app, hwnd);
    }
    endGesture(t);
    t.extra.clear();
    InvalidateRect(hwnd, nullptr, FALSE);
}

bool handlePointerMessage(App& app, HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const UINT32 pointer = GET_POINTERID_WPARAM(wParam);
    const bool owned = drives(app.touch, pointer) || isExtra(app.touch, pointer);
    if (msg == WM_POINTERCAPTURECHANGED || IS_POINTER_CANCELED_WPARAM(wParam)) {
        if (owned) touchUp(app, hwnd, pointer, {}, 0, true);
        return owned;
    }
    // Windows must promote the whole stream or none of it. In particular
    // keep handling an owned UP if the pointer record already expired.
    if (msg != WM_POINTERDOWN && !owned) return false;
    POINTER_INFO info{};
    const bool known = GetPointerInfo(pointer, &info) != FALSE;
    if (known) {
        if (info.pointerType != PT_TOUCH) return false;
        if (info.pointerFlags & POINTER_FLAG_CANCELED) {
            if (owned) touchUp(app, hwnd, pointer, {}, 0, true);
            return owned;
        }
    } else if (!owned) {
        POINTER_INPUT_TYPE type = PT_POINTER;
        if (!GetPointerType(pointer, &type) || type != PT_TOUCH) return false;
    }
    POINT pt = known ? info.ptPixelLocation : POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ScreenToClient(hwnd, &pt);
    double ms = touchClockMs();
    if (info.PerformanceCount) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        ms = static_cast<double>(info.PerformanceCount) / (static_cast<double>(f.QuadPart) / 1000.0);
    }
    switch (msg) {
        case WM_POINTERDOWN: return touchDown(app, hwnd, pointer, pt, ms);
        case WM_POINTERUPDATE: return touchMove(app, hwnd, pointer, pt, ms);
        case WM_POINTERUP: return touchUp(app, hwnd, pointer, pt, ms, false);
        default: return false;
    }
}

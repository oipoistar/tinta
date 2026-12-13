#include "sidepanels.h"
#include "d2d_init.h"
#include "file_utils.h"
#include "input.h"
#include "keystroke.h"
#include "overlays.h"
#include "print.h"
#include "render.h"
#include "settings.h"
#include "utils.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <windowsx.h>

namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}
bool closeEnough(float a, float b) { return std::abs(a-b) < 0.1f; }
std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {(std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()};
}
LRESULT CALLBACK testProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (app && message == WM_CAPTURECHANGED && reinterpret_cast<HWND>(l) != hwnd) {
        sidePanelResizeEnd(*app, hwnd, true);
        cancelDocumentScrollbarDrag(*app, hwnd);
        panelScrollbarEnd(*app, hwnd, true);
    }
    if (app && (message == WM_KILLFOCUS || message == WM_CANCELMODE))
        cancelDocumentScrollbarDrag(*app, hwnd);
    return DefWindowProcW(hwnd, message, w, l);
}
void layout(App& app, const std::string& source) {
    const auto result = app.parser.parse(source);
    check(result.success, "panel fixture parses");
    app.root = result.root;
    layoutDocument(app);
}
void renderPanels(App& app) {
    app.renderTarget->BeginDraw();
    if (app.showFolderBrowser) renderFolderBrowser(app);
    if (app.showToc) renderToc(app);
    check(SUCCEEDED(app.renderTarget->EndDraw()), "native panels render after resize");
}
void headings(App& app, const std::string& source) {
    layout(app, source);
    check(app.headings.size() == 9, "all H1-H6 and repeated headings enter Contents (#210)");
    if (app.headings.size() != 9) return;
    for (int level = 1; level <= 6; ++level)
        check(app.headings[level-1].level == level, "heading order and original levels are retained");
    check(app.headings[6].id == "repeated-title" && app.headings[7].id == "repeated-title-1",
          "duplicate titles across heading levels receive distinct anchors");
    check(scrollToHeadingId(app, "level-four") && scrollToHeadingId(app, "level-five") &&
          scrollToHeadingId(app, "level-six") && scrollToHeadingId(app, "repeated-title-1"),
          "deep headings and duplicate titles support anchor navigation");
    check(app.tableRects.size() == 1 && app.codeBlocks.size() == 1 &&
          app.docText.find(L"Final paragraph") != std::wstring::npos,
          "mixed Markdown table, code, math and final text survive layout");
    app.showToc = true;
    app.tocAnimation = 1;
    app.tocFilter = L"level six";
    app.tocScroll = 0;
    const auto list = tocListRect(app);
    check(tocItemIndexAt(app, list.left + 15, list.top + 10) == 5,
          "filtered Contents hit-testing finds an H6 row");
    app.tocPinned = true;
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM((int)list.left + 15, (int)list.top + 10));
    check(app.tocSpyOverride == 5 && app.showToc, "clicking H6 navigates and preserves a pinned Contents panel");
    check(closeEnough(tocMaxScroll(app), 0), "filtered short Contents has no excess scrolling");
    app.tocFilter.clear();
    app.tocPinned = false;

    // Reflow completion must not skip or register a heading twice.
    app.layoutDirty = true;
    layoutDocumentViewportFirst(app);
    ensureLayoutComplete(app);
    check(app.headings.size() == 9 && app.headings[7].id == "repeated-title-1",
          "incremental layout preserves heading identities");
}
void resizeGesture(App& app, SidePanel panel, bool onLeft, bool both, float scale) {
    app.contentScale = scale;
    app.width = static_cast<int>(1200 * scale);
    app.height = static_cast<int>(900 * scale);
    app.showToc = both || panel == SidePanel::Contents;
    app.showFolderBrowser = both || panel == SidePanel::Browser;
    app.tocOnLeft = onLeft;
    app.tocAnimation = app.folderBrowserAnimation = 1;
    app.tocWidth = 280;
    app.browserWidth = 300;
    app.tocSpyOverride = -1;
    app.swallowNextMouseUp = false;
    const std::string path = app.currentFile;
    const float start = sidePanelResizeEdge(app, panel);
    const float y = dpi(app, 300);
    const float direction = panel == SidePanel::Contents && !onLeft ? -1.0f : 1.0f;
    const float target = start + direction * dpi(app, 100);
    handleMouseDown(app, app.hwnd, 0, MAKELPARAM((int)start, (int)y));
    check(app.panelResize.panel == panel && GetCapture() == app.hwnd, "panel edge captures the drag");
    handleMouseMove(app, app.hwnd, MAKELPARAM((int)target, (int)y));
    check(closeEnough(sidePanelResizeEdge(app, panel), target), "dragged edge follows the pointer at monitor DPI");
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM((int)target, (int)y));
    check(app.panelResize.panel == SidePanel::None && GetCapture() != app.hwnd,
          "release ends resizing and releases capture");
    check(app.currentFile == path && app.tocSpyOverride == -1 && !app.selecting,
          "resize release cannot open a file, navigate a heading or select document text");
    check(app.showToc == (both || panel == SidePanel::Contents) &&
          app.showFolderBrowser == (both || panel == SidePanel::Browser), "resize does not dismiss either panel");
    const Settings saved = loadSettings();
    check(closeEnough(saved.tocWidth, app.tocWidth) && closeEnough(saved.browserWidth, app.browserWidth),
          "both widths persist after a completed resize");
    const float oldToc = app.tocWidth, oldBrowser = app.browserWidth;
    for (bool escape : {false, true}) {
        const float edge = sidePanelResizeEdge(app, panel);
        check(sidePanelResizeBegin(app, app.hwnd, edge, y), "a second resize can start");
        sidePanelResizeMove(app, edge + direction * dpi(app, 80));
        if (escape) handleKeyDown(app, app.hwnd, VK_ESCAPE);
        else ReleaseCapture();
        check(app.panelResize.panel == SidePanel::None && GetCapture() != app.hwnd &&
              closeEnough(app.tocWidth, oldToc) && closeEnough(app.browserWidth, oldBrowser),
              "Escape or lost capture cancels and restores both widths");
        handleMouseUp(app, app.hwnd, 0, MAKELPARAM((int)edge, (int)y));
        check(app.currentFile == path, "cancelled resize release cannot activate content");
    }
    app.showSettings = true;
    check(sidePanelResizeAt(app, sidePanelResizeEdge(app, panel), y) == SidePanel::None,
          "modal settings block the panel handle");
    app.showSettings = false;
    app.editMode = true;
    check(sidePanelResizeAt(app, sidePanelResizeEdge(app, panel), y) == SidePanel::None,
          "panel resizing cannot steal the editor split handle");
    app.editMode = false;
}
void widthLimits(App& app) {
    app.showToc = app.showFolderBrowser = true;
    for (float scale : {1.0f, 1.5f, 2.0f}) {
        app.contentScale = scale;
        for (int width : {300, 480, 650, 1050, 1600}) {
            app.width = static_cast<int>(width * scale);
            for (float wanted : {180.0f, 280.0f, 600.0f, 4000.0f}) {
                app.tocWidth = wanted;
                app.browserWidth = wanted + 20;
                const auto sizes = sidePanelWidths(app);
                check(sizes.toc >= 0 && sizes.browser >= 0 &&
                      sizes.toc + sizes.browser <= sidePanelBudget(app) + 0.1f &&
                      documentViewportWidth(app) >= std::min(dpi(app, 240), app.width * 0.4f) - 0.1f,
                      "both panels fit and reserve document space on narrow windows");
                app.zoomFactor = 1.5f;
                check(closeEnough(tocPanelWidth(app), sizes.toc) && closeEnough(folderBrowserPanelWidth(app), sizes.browser),
                      "document zoom cannot resize the side panels");
                app.zoomFactor = 1;
                check(closeEnough(app.tocWidth, wanted), "window clamping does not overwrite the preferred width");
                const float fullIndent = tocHeadingIndent(app, 6);
                check(fullIndent >= tocHeadingIndent(app, 3) && fullIndent < sizes.toc * 0.36f,
                      "deep indentation leaves room for heading text");
            }
        }
    }
}

void quietPanelEdges(App& app) {
    app.contentScale = 1;
    app.width = 1200;
    app.height = 900;
    app.showToc = app.showFolderBrowser = true;
    app.tocOnLeft = false;
    app.tocPinned = app.browserPinned = true;
    app.tocAnimation = app.folderBrowserAnimation = 1;
    app.tocWidth = 280;
    app.browserWidth = 300;
    app.verticalScrollbarVisible = true;
    app.contentHeight = 2000;
    app.lastPanelScrollActivity = 0;
    app.panelScrollbarFade = {};
    app.mouseX = 500;
    app.mouseY = 400;
    check(closeEnough(sidePanelDocumentScrollbarOpacity(app, 900), 0) && !sidePanelScrollbarNeedsTicks(app, 900),
          "idle side-panel layout hides scrollbars without a running animation timer");
    app.lastPanelScrollActivity = 1000;
    check(closeEnough(sidePanelDocumentScrollbarOpacity(app, 1000), 0) && sidePanelScrollbarNeedsTicks(app, 1000),
          "new scroll activity starts a fade-in without an opacity jump");
    check(closeEnough(sidePanelDocumentScrollbarOpacity(app, 1060), 0.5f) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 1120), 1) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 1700), 1), "scrollbar gently appears over 120ms then holds");
    check(closeEnough(sidePanelDocumentScrollbarOpacity(app, 1801), 1) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 1951), 0.5f) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 2101), 0) && !sidePanelScrollbarNeedsTicks(app, 2101),
          "scrollbar fades out after inactivity and its timer can stop");
    const float edge = sidePanelResizeEdge(app, SidePanel::Contents);
    handleMouseMove(app, app.hwnd, MAKELPARAM((int)edge - 10, 400));
    check(documentScrollbarEdgeHovered(app) && closeEnough(sidePanelDocumentScrollbarOpacity(app, 3000), 0) &&
          sidePanelScrollbarNeedsTicks(app, 3000) && closeEnough(sidePanelDocumentScrollbarOpacity(app, 3060), 0.5f) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 3120), 1) && !sidePanelScrollbarNeedsTicks(app, 3120),
          "hover alone fades in the scrollbar and stops ticking once fully visible");
    handleMouseDown(app, app.hwnd, 0, MAKELPARAM((int)edge - 10, 400));
    check(app.scrollbarDragging && app.panelResize.panel == SidePanel::None,
          "the document scrollbar remains draggable beside the invisible resize target");
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM((int)edge - 10, 400));
    app.mouseX = (int)edge;
    check(!documentScrollbarEdgeHovered(app) && sidePanelResizeAt(app, edge, 400) == SidePanel::Contents,
          "hover at the shared divider targets resizing only");
    sidePanelDocumentScrollbarOpacity(app, 3200);
    const float fading = sidePanelDocumentScrollbarOpacity(app, 3350);
    app.lastPanelScrollActivity = 3350;
    check(closeEnough(sidePanelDocumentScrollbarOpacity(app, 3350), fading) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 3410), 0.75f) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 3470), 1),
          "scrolling again during fade-out resumes smoothly from the current opacity");
    check(sidePanelResizeBegin(app, app.hwnd, edge, 400) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 3500), 1) &&
          closeEnough(sidePanelDocumentScrollbarOpacity(app, 3800), 0), "resizing fades away the competing scrollbar");
    sidePanelResizeEnd(app, app.hwnd, true);
    app.swallowNextMouseUp = false;
    app.mouseX = app.mouseY = -1;
    check(!documentScrollbarEdgeHovered(app), "leaving the window clears edge hover");
    app.showToc = app.showFolderBrowser = false;
    check(closeEnough(sidePanelDocumentScrollbarOpacity(app, 4000), 1) && !sidePanelScrollbarNeedsTicks(app, 4000),
          "ordinary viewer scrollbar appearance is preserved without an animation timer");
    app.showToc = true;
    check(closeEnough(sidePanelDocumentScrollbarOpacity(app, 5000), 0), "reopening the panel does not reuse stale visible opacity");
    app.tocPinned = app.browserPinned = false;
}

void scrollbarAcrossPanels(App& app) {
    for (float scale : {1.0f, 1.5f, 2.0f}) {
        for (bool left : {false, true}) {
            for (bool pinned : {false, true}) {
                app.contentScale = scale;
                app.width = (int)dpi(app, 1200);
                app.height = (int)dpi(app, 900);
                app.showToc = app.showFolderBrowser = true;
                app.tocPinned = pinned;
                app.browserPinned = true;
                app.tocOnLeft = left;
                app.tocWidth = 280;
                app.browserWidth = 300;
                app.tocAnimation = app.folderBrowserAnimation = 1;
                app.tocScroll = app.folderBrowserScroll = 0;
                app.tocSpyOverride = -1;
                app.swallowNextMouseUp = false;
                updateTextFormats(app);
                layout(app, read(TINTA_PANEL_FIXTURE));
                // Keep real mixed-content rows for click guards, with ample
                // scroll ranges for deterministic movement in either direction.
                const float viewport = documentViewportWidth(app);
                const float docLeft = documentViewportX(app);
                const float docRight = docLeft + viewport;
                app.contentHeight = dpi(app, 6000);
                app.contentWidth = viewport * 4;
                app.verticalScrollbarVisible = true;
                app.scrollY = app.targetScrollY = dpi(app, 400);
                app.scrollX = app.targetScrollX = viewport * 1.5f;
                const float tocCenter = tocPanelX(app, tocPanelWidth(app)) + tocPanelWidth(app) / 2;
                const float browserCenter = folderBrowserPanelWidth(app) / 2;
                const auto originalPath = app.currentFile;
                for (bool horizontal : {false, true}) {
                    const int startX = (int)(horizontal ? docLeft + viewport / 2 : docRight - dpi(app, 9));
                    const int startY = (int)(horizontal ? app.height - dpi(app, 8) : dpi(app, 200));
                    handleMouseMove(app, app.hwnd, MAKELPARAM(startX, startY));
                    handleMouseDown(app, app.hwnd, 0, MAKELPARAM(startX, startY));
                    check((horizontal ? app.hScrollbarDragging : app.scrollbarDragging) && GetCapture() == app.hwnd,
                          "scrollbar drag captures before crossing panels");
                    int step = 0;
                    float previousX = (float)startX;
                    for (float x : {sidePanelResizeEdge(app, SidePanel::Contents), tocCenter,
                                    browserCenter, -dpi(app, 50), app.width + dpi(app, 50), dpi(app, 20)}) {
                        const float before = horizontal ? app.scrollX : app.scrollY;
                        const int y = (int)dpi(app, static_cast<float>(250 + 40 * step++));
                        handleMouseMove(app, app.hwnd, MAKELPARAM((int)x, y));
                        const float after = horizontal ? app.scrollX : app.scrollY;
                        if (!horizontal || (x > previousX && before < app.contentWidth - viewport - 1))
                            check(after > before, "captured scrollbar keeps moving over dividers, Contents, browser and outside the window");
                        else if (x < previousX && before > 1)
                            check(after < before, "horizontal scrollbar also follows movement across panels");
                        check(app.panelResize.panel == SidePanel::None && app.tocSpyOverride == -1 &&
                              closeEnough(app.tocScroll, 0) && closeEnough(app.folderBrowserScroll, 0),
                              "scrollbar drag cannot resize or scroll the side panels");
                        previousX = x;
                    }
                    const float beforeTitle = horizontal ? app.scrollX : app.scrollY;
                    const int titleX = (int)(horizontal ? docLeft + viewport * 0.75f : dpi(app, 20));
                    handleMouseMove(app, app.hwnd, MAKELPARAM(titleX, (int)dpi(app, 20)));
                    check(horizontal ? app.scrollX > beforeTitle : app.scrollY < beforeTitle,
                          "the title bar and application icon cannot intercept a captured scrollbar drag");
                    const auto list = tocListRect(app);
                    handleMouseUp(app, app.hwnd, 0, MAKELPARAM((int)tocCenter, (int)list.top + 10));
                    check(!app.scrollbarDragging && !app.hScrollbarDragging && GetCapture() != app.hwnd &&
                          app.currentFile == originalPath && app.tocSpyOverride == -1 && app.showToc && app.showFolderBrowser,
                          "release over a Contents row ends the drag without activating anything");
                    const float stoppedX = app.scrollX, stoppedY = app.scrollY;
                    handleMouseMove(app, app.hwnd, MAKELPARAM((int)(docLeft + viewport / 2), (int)dpi(app, 400)));
                    check(closeEnough(app.scrollX, stoppedX) && closeEnough(app.scrollY, stoppedY),
                          "ordinary movement after release no longer scrolls");
                    for (int cancelMode = 0; cancelMode < 3; ++cancelMode) {
                        handleMouseMove(app, app.hwnd, MAKELPARAM(startX, startY));
                        handleMouseDown(app, app.hwnd, 0, MAKELPARAM(startX, startY));
                        check(GetCapture() == app.hwnd, "another scrollbar drag can start");
                        if (cancelMode == 0) ReleaseCapture();
                        else SendMessage(app.hwnd, cancelMode == 1 ? WM_KILLFOCUS : WM_CANCELMODE, 0, 0);
                        check(!app.scrollbarDragging && !app.hScrollbarDragging && GetCapture() != app.hwnd,
                              "lost capture, focus loss and cancel mode clear the scrollbar gesture");
                        if (cancelMode == 2) {
                            // The cancelled release may have gone to another window.
                            handleMouseDown(app, app.hwnd, 0, MAKELPARAM(startX, startY));
                            check(!app.swallowNextMouseUp && GetCapture() == app.hwnd,
                                  "a fresh press is not swallowed after cancellation elsewhere");
                        }
                        handleMouseUp(app, app.hwnd, 0, MAKELPARAM((int)tocCenter, (int)list.top + 10));
                        check(app.tocSpyOverride == -1 && app.currentFile == originalPath && app.showToc,
                              "release after cancellation cannot activate a Contents heading");
                    }
                }
            }
        }
    }
    app.tocPinned = app.browserPinned = false;
}

// #287: the document's vertical bar is drawn below the tab strip, and
// short of the horizontal bar. Its thumb follows the pointer along that
// track, so the track's ends are the document's ends: a thumb taken to the
// top of the visible track shows the start, where the pointer used to have
// to go on into the tab strip.
void documentScrollbarTrack(App& app) {
    for (float scale : {1.0f, 1.5f, 2.0f}) {
        for (bool wide : {false, true}) {
            for (bool zen : {false, true}) {
                app.contentScale = scale;
                app.zenMode = zen;
                app.width = (int)dpi(app, 1050);
                app.height = (int)dpi(app, 900);
                app.showToc = app.showFolderBrowser = false;
                app.contentHeight = app.scrollbarContentHeight = dpi(app, 6000);
                app.verticalScrollbarVisible = true;
                const float viewport = documentViewportWidth(app);
                app.contentWidth = wide ? viewport * 3 : viewport;
                app.scrollX = app.targetScrollX = 0;
                const float maxScroll = app.contentHeight - app.height;
                app.scrollY = app.targetScrollY = maxScroll / 2;
                app.swallowNextMouseUp = false;
                ScrollbarGeometry bar = documentScrollbarV(app);
                check(closeEnough(bar.trackStart, chromeTopHeight(app)) &&
                          closeEnough(bar.trackStart + bar.trackLength,
                                      app.height - (wide ? dpi(app, 14) : 0.0f)),
                      "the vertical track runs from the tab strip to the window's foot or the other bar");
                const float travel = bar.trackLength - bar.thumbLength;
                const float slack = maxScroll / travel * 0.5f + 0.5f;  // half a pointer pixel
                const int x = (int)(viewport - dpi(app, 7));
                const int grabY = (int)(bar.thumbStart + bar.thumbLength / 2);
                handleMouseMove(app, app.hwnd, MAKELPARAM(x, grabY));
                handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(x, grabY));
                check(app.scrollbarDragging && closeEnough(app.scrollY, maxScroll / 2),
                      "a press on the thumb takes it where it is");
                const int topY = grabY - (int)std::lround(bar.thumbStart - bar.trackStart);
                handleMouseMove(app, app.hwnd, MAKELPARAM(x, topY));
                check(app.scrollY <= slack,
                      "the thumb at the top of its visible track shows the document's start (#287)");
                const int bottomY = grabY + (int)std::lround(bar.trackStart + travel - bar.thumbStart);
                handleMouseMove(app, app.hwnd, MAKELPARAM(x, bottomY));
                check(app.scrollY >= maxScroll - slack, "the thumb at the foot of its track shows the end");
                const int thirdY = topY + (int)std::lround(travel / 3);
                handleMouseMove(app, app.hwnd, MAKELPARAM(x, thirdY));
                bar = documentScrollbarV(app);
                check(std::fabs(bar.thumbStart - (bar.trackStart + (thirdY - topY))) <= 1.0f,
                      "the drawn thumb stays under the pointer");
                handleMouseUp(app, app.hwnd, 0, MAKELPARAM(x, thirdY));
                check(!app.scrollbarDragging, "the release ends the drag");

                // A click on the track centres the thumb on it
                app.scrollY = app.targetScrollY = 0;
                bar = documentScrollbarV(app);
                const int clickY = (int)(bar.trackStart + bar.trackLength * 0.75f);
                handleMouseMove(app, app.hwnd, MAKELPARAM(x, clickY));
                handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(x, clickY));
                bar = documentScrollbarV(app);
                check(std::fabs(bar.thumbStart + bar.thumbLength / 2 - clickY) <= 1.0f,
                      "a click on the vertical track centres the thumb on it");
                handleMouseUp(app, app.hwnd, 0, MAKELPARAM(x, clickY));
                if (!wide) continue;

                // The horizontal bar, beside a pinned Contents on the left
                app.showToc = app.tocPinned = app.tocOnLeft = true;
                app.tocAnimation = 1;
                app.tocWidth = 280;
                const float left = documentViewportX(app), width = documentViewportWidth(app);
                app.contentWidth = width * 3;
                const float maxX = app.contentWidth - width;
                app.scrollX = app.targetScrollX = maxX / 2;
                bar = documentScrollbarH(app);
                check(closeEnough(bar.trackStart, left) && closeEnough(bar.trackLength, width - dpi(app, 14)),
                      "the horizontal track runs along the viewport, short of the vertical bar");
                const float hTravel = bar.trackLength - bar.thumbLength;
                const float hSlack = maxX / hTravel * 0.5f + 0.5f;
                const int y = app.height - (int)dpi(app, 6);
                const int grabX = (int)(bar.thumbStart + bar.thumbLength / 2);
                handleMouseMove(app, app.hwnd, MAKELPARAM(grabX, y));
                handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(grabX, y));
                check(app.hScrollbarDragging && closeEnough(app.scrollX, maxX / 2),
                      "a press on the horizontal thumb takes it where it is");
                const int startX = grabX - (int)std::lround(bar.thumbStart - bar.trackStart);
                handleMouseMove(app, app.hwnd, MAKELPARAM(startX, y));
                check(app.scrollX <= hSlack, "the horizontal thumb at its track's start shows the left edge");
                handleMouseMove(app, app.hwnd,
                                MAKELPARAM(grabX + (int)std::lround(bar.trackStart + hTravel - bar.thumbStart), y));
                check(app.scrollX >= maxX - hSlack, "and at its track's end, the right edge");
                handleMouseUp(app, app.hwnd, 0, MAKELPARAM(startX, y));
                app.showToc = app.tocPinned = app.tocOnLeft = false;
            }
        }
    }
    app.zenMode = false;
    app.contentScale = 1;
    app.scrollX = app.targetScrollX = app.scrollY = app.targetScrollY = 0;
}

float listScroll(const App& app, PanelList which) {
    PanelListView view;
    return panelListView(app, which, view) ? view.scroll : -1.0f;
}

// #287: a side panel list's thin bar drags end to end and takes track
// clicks; neither its press nor its release acts on the rows beneath
void dragPanelBar(App& app, PanelList which) {
    const HCURSOR arrow = LoadCursor(nullptr, IDC_ARROW);
    PanelListView view;
    check(panelListView(app, which, view) && view.contentHeight > view.list.bottom - view.list.top,
          "the panel's list outgrows its room");
    setPanelListScroll(app, which, 0);
    view.scroll = 0;
    ScrollbarGeometry bar = panelListScrollbar(app, view);
    const float travel = bar.trackLength - bar.thumbLength;
    const float slack = bar.maxScroll / travel * 0.5f + 0.5f;
    const int x = (int)(view.barRight - dpi(app, 1.5f));
    const int grabY = (int)(bar.thumbStart + bar.thumbLength / 2);
    SetCursor(nullptr);
    handleMouseMove(app, app.hwnd, MAKELPARAM(x, grabY));
    check(GetCursor() == arrow && panelScrollbarHot(app, which),
          "an arrow over the panel's bar, which lights up");
    handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(x, grabY));
    check(app.panelScrollbarDrag.list == which && GetCapture() == app.hwnd &&
              closeEnough(listScroll(app, which), 0),
          "a press on the panel's thumb takes it where it is");
    const float pageScroll = app.scrollY;
    handleMouseMove(app, app.hwnd, MAKELPARAM(x, grabY + (int)std::lround(travel)));
    check(listScroll(app, which) >= bar.maxScroll - slack,
          "the panel's thumb at the foot of its track shows the list's end");
    const int half = (int)std::lround(travel / 2);
    handleMouseMove(app, app.hwnd, MAKELPARAM(x, grabY + half));
    view.scroll = listScroll(app, which);
    check(std::fabs(panelListScrollbar(app, view).thumbStart - (bar.thumbStart + half)) <= 1.0f,
          "the panel's thumb stays under the pointer");
    handleMouseMove(app, app.hwnd, MAKELPARAM(app.width / 2, -50));
    check(listScroll(app, which) <= slack && closeEnough(app.scrollY, pageScroll),
          "dragged up past the panel, the list is at its start and the page stays put");
    // Over a row, the drag following, the release opens nothing
    const LPARAM row = MAKELPARAM((int)(view.list.left + dpi(app, 30)), (int)(view.list.top + dpi(app, 12)));
    handleMouseMove(app, app.hwnd, row);
    handleMouseUp(app, app.hwnd, 0, row);
    check(app.panelScrollbarDrag.list == PanelList::None && GetCapture() != app.hwnd,
          "the release over a row ends the panel drag");

    // A press on the track, off the thumb on its longer side, centres the
    // thumb there as far as the track allows
    view.scroll = listScroll(app, which);
    bar = panelListScrollbar(app, view);
    const float above = bar.thumbStart - bar.trackStart;
    const float below = bar.trackStart + bar.trackLength - bar.thumbStart - bar.thumbLength;
    const int clickY = (int)(below > above ? bar.thumbStart + bar.thumbLength + below / 2
                                           : bar.trackStart + above / 2);
    const float before = listScroll(app, which);
    handleMouseMove(app, app.hwnd, MAKELPARAM(x, clickY));
    handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(x, clickY));
    check(app.panelScrollbarDrag.list == which && listScroll(app, which) != before &&
              std::fabs(listScroll(app, which) - bar.scrollForThumb(clickY - bar.thumbLength / 2)) <= 0.5f,
          "a press on the panel's track centres the thumb on it");
    // Lost capture ends the drag; the stray release after it is swallowed
    ReleaseCapture();
    check(app.panelScrollbarDrag.list == PanelList::None, "lost capture ends the panel drag");
    handleMouseUp(app, app.hwnd, 0, row);
}

void panelListScrollbars(App& app) {
    app.contentScale = 1;
    app.zenMode = false;
    updateTextFormats(app);
    std::string source;
    for (int i = 0; i < 80; ++i)
        source += "## Section " + std::to_string(i) +
                  "\n\nA paragraph with **bold**, `code` and [a link](#section-0).\n\n";
    layout(app, source);
    check(app.headings.size() == 80, "the long outline lays out");
    for (float scale : {1.0f, 1.5f}) {
        for (bool left : {false, true}) {
            for (bool pinned : {false, true}) {
                app.contentScale = scale;
                app.width = (int)dpi(app, 1050);
                app.height = (int)dpi(app, 500);
                app.showFolderBrowser = false;
                app.showToc = true;
                app.tocOnLeft = left;
                app.tocPinned = pinned;
                app.tocAnimation = 1;
                app.tocWidth = 280;
                app.tocFilter.clear();
                app.tocSpyOverride = -1;
                app.scrollY = app.targetScrollY = 0;
                dragPanelBar(app, PanelList::Contents);
                check(app.showToc && app.tocSpyOverride == -1 && closeEnough(app.scrollY, 0),
                      "the Contents bar's presses and releases neither jump to a heading nor close the panel");
                PanelListView view;
                panelListView(app, PanelList::Contents, view);
                const float y = (view.list.top + view.list.bottom) / 2;
                if (left)
                    check(view.barRight < view.cardRight - dpi(app, 5) &&
                              sidePanelResizeAt(app, view.cardRight - dpi(app, 2), y) == SidePanel::Contents &&
                              panelScrollbarAt(app, view.cardRight - dpi(app, 2), y) == PanelList::None,
                          "a Contents edge that resizes keeps its band, the thumb drawn clear of it");
            }
        }
    }

    // The file browser's list
    app.showToc = false;
    const std::wstring browserPath = app.folderBrowserPath;
    const std::string currentFile = app.currentFile;
    for (float scale : {1.0f, 1.5f}) {
        for (bool pinned : {false, true}) {
            app.contentScale = scale;
            app.width = (int)dpi(app, 1050);
            app.height = (int)dpi(app, 500);
            app.showFolderBrowser = true;
            app.browserPinned = pinned;
            app.folderBrowserAnimation = 1;
            app.browserWidth = 300;
            dragPanelBar(app, PanelList::Browser);
            check(app.showFolderBrowser && app.folderBrowserPath == browserPath && app.currentFile == currentFile,
                  "the browser bar's presses and releases neither open nor enter a row");
            PanelListView view;
            panelListView(app, PanelList::Browser, view);
            const float y = (view.list.top + view.list.bottom) / 2;
            check(view.barRight < view.cardRight - dpi(app, 5) &&
                      sidePanelResizeAt(app, view.cardRight - dpi(app, 2), y) == SidePanel::Browser &&
                      panelScrollbarAt(app, view.cardRight - dpi(app, 2), y) == PanelList::None,
                  "the browser's edge still resizes, its thumb drawn clear of it");
        }
    }

    // A short folder that only just outgrows the card: the wheel reaches its
    // last row (the wheel's own row sizes stopped it short)
    namespace fs = std::filesystem;
    const fs::path folder = fs::current_path() / "short-folder";
    fs::create_directories(folder / "drafts");
    for (int i = 0; i < 16; ++i)
        std::ofstream(folder / ("note-" + std::to_string(i) + ".md")) << "# Note\n";
    app.folderBrowserPath = folder.wstring();
    populateFolderItems(app);
    for (float scale : {1.0f, 1.5f}) {
        app.contentScale = scale;
        app.width = (int)dpi(app, 1050);
        app.height = (int)dpi(app, 900);
        FolderBrowserMetrics g = folderBrowserMetrics(app);
        const float frame = app.height - (g.listBottom - g.listStartY);
        app.height = (int)std::ceil(folderBrowserContentHeight(app, g) + frame - dpi(app, 30));
        g = folderBrowserMetrics(app);
        app.folderBrowserScroll = 0;
        const float rowX = dpi(app, 100);
        handleMouseMove(app, app.hwnd, MAKELPARAM((int)rowX, (int)((g.listStartY + g.listBottom) / 2)));
        for (int i = 0; i < 20; ++i)
            handleMouseWheel(app, app.hwnd, MAKEWPARAM(0, (WORD)(short)-WHEEL_DELTA), 0);
        const float maxScroll = folderBrowserMaxScroll(app);
        check(maxScroll > dpi(app, 20) && closeEnough(app.folderBrowserScroll, maxScroll) &&
                  folderItemIndexAt(app, rowX, g.listBottom - g.itemHeight / 2) ==
                      (int)app.folderItems.size() - 1,
              "the wheel scrolls a short folder's list to its last row");
    }
    app.folderBrowserPath = browserPath;
    populateFolderItems(app);
    app.showFolderBrowser = app.browserPinned = false;
    app.contentScale = 1;
}

// Closing Contents gives the document more room. Paragraphs above the
// destination wrap differently, so the old y is no longer the heading's.
void contentsLanding(App& app) {
    const auto file = std::filesystem::path(TINTA_PANEL_FIXTURE).parent_path() / "contents-reflow-357.md";
    const auto source = read(file);
    Settings defaults;
    defaults.keyProfile = "windows";
    applyKeymap(app, defaults);
    app.readingWidthPct = 100;
    app.width = 940;
    app.height = 480;
    app.contentScale = app.zoomFactor = 1;
    updateTextFormats(app);
    app.tocWidth = 360;
    app.browserWidth = 200;
    app.showSearchPanel = false;
    for (bool browser : {false, true}) for (bool pinned : {false, true}) for (bool enter : {false, true}) {
        if (pinned && enter) continue;
        app.showFolderBrowser = browser;
        app.browserPinned = browser;
        app.folderBrowserAnimation = 1;
        app.tocOnLeft = !browser;
        app.showToc = false;
        app.tocPinned = pinned;
        app.scrollY = app.targetScrollY = 0;
        app.tocSpyOverride = -1;
        layout(app, source);
        if (app.headings.size() != 4) { check(false, "long Contents fixture has four headings"); return; }
        const float wideY = app.headings[2].y;
        keystroke(app, VK_TAB);
        app.tocAnimation = 1;
        app.lastViewportWidth = documentViewportWidth(app);
        layoutDocumentViewportFirst(app);
        ensureLayoutComplete(app);
        renderPanels(app);
        const float narrowY = app.headings[2].y;
        check(app.showToc && narrowY > wideY + 100, "Contents rewraps the text before the heading");
        app.pendingScrollRestore = 123;
        if (enter) {
            for (const char ch : std::string("CROSS")) keystroke(app, ch);
            keystroke(app, VK_RETURN);
        } else {
            const auto r = tocListRect(app);
            const int x = (int)r.left + 24;
            int y = (int)r.top;
            while (y < r.bottom && tocItemIndexAt(app, (float)x, (float)y) != 2) ++y;
            check(y < r.bottom, "Crossing row is clickable");
            handleMouseDown(app, app.hwnd, 0, MAKELPARAM(x, y + 4));
            handleMouseUp(app, app.hwnd, 0, MAKELPARAM(x, y + 4));
        }
        check(app.showToc == pinned && app.showFolderBrowser == browser && app.tocSpyOverride == 2 &&
              app.tocFilter.empty() && app.pendingScrollRestore < 0, "jump keeps pinned panels and clears a pending restore");
        // The next paint must use this width and leave the destination in view.
        const float expected = (pinned ? narrowY : wideY) - chromeTopHeight(app) - dpi(app, 14.0f);
        if (!closeEnough(app.scrollY, expected))
            std::cerr << "Contents " << (enter ? "Enter" : "click") << ": expected " << expected
                      << " landed at " << app.scrollY << '\n';
        check(closeEnough(app.scrollY, expected) && closeEnough(app.targetScrollY, expected) &&
              closeEnough(app.tocSpyOverrideScroll, expected), "Contents lands at the heading at the final width");
        check(app.layoutComplete && !app.layoutDirty && app.lastViewportWidth == documentViewportWidth(app) &&
              closeEnough(app.headings[2].y, pinned ? narrowY : wideY), "paint can reuse the destination layout");
    }
    app.browserPinned = app.tocPinned = app.showToc = app.showFolderBrowser = false;
}

void longContents(App& app) {
    app.contentScale = 1;
    updateTextFormats(app);
    app.width = 1050;
    app.height = 400;
    app.showFolderBrowser = false;
    app.showToc = true;
    app.tocWidth = 180;
    app.tocAnimation = 1;
    app.tocFilter.clear();
    std::string source;
    for (int i = 0; i < 120; ++i)
        source += std::string(i % 6 + 1, '#') + " Section " + std::to_string(i) +
                  "\n\nA paragraph with **bold**, `code` and $x^2$.\n\n";
    app.root = app.parser.parse(source).root;
    app.scrollY = app.targetScrollY = 0;
    app.layoutDirty = true;
    layoutDocumentViewportFirst(app);
    ensureLayoutComplete(app);
    check(app.headings.size() == 120 && app.headings.back().level == 6 &&
          app.headings.back().id == "section-119", "incremental long documents retain every deep heading");
    const auto rect = tocListRect(app);
    app.tocScroll = tocMaxScroll(app) - 1;
    app.mouseX = (int)(rect.left + 20);
    app.mouseY = (int)(rect.top + 20);
    handleMouseWheel(app, app.hwnd, MAKEWPARAM(0, (WORD)-WHEEL_DELTA), 0);
    check(closeEnough(app.tocScroll, tocMaxScroll(app)) &&
          tocItemIndexAt(app, rect.left + 20, rect.bottom - 13) == 119,
          "wheel scrolling reaches the final H6 row without excess blank space");
    app.tocFilter = L"section 119";
    app.tocScroll = 0;
    check(tocItemIndexAt(app, rect.left + 20, rect.top + 13) == 119 &&
          closeEnough(tocMaxScroll(app), 0), "filtering a long Contents uses the filtered row count");
    app.tocFilter.clear();
    const auto companion = std::filesystem::path(TINTA_PANEL_FIXTURE).parent_path() /
                           "toc-browser-companion-with-a-long-file-name.md";
    layout(app, read(companion));
    check(app.headings.size() == 2 && app.headings[1].level == 6,
          "H6 appears when intermediate heading levels are skipped");
}
}

int runSidePanelTests() {
    namespace fs = std::filesystem;
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const auto dir = fs::path(exe).parent_path();
    const auto marker = read(dir / "settings.ini");
    if (!fs::equivalent(dir, fs::current_path()) ||
        (marker != "; Isolated side-panel test configuration\n" &&
         marker != "; Isolated side-panel test configuration\r\n")) return 2;
    check(fs::equivalent(tintaConfigDir(), dir), "all settings writes stay in the portable test directory");
    auto state = std::make_unique<App>();
    App& app = *state;
    WNDCLASSW wc{};
    wc.lpfnWndProc = testProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"TintaSidePanelTest";
    RegisterClassW(&wc);
    app.hwnd = CreateWindowExW(0, wc.lpszClassName, L"Panel tests", WS_POPUP,
        0, 0, 1050, 900, nullptr, nullptr, wc.hInstance, nullptr);
    SetWindowLongPtrW(app.hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&app));
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    const auto source = read(TINTA_PANEL_FIXTURE);
    check(!source.empty(), "mixed panel fixture loads");
    app.currentFile = TINTA_PANEL_FIXTURE;
    app.folderBrowserPath = fs::path(TINTA_PANEL_FIXTURE).parent_path().wstring();
    populateFolderItems(app);
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (float scale : {1.0f, 1.5f, 2.0f}) {
            app.contentScale = scale;
            updateTextFormats(app);
            for (int width : {650, 1050}) {
                app.width = static_cast<int>(width * scale);
                app.height = static_cast<int>(900 * scale);
                for (bool left : {false, true}) {
                    app.tocOnLeft = left;
                    app.showFolderBrowser = true;
                    app.folderBrowserAnimation = 1;
                    headings(app, source);
                    renderPanels(app);
                }
            }
        }
    }
    for (float scale : {1.0f, 1.5f, 2.0f})
        for (bool left : {false, true})
            for (bool both : {false, true})
                for (SidePanel panel : {SidePanel::Contents, SidePanel::Browser})
                    resizeGesture(app, panel, left, both, scale);
    widthLimits(app);
    quietPanelEdges(app);
    scrollbarAcrossPanels(app);
    documentScrollbarTrack(app);
    panelListScrollbars(app);
    longContents(app);
    contentsLanding(app);

    app.contentScale = app.zoomFactor = 1;
    app.width = 1050;
    app.height = 900;
    app.showToc = app.showFolderBrowser = false;
    layout(app, source);
    const int plainPages = printDebugPages(app, (dir / "plain-pages").wstring());
    app.showToc = app.showFolderBrowser = true;
    app.tocWidth = 500;
    app.browserWidth = 400;
    const int panelPages = printDebugPages(app, (dir / "panel-pages").wstring());
    check(plainPages > 0 && plainPages == panelPages, "open resized panels do not alter print pagination");
    for (int page = 1; page <= plainPages && page <= panelPages; ++page) {
        const auto name = "page-" + std::to_string(page) + ".png";
        check(read(dir / "plain-pages" / name) == read(dir / "panel-pages" / name),
              "print pixels are identical with resized panels open or closed");
    }
    check(app.showToc && app.showFolderBrowser && closeEnough(app.tocWidth, 500) && closeEnough(app.browserWidth, 400),
          "printing restores panel visibility and preferred widths");
    {
        std::ofstream(dir / "settings.ini") << "tocWidth=bad\nbrowserWidth=nan\n";
        const auto saved = loadSettings();
        check(closeEnough(saved.tocWidth, 280) && closeEnough(saved.browserWidth, 300),
              "invalid saved panel widths safely use defaults");
    }
    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Contents and resizable panels: " << failures << " failures\n";
    return failures ? 1 : 0;
}

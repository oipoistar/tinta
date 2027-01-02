#include "frontmatter_ui.h"
#include "inspector.h"
// Direct2D + DirectWrite renderer for Windows
// Much faster startup than OpenGL

#include "app.h"

#include <windowsx.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shlobj.h>

#include <d3d11.h>
#include <dwmapi.h>

#include <fstream>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <thread>
#include "settings.h"
#include "updates.h"
#include "selection.h"
#include "document.h"
#include "d2d_init.h"
#include "gdi_frame1.h"
#include "utils.h"
#include "syntax.h"
#include "search.h"
#include "render.h"
#include "file_utils.h"
#include "overlays.h"
#include "sidepanels.h"
#include "annotations.h"
#include "drafts.h"
#include "signals.h"
#include "tableedit.h"
#include "editrail.h"
#include "folding.h"
#include "startpage.h"

#include <appmodel.h>
#include <winhttp.h>
#include <thread>
#pragma comment(lib, "winhttp.lib")
#include "input.h"
#include "live_editor.h"
#include "touch.h"
#include "autoscroll.h"
#include "editor.h"
#include "print.h"
#include "export.h"
#include "i18n.h"
#include "tabs.h"
#include "search_panel.h"
#include "sheet_ui.h"
#include "zotero.h"
#include "command_line.h"
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")

static App* g_app = nullptr;
// WinMain has made the window's first render target (see WM_SIZE)
static bool g_firstTargetMade = false;

// Software target creation initializes a process-wide rasterizer. Do that
// alongside settings/window/font setup, on a private factory: neither the
// app's single-threaded factory nor any of its resources cross threads.
// Join on every exit, including a file forwarded to another window. An
// unavailable worker is harmless; normal target creation still does all
// initialization itself.
class SoftwareRenderWarmup {
    std::thread worker;
    bool started = false;
public:
    void start() noexcept {
        if (started) return;
        started = true;
        try {
            worker = std::thread([] {
                Microsoft::WRL::ComPtr<ID2D1Factory> factory;
                if (SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()))) {
                    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> target;
                    factory->CreateDCRenderTarget(&props, target.GetAddressOf());
                }
            });
        } catch (...) {
            // Thread creation is optional; it must not prevent opening a file.
        }
    }
    void wait() { if (worker.joinable()) worker.join(); }
    ~SoftwareRenderWarmup() { wait(); }
};

// Initializes the GPU driver on a worker thread after the first (software)
// frame is on screen. D3D device creation costs ~200 ms dominated by
// process-global driver initialization — done here once, the hardware
// render target created on WM_APP_GPU_READY takes ~40 ms. The warm-up
// device is held only until that target exists (its own device keeps the
// driver initialized), then released — it pins tens of MB otherwise.
static ID3D11Device* g_warmupDevice = nullptr;
static void startGpuWarmup() {
    HWND targetHwnd = g_app ? g_app->hwnd : nullptr;
    if (!targetHwnd) return;
    std::thread([targetHwnd] {
        // Warm d2d1.dll (delay-loaded when Frame 1 used the GDI DIB path)
        // alongside the D3D11 hardware driver so WM_APP_GPU_READY stays instant.
        LoadLibraryW(L"d2d1.dll");
        ID3D11Device* device = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        D3D_FEATURE_LEVEL fl;
        D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                          D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                          D3D11_SDK_VERSION, &device, &fl, &ctx);
        if (ctx) ctx->Release();
        if (device && g_app && g_app->hwnd == targetHwnd) {
            g_warmupDevice = device;
            PostMessageW(targetHwnd, WM_APP_GPU_READY, 1, 0);
        } else {
            if (device) device->Release();
            if (g_app && g_app->hwnd == targetHwnd) {
                PostMessageW(targetHwnd, WM_APP_GPU_READY, 0, 0);
            }
        }
    }).detach();
}

// Windows light/dark preference (Settings > Personalization > Colors)
static bool systemPrefersLight() {
    DWORD value = 1, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS) {
        return true;
    }
    return value != 0;
}

// The theme the auto mode wants right now
static int autoThemeIndex(const App& app) {
    return systemPrefersLight() ? app.lightThemeIndex : app.darkThemeIndex;
}

// Forward declarations
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
void render(App& app, HDC paintDc = nullptr);
static void renderChromeAndEnd(App& app);

static bool promoteToD2D(App& app) {
    if (app.renderTarget) return true;
    gdiFrame1Release(app);
    if (!createRenderTarget(app)) return false;
    g_firstTargetMade = true;
    return true;
}

void render(App& app, HDC paintDc) {
    if (!app.renderTarget && !app.gdiFrame1Active) return;

    if (app.gdiFrame1Active && !app.renderTarget) {
        if (gdiFrame1Render(app, paintDc)) {
            return;
        }
        if (!promoteToD2D(app)) return;
    }
    if (!app.renderTarget) return;

    // A sheet draws its cards' content before the frame begins: the
    // layout it borrows must not change under a frame in progress
    if (sheetActive(app)) sheetPrepareFrame(app);

    app.renderTarget->BeginDraw();
    app.drawCalls = 0;

    // Print preview replaces the whole frame: the document is in print
    // layout while it is open, so the normal paths would draw nonsense
    if (app.showPrintPreview) {
        renderPrintPreview(app);
        app.renderTarget->EndDraw();
        return;
    }

    // A sheet's tab shows the canvas instead of the page; the panels,
    // chips, strip and overlays still layer above it
    if (sheetActive(app)) {
        app.startPageShowing = false;
        app.renderTarget->Clear(app.theme.background);
        renderSheet(app);
        if (app.showFolderBrowser) renderFolderBrowser(app);
        else if (verticalTabsVisible(app)) renderVerticalTabs(app);
        renderChromeAndEnd(app);
        return;
    }

    // Any viewport width change (folder browser toggle, preview split)
    // re-flows the reading column for the space that remains
    {
        float vw = documentViewportWidth(app);
        if (vw > 0.0f && vw != app.lastViewportWidth) {
            app.lastViewportWidth = vw;
            app.layoutDirty = true;
        }
    }

    if (app.layoutDirty) {
        if (app.editMode && !editorPreviewVisible(app)) {
            // Preview hidden: defer document layout until it's shown again
            // (the viewport is zero-width, so laying out now would be wasted
            // work against a nonsense max width)
        } else if (app.editMode) {
            // The preview streams in like the viewer: visible region first,
            // the rest in background chunks. The anchor sync clamps to
            // whatever is laid out and self-corrects as chunks land, so
            // entering edit mode no longer blocks on a full layout (#77)
            layoutDocumentViewportFirst(app);
            if (!app.layoutComplete) {
                PostMessage(app.hwnd, WM_APP_LAYOUT_CHUNK, 0, 0);
            }
        } else {
            // Lay out the visible region first so this frame presents
            // immediately; the rest continues in WM_APP_LAYOUT_CHUNK slices
            layoutDocumentViewportFirst(app);
            if (!app.layoutComplete) {
                PostMessage(app.hwnd, WM_APP_LAYOUT_CHUNK, 0, 0);
            }
        }
    }

    // Incremental layout grows contentHeight in small steps. Keep scrollbar
    // visibility latched for the duration of that layout and only let its
    // extent grow, so the right edge cannot blink as chunks arrive.
    if (app.layoutComplete) {
        app.scrollbarContentHeight = app.contentHeight;
        app.verticalScrollbarVisible = app.contentHeight > app.height;
    } else if (app.contentHeight > app.height) {
        app.verticalScrollbarVisible = true;
        app.scrollbarContentHeight = std::max(app.scrollbarContentHeight,
                                              app.contentHeight);
    }

    // The preview follows the editor through source-offset anchors
    syncPreviewToEditor(app);

    // Edit mode: split view rendering — the source on the desk surface,
    // the preview docked beside it on the reader's page (#245)
    if (app.editMode) {
        app.startPageShowing = false;  // recents reload on the way back
        // The reading view (#236) is the reader's page: plain background,
        // content clipped to the window (#242)
        const bool livePage = editorLiveOn(app);
        app.renderTarget->Clear(app.editorReadingPreview || livePage ? app.theme.background
                                                                     : editDeskColor(app));

        float editorWidth = editorPaneWidth(app);
        float previewX = documentViewportX(app);
        float previewWidth = documentViewportWidth(app);

        // Render editor (left pane; full width when the preview is hidden)
        if (!app.editorReadingPreview && !livePage) renderEditor(app, editorWidth);

        // The docked pane's page and the seam hairline first, then the
        // document clips into its pane: the whole window in the reading
        // view, right of the hairline beside the source, nothing while
        // the preview is hidden
        renderEditPaneChrome(app);
        {
            float paneLeft = app.editorReadingPreview ? 0.0f
                             : livePage ? previewX
                             : app.editorShowPreview ? editSplitDividerX(app) + 1.0f
                                                     : (float)app.width;
            app.renderTarget->PushAxisAlignedClip(
                D2D1::RectF(paneLeft, 0.0f, (float)app.width, (float)app.height),
                D2D1_ANTIALIAS_MODE_ALIASED);
        }

        D2D1_MATRIX_3X2_F originalTransform;
        app.renderTarget->GetTransform(&originalTransform);
        app.renderTarget->SetTransform(
            D2D1::Matrix3x2F::Translation(previewX, 0) * originalTransform);

        // The caret block's accent wash under the document content
        if (!app.editorReadingPreview && !livePage) renderPreviewCaretBlock(app, previewWidth);

        goto render_document;
    }

    // Clear background: a CSS sheet's body background, else the theme's
    app.renderTarget->Clear(app.pageBackground.value_or(app.theme.background));
    app.drawCalls++;

    // Folder browser open: the document shifts right in sync with the
    // panel's slide so it stays fully readable beside it
    if (documentViewportX(app) > 0.0f) {
        app.renderTarget->SetTransform(
            D2D1::Matrix3x2F::Translation(documentViewportX(app), 0));
    }

    // Start page: the launcher draws over the (empty) document; panels,
    // chips and overlays keep layering above it. Its recents reload on
    // every appearance so the list is always current.
    if (startPageActive(app)) {
        if (!app.startPageShowing) {
            app.startPageShowing = true;
            startPageRefreshRecents(app);
        }
        renderStartPage(app);
    } else {
        app.startPageShowing = false;
    }

render_document:

    // Apply a saved reading position once the layout can reach it (#77)
    if (app.pendingScrollRestore >= 0.0f &&
        (app.layoutComplete ||
         app.contentHeight >= app.pendingScrollRestore + app.height)) {
        app.scrollY = app.pendingScrollRestore;
        app.targetScrollY = app.pendingScrollRestore;
        app.pendingScrollRestore = -1.0f;
    }

    // Clamp scroll values
    float documentWidth = documentViewportWidth(app);
    float maxScrollX = std::max(0.0f, app.contentWidth - documentWidth);
    const bool livePage = editorLiveOn(app);
    float maxScrollY = std::max(0.0f, (livePage ? livePageHeight(app) : app.contentHeight) - app.height);
    if (livePage) app.scrollbarContentHeight = std::max(app.scrollbarContentHeight, livePageHeight(app));
    app.scrollX = std::max(0.0f, std::min(app.scrollX, maxScrollX));
    app.scrollY = std::max(0.0f, std::min(app.scrollY, maxScrollY));

    // Live draws the page itself: the layout around the blocks being typed in
    if (livePage) {
        renderLivePage(app);
    } else {
    // Render cached layout (document coordinates -> screen)
    const float viewportTop = app.scrollY;
    const float viewportBottom = app.scrollY + app.height;
    const float viewportLeft = app.scrollX;
    const float viewportRight = app.scrollX + documentWidth;
    const float cullMargin = 100.0f;

    for (const auto& rect : app.layoutRects) {
        if (rect.rect.bottom < viewportTop - cullMargin ||
            rect.rect.top > viewportBottom + cullMargin) {
            continue;
        }
        if (rect.rect.right < viewportLeft - cullMargin ||
            rect.rect.left > viewportRight + cullMargin) {
            continue;
        }
        const D2D1_RECT_F box = D2D1::RectF(rect.rect.left - app.scrollX, rect.rect.top - app.scrollY,
                                            rect.rect.right - app.scrollX, rect.rect.bottom - app.scrollY);
        if (rect.color.a > 0.0f) {
            app.brush->SetColor(rect.color);
            if (rect.radius > 0.0f) {
                app.renderTarget->FillRoundedRectangle(D2D1::RoundedRect(box, rect.radius, rect.radius), app.brush);
            } else {
                app.renderTarget->FillRectangle(box, app.brush);
            }
            app.drawCalls++;
        }
        if (rect.strokeWidth > 0.0f && rect.stroke.a > 0.0f) {
            // The edge inside the box, as CSS draws a border
            const float in = rect.strokeWidth * 0.5f;
            const D2D1_RECT_F edge = D2D1::RectF(box.left + in, box.top + in, box.right - in, box.bottom - in);
            app.brush->SetColor(rect.stroke);
            app.renderTarget->DrawRoundedRectangle(
                D2D1::RoundedRect(edge, std::max(0.0f, rect.radius - in), std::max(0.0f, rect.radius - in)),
                app.brush, rect.strokeWidth);
            app.drawCalls++;
        }
    }

    for (const auto& connector : app.layoutConnectors) {
        if (connector.bounds.bottom < viewportTop - cullMargin ||
            connector.bounds.top > viewportBottom + cullMargin ||
            connector.bounds.right < viewportLeft - cullMargin ||
            connector.bounds.left > viewportRight + cullMargin ||
            connector.points.size() < 2) {
            continue;
        }

        app.brush->SetColor(connector.color);
        auto* strokeStyle = connector.dashed ? dashedConnectorStyle(app) : nullptr;
        for (size_t i = 1; i < connector.points.size(); i++) {
            const auto& from = connector.points[i - 1];
            const auto& to = connector.points[i];
            app.renderTarget->DrawLine(
                D2D1::Point2F(from.x - app.scrollX, from.y - app.scrollY),
                D2D1::Point2F(to.x - app.scrollX, to.y - app.scrollY),
                app.brush, connector.stroke,
                strokeStyle);
            app.drawCalls++;
        }

        app.drawCalls += drawConnectorMarks(app.renderTarget, app.brush, connector,
                                            -app.scrollX, -app.scrollY);
    }
    // Draws a cached polygon geometry (built lazily in local space) at the
    // shape's screen position via a translation transform
    auto drawPolygon = [&](const D2D1_POINT_2F* localPoints, size_t count,
                           App::LayoutShape& shape) {
        if (count < 3) return;

        if (!shape.geometry) {
            ID2D1PathGeometry* geometry = nullptr;
            if (FAILED(app.d2dFactory->CreatePathGeometry(&geometry)) || !geometry) return;
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(geometry->Open(&sink)) && sink) {
                sink->BeginFigure(localPoints[0], D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLines(localPoints + 1, static_cast<UINT32>(count - 1));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                sink->Release();
                shape.geometry = geometry;
            } else {
                geometry->Release();
                return;
            }
        }

        D2D1_MATRIX_3X2_F previous;
        app.renderTarget->GetTransform(&previous);
        app.renderTarget->SetTransform(
            D2D1::Matrix3x2F::Translation(shape.rect.left - app.scrollX,
                                          shape.rect.top - app.scrollY) * previous);
        if (shape.fill.a > 0.0f) {
            app.brush->SetColor(shape.fill);
            app.renderTarget->FillGeometry(shape.geometry, app.brush);
            app.drawCalls++;
        }
        if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
            app.brush->SetColor(shape.stroke);
            app.renderTarget->DrawGeometry(
                shape.geometry, app.brush, shape.strokeWidth);
            app.drawCalls++;
        }
        app.renderTarget->SetTransform(previous);
    };

    for (auto& shape : app.layoutShapes) {
        if (shape.rect.bottom < viewportTop - cullMargin ||
            shape.rect.top > viewportBottom + cullMargin ||
            shape.rect.right < viewportLeft - cullMargin ||
            shape.rect.left > viewportRight + cullMargin) {
            continue;
        }

        D2D1_RECT_F rect = D2D1::RectF(
            shape.rect.left - app.scrollX,
            shape.rect.top - app.scrollY,
            shape.rect.right - app.scrollX,
            shape.rect.bottom - app.scrollY);

        if (shape.type == App::LayoutShapeType::Path) {
            // Geometry was built eagerly at layout time in local space
            if (!shape.geometry) continue;
            D2D1_MATRIX_3X2_F previous;
            app.renderTarget->GetTransform(&previous);
            app.renderTarget->SetTransform(
                D2D1::Matrix3x2F::Translation(shape.rect.left - app.scrollX,
                                              shape.rect.top - app.scrollY) *
                previous);
            if (shape.fill.a > 0.0f) {
                app.brush->SetColor(shape.fill);
                app.renderTarget->FillGeometry(shape.geometry, app.brush);
                app.drawCalls++;
            }
            if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                app.brush->SetColor(shape.stroke);
                app.renderTarget->DrawGeometry(
                    shape.geometry, app.brush, shape.strokeWidth);
                app.drawCalls++;
            }
            app.renderTarget->SetTransform(previous);
            continue;
        }

        if (shape.type == App::LayoutShapeType::Diamond) {
            float w = shape.rect.right - shape.rect.left;
            float h = shape.rect.bottom - shape.rect.top;
            D2D1_POINT_2F points[] = {
                D2D1::Point2F(w * 0.5f, 0),
                D2D1::Point2F(w, h * 0.5f),
                D2D1::Point2F(w * 0.5f, h),
                D2D1::Point2F(0, h * 0.5f),
            };
            drawPolygon(points, 4, shape);
            continue;
        }

        if (shape.type == App::LayoutShapeType::Hexagon) {
            float w = shape.rect.right - shape.rect.left;
            float h = shape.rect.bottom - shape.rect.top;
            float inset = w * 0.18f;
            D2D1_POINT_2F points[] = {
                D2D1::Point2F(inset, 0),
                D2D1::Point2F(w - inset, 0),
                D2D1::Point2F(w, h * 0.5f),
                D2D1::Point2F(w - inset, h),
                D2D1::Point2F(inset, h),
                D2D1::Point2F(0, h * 0.5f),
            };
            drawPolygon(points, 6, shape);
            continue;
        }

        app.brush->SetColor(shape.fill);
        if (shape.type == App::LayoutShapeType::Ellipse) {
            D2D1_ELLIPSE ellipse = D2D1::Ellipse(
                D2D1::Point2F(
                    (rect.left + rect.right) * 0.5f,
                    (rect.top + rect.bottom) * 0.5f),
                (rect.right - rect.left) * 0.5f,
                (rect.bottom - rect.top) * 0.5f);
            if (shape.fill.a > 0.0f) {
                app.renderTarget->FillEllipse(ellipse, app.brush);
                app.drawCalls++;
            }
            if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                app.brush->SetColor(shape.stroke);
                app.renderTarget->DrawEllipse(
                    ellipse, app.brush, shape.strokeWidth);
                app.drawCalls++;
            }
            continue;
        }

        if (shape.type == App::LayoutShapeType::RoundedRectangle ||
            shape.type == App::LayoutShapeType::Stadium) {
            float radius = shape.type == App::LayoutShapeType::Stadium
                ? (rect.bottom - rect.top) * 0.5f
                : shape.radius;
            D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(rect, radius, radius);
            if (shape.fill.a > 0.0f) {
                app.renderTarget->FillRoundedRectangle(rounded, app.brush);
                app.drawCalls++;
            }
            if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                app.brush->SetColor(shape.stroke);
                app.renderTarget->DrawRoundedRectangle(
                    rounded, app.brush, shape.strokeWidth);
                app.drawCalls++;
            }
            continue;
        }

        if (shape.fill.a > 0.0f) {
            app.renderTarget->FillRectangle(rect, app.brush);
            app.drawCalls++;
        }
        if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
            app.brush->SetColor(shape.stroke);
            app.renderTarget->DrawRectangle(
                rect, app.brush, shape.strokeWidth);
            app.drawCalls++;
        }
    }

    // Render images (bitmaps)
    for (const auto& bmp : app.layoutBitmaps) {
        if (!bmp.bitmap) continue;
        if (bmp.destRect.bottom < viewportTop - cullMargin ||
            bmp.destRect.top > viewportBottom + cullMargin) continue;
        if (bmp.destRect.right < viewportLeft - cullMargin ||
            bmp.destRect.left > viewportRight + cullMargin) continue;
        app.renderTarget->DrawBitmap(bmp.bitmap.Get(),
            D2D1::RectF(bmp.destRect.left - app.scrollX,
                         bmp.destRect.top - app.scrollY,
                         bmp.destRect.right - app.scrollX,
                         bmp.destRect.bottom - app.scrollY),
            bmp.opacity);
        app.drawCalls++;
    }

    drawTextInView(app, viewportTop - cullMargin, viewportBottom + cullMargin, [&](App::LayoutTextRun& run) {
        if (run.bounds.right < viewportLeft - cullMargin ||
            run.bounds.left > viewportRight + cullMargin) return;
        app.noteTextDrawn(run);
        app.brush->SetColor(run.color);
        D2D1_POINT_2F drawPos = D2D1::Point2F(run.pos.x - app.scrollX, run.pos.y - app.scrollY);
        if (app.deviceContext) {
            app.deviceContext->DrawTextLayout(drawPos, run.layout, app.brush,
                D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        } else {
            app.renderTarget->DrawTextLayout(drawPos, run.layout, app.brush);
        }
        app.drawCalls++;
    });
    // A long document keeps the layouts near the window shaped and lets
    // the rest go (#340): scrolling through it does not add up
    restFarTextLayouts(app);

    if (app.readerLines) renderReaderLines(app);

    // Fold arrows in the margin beside headings (#316)
    renderFoldArrows(app, viewportTop, viewportBottom);

    for (const auto& line : app.layoutLines) {
        float minY = std::min(line.p1.y, line.p2.y);
        float maxY = std::max(line.p1.y, line.p2.y);
        if (maxY < viewportTop - cullMargin || minY > viewportBottom + cullMargin) {
            continue;
        }
        app.brush->SetColor(line.color);
        app.renderTarget->DrawLine(
            D2D1::Point2F(line.p1.x - app.scrollX, line.p1.y - app.scrollY),
            D2D1::Point2F(line.p2.x - app.scrollX, line.p2.y - app.scrollY),
            app.brush, line.stroke);
        app.drawCalls++;
    }

    // Render code block copy button on hover
    if (app.hoveredCodeBlock >= 0 && app.hoveredCodeBlock < (int)app.codeBlocks.size()) {
        const auto& cb = app.codeBlocks[app.hoveredCodeBlock];
        if (cb.bounds.bottom >= viewportTop - cullMargin &&
            cb.bounds.top <= viewportBottom + cullMargin) {
            float btnW = dpi(app, 72.0f);
            float btnH = dpi(app, 26.0f);
            float btnPad = 8.0f * app.contentScale * app.zoomFactor;
            // Blocks wider than the viewport keep their buttons reachable
            float rightEdge = std::min(
                cb.bounds.right, app.scrollX + documentViewportWidth(app));
            float btnX = rightEdge - btnW - btnPad - app.scrollX;
            float btnY = cb.bounds.top + btnPad - app.scrollY;

            // Button background
            app.brush->SetColor(D2D1::ColorF(
                app.theme.isDark ? 0.3f : 0.85f,
                app.theme.isDark ? 0.3f : 0.85f,
                app.theme.isDark ? 0.3f : 0.85f,
                0.9f));
            app.renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(btnX, btnY, btnX + btnW, btnY + btnH), 4, 4),
                app.brush);

            // Localized copy label centered in the button
            app.brush->SetColor(D2D1::ColorF(
                app.theme.isDark ? 0.9f : 0.15f,
                app.theme.isDark ? 0.9f : 0.15f,
                app.theme.isDark ? 0.9f : 0.15f,
                1.0f));
            IDWriteTextLayout* btnLayout = nullptr;
            const wchar_t* copyLabel = tr(app, "codeblock.copy");
            app.dwriteFactory->CreateTextLayout(copyLabel, (UINT32)wcslen(copyLabel), app.codeFormat,
                btnW, btnH, &btnLayout);
            if (btnLayout) {
                useUiFontFallback(app, btnLayout);
                btnLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                btnLayout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                app.renderTarget->DrawTextLayout(
                    D2D1::Point2F(btnX, btnY), btnLayout, app.brush);
                btnLayout->Release();
            }

            // Diagrams add a copy-as-image button beside the source copy
            if (cb.isDiagram) {
                float pngW = dpi(app, 52.0f);
                float pngX = btnX - pngW - dpi(app, 6.0f);
                float leftOfButtons = pngX;

                // Oversized diagrams add the fit-to-width toggle
                if (cb.fitCandidate) {
                    float fitW = dpi(app, 44.0f);
                    float fitX = pngX - fitW - dpi(app, 6.0f);
                    leftOfButtons = fitX;
                    app.brush->SetColor(D2D1::ColorF(
                        app.theme.isDark ? 0.3f : 0.85f,
                        app.theme.isDark ? 0.3f : 0.85f,
                        app.theme.isDark ? 0.3f : 0.85f,
                        0.9f));
                    app.renderTarget->FillRoundedRectangle(
                        D2D1::RoundedRect(
                            D2D1::RectF(fitX, btnY, fitX + fitW,
                                        btnY + btnH), 4, 4),
                        app.brush);
                    app.brush->SetColor(D2D1::ColorF(
                        app.theme.isDark ? 0.9f : 0.15f,
                        app.theme.isDark ? 0.9f : 0.15f,
                        app.theme.isDark ? 0.9f : 0.15f,
                        1.0f));
                    const wchar_t* fitLabel =
                        cb.fitActive ? L"1:1" : L"Fit";
                    IDWriteTextLayout* fitLayout = nullptr;
                    app.dwriteFactory->CreateTextLayout(
                        fitLabel, (UINT32)wcslen(fitLabel), app.codeFormat,
                        fitW, btnH, &fitLayout);
                    if (fitLayout) {
                        fitLayout->SetTextAlignment(
                            DWRITE_TEXT_ALIGNMENT_CENTER);
                        fitLayout->SetParagraphAlignment(
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        app.renderTarget->DrawTextLayout(
                            D2D1::Point2F(fitX, btnY), fitLayout,
                            app.brush);
                        fitLayout->Release();
                    }
                }

                // Zoom button to open any UML/Mermaid diagram in the lightbox.
                // A narrow diagram has no room for it: outside the diagram it
                // would go as the pointer reached for it
                float zoomW = dpi(app, 56.0f);
                float zoomX = leftOfButtons - zoomW - dpi(app, 6.0f);
                if (zoomX + app.scrollX >= cb.bounds.left) {
                    app.brush->SetColor(D2D1::ColorF(
                        app.theme.isDark ? 0.3f : 0.85f,
                        app.theme.isDark ? 0.3f : 0.85f,
                        app.theme.isDark ? 0.3f : 0.85f,
                        0.9f));
                    app.renderTarget->FillRoundedRectangle(
                        D2D1::RoundedRect(
                            D2D1::RectF(zoomX, btnY, zoomX + zoomW, btnY + btnH),
                            4, 4),
                        app.brush);
                    app.brush->SetColor(D2D1::ColorF(
                        app.theme.isDark ? 0.9f : 0.15f,
                        app.theme.isDark ? 0.9f : 0.15f,
                        app.theme.isDark ? 0.9f : 0.15f,
                        1.0f));
                    IDWriteTextLayout* zoomLayout = nullptr;
                    const wchar_t* zoomLabel = tr(app, "diagram.zoom");
                    app.dwriteFactory->CreateTextLayout(
                        zoomLabel, (UINT32)wcslen(zoomLabel), app.codeFormat,
                        zoomW, btnH, &zoomLayout);
                    if (zoomLayout) {
                        useUiFontFallback(app, zoomLayout);
                        zoomLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                        zoomLayout->SetParagraphAlignment(
                            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        app.renderTarget->DrawTextLayout(
                            D2D1::Point2F(zoomX, btnY), zoomLayout, app.brush);
                        zoomLayout->Release();
                    }
                }
                app.brush->SetColor(D2D1::ColorF(
                    app.theme.isDark ? 0.3f : 0.85f,
                    app.theme.isDark ? 0.3f : 0.85f,
                    app.theme.isDark ? 0.3f : 0.85f,
                    0.9f));
                app.renderTarget->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(pngX, btnY, pngX + pngW, btnY + btnH), 4, 4),
                    app.brush);
                app.brush->SetColor(D2D1::ColorF(
                    app.theme.isDark ? 0.9f : 0.15f,
                    app.theme.isDark ? 0.9f : 0.15f,
                    app.theme.isDark ? 0.9f : 0.15f,
                    1.0f));
                IDWriteTextLayout* pngLayout = nullptr;
                const wchar_t* pngLabel = tr(app, "diagram.png");
                app.dwriteFactory->CreateTextLayout(
                    pngLabel, (UINT32)wcslen(pngLabel), app.codeFormat, pngW,
                    btnH, &pngLayout);
                if (pngLayout) {
                    useUiFontFallback(app, pngLayout);
                    pngLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    pngLayout->SetParagraphAlignment(
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    app.renderTarget->DrawTextLayout(
                        D2D1::Point2F(pngX, btnY), pngLayout, app.brush);
                    pngLayout->Release();
                }
            }
            app.drawCalls++;
        }
    }

    // Cell input stays inside the preview clip and below the table actions.
    // It used to paint after them, hiding Fit / Copy behind the header editor.
    if (app.editMode) {
        D2D1_MATRIX_3X2_F saved;
        app.renderTarget->GetTransform(&saved);
        app.renderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
        renderTableEditOverlay(app);
        app.renderTarget->SetTransform(saved);
    }

    // Table copy-as-TSV button on hover (same pattern as code blocks;
    // wide tables clamp the button into the visible viewport)
    int actionTable = app.hoveredTable;
    if (actionTable < 0 && app.tableEditActive) {
        for (int i = 0; i < (int)app.tableRects.size(); ++i)
            if (app.tableRects[i].sourceOffset == app.tableEditSrc) { actionTable = i; break; }
    }
    if (actionTable >= 0 && actionTable < (int)app.tableRects.size()) {
        const auto& tb = app.tableRects[actionTable];
        if (tb.bounds.bottom >= viewportTop - cullMargin &&
            tb.bounds.top <= viewportBottom + cullMargin) {
            float btnW = dpi(app, 88.0f);
            float btnH = dpi(app, 26.0f);
            float btnPad = 8.0f * app.contentScale * app.zoomFactor;
            float rightEdge = std::min(
                tb.bounds.right, app.scrollX + documentViewportWidth(app));
            float btnX = rightEdge - btnW - btnPad - app.scrollX;
            float btnY = tb.bounds.top + btnPad - app.scrollY;

            app.brush->SetColor(D2D1::ColorF(
                app.theme.isDark ? 0.3f : 0.85f,
                app.theme.isDark ? 0.3f : 0.85f,
                app.theme.isDark ? 0.3f : 0.85f,
                0.9f));
            app.renderTarget->FillRoundedRectangle(
                D2D1::RoundedRect(
                    D2D1::RectF(btnX, btnY, btnX + btnW, btnY + btnH), 4, 4),
                app.brush);

            app.brush->SetColor(D2D1::ColorF(
                app.theme.isDark ? 0.9f : 0.15f,
                app.theme.isDark ? 0.9f : 0.15f,
                app.theme.isDark ? 0.9f : 0.15f,
                1.0f));
            IDWriteTextLayout* btnLayout = nullptr;
            const wchar_t* copyLabel = tr(app, "table.copy");
            app.dwriteFactory->CreateTextLayout(
                copyLabel, (UINT32)wcslen(copyLabel), app.codeFormat, btnW,
                btnH, &btnLayout);
            if (btnLayout) {
                useUiFontFallback(app, btnLayout);
                btnLayout->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                btnLayout->SetParagraphAlignment(
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                app.renderTarget->DrawTextLayout(
                    D2D1::Point2F(btnX, btnY), btnLayout, app.brush);
                btnLayout->Release();
            }

            // Oversized tables add the fit-to-width toggle
            if (tb.fitCandidate) {
                float fitW = dpi(app, 44.0f);
                float fitX = btnX - fitW - dpi(app, 6.0f);
                app.brush->SetColor(D2D1::ColorF(
                    app.theme.isDark ? 0.3f : 0.85f,
                    app.theme.isDark ? 0.3f : 0.85f,
                    app.theme.isDark ? 0.3f : 0.85f,
                    0.9f));
                app.renderTarget->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(fitX, btnY, fitX + fitW, btnY + btnH),
                        4, 4),
                    app.brush);
                app.brush->SetColor(D2D1::ColorF(
                    app.theme.isDark ? 0.9f : 0.15f,
                    app.theme.isDark ? 0.9f : 0.15f,
                    app.theme.isDark ? 0.9f : 0.15f,
                    1.0f));
                const wchar_t* fitLabel = tb.fitActive ? L"1:1" : L"Fit";
                IDWriteTextLayout* fitLayout = nullptr;
                app.dwriteFactory->CreateTextLayout(
                    fitLabel, (UINT32)wcslen(fitLabel), app.codeFormat,
                    fitW, btnH, &fitLayout);
                if (fitLayout) {
                    fitLayout->SetTextAlignment(
                        DWRITE_TEXT_ALIGNMENT_CENTER);
                    fitLayout->SetParagraphAlignment(
                        DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    app.renderTarget->DrawTextLayout(
                        D2D1::Point2F(fitX, btnY), fitLayout, app.brush);
                    fitLayout->Release();
                }
            }
            app.drawCalls++;
        }
    }

    }  // the document pass (Live drew its page instead)

    // Determine scrollbar visibility
    bool needsVScroll = app.verticalScrollbarVisible;
    bool needsHScroll = app.contentWidth > documentWidth;

    // In the panel layout, scrollbars appear on activity and quietly fade out.
    const ULONGLONG scrollNow = GetTickCount64();
    if (std::abs(app.scrollX - app.panelObservedScrollX) > 0.1f ||
        std::abs(app.scrollY - app.panelObservedScrollY) > 0.1f) {
        app.panelObservedScrollX = app.scrollX;
        app.panelObservedScrollY = app.scrollY;
        app.lastPanelScrollActivity = scrollNow;
    }
    const float scrollbarOpacity = sidePanelDocumentScrollbarOpacity(app, scrollNow);
    const bool scrollbarNeedsTicks = sidePanelScrollbarNeedsTicks(app, scrollNow);
    if (scrollbarNeedsTicks && !app.panelScrollbarTimerActive) {
        app.panelScrollbarTimerActive = SetTimer(app.hwnd, TIMER_SIDE_PANEL_SCROLLBARS, 16, nullptr) != 0;
    } else if (!scrollbarNeedsTicks && app.panelScrollbarTimerActive) {
        KillTimer(app.hwnd, TIMER_SIDE_PANEL_SCROLLBARS);
        app.panelScrollbarTimerActive = false;
    }
    const bool quietScrollbars = !app.editMode && (contentsSlotOpen(app) || browserSlotOpen(app));

    // Scrollbar color: dark on light themes, light on dark themes
    float sbColorValue = app.theme.isDark ? 1.0f : 0.0f;

    // Draw vertical scrollbar, where presses and drags find it (#287)
    if (needsVScroll) {
        const ScrollbarGeometry vBar = documentScrollbarV(app);
        float scrollExtent = std::max((float)app.height, app.scrollbarContentHeight);
        float trackTop = vBar.trackStart;
        float trackHeight = vBar.trackLength;
        float sbHeight = vBar.thumbLength;
        float sbY = vBar.thumbStart;

        float sbWidth = quietScrollbars ? dpi(app, 4.0f) :
            ((app.scrollbarHovered || app.scrollbarDragging) ? dpi(app, 10.0f) : dpi(app, 6.0f));
        float sbAlpha = quietScrollbars ? 0.32f :
            ((app.scrollbarHovered || app.scrollbarDragging) ? 0.5f : 0.3f);
        sbAlpha *= scrollbarOpacity;
        // Keep the thin thumb fully inside its hit band, clear of the adjacent
        // divider's resize target. The existing 14-DIP scrollbar hit area stays.
        const float sbInset = dpi(app, quietScrollbars ? 6.0f : 4.0f);

        app.brush->SetColor(D2D1::ColorF(sbColorValue, sbColorValue, sbColorValue, sbAlpha));
        app.renderTarget->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(documentWidth - sbWidth - sbInset, sbY,
                                          documentWidth - sbInset, sbY + sbHeight),
                             quietScrollbars ? sbWidth / 2 : 3, quietScrollbars ? sbWidth / 2 : 3),
            app.brush);
        app.drawCalls++;

        // Find-match ticks along the track: the document's match silhouette
        // at a glance (overview-ruler pattern). Dense results thin out so a
        // one-letter query cannot flood the frame with fills.
        if (app.showSearch && !app.searchQuery.empty() &&
            !app.searchMatches.empty() && !app.editMode) {
            size_t step =
                std::max<size_t>(1, app.searchMatches.size() / 400);
            float tickLeft = documentWidth - dpi(app, 12.0f);
            float tickRight = documentWidth - dpi(app, 2.0f);
            auto tickY = [&](const App::SearchMatch& m, float& ty) {
                float docY;
                if (m.highlightRect.bottom > m.highlightRect.top) {
                    docY = m.highlightRect.top;
                } else if (!app.docText.empty()) {
                    docY = (float)m.startPos / (float)app.docText.size() *
                           scrollExtent;
                } else {
                    return false;
                }
                ty = trackTop + docY / scrollExtent * trackHeight;
                ty = std::min(ty, trackTop + trackHeight - dpi(app, 2.0f));
                return true;
            };
            app.brush->SetColor(D2D1::ColorF(1.0f, 0.82f, 0.0f, 0.55f));
            for (size_t i = 0; i < app.searchMatches.size(); i += step) {
                float ty;
                if (!tickY(app.searchMatches[i], ty)) continue;
                app.renderTarget->FillRectangle(
                    D2D1::RectF(tickLeft, ty, tickRight, ty + dpi(app, 2.0f)),
                    app.brush);
            }
            // The current match always gets its tick, stepping or not
            if (app.searchCurrentIndex >= 0 &&
                app.searchCurrentIndex < (int)app.searchMatches.size()) {
                float ty;
                if (tickY(app.searchMatches[app.searchCurrentIndex], ty)) {
                    app.brush->SetColor(D2D1::ColorF(1.0f, 0.6f, 0.0f, 0.95f));
                    app.renderTarget->FillRectangle(
                        D2D1::RectF(tickLeft, ty - dpi(app, 0.5f), tickRight,
                                    ty + dpi(app, 2.5f)),
                        app.brush);
                }
            }
            app.drawCalls++;
        }
    }

    // Draw horizontal scrollbar
    if (needsHScroll) {
        // The geometry is in window coordinates; this pass draws offset by
        // the viewport's left edge
        const ScrollbarGeometry hBar = documentScrollbarH(app);
        float sbWidth = hBar.thumbLength;
        float sbX = hBar.thumbStart - documentViewportX(app);

        float sbHeight = quietScrollbars ? dpi(app, 4.0f) :
            ((app.hScrollbarHovered || app.hScrollbarDragging) ? dpi(app, 10.0f) : dpi(app, 6.0f));
        float sbAlpha = quietScrollbars ? 0.32f :
            ((app.hScrollbarHovered || app.hScrollbarDragging) ? 0.5f : 0.3f);
        sbAlpha *= scrollbarOpacity;

        app.brush->SetColor(D2D1::ColorF(sbColorValue, sbColorValue, sbColorValue, sbAlpha));
        app.renderTarget->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(sbX, app.height - sbHeight - dpi(app, 4.0f),
                                          sbX + sbWidth, app.height - dpi(app, 4.0f)),
                             quietScrollbars ? sbHeight / 2 : 3, quietScrollbars ? sbHeight / 2 : 3),
            app.brush);
        app.drawCalls++;
    }

    // Draw selection highlights from the exact [selAnchor, selFocus) glyph
    // ranges. The copied text comes from the same range, so highlight and
    // clipboard always agree.
    if (!livePage && (app.selecting || app.hasSelection) && !app.textRects.empty() &&
        app.selAnchor != app.selFocus) {
        size_t selA = std::min(app.selAnchor, app.selFocus);
        size_t selB = std::max(app.selAnchor, app.selFocus);

        // Only the lines in view are asked for: measuring the whole of a
        // long selection for every frame made each one slower
        float viewTop = app.scrollY - 50.0f;
        float viewBottom = app.scrollY + app.height + 50.0f;
        std::vector<D2D1_RECT_F> bars;
        selectionHighlightRects(app, selA, selB, viewTop, viewBottom, bars);

        app.brush->SetColor(themeSelectionColor(app.theme, D2D1::ColorF(0.2f, 0.4f, 0.9f, 0.35f)));
        for (const auto& bar : bars) {
            if (bar.bottom < viewTop || bar.top > viewBottom) continue;
            app.renderTarget->FillRectangle(selectionBarOnScreen(bar, app.scrollX, app.scrollY),
                                            app.brush);
            app.drawCalls++;
        }
    }

    // Draw search match highlights (search live through visible textRects)
    if (!livePage && app.showSearch && !app.searchQuery.empty() && !app.textRects.empty() && !app.searchMatches.empty()) {
        // The marks on the lines in view, from the matches and the text
        // rects they lie on
        std::vector<SearchHighlight> visibleMatches;
        searchHighlightRects(app, app.scrollY - 50.0f, app.scrollY + app.height + 50.0f,
                             visibleMatches);

        // Draw all matches - orange if it's the current match, yellow otherwise
        for (const auto& vm : visibleMatches) {
            bool isCurrent = (app.searchCurrentIndex >= 0 &&
                              vm.matchIndex == (size_t)app.searchCurrentIndex);

            if (isCurrent) {
                app.brush->SetColor(D2D1::ColorF(1.0f, 0.6f, 0.0f, 0.5f));  // Orange
            } else {
                app.brush->SetColor(D2D1::ColorF(1.0f, 0.9f, 0.0f, 0.3f));  // Yellow
            }

            app.renderTarget->FillRectangle(
                D2D1::RectF(vm.rect.left - app.scrollX, vm.rect.top - app.scrollY,
                            vm.rect.right - app.scrollX, vm.rect.bottom - app.scrollY),
                app.brush);
            app.drawCalls++;
        }
    }

    if (!livePage) renderFrontmatterOverflow(app);
    if (!livePage) renderReferenceCard(app);
    if (!livePage) renderInspector(app);

    // Back to screen coordinates: notifications, stats, and overlays
    // (including the folder browser panel itself) are not shifted
    if (!app.editMode && documentViewportX(app) > 0.0f) {
        app.renderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
    }

    // Review annotations: text tint, marker rail, hover preview (#126)
    renderAnnotations(app);

    // Link peek popup (dwell over a local .md link)
    renderLinkPeek(app);

    if (app.showStats) {
        wchar_t stats[768];
        wchar_t statsLine1[256];
        wchar_t statsLine2[512];
        swprintf_s(statsLine1, _countof(statsLine1), tr(app, "stats.line1"),
            app.parseTimeUs,
            app.layoutTimeUs,
            app.drawCalls);
        swprintf_s(statsLine2, _countof(statsLine2), tr(app, "stats.line2"),
            app.metrics.totalStartupUs / 1000.0,
            app.metrics.windowInitUs / 1000.0,
            app.metrics.d2dInitUs / 1000.0,
            app.metrics.dwriteInitUs / 1000.0,
            app.metrics.fileLoadUs / 1000.0);
        swprintf_s(stats, _countof(stats), L"Tinta v%d.%d.%d  |  %ls\n%ls",
                   TINTA_VERSION_MAJOR, TINTA_VERSION_MINOR,
                   TINTA_VERSION_PATCH, statsLine1, statsLine2);

        float statsWidth = dpi(app, 600.0f);
        float statsHeight = dpi(app, 50.0f);

        app.brush->SetColor(D2D1::ColorF(0, 0, 0, 0.8f));
        app.renderTarget->FillRectangle(
            D2D1::RectF(app.width - statsWidth - dpi(app, 10.0f), app.height - statsHeight - dpi(app, 10.0f),
                       app.width - dpi(app, 10.0f), app.height - dpi(app, 10.0f)),
            app.brush);

        app.brush->SetColor(D2D1::ColorF(0.7f, 0.9f, 0.7f));
        app.renderTarget->DrawText(stats, (UINT32)wcslen(stats),
            app.statsFormat ? app.statsFormat : app.codeFormat,
            D2D1::RectF(app.width - statsWidth - dpi(app, 5.0f), app.height - statsHeight - dpi(app, 5.0f),
                       app.width - dpi(app, 15.0f), app.height - dpi(app, 15.0f)),
            app.brush);
    }

    // Render overlays (search overlay handled separately for edit mode)
    if (app.showSearch && !app.editMode) renderSearchOverlay(app);
    if (app.showFolderBrowser) renderFolderBrowser(app);
    else if (verticalTabsVisible(app)) renderVerticalTabs(app);
    // The Contents slot: the outline, or the search results (#246)
    if (app.showSearchPanel) renderSearchPanel(app);
    else if (app.showToc) renderToc(app);
    if (app.annotEditorOpen) renderAnnotationEditor(app);

    // Close edit mode split view clipping
    if (app.editMode) {
        D2D1_MATRIX_3X2_F identity = D2D1::Matrix3x2F::Identity();
        app.renderTarget->SetTransform(identity);
        app.renderTarget->PopAxisAlignedClip();

        // Quick-note empty state: Open button in the blank preview pane
        renderQuickNoteEmptyState(app);

        // Render search overlay in screen coordinates (over editor pane)
        if (app.showSearch) renderSearchOverlay(app);
    }

    renderChromeAndEnd(app);
}

// Everything above the page or the sheet: prompts, chips, the tab strip,
// overlays and dialogs, then the end of the frame
static void renderChromeAndEnd(App& app) {
    renderTouchHandles(app);
    // Middle-click autoscroll's mark, where the click fell (#331)
    renderAutoScrollMark(app);

    // The source's citation list under its caret, over the page beside it
    if (app.editMode) renderEditorCompletion(app);

    // Ctrl+G's go-to-line prompt, at the top of the pane it acts on (#276)
    renderGotoLinePrompt(app);

    // Signal chips: every notification, one bottom-right system (t13).
    // Drawn after the edit-mode clip pops and above the side panels, so
    // chips reach the corner in both modes and over a pinned Contents
    renderSignalChips(app);

    // Title-bar tab strip: the caption itself, above every panel
    renderTabStrip(app);

    // Edit-mode tool rail (design t8): covers the strip's left corner
    // and the old gutter column, so it draws above both. Every frame
    // calls it: one without the rail lets edit mode slide it in again.
    renderEditRail(app);
    if (app.editMode) {
        renderEditCtxMenu(app);
        renderEditorReadingButton(app);
        renderEditorWordCount(app);
        // Live's menu over the page's buttons and counts
        renderLiveMenu(app);
    }
    // A resting pointer's tab: full name and folder below the strip
    renderTabHoverCard(app);
    if (app.showThemeChooser) renderThemeChooser(app);
    if (app.showHelp) renderHelpOverlay(app);
    if (app.showSettings) renderSettingsOverlay(app);
    if (app.showLightbox) renderLightbox(app);
    if (app.showThemeEditor) renderThemeEditor(app);
    if (app.showShortcutEditor) renderShortcutEditor(app);

    renderTabSwitcher(app);
    renderTabMenu(app);
    if (app.showContextMenu) renderContextMenu(app);

    // Unsaved-changes dialog above it all (also entered from tab closes)
    if (app.confirmExitPending) renderConfirmExitDialog(app);
    if (app.createRefPending) renderCreateRefDialog(app);

    app.renderTarget->EndDraw();
}

// --- Update check ---
//
// Portable builds ask GitHub for the latest release tag at most once a
// day, on a worker thread that starts ten seconds after startup. Store
// installs update through the Store and skip all of this. The result
// surfaces as a small dismissable chip in the corner, never a dialog.

static bool isStorePackaged() {
    UINT32 length = 0;
    return GetCurrentPackageFullName(&length, nullptr) !=
           APPMODEL_ERROR_NO_PACKAGE;
}

static void updateCheckWorker(HWND hwnd) {
    std::string version;
    HINTERNET session = WinHttpOpen(
        L"tinta-update-check", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session) {
        HINTERNET connect = WinHttpConnect(session, L"api.github.com",
                                           INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (connect) {
            HINTERNET request = WinHttpOpenRequest(
                connect, L"GET", L"/repos/oipoistar/tinta/releases/latest",
                nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                WINHTTP_FLAG_SECURE);
            if (request) {
                if (WinHttpSendRequest(request,
                                       WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                       WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                    WinHttpReceiveResponse(request, nullptr)) {
                    std::string body;
                    DWORD avail = 0;
                    while (WinHttpQueryDataAvailable(request, &avail) &&
                           avail > 0 && body.size() < 262144) {
                        size_t at = body.size();
                        body.resize(at + avail);
                        DWORD got = 0;
                        if (!WinHttpReadData(request, &body[at], avail,
                                             &got) ||
                            got == 0) {
                            body.resize(at);
                            break;
                        }
                        body.resize(at + got);
                    }
                    size_t tag = body.find("\"tag_name\"");
                    if (tag != std::string::npos) {
                        size_t colon = body.find(':', tag);
                        size_t open = body.find('"', colon + 1);
                        size_t close = open == std::string::npos
                                           ? std::string::npos
                                           : body.find('"', open + 1);
                        if (close != std::string::npos && close > open + 1) {
                            version = body.substr(open + 1, close - open - 1);
                            if (!version.empty() && version[0] == 'v') {
                                version.erase(0, 1);
                            }
                        }
                    }
                }
                WinHttpCloseHandle(request);
            }
            WinHttpCloseHandle(connect);
        }
        WinHttpCloseHandle(session);
    }
    auto* result = new std::string(std::move(version));
    if (!PostMessageW(hwnd, WM_APP_UPDATE_CHECK, 0, (LPARAM)result)) {
        delete result;
    }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    App* app = g_app;

    // The first frame painted without Direct2D is for looking at. A key, a
    // click or a file handed over runs commands that expect Direct2D's
    // target, so the first of them brings it (#345): Ctrl+P did nothing
    // until the GPU was ready
    if (app && app->gdiFrame1Active && !app->renderTarget && gdiFrame1EndsOn(msg)) {
        if (promoteToD2D(*app)) InvalidateRect(hwnd, nullptr, FALSE);
    }

    // Middle-click autoscroll takes the pointer and every click while it
    // is on (#331)
    if (app && autoScrollMessage(*app, hwnd, msg, wParam, lParam)) return 0;

    switch (msg) {
        case WM_NCCALCSIZE: {
            // Reclaim the caption: the title bar becomes the tab strip.
            // DefWindowProc computes the resize borders, then the top edge
            // is restored so the client area reaches the top of the window.
            if (!wParam || !app || app->zenMode) break;
            NCCALCSIZE_PARAMS* params =
                reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
            RECT original = params->rgrc[0];
            DefWindowProcW(hwnd, WM_NCCALCSIZE, wParam, lParam);
            params->rgrc[0].top = original.top;
            if (IsZoomed(hwnd)) {
                params->rgrc[0].top += GetSystemMetrics(SM_CYSIZEFRAME) +
                                       GetSystemMetrics(SM_CXPADDEDBORDER);
            }
            return 0;
        }

        case WM_NCHITTEST: {
            if (!app || app->zenMode) break;
            LRESULT def = DefWindowProcW(hwnd, WM_NCHITTEST, wParam, lParam);
            if (def != HTCLIENT) return def;  // resize borders
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            float x = (float)pt.x, y = (float)pt.y;
            if (y >= chromeTopHeight(*app)) return HTCLIENT;
            if (!IsZoomed(hwnd) &&
                y < (float)GetSystemMetrics(SM_CYSIZEFRAME)) {
                return HTTOP;
            }
            // Print preview replaces the title strip, including its window
            // buttons. Only the resize borders above still belong to Windows (#355).
            if (app->showPrintPreview) return HTCLIENT;
            if (appMenuButtonAt(*app, x, y)) return HTCLIENT;
            int button = captionHitTest(*app, x, y);
            if (button == 1) return HTMINBUTTON;
            if (button == 2) return HTMAXBUTTON;  // Win11 snap flyout
            if (button == 3) return HTCLOSE;
            // The settings backdrop also owns clicks on empty caption space.
            if (app->showSettings) return HTCLIENT;
            for (const App::TabHit& hit : app->tabHits) {
                if (x >= hit.rect.left && x <= hit.rect.right &&
                    y >= hit.rect.top && y <= hit.rect.bottom) {
                    return HTCLIENT;  // tabs, +, chevron take normal clicks
                }
            }
            return HTCAPTION;  // empty strip drags the window
        }

        case WM_NCMOUSEMOVE: {
            if (!app || app->zenMode) break;
            POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            int hover = captionHitTest(*app, (float)pt.x, (float)pt.y);
            if (hover != app->captionButtonHover) {
                app->captionButtonHover = hover;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track = {sizeof(track), TME_NONCLIENT | TME_LEAVE,
                                     hwnd, 0};
            TrackMouseEvent(&track);
            break;
        }

        case WM_NCMOUSELEAVE:
            if (app && (app->captionButtonHover || app->captionButtonPressed)) {
                app->captionButtonHover = 0;
                app->captionButtonPressed = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;

        case WM_KILLFOCUS:
            if (app && app->showThemeChooser && app->quickThemeMenu) {
                closeThemeChooser(*app);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (app) app->touch.handles = TouchTarget::None;
            if (app) touchCancel(*app, hwnd);
            if (app) tabHoverCardDismiss(*app, hwnd);
            if (app) searchInputMouseUp(*app);
            if (app) cancelDocumentScrollbarDrag(*app, hwnd);
            if (app) panelScrollbarEnd(*app, hwnd, true);
            if (app) sidePanelResizeEnd(*app, hwnd, true);
            if (app && app->showContextMenu) {
                closeContextMenu(*app);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (app) liveCloseMenu(*app);
            if (app && sheetActive(*app)) sheetCloseTextMenu(*app);
            break;

        case WM_NCLBUTTONDOWN:
            if (app && app->showContextMenu) {
                closeContextMenu(*app);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (app) liveCloseMenu(*app);
            if (app && sheetActive(*app)) sheetCloseTextMenu(*app);
            if (app && !app->zenMode &&
                (wParam == HTMINBUTTON || wParam == HTMAXBUTTON ||
                 wParam == HTCLOSE)) {
                app->captionButtonPressed =
                    wParam == HTMINBUTTON ? 1 : wParam == HTMAXBUTTON ? 2 : 3;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;  // consume: no legacy button painting
            }
            break;

        case WM_NCLBUTTONUP:
            if (app && app->captionButtonPressed) {
                POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &pt);
                int released = captionHitTest(*app, (float)pt.x, (float)pt.y);
                int pressed = app->captionButtonPressed;
                app->captionButtonPressed = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
                if (released == pressed) {
                    if (pressed == 1) {
                        PostMessageW(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
                    } else if (pressed == 2) {
                        PostMessageW(hwnd, WM_SYSCOMMAND,
                                     IsZoomed(hwnd) ? SC_RESTORE : SC_MAXIMIZE,
                                     0);
                    } else {
                        PostMessageW(hwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
                    }
                }
                return 0;
            }
            break;

        case WM_NCRBUTTONUP:
            if (app && !app->zenMode && wParam == HTCAPTION) {
                POINT pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(hwnd, &pt);
                if (tabContextMenuIndexAt(*app, (float)pt.x, (float)pt.y) >= 0) {
                    handleContextMenu(*app, hwnd, lParam);
                    return 0;
                }
                HMENU menu = GetSystemMenu(hwnd, FALSE);
                if (menu) {
                    int cmd = TrackPopupMenu(
                        menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                        GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), 0, hwnd,
                        nullptr);
                    if (cmd) PostMessageW(hwnd, WM_SYSCOMMAND, cmd, 0);
                }
                return 0;
            }
            break;

        case WM_MBUTTONDOWN:
            if (app) tabHoverCardDismiss(*app, hwnd);
            if (app && app->renderTarget) {
                int mx = GET_X_LPARAM(lParam);
                int my = GET_Y_LPARAM(lParam);
                if ((float)my < chromeTopHeight(*app)) {
                    tabStripMouseDown(*app, hwnd, mx, my, true);
                    return 0;
                }
                // A sheet pans with the middle button held
                if (sheetMiddleDown(*app, hwnd, mx, my)) return 0;
                // The page and the editor's text scroll towards the pointer (#331)
                if (autoScrollStart(*app, hwnd, POINT{mx, my}, touchClockMs())) return 0;
            }
            break;

        case WM_MBUTTONUP:
            if (app && sheetMiddleUp(*app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam))) return 0;
            break;

        case WM_CLOSE:
            if (app && app->showThemeChooser) closeThemeChooser(*app);
            if (app) tableEditCommit(*app);
            if (app) sheetLeave(*app);
            // A print preview puts the editor aside: closed first, what
            // follows sees the edits it was opened over
            if (app && app->showPrintPreview) closePrintPreview(*app, hwnd);
            // "Close without asking" (#252): unsaved buffers stay behind as
            // drafts, offered back on the next launch, and the window closes
            if (app && app->closeKeepsDrafts) {
                draftsSweep(*app);
                app->confirmExitPending = false;
                app->pendingWindowClose = false;
                break;
            }
            // Unsaved buffers (active or parked in tabs) get the dialog
            // before the window may close; tabs stay open so the session
            // save still remembers them
            if (app && app->confirmExitPending) {
                app->pendingWindowClose = true;  // dialog is already asking
                // about leaving, even if it asked about a change on disk
                app->confirmExitExternal = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (app && windowCloseAsks(*app, hwnd)) return 0;
            break;

        case WM_COPYDATA:
            if (app) {
                COPYDATASTRUCT* data =
                    reinterpret_cast<COPYDATASTRUCT*>(lParam);
                if (data && tabReceiveCopyData(*app, hwnd, *data)) {
                    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                    SetForegroundWindow(hwnd);
                    return TRUE;
                }
            }
            break;

        case WM_SIZE:
            if (app && (app->dwriteFactory || app->d2dFactory || app->gdiFrame1Active)) {
                sidePanelResizeEnd(*app, hwnd, true);
                closeContextMenu(*app);  // its anchor belongs to the old viewport
                liveCloseMenu(*app);
                if (sheetActive(*app)) sheetCloseTextMenu(*app);
                // The preview's geometry is stale after a resize: restore
                // the document at the new size and close the overlay
                if (app->showPrintPreview) {
                    app->printSaved.width = LOWORD(lParam);
                    app->printSaved.height = HIWORD(lParam);
                    closePrintPreview(*app, hwnd);
                }
                const int newWidth = LOWORD(lParam);
                const int newHeight = HIWORD(lParam);
                const bool sizeChanged = (newWidth != app->width || newHeight != app->height);
                app->width = newWidth;
                app->height = newHeight;
                if (sizeChanged) app->clearEditorLineLayoutCache();
                // Resize the target in place: device resources (image and
                // diagram bitmaps) stay valid, unlike a full recreation.
                // During startup ShowWindow may send WM_SIZE before the first
                // render target is created; leave initial creation to WinMain.
                // After that a window without a target lost it (a driver
                // reset, a remote session coming back) and gets one here
                if (app->renderTarget
                        ? FAILED(app->renderTarget->Resize(D2D1::SizeU(app->width, app->height)))
                        : g_firstTargetMade) {
                    createRenderTarget(*app);
                }
                if (sizeChanged) app->layoutDirty = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_MOVE:
            // On another monitor the text takes that monitor's smoothing
            if (app && followMonitorText(*app)) InvalidateRect(hwnd, nullptr, FALSE);
            break;

        case WM_DISPLAYCHANGE:
            // A display joined, left or turned: the monitor's values anew
            if (app && followMonitorText(*app, true)) InvalidateRect(hwnd, nullptr, FALSE);
            break;

        case WM_SETTINGCHANGE:
            // Windows' text settings may be among what changed
            if (app && followMonitorText(*app, true)) InvalidateRect(hwnd, nullptr, FALSE);
            // Windows switched light/dark mode
            if (app && lParam && wcscmp((const wchar_t*)lParam, L"ImmersiveColorSet") == 0) {
                themesSetSystemDark(!systemPrefersLight());
                if (app->followSystemTheme) {
                    int want = autoThemeIndex(*app);
                    if (want != app->currentThemeIndex) {
                        applyTheme(*app, want);
                        persistThemeChoice(*app);
                    } else if (themeFollowsSystem(want)) {
                        applyTheme(*app, want);
                    }
                } else if (themeFollowsSystem(app->currentThemeIndex)) {
                    // A CSS theme with color-scheme: light dark turns too
                    applyTheme(*app, app->currentThemeIndex);
                }
            }
            return 0;

        case WM_DPICHANGED:
            if (app) {
                sidePanelResizeEnd(*app, hwnd, true);
                if (app->showPrintPreview) closePrintPreview(*app, hwnd);
                UINT dpi = HIWORD(wParam);
                app->contentScale = dpi / 96.0f;

                // Resize window to suggested new size
                RECT* newRect = (RECT*)lParam;
                SetWindowPos(hwnd, nullptr,
                    newRect->left, newRect->top,
                    newRect->right - newRect->left,
                    newRect->bottom - newRect->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);

                // Recreate text formats and render target for new DPI
                updateTextFormats(*app);
                if (app->gdiFrame1Active && !app->renderTarget) {
                    gdiFrame1Release(*app);
                }
                createRenderTarget(*app);
                g_firstTargetMade = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (app) render(*app, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEWHEEL:
            if (app) touchStopFling(*app, hwnd);
            if (app) handleMouseWheel(*app, hwnd, wParam, lParam);
            return 0;

        case WM_MOUSEHWHEEL:
            if (app) touchStopFling(*app, hwnd);
            if (app) handleMouseHWheel(*app, hwnd, wParam, lParam);
            return 0;

        case WM_MOUSEMOVE:
            // Pointer motion owns its own drag. A queued mouse hover must
            // not move a card or extend a selection under a stationary finger.
            if (app && app->touch.active) return 0;
            if (app) handleMouseMove(*app, hwnd, lParam);
            return 0;

        case WM_LBUTTONDOWN:
            if (app && !app->showContextMenu && !app->editCtxOpen && !liveMenuOpen(*app) &&
                !sheetActive(*app)) app->touch.handles = TouchTarget::None;
            if (app) touchStopFling(*app, hwnd);
            if (app) handleMouseDown(*app, hwnd, wParam, lParam);
            return 0;

        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERCAPTURECHANGED:
            // A finger pans, taps and holds here (#286); the pen, and the
            // touches left to them, go on to Windows' mouse emulation
            if (app && handlePointerMessage(*app, hwnd, msg, wParam, lParam)) return 0;
            break;

        case WM_LBUTTONUP:
            if (app) handleMouseUp(*app, hwnd, wParam, lParam);
            return 0;

        case WM_ENTERSIZEMOVE:
            if (app) {
                app->windowMoveTracking = true;
                GetWindowRect(hwnd, &app->windowMoveStartRect);
            }
            break;

        case WM_EXITSIZEMOVE:
            // A finished native window MOVE may be a drop onto another
            // Tinta window's strip; resizes land here too, so only a
            // changed position with an unchanged size qualifies
            if (app && app->windowMoveTracking) {
                app->windowMoveTracking = false;
                RECT now;
                const RECT& was = app->windowMoveStartRect;
                if (GetWindowRect(hwnd, &now) &&
                    (now.left != was.left || now.top != was.top) &&
                    now.right - now.left == was.right - was.left &&
                    now.bottom - now.top == was.bottom - was.top) {
                    tabWindowDropMerge(*app, hwnd);
                }
            }
            break;

        case WM_CAPTURECHANGED:
            if (app && (HWND)lParam != hwnd) cancelAppMenuPress(*app, hwnd);
            if (app && (HWND)lParam != hwnd) tableEditMouseUp(*app);
            if (app && (HWND)lParam != hwnd) searchInputMouseUp(*app);
            if (app && (HWND)lParam != hwnd && app->frontmatterDrag >= 0) {
                app->frontmatterDrag = app->frontmatterDrop = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (app && (HWND)lParam != hwnd) cancelDocumentScrollbarDrag(*app, hwnd);
            if (app && (HWND)lParam != hwnd) panelScrollbarEnd(*app, hwnd, true);
            if (app && (HWND)lParam != hwnd) sidePanelResizeEnd(*app, hwnd, true);
            if (app && (HWND)lParam != hwnd) editorTextDragCancel(*app, hwnd);
            if (app && (HWND)lParam != hwnd) sheetCaptureLost(*app, hwnd);
            if (app && (HWND)lParam != hwnd) liveCaptureLost(*app);
            // Losing capture mid tab-drag (Alt+Tab, a popup stealing the
            // mouse) aborts the drag instead of leaving a stray ghost
            if (app && app->tabDragIndex >= 0 && (HWND)lParam != hwnd) {
                tabDragCancel(*app, hwnd);
            }
            return 0;

        case WM_CANCELMODE:
            if (app) touchCancel(*app, hwnd);
            if (app) cancelAppMenuPress(*app, hwnd);
            if (app) tableEditMouseUp(*app);
            if (app) searchInputMouseUp(*app);
            if (app && app->frontmatterDrag >= 0) {
                app->frontmatterDrag = app->frontmatterDrop = -1;
                if (GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (app) cancelDocumentScrollbarDrag(*app, hwnd);
            if (app) panelScrollbarEnd(*app, hwnd, true);
            if (app) sidePanelResizeEnd(*app, hwnd, true);
            if (app) editorTextDragCancel(*app, hwnd);
            if (app) sheetCaptureLost(*app, hwnd);
            if (app) liveCaptureLost(*app);
            break;

        case WM_MOUSELEAVE:
            if (app && GetCapture() != hwnd) {
                if (app->showThemeChooser) restoreThemePreview(*app);
                app->mouseX = app->mouseY = -1;
                app->scrollbarHovered = app->hScrollbarHovered = false;
                // The Read button fades out and the seam hairline dims (#245)
                editorReadingButtonHover(*app, -1.0f, -1.0f);
                app->editSeamHover = false;
                app->hoveredFold = -1;  // the heading's fold arrow (#316)
                // Off the tab strip too: its hover and hover card (#246)
                tabHoverCardLeave(*app, hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_SETCURSOR:
            if (app && LOWORD(lParam) == HTCLIENT) {
                // We handle cursor in WM_MOUSEMOVE
                return TRUE;
            }
            break;

        case WM_KEYDOWN:
            if (app && app->touch.active && wParam == VK_ESCAPE) {
                touchCancel(*app, hwnd);
                return 1;
            }
            if (app) app->touch.compactMenu = false;
            if (app && !app->touch.active) app->touch.handles = TouchTarget::None;
            if (app) touchStopFling(*app, hwnd);
            if (app) return handleKeyDown(*app, hwnd, wParam) ? 1 : 0;
            return 0;

        case WM_KEYUP:
            if (app) sheetKeyUp(*app, hwnd, wParam);
            // Live took the menu key on its way down: no second request for the menu
            if (app && wParam == VK_APPS && editorLiveOn(*app)) return 0;
            break;

        case WM_XBUTTONUP:
            // Mouse side buttons walk back/forward across link jumps
            if (app) {
                if (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) {
                    navigateBack(*app, hwnd);
                } else if (GET_XBUTTON_WPARAM(wParam) == XBUTTON2) {
                    navigateForward(*app, hwnd);
                }
            }
            return TRUE;

        case WM_SYSKEYDOWN:
            if (app) tabHoverCardDismiss(*app, hwnd);
            // A fresh Alt press (not its autorepeat) starts a new gesture
            if (app && wParam == VK_MENU && !(lParam & (1 << 30))) {
                app->altClickGuard = false;
            }
            if (app && wParam == VK_F10) {
                handleKeyDown(*app, hwnd, wParam);
                return 0;
            }
            // Alt+Up / Alt+Down move the editor's lines (#251)
            if (app && editorAltArrowKey(*app, hwnd, wParam)) return 0;
            // Alt+Left / Alt+Right mirror the mouse side buttons
            if (app && (lParam & (1 << 29)) &&
                !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_SHIFT) & 0x8000) &&
                (wParam == VK_LEFT || wParam == VK_RIGHT)) {
                if (wParam == VK_LEFT) navigateBack(*app, hwnd);
                else navigateForward(*app, hwnd);
                return 0;
            }
            break;

        case WM_CHAR:
            if (app) handleCharInput(*app, hwnd, wParam);
            return 0;

        case WM_SYSCOMMAND:
            // Releasing Alt after an Alt+click (#251) is not a menu request
            if (app && (wParam & 0xFFF0) == SC_KEYMENU && lParam == 0 && app->altClickGuard) {
                app->altClickGuard = false;
                return 0;
            }
            break;

        case WM_IME_STARTCOMPOSITION:
        case WM_IME_COMPOSITION:
            // Anchor the IME composition/candidate window at the caret in
            // edit mode, then let DefWindowProc run default IME handling
            if (app) editorPositionImeWindow(*app, hwnd);
            break;

        case WM_DROPFILES:
            if (app) handleDropFiles(*app, hwnd, wParam);
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_SIDE_PANEL_SCROLLBARS && app) {
                InvalidateRect(hwnd, nullptr, FALSE);
                if (app->editMode || app->showPrintPreview || (!contentsSlotOpen(*app) && !browserSlotOpen(*app))) {
                    KillTimer(hwnd, TIMER_SIDE_PANEL_SCROLLBARS);
                    app->panelScrollbarTimerActive = false;
                }
            }
            if (wParam == TIMER_LINK_PEEK && app) handleLinkPeekTimer(*app, hwnd);
            if (wParam == sheetui::SHEET_TIMER_ID && app) sheetTimer(*app, hwnd);
            if (wParam == TIMER_TAB_HOVER_CARD && app) handleTabHoverCardTimer(*app, hwnd);
            if (wParam == TIMER_FILE_WATCH && app) handleFileWatchTimer(*app, hwnd);
            if (wParam == 2 && app) editorReparse(*app); // TIMER_EDITOR_REPARSE
            if (wParam == TIMER_CURSOR_BLINK && app) {
                app->cursorBlinkOn = !app->cursorBlinkOn;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (wParam == TIMER_NOTIFICATION && app) {
                // Only draining chips and the Read button's fade need
                // repaints; prompts are static until answered
                bool fading = signalsNeedTicks(*app) ||
                              editorReadingButtonNeedsTicks(*app);
                if (fading) {
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    KillTimer(hwnd, TIMER_NOTIFICATION);
                }
            }
            if (wParam == TIMER_FOLDER_SEARCH && app) {
                KillTimer(hwnd, TIMER_FOLDER_SEARCH);
                startFolderSearchScan(*app);
            }
            if (wParam == TIMER_UPDATE_CHECK && app) {
                KillTimer(hwnd, TIMER_UPDATE_CHECK);
                if (beginUpdateCheck(*app)) std::thread(updateCheckWorker, hwnd).detach();
            }
            if (wParam == TIMER_DRAFT_SAVE && app) {
                draftsSweep(*app);
            }
            if (wParam == TIMER_SELECT_SCROLL && app) {
                handleSelectScrollTimer(*app, hwnd);
            }
            if (wParam == TIMER_TOUCH_HOLD && app) touchHold(*app, hwnd);
            if (wParam == TIMER_TOUCH_SELECTION && app) touchSelectionScroll(*app, hwnd);
            if (wParam == TIMER_TOUCH_FLING && app) touchFlingStep(*app, hwnd, touchClockMs());
            if (wParam == TIMER_EDITOR_DRAG_SCROLL && app) editorTextDragScroll(*app, hwnd);
            if (wParam == TIMER_IMAGE_REFLOW && app) {
                // One relayout for however many images arrived since armed
                KillTimer(hwnd, TIMER_IMAGE_REFLOW);
                refreshFolderPreview(*app);
                app->layoutDirty = true;
                // Notes on a sheet that show the new image draw again
                sheetImagesArrived(*app);
                // The open print preview draws its own cached pages: lay
                // them out again so the diagram appears and paginates as
                // it will print
                printPreviewRefresh(*app);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (wParam == TIMER_ZOOM_APPLY && app) {
                if (app->zoomFactor != app->appliedZoomFactor) {
                    // More zoom ticks arrived since the last apply
                    updateTextFormats(*app);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else {
                    KillTimer(hwnd, TIMER_ZOOM_APPLY);
                    app->zoomApplyPending = false;
                }
            }
            return 0;

        case WM_APP_IMAGE_READY:
            // A background image download finished: swap it into the cache
            // and reflow (handler takes ownership of the result)
            if (app) completeAsyncImage(*app, (void*)lParam);
            else discardAsyncImage((void*)lParam);
            return 0;

        case WM_APP_PLANTUML_READY:
            // A PlantUML render finished on the worker thread. Adoption is
            // owner-thread only: drainFinished() is the sole cache mutation
            // point. Work-dir cleanup belongs to the queue (LRU eviction and
            // shutdown) - nothing is deleted here; the wParam key is only a
            // hint, the reflow re-reads the cache.
            if (app && app->plantumlQueue) {
                app->plantumlQueue->drainFinished();
                // Same coalesced reflow discipline as completeAsyncImage:
                // the TIMER handler marks the layout dirty once for however
                // many completions arrived since it was armed.
                if (app->hwnd) {
                    SetTimer(app->hwnd, TIMER_IMAGE_REFLOW, 60, nullptr);
                }
            }
            return 0;

        case WM_CONTEXTMENU:
            if (app) tabHoverCardDismiss(*app, hwnd);
            if (app) handleContextMenu(*app, hwnd, lParam);
            return 0;

        case WM_APP_FOLDER_SEARCH:
            // Folder search worker finished (handler takes ownership)
            if (app) completeFolderSearch(*app, (void*)lParam);
            return 0;

        case WM_APP_UPDATE_CHECK: {
            // Always release the worker's result, even if checks were turned off.
            auto* version = (std::string*)lParam;
            if (app && version) finishUpdateCheck(*app, *version);
            delete version;
            return 0;
        }

        case WM_APP_ZOTERO:
            // Zotero's picker answered the Cite button (the handler deletes it)
            if (app) editorCiteAnswer(*app, hwnd, wParam, lParam);
            else delete (zotero::Answer*)lParam;
            return 0;

        case WM_APP_PANDOC_DONE:
            if (app) {
                app->pandocRunning = false;
                if (wParam) {
                    signalPushKey(*app, SIG_SUCCESS, SIGI_CHECK,
                                  "toast.pandoc_ok");
                } else {
                    signalPushKey(*app, SIG_ERROR, SIGI_WARNING,
                                  "toast.pandoc_fail");
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_APP_GPU_READY:
            // Driver is warm: swap the startup GDI/software path for a
            // hardware Direct2D target. The recreated target's own device keeps
            // the driver initialized, so the warm-up device can go.
            if (app) {
                const bool hwReady = (wParam != 0);
                if (hwReady && !app->useHardwareRT) {
                    app->useHardwareRT = true;
                    gdiFrame1Release(*app);
                    createRenderTarget(*app);
                    g_firstTargetMade = true;
                    app->layoutDirty = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (!hwReady && !app->renderTarget) {
                    // Hardware D3D11 unavailable: promote GDI Frame 1 to software D2D
                    promoteToD2D(*app);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            if (g_warmupDevice) {
                g_warmupDevice->Release();
                g_warmupDevice = nullptr;
            }
            return 0;

        case WM_APP_LAYOUT_CHUNK:
            // Continue an incomplete document layout in ~10ms slices, yielding
            // to input between slices
            if (app && !app->layoutDirty && !app->layoutComplete) {
                bool done = layoutDocumentContinue(*app, 10000);
                InvalidateRect(hwnd, nullptr, FALSE);  // scrollbar grows as layout fills in
                if (!done) PostMessage(hwnd, WM_APP_LAYOUT_CHUNK, 0, 0);
            }
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_FILE_WATCH);
            KillTimer(hwnd, 2); // TIMER_EDITOR_REPARSE
            KillTimer(hwnd, TIMER_CURSOR_BLINK);
            KillTimer(hwnd, TIMER_NOTIFICATION);
            KillTimer(hwnd, TIMER_ZOOM_APPLY);
            KillTimer(hwnd, TIMER_DRAFT_SAVE);
            // Join the PlantUML worker and delete every unadopted work dir
            // before the window goes away; later messages see a shut-down
            // queue (not a null one) and become no-ops.
            if (app && app->plantumlQueue) app->plantumlQueue->shutdown();
            // A graceful close resolved every dirty buffer through the
            // unsaved-changes flow; leftover drafts would resurrect
            // content the user already decided about. With "Close without
            // asking" the drafts are the decision (#252): they stay.
            if (app && !app->closeKeepsDrafts) draftsDeleteAll(*app);
            {
                // Load existing settings to preserve values like hasAskedFileAssociation
                Settings settings = loadSettings();
                settingsTakeThemes(settings, *app);
                settings.zoomFactor = app->zoomFactor;
                settings.editorShowPreview = app->editorShowPreview;
                settings.editorWordWrap = app->editorWordWrap;
                // Hint sessions only count up: another window may have
                // used some since this one started (#245)
                settings.editHintsShown =
                    std::max(settings.editHintsShown, app->editHintsShown);
                settings.editorAssists = app->editorAssists;
                settings.editorHighlight = app->editorHighlight;
                // showWordCount, closeKeepsDrafts, timestampFormat and
                // printMarginMm persist when changed and stay as on disk
                // here, like openInTabs below
                settings.followSystemTheme = app->followSystemTheme;
                // checkUpdates is saved at toggle time. Preserve a change
                // made in a different window while this one was open.
                settings.lastUpdateCheck = app->updateLastCheck;
                settings.dismissedUpdate = app->updateDismissedVersion;
                settings.folderSearchEnabled = app->folderSearchEnabled;
                settings.tabSearchEnabled = app->tabSearchEnabled;
                settings.browserFocusPath = app->browserFocusPath;
                // openInTabs persists at toggle time (persistOpenInTabs)
                // and is preserved from disk here: a window opened before
                // the toggle must not write its stale value back at exit
                // Remember the open tab set for the next launch (untitled
                // quick-note buffers have no path to restore). Satellite
                // windows never own the session: they re-read the owner's
                // stored session so their full-file save cannot clobber a
                // newer one with launch-time data.
                // With "Reopen tabs from last time" off (#323) only the
                // pinned tabs are written.
                if (app->sessionOwner) {
                    sessionKeep(settings, *app);
                } else {
                    Settings onDisk = loadSettings();
                    settings.sessionTabs = onDisk.sessionTabs;
                    settings.sessionActive = onDisk.sessionActive;
                    settings.sessionPinned = onDisk.sessionPinned;
                }
                settings.readingWidthPct = app->readingWidthPct;
                settings.zenWidthPct = app->zenWidthPct;
                settings.readerLines = app->readerLines;
                settings.verticalTabs = app->verticalTabs;
                settings.headingRules = app->headingRules;
                settings.wrapCode = app->wrapCode;
                settings.searchNamesOnly = app->searchNamesOnly;
                settings.escapeToExit = app->escapeToExit;
                settings.strictLineBreaks = app->strictLineBreaks;
                settings.middleClickScroll = app->middleClickScroll;
                settings.foldSections = app->foldSections;
                settings.foldOnOpen = app->foldOnOpen;
                settings.tocOnLeft = app->tocOnLeft;
                settings.tocPinned = app->tocPinned;
                settings.browserPinned = app->browserPinned;
                settings.language = app->languageSetting >= 0
                    ? languageIdAt(app->languageSetting) : "auto";
                settings.keyProfile = app->keyProfile;
                settings.keyOverrides = app->keyOverrides;
                if (!app->currentFile.empty()) {
                    rememberReadingPosition(settings, app->currentFile,
                                            readingPlace(*app), app->zoomFactor);
                }

                // Get window placement for position/size/maximized state
                WINDOWPLACEMENT wp = {};
                wp.length = sizeof(wp);
                if (GetWindowPlacement(hwnd, &wp)) {
                    settings.windowMaximized = (wp.showCmd == SW_SHOWMAXIMIZED);
                    // Save the restored (non-maximized) position
                    settings.windowX = wp.rcNormalPosition.left;
                    settings.windowY = wp.rcNormalPosition.top;
                    settings.windowWidth = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
                    settings.windowHeight = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
                }

                saveSettings(settings);
            }
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// The bare-launch tutorial moved to startpage.cpp: failed loads fall
// back to the start page, which keeps the sample behind a Learn card

// Last-chance handler: writes %LOCALAPPDATA%\Tinta\crash.dmp so crash
// reports from the field carry a usable stack
static LONG WINAPI writeCrashDump(EXCEPTION_POINTERS* exceptionInfo) {
    wchar_t path[MAX_PATH];
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return EXCEPTION_CONTINUE_SEARCH;
    std::wstring dir = std::wstring(path) + L"\\Tinta";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring file = dir + L"\\crash.dmp";
    HANDLE dump = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (dump != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION info;
        info.ThreadId = GetCurrentThreadId();
        info.ExceptionPointers = exceptionInfo;
        info.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump,
                          MiniDumpWithIndirectlyReferencedMemory, &info,
                          nullptr, nullptr);
        CloseHandle(dump);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    SetUnhandledExceptionFilter(writeCrashDump);
    // Enable per-monitor DPI V2 awareness
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    auto startupStart = Clock::now();

    // Parse command line first so a second-instance plain file launch can hand
    // off via WM_COPYDATA immediately without initializing App, themes, i18n,
    // full settings, or Direct2D/WARP.
    std::string inputFile;
    bool lightMode = false;
    bool showStatsArg = false;
    bool forceTabStripArg = false;
    bool forceRegister = false;
    bool cascadeWindow = false;   // offset from the saved position (new-file windows)
    bool readOnly = false;
    bool startInEditMode = false; // open straight into the editor
    bool quickNote = false;       // Ctrl+N: untitled buffer, no backing file
    std::wstring printPagesDir;   // debug: render print pages as PNGs and exit
    std::wstring exportHtmlPath;  // debug: write the HTML export and exit
    std::wstring exportDocxPath;  // debug: write the DOCX export and exit
    std::wstring exportPdfPath;   // debug: write the PDF export and exit
    int posX = 0, posY = 0;       // --pos: spawn position (tab drag-out)
    bool hasPos = false;

    const std::vector<std::wstring> argv = splitCommandLine(GetCommandLineW());
    const int argc = (int)argv.size();
    for (int i = 1; i < argc; i++) {
        const std::wstring& arg = argv[i];
        if (arg == L"-l" || arg == L"--light") {
            lightMode = true;
        } else if (arg == L"-s" || arg == L"--stats") {
            showStatsArg = true;
        } else if (arg == L"/register" || arg == L"--register") {
            forceRegister = true;
        } else if (arg == L"--cascade") {
            cascadeWindow = true;
        } else if (arg == L"--tabbed") {
            // Drag-out satellites keep the tab row even with one tab
            forceTabStripArg = true;
        } else if (arg == L"--read-only" || arg == L"--readonly") {
            readOnly = true;
        } else if (arg == L"--edit") {
            startInEditMode = true;
        } else if (arg == L"--new") {
            quickNote = true;
        } else if (arg == L"--printpages" && i + 1 < argc) {
            printPagesDir = argv[++i];
        } else if (arg == L"--exporthtml" && i + 1 < argc) {
            exportHtmlPath = argv[++i];
        } else if (arg == L"--exportdocx" && i + 1 < argc) {
            exportDocxPath = argv[++i];
        } else if (arg == L"--exportpdf" && i + 1 < argc) {
            exportPdfPath = argv[++i];
        } else if (arg == L"--pos" && i + 2 < argc) {
            // Drag-out spawn: place the new window at the drop point
            posX = _wtoi(argv[++i].c_str());
            posY = _wtoi(argv[++i].c_str());
            hasPos = true;
        } else if (arg.empty() || (arg[0] != L'-' && arg[0] != L'/')) {
            int len = WideCharToMultiByte(CP_UTF8, 0, arg.c_str(), -1, nullptr, 0, nullptr, nullptr);
            inputFile.clear();
            if (len > 1) {
                inputFile.resize(len - 1);
                WideCharToMultiByte(CP_UTF8, 0, arg.c_str(), -1, &inputFile[0], len, nullptr, nullptr);
            }
        }
    }

    // A viewing window neither joins nor receives tabs from an editable
    // window. The flag wins over --edit/--new in either order (#346).
    if (readOnly) startInEditMode = quickNote = false;

    // Fast single-instance handoff: a plain file launch joins the existing
    // window as a new tab (Win11 Notepad model) in ~2-3 ms before any
    // theme/i18n/Direct2D setup runs.
    HWND existingWindow = readOnly ? nullptr : FindWindowW(L"Tinta", nullptr);
    if (existingWindow && !inputFile.empty() && !quickNote && !cascadeWindow &&
        !forceRegister && printPagesDir.empty() && exportHtmlPath.empty() &&
        exportDocxPath.empty() && exportPdfPath.empty() &&
        fastReadOpenInTabs()) {
        std::wstring full = absoluteFilePath(inputFile);
        if (!full.empty()) inputFile = toUtf8(full);
        COPYDATASTRUCT data;
        data.dwData = 1;
        data.cbData = (DWORD)inputFile.size() + 1;
        data.lpData = (void*)inputFile.c_str();
        SendMessageW(existingWindow, WM_COPYDATA, 0, (LPARAM)&data);
        if (IsIconic(existingWindow)) ShowWindow(existingWindow, SW_RESTORE);
        SetForegroundWindow(existingWindow);
        return 0;
    }

    SoftwareRenderWarmup softwareWarmup;
    // The software renderer is warmed up beside everything that follows, for
    // every launch that owns a window. A first frame painted without
    // Direct2D does not wait for it. One that needs Direct2D after all (a
    // picture, a diagram, an emoji in view) finds it ready, as it did before
    // there was another painter: started only once the file was read, it made
    // such a file open 10 to 14 ms later than v4.1.4 did (#345)
    if (!forceRegister) softwareWarmup.start();

    // Skip compiling Midnight CSS in App's constructor; the real startup theme
    // is selected from savedSettings immediately below.
    App app{App::SkipDefaultTheme{}};
    app.readOnly = readOnly;
    app.showStats = showStatsArg;
    app.forceTabStrip = forceTabStripArg;
    auto t0 = startupStart;
    g_app = &app;

    // Load saved settings first so we can defer scanning custom user themes
    // when the active theme is one of the built-ins, and decide whether Frame 1
    // can paint via DirectWrite-to-GDI DIB (skipping d2d1.dll and WARP).
    Settings savedSettings = loadSettings();

    const bool needsD2DFrame1 = forceRegister || quickNote || startInEditMode ||
        showStatsArg || forceTabStripArg ||
        savedSettings.openMode != OPEN_READING ||
        savedSettings.tocPinned || savedSettings.browserPinned ||
        !printPagesDir.empty() || !exportHtmlPath.empty() ||
        !exportDocxPath.empty() || !exportPdfPath.empty() ||
        (!inputFile.empty() && (isMermaidDocumentPath(inputFile) ||
                                isPlantUmlDocumentPath(inputFile) ||
                                isSheetPath(inputFile))) ||
        (inputFile.empty() && !cascadeWindow && savedSettings.openInTabs &&
         savedSettings.sessionTabs.size() > 1);
    app.deferD2DInit = !needsD2DFrame1;

    // A choice that is not certainly a built-in theme (themeChoiceIsBuiltin)
    // has the user's themes loaded before one is chosen
    auto isBuiltinThemeChoice = [](const std::string& name, int idx) {
        return themeChoiceIsBuiltin(name, idx);
    };
    const bool needsCustomThemesEarly = forceRegister ||
        !isBuiltinThemeChoice(savedSettings.themeName, savedSettings.themeIndex) ||
        (savedSettings.followSystemTheme &&
         (!isBuiltinThemeChoice(savedSettings.lightThemeName, savedSettings.lightThemeIndex) ||
          !isBuiltinThemeChoice(savedSettings.darkThemeName, savedSettings.darkThemeIndex)));
    if (needsCustomThemesEarly) {
        loadCustomThemes();
    }
    loadLanguageOverrides();

    app.followSystemTheme = savedSettings.followSystemTheme;

    // Update check state (the timer arms after the window exists)
    app.updatesManagedByStore = isStorePackaged();
    app.updateCheckEnabled = savedSettings.checkUpdates;
    app.updateLastCheck = savedSettings.lastUpdateCheck;
    app.updateDismissedVersion = savedSettings.dismissedUpdate;
    // By name, wherever the themes stand in the list now
    int chosenTheme = 0;
    settingsGiveThemes(savedSettings, chosenTheme, app.lightThemeIndex, app.darkThemeIndex);
    app.folderSearchEnabled = savedSettings.folderSearchEnabled;
    app.tabSearchEnabled = savedSettings.tabSearchEnabled;
    app.browserFocusPath = savedSettings.browserFocusPath;
    app.openInTabs = savedSettings.openInTabs;
    app.reopenTabs = savedSettings.reopenTabs;
    app.keepDeletedTabs = savedSettings.keepDeletedTabs;
    // The title bar's pin as last pressed (#312); applied once the window shows
    app.alwaysOnTop = savedSettings.alwaysOnTop;
    // Persisted when toggled and kept as on disk at exit, like openInTabs
    app.showNotifications = savedSettings.showNotifications;
    app.editorAssists = savedSettings.editorAssists;
    app.editorHighlight = savedSettings.editorHighlight;
    app.editorLive = savedSettings.editorLive;
    app.editorLiveAnim = app.editorLive ? 1.0f : 0.0f;
    app.showWordCount = savedSettings.showWordCount;
    app.printMarginMm = savedSettings.printMarginMm;
    app.closeKeepsDrafts = savedSettings.closeKeepsDrafts;
    app.timestampFormat = savedSettings.timestampFormat;
    app.frontmatter = savedSettings.frontmatter;
    app.pandocUserPath = toWide(savedSettings.pandocPath);
    app.plantumlUserPath = toWide(savedSettings.plantumlPath);
    app.mathFont = toWide(savedSettings.mathFont);
    app.cjkFont = toWide(savedSettings.cjkFont);
    app.uiFont = toWide(savedSettings.uiFont);
    themesSetSystemDark(!systemPrefersLight());
    int startTheme = app.followSystemTheme ? autoThemeIndex(app) : chosenTheme;
    app.currentThemeIndex = startTheme;
    if (startTheme >= themeCount()) startTheme = 0;
    app.currentThemeIndex = startTheme;
    app.theme = themeAt(startTheme);
    app.darkMode = app.theme.isDark;
    app.zoomFactor = savedSettings.zoomFactor;
    app.editorShowPreview = savedSettings.editorShowPreview;
    app.editorWordWrap = savedSettings.editorWordWrap;
    app.editHintsShown = savedSettings.editHintsShown;
    app.readingWidthPct = savedSettings.readingWidthPct;
    app.zenWidthPct = savedSettings.zenWidthPct;
    app.readerLines = savedSettings.readerLines;
    app.verticalTabs = savedSettings.verticalTabs;
    app.headingRules = savedSettings.headingRules;
    app.wrapCode = savedSettings.wrapCode;
    app.searchNamesOnly = savedSettings.searchNamesOnly;
    app.escapeToExit = savedSettings.escapeToExit;
    app.strictLineBreaks = savedSettings.strictLineBreaks;
    app.middleClickScroll = savedSettings.middleClickScroll;
    app.foldSections = savedSettings.foldSections;
    app.foldOnOpen = savedSettings.foldOnOpen;
    app.openMode = savedSettings.openMode;
    app.tocOnLeft = savedSettings.tocOnLeft;
    app.tocPinned = savedSettings.tocPinned;
    app.browserPinned = savedSettings.browserPinned;
    app.tocWidth = savedSettings.tocWidth;
    app.browserWidth = savedSettings.browserWidth;
    app.languageSetting = savedSettings.language == "auto"
        ? -1 : languageIndexById(savedSettings.language);
    app.currentLanguageIndex = app.languageSetting >= 0
        ? app.languageSetting : detectSystemLanguage();
    app.keyOverrides = savedSettings.keyOverrides;
    applyKeymap(app, savedSettings);

    // Relative paths resolve against the launch folder, then the process
    // leaves it: Explorer starts Tinta inside the document's folder, and
    // Windows will not delete or rename a folder that a running process
    // works in (#253). Save launchDir cheaply so syntax.md is only resolved
    // when the bare-launch fallback branch actually runs.
    wchar_t launchDirBuf[MAX_PATH]{};
    DWORD launchDirLen = GetCurrentDirectoryW(MAX_PATH, launchDirBuf);
    const std::wstring launchDir = (launchDirLen > 0 && launchDirLen < MAX_PATH)
        ? std::wstring(launchDirBuf, launchDirLen) : std::wstring();
    auto resolveArgument = [](const std::wstring& path) {
        std::wstring full = path.empty() ? std::wstring() : absoluteFilePath(toUtf8(path));
        return full.empty() ? path : full;
    };
    if (!inputFile.empty()) inputFile = toUtf8(resolveArgument(toWide(inputFile)));
    if (!printPagesDir.empty()) printPagesDir = resolveArgument(printPagesDir);
    if (!exportHtmlPath.empty()) exportHtmlPath = resolveArgument(exportHtmlPath);
    if (!exportDocxPath.empty()) exportDocxPath = resolveArgument(exportDocxPath);
    if (!exportPdfPath.empty()) exportPdfPath = resolveArgument(exportPdfPath);
    parkWorkingDirectory();

    // Apply per-document saved zoom before creating text formats so we never
    // build ~38 IDWriteTextFormat objects twice when a document has custom zoom.
    if (!startInEditMode && !inputFile.empty()) {
        float docZoom = findReadingZoom(savedSettings, inputFile);
        if (docZoom > 0.0f && fabsf(docZoom - app.zoomFactor) > 0.01f) {
            app.zoomFactor = docZoom;
        }
    }

    // Handle /register command
    if (forceRegister) {
        if (registerFileAssociation()) {
            MessageBoxW(nullptr,
                       tr(app, "fileassoc.done_body"),
                       tr(app, "fileassoc.done_title"),
                       MB_OK | MB_ICONINFORMATION);
            openDefaultAppsSettings();
        } else {
            MessageBoxW(nullptr, tr(app, "fileassoc.register_failed_body"),
                       tr(app, "error.title"), MB_OK | MB_ICONWARNING);
        }
        return 0;  // Exit after registering
    }

    // Ask about file association on first run
    askAndRegisterFileAssociation(savedSettings);

    if (lightMode) {
        app.currentThemeIndex = 0;  // Paper (first light theme)
        app.theme = THEMES[0];
        app.darkMode = false;
    }

    // Create window with saved position/size
    t0 = Clock::now();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, L"IDI_ICON1");
    wc.hIconSm = LoadIconW(hInstance, L"IDI_ICON1");
    wc.lpszClassName = readOnly ? L"TintaReadOnly" : L"Tinta";
    RegisterClassExW(&wc);

    // Validate the saved window position against the monitors that exist
    // NOW — a position saved on a since-disconnected screen (docked laptop,
    // unplugged external monitor) would otherwise restore off-screen (#25)
    int windowX = savedSettings.windowX;
    int windowY = savedSettings.windowY;
    if (windowX != CW_USEDEFAULT && windowY != CW_USEDEFAULT) {
        RECT saved = { windowX, windowY,
                       windowX + savedSettings.windowWidth,
                       windowY + savedSettings.windowHeight };
        HMONITOR monitor = MonitorFromRect(&saved, MONITOR_DEFAULTTONULL);
        if (!monitor) {
            // Fully off every live monitor: clamp into the nearest one
            monitor = MonitorFromRect(&saved, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi = { sizeof(mi) };
            if (monitor && GetMonitorInfoW(monitor, &mi)) {
                const RECT& wa = mi.rcWork;
                int width = std::min<int>(savedSettings.windowWidth, wa.right - wa.left);
                int height = std::min<int>(savedSettings.windowHeight, wa.bottom - wa.top);
                windowX = std::max<int>(wa.left, std::min<int>(windowX, wa.right - width));
                windowY = std::max<int>(wa.top, std::min<int>(windowY, wa.bottom - height));
            } else {
                windowX = CW_USEDEFAULT;
                windowY = CW_USEDEFAULT;
            }
        }
    }

    // A window spawned for a newly created document steps down-right from
    // the saved position so it does not cover the window that spawned it
    if (hasPos) {
        // Tab drag-out: appear under the drop point
        windowX = posX;
        windowY = posY;
    } else if (cascadeWindow && windowX != CW_USEDEFAULT && windowY != CW_USEDEFAULT) {
        windowX += 40;
        windowY += 40;
    }

    // Only the primary window persists and restores the tab session;
    // deliberate offshoots (new-note windows, drag-outs) are satellites
    app.sessionOwner = !readOnly && !cascadeWindow && !quickNote;

    app.hwnd = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        wc.lpszClassName,
        L"Tinta",
        WS_OVERLAPPEDWINDOW,
        windowX, windowY,
        savedSettings.windowWidth, savedSettings.windowHeight,
        nullptr, nullptr, hInstance, nullptr
    );

    app.metrics.windowInitUs = usElapsed(t0);

    // Get DPI using per-monitor aware API
    app.contentScale = GetDpiForWindow(app.hwnd) / 96.0f;

    // Theme the native title bar before the window is ever shown
    applyWindowChrome(app);

    // Apply the custom-caption frame (WM_NCCALCSIZE) to the fresh window
    SetWindowPos(app.hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);

    // Initialize D2D
    if (!initD2D(app)) {
        MessageBoxW(nullptr, tr(app, "error.d2d_init_failed"),
                   tr(app, "error.title"), MB_OK);
        return 1;
    }

    // Create text formats and typography (defer secondary overlay/editor
    // formats until after Frame 1 unless launching straight into the editor).
    // A pinned contents panel is drawn with them in the first frame
    app.deferSecondaryFormats = !startInEditMode && !quickNote &&
        app.openMode == OPEN_READING && !app.showStats && !app.tocPinned;
    // The interface's face (settings.ini's uiFont=), before its formats
    applyUiFont(app);
    updateTextFormats(app);
    createTypography(app);

    // Get window size
    RECT rc;
    GetClientRect(app.hwnd, &rc);
    app.width = rc.right - rc.left;
    app.height = rc.bottom - rc.top;

    // Load document
    t0 = Clock::now();

    auto loadDocumentContent = [&](std::string content, std::string_view path) {
        auto result = parseDocument(app.parser, content, path);
        if (result.success) {
            app.root = result.root;
            app.parseTimeUs = result.parseTimeUs;
            // Review annotations derive from the raw source (#126)
            app.sourceText = std::move(content);
            for (const auto& e : app.root->children)
                if (e->type == ElementType::Properties) observeFrontmatter(app, e->properties);
            annotationsParseSource(app);
        }
        return result.success;
    };

    auto loadFile = [&](const std::string& path) -> bool {
        // Direct Win32 ReadFile into a single pre-sized buffer + in-place CRLF
        // normalization (matches text-mode ifstream without extra copies).
        std::wstring widePath = toWide(path);
        HANDLE h = CreateFileW(widePath.c_str(), GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                               nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER fileSize{};
        if (!GetFileSizeEx(h, &fileSize) || fileSize.QuadPart < 0) {
            CloseHandle(h);
            return false;
        }
        const size_t total = static_cast<size_t>(fileSize.QuadPart);
        std::string content(total, '\0');
        size_t got = 0;
        while (got < total) {
            DWORD chunk = 0;
            const DWORD want = static_cast<DWORD>(std::min<size_t>(total - got, 1u << 22));
            if (!ReadFile(h, content.data() + got, want, &chunk, nullptr) || chunk == 0) break;
            got += chunk;
        }
        CloseHandle(h);
        // As a text-mode stream reads it, which is how every other way of
        // opening a file reads it: Ctrl+Z ends the text, CR LF is a newline
        if (const void* end = got > 0 ? memchr(content.data(), 0x1A, got) : nullptr) {
            got = static_cast<size_t>(static_cast<const char*>(end) - content.data());
        }
        content.resize(got);
        if (got > 0 && memchr(content.data(), '\r', got) != nullptr) {
            // Convert \r\n to \n in place (matching text-mode std::ifstream)
            size_t w = 0;
            for (size_t r = 0; r < got; ++r) {
                if (content[r] == '\r' && r + 1 < got && content[r + 1] == '\n') continue;
                content[w++] = content[r];
            }
            content.resize(w);
        }
        return loadDocumentContent(std::move(content), path);
    };

    // Last session's tabs come back on plain launches (files that vanished
    // from disk in the meantime are dropped). With "Open files in tabs"
    // off the session stays parked: one window, one document — a file
    // launch must not drag the previous session in as extra tabs (#147).
    // With "Reopen tabs from last time" off only the pinned tabs come
    // back, beside the file the launch was given (#323).
    // When launching an explicit inputFile, defer session tab disk checks until
    // after Frame 1 so offline/slow previous tabs cannot stall opening the file.
    bool restoreSession = app.sessionOwner && !startInEditMode &&
                          printPagesDir.empty() && savedSettings.openInTabs &&
                          !savedSettings.sessionTabs.empty();
    bool deferSessionSeed = restoreSession && !inputFile.empty();
    std::vector<std::string> sessionPaths;
    int sessionActive = 0;
    if (restoreSession && !deferSessionSeed) {
        SessionTabs session = sessionToReopen(savedSettings);
        sessionPaths = std::move(session.paths);
        sessionActive = session.active;
        if (sessionPaths.empty()) restoreSession = false;
    }

    // Windows that come up with nothing to show land on the start page
    // (design t7) instead of the old tutorial document: an empty
    // document is all it takes, the launcher is the empty state.
    // Seed recents directly from savedSettings so Frame 1 skips re-reading settings.ini.
    auto showStartPage = [&]() {
        loadDocumentContent(std::string(), {});
        startPageSeedRecents(app, savedSettings);
        app.startPageShowing = true;
    };

    bool shouldPersistRecent = false;
    if (quickNote) {
        // Untitled quick note: an empty document, no backing file
        loadDocumentContent(std::string(), {});
    } else if (!inputFile.empty()) {
        if (loadFile(inputFile)) {
            app.currentFile = inputFile;
            app.focusMermaidOnNextLayout = isMermaidDocumentPath(inputFile) ||
                                           isPlantUmlDocumentPath(inputFile);
            shouldPersistRecent = true;
        } else {
            // The file is gone or cannot be read: the zoom it was last
            // read at, taken before the formats were made, is not the
            // window's, and would be saved as everyone's on the way out
            if (app.zoomFactor != savedSettings.zoomFactor) {
                app.zoomFactor = savedSettings.zoomFactor;
                updateTextFormats(app);
            }
            showStartPage();
        }
    } else if (restoreSession) {
        // No file argument: reopen where the last session left off
        if (loadFile(sessionPaths[sessionActive])) {
            app.currentFile = sessionPaths[sessionActive];
            app.focusMermaidOnNextLayout =
                isMermaidDocumentPath(sessionPaths[sessionActive]) ||
                isPlantUmlDocumentPath(sessionPaths[sessionActive]);
        } else {
            showStartPage();
        }
    } else {
        // Try syntax.md in the launch folder
        const std::string tutorialFile = launchDir.empty()
            ? std::string()
            : toUtf8(launchDir + (launchDir.back() == L'\\' ? L"syntax.md" : L"\\syntax.md"));
        if (!tutorialFile.empty() && loadFile(tutorialFile)) {
            app.currentFile = tutorialFile;
        } else {
            showStartPage();
        }
    }

    app.metrics.fileLoadUs = usElapsed(t0);

    // Resume the saved reading position (#77); new-file windows start in the
    // editor at the top instead
    if (!startInEditMode && !app.currentFile.empty()) {
        app.pendingScrollRestore = findReadingPosition(savedSettings, app.currentFile);
        foldsEnter(app);  // a document opening folded starts at its top (#316)
        // Per-document zoom overrides the global one for known documents
        // (for explicit inputFile this was already applied before updateTextFormats).
        float docZoom = findReadingZoom(savedSettings, app.currentFile);
        if (docZoom > 0.0f && fabsf(docZoom - app.zoomFactor) > 0.01f) {
            app.zoomFactor = docZoom;
            app.appliedZoomFactor = docZoom;
            updateTextFormats(app);
            app.layoutDirty = true;
        }
    }

    // Set window title with filename
    updateWindowTitle(app);

    // The startup document becomes the first (tabless) tab; a restored
    // session rebuilds the whole row in its saved order
    if (restoreSession && !deferSessionSeed && !app.currentFile.empty()) {
        tabsSeedSession(app, sessionPaths);
        tabsPinPaths(app, savedSettings.sessionPinned);
    } else {
        tabsInit(app);
    }

    // Start file watch timer and record initial write time
    updateFileWriteTime(app);
    SetTimer(app.hwnd, TIMER_FILE_WATCH, 500, nullptr);

    // Overlap viewport-first DirectWrite layout with the background WARP
    // warm-up whenever the document does not need renderTarget during layout.
    auto tryPreLayout = [&]() {
        if (!quickNote && !startInEditMode && !app.startPageShowing &&
            app.openMode == OPEN_READING && printPagesDir.empty() &&
            app.root && (app.root->docFlags & DocFlagTracked) &&
            // A picture needs the target to be laid out and PlantUML makes a
            // picture. A Mermaid diagram needs only the factory, which its
            // layout brings (ensureD2D): it is laid out here as it was in
            // v4.1.4, beside the renderer's warm-up
            !(app.root->docFlags & (DocFlagImage | DocFlagPlantUml)) &&
            app.pendingScrollRestore < 0.0f && !app.focusMermaidOnNextLayout &&
            app.width > 0 && app.height > 0) {
            app.lastViewportWidth = documentViewportWidth(app);
            layoutDocumentViewportFirst(app);
            if (!app.layoutComplete) {
                PostMessage(app.hwnd, WM_APP_LAYOUT_CHUNK, 0, 0);
            }
        }
    };
    if (!savedSettings.windowMaximized) {
        tryPreLayout();
    }

    // Show window (respect saved maximized state)
    // Disable the DWM open fade so the first painted frame appears immediately,
    // and show without synchronous activation for normal launches so Frame 1
    // paints before WM_ACTIVATE / WM_IME_SETCONTEXT run.
    t0 = Clock::now();
    BOOL disableTransitions = TRUE;
    DwmSetWindowAttribute(app.hwnd, DWMWA_TRANSITIONS_FORCEDISABLED,
                          &disableTransitions, sizeof(disableTransitions));
    const bool deferActivate = !savedSettings.windowMaximized &&
        (nCmdShow == SW_SHOWNORMAL || nCmdShow == SW_SHOWDEFAULT || nCmdShow == SW_SHOW);
    if (savedSettings.windowMaximized) {
        ShowWindow(app.hwnd, SW_SHOWMAXIMIZED);
    } else if (deferActivate) {
        ShowWindow(app.hwnd, SW_SHOWNOACTIVATE);
    } else {
        ShowWindow(app.hwnd, nCmdShow);
    }
    if (app.alwaysOnTop) {
        SetWindowPos(app.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    if (savedSettings.windowMaximized && app.layoutDirty) {
        tryPreLayout();
    }

    // Use DirectWrite-to-GDI DIB for Frame 1 whenever the launch and visible
    // viewport qualify (zero d2d1.dll / zero WARP wait). Otherwise fall back
    // to creating the software Direct2D render target right before UpdateWindow.
    const bool canUseGdiFirstFrame = !needsD2DFrame1 && gdiFrame1CanPaint(app);
    if (canUseGdiFirstFrame) {
        app.gdiFrame1Active = true;
    } else {
        auto rtStart = Clock::now();
        softwareWarmup.wait();
        if (!createRenderTarget(app)) {
            MessageBoxW(nullptr, tr(app, "error.render_target_failed"),
                       tr(app, "error.title"), MB_OK);
            return 1;
        }
        app.metrics.renderTargetUs = usElapsed(rtStart);
        g_firstTargetMade = true;
    }

    // The file the launch was given, or the tab the session came back on,
    // goes to the view Markdown files open in (#322). Here, with the
    // window at its size and nothing drawn yet: the first frame is the
    // editor's, not the page's for a moment before it
    if (!quickNote && !startInEditMode && printPagesDir.empty() && (!inputFile.empty() || restoreSession)) {
        applyOpenMode(app);
    }
    UpdateWindow(app.hwnd);
    app.metrics.showWindowUs = usElapsed(t0);

    // Frame 1 is painted — restore normal window transitions, take focus, and
    // finish deferred startup work (recent-file persistence, custom themes,
    // secondary overlay/editor formats, and background session tabs).
    disableTransitions = FALSE;
    DwmSetWindowAttribute(app.hwnd, DWMWA_TRANSITIONS_FORCEDISABLED,
                          &disableTransitions, sizeof(disableTransitions));
    if (deferActivate) {
        SetForegroundWindow(app.hwnd);
        SetFocus(app.hwnd);
    }
    ensureSecondaryFormats(app);
    // COM for whatever comes next, as it was before the first frame until
    // now: a link, a folder or a file handed to the shell wants it. And the
    // crash handler's library is loaded while loading is still safe: after
    // a corrupted heap it may not be, and a crash would leave no dump
    ensureCom(app);
    LoadLibraryW(L"dbghelp.dll");
    if (!needsCustomThemesEarly) {
        loadCustomThemes();
        int ignored = 0;
        settingsGiveThemes(savedSettings, ignored, app.lightThemeIndex, app.darkThemeIndex);
    }
    if (shouldPersistRecent) {
        persistRecentFile(app.currentFile);
    }
    if (deferSessionSeed && !app.currentFile.empty()) {
        SessionTabs session = sessionToReopen(savedSettings);
        if (!session.paths.empty()) {
            tabsSeedSession(app, session.paths);
            tabsPinPaths(app, savedSettings.sessionPinned);
            InvalidateRect(app.hwnd, nullptr, FALSE);
        }
    }

    scheduleUpdateCheck(app);

    // Draft autosave sweep (crash recovery), and the offer to restore
    // whatever a crashed instance left behind
    if (!readOnly) {
        SetTimer(app.hwnd, TIMER_DRAFT_SAVE, DRAFT_SAVE_INTERVAL_MS, nullptr);
        draftsScanForRecovery(app);
    }

    app.metrics.totalStartupUs = usElapsed(startupStart);

    // New-file windows open straight into the editor
    if (quickNote) {
        enterQuickNoteMode(app);
    } else if (startInEditMode) {
        enterEditMode(app);
    }

    // Debug: rasterize the print pagination to PNGs and exit
    if (!printPagesDir.empty()) {
        int pages = printDebugPages(app, printPagesDir);
        wchar_t msg[64];
        swprintf_s(msg, L"printpages: %d", pages);
        OutputDebugStringW(msg);
        return pages > 0 ? 0 : 1;
    }

    // Debug: write the HTML export and exit (#export_as harness)
    if (!exportHtmlPath.empty()) {
        bool ok = exportHtmlFile(app, exportHtmlPath);
        return ok ? 0 : 1;
    }
    if (!exportDocxPath.empty()) {
        bool ok = exportDocxFile(app, exportDocxPath);
        return ok ? 0 : 1;
    }
    if (!exportPdfPath.empty()) {
        bool ok = exportPdfFile(app, exportPdfPath);
        return ok ? 0 : 1;
    }

    // Pinned side panels are part of the layout, so they come back on
    // launch when a document is up (#156). The start page, quick notes,
    // and --edit launches keep their clean slate; T/B still toggle.
    if (!app.currentFile.empty() && !app.editMode) {
        if (app.tocPinned) {
            app.showToc = true;
            app.tocAnimation = 1.0f;  // docked: no slide on restore
            app.tocScroll = 0;
            app.tocFilter.clear();
            app.hoveredTocIndex = -1;
        }
        if (app.browserPinned) {
            app.showFolderBrowser = true;
            app.folderBrowserAnimation = 1.0f;
            app.folderBrowserPath = getDirectoryFromFile(app.currentFile);
            populateFolderItems(app);
        }
        if (app.tocPinned || app.browserPinned) {
            InvalidateRect(app.hwnd, nullptr, FALSE);
        }
    }

    // First frame is on screen — now pay for the GPU in the background
    startGpuWarmup();

    // Message loop
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        if (msg.hwnd == app.hwnd && msg.message == WM_KEYDOWN) {
            // Give command shortcuts the first chance to consume a key.
            // Only unconsumed keystrokes generate WM_CHAR; no timed input
            // suppression is needed when E opens the editor (#195).
            if (!DispatchMessage(&msg)) TranslateMessage(&msg);
        } else {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }

    g_app = nullptr;
    return (int)msg.wParam;
}

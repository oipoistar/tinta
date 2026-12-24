// The first frame of the start page and of a document that is only text is
// painted without Direct2D (PR #345, src/gdi_frame1.cpp): DirectWrite draws
// into a GDI bitmap, and Direct2D takes the window over a moment later. That
// painter is a second copy of the page's, the title bar's and the start
// page's drawing, so these hold it to the first:
//
// - a frame it paints is, pixel for pixel within what two rasterisers differ
//   by, the frame Direct2D paints of the same layout: at two window sizes, in
//   a light and a dark theme, at 150%, scrolled, and on the start page;
// - where it cannot be (colour emoji in view), it paints nothing and the
//   frame is Direct2D's: a document with a sign of an emoji in its source is
//   Direct2D's from the start, and a glyph in colour that had no such sign
//   ends the painting;
// - what a click finds (the title bar's and the start page's hit boxes) is
//   where Direct2D's drawing puts it;
// - the messages that end it are the ones that run commands.
#include "d2d_init.h"
#include "document.h"
#include "editor.h"
#include "gdi_frame1.h"
#include "overlays.h"
#include "render.h"
#include "sidepanels.h"
#include "startpage.h"
#include "tabs.h"
#include "utils.h"

#include <d2d1_1.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) {
        if (failures < 60) std::cerr << "FAIL first frame: " << message << '\n';
        ++failures;
    }
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // As the app reads a document: CR LF is a newline
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        out += text[i];
    }
    return out;
}

struct Frame {
    std::vector<uint32_t> px;
    int w = 0, h = 0;
};

// The window's frame as render() in main_d2d.cpp draws it while nothing is
// open over the page: the page or the start page, the scrollbars, the title
// bar. Drawn by Direct2D into a bitmap and read back.
bool direct2dFrame(App& app, Frame& out) {
    if (!app.renderTarget || !app.brush) return false;
    ComPtr<ID2D1DeviceContext> dc;
    if (FAILED(app.renderTarget->QueryInterface(IID_PPV_ARGS(&dc)))) return false;
    const UINT width = (UINT)app.width, height = (UINT)app.height;
    const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    ComPtr<ID2D1Bitmap1> target, readable;
    if (FAILED(dc->CreateBitmap(D2D1::SizeU(width, height), nullptr, 0,
                                D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, format), &target)) ||
        FAILED(dc->CreateBitmap(D2D1::SizeU(width, height), nullptr, 0,
                                D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, format),
                                &readable))) {
        return false;
    }
    ComPtr<ID2D1Image> previous;
    dc->GetTarget(&previous);
    dc->SetTarget(target.Get());
    dc->BeginDraw();
    dc->Clear(app.pageBackground.value_or(app.theme.background));

    const float documentWidth = documentViewportWidth(app);
    dc->SetTransform(D2D1::Matrix3x2F::Translation(documentViewportX(app), 0));
    if (startPageActive(app)) {
        renderStartPage(app);
    } else {
        const float sx = app.scrollX, sy = app.scrollY;
        for (const auto& rect : app.layoutRects) {
            const D2D1_RECT_F box =
                D2D1::RectF(rect.rect.left - sx, rect.rect.top - sy, rect.rect.right - sx, rect.rect.bottom - sy);
            if (rect.color.a > 0.0f) {
                app.brush->SetColor(rect.color);
                if (rect.radius > 0.0f) dc->FillRoundedRectangle(D2D1::RoundedRect(box, rect.radius, rect.radius), app.brush);
                else dc->FillRectangle(box, app.brush);
            }
            if (rect.strokeWidth > 0.0f && rect.stroke.a > 0.0f) {
                const float in = rect.strokeWidth * 0.5f;
                const D2D1_RECT_F edge = D2D1::RectF(box.left + in, box.top + in, box.right - in, box.bottom - in);
                app.brush->SetColor(rect.stroke);
                dc->DrawRoundedRectangle(
                    D2D1::RoundedRect(edge, std::max(0.0f, rect.radius - in), std::max(0.0f, rect.radius - in)), app.brush,
                    rect.strokeWidth);
            }
        }
        for (const auto& shape : app.layoutShapes) {
            const D2D1_RECT_F rect =
                D2D1::RectF(shape.rect.left - sx, shape.rect.top - sy, shape.rect.right - sx, shape.rect.bottom - sy);
            app.brush->SetColor(shape.fill);
            if (shape.type == App::LayoutShapeType::Ellipse) {
                const D2D1_ELLIPSE ellipse =
                    D2D1::Ellipse(D2D1::Point2F((rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f),
                                  (rect.right - rect.left) * 0.5f, (rect.bottom - rect.top) * 0.5f);
                if (shape.fill.a > 0.0f) dc->FillEllipse(ellipse, app.brush);
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    app.brush->SetColor(shape.stroke);
                    dc->DrawEllipse(ellipse, app.brush, shape.strokeWidth);
                }
            } else if (shape.type == App::LayoutShapeType::RoundedRectangle ||
                       shape.type == App::LayoutShapeType::Stadium) {
                const float radius =
                    shape.type == App::LayoutShapeType::Stadium ? (rect.bottom - rect.top) * 0.5f : shape.radius;
                const D2D1_ROUNDED_RECT rounded = D2D1::RoundedRect(rect, radius, radius);
                if (shape.fill.a > 0.0f) dc->FillRoundedRectangle(rounded, app.brush);
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    app.brush->SetColor(shape.stroke);
                    dc->DrawRoundedRectangle(rounded, app.brush, shape.strokeWidth);
                }
            } else if (shape.type == App::LayoutShapeType::Rectangle) {
                if (shape.fill.a > 0.0f) dc->FillRectangle(rect, app.brush);
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    app.brush->SetColor(shape.stroke);
                    dc->DrawRectangle(rect, app.brush, shape.strokeWidth);
                }
            }
        }
        for (const auto& run : app.layoutTextRuns) {
            if (run.bounds.bottom < sy - 100.0f || run.bounds.top > sy + (float)app.height + 100.0f) continue;
            app.brush->SetColor(run.color);
            dc->DrawTextLayout(D2D1::Point2F(run.pos.x - sx, run.pos.y - sy), run.layout, app.brush,
                               D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        }
        for (const auto& line : app.layoutLines) {
            app.brush->SetColor(line.color);
            dc->DrawLine(D2D1::Point2F(line.p1.x - sx, line.p1.y - sy), D2D1::Point2F(line.p2.x - sx, line.p2.y - sy),
                         app.brush, line.stroke);
        }
    }

    if (app.readerLines) renderReaderLines(app);
    const float bar = app.theme.isDark ? 1.0f : 0.0f;
    if (app.verticalScrollbarVisible) {
        const ScrollbarGeometry v = documentScrollbarV(app);
        const float w = dpi(app, 6.0f), inset = dpi(app, 4.0f);
        app.brush->SetColor(D2D1::ColorF(bar, bar, bar, 0.3f));
        dc->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(documentWidth - w - inset, v.thumbStart, documentWidth - inset,
                                                               v.thumbStart + v.thumbLength),
                                                   3, 3),
                                 app.brush);
    }
    if (app.contentWidth > documentWidth) {
        const ScrollbarGeometry h = documentScrollbarH(app);
        const float left = h.thumbStart - documentViewportX(app), tall = dpi(app, 6.0f);
        app.brush->SetColor(D2D1::ColorF(bar, bar, bar, 0.3f));
        dc->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(left, (float)app.height - tall - dpi(app, 4.0f), left + h.thumbLength,
                                          (float)app.height - dpi(app, 4.0f)),
                              3, 3),
            app.brush);
    }
    dc->SetTransform(D2D1::Matrix3x2F::Identity());
    if (verticalTabsVisible(app)) renderVerticalTabs(app);
    renderTabStrip(app);

    const bool drawn = SUCCEEDED(dc->EndDraw());
    dc->SetTarget(previous.Get());
    D2D1_MAPPED_RECT mapped{};
    if (!drawn || FAILED(readable->CopyFromBitmap(nullptr, target.Get(), nullptr)) ||
        FAILED(readable->Map(D2D1_MAP_OPTIONS_READ, &mapped))) {
        return false;
    }
    out.w = (int)width;
    out.h = (int)height;
    out.px.resize((size_t)width * height);
    for (UINT y = 0; y < height; ++y) {
        const uint32_t* row = reinterpret_cast<const uint32_t*>(mapped.bits + (size_t)y * mapped.pitch);
        for (UINT x = 0; x < width; ++x) out.px[(size_t)y * width + x] = row[x] & 0x00FFFFFFu;
    }
    readable->Unmap();
    return true;
}

struct Difference {
    double mean = 255.0;  // of every channel of every pixel
    int largest = 255;
    size_t strong = 0;    // pixels a channel of which differs by more than 64
    int left = 0, top = 0, right = 0, bottom = 0;  // the box the strong ones lie in
};

Difference compare(const Frame& a, const Frame& b) {
    Difference d;
    if (a.w != b.w || a.h != b.h || a.px.size() != b.px.size() || a.px.empty()) return d;
    double sum = 0.0;
    d.largest = 0;
    d.left = a.w;
    d.top = a.h;
    for (int y = 0; y < a.h; ++y) {
        for (int x = 0; x < a.w; ++x) {
            const uint32_t p = a.px[(size_t)y * a.w + x], q = b.px[(size_t)y * a.w + x];
            int most = 0;
            for (int shift = 0; shift < 24; shift += 8) {
                const int diff = std::abs((int)((p >> shift) & 0xFF) - (int)((q >> shift) & 0xFF));
                sum += diff;
                most = std::max(most, diff);
            }
            d.largest = std::max(d.largest, most);
            if (most > 64) {
                ++d.strong;
                d.left = std::min(d.left, x);
                d.top = std::min(d.top, y);
                d.right = std::max(d.right, x);
                d.bottom = std::max(d.bottom, y);
            }
        }
    }
    d.mean = sum / ((double)a.px.size() * 3.0);
    return d;
}

// How far a frame is from one of nothing but its background: a frame that
// was not painted at all would agree with another such frame
size_t inked(const Frame& f) {
    if (f.px.empty()) return 0;
    const uint32_t ground = f.px[(size_t)(f.h - 1) * f.w + f.w / 2];
    size_t n = 0;
    for (uint32_t p : f.px) n += p != ground ? 1 : 0;
    return n;
}

struct Stage {
    std::unique_ptr<App> state;
    std::string name;
    App& app() { return *state; }
    ~Stage() {
        if (state && state->hwnd) {
            HWND hwnd = state->hwnd;
            gdiFrame1Release(*state);
            state.reset();
            DestroyWindow(hwnd);
        }
    }
};

// A window's worth of app, set up as a launch that paints its first frame
// without Direct2D, with Direct2D's target made beside it for the comparison
bool open(Stage& stage, int width, int height, int theme, float scale) {
    stage.state = std::make_unique<App>();
    App& app = stage.app();
    stage.name = std::to_string(width) + "x" + std::to_string(height) + ", theme " + std::to_string(theme) + ", scale " +
                 std::to_string((int)(scale * 100)) + "%";
    app.hwnd = CreateWindowExW(0, L"STATIC", L"First frame tests", WS_POPUP, 0, 0, width, height, nullptr, nullptr, nullptr,
                               nullptr);
    if (!app.hwnd) return false;
    app.deferD2DInit = true;
    app.width = width;
    app.height = height;
    app.readingWidthPct = 100;
    app.contentScale = scale;
    if (!initD2D(app) || app.d2dFactory) return false;
    updateTextFormats(app);
    applyTheme(app, theme);
    tabsInit(app);
    return true;
}

// `withoutSign` takes the parser's sign of colour away again, as if the
// source had none: what is left is what the painter itself notices
void showDocument(App& app, const fs::path& file, bool withoutSign = false) {
    app.sourceText = readFile(file);
    auto parsed = parseDocument(app.parser, app.sourceText, file.wstring());
    check(parsed.success && parsed.root, file.filename().string() + " parses");
    if (withoutSign && parsed.root) parsed.root->docFlags &= ~qmd::DocFlagColorGlyph;
    app.root = parsed.root;
    app.currentFile = toUtf8(file.wstring());
    app.startPageShowing = false;
    app.clearLayoutCache();
    app.layoutDirty = true;
    app.scrollX = app.scrollY = app.targetScrollY = 0;
}

void showStartPage(App& app) {
    app.root.reset();
    app.currentFile.clear();
    app.clearLayoutCache();
    app.layoutDirty = true;
    app.scrollX = app.scrollY = app.targetScrollY = 0;
    // No reading of the settings file: two files the test names, opened long ago
    app.startPageShowing = true;
    app.startPageRecents.clear();
    app.startPageRecents.push_back({"C:\\Notes\\A first document.md", 132000000000000000ULL});
    app.startPageRecents.push_back({"C:\\Notes\\Deeper\\A folder with a long name\\Another document.md", 132500000000000000ULL});
}

struct Painted {
    bool gdi = false;       // the painter without Direct2D painted the frame
    bool compared = false;  // both frames were had
    Difference difference;
    size_t ink = 0;
};

bool sameRect(const D2D1_RECT_F& a, const D2D1_RECT_F& b) {
    return std::fabs(a.left - b.left) < 0.01f && std::fabs(a.top - b.top) < 0.01f && std::fabs(a.right - b.right) < 0.01f &&
           std::fabs(a.bottom - b.bottom) < 0.01f;
}

// Paints what the app shows both ways and compares. The hit boxes each
// painter leaves are compared too: a click lands by them.
Painted paintBoth(Stage& stage, const std::string& what) {
    App& app = stage.app();
    const std::string label = what + " (" + stage.name + ")";
    Painted result;
    app.gdiFrame1Active = true;
    // Once for the layout, so that Direct2D's drawing of the title bar has
    // the tab's name settled before the frame that is compared
    gdiFrame1Render(app, nullptr);
    if (!app.renderTarget) {
        check(createRenderTarget(app), "Direct2D's target is made for " + label);
        check(!app.layoutDirty, "making the first target keeps the layout of " + label);
    }
    Frame direct;
    const bool directOk = direct2dFrame(app, direct);
    check(directOk, "Direct2D paints " + label);
    const auto tabHits = app.tabHits;
    const auto startHits = app.startPageHits;

    app.gdiFrame1Active = true;
    result.gdi = gdiFrame1Render(app, nullptr);
    if (!result.gdi || !directOk) return result;
    Frame gdi;
    check(gdiFrame1Pixels(app, gdi.px, gdi.w, gdi.h), "the frame painted without Direct2D can be read: " + label);
    check(gdi.w == direct.w && gdi.h == direct.h, "both frames are the window's size: " + label);
    result.difference = compare(gdi, direct);
    result.ink = inked(gdi);
    result.compared = true;

    bool hitsAgree = tabHits.size() == app.tabHits.size() && startHits.size() == app.startPageHits.size();
    for (size_t i = 0; hitsAgree && i < tabHits.size(); ++i) {
        hitsAgree = tabHits[i].index == app.tabHits[i].index && tabHits[i].hasClose == app.tabHits[i].hasClose &&
                    sameRect(tabHits[i].rect, app.tabHits[i].rect) && sameRect(tabHits[i].closeRect, app.tabHits[i].closeRect) &&
                    sameRect(tabHits[i].contextRect, app.tabHits[i].contextRect);
    }
    for (size_t i = 0; hitsAgree && i < startHits.size(); ++i) {
        hitsAgree = startHits[i].second == app.startPageHits[i].second && sameRect(startHits[i].first, app.startPageHits[i].first);
    }
    check(hitsAgree, "what a click finds is where Direct2D's drawing puts it: " + label + " (" +
                         std::to_string(tabHits.size()) + " and " + std::to_string(app.tabHits.size()) + " in the title bar, " +
                         std::to_string(startHits.size()) + " and " + std::to_string(app.startPageHits.size()) +
                         " on the start page)");
    return result;
}

// Two rasterisers do not agree to the last bit: an edge's or a letter's
// antialiasing differs by up to about 75 of 255 here, on a few pixels in a
// thousand. A rule, a box or a word that is missing, or that stands a pixel
// away, is hundreds of pixels that differ by more.
void checkSame(const Painted& p, const std::string& label) {
    std::cout << "first frame: " << label << ": " << (p.gdi ? "painted without Direct2D" : "left to Direct2D");
    if (p.compared) {
        std::cout << ", mean " << p.difference.mean << ", largest " << p.difference.largest << ", " << p.difference.strong
                  << " strong";
        if (p.difference.strong) {
            std::cout << " in (" << p.difference.left << "," << p.difference.top << ")-(" << p.difference.right << ","
                      << p.difference.bottom << ")";
        }
        std::cout << ", " << p.ink << " inked";
    }
    std::cout << '\n';
    if (!p.gdi) return;  // the frame is Direct2D's own
    check(p.compared, label + ": both frames were painted");
    if (!p.compared) return;
    check(p.ink > 2000, label + ": the frame is not empty (" + std::to_string(p.ink) + " pixels off the background)");
    check(p.difference.strong <= 24, label + ": no part of the frame differs from Direct2D's (" +
                                         std::to_string(p.difference.strong) + " pixels by more than 64, in (" +
                                         std::to_string(p.difference.left) + "," + std::to_string(p.difference.top) + ")-(" +
                                         std::to_string(p.difference.right) + "," + std::to_string(p.difference.bottom) + "))");
    check(p.difference.mean < 0.6, label + ": the frames are alike on the whole (mean " + std::to_string(p.difference.mean) + ")");
}

void parity(const fs::path& dir) {
    struct Size {
        int width, height, theme;
        float scale;
    };
    // A usual window in the light theme; a narrow one in a dark theme; a
    // large one at 150%
    const Size sizes[] = {{1000, 800, 0, 1.0f}, {440, 700, 5, 1.0f}, {1400, 900, 2, 1.5f}};
    for (const Size& size : sizes) {
        Stage stage;
        check(open(stage, size.width, size.height, size.theme, size.scale), "a window opens without Direct2D");
        if (!stage.state || !stage.app().hwnd) continue;
        App& app = stage.app();

        showStartPage(app);
        Painted start = paintBoth(stage, "the start page");
        check(start.gdi, "the start page is painted without Direct2D (" + stage.name + ")");
        checkSame(start, "start page, " + stage.name);

        app.readOnly = true;
        Painted reader = paintBoth(stage, "read-only start page");
        checkSame(reader, "read-only start page, " + stage.name);
        bool hasOpen = false, hasCreate = false;
        for (const auto& hit : app.startPageHits) {
            if (hit.second == 1) hasOpen = true;
            if (hit.second == 2 || hit.second == 6 || hit.second == 23) hasCreate = true;
        }
        check(hasOpen && !hasCreate, "read-only start page can open a file but cannot create one");
        app.readOnly = false;

        showDocument(app, dir / "text.md");
        Painted top = paintBoth(stage, "text.md");
        check(top.gdi, "a document of text is painted without Direct2D (" + stage.name + ")");
        checkSame(top, "text.md, " + stage.name);
        check(app.verticalScrollbarVisible, "text.md is longer than the window, so its scrollbar is in the frame");

        // Further down, as a saved reading position has it
        app.scrollY = app.targetScrollY = 420.0f * size.scale;
        Painted scrolled = paintBoth(stage, "text.md scrolled");
        check(scrolled.gdi, "the scrolled document is painted without Direct2D (" + stage.name + ")");
        checkSame(scrolled, "text.md scrolled, " + stage.name);

        // The optional reader features must keep the cheap first frame.
        for (int mask : {1, 2, 3}) {
            app.readerLines = (mask & 1) != 0;
            app.verticalTabs = (mask & 2) != 0;
            showDocument(app, dir / "text.md");
            const auto label = "reader options " + std::to_string(mask) + ", " + stage.name;
            app.deferSecondaryFormats = true;
            updateOverlayFormats(app);
            check(app.signalSmallFormat && !app.editorTextFormat,
                  label + " has the labels without creating the editor formats");
            auto withOptions = paintBoth(stage, label);
            ensureSecondaryFormats(app);
            check(withOptions.gdi && (!app.readerLines || !app.readerLineMarks.empty()) &&
                  (!app.verticalTabs || documentViewportX(app) > 0), label + " use the first-frame painter");
            checkSame(withOptions, label);
        }
        app.readerLines = app.verticalTabs = false;

        // A name too long for the title bar: cut short, and cut at the same
        // place by both
        showDocument(app, dir / "text.md");
        app.currentFile = toUtf8((dir / "A document whose name is a good deal longer than a narrow title bar has room for, and then some.md").wstring());
        Painted longName = paintBoth(stage, "text.md under a long name");
        check(longName.gdi, "a document with a long name is painted without Direct2D (" + stage.name + ")");
        checkSame(longName, "text.md under a long name, " + stage.name);

        // A document with emoji in its source is Direct2D's from the start:
        // nothing of it is painted here and thrown away
        for (const char* name : {"emoji.md", "emoji-below.md"}) {
            showDocument(app, dir / name);
            check(app.root && (app.root->docFlags & qmd::DocFlagColorGlyph), std::string(name) + " has the sign of colour");
            app.gdiFrame1Active = true;
            check(!gdiFrame1CanPaint(app), std::string(name) + " is not this painter's to paint (" + stage.name + ")");
            check(!gdiFrame1Render(app, nullptr), std::string(name) + " is left to Direct2D (" + stage.name + ")");
            check(app.layoutDirty, std::string(name) + " is not laid out by a painter that will not paint it");
        }

        // The same emoji with no sign of them in the source (as a font may
        // draw in colour what the parser did not take for an emoji): where
        // the fonts have them in colour the painting ends and the frame is
        // left to Direct2D, and where it is painted it is Direct2D's picture
        showDocument(app, dir / "emoji.md", true);
        Painted emoji = paintBoth(stage, "emoji.md, no sign");
        checkSame(emoji, "emoji.md with no sign, " + stage.name);

        // Far below the window they do not cost the frame; scrolled to,
        // they end it
        showDocument(app, dir / "emoji-below.md", true);
        Painted above = paintBoth(stage, "emoji-below.md, no sign");
        check(above.gdi, "emoji below the window and unsigned leave the frame to this painter (" + stage.name + ")");
        checkSame(above, "emoji-below.md with no sign, " + stage.name);
        float emojiY = -1.0f;
        for (const auto& heading : app.headings) emojiY = std::max(emojiY, heading.y);
        if (emojiY > 0.0f && app.layoutComplete) {
            app.scrollY = app.targetScrollY = emojiY - 40.0f;
            Painted at = paintBoth(stage, "emoji-below.md at the emoji");
            checkSame(at, "emoji-below.md at the emoji, " + stage.name);
            if (!emoji.gdi) {
                check(!at.gdi, "scrolled to the emoji, the frame is Direct2D's as it is with emoji at the top (" + stage.name + ")");
            }
        }
    }
}

// A document with a diagram is Direct2D's wherever the diagram stands. It is
// laid out before the window shows, so a rule that only held for layouts
// still to be made would let it through with its diagram below the window.
void diagrams(const fs::path& dir) {
    Stage stage;
    check(open(stage, 900, 600, 0, 1.0f), "a window opens for the diagram");
    if (!stage.state || !stage.app().hwnd) return;
    App& app = stage.app();
    std::string text = "# A diagram far down\n\n";
    for (int i = 1; i <= 40; ++i) text += "Paragraph " + std::to_string(i) + " of plain text, with **bold** and `code`.\n\n";
    text += "```mermaid\nflowchart LR\n    A[Start] --> B[End]\n```\n";
    const fs::path file = dir / "diagram-below.md";
    auto parsed = parseDocument(app.parser, text, file.wstring());
    check(parsed.success && parsed.root && (parsed.root->docFlags & qmd::DocFlagMermaid), "the diagram is seen by the parse");
    app.root = parsed.root;
    app.currentFile = toUtf8(file.wstring());
    app.startPageShowing = false;
    app.layoutDirty = true;
    app.gdiFrame1Active = true;
    check(!gdiFrame1CanPaint(app), "a document with a diagram is not this painter's before it is laid out");
    app.lastViewportWidth = documentViewportWidth(app);
    layoutDocumentViewportFirst(app);
    check(!app.layoutDirty, "the document is laid out, its diagram below the window");
    check(!gdiFrame1CanPaint(app), "nor is it once it is laid out with the diagram out of view");
    check(!gdiFrame1Render(app, nullptr), "and nothing of it is painted without Direct2D");
}

// The parser's sign that a document may hold a glyph in colour
void signs(const fs::path& dir) {
    qmd::MarkdownParser parser;
    auto signOf = [&](const std::string& markdown) {
        auto parsed = parseDocument(parser, markdown, (dir / "sign.md").wstring());
        return parsed.root && (parsed.root->docFlags & qmd::DocFlagColorGlyph) != 0;
    };
    // An emoji written out is four bytes that begin F0 9F; the heart and
    // the tick are three that begin E2; a :shortcode: and a character
    // reference become one after the parse; an alert gets a sign of its own
    const char* colour[] = {
        "A face \xF0\x9F\x98\x80 in a line.\n",
        "A heart \xE2\x9D\xA4 alone.\n",
        "A tick \xE2\x9C\x85 done.\n",
        "A sun \xE2\x98\x80\xEF\xB8\x8F with its selector.\n",
        "An hourglass \xE2\x8C\x9B here.\n",
        "A star \xE2\xAD\x90 here.\n",
        "A copyright sign \xC2\xA9\xEF\xB8\x8F asked for as an emoji.\n",
        "Launch :rocket: now.\n",
        "Thumbs :+1: up, in *emphasis :tada:* too.\n",
        "A reference &#128512; to one.\n",
        "> [!TIP]\n> A tip.\n",
        "> [!WARNING]\n> A warning.\n",
    };
    for (const char* text : colour) check(signOf(text), std::string("a sign of colour is seen in: ") + text);
    // What everyday text is made of has none: accents, dashes, quotes,
    // arrows, CJK, mathematics, colons that are not shortcodes, a task's box
    const char* plain[] = {
        "Plain text with **bold** and `code`.\n",
        "Caf\xC3\xA9, na\xC3\xAFve, an em dash \xE2\x80\x94 and \xE2\x80\x9Cquotes\xE2\x80\x9D.\n",
        "An arrow \xE2\x86\x92 and an ellipsis \xE2\x80\xA6.\n",
        "\xE4\xB8\xAD\xE6\x96\x87 and \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E.\n",
        "At 12:30:45, and std::string, and key: value.\n",
        "A shortcode in code, `:rocket:`, stays text, as does :no_such_name:.\n",
        "```\n:rocket: in a block of code\n```\n",
        "A link https://example.com/a:b and a ratio 3:2:1.\n",
        "- [x] A task\n- [ ] Another\n",
        "| Left | Centre | Right |\n|:-----|:------:|------:|\n| a | b | 1 |\n",
        "> A quote that is no alert.\n",
        "Math $a \\le b$ and \xE2\x89\xA4 and \xC3\x97.\n",
        "An image-like [!bang](x) is no alert, nor is [!] alone.\n",
    };
    for (size_t i = 0; i < sizeof(plain) / sizeof(plain[0]); ++i) {
        // the last is the one exception this simple sign allows itself
        const bool expected = i + 1 == sizeof(plain) / sizeof(plain[0]);
        check(signOf(plain[i]) == expected, std::string(expected ? "the sign errs on colour's side for: " : "no sign of colour in: ") + plain[i]);
    }
    check(!signOf(readFile(dir / "text.md")), "text.md, the fixture of plain text, has no sign of colour");
    check(signOf(readFile(dir / "emoji.md")) && signOf(readFile(dir / "emoji-below.md")), "the emoji fixtures have it");
}

void endings() {
    const UINT ending[] = {WM_KEYDOWN, WM_SYSKEYDOWN, WM_CHAR, WM_LBUTTONDOWN, WM_LBUTTONDBLCLK, WM_RBUTTONDOWN, WM_MBUTTONDOWN,
                           WM_XBUTTONDOWN, WM_POINTERDOWN, WM_TOUCH, WM_GESTURE, WM_COMMAND, WM_DROPFILES, WM_COPYDATA};
    for (UINT message : ending) {
        check(gdiFrame1EndsOn(message), "message " + std::to_string(message) + " brings Direct2D before it is handled");
    }
    // Looking and scrolling do not: the painter without Direct2D paints those frames
    const UINT looking[] = {WM_MOUSEMOVE, WM_MOUSEWHEEL, WM_MOUSEHWHEEL, WM_PAINT, WM_SIZE, WM_TIMER, WM_NCHITTEST,
                            WM_SETCURSOR, WM_KEYUP, WM_LBUTTONUP, WM_MOVE};
    for (UINT message : looking) {
        check(!gdiFrame1EndsOn(message), "message " + std::to_string(message) + " leaves the first frame's painter in place");
    }
}

}  // namespace

int runFirstFrameTests(const char* fixtureDir) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    parity(fixtureDir);
    diagrams(fixtureDir);
    signs(fixtureDir);
    endings();
    std::cout << "first frame: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

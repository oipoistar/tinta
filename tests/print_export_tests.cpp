#include "d2d_init.h"
#include "export.h"
#include "input.h"
#include "keystroke.h"
#include "overlays.h"
#include "print.h"
#include "render.h"
#include "settings.h"
#include "utils.h"

#include <winspool.h>

#include "glyph_fonts.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

// Print, PDF and Word export follow the screen (#256, #257, #258): printed
// pages keep the theme's faces and run between the page margins whatever the
// reading width; Word names the faces the screen draws CJK in.
namespace {
int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

std::string utf8(const std::wstring& text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0,
                                   nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size,
                        nullptr, nullptr);
    return out;
}

std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// The faces a format draws text in through the document fallback
std::wstring facesOf(App& app, IDWriteTextFormat* format, const std::wstring& text) {
    if (!format) return L"(no format)";
    ComPtr<IDWriteFontCollection> fonts;
    app.dwriteFactory->GetSystemFontCollection(&fonts);
    ComPtr<IDWriteTextLayout> layout;
    app.dwriteFactory->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, 2000.0f,
                                        200.0f, &layout);
    if (!layout) return L"(no layout)";
    ComPtr<IDWriteTextLayout2> layout2;
    if (app.fontFallback && SUCCEEDED(layout.As(&layout2))) layout2->SetFontFallback(app.fontFallback);
    glyphfonts::RunFonts runs(fonts.Get());
    layout->Draw(nullptr, &runs, 0, 0);
    return runs.families;
}

std::wstring formatFamily(IDWriteTextFormat* format) {
    wchar_t name[128] = {};
    if (format) format->GetFontFamilyName(name, 128);
    return name;
}

// The w:rFonts a Word export writes for a face
std::string rFonts(const std::wstring& face, const std::wstring& eastAsia) {
    return "<w:rFonts w:ascii=\"" + utf8(face) + "\" w:hAnsi=\"" + utf8(face) +
           "\" w:eastAsia=\"" + utf8(eastAsia) + "\" w:cs=\"" + utf8(face) + "\"/>";
}

bool installed(App& app, const wchar_t* family) {
    ComPtr<IDWriteFontCollection> fonts;
    app.dwriteFactory->GetSystemFontCollection(&fonts);
    UINT32 index = 0;
    BOOL exists = FALSE;
    return fonts && SUCCEEDED(fonts->FindFamilyName(family, &index, &exists)) && exists;
}

const std::wstring kHan = L"\u4E2D\u6587";

// #257, #258: the preview holds the document in print layout
void printLayout(App& app) {
    const float screenIndent = app.layoutIndent, screenWidth = app.layoutMaxWidth;
    const wchar_t* screenFont = app.theme.fontFamily;
    const std::wstring bodyHan = facesOf(app, app.textFormat, kHan);
    const std::wstring codeHan = facesOf(app, app.codeFormat, kHan);
    check(bodyHan == L"SimSun", "the screen draws the theme's CJK body face");

    app.printPreviewPaper = 0;  // A4, without asking the default printer
    app.printPreviewLandscape = false;
    openPrintPreview(app, app.hwnd);
    check(app.showPrintPreview && app.printLayout, "the preview holds the document in print layout");
    check(std::wstring(app.theme.fontFamily) == L"SimSun" &&
          std::wstring(app.theme.codeFontFamily) == L"Courier New" &&
          formatFamily(app.textFormat) == L"SimSun" &&
          formatFamily(app.codeFormat) == L"Courier New",
          "print keeps the theme's body and code faces");
    check(facesOf(app, app.textFormat, kHan) == bodyHan &&
          facesOf(app, app.codeFormat, kHan) == codeHan &&
          facesOf(app, app.codeFormat, L"code") == L"Courier New",
          "printed CJK and code land in the faces the screen uses");
    check(app.theme.background.r == 1.0f && app.theme.background.g == 1.0f &&
          app.theme.background.b == 1.0f, "print keeps its white paper palette");

    const float contentW = app.printPreviewPageW - 2 * 72.0f;
    check(app.layoutIndent == 0.0f && std::abs(app.layoutMaxWidth - contentW) < 0.5f,
          "printed text spans the page margins despite a 70% reading width");
    check(!app.headings.empty() && app.headings[0].y < 40.0f,
          "the first page starts at its top margin, not below a title strip");
    // The code blocks wider than the page, each shrunk to the margins
    auto shrunkBlocks = [&] {
        int shrunk = 0;
        check(app.codeBlocks.size() == 3, "the fixture prints its three code blocks");
        for (const auto& block : app.codeBlocks) {
            // The card is the background rect at the block's top-left; long
            // lines widen it past the column
            const auto& b = block.bounds;
            float right = b.right;
            for (const auto& r : app.layoutRects) {
                if (std::abs(r.rect.top - b.top) < 0.5f && std::abs(r.rect.left - b.left) < 0.5f)
                    right = std::max(right, r.rect.right);
            }
            check(std::abs(b.left) < 0.5f, "every code block starts at the left margin");
            if (right <= contentW + 0.5f) {
                check(std::abs(right - contentW) < 0.5f, "a code block ends at the right margin");
                continue;
            }
            ++shrunk;
            bool aligned = false;
            for (const auto& band : app.printShrinkBands) {
                if (b.top >= band.top - 0.5f && b.bottom <= band.bottom + 0.5f)
                    aligned = std::abs(right * band.scale - contentW) < 1.0f;
            }
            check(aligned, "a code block wider than the page shrinks to the same margins");
        }
        return shrunk;
    };
    // Long lines wrap in print as on the page (#324), so no block is too
    // wide for the paper; with the setting off the wide one shrinks as it did
    check(shrunkBlocks() == 0, "with long lines wrapping, no code block has to shrink");
    closePrintPreview(app, app.hwnd);
    app.wrapCode = false;
    openPrintPreview(app, app.hwnd);
    check(shrunkBlocks() == 1, "with wrapping off, the wide code block is the one that shrinks");
    app.wrapCode = true;

    closePrintPreview(app, app.hwnd);
    check(!app.printLayout && app.theme.fontFamily == screenFont &&
          app.layoutIndent == screenIndent && app.layoutMaxWidth == screenWidth,
          "closing the preview restores the screen's theme and column");

    float height = 300.0f;
    ID2D1Bitmap* peek = renderPeekBitmap(app, toWide(app.currentFile), 400.0f, height);
    check(peek != nullptr && !app.printLayout, "the link peek still renders as the screen does");
    if (peek) peek->Release();
}

// #257: the preview's margin presets re-lay the pages out and are saved
void printMargins(App& app) {
    app.printPreviewPaper = 0;
    app.printPreviewLandscape = false;
    openPrintPreview(app, app.hwnd);
    const float pageW = app.printPreviewPageW;
    for (int i : {0, 2, 1}) {
        app.renderTarget->BeginDraw();
        renderPrintPreview(app);
        check(SUCCEEDED(app.renderTarget->EndDraw()), "the print preview renders");
        const D2D1_RECT_F chip = app.printPreviewMarginBtn[i];
        check(chip.right > chip.left, "the preview shows the margin presets");
        const LPARAM point = MAKELPARAM((int)((chip.left + chip.right) / 2),
                                        (int)((chip.top + chip.bottom) / 2));
        handleMouseDown(app, app.hwnd, MK_LBUTTON, point);
        handleMouseUp(app, app.hwnd, 0, point);
        const float margin = PRINT_MARGINS_MM[i] * 96.0f / 25.4f;
        check(app.showPrintPreview && std::abs(app.printMarginMm - PRINT_MARGINS_MM[i]) < 0.01f &&
              std::abs(app.layoutMaxWidth - (pageW - 2 * margin)) < 0.5f,
              "a margin preset re-lays the preview out between its margins");
        check(std::abs(loadSettings().printMarginMm - PRINT_MARGINS_MM[i]) < 0.01f,
              "the chosen margin is saved");
    }
    closePrintPreview(app, app.hwnd);

    // settings.ini takes any margin from 5 to 50 mm and ignores the rest
    const std::filesystem::path ini = std::filesystem::current_path() / L"settings.ini";
    const std::string saved = read(ini);
    for (const auto& [value, expected] : {std::pair<const char*, float>{"15", 15.0f},
                                         {"3", 19.05f}, {"60", 19.05f}, {"abc", 19.05f}}) {
        std::ofstream(ini, std::ios::binary) << "[Settings]\nprintMarginMm=" << value << "\n";
        check(std::abs(loadSettings().printMarginMm - expected) < 0.01f,
              std::string("settings.ini printMarginMm=") + value + " loads as expected");
    }
    std::ofstream(ini, std::ios::binary) << saved;
}

// The body-sized marker can start above a small heading even when their
// baselines align. A page break must keep both complete runs together.
void listMarkerPagination(App& app) {
    const auto fixture = std::filesystem::path(TINTA_PRINT_EXPORT_FIXTURE).parent_path() / "list-block-order.md";
    const std::string source = read(fixture);
    auto doc = app.parser.parse(source);
    check(!source.empty() && doc.success, "list pagination fixture opens and parses");
    if (!doc.success) return;
    app.root = doc.root;
    const float savedMargin = app.printMarginMm;
    app.printPreviewPaper = 0;
    app.printPreviewLandscape = false;
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (float margin : {19.05f, 50.0f}) {
            app.printMarginMm = margin;
            openPrintPreview(app, app.hwnd);
            check(app.showPrintPreview && app.printLayout && app.printPreviewBounds.size() > 1,
                  "list fixture produces native print pages");
            for (const wchar_t* title : {L"Ordered level six heading", L"Unordered level six heading"}) {
                const std::string context = "theme " + std::to_string(theme) + ", margin " + std::to_string(margin) + ", " + utf8(title);
                const size_t offset = app.docText.find(title);
                const App::LayoutTextRun* heading = nullptr;
                for (const auto& run : app.layoutTextRuns)
                    if (offset != std::wstring::npos && run.docLength && run.docStart <= offset && offset < run.docStart + run.docLength)
                        heading = &run;
                // A number is set as text, a bullet drawn (#315)
                const D2D1_RECT_F* marker = nullptr;
                if (heading) for (const auto& run : app.layoutTextRuns)
                    if (!run.docLength && run.pos.x < heading->pos.x &&
                        run.bounds.top < heading->bounds.bottom && run.bounds.bottom > heading->bounds.top)
                        marker = &run.bounds;
                if (heading && !marker) for (const auto& shape : app.layoutShapes)
                    if (shape.rect.right <= heading->pos.x &&
                        shape.rect.top < heading->bounds.bottom && shape.rect.bottom > heading->bounds.top)
                        marker = &shape.rect;
                check(heading && marker, context + ": native heading and marker render");
                if (!heading || !marker) continue;
                int sharedPages = 0;
                for (size_t i = 1; i < app.printPreviewBounds.size(); ++i) {
                    const float top = app.printPreviewBounds[i - 1], bottom = app.printPreviewBounds[i];
                    check(!(marker->top < bottom && bottom < marker->bottom),
                          context + ": no page boundary slices the marker");
                    if (top <= marker->top && marker->bottom <= bottom &&
                        top <= heading->bounds.top && heading->bounds.bottom <= bottom) ++sharedPages;
                }
                check(sharedPages == 1, context + ": marker and first heading line belong wholly to one page");
            }
            closePrintPreview(app, app.hwnd);
        }
    }
    app.printMarginMm = savedMargin;
}

// Pixels of a BGRA image, in a box, with a channel darker than `under`
int darkIn(const std::vector<uint8_t>& pixels, int w, int h, float left, float top, float right, float bottom,
           int under) {
    int n = 0;
    for (int y = std::max(0, (int)std::ceil(top)); y < std::min(h, (int)std::floor(bottom)); ++y) {
        for (int x = std::max(0, (int)std::ceil(left)); x < std::min(w, (int)std::floor(right)); ++x) {
            const uint8_t* p = &pixels[((size_t)y * w + x) * 4];
            if (p[0] < under || p[1] < under || p[2] < under) ++n;
        }
    }
    return n;
}

// The same of the preview's page, the box in page DIPs
int previewDarkIn(const App& app, float left, float top, float right, float bottom, int under) {
    const float fit = app.printPreviewFit;
    return darkIn(app.printPreviewPixels, (int)app.printPreviewPxW, (int)app.printPreviewPxH, left * fit, top * fit,
                  right * fit, bottom * fit, under);
}

// A stretch of the print layout replayed at 1:1 as a page replays it, its
// start `offsetY` down a white bitmap
std::vector<uint8_t> replay(App& app, float yStart, float yEnd, float offsetY, UINT w, UINT h) {
    std::vector<uint8_t> pixels;
    ComPtr<ID2D1Device> device;
    app.deviceContext->GetDevice(&device);
    ComPtr<ID2D1DeviceContext> dc;
    if (!device || FAILED(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc))) return pixels;
    const auto format = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    ComPtr<ID2D1Bitmap1> target, staging;
    dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, format), &target);
    dc->CreateBitmap(D2D1::SizeU(w, h), nullptr, 0,
                     D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, format),
                     &staging);
    if (!target || !staging) return pixels;
    dc->SetTarget(target.Get());
    dc->BeginDraw();
    dc->Clear(D2D1::ColorF(1.0f, 1.0f, 1.0f));
    ComPtr<ID2D1SolidColorBrush> brush;
    dc->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &brush);
    if (brush) drawLayoutRange(app, dc.Get(), brush.Get(), yStart, yEnd, 0.0f, offsetY);
    D2D1_MAPPED_RECT mapped{};
    if (FAILED(dc->EndDraw()) || FAILED(staging->CopyFromBitmap(nullptr, target.Get(), nullptr)) ||
        FAILED(staging->Map(D2D1_MAP_OPTIONS_READ, &mapped))) {
        return pixels;
    }
    pixels.resize((size_t)w * h * 4);
    for (UINT row = 0; row < h; row++)
        memcpy(pixels.data() + (size_t)row * w * 4, mapped.bits + (size_t)row * mapped.pitch, (size_t)w * 4);
    staging->Unmap();
    return pixels;
}

// The first drawing of a dashed link may be a print or export, before
// the reader has painted a single frame (#358).
void nestedFlowchart(App& app) {
    const auto dir = std::filesystem::path(TINTA_PRINT_EXPORT_FIXTURE).parent_path();
    const auto doc = app.parser.parse(read(dir / "mermaid-nested-links-358.md"));
    check(doc.success && doc.root, "nested links fixture parses");
    if (!doc.root) return;
    app.root = doc.root;
    layoutDocument(app);
    check(app.layoutConnectors.size() == 7 && app.codeBlocks.size() == 1 && app.codeBlocks[0].isDiagram,
          "nested subgraphs and all seven connectors reach the renderer");
    const auto dashed = replay(app, 0, app.contentHeight, 0, 1050, 900);
    int count = 0;
    for (auto& link : app.layoutConnectors) {
        if (link.dashed) ++count;
        link.dashed = false;
    }
    const auto solid = replay(app, 0, app.contentHeight, 0, 1050, 900);
    check(count == 2 && !dashed.empty() && dashed.size() == solid.size() && dashed != solid,
          "both dotted routes retain their dash pattern on the first print");

    // Fit used to discard the whole drawing on its final unsuccessful
    // attempt. The surrounding text still appeared, hiding the loss.
    const int originalWidth = app.width;
    app.fitBlocks = {0x80000000u};
    for (int w : {604, 420, 360}) {
        app.width = w;
        layoutDocument(app);
        check(app.layoutConnectors.size() == 7 && app.docText.find(L"Gitea :3000") != std::wstring::npos,
              "Fit keeps the nested diagram and its labels on screen");
        check(!app.codeBlocks.empty() && app.codeBlocks.front().fitActive &&
              app.codeBlocks.front().bounds.right <= app.layoutIndent + app.layoutMaxWidth + 1.0f,
              "Fit fits the linked groups within the reading column");
        check(app.contentWidth <= w + 1.0f, "Fit drops the trial drawing's horizontal scroll range");
    }
    // Several links skip a rank and take outside lanes. If the last
    // attempt is still wide, keep it and let the reader scroll.
    app.width = 300;
    std::string outside = "~~~mermaid\nflowchart TB\nA --> B\nB --> C\n";
    for (int i = 0; i < 10; ++i) outside += "A -->|outside link| C\n";
    app.root = app.parser.parse(outside + "~~~\n").root;
    layoutDocument(app);
    check(app.layoutConnectors.size() == 12 && !app.layoutShapes.empty(),
          "Fit keeps the last drawing even if outside links still overflow");
    app.fitBlocks.clear();
    app.width = originalWidth;

    // When the very first node is nested, both group titles need space
    // above it and below the preceding paragraph.
    app.root = app.parser.parse("Above\n\n```mermaid\nflowchart TB\nsubgraph Outer\n"
                                "subgraph Inner\nA --> B\nend\nend\n```\n").root;
    layoutDocument(app);
    check(!app.codeBlocks.empty() && !app.textRects.empty() &&
          app.codeBlocks.front().bounds.top >= app.textRects.front().rect.bottom,
          "the outer group stays below the preceding paragraph");
    const int width = app.width;
    app.width = 360;
    app.root = app.parser.parse("```mermaid\nflowchart TB\nsubgraph S [Development and production services]\n"
                                "A --> B\nend\nIn --> A\n```\n").root;
    layoutDocument(app);
    check(!app.codeBlocks.empty() && app.codeBlocks.front().bounds.left >= app.layoutIndent - 0.1f,
          "wide group titles remain reachable in a narrow window");
    app.width = width;
}

// The marks at a link's ends and a database's rim (#375), as they are drawn.
// The page and the printer draw what was laid out; HTML and Word build the
// chart's parts anew.
void linkMarks(App& app) {
    const struct {
        const char* link;
        bool start, end;     // what is drawn beside the line, near each end
        int strokes, dots;   // the parts the marks add to a line without any
    } cases[] = {
        {"---", false, false, 0, 0}, {"-->", false, true, 2, 0},  {"<-->", true, true, 4, 0},
        {"==>", false, true, 2, 0},  {"<==>", true, true, 4, 0},  {"<-.->", true, true, 4, 0},
        {"--o", false, true, 0, 1},  {"o--o", true, true, 0, 2},  {"--x", false, true, 2, 0},
        {"x--x", true, true, 4, 0},
    };
    auto count = [](const mermaidext::Built& built, mermaidext::PrimType type) {
        return (int)std::count_if(built.prims.begin(), built.prims.end(), [&](const auto& p) { return p.type == type; });
    };
    const auto bare = buildDiagramPrims(app, "flowchart LR\nA[One] --- B[Two]\n", 1.0f);
    for (const auto& c : cases) {
        const std::string link = c.link, source = "flowchart LR\nA[One] " + link + " B[Two]\n";
        app.root = app.parser.parse("```mermaid\n" + source + "```\n").root;
        layoutDocument(app);
        check(app.layoutConnectors.size() == 1, link + " is one line on the page");
        if (app.layoutConnectors.size() != 1) continue;
        auto& line = app.layoutConnectors.front();
        const auto from = line.points.front(), to = line.points.back();
        const auto drawn = replay(app, 0, app.contentHeight, 0, 1050, 900);
        line.startMark = line.endMark = mermaid::EdgeMark::None;
        const auto plain = replay(app, 0, app.contentHeight, 0, 1050, 900);
        check(!drawn.empty() && drawn.size() == plain.size() && to.x - from.x > line.arrowSize * 4, link + " draws");
        if (drawn.empty() || drawn.size() != plain.size()) continue;
        // Where the marks changed the picture, near the start and near the end
        int atStart = 0, atEnd = 0, elsewhere = 0;
        for (int y = 0; y < 900; ++y) {
            for (int x = 0; x < 1050; ++x) {
                const size_t p = ((size_t)y * 1050 + x) * 4;
                if (std::memcmp(&drawn[p], &plain[p], 4) == 0) continue;
                const bool level = std::fabs(y - from.y) <= line.arrowSize + 1;
                if (level && x >= from.x - 2 && x <= from.x + line.arrowSize * 1.5f) ++atStart;
                else if (level && x >= to.x - line.arrowSize * 1.5f && x <= to.x + 2) ++atEnd;
                else ++elsewhere;
            }
        }
        check((atStart > 8) == c.start && (atEnd > 8) == c.end && elsewhere == 0,
              link + " has its marks at the ends that have one: " + std::to_string(atStart) + " and " +
                  std::to_string(atEnd) + " pixels, " + std::to_string(elsewhere) + " elsewhere");
        const auto built = buildDiagramPrims(app, source, 1.0f);
        check(built.ok && count(built, mermaidext::PrimType::Line) == count(bare, mermaidext::PrimType::Line) + c.strokes &&
                  count(built, mermaidext::PrimType::Ellipse) == count(bare, mermaidext::PrimType::Ellipse) + c.dots,
              link + " has the same marks in HTML and Word");
    }

    // A database: the front of its rim crosses it, and its text is below that
    const std::string source = "flowchart LR\nA[(Orders)] --> B[Two]\n";
    app.root = app.parser.parse("```mermaid\n" + source + "```\n").root;
    layoutDocument(app);
    const auto shape = std::find_if(app.layoutShapes.begin(), app.layoutShapes.end(),
                                    [](const auto& s) { return s.type == App::LayoutShapeType::Path; });
    check(shape != app.layoutShapes.end() && shape->geometry, "a database has an outline of its own on the page");
    if (shape == app.layoutShapes.end()) return;
    const D2D1_RECT_F box = shape->rect;
    const float scale = app.layoutConnectors.front().arrowSize / 8.0f;
    const float front = box.top + 2.0f * mermaid::rimRadius(mermaid::NodeShape::Cylinder, box.right - box.left, scale);
    float text = 0.0f;
    for (const auto& run : app.layoutTextRuns)
        if (run.bounds.left > box.left && run.bounds.right < box.right) text = std::max(text, run.bounds.top);
    check(text >= front - 0.5f, "its text is below the rim on the page");
    const auto pixels = replay(app, 0, app.contentHeight, 0, 1050, 900);
    auto light = [&](float x, float y) {
        const size_t p = ((size_t)std::lround(y) * 1050 + (size_t)std::lround(x)) * 4;
        return pixels.empty() ? 0 : pixels[p] + pixels[p + 1] + pixels[p + 2];
    };
    const float middle = (box.left + box.right) * 0.5f;
    const int fill = light(middle, (box.top + front) * 0.5f);
    int contrast = 0;
    for (float y = front - 2; y <= front + 1.5f; y += 1) contrast = std::max(contrast, std::abs(light(middle, y) - fill));
    check(contrast > 60, "the front of the rim is drawn across it");
    const auto built = buildDiagramPrims(app, source, 1.0f);
    const auto rim = std::find_if(built.prims.begin(), built.prims.end(),
                                  [](const auto& p) { return p.type == mermaidext::PrimType::Ellipse; });
    const auto words = std::find_if(built.prims.begin(), built.prims.end(), [](const auto& p) {
        return p.type == mermaidext::PrimType::Text && p.text.find("Orders") != std::string::npos;
    });
    check(built.ok && count(built, mermaidext::PrimType::Polygon) == 1 && rim != built.prims.end() &&
              words != built.prims.end() && words->y1 >= rim->y2 - 0.5f,
          "and in HTML and Word it is an outline, a rim and the text below it");
}

// A block wider than the paper prints shrunk, and its pages are cut by the
// size it prints at. They were cut by the size it was laid out in: what lay
// below the cut was drawn on neither page, and the paper below the drawing
// could take a page of its own (#375).
void shrunkBlockPages(App& app) {
    const auto dir = std::filesystem::path(TINTA_PRINT_EXPORT_FIXTURE).parent_path();
    const std::string source = read(dir / "mermaid-links-375.md");
    const size_t from = source.find("```mermaid"), to = source.find("## Every link");
    check(from != std::string::npos && to != std::string::npos, "the links fixture has the reported chart first");
    if (from == std::string::npos || to == std::string::npos) return;
    const std::string reported = "# As reported\n\n" + source.substr(from, to - from);
    // The same chart after text, longer than a page even shrunk, and a table
    std::string tall = "```mermaid\nflowchart TD\n";
    for (int i = 0; i < 4; ++i) tall += "S0 --> W" + std::to_string(i) + "[A wide neighbour, number " + std::to_string(i) + "]\n";
    for (int i = 0; i < 40; ++i) tall += "S" + std::to_string(i) + "[Step number " + std::to_string(i) + " of a long wide chart] --> S" + std::to_string(i + 1) + "\n";
    tall += "```\n";
    std::string above;
    for (int i = 0; i < 9; ++i) above += "A line of text above the chart.\n\n";
    auto wideTable = [](int columns, int rows) {
        std::string table = "|";
        for (int i = 0; i < columns; ++i) table += " Column number " + std::to_string(i) + " |";
        table += "\n|";
        for (int i = 0; i < columns; ++i) table += "---|";
        for (int row = 0; row < rows; ++row) {
            table += "\n|";
            for (int i = 0; i < columns; ++i) table += " cell " + std::to_string(row) + "-" + std::to_string(i) + " |";
        }
        return table + "\n";
    };
    const std::string table = wideTable(30, 24);
    // A callout and its table shrink as one block. Its rows are of one line
    // each, every other one tinted
    std::string callout = "> [!NOTE]\n> Before it.\n>\n> |";
    for (int i = 0; i < 16; ++i) callout += " Quantity" + std::to_string(i) + " |";
    callout += "\n> |";
    for (int i = 0; i < 16; ++i) callout += "---|";
    for (int row = 0; row < 70; ++row) {
        callout += "\n> |";
        for (int i = 0; i < 16; ++i) callout += " " + std::to_string(row * 100 + i) + " |";
    }
    callout += "\n";
    struct Case { const char* name; std::string text; int pages; };
    const Case cases[] = {
        {"the reported chart", reported, 1},
        // Text keeps its distance from where the block would have ended
        {"the reported chart and a line", reported + "\nThe last line.\n", 2},
        {"the reported chart after text", above + reported + "\nThe last line.\n", 2},
        {"a chart longer than a page", tall + "\nThe last line.\n", 0},
        {"a chart longer than a page, a line on", "One line.\n\n" + tall, 0},
        {"a chart longer than a page at the end", tall, 0},
        {"a wide table", above + table + "\nThe last line.\n", 0},
        {"a wide table at the end", table, 0},
        {"a callout longer than a page", callout + "\nThe last line.\n", 0},
        {"a callout longer than a page, a line on", "One line.\n\n" + callout, 0},
        {"a callout longer than a page, two lines on", "One line.\n\nAnd another.\n\n" + callout, 0},
    };
    const float savedMargin = app.printMarginMm;
    app.printPreviewPaper = 0;
    app.printPreviewLandscape = false;
    app.printMarginMm = 19.05f;
    applyTheme(app, 5);
    for (const Case& item : cases) {
        const std::string name = item.name;
        auto doc = app.parser.parse(item.text);
        check(doc.success && doc.root, name + " parses");
        if (!doc.root) continue;
        app.root = doc.root;
        openPrintPreview(app, app.hwnd);
        const auto& frames = app.printPreviewFrames;
        const auto& bands = app.printShrinkBands;
        check(app.showPrintPreview && !bands.empty() && !frames.empty(), name + " prints shrunk");
        if (bands.empty() || frames.empty()) {
            closePrintPreview(app, app.hwnd);
            continue;
        }
        const float margin = app.printPreviewMarginMm * 96.0f / 25.4f;
        const float pageW = app.printPreviewPageW, pageH = app.printPreviewPageH;
        const float contentH = pageH - margin * 2;
        if (item.pages) check((int)frames.size() == item.pages, name + " takes " + std::to_string(item.pages) + " page(s), not " + std::to_string(frames.size()));
        check(bands.front().scale < 0.95f && bands.back().bottom > contentH, name + " is shrunk from a height the page would cut");

        // Where the block that holds it prints a part of the page
        auto printed = [&](const D2D1_RECT_F& at) {
            for (const auto& band : bands) {
                if (at.top < band.top - 0.5f || at.bottom > band.bottom + 0.5f) continue;
                return D2D1::RectF(at.left * band.scale, band.top + (at.top - band.top) * band.scale,
                                   at.right * band.scale, band.top + (at.bottom - band.top) * band.scale);
            }
            return at;
        };
        // Every line of text is on one page, where the block prints it
        std::vector<std::vector<D2D1_RECT_F>> texts(frames.size());
        int lost = 0;
        for (const auto& run : app.layoutTextRuns) {
            if (!run.layout || run.bounds.right <= run.bounds.left) continue;
            const D2D1_RECT_F at = printed(run.bounds);
            bool placed = false;
            for (size_t i = 0; i < frames.size() && !placed; ++i) {
                if (at.top < frames[i].yStart - 0.5f || at.bottom > frames[i].yEnd + 0.5f) continue;
                texts[i].push_back({frames[i].x + at.left, frames[i].y + at.top - frames[i].yStart,
                                    frames[i].x + at.right, frames[i].y + at.bottom - frames[i].yStart});
                placed = texts[i].back().bottom <= pageH - margin + 0.5f;
            }
            if (!placed) ++lost;
        }
        check(lost == 0, name + ": " + std::to_string(lost) + " line(s) lie across a cut or below a page");
        // Nor is a row's tint cut above its first line or below its last,
        // which would leave a sliver of it on the other page
        int slivers = 0;
        for (const auto& rect : app.layoutRects) {
            const D2D1_RECT_F box = printed(rect.rect);
            for (size_t i = 1; i < frames.size(); ++i) {
                const float cut = frames[i].yStart;
                if (rect.color.a <= 0.0f || box.top > cut - 0.1f || box.bottom < cut + 0.1f) continue;
                bool before = false, after = false;
                for (const auto& run : app.layoutTextRuns) {
                    const D2D1_RECT_F line = printed(run.bounds);
                    if (line.top < box.top || line.bottom > box.bottom || line.right <= box.left || line.left >= box.right) continue;
                    before = before || line.bottom < cut + 0.1f;
                    after = after || line.top > cut - 0.1f;
                }
                if (before != after) ++slivers;
            }
        }
        check(slivers == 0, name + ": " + std::to_string(slivers) + " row(s) leave a sliver of their tint on another page");
        for (size_t i = 0; i < frames.size(); ++i) {
            printPreviewSetPage(app, (int)i);
            const std::string page = name + ", page " + std::to_string(i + 1);
            check(!texts[i].empty() && previewDarkIn(app, margin, margin, pageW - margin, pageH - margin, 160) > 20,
                  page + " is not blank");
            check(previewDarkIn(app, 0, pageH - margin + 1, pageW, pageH, 252) == 0, page + " prints nothing below its margin");
            int missing = 0;
            for (const auto& at : texts[i])  // at a third of its size a lone "-" is a light grey
                if (previewDarkIn(app, at.left - 1, at.top - 1, at.right + 1, at.bottom + 1, bands.front().scale < 0.5f ? 240 : 190) == 0) ++missing;
            check(missing == 0, page + ": " + std::to_string(missing) + " of " + std::to_string(texts[i].size()) + " lines are not drawn");
        }
        closePrintPreview(app, app.hwnd);
    }

    // A document that ends in a shrunk block ends where that is drawn, also
    // when this is at the very foot of a page: no page comes after it
    int blank = 0, atFoot = 0;
    for (int steps = 14; steps < 60; ++steps) {
        std::string chart = "```mermaid\nflowchart TD\n";
        for (int i = 0; i < 4; ++i) chart += "S0 --> W" + std::to_string(i) + "[A wide neighbour, number " + std::to_string(i) + "]\n";
        for (int i = 0; i < steps; ++i) chart += "S" + std::to_string(i) + " --> S" + std::to_string(i + 1) + "\n";
        auto doc = app.parser.parse(chart + "```\n");
        app.root = doc.root;
        openPrintPreview(app, app.hwnd);
        const auto& frames = app.printPreviewFrames;
        if (!app.printShrinkBands.empty() && !frames.empty()) {
            const auto& band = app.printShrinkBands.back();
            const float end = band.top + (band.bottom - band.top) * band.scale;
            const float contentH = app.printPreviewPageH - app.printPreviewMarginMm * 96.0f / 25.4f * 2;
            const float foot = std::fmod(end, contentH);
            atFoot += foot > contentH - 40.0f;
            blank += frames.back().yStart >= end - 0.5f;
        }
        closePrintPreview(app, app.hwnd);
    }
    check(atFoot > 0, "some of the charts end at the foot of a page: " + std::to_string(atFoot));
    check(blank == 0, "no page comes after a chart that ends there: " + std::to_string(blank) + " do");
    app.printMarginMm = savedMargin;
}

// A fenced block longer than the page is left runs over the break. The cut
// falls between two rows, so the row above ends exactly where the next page
// starts: it belongs to the page before only, and neither page draws into
// its margins - the card stops at the cut, as a column's does.
void codeBlockPageBreak(App& app) {
    const auto fixture = std::filesystem::path(TINTA_PRINT_EXPORT_FIXTURE).parent_path() / "code-block-page-break.md";
    const std::string source = read(fixture);
    auto doc = app.parser.parse(source);
    check(!source.empty() && doc.success, "code block page break fixture opens and parses");
    if (!doc.success) return;
    app.root = doc.root;
    const float savedMargin = app.printMarginMm;
    app.printPreviewPaper = 0;
    app.printPreviewLandscape = false;
    const int ink = 160, notPaper = 252;  // text; anything but the white page
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (float marginMm : {19.05f, 25.4f}) {
            const std::string context = "theme " + std::to_string(theme) + ", margin " + std::to_string(marginMm);
            app.printMarginMm = marginMm;
            app.showTabSwitcher = true;
            keystroke(app, 'P', {true});
            const int pages = (int)app.printPreviewBounds.size() - 1;
            check(app.showPrintPreview && app.printLayout && pages >= 3, context + ": the fixture runs to three pages");
            handleMouseWheel(app, app.hwnd, MAKEWPARAM(0, (WORD)-WHEEL_DELTA), 0);
            check(!app.showTabSwitcher && app.printPreviewPage == 1, "print preview owns the wheel after Ctrl+P");
            printPreviewSetPage(app, 0);
            const float margin = app.printPreviewMarginMm * 96.0f / 25.4f;
            const float pageW = app.printPreviewPageW, pageH = app.printPreviewPageH;
            const auto& bounds = app.printPreviewBounds;

            // A page's clip holds its stretch and the padding a cut card
            // closes and opens with, and no more; all of it between the margins
            const float cardPad = 16.0f;
            bool clipped = (int)app.printPreviewFrames.size() == pages;
            for (const auto& frame : app.printPreviewFrames) {
                const float bottom = frame.y + (frame.yEnd - frame.yStart);
                clipped = clipped && frame.clip.left <= 0.0f && frame.clip.right >= pageW &&
                          std::abs(frame.clip.top - margin) < 0.01f && frame.y >= margin - 0.01f &&
                          frame.y <= margin + cardPad + 0.01f && frame.clip.bottom >= bottom - 0.01f &&
                          frame.clip.bottom <= bottom + cardPad + 0.01f &&
                          (frame.yEnd > app.contentHeight || frame.clip.bottom <= pageH - margin + 0.01f);
            }
            check(clipped, context + ": every page's stretch is clipped to itself, between the margins");

            int rowCuts = 0;
            for (int i = 1; i < pages; ++i) {
                const float cut = bounds[i];
                const std::string at = context + ", pages " + std::to_string(i) + " and " + std::to_string(i + 1);
                bool whole = true;
                for (const auto& run : app.layoutTextRuns)
                    whole = whole && !(run.bounds.top < cut - 0.01f && run.bounds.bottom > cut + 0.01f);
                check(whole, at + ": no row straddles the cut");

                const App::CodeBlockInfo* block = nullptr;
                for (const auto& candidate : app.codeBlocks)
                    if (candidate.bounds.top < cut && cut < candidate.bounds.bottom) block = &candidate;
                if (!block) continue;
                // The rows on either side of the cut, each the union of its runs
                D2D1_RECT_F above{}, below{};
                bool hasAbove = false, hasBelow = false;
                auto unite = [](D2D1_RECT_F& box, bool& has, const D2D1_RECT_F& r) {
                    box = has ? D2D1::RectF(std::min(box.left, r.left), r.top, std::max(box.right, r.right), r.bottom) : r;
                    has = true;
                };
                for (const auto& run : app.layoutTextRuns) {
                    if (!run.layout || run.bounds.right <= run.bounds.left) continue;
                    if (run.bounds.top < block->bounds.top || run.bounds.bottom > block->bounds.bottom) continue;
                    if (std::abs(run.bounds.bottom - cut) < 0.01f) unite(above, hasAbove, run.bounds);
                    if (std::abs(run.bounds.top - cut) < 0.01f) unite(below, hasBelow, run.bounds);
                }
                if (!hasAbove || !hasBelow) continue;  // a blank row beside the cut
                ++rowCuts;

                // Either side of the cut as its page replays it, the cut 80 px down
                const float rowH = above.bottom - above.top, at80 = 80.0f;
                const UINT w = (UINT)pageW, h = 160;
                const std::vector<uint8_t> before = replay(app, bounds[i - 1], cut, at80 - (cut - bounds[i - 1]), w, h);
                const std::vector<uint8_t> after = replay(app, cut, bounds[i + 1], at80, w, h);
                check(!before.empty() && !after.empty(), at + ": both sides of the cut replay");
                if (before.empty() || after.empty()) continue;
                check(darkIn(before, w, h, above.left, at80 - rowH + 1, above.right, at80 - 1, ink) > 0,
                      at + ": the row above the cut closes its page");
                check(darkIn(before, w, h, below.left, at80 + 1, below.right, at80 + rowH - 1, ink) == 0,
                      at + ": the row under the cut is not drawn on the page before");
                check(darkIn(after, w, h, below.left, at80 + 1, below.right, at80 + rowH - 1, ink) > 0,
                      at + ": the row under the cut opens the next page");
                check(darkIn(after, w, h, above.left, at80 - rowH + 1, above.right, at80 - 1, ink) == 0,
                      at + ": the row above the cut is not drawn again over the next page");

                // On the pages: the card runs to the cut and closes under it
                // with its padding, and opens the next page with its padding
                // over the first row, all inside the page's text area
                const auto& foot = app.printPreviewFrames[i - 1];
                const auto& head = app.printPreviewFrames[i];
                const float cutY = foot.y + (cut - foot.yStart), lead = head.y - margin;
                const float cardX = margin + block->bounds.left + 3.0f;
                const float textX = margin + below.left, textR = margin + below.right;
                check(foot.clip.bottom > cutY + 4.0f && lead > 4.0f,
                      at + ": the page under the cut keeps room for the card's padding on both sides");
                printPreviewSetPage(app, i - 1);
                check(previewDarkIn(app, cardX, cutY - 5.0f, cardX + 8.0f, cutY - 1.0f, notPaper) > 0,
                      at + ": the card runs down to the cut");
                check(previewDarkIn(app, cardX, cutY + 1.0f, cardX + 8.0f, foot.clip.bottom - 3.0f, notPaper) > 0 &&
                          previewDarkIn(app, textX, cutY + 1.0f, textR, foot.clip.bottom - 1.0f, ink) == 0,
                      at + ": the card closes under the cut with its padding, and no row is drawn there");
                check(previewDarkIn(app, cardX, foot.clip.bottom + 2.0f, cardX + 8.0f, foot.clip.bottom + 8.0f, notPaper) == 0,
                      at + ": nothing of the card is drawn under its closing edge");
                printPreviewSetPage(app, i);
                check(previewDarkIn(app, cardX, margin + 3.0f, cardX + 8.0f, margin + lead - 1.0f, notPaper) > 0 &&
                          previewDarkIn(app, textX, margin, textR, head.y - 1.0f, ink) == 0,
                      at + ": the card opens the next page with its padding over the first row");
            }
            check(rowCuts >= 1, context + ": a page break falls between two rows of a code block");

            for (int page = pages - 1; page >= 0; --page) {
                printPreviewSetPage(app, page);
                check(previewDarkIn(app, 0, 0, pageW, margin - 1, notPaper) == 0 &&
                          previewDarkIn(app, 0, pageH - margin + 1, pageW, pageH, notPaper) == 0,
                      context + ": page " + std::to_string(page + 1) + " prints nothing in its top and bottom margins");
                check(previewDarkIn(app, margin, margin, pageW - margin, pageH - margin, ink) > 100,
                      context + ": page " + std::to_string(page + 1) + " carries text");
            }
            closePrintPreview(app, app.hwnd);
        }
    }
    app.printMarginMm = savedMargin;
}

// With line wrap off, a code block with a line too long for the paper prints
// shrunk, higher up than it was laid out. Its card closes at a page break and
// opens after it around the rows as they print, and the rows a break leaves
// on either page are counted there. The block grows and moves down a row at a
// time, so the break comes to each row near its start and its end.
void shrunkCardPages(App& app) {
    const float savedMargin = app.printMarginMm;
    app.printPreviewPaper = 0;
    app.printPreviewLandscape = false;
    app.printMarginMm = 19.05f;
    app.wrapCode = false;
    applyTheme(app, 5);
    const int ink = 160, notPaper = 252;  // text; anything but the white page
    int cuts = 0, few = 0, outside = 0, unclosed = 0, unopened = 0, loose = 0, lined = 0;
    auto pages = [&](int rowsAbove, int rows) {
        const std::string name = std::to_string(rowsAbove) + " rows above, " + std::to_string(rows) + " rows";
        std::string text = "Code.\n\n";
        if (rowsAbove) text += "```text\n";
        for (int i = 0; i < rowsAbove; ++i) text += "above " + std::to_string(i) + "\n";
        if (rowsAbove) text += "```\n\n";
        text += "```text\n";
        for (int i = 0; i < rows; ++i) text += "row " + std::to_string(i) + (i == 1 ? std::string(120, '-') + " far too long" : "") + "\n";
        auto doc = app.parser.parse(text + "```\n\nThe last line.\n");
        check(doc.success && doc.root, name + ": the code parses");
        if (!doc.root) return;
        app.root = doc.root;
        openPrintPreview(app, app.hwnd);
        const auto& frames = app.printPreviewFrames;
        const bool shrunk = app.printShrinkBands.size() == 1 && !app.codeBlocks.empty() && app.printShrinkBands[0].scale < 0.8f;
        check(shrunk, name + ": the block prints shrunk");
        if (shrunk) {
            const auto band = app.printShrinkBands[0];
            const D2D1_RECT_F card = app.codeBlocks.back().bounds;
            auto printed = [&](float y) { return band.top + (y - band.top) * band.scale; };
            const float margin = app.printPreviewMarginMm * 96.0f / 25.4f;
            const float pad = 6.0f * band.scale, cardX = margin + (card.left + 4.0f) * band.scale;
            for (size_t i = 1; i < frames.size(); ++i) {
                const float cut = frames[i].yStart;
                if (printed(card.top) > cut - 0.1f || printed(card.bottom) < cut + 0.1f) continue;
                ++cuts;
                int before = 0, after = 0;
                float lastRow = 0.0f, firstRow = app.printPreviewPageH;
                for (const auto& run : app.layoutTextRuns) {
                    if (!run.layout || run.bounds.top < card.top || run.bounds.bottom > card.bottom || run.bounds.left > card.left + 40.0f) continue;
                    const float top = printed(run.bounds.top), bottom = printed(run.bounds.bottom);
                    if (bottom <= cut + 0.1f) {
                        ++before;
                        lastRow = std::max(lastRow, frames[i - 1].y + bottom - frames[i - 1].yStart);
                    } else if (top >= cut - 0.1f) {
                        ++after;
                        firstRow = std::min(firstRow, frames[i].y + top - cut);
                    }
                }
                few += before < 2 || after < 2;
                const float closes = frames[i - 1].clip.bottom;
                outside += closes > app.printPreviewPageH - margin + 0.1f;
                // The card with no row in its padding, and its edge line,
                // which is darker than the card
                auto padded = [&](float top, float bottom) {
                    return bottom - top >= pad && previewDarkIn(app, cardX, top, cardX + 200.0f, bottom, notPaper) > 200 &&
                           previewDarkIn(app, cardX, top, cardX + 200.0f, bottom, ink) == 0;
                };
                auto line = [&](float at) { return previewDarkIn(app, cardX + 20.0f, at - 4.0f, cardX + 200.0f, at + 4.0f, 240) > 100; };
                printPreviewSetPage(app, (int)i - 1);
                unclosed += !padded(lastRow, closes) || previewDarkIn(app, cardX, lastRow - 6.0f, cardX + 6.0f, lastRow, notPaper) == 0;
                loose += previewDarkIn(app, 0.0f, closes + 1.5f, app.printPreviewPageW, app.printPreviewPageH, notPaper) > 0;
                lined += line(closes);
                printPreviewSetPage(app, (int)i);
                unopened += !padded(margin, firstRow) || !line(margin) ||
                            previewDarkIn(app, cardX, firstRow, cardX + 6.0f, firstRow + 6.0f, notPaper) == 0;
            }
        }
        closePrintPreview(app, app.hwnd);
    };
    // A shrunk block that starts lower on the page moves to the next whole
    for (int rows = 80; rows <= 92; ++rows) pages(0, rows);
    for (int rows = 66; rows <= 80; ++rows) pages(4, rows);
    for (int rows = 56; rows <= 72; ++rows) pages(9, rows);
    pages(0, 180);
    const std::string of = " of " + std::to_string(cuts) + " cuts through a shrunk block";
    check(cuts >= 20, std::to_string(cuts) + " page breaks go through the shrunk blocks");
    check(few == 0, std::to_string(few) + of + " leave less than two rows on a page");
    check(outside == 0, std::to_string(outside) + of + " close the card below the page's margin");
    check(unclosed == 0, std::to_string(unclosed) + of + " do not close the card under its last row");
    check(loose == 0, std::to_string(loose) + of + " print something under the closed card");
    check(unopened == 0, std::to_string(unopened) + of + " do not open the card over its first row");
    // The preview is smaller than the paper and can round one of them away
    check(lined * 2 > cuts, std::to_string(lined) + of + " have the card's line along its closing edge");
    app.wrapCode = true;
    app.printMarginMm = savedMargin;
}

// The page-edge fixture's second code block: its card and its first and
// last rows
struct EdgeBlock {
    bool ok = false;
    D2D1_RECT_F card{}, first{}, last{};
};

EdgeBlock edgeBlock(const App& app) {
    EdgeBlock block;
    if (app.codeBlocks.size() != 2) return block;
    block.card = app.codeBlocks[1].bounds;
    for (const auto& run : app.layoutTextRuns) {
        if (!run.layout || run.bounds.top < block.card.top || run.bounds.bottom > block.card.bottom) continue;
        if (!block.ok || run.bounds.top < block.first.top) block.first = run.bounds;
        if (!block.ok || run.bounds.top > block.last.top) block.last = run.bounds;
        block.ok = true;
    }
    return block;
}

// The smallest painted box around a run
const App::LayoutRect* boxAround(const App& app, const D2D1_RECT_F& run) {
    const App::LayoutRect* best = nullptr;
    for (const auto& rect : app.layoutRects) {
        const D2D1_RECT_F& r = rect.rect;
        if (rect.color.a <= 0.0f || r.top > run.top || r.bottom < run.bottom || r.left > run.left || r.right <= run.left) continue;
        if (!best || r.bottom - r.top < best->rect.bottom - best->rect.top) best = &rect;
    }
    return best;
}

// Pages are clipped to their stretch, so a break keeps a box's edges with
// its first and last lines: the foot of the first page is moved through a
// code block's card and a table's header band by the margin alone (the
// fixture's lines are too short to wrap again), and the break is read back.
void boxEdgesAtPageBreak(App& app) {
    const auto fixture = std::filesystem::path(TINTA_PRINT_EXPORT_FIXTURE).parent_path() / "code-block-page-edge.md";
    const std::string source = read(fixture);
    auto doc = app.parser.parse(source);
    check(!source.empty() && doc.success, "page edge fixture opens and parses");
    if (!doc.success) return;
    app.root = doc.root;
    applyTheme(app, 0);
    const float savedMargin = app.printMarginMm;
    app.printPreviewPaper = 0;
    app.printPreviewLandscape = false;
    app.printMarginMm = 19.05f;
    openPrintPreview(app, app.hwnd);
    const EdgeBlock at = edgeBlock(app);
    const float pageH = app.printPreviewPageH;
    D2D1_RECT_F band{}, bandText{};
    const size_t header = app.docText.find(L"Band");
    for (const auto& run : app.layoutTextRuns) {
        if (header == std::wstring::npos || !run.docLength || run.docStart > header || header >= run.docStart + run.docLength) continue;
        if (const App::LayoutRect* box = boxAround(app, run.bounds)) {
            band = box->rect;
            bandText = run.bounds;
        }
    }
    closePrintPreview(app, app.hwnd);
    check(at.ok && at.first.top > at.card.top + 4.0f && at.last.bottom < at.card.bottom - 4.0f && at.last.top > at.first.bottom,
          "the fixture's second block has rows inside a padded card");
    check(bandText.top > band.top + 2.0f && band.bottom < at.card.top, "the table's header is set on a padded band");
    if (!at.ok) return;

    // A cut leaves at least two of the card's rows on either page: one
    // alone on a page moves with the rest, or brings its neighbour along
    const float rowH = at.first.bottom - at.first.top, lastButOne = at.last.top - rowH;
    struct Case { const char* name; float foot, cut; };
    const Case cases[] = {
        {"the header band's top padding", (band.top + bandText.top) / 2, band.top},
        {"the card's top padding", (at.card.top + at.first.top) / 2, at.card.top},
        {"the card's first row", at.first.top + rowH / 2, at.card.top},
        {"the card's second row", at.first.bottom + rowH / 2, at.card.top},
        {"the card's third row", at.first.bottom + rowH * 1.5f, at.card.top},
        {"the card's last row", at.last.top + rowH / 2, lastButOne},
        {"the card's bottom padding", (at.last.bottom + at.card.bottom) / 2, lastButOne},
        {"the gap under the card", at.card.bottom + 3.0f, at.card.bottom + 3.0f},
    };
    for (const Case& c : cases) {
        const std::string name = std::string("the page's foot in ") + c.name;
        app.printMarginMm = (pageH - c.foot) / 2.0f * 25.4f / 96.0f;
        const bool inRange = app.printMarginMm >= 5.0f && app.printMarginMm <= 50.0f;
        check(inRange, name + ": a margin of " + std::to_string(app.printMarginMm) + " mm puts it there");
        if (!inRange) continue;
        openPrintPreview(app, app.hwnd);
        const EdgeBlock now = edgeBlock(app);
        const bool laidOut = app.showPrintPreview && app.printPreviewBounds.size() > 2 && now.ok &&
                             std::abs(now.card.top - at.card.top) < 0.01f && std::abs(now.card.bottom - at.card.bottom) < 0.01f;
        check(laidOut, name + ": the lines stay as they were at this margin");
        if (laidOut) {
            const float cut = app.printPreviewBounds[1];
            check(std::abs(cut - c.cut) < 0.05f,
                  name + ": the page breaks at " + std::to_string(c.cut) + ", not " + std::to_string(cut));
            if (std::abs(c.cut - at.card.top) < 0.01f && std::abs(cut - c.cut) < 0.05f) {
                // The block opens the next page whole: padding, then its first row
                const float margin = app.printPreviewMarginMm * 96.0f / 25.4f, pad = at.first.top - at.card.top;
                printPreviewSetPage(app, 1);
                check(previewDarkIn(app, margin + at.first.left, margin + 3.0f, margin + at.first.right, margin + pad - 1.0f, 160) == 0 &&
                          previewDarkIn(app, margin + at.first.left, margin + pad, margin + at.first.right, margin + pad + rowH, 160) > 0 &&
                          previewDarkIn(app, margin + at.card.left + 3.0f, margin + 3.0f, margin + at.card.left + 9.0f, margin + pad - 1.0f, 252) > 0,
                      name + ": the card opens the next page with its top padding");
            }
        }
        closePrintPreview(app, app.hwnd);
    }
    app.printMarginMm = savedMargin;
}

// A box of few lines can hold tall pictures. Keeping two of its lines on
// each page must not pull a break so far up that the page is cut at its foot
// instead, through a picture or a line of text.
void picturesInBoxes(App& app) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::current_path() / "pictures-in-boxes";
    fs::create_directories(dir);
    // A style prints its colours when it has a rule for print
    std::ofstream(dir / "tinta.css") << "blockquote.alert-note { background-color: #dfe9f7; padding: 12px 16px; }\n"
                                        "@media print { blockquote { color: #222222; } }\n";
    auto picture = [&](const char* name, int width, int height) {
        const int row = (width * 3 + 3) / 4 * 4;
        std::string file(54 + (size_t)row * height, '\x60');
        std::fill(file.begin(), file.begin() + 54, '\0');
        auto put = [&](size_t at, unsigned value) { for (int i = 0; i < 4; ++i) file[at + i] = (char)(value >> (8 * i)); };
        file[0] = 'B', file[1] = 'M', file[26] = 1, file[28] = 24;
        put(2, (unsigned)file.size()), put(10, 54), put(14, 40), put(18, (unsigned)width), put(22, (unsigned)height);
        std::ofstream(dir / name, std::ios::binary) << file;
    };
    picture("short.bmp", 560, 260);
    picture("tall.bmp", 560, 600);
    struct Case { const char* name; const char* text; size_t pictures; };
    const Case cases[] = {
        {"two pictures and a line", "> [!NOTE]\n> ![a](short.bmp)\n>\n> ![b](tall.bmp)\n>\n> The last line.\n", 2},
        {"a picture between the last two lines",
         "> [!NOTE]\n> The first line.\n>\n> The line above.\n>\n> ![a](tall.bmp)\n>\n> The last line.\n", 1},
    };
    applyTheme(app, 0);
    const float savedMargin = app.printMarginMm;
    app.printPreviewPaper = 0;
    app.printPreviewLandscape = false;
    for (const Case& c : cases) {
        const fs::path file = dir / "boxed.md";
        std::ofstream(file, std::ios::binary) << "# Pictures in a box\n\nBefore the box.\n\nStill before it.\n\n" << c.text << "\nAfter it.\n";
        check(openDocumentInViewer(app, file.wstring()), std::string(c.name) + ": the document opens");
        int cutBoxes = 0;
        for (float mm = 12.0f; mm <= 30.0f; mm += 0.5f) {
            app.printMarginMm = mm;
            openPrintPreview(app, app.hwnd);
            const std::string at = std::string(c.name) + ", margin " + std::to_string(mm);
            check(app.layoutBitmaps.size() == c.pictures, at + ": the pictures are laid out");
            for (size_t i = 1; i + 1 < app.printPreviewBounds.size(); ++i) {
                const float cut = app.printPreviewBounds[i];
                auto crosses = [&](const D2D1_RECT_F& r) { return r.top < cut - 0.5f && r.bottom > cut + 0.5f; };
                for (const auto& rect : app.layoutRects) cutBoxes += rect.color.a > 0.0f && crosses(rect.rect);
                for (const auto& bitmap : app.layoutBitmaps) check(!crosses(bitmap.destRect), at + ": no picture is cut in two");
                for (const auto& run : app.layoutTextRuns) check(!crosses(run.bounds), at + ": no line of text is cut in two");
            }
            closePrintPreview(app, app.hwnd);
        }
        check(cutBoxes > 0, std::string(c.name) + ": some pages end inside the box");
    }
    app.printMarginMm = savedMargin;
}

// #256: Word names the faces the screen draws CJK in
void wordFonts(App& app, const std::filesystem::path& dir) {
    const std::wstring bodyHan = facesOf(app, app.textFormat, kHan);
    const std::wstring codeHan = facesOf(app, app.codeFormat, kHan);
    check(exportDocxFile(app, (dir / L"theme-fonts.docx").wstring()), "the Word export succeeds");
    std::string docx = read(dir / L"theme-fonts.docx");
    check(docx.find("<w:rPrDefault><w:rPr>" + rFonts(L"SimSun", bodyHan)) != std::string::npos,
          "Word sets body CJK in the theme's CJK face");
    // Word in Chinese reads CJK from the Normal style, not the defaults
    check(docx.find("w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:rPr>" + rFonts(L"SimSun", bodyHan)) !=
              std::string::npos,
          "the Normal style names the body faces too");
    const std::string code = rFonts(L"Courier New", codeHan);
    const size_t first = docx.find(code);
    check(first != std::string::npos && docx.find(code, first + 1) != std::string::npos,
          "Word sets code blocks and inline code CJK in the face the screen falls back to");

    const D2DTheme saved = app.theme;
    app.theme.fontFamily = L"Georgia";
    app.theme.headingFontFamily = L"Cambria";
    updateTextFormats(app);
    const std::wstring latinHan = facesOf(app, app.textFormat, kHan);
    const std::wstring headingHan = facesOf(app, app.headingFormats[0], kHan);
    check(latinHan != L"Georgia" && !latinHan.empty(), "a Latin body face falls back for CJK");
    check(exportDocxFile(app, (dir / L"latin-fonts.docx").wstring()), "the Latin-face export succeeds");
    docx = read(dir / L"latin-fonts.docx");
    check(docx.find("<w:rPrDefault><w:rPr>" + rFonts(L"Georgia", latinHan)) != std::string::npos &&
              docx.find("w:styleId=\"Normal\"><w:name w:val=\"Normal\"/><w:rPr>" + rFonts(L"Georgia", latinHan)) !=
                  std::string::npos,
          "a Latin body face names the CJK face the screen falls back to");
    check(docx.find("<w:outlineLvl w:val=\"0\"/></w:pPr><w:rPr>" + rFonts(L"Cambria", headingHan)) !=
              std::string::npos,
          "headingfont= reaches Word's heading styles");

    // #314: settings.ini's cjkFont= comes before Tinta's own CJK faces, on
    // the screen and in Word; one not installed leaves them as they were
    auto preferCjk = [&](const wchar_t* face) {
        app.cjkFont = face;
        if (app.fontFallback) app.fontFallback->Release();
        app.fontFallback = nullptr;
        updateTextFormats(app);
    };
    preferCjk(L"SimSun");
    check(latinHan != L"SimSun" && facesOf(app, app.textFormat, kHan) == L"SimSun",
          "cjkFont= draws CJK beside a Latin body face");
    check(exportDocxFile(app, (dir / L"cjk-font.docx").wstring()), "the cjkFont export succeeds");
    docx = read(dir / L"cjk-font.docx");
    check(docx.find("<w:rPrDefault><w:rPr>" + rFonts(L"Georgia", L"SimSun")) != std::string::npos,
          "Word names cjkFont= for CJK");
    preferCjk(L"No Such CJK Face");
    check(facesOf(app, app.textFormat, kHan) == latinHan, "a cjkFont= not installed leaves the faces as they were");
    preferCjk(L"");
    app.theme = saved;
    updateTextFormats(app);
}

// The text of an entry in a PDF's properties: a string in brackets, where a
// backslash comes before a character that would end it. Two bytes at its
// start mark UTF-16, which Windows 11 writes and Windows Server 2022 does not.
std::wstring pdfProperty(const std::string& pdf, const std::string& key) {
    size_t at = pdf.rfind(key + " (");
    if (at == std::string::npos) return {};
    std::string bytes;
    int open = 1;
    for (at += key.size() + 2; at < pdf.size(); ++at) {
        if (pdf[at] == '(') ++open;
        if (pdf[at] == ')' && --open == 0) break;
        if (pdf[at] == '\\' && at + 1 < pdf.size()) ++at;
        bytes += pdf[at];
    }
    std::wstring text;
    if (bytes.compare(0, 2, "\xFE\xFF") == 0) {
        for (size_t i = 2; i + 1 < bytes.size(); i += 2) text += (wchar_t)((unsigned char)bytes[i] << 8 | (unsigned char)bytes[i + 1]);
    } else {
        for (char c : bytes) text += (wchar_t)(unsigned char)c;
    }
    return text;
}

// #384: a print job was called "Tinta - " and the document's whole path.
// Microsoft Print to PDF makes that the PDF's title, so a PDF passed on told
// the folder it came from.
void documentName(App& app) {
    namespace fs = std::filesystem;
    const std::string saved = app.currentFile;
    for (const char* path : {"C:\\Notes\\Private\\Plan.md", "C:/Notes/Private/Plan.md", "\\\\server\\share\\Plan.md", "Plan.md"}) {
        app.currentFile = path;
        check(printJobName(app) == L"Plan.md", std::string(path) + " prints under its file's name");
    }
    app.currentFile = "C:\\Notes\\" + utf8(L"\u5B63\u5EA6\u8BA1\u5212.md");
    check(printJobName(app) == L"\u5B63\u5EA6\u8BA1\u5212.md", "a Chinese name stays whole");
    app.currentFile.clear();
    check(printJobName(app) == L"Untitled", "a note without a file prints as Untitled");
    app.currentFile = saved;

    HANDLE printer = nullptr;
    wchar_t pdfPrinter[] = L"Microsoft Print to PDF";
    if (!OpenPrinterW(pdfPrinter, &printer, nullptr)) {
        std::cout << "Print and export: PDF title skipped (no Microsoft Print to PDF)\n";
        return;
    }
    ClosePrinter(printer);
    // Windows Server 2022 keeps half of each Chinese character in the title
    const std::wstring folder = L"Private folder 384", name = L"Quarterly plan (draft).md";
    const fs::path dir = fs::current_path() / folder;
    fs::create_directories(dir);
    fs::copy_file(fs::path(TINTA_PRINT_EXPORT_FIXTURE).parent_path() / "pdf-title-384.md", dir / name,
                  fs::copy_options::overwrite_existing);
    check(openDocumentInViewer(app, (dir / name).wstring()), "the PDF title fixture opens");
    ensureLayoutComplete(app);
    check(exportPdfFile(app, (dir / L"plan.pdf").wstring()), "the PDF export succeeds");

    const std::string pdf = read(dir / L"plan.pdf");
    const std::wstring title = pdfProperty(pdf, "/Title");
    check(title == name, "the PDF's title is the file's name and nothing else, it is \"" + utf8(title) + "\"");
    // The first folders are what the old title kept of a long path
    const std::wstring path = dir.wstring();
    for (const char* key : {"/Title", "/Author", "/Subject", "/Keywords", "/Creator", "/Producer"}) {
        const std::wstring text = pdfProperty(pdf, key);
        check(text.find(path.substr(0, 12)) == std::wstring::npos && text.find(folder) == std::wstring::npos,
              std::string("the PDF names no folder in ") + key);
    }
}
}  // namespace

int runPrintExportTests() {
    namespace fs = std::filesystem;
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Print and export tests", WS_POPUP, 0, 0, 1050,
                               900, nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1050;
    app.height = 900;
    updateTextFormats(app);
    nestedFlowchart(app);
    linkMarks(app);
    listMarkerPagination(app);
    shrunkBlockPages(app);
    codeBlockPageBreak(app);
    shrunkCardPages(app);
    boxEdgesAtPageBreak(app);
    picturesInBoxes(app);
    documentName(app);
    if (!installed(app, L"SimSun") || !installed(app, L"Courier New") ||
        !installed(app, L"Georgia") || !installed(app, L"Cambria")) {
        std::cout << "Print and export: font checks skipped (fixture font missing), " << failures << " failures\n";
        return failures ? 1 : 0;
    }

    // The reporter's setup: a custom theme with a CJK body face and a
    // Latin-only code face, read from themes.ini like any user theme
    const fs::path dir = fs::current_path();
    fs::copy_file(TINTA_PRINT_EXPORT_THEMES, dir / L"themes.ini",
                  fs::copy_options::overwrite_existing);
    loadCustomThemes();
    int theme = -1;
    for (int i = 0; i < themeCount(); ++i) {
        if (std::wstring(themeAt(i).name) == L"Arctic SimSun") theme = i;
    }
    check(theme >= 0, "the fixture theme loads from themes.ini");
    if (theme < 0) return 1;
    applyTheme(app, theme);
    app.readingWidthPct = 70;
    check(openDocumentInViewer(app, fs::path(TINTA_PRINT_EXPORT_FIXTURE).wstring()),
          "the mixed fixture opens");
    ensureLayoutComplete(app);
    check(app.codeBlocks.size() == 3 && !app.headings.empty(), "the fixture lays out on screen");

    printLayout(app);
    printMargins(app);
    wordFonts(app, dir);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Print and export: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

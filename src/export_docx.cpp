// DOCX export (#export_as): walks the parsed element tree and packs OOXML
// into a stored zip written by hand (no third-party code). Text, lists,
// tables, quotes, and alerts map to WordprocessingML with the active theme
// baked in; mermaid diagrams and math rasterize to PNG at 2x through the
// same primitives the viewer draws, and land as embedded pictures.

#include "export.h"
#include "font_faces.h"
#include "page_style.h"
#include "d2d_init.h"
#include <functional>
#include <set>

#include "editor.h"
#include "link_target.h"
#include "math_render.h"
#include "mermaid_ext.h"
#include "network_path.h"
#include "paper.h"
#include "plantuml.h"
#include "plantuml_app.h"
#include "plantuml_queue.h"
#include "render.h"
#include "utils.h"

#include <objbase.h>
#include <ole2.h>
#include <wincodec.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace qmd;

// Shared with the clipboard copy below the anonymous namespace
bool plantumlOpaquePixels(App& app, const std::wstring& pngPath, UINT scale,
                          std::vector<BYTE>& pixels, UINT& outW, UINT& outH);

namespace {

// --------------------------------------------------------------------------
// Zip container (stored entries only)
// --------------------------------------------------------------------------

uint32_t crc32Of(const std::string& data) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) {
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            table[i] = c;
        }
        ready = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char byte : data) {
        crc = table[(crc ^ byte) & 0xFF] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

struct ZipWriter {
    std::string out;
    struct Entry {
        std::string name;
        uint32_t crc, size, offset;
    };
    std::vector<Entry> entries;

    void u16(uint16_t v) {
        out += (char)(v & 0xFF);
        out += (char)(v >> 8);
    }
    void u32(uint32_t v) {
        out += (char)(v & 0xFF);
        out += (char)((v >> 8) & 0xFF);
        out += (char)((v >> 16) & 0xFF);
        out += (char)(v >> 24);
    }

    void add(const std::string& name, const std::string& data) {
        Entry entry{name, crc32Of(data), (uint32_t)data.size(),
                    (uint32_t)out.size()};
        u32(0x04034B50u);
        u16(20);      // version needed
        u16(0);       // flags
        u16(0);       // method: stored
        u16(0x6000);  // 12:00
        u16(0x5D16);  // 2026-08-22
        u32(entry.crc);
        u32(entry.size);
        u32(entry.size);
        u16((uint16_t)name.size());
        u16(0);
        out += name;
        out += data;
        entries.push_back(std::move(entry));
    }

    std::string finish() {
        uint32_t directoryStart = (uint32_t)out.size();
        for (const auto& entry : entries) {
            u32(0x02014B50u);
            u16(20);
            u16(20);
            u16(0);
            u16(0);
            u16(0x6000);
            u16(0x5D16);
            u32(entry.crc);
            u32(entry.size);
            u32(entry.size);
            u16((uint16_t)entry.name.size());
            u16(0);
            u16(0);
            u16(0);
            u16(0);
            u32(0);
            u32(entry.offset);
            out += entry.name;
        }
        uint32_t directorySize = (uint32_t)out.size() - directoryStart;
        u32(0x06054B50u);
        u16(0);
        u16(0);
        u16((uint16_t)entries.size());
        u16((uint16_t)entries.size());
        u32(directorySize);
        u32(directoryStart);
        u16(0);
        return std::move(out);
    }
};

// --------------------------------------------------------------------------
// Small helpers
// --------------------------------------------------------------------------

std::string xmlEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default:
                // Control characters are invalid in XML 1.0
                if ((unsigned char)c >= 0x20 || c == '\t') out += c;
        }
    }
    return out;
}

std::string hex6(D2D1_COLOR_F c) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%02X%02X%02X", (int)(c.r * 255 + 0.5f),
             (int)(c.g * 255 + 0.5f), (int)(c.b * 255 + 0.5f));
    return buf;
}

// Alpha-composited over the theme background, as Word has no alpha colors
std::string hexOver(D2D1_COLOR_F c, D2D1_COLOR_F background) {
    D2D1_COLOR_F mixed;
    mixed.r = c.r * c.a + background.r * (1 - c.a);
    mixed.g = c.g * c.a + background.g * (1 - c.a);
    mixed.b = c.b * c.a + background.b * (1 - c.a);
    mixed.a = 1.0f;
    return hex6(mixed);
}

bool readBinaryFile(const std::wstring& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return !out.empty() && out.size() < 20u * 1024 * 1024;
}

// PNG / GIF / JPEG pixel dimensions from the header bytes
bool imageDimensions(const std::string& data, int& width, int& height) {
    const unsigned char* b = (const unsigned char*)data.data();
    size_t n = data.size();
    if (n > 24 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G') {
        width = (b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19];
        height = (b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23];
        return width > 0 && height > 0;
    }
    if (n > 10 && b[0] == 'G' && b[1] == 'I' && b[2] == 'F') {
        width = b[6] | (b[7] << 8);
        height = b[8] | (b[9] << 8);
        return width > 0 && height > 0;
    }
    if (n > 4 && b[0] == 0xFF && b[1] == 0xD8) {
        size_t i = 2;
        while (i + 9 < n) {
            if (b[i] != 0xFF) break;
            unsigned char marker = b[i + 1];
            size_t length = (b[i + 2] << 8) | b[i + 3];
            if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 &&
                marker != 0xC8 && marker != 0xCC) {
                height = (b[i + 5] << 8) | b[i + 6];
                width = (b[i + 7] << 8) | b[i + 8];
                return width > 0 && height > 0;
            }
            i += 2 + length;
        }
    }
    return false;
}

// --------------------------------------------------------------------------
// Rasterization: prims and math boxes -> PNG bytes via a WIC target
// --------------------------------------------------------------------------

constexpr float kRasterScale = 2.0f;

std::string encodeWicPng(App& app, IWICBitmap* bitmap, UINT width,
                         UINT height) {
    std::string png;
    if (!ensureWic(app)) return png;
    IStream* stream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return png;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    if (SUCCEEDED(app.wicFactory->CreateEncoder(GUID_ContainerFormatPng,
                                                nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
        SUCCEEDED(frame->Initialize(nullptr)) &&
        SUCCEEDED(frame->SetSize(width, height)) &&
        SUCCEEDED(frame->WriteSource(bitmap, nullptr)) &&
        SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit())) {
        HGLOBAL global = nullptr;
        if (SUCCEEDED(GetHGlobalFromStream(stream, &global))) {
            SIZE_T size = GlobalSize(global);
            void* bits = GlobalLock(global);
            if (bits && size) {
                png.assign((const char*)bits, size);
                GlobalUnlock(global);
            }
        }
    }
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    stream->Release();
    return png;
}

struct RasterTarget {
    IWICBitmap* bitmap = nullptr;
    ID2D1RenderTarget* target = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    UINT width = 0, height = 0;

    bool open(App& app, float w, float h) {
        if (!ensureWic(app) || !ensureD2D(app)) return false;
        width = (UINT)std::ceil(std::max(1.0f, w));
        height = (UINT)std::ceil(std::max(1.0f, h));
        if (width > 16000 || height > 16000) return false;
        if (FAILED(app.wicFactory->CreateBitmap(
                width, height, GUID_WICPixelFormat32bppPBGRA,
                WICBitmapCacheOnDemand, &bitmap))) {
            return false;
        }
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                              D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        if (FAILED(app.d2dFactory->CreateWicBitmapRenderTarget(bitmap, props,
                                                               &target))) {
            return false;
        }
        if (FAILED(target->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0),
                                                 &brush))) {
            return false;
        }
        return true;
    }

    ~RasterTarget() {
        if (brush) brush->Release();
        if (target) target->Release();
        if (bitmap) bitmap->Release();
    }
};

// Draws a prim list built at `scale` the way layoutMermaidExtDiagram
// translates it for the viewer
void drawPrims(App& app, RasterTarget& rt, const mermaidext::Built& built,
               float scale) {
    ID2D1RenderTarget* target = rt.target;
    ID2D1SolidColorBrush* brush = rt.brush;
    ID2D1StrokeStyle* dashed = nullptr;
    D2D1_STROKE_STYLE_PROPERTIES dashProps = {
        D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
        D2D1_LINE_JOIN_MITER, 10.0f, D2D1_DASH_STYLE_DASH, 0.0f,
    };
    app.d2dFactory->CreateStrokeStyle(dashProps, nullptr, 0, &dashed);

    auto fillPolygon = [&](const std::vector<mermaidext::Point>& pts,
                           const D2D1_COLOR_F& fill,
                           const D2D1_COLOR_F& stroke, float strokeWidth) {
        if (pts.size() < 3) return;
        ID2D1PathGeometry* geometry = nullptr;
        if (FAILED(app.d2dFactory->CreatePathGeometry(&geometry))) return;
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(geometry->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(pts[0].x, pts[0].y),
                              D2D1_FIGURE_BEGIN_FILLED);
            for (size_t i = 1; i < pts.size(); i++) {
                sink->AddLine(D2D1::Point2F(pts[i].x, pts[i].y));
            }
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
            if (fill.a > 0) {
                brush->SetColor(fill);
                target->FillGeometry(geometry, brush);
            }
            if (stroke.a > 0 && strokeWidth > 0) {
                brush->SetColor(stroke);
                target->DrawGeometry(geometry, brush, strokeWidth);
            }
        }
        geometry->Release();
    };

    for (const auto& prim : built.prims) {
        D2D1_COLOR_F fill = resolveDiagramRole(app, prim, prim.fill);
        D2D1_COLOR_F stroke = resolveDiagramRole(app, prim, prim.stroke);
        float strokeWidth = prim.strokeWidth > 0 ? prim.strokeWidth : 1.2f;
        switch (prim.type) {
            case mermaidext::PrimType::Rect: {
                D2D1_RECT_F rect =
                    D2D1::RectF(prim.x1, prim.y1, prim.x2, prim.y2);
                if (fill.a > 0) {
                    brush->SetColor(fill);
                    target->FillRectangle(rect, brush);
                }
                if (stroke.a > 0 && prim.strokeWidth > 0) {
                    brush->SetColor(stroke);
                    target->DrawRectangle(rect, brush, strokeWidth);
                }
                break;
            }
            case mermaidext::PrimType::RoundRect: {
                D2D1_ROUNDED_RECT rect = D2D1::RoundedRect(
                    D2D1::RectF(prim.x1, prim.y1, prim.x2, prim.y2),
                    prim.radius, prim.radius);
                if (fill.a > 0) {
                    brush->SetColor(fill);
                    target->FillRoundedRectangle(rect, brush);
                }
                if (stroke.a > 0 && prim.strokeWidth > 0) {
                    brush->SetColor(stroke);
                    target->DrawRoundedRectangle(rect, brush, strokeWidth);
                }
                break;
            }
            case mermaidext::PrimType::Ellipse: {
                D2D1_ELLIPSE ellipse = D2D1::Ellipse(
                    D2D1::Point2F((prim.x1 + prim.x2) * 0.5f,
                                  (prim.y1 + prim.y2) * 0.5f),
                    (prim.x2 - prim.x1) * 0.5f, (prim.y2 - prim.y1) * 0.5f);
                if (fill.a > 0) {
                    brush->SetColor(fill);
                    target->FillEllipse(ellipse, brush);
                }
                if (stroke.a > 0 && prim.strokeWidth > 0) {
                    brush->SetColor(stroke);
                    target->DrawEllipse(ellipse, brush, strokeWidth);
                }
                break;
            }
            case mermaidext::PrimType::Line: {
                float x1 = prim.x1, y1 = prim.y1;
                float x2 = prim.x2, y2 = prim.y2;
                float endX = x2, endY = y2;
                brush->SetColor(stroke);
                if (prim.arrow) {
                    // Filled triangle head, line shortened under it
                    float dx = x2 - x1, dy = y2 - y1;
                    float length = std::sqrt(dx * dx + dy * dy);
                    if (length > 0.01f) {
                        dx /= length;
                        dy /= length;
                        float head = 9.0f * scale;
                        float wing = 4.5f * scale;
                        endX = x2 - dx * head * 0.7f;
                        endY = y2 - dy * head * 0.7f;
                        fillPolygon(
                            {{x2, y2},
                             {x2 - dx * head + dy * wing,
                              y2 - dy * head - dx * wing},
                             {x2 - dx * head - dy * wing,
                              y2 - dy * head + dx * wing}},
                            stroke, D2D1::ColorF(0, 0, 0, 0), 0.0f);
                    }
                }
                target->DrawLine(D2D1::Point2F(x1, y1),
                                 D2D1::Point2F(endX, endY), brush,
                                 strokeWidth,
                                 prim.dashed ? dashed : nullptr);
                if (prim.openArrow) {
                    float dx = x2 - x1, dy = y2 - y1;
                    float length = std::sqrt(dx * dx + dy * dy);
                    if (length > 0.01f) {
                        dx /= length;
                        dy /= length;
                        float size = 8.0f * scale;
                        float wing = 4.0f * scale;
                        D2D1_POINT_2F tip = D2D1::Point2F(x2, y2);
                        target->DrawLine(
                            tip,
                            D2D1::Point2F(x2 - dx * size + dy * wing,
                                          y2 - dy * size - dx * wing),
                            brush, strokeWidth);
                        target->DrawLine(
                            tip,
                            D2D1::Point2F(x2 - dx * size - dy * wing,
                                          y2 - dy * size + dx * wing),
                            brush, strokeWidth);
                    }
                }
                break;
            }
            case mermaidext::PrimType::Polygon:
                fillPolygon(prim.pts, fill,
                            prim.stroke != mermaidext::Role::None
                                ? stroke
                                : D2D1::ColorF(0, 0, 0, 0),
                            strokeWidth);
                break;
            case mermaidext::PrimType::Slice: {
                ID2D1PathGeometry* geometry = nullptr;
                if (FAILED(app.d2dFactory->CreatePathGeometry(&geometry))) {
                    break;
                }
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(geometry->Open(&sink)) && sink) {
                    float r = prim.radius;
                    D2D1_POINT_2F center = D2D1::Point2F(prim.x1, prim.y1);
                    D2D1_POINT_2F start = D2D1::Point2F(
                        prim.x1 + r * std::cos(prim.a0),
                        prim.y1 + r * std::sin(prim.a0));
                    D2D1_POINT_2F end = D2D1::Point2F(
                        prim.x1 + r * std::cos(prim.a1),
                        prim.y1 + r * std::sin(prim.a1));
                    sink->BeginFigure(center, D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine(start);
                    sink->AddArc(D2D1::ArcSegment(
                        end, D2D1::SizeF(r, r), 0.0f,
                        D2D1_SWEEP_DIRECTION_CLOCKWISE,
                        (prim.a1 - prim.a0) > 3.14159265f
                            ? D2D1_ARC_SIZE_LARGE
                            : D2D1_ARC_SIZE_SMALL));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();
                    if (fill.a > 0) {
                        brush->SetColor(fill);
                        target->FillGeometry(geometry, brush);
                    }
                    if (stroke.a > 0 && prim.strokeWidth > 0) {
                        brush->SetColor(stroke);
                        target->DrawGeometry(geometry, brush, strokeWidth);
                    }
                }
                geometry->Release();
                break;
            }
            case mermaidext::PrimType::Text: {
                std::wstring wide = toWide(prim.text);
                if (wide.empty()) break;
                IDWriteTextFormat* format = nullptr;
                float fontSize =
                    (prim.style.mono ? 13.0f : 14.0f) *
                    (prim.style.scale > 0 ? prim.style.scale : 1.0f) * scale;
                const wchar_t* family = prim.style.mono ? app.theme.codeFontFamily : app.theme.fontFamily;
                app.dwriteFactory->CreateTextFormat(
                    fontfaces::name(family), fontfaces::collection(family),
                    prim.style.bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD
                                    : DWRITE_FONT_WEIGHT_NORMAL,
                    prim.style.italic ? DWRITE_FONT_STYLE_ITALIC
                                      : DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, fontSize, L"en-us", &format);
                if (!format) break;
                IDWriteTextLayout* layout = nullptr;
                app.dwriteFactory->CreateTextLayout(
                    wide.c_str(), (UINT32)wide.size(), format,
                    std::max(1.0f, prim.x2 - prim.x1 + 0.5f),
                    std::max(1.0f, prim.y2 - prim.y1), &layout);
                format->Release();
                if (!layout) break;
                layout->SetTextAlignment(
                    prim.alignH < 0   ? DWRITE_TEXT_ALIGNMENT_LEADING
                    : prim.alignH > 0 ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                      : DWRITE_TEXT_ALIGNMENT_CENTER);
                layout->SetParagraphAlignment(
                    prim.alignV < 0   ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR
                    : prim.alignV > 0 ? DWRITE_PARAGRAPH_ALIGNMENT_FAR
                                      : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                if (app.fontFallback) {
                    IDWriteTextLayout2* layout2 = nullptr;
                    if (SUCCEEDED(layout->QueryInterface(
                            __uuidof(IDWriteTextLayout2),
                            reinterpret_cast<void**>(&layout2)))) {
                        layout2->SetFontFallback(app.fontFallback);
                        layout2->Release();
                    }
                }
                D2D1_COLOR_F color = resolveDiagramRole(
                    app, prim,
                    prim.fill != mermaidext::Role::None
                        ? prim.fill
                        : mermaidext::Role::Text);
                brush->SetColor(color);
                target->DrawTextLayout(D2D1::Point2F(prim.x1, prim.y1),
                                       layout, brush);
                layout->Release();
                break;
            }
        }
    }
    if (dashed) dashed->Release();
}

// Diagram source -> PNG at 2x plus its logical (1x) size
bool diagramToPng(App& app, const std::string& source, std::string& png,
                  float& logicalWidth, float& logicalHeight) {
    mermaidext::Built built = buildDiagramPrims(app, source, kRasterScale);
    if (!built.ok || built.prims.empty()) return false;
    RasterTarget rt;
    if (!rt.open(app, built.width, built.height)) return false;
    rt.target->BeginDraw();
    rt.target->Clear(app.theme.background);
    drawPrims(app, rt, built, kRasterScale);
    if (FAILED(rt.target->EndDraw())) return false;
    png = encodeWicPng(app, rt.bitmap, rt.width, rt.height);
    logicalWidth = built.width / kRasterScale;
    logicalHeight = built.height / kRasterScale;
    return !png.empty();
}

// TeX source -> PNG at 2x plus logical size and baseline
bool mathToPng(App& app, const std::string& tex, bool display,
               std::string& png, float& logicalWidth, float& logicalHeight,
               float& logicalBaseline, std::wstring* tag = nullptr) {
    MathBoxPtr box = mathParse(app, mathResolveRefs(toWide(tex), app.mathLabels),
                               (display ? 18.0f : 16.0f) * kRasterScale,
                               display);
    if (!box) return false;
    if (tag) *tag = mathBoxTagText(box);
    float width = mathBoxWidth(box);
    float height = mathBoxHeight(box);
    if (width < 1 || height < 1) return false;
    RasterTarget rt;
    if (!rt.open(app, width, height)) return false;
    rt.target->BeginDraw();
    rt.target->Clear(app.theme.background);
    mathBoxDrawTo(rt.target, rt.brush, box, 0, 0, app.theme.text);
    if (FAILED(rt.target->EndDraw())) return false;
    png = encodeWicPng(app, rt.bitmap, rt.width, rt.height);
    logicalWidth = width / kRasterScale;
    logicalHeight = height / kRasterScale;
    logicalBaseline = mathBoxBaseline(box) / kRasterScale;
    return !png.empty();
}

// --------------------------------------------------------------------------
// WordprocessingML generation
// --------------------------------------------------------------------------

constexpr long long kEmuPerPixel = 9525;
constexpr long long kMaxImageEmu = 6100000;  // fits A4 with 2cm margins

struct RunProps {
    bool bold = false;
    bool italic = false;
    bool strike = false;
    bool highlight = false;
    bool code = false;
    bool isLink = false;
    bool superScript = false;
    bool subScript = false;
    std::string color;  // hex override (links, wiki links)
    bool emphasisColor = false;  // color is bold's or italic's, which code keeps out of
    bool underline = false;
};

struct DocxCtx {
    App& app;
    std::string body;
    std::vector<ElementPtr> footnotes;
    std::set<int> emittedFootnotes;
    std::vector<std::pair<std::string, std::string>> media;  // name, bytes
    std::vector<std::string> relationships;   // xml lines, rId4 onward
    int nextRelId = 4;  // 1 = styles, 2 = numbering, 3 = settings
    int nextPictureId = 1;
    std::vector<int> orderedListStarts;       // one numbering instance each
    std::wstring baseDir;

    // Theme palette, guarded so dark themes stay readable on paper
    std::string textHex, headingHex, mutedHex, codeBgHex, borderHex;
    std::string headingColors[6], highlightBgHex, highlightTextHex;
    // Explicit bold, italic and bold-italic colours (#310), and the rules'
    std::string boldHex, italicHex, boldItalicHex, ruleHex;
    std::string accentHex, linkHex, quoteBorderHex;
    std::string inlineCodeHex;  // explicit override; legacy paper colors otherwise
    // Shading behind inline code; empty when the theme asks for none (#278)
    std::string inlineCodeBgHex;
    std::string bodyFont, monoFont;

    // PlantUML export state: the cumulative wall-clock budget for sync
    // fallback renders in THIS export (shared across fences so one export
    // can never freeze the UI for more than a minute), and whether the
    // private export-docx temp subtree was used (deleted at export end).
    int plantumlBudgetMsLeft = 60000;
    bool plantumlTempUsed = false;
    // CJK faces the screen draws with, and the theme's own heading face
    // (empty: headings use the body face)
    std::string bodyEastAsia, monoEastAsia, headingFont, headingEastAsia;
    // A paper's thanks: a footnote marked * on its title (paper.h)
    int thanksId = 0;
    std::string thanksXml;
    // The type and spacing as the theme sets them (docs/specs/theming.md):
    // sizes in half-points, spacing in twips, a line in 240ths of one
    int bodyHalfPoints = 24, codeHalfPoints = 21;
    int headingHalfPoints[6] = {48, 39, 33, 27, 24, 21};
    bool headingBold[6] = {true, true, true, true, true, true};
    bool headingItalic[6] = {};
    int line = 312, bodyAfter = 160;
    int headingBefore[6] = {280, 280, 280, 280, 280, 280}, headingAfter[6] = {120, 120, 120, 120, 120, 120};
    std::string headingExtra[6];  // a CSS theme's border under a heading, its alignment
    int quoteBorderEighths = 24;
};

// Latin and complex scripts in face, CJK in eastAsia. Without w:eastAsia
// Word sets Chinese in its own default (DengXian or SimSun on Chinese
// Office) rather than the face the screen shows (#256).
std::string rFontsXml(const std::string& face, const std::string& eastAsia) {
    std::string xml = "<w:rFonts w:ascii=\"" + face + "\" w:hAnsi=\"" + face + "\"";
    if (!eastAsia.empty()) xml += " w:eastAsia=\"" + eastAsia + "\"";
    return xml + " w:cs=\"" + face + "\"/>";
}

int addImageRel(DocxCtx& ctx, const std::string& extension,
                const std::string& bytes) {
    std::string name =
        "image" + std::to_string(ctx.media.size() + 1) + "." + extension;
    ctx.media.push_back({name, bytes});
    int rel = ctx.nextRelId++;
    ctx.relationships.push_back(
        "<Relationship Id=\"rId" + std::to_string(rel) +
        "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/image\" Target=\"media/" + name + "\"/>");
    return rel;
}

int addLinkRel(DocxCtx& ctx, const std::string& url) {
    int rel = ctx.nextRelId++;
    ctx.relationships.push_back(
        "<Relationship Id=\"rId" + std::to_string(rel) +
        "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/hyperlink\" Target=\"" + xmlEscape(url) +
        "\" TargetMode=\"External\"/>");
    return rel;
}

std::string runPropsXml(const DocxCtx& ctx, const RunProps& props) {
    // CT_RPr has an ordered content model. Colour precedes size, highlighting,
    // underlining and vertical alignment (including superscript footnotes).
    std::string xml;
    if (props.code) xml += rFontsXml(ctx.monoFont, ctx.monoEastAsia);
    if (props.bold) xml += "<w:b/>";
    if (props.italic) xml += "<w:i/>";
    if (props.strike) xml += "<w:strike/>";
    if (props.code && !props.isLink && !ctx.inlineCodeHex.empty())
        xml += "<w:color w:val=\"" + ctx.inlineCodeHex + "\"/>";
    else if (!props.color.empty() && !(props.code && props.emphasisColor))
        xml += "<w:color w:val=\"" + props.color + "\"/>";
    if (props.code) xml += "<w:sz w:val=\"21\"/><w:szCs w:val=\"21\"/>";
    if (props.highlight && ctx.highlightBgHex.empty()) xml += "<w:highlight w:val=\"yellow\"/>";
    if (props.underline) xml += "<w:u w:val=\"single\"/>";
    if (props.highlight && !ctx.highlightBgHex.empty())
        xml += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" + ctx.highlightBgHex + "\"/>";
    else if (props.code && !ctx.inlineCodeBgHex.empty())
        xml += "<w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" + ctx.inlineCodeBgHex + "\"/>";
    if (props.superScript) xml += "<w:vertAlign w:val=\"superscript\"/>";
    else if (props.subScript) xml += "<w:vertAlign w:val=\"subscript\"/>";
    return xml.empty() ? "" : "<w:rPr>" + xml + "</w:rPr>";
}

void emitTextRun(DocxCtx& ctx, const std::string& text,
                 const RunProps& props, std::string& out) {
    if (text.empty()) return;
    out += "<w:r>" + runPropsXml(ctx, props) +
           "<w:t xml:space=\"preserve\">" + xmlEscape(text) + "</w:t></w:r>";
}

std::string drawingXml(DocxCtx& ctx, int relId, long long cx, long long cy) {
    int id = ctx.nextPictureId++;
    std::string n = std::to_string(id);
    std::string rid = std::to_string(relId);
    return "<w:drawing><wp:inline distT=\"0\" distB=\"0\" distL=\"0\" "
           "distR=\"0\"><wp:extent cx=\"" + std::to_string(cx) + "\" cy=\"" +
           std::to_string(cy) + "\"/><wp:docPr id=\"" + n +
           "\" name=\"Picture " + n + "\"/><a:graphic "
           "xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/"
           "main\"><a:graphicData "
           "uri=\"http://schemas.openxmlformats.org/drawingml/2006/"
           "picture\"><pic:pic "
           "xmlns:pic=\"http://schemas.openxmlformats.org/drawingml/2006/"
           "picture\"><pic:nvPicPr><pic:cNvPr id=\"" + n +
           "\" name=\"Picture " + n +
           "\"/><pic:cNvPicPr/></pic:nvPicPr><pic:blipFill><a:blip "
           "r:embed=\"rId" + rid +
           "\"/><a:stretch><a:fillRect/></a:stretch></pic:blipFill><pic:spPr>"
           "<a:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"" +
           std::to_string(cx) + "\" cy=\"" + std::to_string(cy) +
           "\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom>"
           "</pic:spPr></pic:pic></a:graphicData></a:graphic></wp:inline>"
           "</w:drawing>";
}

// Fit a pixel size into the page, preserving aspect
void fitEmu(float widthPx, float heightPx, long long& cx, long long& cy) {
    cx = (long long)(widthPx * kEmuPerPixel);
    cy = (long long)(heightPx * kEmuPerPixel);
    if (cx > kMaxImageEmu) {
        cy = (long long)((double)cy * kMaxImageEmu / cx);
        cx = kMaxImageEmu;
    }
}

// Paragraph-level context: style, list state, quote borders
struct ParaProps {
    std::string styleId;
    int numId = 0;
    int ilvl = 0;
    std::string borderColor;  // left border (quotes, alerts)
    int indentTwips = 0;
    bool center = false;
    std::string extraRunProps;  // colored quote text etc.
};

// The width of a quote's bar, as the theme sets it (DocxCtx)
int g_quoteBorderEighths = 24;

std::string paraPropsXml(const ParaProps& props) {
    std::string xml;
    if (!props.styleId.empty()) {
        xml += "<w:pStyle w:val=\"" + props.styleId + "\"/>";
    }
    if (props.numId > 0) {
        xml += "<w:numPr><w:ilvl w:val=\"" + std::to_string(props.ilvl) +
               "\"/><w:numId w:val=\"" + std::to_string(props.numId) +
               "\"/></w:numPr>";
    }
    if (!props.borderColor.empty()) {
        xml += "<w:pBdr><w:left w:val=\"single\" w:sz=\"" + std::to_string(g_quoteBorderEighths) +
               "\" w:space=\"12\" w:color=\"" + props.borderColor + "\"/></w:pBdr>";
    }
    if (props.indentTwips > 0) {
        xml += "<w:ind w:left=\"" + std::to_string(props.indentTwips) +
               "\"/>";
    }
    if (props.center) xml += "<w:jc w:val=\"center\"/>";
    return xml.empty() ? "" : "<w:pPr>" + xml + "</w:pPr>";
}

void walkBlocks(DocxCtx& ctx, const ElementPtr& elem, ParaProps props,
                int listDepth);
void emitDisplayMath(DocxCtx& ctx, const ElementPtr& elem, const ParaProps& props);

// Inline content of one paragraph into `out`
void walkInline(DocxCtx& ctx, const ElementPtr& elem, RunProps props,
                std::string& out) {
    if (!elem) return;
    switch (elem->type) {
        case ElementType::Text:
            emitTextRun(ctx, elem->text, props, out);
            break;
        case ElementType::Code: {
            RunProps code = props;
            code.code = true;
            emitTextRun(ctx, elem->text, code, out);
            for (const auto& child : elem->children) {
                walkInline(ctx, child, code, out);
            }
            break;
        }
        case ElementType::Emphasis:
        case ElementType::Strong: {
            RunProps emphasis = props;
            (elem->type == ElementType::Strong ? emphasis.bold : emphasis.italic) = true;
            // The theme's bold and italic colours (#310); a link keeps its own
            const std::string& color = emphasis.bold && emphasis.italic ? ctx.boldItalicHex
                                       : emphasis.bold ? ctx.boldHex : ctx.italicHex;
            if (!color.empty() && !emphasis.isLink) {
                emphasis.color = color;
                emphasis.emphasisColor = true;
            }
            for (const auto& child : elem->children) {
                walkInline(ctx, child, emphasis, out);
            }
            break;
        }
        case ElementType::FootnoteBacklink:
            break;
        case ElementType::FootnoteReference: {
            std::string number = std::to_string(elem->level);
            std::string bookmark = "_tinta_fn_" + number;
            RunProps ref = props; ref.superScript = true; ref.color = ctx.linkHex; ref.emphasisColor = false;
            if (ctx.emittedFootnotes.insert(elem->level).second) {
                out += "<w:bookmarkStart w:id=\"" + number + "\" w:name=\"" + bookmark + "\"/>";
                out += "<w:r>" + runPropsXml(ctx, ref) + "<w:footnoteReference w:id=\"" + number + "\"/></w:r>";
                out += "<w:bookmarkEnd w:id=\"" + number + "\"/>";
            } else {
                out += "<w:fldSimple w:instr=\" NOTEREF " + bookmark + " \\h \" >";
                emitTextRun(ctx, number, ref, out);
                out += "</w:fldSimple>";
            }
            break;
        }
        case ElementType::Highlight: {
            RunProps mark = props;
            mark.highlight = true;
            if (!ctx.highlightTextHex.empty()) { mark.color = ctx.highlightTextHex; mark.emphasisColor = false; }
            for (const auto& child : elem->children) {
                walkInline(ctx, child, mark, out);
            }
            break;
        }
        case ElementType::Strikethrough: {
            RunProps strike = props;
            strike.strike = true;
            for (const auto& child : elem->children) {
                walkInline(ctx, child, strike, out);
            }
            break;
        }
        case ElementType::Underline: {
            RunProps under = props;
            under.underline = true;
            for (const auto& child : elem->children) {
                walkInline(ctx, child, under, out);
            }
            break;
        }
        case ElementType::Superscript: {
            RunProps sup = props;
            sup.superScript = true;
            for (const auto& child : elem->children) {
                walkInline(ctx, child, sup, out);
            }
            break;
        }
        case ElementType::Subscript: {
            RunProps sub = props;
            sub.subScript = true;
            for (const auto& child : elem->children) {
                walkInline(ctx, child, sub, out);
            }
            break;
        }
        case ElementType::Link: {
            bool wiki = elem->url.rfind("wiki:", 0) == 0;
            if (elem->url.rfind("fileref:", 0) == 0) {
                // Detected plain-text .md reference (#127): stays plain
                for (const auto& child : elem->children) {
                    walkInline(ctx, child, props, out);
                }
            } else if (wiki) {
                RunProps wikiProps = props;
                wikiProps.isLink = true;
                wikiProps.color = ctx.linkHex;
                wikiProps.emphasisColor = false;
                for (const auto& child : elem->children) {
                    walkInline(ctx, child, wikiProps, out);
                }
            } else {
                int rel = addLinkRel(ctx, elem->url);
                RunProps linkProps = props;
                linkProps.isLink = true;
                linkProps.color = ctx.linkHex;
                linkProps.emphasisColor = false;
                linkProps.underline = true;
                out += "<w:hyperlink r:id=\"rId" + std::to_string(rel) +
                       "\" w:history=\"1\">";
                for (const auto& child : elem->children) {
                    walkInline(ctx, child, linkProps, out);
                }
                out += "</w:hyperlink>";
            }
            break;
        }
        case ElementType::Image: {
            std::string src = elem->url;
            bool remote = src.rfind("http://", 0) == 0 ||
                          src.rfind("https://", 0) == 0;
            std::string data;
            int width = 0, height = 0;
            std::string extension;
            if (!remote) {
                const std::string localPath = decodeLinkComponent(src);
                std::wstring widePath = toWide(localPath);
                if (widePath.size() < 2 || widePath[1] != L':') {
                    widePath = ctx.baseDir + L"\\" + widePath;
                }
                size_t dot = localPath.find_last_of('.');
                if (dot != std::string::npos) {
                    extension = localPath.substr(dot + 1);
                    for (char& c : extension) {
                        c = (char)tolower((unsigned char)c);
                    }
                    if (extension == "jpg") extension = "jpeg";
                }
                // Another computer's share stays unopened, as in the viewer
                if ((extension == "png" || extension == "jpeg" ||
                     extension == "gif") &&
                    qmd::mayOpenFromDocument(widePath, ctx.baseDir) &&
                    readBinaryFile(widePath, data) &&
                    imageDimensions(data, width, height)) {
                    int rel = addImageRel(ctx, extension, data);
                    long long cx, cy;
                    fitEmu((float)width, (float)height, cx, cy);
                    out += "<w:r>" + drawingXml(ctx, rel, cx, cy) + "</w:r>";
                    break;
                }
            }
            // Unsupported or remote: alt text plus the address as a link
            // Nested spans (<sub>, emphasis) in the alt text keep their words
            std::string alt;
            std::function<void(const ElementPtr&)> gather = [&](const ElementPtr& e) {
                if (e->type == ElementType::Text) alt += e->text;
                for (const auto& child : e->children) gather(child);
            };
            for (const auto& child : elem->children) gather(child);
            RunProps altProps = props;
            altProps.italic = true;
            emitTextRun(ctx, alt.empty() ? elem->url : alt + " (" +
                        elem->url + ")", altProps, out);
            break;
        }
        case ElementType::SoftBreak:
            if (ctx.app.strictLineBreaks) {
                emitTextRun(ctx, " ", props, out);
                break;
            }
            [[fallthrough]];
        case ElementType::HardBreak:
            out += "<w:r><w:br/></w:r>";
            break;
        case ElementType::Ruby: {
            for (const auto& child : elem->children) {
                if (child->type == ElementType::RubyText) {
                    RunProps ruby = props;
                    ruby.superScript = true;
                    emitTextRun(ctx, "(" + child->text + ")", ruby, out);
                } else {
                    walkInline(ctx, child, props, out);
                }
            }
            break;
        }
        case ElementType::RubyText:
            break;
        // A $$ equation in a list item or a cell keeps to the line, as on the
        // page; it wrote nothing before (#314)
        case ElementType::MathInline:
        case ElementType::MathDisplay: {
            std::string png;
            float width, height, baseline;
            if (mathToPng(ctx.app, elem->text, false, png, width, height,
                          baseline)) {
                int rel = addImageRel(ctx, "png", png);
                long long cx, cy;
                fitEmu(width, height, cx, cy);
                // Sink the picture so its baseline meets the text baseline
                int drop =
                    -(int)std::lround((height - baseline) * 1.5f);
                out += "<w:r><w:rPr><w:position w:val=\"" +
                       std::to_string(drop) + "\"/></w:rPr>" +
                       drawingXml(ctx, rel, cx, cy) + "</w:r>";
            } else {
                RunProps code = props;
                code.code = true;
                const std::string dollars = elem->type == ElementType::MathDisplay ? "$$" : "$";
                emitTextRun(ctx, dollars + elem->text + dollars, code, out);
            }
            break;
        }
        default:
            for (const auto& child : elem->children) {
                walkInline(ctx, child, props, out);
            }
            break;
    }
}

// One paragraph of inline content
void emitInlineRun(DocxCtx& ctx, const std::vector<ElementPtr>& run,
                   const ParaProps& props) {
    ctx.body += "<w:p>" + paraPropsXml(props);
    RunProps runProps;
    if (!props.extraRunProps.empty()) {
        // Colored quote text rides on every run via the color override
        runProps.color = props.extraRunProps;
    }
    for (const auto& child : run) {
        walkInline(ctx, child, runProps, ctx.body);
    }
    ctx.body += "</w:p>";
}

// A $$ equation is a centred paragraph of its own, wherever it sits in the
// paragraph, as on the page: inline, it drew nothing at all (#314)
void emitParagraph(DocxCtx& ctx, const ElementPtr& elem,
                   const ParaProps& props) {
    std::vector<ElementPtr> words;
    auto flush = [&] {
        auto blank = [](const ElementPtr& e) {
            return !e || e->type == ElementType::SoftBreak ||
                   (e->type == ElementType::Text && e->text.find_first_not_of(" \t\r\n") == std::string::npos);
        };
        while (!words.empty() && blank(words.front())) words.erase(words.begin());
        while (!words.empty() && blank(words.back())) words.pop_back();
        if (!words.empty()) emitInlineRun(ctx, words, props);
        words.clear();
    };
    for (const auto& child : elem->children) {
        if (child && child->type == ElementType::MathDisplay) {
            flush();
            emitDisplayMath(ctx, child, props);
        } else {
            words.push_back(child);
        }
    }
    if (words.size() == elem->children.size()) emitInlineRun(ctx, elem->children, props);
    else flush();
}

// Inline content that can stand in a block outside any paragraph
bool isInlineElement(ElementType type) {
    switch (type) {
        case ElementType::Text:
        case ElementType::Code:
        case ElementType::Emphasis:
        case ElementType::Strong:
        case ElementType::Link:
        case ElementType::Image:
        case ElementType::SoftBreak:
        case ElementType::HardBreak:
        case ElementType::Ruby:
        case ElementType::RubyText:
        case ElementType::Anchor:
        case ElementType::FootnoteReference:
        case ElementType::FootnoteBacklink:
        case ElementType::Highlight:
        case ElementType::Superscript:
        case ElementType::Subscript:
        case ElementType::Strikethrough:
        case ElementType::Underline:
        case ElementType::MathInline:
        case ElementType::Citation:
        case ElementType::CrossReference:
            return true;
        default:
            return false;
    }
}

// Removes `dir` recursively, tolerating every failure: the export temp tree
// is best-effort cleanup and the 24 h sweep of %TEMP%\tinta-plantuml-* is the
// backstop.
void removeDirTreeBestEffort(const std::wstring& dir) {
    if (dir.empty()) return;
    WIN32_FIND_DATAW find{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &find);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = find.cFileName;
            if (name == L"." || name == L"..") continue;
            const std::wstring child = dir + L"\\" + name;
            if (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                removeDirTreeBestEffort(child);
            else
                DeleteFileW(child.c_str());
        } while (FindNextFileW(h, &find));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

// RAII: deletes <plantumlWorkRoot>\export-docx when the export ended and
// the synchronous PlantUML fallback wrote into it. The queue's own cache
// directories stay untouched: they belong to the queue and its stale-root
// sweep.
struct PlantumlExportTempGuard {
    App& app;
    const DocxCtx& ctx;
    ~PlantumlExportTempGuard() {
        if (ctx.plantumlTempUsed && !app.plantumlWorkRoot.empty()) {
            removeDirTreeBestEffort(app.plantumlWorkRoot + L"\\export-docx");
        }
    }
};

// PlantUML fence -> embedded PNG paragraph. Preference order: (1) the render
// the interactive queue already finished (identical key to the preview, so
// a cached render is adopted without spawning the tool), (2) a synchronous
// render under the export's per-fence and cumulative budgets, (3) give up -
// return false and let the caller emit the shaded source paragraph. Returns
// true only after appending the drawing paragraph.
bool emitPlantumlImage(DocxCtx& ctx, const std::string& source,
                       const std::string& language) {
    std::string lang = language;
    std::transform(lang.begin(), lang.end(), lang.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    if (!plantuml::isFenceLanguage(lang)) return false;

    App& app = ctx.app;
    plantumlResolve(app);
    if (!app.plantumlTool.available) return false;

    const std::wstring toolPath = app.plantumlTool.isJar
                                      ? app.plantumlTool.jar
                                      : app.plantumlTool.program;
    // Byte-identical preamble to the preview branch: family, size, text
    // color and (on dark palettes) the fill/stroke colors come from the
    // live theme through the shared role resolver, and hex6 matches
    // render.cpp's colorHexNoHash rounding, so the same fence hashes to the
    // same cache key in both places.
    const std::string preambleText = plantuml::preamble(
        toUtf8(app.theme.fontFamily), 14.0f,
        hex6(plantumlRoleColor(app, mermaidext::Role::Text)),
        app.theme.isDark,
        hex6(plantumlRoleColor(app, mermaidext::Role::Fill)),
        hex6(plantumlRoleColor(app, mermaidext::Role::Stroke)));
    std::string sourceWithPreamble = source;
    // No @startuml anchor: nothing to render, emit the source unchanged.
    if (!plantuml::injectPreamble(sourceWithPreamble, preambleText))
        return false;

    // Same key formula the preview's queue request uses: raw fence source
    // plus preamble plus tool identity, format PNG (0).
    const uint64_t key = plantuml::cacheKey(
        source, preambleText, toolPath, plantuml::toolStampFor(toolPath),
        0 /*png*/);

    std::wstring pngPath;
    if (app.plantumlQueue) {
        // Adopt finished renders before deciding: drainFinished() is the
        // queue's only cache mutation point and runs on the owner thread.
        app.plantumlQueue->drainFinished();
        auto hit = app.plantumlQueue->lookup(key);
        if (hit && hit->ok) pngPath = hit->filePath;
    }
    if (pngPath.empty()) {
        if (ctx.plantumlBudgetMsLeft <= 0) return false;
        // Private export-docx subtree under the queue's per-process work
        // root: keeps export files away from the <workRoot>\<keyHex> dir
        // the worker may be mid-render in for the same key (renderSync
        // truncates its output). plantumlEnsureQueue only computes the
        // work root lazily, exactly like the interactive layout branch.
        plantumlEnsureQueue(app);
        if (app.plantumlWorkRoot.empty()) return false;
        const std::wstring workDir = app.plantumlWorkRoot +
                                     L"\\export-docx\\" + plantuml::keyHex(key);
        ctx.plantumlTempUsed = true;
        const std::wstring rendered = workDir + L"\\input.png";
        if (GetFileAttributesW(rendered.c_str()) != INVALID_FILE_ATTRIBUTES) {
            // A duplicate fence in this same export: reuse the file the
            // earlier pass rendered instead of spawning the tool again.
            pngPath = rendered;
        } else {
            std::wstring outFile;
            std::wstring error;
            const DWORD fenceMs = static_cast<DWORD>(
                (std::min)(20000, ctx.plantumlBudgetMsLeft));
            const auto t0 = std::chrono::steady_clock::now();
            if (plantuml::renderSync(app.plantumlTool, sourceWithPreamble,
                                     0 /*png*/, workDir, outFile, fenceMs,
                                     error)) {
                pngPath = outFile;
            }
            ctx.plantumlBudgetMsLeft -= static_cast<int>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - t0)
                    .count());
        }
    }

    std::string png;
    int width = 0, height = 0;
    if (pngPath.empty() || !readBinaryFile(pngPath, png) ||
        !imageDimensions(png, width, height)) {
        return false;
    }
    // On the theme's own background, as the mermaid diagrams are: a dark
    // theme's light labels must not land on Word's white page
    std::vector<BYTE> pixels;
    UINT opaqueW = 0, opaqueH = 0;
    if (plantumlOpaquePixels(app, pngPath, 1, pixels, opaqueW, opaqueH)) {
        IWICBitmap* bitmap = nullptr;
        if (SUCCEEDED(app.wicFactory->CreateBitmapFromMemory(
                opaqueW, opaqueH, GUID_WICPixelFormat32bppPBGRA, opaqueW * 4,
                static_cast<UINT>(pixels.size()), pixels.data(), &bitmap))) {
            std::string opaque = encodeWicPng(app, bitmap, opaqueW, opaqueH);
            if (!opaque.empty()) png = std::move(opaque);
            bitmap->Release();
        }
    }
    const int rel = addImageRel(ctx, "png", png);
    long long cx, cy;
    // PlantUML renders at 1x, so the PNG's pixel size is its natural size
    // (the mermaid path above divides out its own 2x raster scale).
    fitEmu(static_cast<float>(width), static_cast<float>(height), cx, cy);
    ctx.body += "<w:p><w:pPr><w:jc w:val=\"center\"/></w:pPr><w:r>" +
                drawingXml(ctx, rel, cx, cy) + "</w:r></w:p>";
    return true;
}

void emitDiagramOrCode(DocxCtx& ctx, const std::string& source,
                       const std::string& language, const ParaProps& props) {
    if (language == "mermaid" || language.empty()) {
        std::string png;
        float width, height;
        if ((language == "mermaid") &&
            diagramToPng(ctx.app, source, png, width, height)) {
            int rel = addImageRel(ctx, "png", png);
            long long cx, cy;
            fitEmu(width, height, cx, cy);
            ctx.body += "<w:p><w:pPr><w:jc w:val=\"center\"/></w:pPr><w:r>" +
                        drawingXml(ctx, rel, cx, cy) + "</w:r></w:p>";
            return;
        }
    }
    // PlantUML fences prefer a rendered image over the source paragraph,
    // mirroring the mermaid branch above; any failure falls through below.
    if (emitPlantumlImage(ctx, source, language)) return;

    // Code block: one shaded paragraph, lines separated by breaks
    ctx.body += "<w:p><w:pPr><w:pStyle w:val=\"CodeBlock\"/>";
    if (!props.borderColor.empty()) {
        ctx.body +=
            "<w:pBdr><w:left w:val=\"single\" w:sz=\"24\" w:space=\"12\" "
            "w:color=\"" + props.borderColor + "\"/></w:pBdr>";
    }
    ctx.body += "</w:pPr>";
    std::string line;
    bool first = true;
    auto flush = [&]() {
        if (!first) ctx.body += "<w:r><w:br/></w:r>";
        first = false;
        ctx.body += "<w:r><w:t xml:space=\"preserve\">" + xmlEscape(line) +
                    "</w:t></w:r>";
        line.clear();
    };
    for (char c : source) {
        if (c == '\n') flush();
        else if (c != '\r') line += c;
    }
    if (!line.empty() || first) flush();
    ctx.body += "</w:p>";
}

// GitHub alert palette (light/dark hex pairs, same table as the viewer)
struct AlertInfo {
    const char* title;
    uint32_t light;
    uint32_t dark;
};
const AlertInfo kAlerts[] = {
    {"\xE2\x93\x98\xEF\xB8\x8E  Note", 0x0969DA, 0x4493F8},
    {"\xF0\x9F\x92\xA1\xEF\xB8\x8E  Tip", 0x1A7F37, 0x3FB950},
    {"\xE2\x9D\x97\xEF\xB8\x8E  Important", 0x8250DF, 0xAB7DF8},
    {"\xE2\x9A\xA0\xEF\xB8\x8E  Warning", 0x9A6700, 0xD29922},
    {"\xE2\x9B\x94\xEF\xB8\x8E  Caution", 0xCF222E, 0xF85149},
};

std::string hexOfRgb(uint32_t rgb) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%06X", rgb);
    return buf;
}

// A display equation, centred; its \tag's number at a right tab (#314)
void emitDisplayMath(DocxCtx& ctx, const ElementPtr& elem, const ParaProps& props) {
    std::string png;
    float width, height, baseline;
    std::wstring tag;
    if (!mathToPng(ctx.app, elem->text, true, png, width, height, baseline, &tag)) {
        emitDiagramOrCode(ctx, "$$" + elem->text + "$$", "", props);
        return;
    }
    int rel = addImageRel(ctx, "png", png);
    long long cx, cy;
    fitEmu(width, height, cx, cy);
    if (tag.empty()) {
        ctx.body += "<w:p><w:pPr><w:jc w:val=\"center\"/></w:pPr><w:r>" + drawingXml(ctx, rel, cx, cy) + "</w:r></w:p>";
        return;
    }
    // Centred between the A4 page's margins, the number at the right one
    ctx.body += "<w:p><w:pPr><w:tabs><w:tab w:val=\"center\" w:pos=\"4819\"/>"
                "<w:tab w:val=\"right\" w:pos=\"9638\"/></w:tabs></w:pPr>"
                "<w:r><w:tab/></w:r><w:r>" + drawingXml(ctx, rel, cx, cy) +
                "</w:r><w:r><w:tab/><w:t>" + xmlEscape(toUtf8(tag)) + "</w:t></w:r></w:p>";
}

// Strong's run properties, the theme's bold colour with them (#310)
RunProps strongRun(const DocxCtx& ctx) {
    RunProps strong;
    strong.bold = true;
    if (!ctx.boldHex.empty()) {
        strong.color = ctx.boldHex;
        strong.emphasisColor = true;
    }
    return strong;
}

// A numbered caption as Word numbers its own: the label's words, a SEQ
// field for the number and the rest, "Figure " { SEQ Figure \* ARABIC } ":"
// and the caption, so Word's table of figures and cross-references find
// it. Tables count in a sequence of their own (Scholar). The field is
// written in parts, as Word writes it: an update takes the code's bold.
void emitNumberedCaption(DocxCtx& ctx, const ElementPtr& figure, const ElementPtr& caption, ParaProps props) {
    props.styleId = "Caption";
    const std::string number = std::to_string(figure->level);
    std::string label;
    if (!caption->children.empty() && caption->children[0]->type == ElementType::Strong) {
        for (const auto& child : caption->children[0]->children)
            if (child->type == ElementType::Text) label += child->text;
    }
    const size_t at = label.rfind(number);
    if (at == std::string::npos) {
        emitParagraph(ctx, caption, props);
        return;
    }
    const RunProps strong = strongRun(ctx);
    const std::string run = "<w:r>" + runPropsXml(ctx, strong);
    ctx.body += "<w:p>" + paraPropsXml(props);
    emitTextRun(ctx, label.substr(0, at), strong, ctx.body);
    ctx.body += run + "<w:fldChar w:fldCharType=\"begin\"/></w:r>" + run +
                "<w:instrText xml:space=\"preserve\"> SEQ " + (figure->language == "tbl" ? "Table" : "Figure") +
                " \\* ARABIC </w:instrText></w:r>" + run + "<w:fldChar w:fldCharType=\"separate\"/></w:r>";
    emitTextRun(ctx, number, strong, ctx.body);
    ctx.body += run + "<w:fldChar w:fldCharType=\"end\"/></w:r>";
    emitTextRun(ctx, label.substr(at + number.size()), strong, ctx.body);
    for (size_t i = 1; i < caption->children.size(); i++) walkInline(ctx, caption->children[i], RunProps{}, ctx.body);
    ctx.body += "</w:p>";
}

// A paper's title block in the styles Word and pandoc name (Title,
// Subtitle, Author, Date, Abstract Title, Abstract), Affiliation and
// Keywords, so a journal's template restyles it; the thanks a footnote
// marked * on the title, as LaTeX's \thanks (docs/specs/scholar.md, phase 3)
void emitTitleBlock(DocxCtx& ctx, const ElementPtr& properties) {
    const paper::Front front = paper::read(properties->text);
    if (!front.titleBlock()) return;
    // A field's Markdown inline when it is a paragraph of text, else as written
    auto inlineRuns = [&](const std::string& markdown, std::string& out) {
        MarkdownParser parser;
        const auto parsed = parser.parse(markdown);
        if (parsed.success && parsed.root && parsed.root->children.size() == 1 &&
            parsed.root->children[0]->type == ElementType::Paragraph) {
            for (const auto& child : parsed.root->children[0]->children) walkInline(ctx, child, RunProps{}, out);
        } else {
            emitTextRun(ctx, markdown, RunProps{}, out);
        }
    };
    auto paragraph = [&](const char* style, const std::string& markdown, const std::string& after = {}) {
        ctx.body += std::string("<w:p><w:pPr><w:pStyle w:val=\"") + style + "\"/></w:pPr>";
        inlineRuns(markdown, ctx.body);
        ctx.body += after + "</w:p>";
    };

    std::string mark;
    if (!front.thanks.empty()) {
        // Above every footnote the document numbers
        std::function<void(const ElementPtr&)> highest = [&](const ElementPtr& e) {
            if (e->type == ElementType::FootnoteDefinition) ctx.thanksId = std::max(ctx.thanksId, e->level);
            for (const auto& child : e->children) highest(child);
        };
        highest(ctx.app.root);
        ++ctx.thanksId;
        const std::string id = std::to_string(ctx.thanksId);
        mark = "<w:r><w:rPr><w:vertAlign w:val=\"superscript\"/></w:rPr><w:footnoteReference "
               "w:customMarkFollows=\"1\" w:id=\"" + id + "\"/><w:t>*</w:t></w:r>";
        ctx.thanksXml = "<w:footnote w:id=\"" + id + "\"><w:p><w:r><w:rPr><w:vertAlign w:val=\"superscript\"/>"
                        "</w:rPr><w:t>*</w:t></w:r><w:r><w:t xml:space=\"preserve\"> </w:t></w:r>";
        inlineRuns(front.thanks, ctx.thanksXml);
        ctx.thanksXml += "</w:p></w:footnote>";
    }
    paragraph("Title", front.title, mark);
    if (!front.subtitle.empty()) paragraph("Subtitle", front.subtitle);
    if (!front.authors.empty()) paragraph("Author", paper::joinAuthors(front.authors, front.lang));
    for (const auto& institute : front.institutes) paragraph("Affiliation", institute);
    if (!front.date.empty()) paragraph("Date", front.date);
    const paper::Words& words = paper::wordsFor(front.lang);
    if (!front.abstract.empty()) {
        ctx.body += "<w:p><w:pPr><w:pStyle w:val=\"AbstractTitle\"/></w:pPr>";
        emitTextRun(ctx, words.abstract, RunProps{}, ctx.body);
        ctx.body += "</w:p>";
        MarkdownParser parser;
        const auto parsed = parser.parse(front.abstract);
        ParaProps abstract;
        abstract.styleId = "Abstract";
        if (parsed.success && parsed.root) {
            for (const auto& block : parsed.root->children) walkBlocks(ctx, block, abstract, 0);
        }
    }
    if (!front.keywords.empty()) {
        ctx.body += "<w:p><w:pPr><w:pStyle w:val=\"Keywords\"/></w:pPr>";
        RunProps label;
        label.bold = label.italic = true;
        emitTextRun(ctx, std::string(words.keywords) + words.colon, label, ctx.body);
        for (size_t i = 0; i < front.keywords.size(); i++) {
            if (i) emitTextRun(ctx, words.between, RunProps{}, ctx.body);
            inlineRuns(front.keywords[i], ctx.body);
        }
        ctx.body += "</w:p>";
    }
}

void walkBlocks(DocxCtx& ctx, const ElementPtr& elem, ParaProps props,
                int listDepth) {
    if (!elem) return;
    switch (elem->type) {
        case ElementType::Document:
            for (const auto& child : elem->children) {
                walkBlocks(ctx, child, props, listDepth);
            }
            break;
        case ElementType::Footnotes:
            ctx.footnotes = elem->children;
            break;
        case ElementType::Properties:
            emitTitleBlock(ctx, elem);
            break;
        case ElementType::Paragraph:
            emitParagraph(ctx, elem, props);
            break;
        case ElementType::Figure:
            for (const auto& child : elem->children) {
                if (child->type == ElementType::Caption && elem->level > 0) {
                    emitNumberedCaption(ctx, elem, child, props);
                } else {
                    walkBlocks(ctx, child, props, listDepth);
                }
            }
            break;
        case ElementType::Caption: {
            ParaProps caption = props;
            caption.styleId = "Caption";
            emitParagraph(ctx, elem, caption);
            break;
        }
        case ElementType::Bibliography:
            for (const auto& entry : elem->children) {
                if (entry->type != ElementType::BibEntry) continue;
                // The number column's label leads its entry's line
                auto line = std::make_shared<Element>(ElementType::Paragraph);
                if (!entry->text.empty()) {
                    auto label = std::make_shared<Element>(ElementType::Text);
                    label->text = entry->text + " ";
                    line->children.push_back(label);
                }
                for (const auto& child : entry->children) line->children.push_back(child);
                ParaProps reference = props;
                reference.styleId = "Bibliography";
                emitParagraph(ctx, line, reference);
            }
            break;
        case ElementType::Heading: {
            int level = std::max(1, std::min(6, elem->level));
            ParaProps heading = props;
            heading.styleId = "Heading" + std::to_string(level);
            emitParagraph(ctx, elem, heading);
            break;
        }
        case ElementType::CodeBlock: {
            std::string source;
            for (const auto& child : elem->children) {
                if (child->type == ElementType::Text) source += child->text;
            }
            emitDiagramOrCode(ctx, source, elem->language, props);
            break;
        }
        case ElementType::MermaidDiagram:
            emitDiagramOrCode(ctx, elem->text, "mermaid", props);
            break;
        case ElementType::BlockQuote: {
            ParaProps quote = props;
            int kind = elem->alertKind >= 1 && elem->alertKind <= 5
                           ? elem->alertKind
                           : 0;
            if (kind) {
                const auto& alert = kAlerts[kind - 1];
                std::string color = hexOfRgb(
                    ctx.app.theme.isDark ? alert.dark : alert.light);
                quote.borderColor = color;
                quote.indentTwips = 240;
                // Title line with the viewer's icon and label
                ctx.body += "<w:p><w:pPr><w:pBdr><w:left w:val=\"single\" "
                            "w:sz=\"24\" w:space=\"12\" w:color=\"" + color +
                            "\"/></w:pBdr><w:ind w:left=\"240\"/></w:pPr>"
                            "<w:r><w:rPr><w:b/><w:color w:val=\"" + color +
                            "\"/></w:rPr><w:t xml:space=\"preserve\">" +
                            xmlEscape(alert.title) + "</w:t></w:r></w:p>";
            } else {
                quote.borderColor = ctx.quoteBorderHex;
                quote.indentTwips = 240;
                quote.extraRunProps = ctx.mutedHex;
            }
            // The bare text of a raw HTML quote, with no <p> around it, and
            // the inline tags beside it form one paragraph, as on screen.
            // Taken one by one, each was a paragraph and bare text was lost.
            std::vector<ElementPtr> run;
            for (const auto& child : elem->children) {
                if (isInlineElement(child->type)) {
                    run.push_back(child);
                    continue;
                }
                if (!run.empty()) emitInlineRun(ctx, run, quote);
                run.clear();
                walkBlocks(ctx, child, quote, listDepth);
            }
            if (!run.empty()) emitInlineRun(ctx, run, quote);
            break;
        }
        case ElementType::List: {
            int numId;
            if (elem->ordered) {
                ctx.orderedListStarts.push_back(elem->start);
                numId = 1 + (int)ctx.orderedListStarts.size();
            } else {
                numId = 1;
            }
            for (const auto& child : elem->children) {
                if (child->type != ElementType::ListItem) continue;
                ParaProps item = props;
                if (child->isTask) {
                    item.numId = 0;
                    item.indentTwips = 360 + listDepth * 360;
                } else {
                    item.numId = numId;
                    item.ilvl = std::min(8, listDepth);
                }
                // Direct inline children form the item's paragraph; nested
                // blocks (lists, paragraphs) recurse
                std::string runs;
                RunProps runProps;
                bool paragraphOpen = false;
                auto openItem = [&]() {
                    if (paragraphOpen) return;
                    ctx.body += "<w:p>" + paraPropsXml(item);
                    if (child->isTask) {
                        ctx.body +=
                            "<w:r><w:t xml:space=\"preserve\">" +
                            std::string(child->taskChecked
                                            ? "\xE2\x98\x91 "
                                            : "\xE2\x98\x90 ") +
                            "</w:t></w:r>";
                    }
                    paragraphOpen = true;
                };
                for (const auto& grand : child->children) {
                    bool isBlock =
                        grand->type == ElementType::List ||
                        grand->type == ElementType::Paragraph ||
                        grand->type == ElementType::CodeBlock ||
                        grand->type == ElementType::BlockQuote ||
                        grand->type == ElementType::Table ||
                        // An HTML block that holds a table (#325)
                        (grand->type == ElementType::HtmlBlock &&
                         std::any_of(grand->children.begin(), grand->children.end(), [](const ElementPtr& e) {
                             return e->type == ElementType::Table;
                         }));
                    if (grand->type == ElementType::Paragraph &&
                        !paragraphOpen) {
                        // First paragraph joins the numbered item itself
                        openItem();
                        for (const auto& inlineChild : grand->children) {
                            walkInline(ctx, inlineChild, runProps, ctx.body);
                        }
                        continue;
                    }
                    if (isBlock) {
                        if (paragraphOpen) {
                            ctx.body += "</w:p>";
                            paragraphOpen = false;
                        }
                        ParaProps nested = props;
                        if (grand->type != ElementType::List) {
                            nested.indentTwips =
                                720 + listDepth * 360;
                        }
                        walkBlocks(ctx, grand, nested, listDepth + 1);
                    } else {
                        openItem();
                        walkInline(ctx, grand, runProps, ctx.body);
                    }
                }
                if (paragraphOpen) {
                    ctx.body += "</w:p>";
                } else if (child->children.empty()) {
                    openItem();
                    ctx.body += "</w:p>";
                }
                (void)runs;
            }
            break;
        }
        case ElementType::ListItem:
            for (const auto& child : elem->children) {
                walkBlocks(ctx, child, props, listDepth);
            }
            break;
        case ElementType::HorizontalRule:
            ctx.body += "<w:p><w:pPr><w:pBdr><w:bottom w:val=\"single\" "
                        "w:sz=\"6\" w:space=\"1\" w:color=\"" +
                        ctx.ruleHex + "\"/></w:pBdr></w:pPr></w:p>";
            break;
        case ElementType::Table: {
            // A <caption> stands over its table
            for (const auto& child : elem->children) {
                if (child->type == ElementType::Caption) walkBlocks(ctx, child, props, listDepth);
            }
            ctx.body +=
                "<w:tbl><w:tblPr><w:tblW w:w=\"0\" w:type=\"auto\"/>"
                "<w:tblBorders>"
                "<w:top w:val=\"single\" w:sz=\"4\" w:color=\"" +
                ctx.borderHex + "\"/>"
                "<w:left w:val=\"single\" w:sz=\"4\" w:color=\"" +
                ctx.borderHex + "\"/>"
                "<w:bottom w:val=\"single\" w:sz=\"4\" w:color=\"" +
                ctx.borderHex + "\"/>"
                "<w:right w:val=\"single\" w:sz=\"4\" w:color=\"" +
                ctx.borderHex + "\"/>"
                "<w:insideH w:val=\"single\" w:sz=\"4\" w:color=\"" +
                ctx.borderHex + "\"/>"
                "<w:insideV w:val=\"single\" w:sz=\"4\" w:color=\"" +
                ctx.borderHex + "\"/>"
                "</w:tblBorders></w:tblPr>";
            // A pipe table's first row is its header. A table written in
            // HTML (#325) has the header cells it marks and cells over
            // several columns (gridSpan) or rows: Word wants a cell in
            // every row such a cell covers, merged into the one above
            const TableGrid grid = tableGrid(*elem);
            ctx.body += "<w:tblGrid>";
            for (int col = 0; col < grid.colCount; ++col) ctx.body += "<w:gridCol/>";
            ctx.body += "</w:tblGrid>";
            for (int r = 0; r < grid.rowCount; r++) {
                ctx.body += "<w:tr>";
                for (int c = 0; c < grid.colCount;) {
                    const int slot = grid.at(r, c);
                    if (slot < 0) {
                        ctx.body += "<w:tc><w:tcPr/><w:p/></w:tc>";
                        c++;
                        continue;
                    }
                    const TableGrid::Cell& at = grid.cells[(size_t)slot];
                    const Element* cell = at.cell;
                    const bool header = at.header;
                    ctx.body += "<w:tc><w:tcPr>";
                    if (at.colSpan > 1) ctx.body += "<w:gridSpan w:val=\"" + std::to_string(at.colSpan) + "\"/>";
                    if (at.rowSpan > 1) ctx.body += at.row == r ? "<w:vMerge w:val=\"restart\"/>" : "<w:vMerge/>";
                    if (header) {
                        ctx.body += "<w:shd w:val=\"clear\" "
                                    "w:color=\"auto\" w:fill=\"" +
                                    ctx.codeBgHex + "\"/>";
                    }
                    ctx.body += "</w:tcPr><w:p>";
                    c += at.colSpan;
                    if (at.row != r) {
                        ctx.body += "</w:p></w:tc>";
                        continue;
                    }
                    std::string paraProps;
                    if (cell->align == 2) {
                        paraProps += "<w:jc w:val=\"center\"/>";
                    } else if (cell->align == 3) {
                        paraProps += "<w:jc w:val=\"right\"/>";
                    }
                    if (!paraProps.empty()) {
                        ctx.body += "<w:pPr>" + paraProps + "</w:pPr>";
                    }
                    RunProps cellProps;
                    cellProps.bold = header;
                    for (const auto& child : cell->children) {
                        walkInline(ctx, child, cellProps, ctx.body);
                    }
                    ctx.body += "</w:p></w:tc>";
                }
                ctx.body += "</w:tr>";
            }
            ctx.body += "</w:tbl><w:p/>";
            break;
        }
        case ElementType::TableRow:
        case ElementType::TableCell:
        case ElementType::HtmlBlock:
            for (const auto& child : elem->children) {
                walkBlocks(ctx, child, props, listDepth);
            }
            break;
        case ElementType::MathDisplay:
            emitDisplayMath(ctx, elem, props);
            break;
        default:
            // Inline elements reaching block level wrap in a paragraph
            emitParagraph(ctx, elem, props);
            break;
    }
}

// --------------------------------------------------------------------------
// Package parts
// --------------------------------------------------------------------------

std::string stylesXml(const DocxCtx& ctx) {
    // Viewer pixel sizes: body 16, code 14, headings 32/26/22/18/16/14.
    // Word half-points are px * 1.5 at 96dpi.
    const int* headingSizes = ctx.headingHalfPoints;
    const std::string bodySize = std::to_string(ctx.bodyHalfPoints), codeSize = std::to_string(ctx.codeHalfPoints);
    const std::string bodyRun = rFontsXml(ctx.bodyFont, ctx.bodyEastAsia) +
        "<w:color w:val=\"" + ctx.textHex + "\"/>"
        "<w:sz w:val=\"" + bodySize + "\"/><w:szCs w:val=\"" + bodySize + "\"/>";
    // The Normal style repeats the defaults: Word in Chinese otherwise sets
    // CJK text in its own East Asian default, DengXian, rather than the
    // theme's face (#256)
    std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<w:styles "
        "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/"
        "main\">"
        "<w:docDefaults><w:rPrDefault><w:rPr>" + bodyRun +
        "</w:rPr></w:rPrDefault><w:pPrDefault><w:pPr>"
        "<w:spacing w:after=\"" + std::to_string(ctx.bodyAfter) + "\" w:line=\"" + std::to_string(ctx.line) +
        "\" w:lineRule=\"auto\"/>"
        "</w:pPr></w:pPrDefault></w:docDefaults>"
        "<w:style w:type=\"paragraph\" w:default=\"1\" w:styleId=\"Normal\">"
        "<w:name w:val=\"Normal\"/><w:rPr>" + bodyRun + "</w:rPr></w:style>";
    for (int i = 0; i < 6; i++) {
        std::string n = std::to_string(i + 1);
        xml += "<w:style w:type=\"paragraph\" w:styleId=\"Heading" + n +
               "\"><w:name w:val=\"heading " + n +
               "\"/><w:basedOn w:val=\"Normal\"/>"
               "<w:pPr><w:keepNext/><w:spacing w:before=\"" + std::to_string(ctx.headingBefore[i]) +
               "\" w:after=\"" + std::to_string(ctx.headingAfter[i]) + "\"/>" + ctx.headingExtra[i] +
               "<w:outlineLvl w:val=\"" + std::to_string(i) + "\"/></w:pPr><w:rPr>" +
               (ctx.headingFont.empty() ? std::string()
                                        : rFontsXml(ctx.headingFont, ctx.headingEastAsia)) +
               (ctx.headingBold[i] ? "<w:b/>" : "") + (ctx.headingItalic[i] ? "<w:i/>" : "") + "<w:color "
               "w:val=\"" + ctx.headingColors[i] + "\"/><w:sz w:val=\"" +
               std::to_string(headingSizes[i]) + "\"/><w:szCs w:val=\"" +
               std::to_string(headingSizes[i]) + "\"/></w:rPr></w:style>";
    }
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"CodeBlock\">"
           "<w:name w:val=\"Code Block\"/><w:basedOn w:val=\"Normal\"/>"
           "<w:pPr><w:shd w:val=\"clear\" w:color=\"auto\" w:fill=\"" +
           ctx.codeBgHex + "\"/><w:spacing w:after=\"160\"/></w:pPr>"
           "<w:rPr>" + rFontsXml(ctx.monoFont, ctx.monoEastAsia) +
           "<w:sz w:val=\"" + codeSize + "\"/><w:szCs w:val=\"" + codeSize + "\"/></w:rPr></w:style>";
    // References with a hanging indent, and figure and table captions
    // (Scholar), as Word names its own
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Bibliography\">"
           "<w:name w:val=\"Bibliography\"/><w:basedOn w:val=\"Normal\"/>"
           "<w:pPr><w:spacing w:after=\"120\"/><w:ind w:left=\"720\" w:hanging=\"720\"/></w:pPr></w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Caption\">"
           "<w:name w:val=\"caption\"/><w:basedOn w:val=\"Normal\"/>"
           "<w:pPr><w:spacing w:after=\"200\"/></w:pPr>"
           "<w:rPr><w:i/><w:sz w:val=\"20\"/><w:szCs w:val=\"20\"/></w:rPr></w:style>";
    // A paper's title block (paper.h): Word's Title and Subtitle and
    // pandoc's Author, Date, Abstract Title and Abstract, centred and set
    // off as LaTeX sets them, for a journal's template to restyle
    const std::string headingFace =
        ctx.headingFont.empty() ? std::string() : rFontsXml(ctx.headingFont, ctx.headingEastAsia);
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Title\">"
           "<w:name w:val=\"Title\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/>"
           "<w:pPr><w:keepNext/><w:spacing w:before=\"240\" w:after=\"120\"/><w:jc w:val=\"center\"/></w:pPr>"
           "<w:rPr>" + headingFace + "<w:b/><w:color w:val=\"" + ctx.headingHex + "\"/>"
           "<w:sz w:val=\"40\"/><w:szCs w:val=\"40\"/></w:rPr></w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Subtitle\">"
           "<w:name w:val=\"Subtitle\"/><w:basedOn w:val=\"Title\"/><w:next w:val=\"Normal\"/>"
           "<w:pPr><w:spacing w:before=\"0\" w:after=\"240\"/></w:pPr>"
           "<w:rPr><w:b w:val=\"0\"/><w:sz w:val=\"30\"/><w:szCs w:val=\"30\"/></w:rPr></w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Author\">"
           "<w:name w:val=\"Author\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/>"
           "<w:pPr><w:keepNext/><w:spacing w:after=\"60\"/><w:jc w:val=\"center\"/></w:pPr>"
           "<w:rPr><w:sz w:val=\"26\"/><w:szCs w:val=\"26\"/></w:rPr></w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Affiliation\">"
           "<w:name w:val=\"Affiliation\"/><w:basedOn w:val=\"Author\"/><w:next w:val=\"Normal\"/>"
           "<w:rPr><w:i/><w:color w:val=\"" + ctx.mutedHex + "\"/><w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/>"
           "</w:rPr></w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Date\">"
           "<w:name w:val=\"Date\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/>"
           "<w:pPr><w:keepNext/><w:spacing w:before=\"120\" w:after=\"240\"/><w:jc w:val=\"center\"/></w:pPr>"
           "</w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"AbstractTitle\">"
           "<w:name w:val=\"Abstract Title\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Abstract\"/>"
           "<w:pPr><w:keepNext/><w:spacing w:before=\"240\" w:after=\"60\"/><w:jc w:val=\"center\"/></w:pPr>"
           "<w:rPr><w:b/><w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/></w:rPr></w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Abstract\">"
           "<w:name w:val=\"Abstract\"/><w:basedOn w:val=\"Normal\"/><w:next w:val=\"Normal\"/>"
           "<w:pPr><w:spacing w:after=\"120\"/><w:ind w:left=\"720\" w:right=\"720\"/></w:pPr>"
           "<w:rPr><w:sz w:val=\"22\"/><w:szCs w:val=\"22\"/></w:rPr></w:style>";
    xml += "<w:style w:type=\"paragraph\" w:styleId=\"Keywords\">"
           "<w:name w:val=\"Keywords\"/><w:basedOn w:val=\"Abstract\"/><w:next w:val=\"Normal\"/>"
           "<w:pPr><w:spacing w:after=\"360\"/></w:pPr></w:style>";
    xml += "<w:style w:type=\"character\" w:styleId=\"Hyperlink\">"
           "<w:name w:val=\"Hyperlink\"/><w:rPr><w:color w:val=\"" +
           ctx.linkHex + "\"/><w:u w:val=\"single\"/></w:rPr></w:style>";
    xml += "</w:styles>";
    return xml;
}

std::string numberingXml(const DocxCtx& ctx) {
    std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<w:numbering "
        "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/"
        "main\">";
    // Abstract 0: bullets cycling three glyphs
    xml += "<w:abstractNum w:abstractNumId=\"0\">";
    const char* bullets[3] = {"\xE2\x80\xA2", "\xE2\x97\xA6", "\xE2\x96\xAA"};
    for (int level = 0; level < 9; level++) {
        xml += "<w:lvl w:ilvl=\"" + std::to_string(level) +
               "\"><w:start w:val=\"1\"/><w:numFmt w:val=\"bullet\"/>"
               "<w:lvlText w:val=\"" + std::string(bullets[level % 3]) +
               "\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"" +
               std::to_string(360 + level * 360) + "\" w:hanging=\"360\"/>"
               "</w:pPr></w:lvl>";
    }
    xml += "</w:abstractNum>";
    // Abstract 1: decimal at every level
    xml += "<w:abstractNum w:abstractNumId=\"1\">";
    for (int level = 0; level < 9; level++) {
        xml += "<w:lvl w:ilvl=\"" + std::to_string(level) +
               "\"><w:start w:val=\"1\"/><w:numFmt w:val=\"decimal\"/>"
               "<w:lvlText w:val=\"%" + std::to_string(level + 1) +
               ".\"/><w:lvlJc w:val=\"left\"/><w:pPr><w:ind w:left=\"" +
               std::to_string(360 + level * 360) + "\" w:hanging=\"360\"/>"
               "</w:pPr></w:lvl>";
    }
    xml += "</w:abstractNum>";
    xml += "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>";
    for (size_t i = 0; i < ctx.orderedListStarts.size(); i++) {
        xml += "<w:num w:numId=\"" + std::to_string(i + 2) +
               "\"><w:abstractNumId w:val=\"1\"/>"
               "<w:lvlOverride w:ilvl=\"0\"><w:startOverride w:val=\"" +
               std::to_string(std::max(1, ctx.orderedListStarts[i])) +
               "\"/></w:lvlOverride></w:num>";
    }
    xml += "</w:numbering>";
    return xml;
}

}  // namespace

bool exportDocxFile(App& app, const std::wstring& path) {
    if (exportWouldOverwriteSource(app, path)) return false;
    if (!app.root) return false;

    DocxCtx ctx{app};
    // Deletes the sync-PlantUML fallback's temp subtree when this export
    // ends (no-op unless a fence actually rendered into it).
    PlantumlExportTempGuard plantumlTempGuard{app, ctx};

    if (!app.currentFile.empty()) {
        std::wstring wide = toWide(app.currentFile);
        size_t slash = wide.find_last_of(L"/\\");
        if (slash != std::wstring::npos) ctx.baseDir = wide.substr(0, slash);
    }

    const D2DTheme& theme = app.theme;
    bool dark = theme.isDark;
    // Dark themes bake accent hues but keep readable text on white paper
    ctx.textHex = dark ? "1F1F1F" : hex6(theme.text);
    ctx.headingHex = dark ? "111111" : hex6(theme.heading);
    for (int i = 0; i < 6; ++i)
        ctx.headingColors[i] = theme.headingColors[i] ? hex6(*theme.headingColors[i]) : ctx.headingHex;
    if (theme.highlightBackground) ctx.highlightBgHex = hex6(*theme.highlightBackground);
    if (theme.highlightText) ctx.highlightTextHex = hex6(*theme.highlightText);
    if (auto c = themeEmphasisColor(theme, true, false)) ctx.boldHex = hex6(*c);
    if (auto c = themeEmphasisColor(theme, false, true)) ctx.italicHex = hex6(*c);
    if (auto c = themeEmphasisColor(theme, true, true)) ctx.boldItalicHex = hex6(*c);
    D2D1_COLOR_F muted = theme.text;
    muted.a = 0.65f;
    ctx.mutedHex = dark ? "555555" : hexOver(muted, theme.background);
    ctx.codeBgHex = dark ? "F2F0EE" : hex6(theme.codeBackground);
    if (theme.inlineCode) ctx.inlineCodeHex = hex6(*theme.inlineCode);
    // A dark theme's own colours would sit on white paper, so as for code
    // blocks an explicit inline colour gives way to the light paper shade
    ctx.inlineCodeBgHex = ctx.codeBgHex;
    if (theme.inlineCodeBackground) {
        ctx.inlineCodeBgHex = theme.inlineCodeBackground->a <= 0.0f ? std::string()
                              : dark ? "F2F0EE" : hex6(*theme.inlineCodeBackground);
    }
    D2D1_COLOR_F border = theme.text;
    border.a = 0.25f;
    ctx.borderHex = dark ? "C8C8C8" : hexOver(border, theme.background);
    ctx.ruleHex = theme.rule ? hex6(*theme.rule) : ctx.borderHex;
    ctx.accentHex = hex6(theme.accent);
    ctx.linkHex = hex6(theme.link);
    ctx.quoteBorderHex =
        dark ? "BBBBBB" : hex6(theme.blockquoteBorder);
    // The theme's type: Word's half-points are px * 1.5 at 96 dpi, and its
    // single line already holds a font's own leading, about 1.2 of its size
    auto halfPoints = [](float px) { return std::max(2, (int)std::lround(px * 1.5f)); };
    if (theme.bodySize > 0) ctx.bodyHalfPoints = halfPoints(theme.bodySize);
    if (theme.codeSize > 0) ctx.codeHalfPoints = halfPoints(theme.codeSize);
    for (int i = 0; i < 6; ++i) {
        if (theme.headingSize[i] > 0) ctx.headingHalfPoints[i] = halfPoints(theme.headingSize[i]);
        if (theme.headingWeight[i] > 0) ctx.headingBold[i] = theme.headingWeight[i] >= 600;
        ctx.headingItalic[i] = theme.headingItalic[i];
    }
    if (theme.lineHeight > 0) ctx.line = std::clamp((int)std::lround(240.0f * theme.lineHeight / 1.2f), 240, 720);
    // A CSS theme's own spacing, a heading's border and alignment, the code
    // block's shading and the quote's bar (page_style.h); colours only on a
    // light theme, as the paper is white
    auto twips = [](float px) { return std::max(0, (int)std::lround(px * 15.0f)); };
    if (const page::Style p = page::lookup(app, {"p"})) {
        if (p.has(css::Prop::MarginBottom)) ctx.bodyAfter = twips(p->margin[2]);
    }
    static const char* const tags[6] = {"h1", "h2", "h3", "h4", "h5", "h6"};
    for (int i = 0; i < 6; ++i) {
        const page::Style h = page::lookup(app, {tags[i]});
        if (!h) break;
        if (h.has(css::Prop::MarginTop)) ctx.headingBefore[i] = twips(h->margin[0]);
        if (h.has(css::Prop::MarginBottom)) ctx.headingAfter[i] = twips(h->margin[2]);
        const css::Border& rule = h->border[2];
        // (Heading separators, the setting, takes the line under the two top levels away here too)
        if ((h.has(css::Prop::BorderBottomWidth) || h.has(css::Prop::BorderBottomStyle)) &&
            rule.style != css::LineStyle::None && rule.width > 0 && (i >= 2 || app.headingRules)) {
            const std::string color = !dark && h.has(css::Prop::BorderBottomColor) ? hex6(page::color(rule.color))
                                                                                   : ctx.borderHex;
            ctx.headingExtra[i] += "<w:pBdr><w:bottom w:val=\"single\" w:sz=\"" +
                                   std::to_string(std::clamp((int)std::lround(rule.width * 6.0f), 2, 96)) +
                                   "\" w:space=\"4\" w:color=\"" + color + "\"/></w:pBdr>";
        }
        if (h.has(css::Prop::TextAlign) && h->textAlign == css::TextAlign::Center) ctx.headingExtra[i] += "<w:jc w:val=\"center\"/>";
        else if (h.has(css::Prop::TextAlign) && h->textAlign == css::TextAlign::Right) ctx.headingExtra[i] += "<w:jc w:val=\"right\"/>";
    }
    if (const page::Style pre = page::lookup(app, {"pre"}); pre && !dark && pre.has(css::Prop::BackgroundColor) &&
                                                            pre->backgroundColor.a > 0) {
        ctx.codeBgHex = hex6(page::color(pre->backgroundColor));
    }
    if (const page::Style quote = page::lookup(app, {"blockquote"})) {
        const css::Border& bar = quote->border[3];
        if (quote.has(css::Prop::BorderLeftWidth) || quote.has(css::Prop::BorderLeftStyle)) {
            ctx.quoteBorderEighths = bar.style == css::LineStyle::None ? 0 : std::clamp((int)std::lround(bar.width * 6.0f), 2, 96);
        }
        if (!dark && quote.has(css::Prop::BorderLeftColor)) ctx.quoteBorderHex = hex6(page::color(bar.color));
    }
    g_quoteBorderEighths = ctx.quoteBorderEighths;
    ctx.bodyFont = xmlEscape(toUtf8(theme.fontFamily));
    ctx.monoFont = xmlEscape(toUtf8(theme.codeFontFamily));
    ctx.bodyEastAsia = xmlEscape(toUtf8(documentCjkFamily(app, theme.fontFamily)));
    ctx.monoEastAsia = xmlEscape(toUtf8(documentCjkFamily(app, theme.codeFontFamily)));
    // headingfont= (#155) applies to Word's heading styles too
    const wchar_t* headingFace = themeHeadingFont(theme);
    if (headingFace && wcscmp(headingFace, theme.fontFamily) != 0) {
        ctx.headingFont = xmlEscape(toUtf8(headingFace));
        ctx.headingEastAsia = xmlEscape(toUtf8(documentCjkFamily(app, headingFace)));
    }

    ParaProps rootProps;
    walkBlocks(ctx, app.root, rootProps, 0);
    std::string footnoteXml;
    if (!ctx.footnotes.empty() || ctx.thanksId) {
        footnoteXml = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
            "<w:footnotes xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\" "
            "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" "
            "xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\">"
            "<w:footnote w:type=\"separator\" w:id=\"-1\"><w:p><w:r><w:separator/></w:r></w:p></w:footnote>"
            "<w:footnote w:type=\"continuationSeparator\" w:id=\"0\"><w:p><w:r><w:continuationSeparator/></w:r></w:p></w:footnote>";
        std::string body = std::move(ctx.body);
        for (const auto& note : ctx.footnotes) {
            ctx.body.clear();
            for (const auto& child : note->children) {
                bool backlink = std::any_of(child->children.begin(), child->children.end(),
                    [](const ElementPtr& e) { return e->type == ElementType::FootnoteBacklink; });
                if (!backlink) walkBlocks(ctx, child, rootProps, 0);
            }
            std::string mark = "<w:r><w:rPr><w:vertAlign w:val=\"superscript\"/></w:rPr><w:footnoteRef/></w:r>";
            // Put the reference mark at the start of the first paragraph.
            if (ctx.body.rfind("<w:p>", 0) == 0) {
                size_t position = ctx.body.compare(5, 7, "<w:pPr>") == 0 ? ctx.body.find("</w:pPr>") + 8 : 5;
                ctx.body.insert(position, mark);
            } else ctx.body = "<w:p>" + mark + "</w:p>" + ctx.body;
            footnoteXml += "<w:footnote w:id=\"" + std::to_string(note->level) + "\">" + ctx.body + "</w:footnote>";
        }
        ctx.body = std::move(body);
        footnoteXml += ctx.thanksXml + "</w:footnotes>";
    }

    std::string document =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<w:document "
        "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/"
        "main\" "
        "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships\" "
        "xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/"
        "wordprocessingDrawing\">"
        "<w:body>" + ctx.body +
        "<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/>"
        "<w:pgMar w:top=\"1134\" w:right=\"1134\" w:bottom=\"1134\" "
        "w:left=\"1134\" w:header=\"708\" w:footer=\"708\" "
        "w:gutter=\"0\"/></w:sectPr></w:body></w:document>";

    std::string contentTypes =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Types "
        "xmlns=\"http://schemas.openxmlformats.org/package/2006/"
        "content-types\">"
        "<Default Extension=\"rels\" "
        "ContentType=\"application/vnd.openxmlformats-package."
        "relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Default Extension=\"png\" ContentType=\"image/png\"/>"
        "<Default Extension=\"jpeg\" ContentType=\"image/jpeg\"/>"
        "<Default Extension=\"gif\" ContentType=\"image/gif\"/>"
        "<Override PartName=\"/word/document.xml\" "
        "ContentType=\"application/vnd.openxmlformats-officedocument."
        "wordprocessingml.document.main+xml\"/>"
        "<Override PartName=\"/word/styles.xml\" "
        "ContentType=\"application/vnd.openxmlformats-officedocument."
        "wordprocessingml.styles+xml\"/>"
        "<Override PartName=\"/word/numbering.xml\" "
        "ContentType=\"application/vnd.openxmlformats-officedocument."
        "wordprocessingml.numbering+xml\"/>"
        "<Override PartName=\"/word/settings.xml\" "
        "ContentType=\"application/vnd.openxmlformats-officedocument."
        "wordprocessingml.settings+xml\"/>"
        "</Types>";

    if (!footnoteXml.empty()) contentTypes.insert(contentTypes.find("</Types>"),
        "<Override PartName=\"/word/footnotes.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.footnotes+xml\"/>");

    std::string rootRels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Relationships "
        "xmlns=\"http://schemas.openxmlformats.org/package/2006/"
        "relationships\">"
        "<Relationship Id=\"rId1\" "
        "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/officeDocument\" Target=\"word/document.xml\"/>"
        "</Relationships>";

    std::string documentRels =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Relationships "
        "xmlns=\"http://schemas.openxmlformats.org/package/2006/"
        "relationships\">"
        "<Relationship Id=\"rId1\" "
        "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/styles\" Target=\"styles.xml\"/>"
        "<Relationship Id=\"rId2\" "
        "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/numbering\" Target=\"numbering.xml\"/>"
        "<Relationship Id=\"rId3\" "
        "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/"
        "relationships/settings\" Target=\"settings.xml\"/>";
    for (const auto& rel : ctx.relationships) documentRels += rel;
    std::string footnoteRels = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
    for (const auto& rel : ctx.relationships) footnoteRels += rel;
    footnoteRels += "</Relationships>";
    if (!footnoteXml.empty()) documentRels += "<Relationship Id=\"rId" + std::to_string(ctx.nextRelId++) +
        "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/footnotes\" Target=\"footnotes.xml\"/>";
    documentRels += "</Relationships>";

    // Without a settings part Word opens the file in Compatibility Mode
    std::string settings =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<w:settings "
        "xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/"
        "main\"><w:compat><w:compatSetting w:name=\"compatibilityMode\" "
        "w:uri=\"http://schemas.microsoft.com/office/word\" "
        "w:val=\"15\"/></w:compat></w:settings>";

    ZipWriter zip;
    zip.add("[Content_Types].xml", contentTypes);
    zip.add("_rels/.rels", rootRels);
    zip.add("word/document.xml", document);
    if (!footnoteXml.empty()) {
        zip.add("word/footnotes.xml", footnoteXml);
        zip.add("word/_rels/footnotes.xml.rels", footnoteRels);
    }
    zip.add("word/_rels/document.xml.rels", documentRels);
    zip.add("word/styles.xml", stylesXml(ctx));
    zip.add("word/numbering.xml", numberingXml(ctx));
    zip.add("word/settings.xml", settings);
    for (const auto& media : ctx.media) {
        zip.add("word/media/" + media.first, media.second);
    }
    std::string package = zip.finish();

    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(package.data(), package.size());
    return out.good();
}

// Rasterizes a native Mermaid diagram into an ID2D1Bitmap for the lightbox.
// Up to 4096 px per axis it is drawn larger than on the page, so that it
// stays crisp zoomed in; a diagram bigger than that is drawn at its own size,
// and smaller only where a bitmap could not hold it or would take more than
// 160 MB. Caller owns the returned COM reference.
ID2D1Bitmap* renderDiagramBitmap(App& app, const std::string& sourceUtf8,
                                 float scale) {
    if (!app.renderTarget) return nullptr;
    float effectiveScale = std::max(1.0f, scale);
    mermaidext::Built built = buildDiagramPrims(app, sourceUtf8, effectiveScale);
    if (!built.ok || built.prims.empty()) return nullptr;
    constexpr float kMaxDim = 4096.0f;
    if (built.width > kMaxDim || built.height > kMaxDim) {
        float shrink = std::min(kMaxDim / std::max(1.0f, built.width),
                                kMaxDim / std::max(1.0f, built.height));
        effectiveScale = std::max(1.0f, effectiveScale * shrink);
        built = buildDiagramPrims(app, sourceUtf8, effectiveScale);
        if (!built.ok || built.prims.empty()) return nullptr;
    }
    const float most = (float)std::min<UINT32>(16000, app.renderTarget->GetMaximumBitmapSize());
    constexpr float kMostPixels = 40e6f;
    // Text does not shrink in exact proportion, so look again
    for (int pass = 0; pass < 3; ++pass) {
        const float shrink = std::min({most / std::max(1.0f, built.width), most / std::max(1.0f, built.height),
                                       std::sqrt(kMostPixels / std::max(1.0f, built.width * built.height))});
        if (shrink >= 1.0f) break;
        effectiveScale *= shrink * 0.98f;
        built = buildDiagramPrims(app, sourceUtf8, effectiveScale);
        if (!built.ok || built.prims.empty()) return nullptr;
    }
    RasterTarget rt;
    if (!rt.open(app, built.width, built.height)) return nullptr;
    rt.target->BeginDraw();
    rt.target->Clear(app.theme.background);
    drawPrims(app, rt, built, effectiveScale);
    if (FAILED(rt.target->EndDraw())) return nullptr;
    ID2D1Bitmap* d2dBitmap = nullptr;
    if (FAILED(app.renderTarget->CreateBitmapFromWicBitmap(
            rt.bitmap, nullptr, &d2dBitmap))) {
        return nullptr;
    }
    return d2dBitmap;
}

// Rasterizes the diagram exactly like the DOCX path, then hands the pixels
// to the clipboard as CF_DIB (universal) plus a "PNG" stream (kept by apps
// that prefer lossless with metadata)
bool copyDiagramImage(App& app, HWND hwnd, const std::string& sourceUtf8, bool* held) {
    mermaidext::Built built = buildDiagramPrims(app, sourceUtf8, kRasterScale);
    if (!built.ok || built.prims.empty()) return false;
    RasterTarget rt;
    if (!rt.open(app, built.width, built.height)) return false;
    rt.target->BeginDraw();
    rt.target->Clear(app.theme.background);
    drawPrims(app, rt, built, kRasterScale);
    if (FAILED(rt.target->EndDraw())) return false;

    UINT stride = rt.width * 4;
    std::vector<BYTE> pixels((size_t)stride * rt.height);
    if (FAILED(rt.bitmap->CopyPixels(nullptr, stride, (UINT)pixels.size(),
                                     pixels.data()))) {
        return false;
    }

    // CF_DIB: header plus bottom-up 32bpp rows (background is opaque, so
    // the ignored alpha byte is 255 everywhere)
    HGLOBAL dib = GlobalAlloc(GMEM_MOVEABLE,
                              sizeof(BITMAPINFOHEADER) + pixels.size());
    if (!dib) return false;
    if (BYTE* out = (BYTE*)GlobalLock(dib)) {
        BITMAPINFOHEADER hdr{};
        hdr.biSize = sizeof(hdr);
        hdr.biWidth = (LONG)rt.width;
        hdr.biHeight = (LONG)rt.height;
        hdr.biPlanes = 1;
        hdr.biBitCount = 32;
        hdr.biCompression = BI_RGB;
        hdr.biSizeImage = (DWORD)pixels.size();
        memcpy(out, &hdr, sizeof(hdr));
        for (UINT row = 0; row < rt.height; row++) {
            memcpy(out + sizeof(hdr) + (size_t)row * stride,
                   pixels.data() + (size_t)(rt.height - 1 - row) * stride,
                   stride);
        }
        GlobalUnlock(dib);
    } else {
        GlobalFree(dib);
        return false;
    }

    std::string png = encodeWicPng(app, rt.bitmap, rt.width, rt.height);
    HGLOBAL pngGlobal = nullptr;
    if (!png.empty()) {
        pngGlobal = GlobalAlloc(GMEM_MOVEABLE, png.size());
        if (pngGlobal) {
            if (void* bits = GlobalLock(pngGlobal)) {
                memcpy(bits, png.data(), png.size());
                GlobalUnlock(pngGlobal);
            } else {
                GlobalFree(pngGlobal);
                pngGlobal = nullptr;
            }
        }
    }

    if (!openClipboard(hwnd, held)) {
        GlobalFree(dib);
        if (pngGlobal) GlobalFree(pngGlobal);
        return false;
    }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_DIB, dib) != nullptr;
    if (!ok) GlobalFree(dib);
    if (pngGlobal) {
        UINT pngFormat = RegisterClipboardFormatW(L"PNG");
        if (!pngFormat || !SetClipboardData(pngFormat, pngGlobal)) {
            GlobalFree(pngGlobal);
        }
    }
    CloseClipboard();
    return ok;
}

// A rendered PlantUML PNG decoded at `scale` and composited over the
// active theme background, made opaque: PlantUML draws on a transparent
// page, which would leave a dark theme's light labels on white paper in
// Word, and CF_DIB consumers ignore alpha. Premultiplied BGRA rows.
bool plantumlOpaquePixels(App& app, const std::wstring& pngPath, UINT scale,
                          std::vector<BYTE>& pixels, UINT& outW, UINT& outH) {
    pixels.clear();
    outW = outH = 0;
    if (!ensureWic(app) || pngPath.empty() || scale == 0) return false;

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    IWICBitmapScaler* scaler = nullptr;

    if (SUCCEEDED(app.wicFactory->CreateDecoderFromFilename(
            pngPath.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame))) {
        UINT w = 0, h = 0;
        frame->GetSize(&w, &h);
        if (w > 0 && h > 0 && w <= 8000 && h <= 8000 &&
            SUCCEEDED(app.wicFactory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(
                frame, GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0,
                WICBitmapPaletteTypeCustom)) &&
            SUCCEEDED(app.wicFactory->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(converter, w * scale, h * scale,
                                         WICBitmapInterpolationModeFant))) {
            outW = w * scale;
            outH = h * scale;
            const UINT stride = outW * 4;
            pixels.resize((size_t)stride * outH);
            if (SUCCEEDED(scaler->CopyPixels(nullptr, stride,
                                             (UINT)pixels.size(),
                                             pixels.data()))) {
                // Premultiplied source over the opaque theme background:
                // out = src + bg * (1 - alpha), then alpha forced opaque.
                const float bgB = app.theme.background.b * 255.0f;
                const float bgG = app.theme.background.g * 255.0f;
                const float bgR = app.theme.background.r * 255.0f;
                for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
                    const float inv = 1.0f - pixels[i + 3] / 255.0f;
                    pixels[i + 0] =
                        (BYTE)std::min(255.0f, pixels[i + 0] + bgB * inv + 0.5f);
                    pixels[i + 1] =
                        (BYTE)std::min(255.0f, pixels[i + 1] + bgG * inv + 0.5f);
                    pixels[i + 2] =
                        (BYTE)std::min(255.0f, pixels[i + 2] + bgR * inv + 0.5f);
                    pixels[i + 3] = 255;
                }
            } else {
                pixels.clear();
            }
        }
    }
    if (scaler) scaler->Release();
    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    return !pixels.empty();
}

// Puts a rendered PlantUML PNG on the clipboard at 2x, mirroring the
// mermaid Image button (CF_DIB plus a "PNG" stream), composited over the
// theme background (plantumlOpaquePixels). Failure is silent: the caller
// shows no toast.
bool copyPlantumlImageToClipboard(App& app, const std::wstring& pngPath, bool* held) {
    UINT outW = 0, outH = 0;
    std::vector<BYTE> pixels;
    if (!plantumlOpaquePixels(app, pngPath, 2, pixels, outW, outH)) return false;

    // CF_DIB: header plus bottom-up 32bpp rows
    const UINT stride = outW * 4;
    HGLOBAL dib =
        GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + pixels.size());
    if (!dib) return false;
    if (BYTE* out = (BYTE*)GlobalLock(dib)) {
        BITMAPINFOHEADER hdr{};
        hdr.biSize = sizeof(hdr);
        hdr.biWidth = (LONG)outW;
        hdr.biHeight = (LONG)outH;
        hdr.biPlanes = 1;
        hdr.biBitCount = 32;
        hdr.biCompression = BI_RGB;
        hdr.biSizeImage = (DWORD)pixels.size();
        memcpy(out, &hdr, sizeof(hdr));
        for (UINT row = 0; row < outH; row++) {
            memcpy(out + sizeof(hdr) + (size_t)row * stride,
                   pixels.data() + (size_t)(outH - 1 - row) * stride,
                   stride);
        }
        GlobalUnlock(dib);
    } else {
        GlobalFree(dib);
        return false;
    }

    HGLOBAL pngGlobal = nullptr;
    IWICBitmap* wicBitmap = nullptr;
    if (SUCCEEDED(app.wicFactory->CreateBitmapFromMemory(
            outW, outH, GUID_WICPixelFormat32bppPBGRA, stride,
            (UINT)pixels.size(), pixels.data(), &wicBitmap))) {
        std::string png = encodeWicPng(app, wicBitmap, outW, outH);
        wicBitmap->Release();
        if (!png.empty()) {
            pngGlobal = GlobalAlloc(GMEM_MOVEABLE, png.size());
            if (pngGlobal) {
                if (void* bits = GlobalLock(pngGlobal)) {
                    memcpy(bits, png.data(), png.size());
                    GlobalUnlock(pngGlobal);
                } else {
                    GlobalFree(pngGlobal);
                    pngGlobal = nullptr;
                }
            }
        }
    }

    if (!openClipboard(app.hwnd, held)) {
        GlobalFree(dib);
        if (pngGlobal) GlobalFree(pngGlobal);
        return false;
    }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_DIB, dib) != nullptr;
    if (!ok) GlobalFree(dib);
    if (pngGlobal) {
        UINT pngFormat = RegisterClipboardFormatW(L"PNG");
        if (!pngFormat || !SetClipboardData(pngFormat, pngGlobal)) {
            GlobalFree(pngGlobal);
        }
    }
    CloseClipboard();
    return ok;
}

// Ctrl+V in the editor with a bitmap on the clipboard: encode it as PNG
// into the given file (screenshots land beside the document)
bool clipboardImageToPngFile(App& app, HWND hwnd, const std::wstring& path) {
    if (!IsClipboardFormatAvailable(CF_BITMAP) || !ensureWic(app)) {
        return false;
    }
    if (!openClipboard(hwnd)) return false;
    bool ok = false;
    if (HBITMAP hbm = (HBITMAP)GetClipboardData(CF_BITMAP)) {
        IWICBitmap* bitmap = nullptr;
        if (SUCCEEDED(app.wicFactory->CreateBitmapFromHBITMAP(
                hbm, nullptr, WICBitmapIgnoreAlpha, &bitmap))) {
            UINT w = 0, h = 0;
            bitmap->GetSize(&w, &h);
            std::string png = encodeWicPng(app, bitmap, w, h);
            bitmap->Release();
            if (!png.empty()) {
                std::ofstream out(path, std::ios::binary | std::ios::trunc);
                if (out) {
                    out.write(png.data(), (std::streamsize)png.size());
                    ok = out.good();
                }
            }
        }
    }
    CloseClipboard();
    return ok;
}

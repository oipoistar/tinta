#include "gdi_frame1.h"

#include "d2d_init.h"
#include "i18n.h"
#include "keymap.h"
#include "render.h"
#include "reader_paint.h"
#include "overlays.h"
#include "sheet_ui.h"
#include "sidepanels.h"
#include "startpage.h"
#include "tabs.h"
#include "ui_paint.h"
#include "utils.h"

#include <dwrite_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

inline uint8_t toByte(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    return static_cast<uint8_t>(v * 255.0f + 0.5f);
}

inline D2D1_COLOR_F mixColor(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return D2D1::ColorF(a.r + (b.r - a.r) * t,
                        a.g + (b.g - a.g) * t,
                        a.b + (b.b - a.b) * t,
                        a.a + (b.a - a.a) * t);
}

inline D2D1_COLOR_F withAlpha(D2D1_COLOR_F c, float a) {
    c.a = a;
    return c;
}

inline void blendOver(uint32_t& dst, uint8_t sr, uint8_t sg, uint8_t sb, float alpha) {
    if (alpha <= 0.0f) return;
    const uint32_t a = alpha >= 1.0f ? 255u : static_cast<uint32_t>(alpha * 255.0f + 0.5f);
    if (a == 0u) return;
    if (a >= 255u) {
        dst = 0xFF000000u | (static_cast<uint32_t>(sr) << 16) |
              (static_cast<uint32_t>(sg) << 8) | static_cast<uint32_t>(sb);
        return;
    }
    const uint32_t d = dst;
    const uint32_t inv = 255u - a;
    const uint32_t dr = (d >> 16) & 0xFFu;
    const uint32_t dg = (d >> 8) & 0xFFu;
    const uint32_t db = d & 0xFFu;
    const uint32_t outR = (static_cast<uint32_t>(sr) * a + dr * inv + 127u) / 255u;
    const uint32_t outG = (static_cast<uint32_t>(sg) * a + dg * inv + 127u) / 255u;
    const uint32_t outB = (static_cast<uint32_t>(sb) * a + db * inv + 127u) / 255u;
    dst = 0xFF000000u | (outR << 16) | (outG << 8) | outB;
}

inline void blendPremulOver(uint32_t& dst, float pr, float pg, float pb, float pa) {
    if (pa <= 0.001f) return;
    const uint32_t d = dst;
    const float inv = std::max(0.0f, 1.0f - pa);
    const float dr = static_cast<float>((d >> 16) & 0xFFu);
    const float dg = static_cast<float>((d >> 8) & 0xFFu);
    const float db = static_cast<float>(d & 0xFFu);
    const uint32_t outR = static_cast<uint32_t>(std::clamp(pr + dr * inv + 0.5f, 0.0f, 255.0f));
    const uint32_t outG = static_cast<uint32_t>(std::clamp(pg + dg * inv + 0.5f, 0.0f, 255.0f));
    const uint32_t outB = static_cast<uint32_t>(std::clamp(pb + db * inv + 0.5f, 0.0f, 255.0f));
    dst = 0xFF000000u | (outR << 16) | (outG << 8) | outB;
}

struct GdiFrame1Surface {
    IDWriteGdiInterop* gdiInterop = nullptr;
    IDWriteFactory2* dwriteFactory2 = nullptr;
    IDWriteBitmapRenderTarget* rt = nullptr;
    IDWriteRenderingParams* renderParams = nullptr;
    HMONITOR paramsMonitor = nullptr;

    int width = 0;
    int height = 0;
    int dibHeight = 0;
    uint32_t* bits = nullptr;
    int stridePx = 0;
    bool topDown = true;
    bool dirtyGdi = false;
    // The document's text holds a glyph in colour. Direct2D paints an emoji
    // from the font's gradients where it has them and this path only from
    // its flat layers, so such a frame is left to Direct2D: the picture must
    // not change when Direct2D takes over
    bool sawColorGlyphs = false;

    void flushGdi() {
        if (dirtyGdi) {
            GdiFlush();
            dirtyGdi = false;
        }
    }

    std::vector<BYTE> titleIconPixels;
    int titleIconW = 0, titleIconH = 0;
    bool titleIconTried = false;

    std::vector<BYTE> heroIconPixels;
    int heroIconW = 0, heroIconH = 0;
    bool heroIconTried = false;

    ~GdiFrame1Surface() {
        if (renderParams) { renderParams->Release(); renderParams = nullptr; }
        if (rt) { rt->Release(); rt = nullptr; }
        if (dwriteFactory2) { dwriteFactory2->Release(); dwriteFactory2 = nullptr; }
        if (gdiInterop) { gdiInterop->Release(); gdiInterop = nullptr; }
    }

    uint32_t* rowPtr(int y) const {
        return topDown ? (bits + (size_t)y * (size_t)stridePx)
                       : (bits + (size_t)(dibHeight - 1 - y) * (size_t)stridePx);
    }

    bool bindDib() {
        bits = nullptr;
        stridePx = 0;
        dibHeight = 0;
        if (!rt) return false;
        HDC memDc = rt->GetMemoryDC();
        if (!memDc) return false;
        HBITMAP hbm = (HBITMAP)GetCurrentObject(memDc, OBJ_BITMAP);
        if (!hbm) return false;
        DIBSECTION ds{};
        if (GetObjectW(hbm, sizeof(ds), &ds) < (int)sizeof(BITMAP)) return false;
        if (!ds.dsBm.bmBits || ds.dsBm.bmBitsPixel != 32 || ds.dsBm.bmWidthBytes <= 0) return false;
        if (ds.dsBm.bmWidth < width || ds.dsBm.bmHeight < height) return false;
        bits = static_cast<uint32_t*>(ds.dsBm.bmBits);
        stridePx = ds.dsBm.bmWidthBytes / 4;
        dibHeight = ds.dsBm.bmHeight;
        // Probe screen (0, 0) via GDI so rowPtr(y) always matches the exact
        // row orientation used by IDWriteBitmapRenderTarget::DrawGlyphRun and BitBlt.
        bits[0] = 0u;
        if (dibHeight > 1) {
            bits[(size_t)(dibHeight - 1) * (size_t)stridePx] = 0u;
        }
        SetPixelV(memDc, 0, 0, RGB(0x12, 0x34, 0x56));
        GdiFlush();
        topDown = ((bits[0] & 0x00FFFFFFu) == 0x00123456u);
        dirtyGdi = false;
        return true;
    }

    bool ensureReady(App& app, HDC refDc, int w, int h) {
        if (!app.dwriteFactory || w <= 0 || h <= 0) return false;
        if (!gdiInterop) {
            if (FAILED(app.dwriteFactory->GetGdiInterop(&gdiInterop)) || !gdiInterop) return false;
        }
        if (!dwriteFactory2) {
            app.dwriteFactory->QueryInterface(__uuidof(IDWriteFactory2),
                                              reinterpret_cast<void**>(&dwriteFactory2));
        }
        if (!rt) {
            if (FAILED(gdiInterop->CreateBitmapRenderTarget(refDc, (UINT32)w, (UINT32)h, &rt)) || !rt) {
                return false;
            }
            // Tinta pre-scales all fonts and coordinates by app.contentScale and
            // sets D2D renderTarget DPI to 96 (1.0 pixel per DIP).
            rt->SetPixelsPerDip(1.0f);
            width = w;
            height = h;
            if (!bindDib()) return false;
        } else if (width != w || height != h) {
            if (FAILED(rt->Resize((UINT32)w, (UINT32)h))) {
                rt->Release();
                rt = nullptr;
                if (FAILED(gdiInterop->CreateBitmapRenderTarget(refDc, (UINT32)w, (UINT32)h, &rt)) || !rt) {
                    return false;
                }
                rt->SetPixelsPerDip(1.0f);
            }
            width = w;
            height = h;
            if (!bindDib()) return false;
        }
        HMONITOR mon = app.hwnd ? MonitorFromWindow(app.hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
        if (!renderParams || mon != paramsMonitor) {
            if (renderParams) { renderParams->Release(); renderParams = nullptr; }
            renderParams = createMonitorRenderingParams(app, mon);
            paramsMonitor = mon;
        }
        return bits != nullptr && renderParams != nullptr;
    }

    void clear(D2D1_COLOR_F color) {
        flushGdi();
        const uint32_t px = 0xFF000000u |
                            (static_cast<uint32_t>(toByte(color.r)) << 16) |
                            (static_cast<uint32_t>(toByte(color.g)) << 8) |
                            static_cast<uint32_t>(toByte(color.b));
        if (topDown && stridePx == width) {
            std::fill_n(bits, (size_t)width * (size_t)height, px);
        } else {
            for (int y = 0; y < height; ++y) {
                std::fill_n(rowPtr(y), (size_t)width, px);
            }
        }
    }

    void fillRect(float l, float t, float r, float b, D2D1_COLOR_F color) {
        if (color.a <= 0.0f || r <= l || b <= t) return;
        flushGdi();
        const float cl = std::max(0.0f, l);
        const float ct = std::max(0.0f, t);
        const float cr = std::min((float)width, r);
        const float cb = std::min((float)height, b);
        if (cr <= cl || cb <= ct) return;

        const uint8_t sr = toByte(color.r);
        const uint8_t sg = toByte(color.g);
        const uint8_t sb = toByte(color.b);
        const float sa = std::clamp(color.a, 0.0f, 1.0f);

        const int y0 = (int)std::floor(ct);
        const int y1 = std::min(height, (int)std::ceil(cb));
        const int x0 = (int)std::floor(cl);
        const int x1 = std::min(width, (int)std::ceil(cr));
        const int ix0 = std::min(x1, (int)std::ceil(cl));
        const int ix1 = std::max(ix0, (int)std::floor(cr));
        const uint32_t opaquePx = 0xFF000000u | (static_cast<uint32_t>(sr) << 16) |
                                  (static_cast<uint32_t>(sg) << 8) | static_cast<uint32_t>(sb);

        for (int y = y0; y < y1; ++y) {
            const float covY = std::min((float)(y + 1), cb) - std::max((float)y, ct);
            if (covY <= 0.0f) continue;
            uint32_t* row = rowPtr(y);
            const float rowAlpha = sa * covY;
            if (x0 < ix0) {
                const float covX = std::min((float)(x0 + 1), cr) - std::max((float)x0, cl);
                blendOver(row[x0], sr, sg, sb, rowAlpha * covX);
            }
            if (ix0 < ix1) {
                if (rowAlpha >= 0.999f) {
                    std::fill(row + ix0, row + ix1, opaquePx);
                } else {
                    for (int x = ix0; x < ix1; ++x) {
                        blendOver(row[x], sr, sg, sb, rowAlpha);
                    }
                }
            }
            if (ix1 < x1) {
                const float covX = std::min((float)(ix1 + 1), cr) - std::max((float)ix1, cl);
                blendOver(row[ix1], sr, sg, sb, rowAlpha * covX);
            }
        }
    }

    void fillRoundedRect(float l, float t, float r, float b, float radius, D2D1_COLOR_F color) {
        if (color.a <= 0.0f || r <= l || b <= t) return;
        flushGdi();
        const float halfW = (r - l) * 0.5f;
        const float halfH = (b - t) * 0.5f;
        const float rad = std::min({std::max(0.0f, radius), halfW, halfH});
        if (rad <= 0.05f) {
            fillRect(l, t, r, b, color);
            return;
        }
        const int y0 = std::max(0, (int)std::floor(t));
        const int y1 = std::min(height, (int)std::ceil(b));
        const int x0 = std::max(0, (int)std::floor(l));
        const int x1 = std::min(width, (int)std::ceil(r));
        if (x0 >= x1 || y0 >= y1) return;

        const uint8_t sr = toByte(color.r);
        const uint8_t sg = toByte(color.g);
        const uint8_t sb = toByte(color.b);
        const float sa = std::clamp(color.a, 0.0f, 1.0f);
        const uint32_t opaquePx = 0xFF000000u | (static_cast<uint32_t>(sr) << 16) |
                                  (static_cast<uint32_t>(sg) << 8) | static_cast<uint32_t>(sb);

        const float cx = (l + r) * 0.5f;
        const float cy = (t + b) * 0.5f;
        const float bx = halfW - rad;
        const float by = halfH - rad;

        // Interior fast rows strictly between the top and bottom corner bands
        const int midY0 = std::clamp((int)std::ceil(t + rad + 0.5f), y0, y1);
        const int midY1 = std::clamp((int)std::floor(b - rad - 0.5f), midY0, y1);
        const int innerX0 = std::clamp((int)std::ceil(l + rad + 0.5f), x0, x1);
        const int innerX1 = std::clamp((int)std::floor(r - rad - 0.5f), innerX0, x1);

        auto evalRow = [&](int y) {
            uint32_t* row = rowPtr(y);
            const float py = std::fabs((y + 0.5f) - cy) - by;
            const float qy = std::max(0.0f, py);
            const float qy2 = qy * qy;
            for (int x = x0; x < x1; ++x) {
                if (x == innerX0 && innerX0 < innerX1 && py <= 0.0f) {
                    if (sa >= 0.999f) std::fill(row + innerX0, row + innerX1, opaquePx);
                    else for (int k = innerX0; k < innerX1; ++k) blendOver(row[k], sr, sg, sb, sa);
                    x = innerX1 - 1;
                    continue;
                }
                const float px = std::fabs((x + 0.5f) - cx) - bx;
                const float qx = std::max(0.0f, px);
                const float outside = std::sqrt(qx * qx + qy2);
                const float inside = std::min(std::max(px, py), 0.0f);
                const float sdf = outside + inside - rad;
                const float cov = std::clamp(0.5f - sdf, 0.0f, 1.0f);
                if (cov > 0.0f) blendOver(row[x], sr, sg, sb, sa * cov);
            }
        };

        for (int y = y0; y < midY0; ++y) evalRow(y);
        if (midY0 < midY1) {
            fillRect(l, (float)midY0, r, (float)midY1, color);
        }
        for (int y = midY1; y < y1; ++y) evalRow(y);
    }

    void drawRoundedRect(float l, float t, float r, float b, float radius,
                         D2D1_COLOR_F color, float strokeWidth) {
        if (color.a <= 0.0f || strokeWidth <= 0.0f || r <= l || b <= t) return;
        flushGdi();
        const float halfS = strokeWidth * 0.5f;
        const float halfW = (r - l) * 0.5f;
        const float halfH = (b - t) * 0.5f;
        const float rad = std::min({std::max(0.0f, radius), halfW, halfH});
        if (rad <= 0.05f) {
            // Crisp axis-aligned stroked rectangle (4 edge bars)
            fillRect(l - halfS, t - halfS, r + halfS, t + halfS, color);
            fillRect(l - halfS, b - halfS, r + halfS, b + halfS, color);
            fillRect(l - halfS, t + halfS, l + halfS, b - halfS, color);
            fillRect(r - halfS, t + halfS, r + halfS, b - halfS, color);
            return;
        }
        const int y0 = std::max(0, (int)std::floor(t - halfS - 1.0f));
        const int y1 = std::min(height, (int)std::ceil(b + halfS + 1.0f));
        const int x0 = std::max(0, (int)std::floor(l - halfS - 1.0f));
        const int x1 = std::min(width, (int)std::ceil(r + halfS + 1.0f));
        if (x0 >= x1 || y0 >= y1) return;

        const uint8_t sr = toByte(color.r);
        const uint8_t sg = toByte(color.g);
        const uint8_t sb = toByte(color.b);
        const float sa = std::clamp(color.a, 0.0f, 1.0f);

        const float cx = (l + r) * 0.5f;
        const float cy = (t + b) * 0.5f;
        const float bx = halfW - rad;
        const float by = halfH - rad;

        const int skipX0 = std::clamp((int)std::ceil(l + halfS + rad + 1.0f), x0, x1);
        const int skipX1 = std::clamp((int)std::floor(r - halfS - rad - 1.0f), skipX0, x1);
        const int skipY0 = std::clamp((int)std::ceil(t + halfS + rad + 1.0f), y0, y1);
        const int skipY1 = std::clamp((int)std::floor(b - halfS - rad - 1.0f), skipY0, y1);

        for (int y = y0; y < y1; ++y) {
            uint32_t* row = rowPtr(y);
            const float py = std::fabs((y + 0.5f) - cy) - by;
            const float qy = std::max(0.0f, py);
            const float qy2 = qy * qy;
            const bool canSkipMiddle = (y >= skipY0 && y < skipY1 && skipX0 < skipX1);
            for (int x = x0; x < x1; ++x) {
                if (canSkipMiddle && x == skipX0) {
                    x = skipX1 - 1;
                    continue;
                }
                const float px = std::fabs((x + 0.5f) - cx) - bx;
                const float qx = std::max(0.0f, px);
                const float outside = std::sqrt(qx * qx + qy2);
                const float inside = std::min(std::max(px, py), 0.0f);
                const float sdf = outside + inside - rad;
                const float cov = std::clamp(0.5f - (std::fabs(sdf) - halfS), 0.0f, 1.0f);
                if (cov > 0.0f) blendOver(row[x], sr, sg, sb, sa * cov);
            }
        }
    }

    void fillEllipse(float cx, float cy, float rx, float ry, D2D1_COLOR_F color) {
        if (color.a <= 0.0f || rx <= 0.0f || ry <= 0.0f) return;
        flushGdi();
        const int y0 = std::max(0, (int)std::floor(cy - ry - 1.0f));
        const int y1 = std::min(height, (int)std::ceil(cy + ry + 1.0f));
        const int x0 = std::max(0, (int)std::floor(cx - rx - 1.0f));
        const int x1 = std::min(width, (int)std::ceil(cx + rx + 1.0f));
        if (x0 >= x1 || y0 >= y1) return;

        const uint8_t sr = toByte(color.r);
        const uint8_t sg = toByte(color.g);
        const uint8_t sb = toByte(color.b);
        const float sa = std::clamp(color.a, 0.0f, 1.0f);
        const float invRx = 1.0f / rx;
        const float invRy = 1.0f / ry;
        const float avgR = (rx + ry) * 0.5f;

        for (int y = y0; y < y1; ++y) {
            uint32_t* row = rowPtr(y);
            const float ny = ((y + 0.5f) - cy) * invRy;
            const float ny2 = ny * ny;
            for (int x = x0; x < x1; ++x) {
                const float nx = ((x + 0.5f) - cx) * invRx;
                const float dist = (std::sqrt(nx * nx + ny2) - 1.0f) * avgR;
                const float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
                if (cov > 0.0f) blendOver(row[x], sr, sg, sb, sa * cov);
            }
        }
    }

    void drawEllipse(float cx, float cy, float rx, float ry,
                     D2D1_COLOR_F color, float strokeWidth) {
        if (color.a <= 0.0f || strokeWidth <= 0.0f || rx <= 0.0f || ry <= 0.0f) return;
        flushGdi();
        const float halfS = strokeWidth * 0.5f;
        const int y0 = std::max(0, (int)std::floor(cy - ry - halfS - 1.0f));
        const int y1 = std::min(height, (int)std::ceil(cy + ry + halfS + 1.0f));
        const int x0 = std::max(0, (int)std::floor(cx - rx - halfS - 1.0f));
        const int x1 = std::min(width, (int)std::ceil(cx + rx + halfS + 1.0f));
        if (x0 >= x1 || y0 >= y1) return;

        const uint8_t sr = toByte(color.r);
        const uint8_t sg = toByte(color.g);
        const uint8_t sb = toByte(color.b);
        const float sa = std::clamp(color.a, 0.0f, 1.0f);
        const float invRx = 1.0f / rx;
        const float invRy = 1.0f / ry;
        const float avgR = (rx + ry) * 0.5f;

        for (int y = y0; y < y1; ++y) {
            uint32_t* row = rowPtr(y);
            const float ny = ((y + 0.5f) - cy) * invRy;
            const float ny2 = ny * ny;
            for (int x = x0; x < x1; ++x) {
                const float nx = ((x + 0.5f) - cx) * invRx;
                const float sdf = (std::sqrt(nx * nx + ny2) - 1.0f) * avgR;
                const float cov = std::clamp(0.5f - (std::fabs(sdf) - halfS), 0.0f, 1.0f);
                if (cov > 0.0f) blendOver(row[x], sr, sg, sb, sa * cov);
            }
        }
    }

    void drawLine(float x1, float y1, float x2, float y2,
                  D2D1_COLOR_F color, float strokeWidth) {
        if (color.a <= 0.0f || strokeWidth <= 0.0f) return;
        flushGdi();
        const float halfS = strokeWidth * 0.5f;
        if (std::fabs(y1 - y2) < 0.001f) {
            fillRect(std::min(x1, x2), y1 - halfS, std::max(x1, x2), y1 + halfS, color);
            return;
        }
        if (std::fabs(x1 - x2) < 0.001f) {
            fillRect(x1 - halfS, std::min(y1, y2), x1 + halfS, std::max(y1, y2), color);
            return;
        }
        const float dx = x2 - x1;
        const float dy = y2 - y1;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len < 0.001f) return;
        const float ux = dx / len;
        const float uy = dy / len;

        const float pad = halfS + 1.0f;
        const int bx0 = std::max(0, (int)std::floor(std::min(x1, x2) - pad));
        const int bx1 = std::min(width, (int)std::ceil(std::max(x1, x2) + pad));
        const int by0 = std::max(0, (int)std::floor(std::min(y1, y2) - pad));
        const int by1 = std::min(height, (int)std::ceil(std::max(y1, y2) + pad));
        if (bx0 >= bx1 || by0 >= by1) return;

        const uint8_t sr = toByte(color.r);
        const uint8_t sg = toByte(color.g);
        const uint8_t sb = toByte(color.b);
        const float sa = std::clamp(color.a, 0.0f, 1.0f);

        for (int y = by0; y < by1; ++y) {
            uint32_t* row = rowPtr(y);
            const float py = (y + 0.5f) - y1;
            for (int x = bx0; x < bx1; ++x) {
                const float px = (x + 0.5f) - x1;
                const float along = px * ux + py * uy;
                const float perp = std::fabs(-px * uy + py * ux);
                // Flat-cap oriented box SDF (matches Direct2D default flat cap)
                const float dAlong = std::max(-along, along - len);
                const float dPerp = perp - halfS;
                const float sdf = std::max(dAlong, dPerp);
                const float cov = std::clamp(0.5f - sdf, 0.0f, 1.0f);
                if (cov > 0.0f) blendOver(row[x], sr, sg, sb, sa * cov);
            }
        }
    }

    void blitPremultipliedBGRA(float dstL, float dstT, float dstR, float dstB,
                               const std::vector<BYTE>& src, int srcW, int srcH) {
        if (src.empty() || srcW <= 0 || srcH <= 0 || dstR <= dstL || dstB <= dstT) return;
        flushGdi();
        const int x0 = std::max(0, (int)std::floor(dstL));
        const int x1 = std::min(width, (int)std::ceil(dstR));
        const int y0 = std::max(0, (int)std::floor(dstT));
        const int y1 = std::min(height, (int)std::ceil(dstB));
        const float dstW = dstR - dstL;
        const float dstH = dstB - dstT;
        for (int y = y0; y < y1; ++y) {
            const float v = ((y + 0.5f) - dstT) / dstH * (float)srcH - 0.5f;
            const int sy0 = std::clamp((int)std::floor(v), 0, srcH - 1);
            const int sy1 = std::clamp(sy0 + 1, 0, srcH - 1);
            const float fy = std::clamp(v - (float)sy0, 0.0f, 1.0f);
            uint32_t* row = rowPtr(y);
            for (int x = x0; x < x1; ++x) {
                const float u = ((x + 0.5f) - dstL) / dstW * (float)srcW - 0.5f;
                const int sx0 = std::clamp((int)std::floor(u), 0, srcW - 1);
                const int sx1 = std::clamp(sx0 + 1, 0, srcW - 1);
                const float fx = std::clamp(u - (float)sx0, 0.0f, 1.0f);

                const BYTE* p00 = src.data() + ((size_t)sy0 * (size_t)srcW + (size_t)sx0) * 4;
                const BYTE* p10 = src.data() + ((size_t)sy0 * (size_t)srcW + (size_t)sx1) * 4;
                const BYTE* p01 = src.data() + ((size_t)sy1 * (size_t)srcW + (size_t)sx0) * 4;
                const BYTE* p11 = src.data() + ((size_t)sy1 * (size_t)srcW + (size_t)sx1) * 4;

                const float w00 = (1.0f - fx) * (1.0f - fy);
                const float w10 = fx * (1.0f - fy);
                const float w01 = (1.0f - fx) * fy;
                const float w11 = fx * fy;

                const float pb = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
                const float pg = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
                const float pr = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;
                const float pa = (p00[3] * w00 + p10[3] * w10 + p01[3] * w01 + p11[3] * w11) / 255.0f;
                blendPremulOver(row[x], pr, pg, pb, pa);
            }
        }
    }

    COLORREF resolveTextColorRef(D2D1_COLOR_F color, float sampleX, float sampleY,
                                 D2D1_COLOR_F fallbackBg) {
        if (color.a >= 0.996f) {
            return RGB(toByte(color.r), toByte(color.g), toByte(color.b));
        }
        flushGdi();
        float bgR = fallbackBg.r, bgG = fallbackBg.g, bgB = fallbackBg.b;
        const int sx = std::clamp((int)std::floor(sampleX), 0, std::max(0, width - 1));
        const int sy = std::clamp((int)std::floor(sampleY), 0, std::max(0, height - 1));
        if (bits && width > 0 && height > 0) {
            const uint32_t px = rowPtr(sy)[sx];
            bgR = static_cast<float>((px >> 16) & 0xFFu) / 255.0f;
            bgG = static_cast<float>((px >> 8) & 0xFFu) / 255.0f;
            bgB = static_cast<float>(px & 0xFFu) / 255.0f;
        }
        const float a = std::clamp(color.a, 0.0f, 1.0f);
        const float inv = 1.0f - a;
        return RGB(toByte(color.r * a + bgR * inv),
                   toByte(color.g * a + bgG * inv),
                   toByte(color.b * a + bgB * inv));
    }
};

class GdiTextRenderer final : public IDWriteTextRenderer {
    GdiFrame1Surface& surface_;
    D2D1_COLOR_F color_;
    D2D1_COLOR_F bgHint_;
    bool colorEmoji_ = true;

public:
    GdiTextRenderer(GdiFrame1Surface& surface, D2D1_COLOR_F color,
                    D2D1_COLOR_F bgHint, bool colorEmoji)
        : surface_(surface), color_(color), bgHint_(bgHint), colorEmoji_(colorEmoji) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWritePixelSnapping) ||
            riid == __uuidof(IDWriteTextRenderer)) {
            *ppv = static_cast<IDWriteTextRenderer*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* isDisabled) override {
        *isDisabled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override {
        return surface_.rt->GetCurrentTransform(transform);
    }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixelsPerDip) override {
        *pixelsPerDip = surface_.rt->GetPixelsPerDip();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(
        void*, FLOAT baselineOriginX, FLOAT baselineOriginY,
        DWRITE_MEASURING_MODE measuringMode,
        DWRITE_GLYPH_RUN const* glyphRun,
        DWRITE_GLYPH_RUN_DESCRIPTION const* glyphRunDescription,
        IUnknown*) override {
        if (!glyphRun || glyphRun->glyphCount == 0) return S_OK;

        const COLORREF defaultRef = surface_.resolveTextColorRef(
            color_, baselineOriginX, baselineOriginY - glyphRun->fontEmSize * 0.35f, bgHint_);

        if (colorEmoji_ && surface_.dwriteFactory2) {
            IDWriteColorGlyphRunEnumerator* layers = nullptr;
            const HRESULT hr = surface_.dwriteFactory2->TranslateColorGlyphRun(
                baselineOriginX, baselineOriginY, glyphRun, glyphRunDescription,
                measuringMode, nullptr, 0, &layers);
            if (SUCCEEDED(hr) && layers) {
                // A run in colour: the frame is Direct2D's (see sawColorGlyphs).
                // The failure ends this layout's drawing; the caller gives
                // the frame up
                layers->Release();
                surface_.sawColorGlyphs = true;
                return E_ABORT;
            }
            if (layers) layers->Release();
        }

        const HRESULT drawHr = surface_.rt->DrawGlyphRun(
            baselineOriginX, baselineOriginY, measuringMode,
            glyphRun, surface_.renderParams, defaultRef, nullptr);
        surface_.dirtyGdi = true;
        return drawHr;
    }

    HRESULT STDMETHODCALLTYPE DrawUnderline(
        void*, FLOAT baselineOriginX, FLOAT baselineOriginY,
        DWRITE_UNDERLINE const* underline, IUnknown*) override {
        if (!underline) return S_OK;
        const float top = baselineOriginY + underline->offset;
        surface_.fillRect(baselineOriginX, top,
                          baselineOriginX + underline->width,
                          top + std::max(1.0f, underline->thickness), color_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawStrikethrough(
        void*, FLOAT baselineOriginX, FLOAT baselineOriginY,
        DWRITE_STRIKETHROUGH const* strikethrough, IUnknown*) override {
        if (!strikethrough) return S_OK;
        const float top = baselineOriginY + strikethrough->offset;
        surface_.fillRect(baselineOriginX, top,
                          baselineOriginX + strikethrough->width,
                          top + std::max(1.0f, strikethrough->thickness), color_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawInlineObject(
        void* clientDrawingContext, FLOAT originX, FLOAT originY,
        IDWriteInlineObject* inlineObject, BOOL isSideways, BOOL isRightToLeft,
        IUnknown* clientDrawingEffect) override {
        if (!inlineObject) return S_OK;
        return inlineObject->Draw(clientDrawingContext, this, originX, originY,
                                  isSideways, isRightToLeft, clientDrawingEffect);
    }
};

void drawTextLayoutGdi(GdiFrame1Surface& surf, IDWriteTextLayout* layout,
                       float x, float y, D2D1_COLOR_F color, D2D1_COLOR_F bgHint,
                       bool colorEmoji = true, const D2D1_RECT_F* clipRect = nullptr) {
    if (!layout) return;
    HDC memDc = surf.rt->GetMemoryDC();
    if (clipRect && memDc) {
        IntersectClipRect(memDc,
                          (int)std::floor(clipRect->left),
                          (int)std::floor(clipRect->top),
                          (int)std::ceil(clipRect->right),
                          (int)std::ceil(clipRect->bottom));
    }
    GdiTextRenderer renderer(surf, color, bgHint, colorEmoji);
    layout->Draw(nullptr, &renderer, x, y);
    if (clipRect && memDc) {
        SelectClipRgn(memDc, nullptr);
    }
}

struct GdiReaderPainter final : ReaderPainter {
    App& app;
    GdiFrame1Surface& surf;
    D2D1_COLOR_F bg;
    float offset;
    GdiReaderPainter(App& a, GdiFrame1Surface& s, D2D1_COLOR_F background, float dx = 0)
        : app(a), surf(s), bg(background), offset(dx) {}

    void fill(D2D1_RECT_F box, float r, D2D1_COLOR_F ink) override {
        if (r > 0) surf.fillRoundedRect(box.left, box.top, box.right, box.bottom, r, ink);
        else surf.fillRect(box.left, box.top, box.right, box.bottom, ink);
    }
    void label(const wchar_t* name, D2D1_RECT_F box, D2D1_COLOR_F ink) override {
        auto* layout = panelLabelLayout(app, name, box);
        if (!layout) return;
        box.left += offset;
        box.right += offset;
        drawTextLayoutGdi(surf, layout, box.left, box.top, ink, bg, false, &box);
        layout->Release();
    }
    void mark(D2D1_ELLIPSE dot, bool filled, D2D1_COLOR_F ink) override {
        if (filled) surf.fillEllipse(dot.point.x, dot.point.y, dot.radiusX, dot.radiusY, ink);
        else surf.drawEllipse(dot.point.x, dot.point.y, dot.radiusX, dot.radiusY, ink, 1);
    }
    void line(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_COLOR_F ink, float width) override {
        surf.drawLine(a.x, a.y, b.x, b.y, ink, width);
    }
};

std::shared_ptr<GdiFrame1Surface> getOrCreateSurface(App& app) {
    auto surf = std::static_pointer_cast<GdiFrame1Surface>(app.gdiFrame1State);
    if (!surf) {
        surf = std::make_shared<GdiFrame1Surface>();
        app.gdiFrame1State = surf;
    }
    return surf;
}

// --- Start Page GDI renderer (mirrors src/startpage.cpp) -----------------

IDWriteTextFormat* spFormatGdi(App& app, float sizeDip, DWRITE_FONT_WEIGHT weight,
                               bool wrap, bool ellipsis) {
    for (const auto& entry : app.startPageFormats) {
        if (entry.sizeDip == sizeDip && entry.weight == weight &&
            entry.wrap == wrap && entry.ellipsis == ellipsis) {
            return entry.format;
        }
    }
    IDWriteTextFormat* fmt = nullptr;
    app.dwriteFactory->CreateTextFormat(
        paint::uiFace(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, dpi(app, sizeDip), L"en-us", &fmt);
    if (!fmt) return nullptr;
    useUiFontFallback(app, fmt);
    if (!wrap) fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (ellipsis) {
        IDWriteInlineObject* sign = nullptr;
        if (SUCCEEDED(app.dwriteFactory->CreateEllipsisTrimmingSign(fmt, &sign)) && sign) {
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fmt->SetTrimming(&trim, sign);
            sign->Release();
        }
    }
    app.startPageFormats.push_back({sizeDip, weight, wrap, ellipsis, fmt});
    return fmt;
}

IDWriteTextLayout* spLayoutGdi(App& app, const std::wstring& text,
                               float sizeDip, DWRITE_FONT_WEIGHT weight,
                               float maxW, bool wrap = false,
                               bool ellipsis = false,
                               float trackingDip = 0.0f) {
    IDWriteTextFormat* fmt = spFormatGdi(app, sizeDip, weight, wrap, ellipsis);
    if (!fmt) return nullptr;
    IDWriteTextLayout* layout = nullptr;
    app.dwriteFactory->CreateTextLayout(text.c_str(), (UINT32)text.size(),
                                        fmt, std::max(1.0f, maxW),
                                        dpi(app, 400.0f), &layout);
    if (layout && trackingDip != 0.0f) {
        IDWriteTextLayout1* l1 = nullptr;
        if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout1),
                                             reinterpret_cast<void**>(&l1))) && l1) {
            DWRITE_TEXT_RANGE all{0, (UINT32)text.size()};
            l1->SetCharacterSpacing(0.0f, dpi(app, trackingDip), 0.0f, all);
            l1->Release();
        }
    }
    return layout;
}

DWRITE_TEXT_METRICS spMetricsGdi(IDWriteTextLayout* layout) {
    DWRITE_TEXT_METRICS m{};
    if (layout) layout->GetMetrics(&m);
    return m;
}

std::wstring relativeWhenGdi(App& app, unsigned long long when) {
    FILETIME nowFt;
    GetSystemTimeAsFileTime(&nowFt);
    ULARGE_INTEGER now;
    now.LowPart = nowFt.dwLowDateTime;
    now.HighPart = nowFt.dwHighDateTime;
    if (when == 0 || when >= now.QuadPart) return tr(app, "start.today");

    const unsigned long long kSecond = 10000000ULL;
    const unsigned long long diff = now.QuadPart - when;
    if (diff < 90 * kSecond) return tr(app, "start.just_now");
    if (diff < 60 * 60 * kSecond) {
        wchar_t buf[48];
        swprintf_s(buf, _countof(buf), tr(app, "start.min_ago"),
                   (int)(diff / (60 * kSecond)));
        return buf;
    }

    FILETIME whenFt;
    ULARGE_INTEGER w;
    w.QuadPart = when;
    whenFt.dwLowDateTime = w.LowPart;
    whenFt.dwHighDateTime = w.HighPart;
    FILETIME whenLocal, nowLocal;
    FileTimeToLocalFileTime(&whenFt, &whenLocal);
    FileTimeToLocalFileTime(&nowFt, &nowLocal);
    ULARGE_INTEGER wl, nl;
    wl.LowPart = whenLocal.dwLowDateTime;
    wl.HighPart = whenLocal.dwHighDateTime;
    nl.LowPart = nowLocal.dwLowDateTime;
    nl.HighPart = nowLocal.dwHighDateTime;
    const unsigned long long kDay = 24ULL * 60 * 60 * kSecond;
    const unsigned long long dayDiff = nl.QuadPart / kDay - wl.QuadPart / kDay;
    if (dayDiff == 0) return tr(app, "start.today");
    if (dayDiff == 1) return tr(app, "start.yesterday");

    SYSTEMTIME st{};
    FileTimeToSystemTime(&whenLocal, &st);
    std::wstring date = formatDate(dateLocale(app.currentLanguageIndex), st.wYear, st.wMonth, st.wDay, false);
    return date.empty() ? tr(app, "start.today") : date;
}

float spChipGdi(App& app, GdiFrame1Surface& surf, const std::wstring& label,
                float x, float centerY, D2D1_COLOR_F bg, D2D1_COLOR_F fg,
                D2D1_COLOR_F pageBg, bool rightAligned = false) {
    IDWriteTextLayout* l = spLayoutGdi(app, label, 11.0f, DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
    DWRITE_TEXT_METRICS m = spMetricsGdi(l);
    const float padX = dpi(app, 7.0f);
    const float padY = dpi(app, 2.0f);
    const float w = m.width + padX * 2.0f;
    const float h = m.height + padY * 2.0f;
    const float left = rightAligned ? x - w : x;
    const float top = centerY - h * 0.5f;
    surf.fillRoundedRect(left, top, left + w, top + h, dpi(app, 4.0f), bg);
    drawTextLayoutGdi(surf, l, left + padX, top + padY, fg, pageBg, false);
    if (l) l->Release();
    return w;
}

void renderStartPageGdi(App& app, GdiFrame1Surface& surf) {
    app.startPageHits.clear();
    if (!surf.heroIconTried) {
        surf.heroIconTried = true;
        decodeAppIconPixels(64, surf.heroIconPixels, surf.heroIconW, surf.heroIconH);
    }

    const D2DTheme& th = app.theme;
    const D2D1_COLOR_F white = D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f);
    const D2D1_COLOR_F text = th.text;
    const D2D1_COLOR_F heading = th.heading;
    const D2D1_COLOR_F accent = themeUiAccent(th);
    const D2D1_COLOR_F ink = themeUiText(th);
    const D2D1_COLOR_F bg = th.background;

    const D2D1_COLOR_F surface = themeUiPanel(th, th.isDark ? mixColor(bg, text, 0.06f)
                                                            : mixColor(bg, white, 0.60f));
    const D2D1_COLOR_F surfaceBorder = themeUiBorder(th, withAlpha(ink, th.isDark ? 0.12f : 0.14f));
    const D2D1_COLOR_F card = themeUiPanel(th, th.isDark ? mixColor(bg, text, 0.05f)
                                                         : mixColor(bg, white, 0.55f));
    const D2D1_COLOR_F cardBorder = themeUiBorder(th, withAlpha(ink, 0.10f));
    const D2D1_COLOR_F chipBg = mixColor(bg, text, 0.07f);
    const D2D1_COLOR_F chipFg = withAlpha(text, 0.60f);
    const D2D1_COLOR_F buttonChipBg = th.uiPanel ? mixColor(surface, ink, 0.07f) : chipBg;
    const D2D1_COLOR_F buttonChipFg = withAlpha(ink, 0.60f);
    const D2D1_COLOR_F hoverBg = mixColor(bg, text, 0.06f);
    const float accentLum = 0.299f * accent.r + 0.587f * accent.g + 0.114f * accent.b;
    const D2D1_COLOR_F onAccent = accentLum > 0.45f
                                      ? D2D1::ColorF(0.05f, 0.08f, 0.15f, 1.0f)
                                      : D2D1::ColorF(1.0f, 0.97f, 0.95f, 1.0f);

    const float viewX = documentViewportX(app);
    const float viewW = documentViewportWidth(app);
    const float chrome = chromeTopHeight(app);
    const float H = (float)app.height;

    const float contW = std::min(dpi(app, 820.0f), viewW - dpi(app, 48.0f));
    const bool twoCols = contW >= dpi(app, 640.0f);
    const float rightW = twoCols ? dpi(app, 280.0f) : 0.0f;
    const float colGap = twoCols ? dpi(app, 36.0f) : 0.0f;
    const float leftW = contW - rightW - colGap;
    const float x0 = (viewW - contW) * 0.5f;
    const float y0 = chrome + dpi(app, 64.0f);

    auto addHit = [&](float l, float t, float r, float b, int id) {
        app.startPageHits.push_back({D2D1::RectF(l + viewX, t, r + viewX, b), id});
    };

    // Hero: icon, wordmark, version, tagline
    IDWriteTextLayout* wm = spLayoutGdi(app, L"Tinta", 38.0f,
                                        DWRITE_FONT_WEIGHT_EXTRA_BOLD, 4096.0f,
                                        false, false, -1.0f);
    const DWRITE_TEXT_METRICS wmM = spMetricsGdi(wm);
    const float iconSize = dpi(app, 34.0f);
    const float heroH = std::max(wmM.height, iconSize);
    if (!surf.heroIconPixels.empty()) {
        const float iy = y0 + (heroH - iconSize) * 0.5f;
        surf.blitPremultipliedBGRA(x0, iy, x0 + iconSize, iy + iconSize,
                                   surf.heroIconPixels, surf.heroIconW, surf.heroIconH);
    }
    const float wmX = x0 + iconSize + dpi(app, 14.0f);
    drawTextLayoutGdi(surf, wm, wmX, y0 + (heroH - wmM.height) * 0.5f, heading, bg, false);
    wchar_t ver[32];
    swprintf_s(ver, _countof(ver), L"v%d.%d.%d", TINTA_VERSION_MAJOR,
               TINTA_VERSION_MINOR, TINTA_VERSION_PATCH);
    IDWriteTextLayout* verL = spLayoutGdi(app, ver, 12.0f, DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
    const DWRITE_TEXT_METRICS verM = spMetricsGdi(verL);
    drawTextLayoutGdi(surf, verL, wmX + wmM.width + dpi(app, 14.0f),
                      y0 + (heroH - wmM.height) * 0.5f + wmM.height - verM.height - dpi(app, 6.0f),
                      withAlpha(text, 0.42f), bg, false);
    if (verL) verL->Release();
    if (wm) wm->Release();

    IDWriteTextLayout* tag = spLayoutGdi(app, tr(app, "start.tagline"), 13.0f,
                                         DWRITE_FONT_WEIGHT_NORMAL, leftW);
    const DWRITE_TEXT_METRICS tagM = spMetricsGdi(tag);
    const float tagY = y0 + heroH + dpi(app, 6.0f);
    drawTextLayoutGdi(surf, tag, x0, tagY, withAlpha(text, 0.56f), bg, false);
    if (tag) tag->Release();

    // Action buttons
    float btnY = tagY + tagM.height + dpi(app, 26.0f);
    const float btnH = dpi(app, 38.0f);
    const float btnGap = dpi(app, 8.0f);
    struct Btn { const char* label; std::wstring key; bool primary; int id; };
    Btn btns[4] = {
        {"start.open", L"Ctrl+O", true, 1},
        {"start.browse", keyLabel(app.keymap[KA_BROWSE]), false, 3},
        {"start.new", keyLabel(app.keymap[KA_NEWFILE]), false, 2},
        {"start.new_sheet", L"S", false, 6},
    };
    const int buttonCount = app.readOnly ? 2 : 4;  // Open and Browse, no creation
    IDWriteTextLayout* labels[4] = {};
    float widest = 0.0f;
    for (int i = 0; i < buttonCount; ++i) {
        labels[i] = spLayoutGdi(app, tr(app, btns[i].label), 13.0f,
                                btns[i].primary ? DWRITE_FONT_WEIGHT_SEMI_BOLD
                                                : DWRITE_FONT_WEIGHT_NORMAL,
                                4096.0f);
        IDWriteTextLayout* keyL = spLayoutGdi(app, btns[i].key, 11.0f,
                                              DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
        const float keyW = btns[i].key.empty()
            ? 0.0f : spMetricsGdi(keyL).width + dpi(app, 14.0f) + dpi(app, 12.0f);
        if (keyL) keyL->Release();
        widest = std::max(widest, dpi(app, 14.0f) + spMetricsGdi(labels[i]).width + keyW + dpi(app, 14.0f));
    }
    const int cols = widest * 2.0f + btnGap <= leftW ? 2 : 1;
    const float btnW = cols == 2 ? (leftW - btnGap) * 0.5f : leftW;
    const float btnRad = dpi(app, 8.0f);
    for (int i = 0; i < buttonCount; ++i) {
        const Btn& b = btns[i];
        const float bx = x0 + (float)(i % cols) * (btnW + btnGap);
        const float by = btnY + (float)(i / cols) * (btnH + btnGap);
        const bool hov = app.startPageHover == b.id;
        D2D1_COLOR_F btnBg = surface;
        if (b.primary) {
            surf.fillRoundedRect(bx, by + dpi(app, 1.5f), bx + btnW, by + btnH + dpi(app, 1.5f),
                                 btnRad, D2D1::ColorF(0, 0, 0, 0.20f));
            btnBg = hov ? mixColor(accent, white, 0.08f) : accent;
            surf.fillRoundedRect(bx, by, bx + btnW, by + btnH, btnRad, btnBg);
        } else {
            btnBg = hov ? mixColor(surface, ink, 0.04f) : surface;
            surf.fillRoundedRect(bx, by, bx + btnW, by + btnH, btnRad, btnBg);
            surf.drawRoundedRect(bx, by, bx + btnW, by + btnH, btnRad, surfaceBorder, 1.0f);
        }
        const DWRITE_TEXT_METRICS lm = spMetricsGdi(labels[i]);
        drawTextLayoutGdi(surf, labels[i], bx + dpi(app, 14.0f),
                          by + (btnH - lm.height) * 0.5f, b.primary ? onAccent : ink, btnBg, false);
        if (labels[i]) labels[i]->Release();
        const D2D1_COLOR_F kBg = b.primary ? withAlpha(onAccent, 0.14f) : buttonChipBg;
        const D2D1_COLOR_F kFg = b.primary ? withAlpha(onAccent, 0.75f) : buttonChipFg;
        if (!b.key.empty()) {
            spChipGdi(app, surf, b.key, bx + btnW - dpi(app, 12.0f), by + btnH * 0.5f,
                      kBg, kFg, btnBg, true);
        }
        addHit(bx, by, bx + btnW, by + btnH, b.id);
    }
    btnY += (float)((buttonCount + cols - 1) / cols - 1) * (btnH + btnGap);

    // RECENT section
    const float recY = btnY + btnH + dpi(app, 34.0f);
    IDWriteTextLayout* recH = spLayoutGdi(app, tr(app, "start.recent"), 11.0f,
                                          DWRITE_FONT_WEIGHT_SEMI_BOLD, 4096.0f,
                                          false, false, 1.5f);
    const DWRITE_TEXT_METRICS recM = spMetricsGdi(recH);
    drawTextLayoutGdi(surf, recH, x0, recY, withAlpha(text, 0.47f), bg, false);
    if (recH) recH->Release();
    if (!app.startPageRecents.empty()) {
        IDWriteTextLayout* clearL = spLayoutGdi(app, tr(app, "start.clear"), 12.0f,
                                                DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
        const DWRITE_TEXT_METRICS cm = spMetricsGdi(clearL);
        const float cx = x0 + leftW - cm.width;
        const bool hov = app.startPageHover == 4;
        drawTextLayoutGdi(surf, clearL, cx, recY + (recM.height - cm.height) * 0.5f,
                          withAlpha(text, hov ? 0.75f : 0.42f), bg, false);
        if (clearL) clearL->Release();
        addHit(cx - dpi(app, 6.0f), recY - dpi(app, 4.0f), x0 + leftW,
               recY + cm.height + dpi(app, 4.0f), 4);
    }

    const float rowY = recY + recM.height + dpi(app, 8.0f);
    const float rowH = dpi(app, 40.0f);
    const float inset = dpi(app, 12.0f);
    const int shown = std::min<int>(5, (int)app.startPageRecents.size());
    if (shown == 0) {
        IDWriteTextLayout* empty = spLayoutGdi(app, tr(app, "start.empty"), 12.0f,
                                               DWRITE_FONT_WEIGHT_NORMAL, leftW);
        drawTextLayoutGdi(surf, empty, x0, rowY + dpi(app, 10.0f), withAlpha(text, 0.42f), bg, false);
        if (empty) empty->Release();
    }
    for (int i = 0; i < shown; ++i) {
        const App::RecentDoc& rd = app.startPageRecents[i];
        const float top = rowY + (float)i * rowH;
        const float rowL = x0 - inset, rowR = x0 + leftW + inset;
        const bool hov = app.startPageHover == 10 + i;
        if (hov) {
            surf.fillRoundedRect(rowL, top, rowR, top + rowH, dpi(app, 7.0f), hoverBg);
            surf.fillRoundedRect(rowL, top + dpi(app, 12.0f), rowL + dpi(app, 3.0f),
                                 top + dpi(app, 28.0f), dpi(app, 2.0f), accent);
        }
        const float gx = x0;
        const float gy = top + (rowH - dpi(app, 15.0f)) * 0.5f;
        const D2D1_COLOR_F glyphCol = withAlpha(text, 0.5f);
        if (isSheetPath(rd.path)) {
            const float c = dpi(app, 5.5f), g = dpi(app, 2.0f);
            for (int k = 0; k < 4; ++k) {
                const float cx = gx + (float)(k % 2) * (c + g) - dpi(app, 0.5f);
                const float cy = gy + dpi(app, 1.5f) + (float)(k / 2) * (c + g);
                surf.drawRoundedRect(cx, cy, cx + c, cy + c, dpi(app, 1.2f), glyphCol, 1.0f);
            }
        } else {
            surf.drawRoundedRect(gx, gy, gx + dpi(app, 12.0f), gy + dpi(app, 15.0f),
                                 dpi(app, 2.0f), glyphCol, 1.0f);
        }

        const std::string& pathUtf8 = rd.path;
        const size_t slash = pathUtf8.find_last_of("/\\");
        const std::wstring name = toWide(slash == std::string::npos ? pathUtf8 : pathUtf8.substr(slash + 1));
        const std::wstring dir = toWide(slash == std::string::npos ? std::string() : pathUtf8.substr(0, slash));

        wchar_t digit[2] = {(wchar_t)(L'1' + i), 0};
        const float chipW = spChipGdi(app, surf, digit, x0 + leftW, top + rowH * 0.5f,
                                      chipBg, chipFg, hov ? hoverBg : bg, true);
        IDWriteTextLayout* whenL = spLayoutGdi(app, relativeWhenGdi(app, rd.when), 12.0f,
                                               DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
        const DWRITE_TEXT_METRICS whenM = spMetricsGdi(whenL);
        const float whenX = x0 + leftW - chipW - dpi(app, 12.0f) - whenM.width;
        drawTextLayoutGdi(surf, whenL, whenX, top + (rowH - whenM.height) * 0.5f,
                          withAlpha(text, 0.42f), hov ? hoverBg : bg, false);
        if (whenL) whenL->Release();

        const float nameX = gx + dpi(app, 12.0f) + dpi(app, 12.0f);
        IDWriteTextLayout* nameL = spLayoutGdi(app, name, 13.0f,
                                               DWRITE_FONT_WEIGHT_NORMAL,
                                               leftW * 0.55f, false, true);
        const DWRITE_TEXT_METRICS nameM = spMetricsGdi(nameL);
        drawTextLayoutGdi(surf, nameL, nameX, top + (rowH - nameM.height) * 0.5f,
                          text, hov ? hoverBg : bg, false);
        if (nameL) nameL->Release();

        const float pathX = nameX + nameM.width + dpi(app, 12.0f);
        const float pathMax = whenX - dpi(app, 12.0f) - pathX;
        if (pathMax > dpi(app, 30.0f) && !dir.empty()) {
            IDWriteTextLayout* pathL = spLayoutGdi(app, dir, 12.0f,
                                                   DWRITE_FONT_WEIGHT_NORMAL,
                                                   pathMax, false, true);
            const DWRITE_TEXT_METRICS pm = spMetricsGdi(pathL);
            drawTextLayoutGdi(surf, pathL, pathX, top + (rowH - pm.height) * 0.5f,
                              withAlpha(text, 0.38f), hov ? hoverBg : bg, false);
            if (pathL) pathL->Release();
        }
        addHit(rowL, top, rowR, top + rowH, 10 + i);
    }

    // LEARN column
    if (twoCols) {
        const float x1 = x0 + leftW + colGap;
        float ly = y0 + (heroH - iconSize) * 0.5f;
        IDWriteTextLayout* learnH = spLayoutGdi(app, tr(app, "start.learn"), 11.0f,
                                                DWRITE_FONT_WEIGHT_SEMI_BOLD, 4096.0f,
                                                false, false, 1.5f);
        const DWRITE_TEXT_METRICS lhM = spMetricsGdi(learnH);
        drawTextLayoutGdi(surf, learnH, x1, ly, withAlpha(text, 0.47f), bg, false);
        if (learnH) learnH->Release();
        ly += lhM.height + dpi(app, 10.0f);

        struct Card { const wchar_t* ic; const char* title; const char* desc; };
        const Card cards[4] = {
            {L"\u270E", "start.learn_sample", "start.learn_sample_d"},
            {L"\u25C8", "start.learn_mermaid", "start.learn_mermaid_d"},
            {L"\u2318", "start.learn_md", "start.learn_md_d"},
            {L"\u29C9", "start.learn_sheet", "start.learn_sheet_d"},
        };
        const float cardRad = dpi(app, 9.0f);
        for (int i = 0; i < (app.readOnly ? 3 : 4); ++i) {
            const float padX = dpi(app, 16.0f);
            const float padY = dpi(app, 14.0f);
            IDWriteTextLayout* title = spLayoutGdi(app, tr(app, cards[i].title), 13.0f,
                                                   DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                                   rightW - padX * 2.0f);
            IDWriteTextLayout* desc = spLayoutGdi(app, tr(app, cards[i].desc), 12.0f,
                                                  DWRITE_FONT_WEIGHT_NORMAL,
                                                  rightW - padX * 2.0f, true);
            const DWRITE_TEXT_METRICS tm = spMetricsGdi(title);
            const DWRITE_TEXT_METRICS dm = spMetricsGdi(desc);
            const float cardH = padY + tm.height + dpi(app, 5.0f) + dm.height + padY;
            const bool hov = app.startPageHover == 20 + i;
            const D2D1_COLOR_F cardBg = hov ? mixColor(card, ink, 0.03f) : card;
            surf.fillRoundedRect(x1, ly, x1 + rightW, ly + cardH, cardRad, cardBg);
            surf.drawRoundedRect(x1, ly, x1 + rightW, ly + cardH, cardRad,
                                 hov ? withAlpha(ink, 0.20f) : cardBorder, 1.0f);

            IDWriteTextLayout* ic = spLayoutGdi(app, cards[i].ic, 14.0f,
                                                DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
            const DWRITE_TEXT_METRICS im = spMetricsGdi(ic);
            drawTextLayoutGdi(surf, ic, x1 + padX, ly + padY + (tm.height - im.height) * 0.5f,
                              accent, cardBg, false);
            if (ic) ic->Release();
            drawTextLayoutGdi(surf, title, x1 + padX + im.width + dpi(app, 9.0f),
                              ly + padY, themeUiHeading(th), cardBg, false);
            if (title) title->Release();
            drawTextLayoutGdi(surf, desc, x1 + padX, ly + padY + tm.height + dpi(app, 5.0f),
                              withAlpha(ink, 0.52f), cardBg, false);
            if (desc) desc->Release();
            addHit(x1, ly, x1 + rightW, ly + cardH, 20 + i);
            ly += cardH + dpi(app, 10.0f);
        }

        ly += dpi(app, 4.0f);
        IDWriteTextLayout* sc = spLayoutGdi(app, tr(app, "start.shortcuts"), 12.0f,
                                            DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
        const DWRITE_TEXT_METRICS scM = spMetricsGdi(sc);
        const bool hov = app.startPageHover == 5;
        drawTextLayoutGdi(surf, sc, x1, ly, withAlpha(text, hov ? 0.75f : 0.45f), bg, false);
        if (sc) sc->Release();
        spChipGdi(app, surf, keyLabel(app.keymap[KA_HELP]),
                  x1 + scM.width + dpi(app, 8.0f), ly + scM.height * 0.5f,
                  chipBg, chipFg, bg);
        addHit(x1, ly - dpi(app, 4.0f),
               x1 + scM.width + dpi(app, 8.0f) + dpi(app, 24.0f),
               ly + scM.height + dpi(app, 4.0f), 5);
    }

    // Drop hint at bottom
    IDWriteTextLayout* drop = spLayoutGdi(app, tr(app, "start.drop"), 12.0f,
                                          DWRITE_FONT_WEIGHT_NORMAL, 4096.0f);
    const DWRITE_TEXT_METRICS dm = spMetricsGdi(drop);
    const float dropY = H - dpi(app, 22.0f) - dm.height;
    const float dashW = dpi(app, 26.0f);
    const float gap = dpi(app, 10.0f);
    const float total = dashW + gap + dm.width + gap + dashW;
    const float dx = (viewW - total) * 0.5f;
    const float lineY = dropY + dm.height * 0.55f;
    const D2D1_COLOR_F dashCol = withAlpha(text, 0.28f);
    for (float sx = 0.0f; sx < dashW; sx += dpi(app, 6.5f)) {
        const float e1 = std::min(sx + dpi(app, 3.5f), dashW);
        surf.drawLine(dx + sx, lineY, dx + e1, lineY, dashCol, 1.0f);
        const float rx = dx + dashW + gap + dm.width + gap;
        surf.drawLine(rx + sx, lineY, rx + e1, lineY, dashCol, 1.0f);
    }
    drawTextLayoutGdi(surf, drop, dx + dashW + gap, dropY, withAlpha(text, 0.42f), bg, false);
    if (drop) drop->Release();
}

// --- Tabless title bar GDI renderer (mirrors src/tabs.cpp) ---------------

void drawCloseGlyphGdi(App& app, GdiFrame1Surface& surf, float cx, float cy,
                       float arm, D2D1_COLOR_F color) {
    const float w = dpi(app, 1.1f);
    surf.drawLine(cx - arm, cy - arm, cx + arm, cy + arm, color, w);
    surf.drawLine(cx - arm, cy + arm, cx + arm, cy - arm, color, w);
}

void renderTablessStripGdi(App& app, GdiFrame1Surface& surf) {
    const float stripH = chromeTopHeight(app);
    if (stripH <= 0.0f) return;
    tabsInit(app);

    const D2D1_COLOR_F text = themeUiText(app.theme);
    D2D1_COLOR_F muted = text;
    muted.a = 0.7f;
    D2D1_COLOR_F faint = text;
    faint.a = 0.06f;

    const D2D1_COLOR_F stripBg = tabStripBackground(app);
    const D2D1_COLOR_F edge = tabStripEdge(app);
    const float centre = tabRowCentre(app);

    surf.fillRect(0.0f, 0.0f, (float)app.width, stripH, stripBg);
    surf.fillRect(0.0f, stripH - 1.0f, (float)app.width, stripH, edge);

    // App icon (16px centered in 40px cell)
    const float iconCell = dpi(app, 40.0f);
    if (!surf.titleIconTried) {
        surf.titleIconTried = true;
        decodeAppIconPixels(32, surf.titleIconPixels, surf.titleIconW, surf.titleIconH);
    }
    if (!surf.titleIconPixels.empty()) {
        const float iconSize = dpi(app, 16.0f);
        const float ix = (iconCell - iconSize) * 0.5f;
        const float iy = centre - iconSize * 0.5f;
        surf.blitPremultipliedBGRA(ix, iy, ix + iconSize, iy + iconSize,
                                   surf.titleIconPixels, surf.titleIconW, surf.titleIconH);
    }

    app.tabHits.clear();
    const auto files = filesButtonRect(app);
    if (files.right > files.left) {
        const float cx = (files.left + files.right) / 2;
        const float u = dpi(app, 1);
        surf.drawRoundedRect(cx - 8*u, centre - 6*u, cx + 8*u, centre + 6*u, 2*u, muted, 1.4f*u);
        surf.drawLine(cx - 3*u, centre - 6*u, cx - 3*u, centre + 6*u, muted, 1.4f*u);
        app.tabHits.push_back({files, -6});
    }

    std::wstring title = L"Tinta";
    if (!app.tabs.empty() && !app.tabs[0].title.empty() && !startPageActive(app)) {
        title = app.tabs[0].title;
        if (app.unsavedNow()) title = L"* " + title;
    }
    const float textLeft = std::max(files.right + dpi(app, 4.0f),
                                    editRailWidth(app) + dpi(app, 8.0f));
    float textRight = textLeft;
    const float maxRight = titleDragRect(app).left;
    const float labelRight = std::max(textLeft, maxRight - dpi(app, 74.0f));
    if (app.folderBrowserFormat) {
        IDWriteTextLayout* layout = nullptr;
        const float availW = std::max(1.0f, labelRight - textLeft);
        const float topY = centre - dpi(app, 9.0f);
        app.dwriteFactory->CreateTextLayout(
            title.c_str(), (UINT32)title.size(), app.folderBrowserFormat,
            availW, std::max(1.0f, stripH - topY), &layout);
        if (layout) {
            const D2D1_RECT_F clip = D2D1::RectF(textLeft, topY, textLeft + availW, stripH);
            drawTextLayoutGdi(surf, layout, textLeft, topY, startPageActive(app) ? muted : text, stripBg, false, &clip);
            DWRITE_TEXT_METRICS tm{};
            layout->GetMetrics(&tm);
            textRight += std::min(tm.width, availW);
            layout->Release();
        }
    }

    const auto buttons = tablessButtons(app, textLeft, textRight, maxRight);
    if (buttons.closeX >= 0) {
        const float cbSize = dpi(app, 20.0f);
        const float cbX = buttons.closeX;
        const float cbY = centre - cbSize * 0.5f;
        const D2D1_RECT_F cb = D2D1::RectF(cbX, cbY, cbX + cbSize, cbY + cbSize);
        const bool closeHover = app.mouseX >= cb.left && app.mouseX <= cb.right &&
                                app.mouseY >= cb.top && app.mouseY <= cb.bottom;
        if (closeHover) {
            D2D1_COLOR_F cbBg = text;
            cbBg.a = 0.12f;
            surf.fillRoundedRect(cb.left, cb.top, cb.right, cb.bottom, dpi(app, 4.0f), cbBg);
        }
        drawCloseGlyphGdi(app, surf, (cb.left + cb.right) * 0.5f,
                          (cb.top + cb.bottom) * 0.5f, dpi(app, 3.6f), muted);
        App::TabHit hit;
        hit.rect = cb;
        hit.index = 0;
        hit.closeRect = cb;
        hit.hasClose = true;
        hit.contextRect = D2D1::RectF(textLeft, 0.0f, cb.right, stripH);
        app.tabHits.push_back(hit);
    }

    // + new-tab button
    if (buttons.plusX >= 0) {
        const float plusX = buttons.plusX;
        const float plusSize = dpi(app, 28.0f);
        const float plusY = centre - plusSize * 0.5f;
        const D2D1_RECT_F plusRect = D2D1::RectF(plusX, plusY, plusX + plusSize, plusY + plusSize);
        const bool plusHover = app.mouseX >= plusRect.left && app.mouseX <= plusRect.right &&
                               app.mouseY >= plusRect.top && app.mouseY <= plusRect.bottom;
        if (plusHover) {
            surf.fillRoundedRect(plusRect.left, plusRect.top, plusRect.right, plusRect.bottom,
                                 dpi(app, 6.0f), faint);
        }
        const float pcx = (plusRect.left + plusRect.right) * 0.5f;
        const float pcy = (plusRect.top + plusRect.bottom) * 0.5f;
        const float parm = dpi(app, 5.0f);
        surf.drawLine(pcx - parm, pcy, pcx + parm, pcy, muted, dpi(app, 1.2f));
        surf.drawLine(pcx, pcy - parm, pcx, pcy + parm, muted, dpi(app, 1.2f));
        App::TabHit plusHit;
        plusHit.rect = plusRect;
        plusHit.index = -2;
        app.tabHits.push_back(plusHit);
    }

    // Caption buttons: minimize, maximize/restore, close
    for (int b = 0; b < 3; ++b) {
        const D2D1_RECT_F r = captionButtonRect(app, b);
        const bool hover = app.captionButtonHover == b + 1;
        const bool pressed = app.captionButtonPressed == b + 1;
        if (hover || pressed) {
            D2D1_COLOR_F bg;
            if (b == 2) {
                bg = D2D1::ColorF(0.77f, 0.17f, 0.11f, pressed ? 0.8f : 1.0f);
            } else {
                bg = text;
                bg.a = pressed ? 0.12f : 0.07f;
            }
            surf.fillRect(r.left, r.top, r.right, r.bottom, bg);
        }
        const D2D1_COLOR_F glyph = (b == 2 && (hover || pressed))
                                       ? D2D1::ColorF(1.0f, 1.0f, 1.0f)
                                       : text;
        const float cx = (r.left + r.right) * 0.5f;
        const float cy = centre;
        if (b == 0) {
            surf.drawLine(cx - dpi(app, 5.0f), cy, cx + dpi(app, 5.0f), cy, glyph, dpi(app, 1.0f));
        } else if (b == 1) {
            const float half = dpi(app, 4.5f);
            if (IsZoomed(app.hwnd)) {
                const float off = dpi(app, 2.0f);
                surf.drawRoundedRect(cx - half + off, cy - half - off + dpi(app, 1.0f),
                                     cx + half + off - dpi(app, 1.0f), cy + half - off,
                                     0.0f, glyph, dpi(app, 1.0f));
                surf.fillRect(cx - half, cy - half, cx + half, cy + half, stripBg);
            }
            surf.drawRoundedRect(cx - half, cy - half, cx + half, cy + half,
                                 0.0f, glyph, dpi(app, 1.0f));
        } else {
            drawCloseGlyphGdi(app, surf, cx, cy, dpi(app, 4.5f), glyph);
        }
    }

    // Match the half-filled theme button on the first frame.
    if (const auto r = themeButtonRect(app); r.right > r.left) {
        const float cx = (r.left + r.right) / 2;
        const float radius = dpi(app, 7);
        auto glyph = text;
        glyph.a = 0.65f;
        surf.fillEllipse(cx, centre, radius, radius, glyph);
        surf.fillRect(cx, centre - radius, cx + radius, centre + radius, stripBg);
        surf.drawEllipse(cx, centre, radius, radius, glyph, dpi(app, 1.3f));
        App::TabHit hit;
        hit.rect = r;
        hit.index = -5;
        app.tabHits.push_back(hit);
    }
    // Always-on-top pushpin
    {
        const D2D1_RECT_F r = pinButtonRect(app);
        const bool hover = (float)app.mouseX >= r.left && (float)app.mouseX < r.right &&
                           (float)app.mouseY >= r.top && (float)app.mouseY < r.bottom;
        if (hover) {
            D2D1_COLOR_F bg = text;
            bg.a = 0.07f;
            surf.fillRect(r.left, r.top, r.right, r.bottom, bg);
        }
        const float cx = (r.left + r.right) * 0.5f;
        const float cy = centre - dpi(app, 1.0f);
        D2D1_COLOR_F pin = app.alwaysOnTop ? themeUiAccent(app.theme) : text;
        if (!app.alwaysOnTop && !hover) pin.a = 0.45f;
        const float bw = dpi(app, 3.0f);
        const float bh = dpi(app, 4.0f);
        if (app.alwaysOnTop) {
            surf.fillRect(cx - bw, cy - bh, cx + bw, cy + bh - 1.0f, pin);
        } else {
            surf.drawRoundedRect(cx - bw, cy - bh, cx + bw, cy + bh - 1.0f,
                                 0.0f, pin, dpi(app, 1.0f));
        }
        surf.drawLine(cx - bw - dpi(app, 1.0f), cy - bh,
                      cx + bw + dpi(app, 1.0f), cy - bh, pin, dpi(app, 1.2f));
        surf.drawLine(cx - bw - dpi(app, 2.0f), cy + bh - 1.0f,
                      cx + bw + dpi(app, 2.0f), cy + bh - 1.0f, pin, dpi(app, 1.2f));
        surf.drawLine(cx, cy + bh - 1.0f,
                      cx, cy + bh + dpi(app, 4.0f), pin, dpi(app, 1.2f));
        // The pin is clicked by its box, as the strip's own drawing leaves it
        App::TabHit pinHit;
        pinHit.rect = r;
        pinHit.index = -4;
        app.tabHits.push_back(pinHit);
    }
}

bool viewportHasUnsupportedPrimitives(const App& app) {
    const float viewportTop = app.scrollY;
    const float viewportBottom = app.scrollY + (float)app.height;
    const float viewportLeft = app.scrollX;
    const float viewportRight = app.scrollX + documentViewportWidth(app);
    const float cullMargin = 100.0f;

    for (const auto& bmp : app.layoutBitmaps) {
        if (bmp.destRect.bottom < viewportTop - cullMargin ||
            bmp.destRect.top > viewportBottom + cullMargin) continue;
        if (bmp.destRect.right < viewportLeft - cullMargin ||
            bmp.destRect.left > viewportRight + cullMargin) continue;
        return true;
    }
    for (const auto& connector : app.layoutConnectors) {
        if (connector.bounds.bottom < viewportTop - cullMargin ||
            connector.bounds.top > viewportBottom + cullMargin ||
            connector.bounds.right < viewportLeft - cullMargin ||
            connector.bounds.left > viewportRight + cullMargin ||
            connector.points.size() < 2) continue;
        return true;
    }
    for (const auto& shape : app.layoutShapes) {
        if (shape.rect.bottom < viewportTop - cullMargin ||
            shape.rect.top > viewportBottom + cullMargin ||
            shape.rect.right < viewportLeft - cullMargin ||
            shape.rect.left > viewportRight + cullMargin) continue;
        if (shape.type == App::LayoutShapeType::Path ||
            shape.type == App::LayoutShapeType::Diamond ||
            shape.type == App::LayoutShapeType::Hexagon) {
            return true;
        }
    }
    for (const auto& fold : app.foldArrows) {
        if (!fold.folded) continue;
        if (fold.arrow.bottom < viewportTop || fold.arrow.top > viewportBottom) continue;
        return true;
    }
    return false;
}

}  // namespace

bool gdiFrame1CanPaint(const App& app) {
    if (app.width <= 0 || app.height <= 0 || !app.dwriteFactory || !app.hwnd) return false;
    if (app.editMode || app.showPrintPreview || sheetActive(app)) return false;
    if (app.showSearch || app.showFolderBrowser || app.showToc || app.showSearchPanel || app.showStats) return false;
    if (app.showThemeChooser || app.showHelp || app.showSettings || app.showLightbox ||
        app.showThemeEditor || app.showShortcutEditor) return false;
    if (app.showContextMenu || app.showTabSwitcher || app.showTabMenu || app.annotEditorOpen ||
        app.confirmExitPending || app.createRefPending || app.gotoLineOpen) return false;
    if (app.selecting || app.hasSelection || app.autoScroll.active ||
        !app.signalChips.empty() || app.signalTrayOpen || !app.annotations.empty()) return false;
    if (app.hoveredCodeBlock >= 0 || app.hoveredTable >= 0 || app.hoveredFold >= 0 ||
        app.tabHoverCardTab >= 0 || app.linkPeekActive || app.appMenuHover || app.appMenuPressed) return false;
    if (!app.frontmatterOverflow.empty() || !app.hoveredLink.empty() || app.inspector) return false;
    if (tabStripVisible(app) || app.tabs.size() > 1 ||
        (documentViewportX(app) > 0.0f && !verticalTabsVisible(app))) return false;

    if (!startPageActive(app)) {
        // Emoji are Direct2D's to draw (see sawColorGlyphs). A document with
        // a sign of one in its source goes there from the start, with the
        // renderer warmed up beside the launch, and none of this painter's
        // work is thrown away; one that shows a glyph in colour with no such
        // sign is given up while it is painted
        if (app.root && (app.root->docFlags & DocFlagTracked) && (app.root->docFlags & DocFlagColorGlyph)) {
            return false;
        }
        // A document with a diagram is Direct2D's too, wherever the diagram
        // stands: it is laid out before the window shows (as in v4.1.4), so
        // the rule below, for layouts still to be made, would let it through
        // with its diagram out of view, and this painter draws no diagrams
        if (app.root && (app.root->docFlags & DocFlagTracked) && (app.root->docFlags & DocFlagMermaid)) {
            return false;
        }
        if (app.layoutDirty && app.root && (app.root->docFlags & DocFlagTracked) &&
            (app.root->docFlags & (DocFlagImage | DocFlagPlantUml | DocFlagMermaid))) {
            return false;
        }
        if (!app.layoutDirty && viewportHasUnsupportedPrimitives(app)) {
            return false;
        }
    }
    return true;
}

bool gdiFrame1Render(App& app, HDC paintDc) {
    if (!gdiFrame1CanPaint(app)) return false;

    // Ensure viewport width tracking and incremental layout match render()
    {
        const float vw = documentViewportWidth(app);
        if (vw > 0.0f && vw != app.lastViewportWidth) {
            app.lastViewportWidth = vw;
            app.layoutDirty = true;
        }
    }
    if (app.layoutDirty) {
        layoutDocumentViewportFirst(app);
        if (!app.layoutComplete) {
            PostMessage(app.hwnd, WM_APP_LAYOUT_CHUNK, 0, 0);
        }
    }
    if (!startPageActive(app) && viewportHasUnsupportedPrimitives(app)) {
        return false;
    }

    if (app.layoutComplete) {
        app.scrollbarContentHeight = app.contentHeight;
        app.verticalScrollbarVisible = app.contentHeight > app.height;
    } else if (app.contentHeight > app.height) {
        app.verticalScrollbarVisible = true;
        app.scrollbarContentHeight = std::max(app.scrollbarContentHeight, app.contentHeight);
    }

    // Apply saved reading position once the layout can reach it (#77)
    if (app.pendingScrollRestore >= 0.0f &&
        (app.layoutComplete || app.contentHeight >= app.pendingScrollRestore + app.height)) {
        app.scrollY = app.pendingScrollRestore;
        app.targetScrollY = app.pendingScrollRestore;
        app.pendingScrollRestore = -1.0f;
    }

    const float documentWidth = documentViewportWidth(app);
    const float viewportX = documentViewportX(app);
    const float maxScrollX = std::max(0.0f, app.contentWidth - documentWidth);
    const float maxScrollY = std::max(0.0f, app.contentHeight - (float)app.height);
    app.scrollX = std::max(0.0f, std::min(app.scrollX, maxScrollX));
    app.scrollY = std::max(0.0f, std::min(app.scrollY, maxScrollY));

    auto surf = getOrCreateSurface(app);
    HDC ownedDc = nullptr;
    HDC refDc = paintDc;
    if (!refDc) {
        ownedDc = GetDC(app.hwnd);
        refDc = ownedDc;
    }
    const bool ready = surf->ensureReady(app, refDc, app.width, app.height);
    if (ownedDc) ReleaseDC(app.hwnd, ownedDc);
    if (!ready) return false;

    app.drawCalls = 0;
    const D2D1_COLOR_F pageBg = app.pageBackground.value_or(app.theme.background);
    surf->clear(pageBg);
    app.drawCalls++;

    if (startPageActive(app)) {
        if (!app.startPageShowing) {
            app.startPageShowing = true;
            startPageRefreshRecents(app);
        }
        renderStartPageGdi(app, *surf);
    } else {
        app.startPageShowing = false;
        const float viewportTop = app.scrollY;
        const float viewportBottom = app.scrollY + (float)app.height;
        const float viewportLeft = app.scrollX;
        const float viewportRight = app.scrollX + documentWidth;
        const float offsetX = viewportX - app.scrollX;
        const float cullMargin = 100.0f;

        for (const auto& rect : app.layoutRects) {
            if (rect.rect.bottom < viewportTop - cullMargin ||
                rect.rect.top > viewportBottom + cullMargin) continue;
            if (rect.rect.right < viewportLeft - cullMargin ||
                rect.rect.left > viewportRight + cullMargin) continue;
            const float l = rect.rect.left + offsetX;
            const float t = rect.rect.top - app.scrollY;
            const float r = rect.rect.right + offsetX;
            const float b = rect.rect.bottom - app.scrollY;
            if (rect.color.a > 0.0f) {
                if (rect.radius > 0.0f) surf->fillRoundedRect(l, t, r, b, rect.radius, rect.color);
                else surf->fillRect(l, t, r, b, rect.color);
                app.drawCalls++;
            }
            if (rect.strokeWidth > 0.0f && rect.stroke.a > 0.0f) {
                const float in = rect.strokeWidth * 0.5f;
                surf->drawRoundedRect(l + in, t + in, r - in, b - in,
                                      std::max(0.0f, rect.radius - in),
                                      rect.stroke, rect.strokeWidth);
                app.drawCalls++;
            }
        }

        for (const auto& shape : app.layoutShapes) {
            if (shape.rect.bottom < viewportTop - cullMargin ||
                shape.rect.top > viewportBottom + cullMargin ||
                shape.rect.right < viewportLeft - cullMargin ||
                shape.rect.left > viewportRight + cullMargin) continue;
            const float l = shape.rect.left + offsetX;
            const float t = shape.rect.top - app.scrollY;
            const float r = shape.rect.right + offsetX;
            const float b = shape.rect.bottom - app.scrollY;
            if (shape.type == App::LayoutShapeType::Ellipse) {
                const float cx = (l + r) * 0.5f, cy = (t + b) * 0.5f;
                const float rx = (r - l) * 0.5f, ry = (b - t) * 0.5f;
                if (shape.fill.a > 0.0f) { surf->fillEllipse(cx, cy, rx, ry, shape.fill); app.drawCalls++; }
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    surf->drawEllipse(cx, cy, rx, ry, shape.stroke, shape.strokeWidth);
                    app.drawCalls++;
                }
            } else if (shape.type == App::LayoutShapeType::RoundedRectangle ||
                       shape.type == App::LayoutShapeType::Stadium) {
                const float rad = shape.type == App::LayoutShapeType::Stadium
                                      ? (b - t) * 0.5f : shape.radius;
                if (shape.fill.a > 0.0f) { surf->fillRoundedRect(l, t, r, b, rad, shape.fill); app.drawCalls++; }
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    surf->drawRoundedRect(l, t, r, b, rad, shape.stroke, shape.strokeWidth);
                    app.drawCalls++;
                }
            } else {
                if (shape.fill.a > 0.0f) { surf->fillRect(l, t, r, b, shape.fill); app.drawCalls++; }
                if (shape.stroke.a > 0.0f && shape.strokeWidth > 0.0f) {
                    surf->drawRoundedRect(l, t, r, b, 0.0f, shape.stroke, shape.strokeWidth);
                    app.drawCalls++;
                }
            }
        }

        for (auto& run : app.layoutTextRuns) {
            if (run.bounds.bottom < viewportTop - cullMargin ||
                run.bounds.top > viewportBottom + cullMargin) continue;
            if (run.bounds.right < viewportLeft - cullMargin ||
                run.bounds.left > viewportRight + cullMargin) continue;
            app.noteTextDrawn(run);
            drawTextLayoutGdi(*surf, run.layout,
                              run.pos.x + offsetX, run.pos.y - app.scrollY,
                              run.color, pageBg, true);
            if (surf->sawColorGlyphs) {
                // Nothing of this frame was shown yet: Direct2D draws it whole
                surf->sawColorGlyphs = false;
                return false;
            }
            app.drawCalls++;
        }
        restFarTextLayouts(app);

        for (const auto& line : app.layoutLines) {
            const float minY = std::min(line.p1.y, line.p2.y);
            const float maxY = std::max(line.p1.y, line.p2.y);
            if (maxY < viewportTop - cullMargin || minY > viewportBottom + cullMargin) continue;
            surf->drawLine(line.p1.x + offsetX, line.p1.y - app.scrollY,
                           line.p2.x + offsetX, line.p2.y - app.scrollY,
                           line.color, line.stroke);
            app.drawCalls++;
        }
    }

    if (app.readerLines && !startPageActive(app)) {
        GdiReaderPainter painter(app, *surf, pageBg, viewportX);
        paintReaderLines(app, painter);
    }

    // Scrollbars
    const bool needsVScroll = app.verticalScrollbarVisible;
    const bool needsHScroll = app.contentWidth > documentWidth;
    const float sbColorValue = app.theme.isDark ? 1.0f : 0.0f;
    if (needsVScroll) {
        const ScrollbarGeometry vBar = documentScrollbarV(app);
        const float sbWidth = (app.scrollbarHovered || app.scrollbarDragging) ? dpi(app, 10.0f) : dpi(app, 6.0f);
        const float sbAlpha = (app.scrollbarHovered || app.scrollbarDragging) ? 0.5f : 0.3f;
        const float sbInset = dpi(app, 4.0f);
        surf->fillRoundedRect(viewportX + documentWidth - sbWidth - sbInset, vBar.thumbStart,
                              viewportX + documentWidth - sbInset, vBar.thumbStart + vBar.thumbLength,
                              3.0f, D2D1::ColorF(sbColorValue, sbColorValue, sbColorValue, sbAlpha));
        app.drawCalls++;
    }
    if (needsHScroll) {
        const ScrollbarGeometry hBar = documentScrollbarH(app);
        const float sbHeight = (app.hScrollbarHovered || app.hScrollbarDragging) ? dpi(app, 10.0f) : dpi(app, 6.0f);
        const float sbAlpha = (app.hScrollbarHovered || app.hScrollbarDragging) ? 0.5f : 0.3f;
        const float sbX = hBar.thumbStart;
        surf->fillRoundedRect(sbX, (float)app.height - sbHeight - dpi(app, 4.0f),
                              sbX + hBar.thumbLength, (float)app.height - dpi(app, 4.0f),
                              3.0f, D2D1::ColorF(sbColorValue, sbColorValue, sbColorValue, sbAlpha));
        app.drawCalls++;
    }

    if (verticalTabsVisible(app)) {
        GdiReaderPainter painter(app, *surf, promptChipSurface(app));
        paintVerticalTabs(app, painter);
        const float edge = std::floor(viewportX);
        auto ink = themeUiText(app.theme);
        ink.a = 0.10f;
        surf->fillRect(edge - 1, chromeTopHeight(app), edge, (float)app.height, themeUiBorder(app.theme, ink));
    }

    // Tabless title bar above page
    renderTablessStripGdi(app, *surf);

    if (paintDc) {
        BitBlt(paintDc, 0, 0, surf->width, surf->height, surf->rt->GetMemoryDC(), 0, 0, SRCCOPY);
    }
    return true;
}

bool gdiFrame1SavePng(App& app, const std::filesystem::path& path) {
    auto surf = std::static_pointer_cast<GdiFrame1Surface>(app.gdiFrame1State);
    if (!surf || !surf->bits || surf->width <= 0 || surf->height <= 0) return false;
    surf->flushGdi();
    if (!ensureWic(app)) return false;

    const UINT w = (UINT)surf->width;
    const UINT h = (UINT)surf->height;
    const UINT stride = w * 4;
    std::vector<BYTE> opaque((size_t)stride * (size_t)h);
    for (UINT y = 0; y < h; ++y) {
        const uint32_t* srcRow = surf->rowPtr((int)y);
        uint32_t* dstRow = reinterpret_cast<uint32_t*>(opaque.data() + (size_t)y * (size_t)stride);
        for (UINT x = 0; x < w; ++x) {
            dstRow[x] = srcRow[x] | 0xFF000000u;
        }
    }

    using Microsoft::WRL::ComPtr;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> out;
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    return SUCCEEDED(app.wicFactory->CreateStream(&stream)) &&
           SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(app.wicFactory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
           SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
           SUCCEEDED(encoder->CreateNewFrame(&out, nullptr)) &&
           SUCCEEDED(out->Initialize(nullptr)) &&
           SUCCEEDED(out->SetSize(w, h)) &&
           SUCCEEDED(out->SetPixelFormat(&format)) &&
           IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA) &&
           SUCCEEDED(out->WritePixels(h, stride, (UINT)opaque.size(), opaque.data())) &&
           SUCCEEDED(out->Commit()) &&
           SUCCEEDED(encoder->Commit());
}

bool gdiFrame1Pixels(App& app, std::vector<uint32_t>& out, int& width, int& height) {
    auto surf = std::static_pointer_cast<GdiFrame1Surface>(app.gdiFrame1State);
    out.clear();
    width = height = 0;
    if (!surf || !surf->bits || surf->width <= 0 || surf->height <= 0) return false;
    surf->flushGdi();
    width = surf->width;
    height = surf->height;
    out.resize((size_t)width * (size_t)height);
    for (int y = 0; y < height; ++y) {
        const uint32_t* row = surf->rowPtr(y);
        for (int x = 0; x < width; ++x) out[(size_t)y * (size_t)width + (size_t)x] = row[x] & 0x00FFFFFFu;
    }
    return true;
}

bool gdiFrame1EndsOn(UINT message) {
    switch (message) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
        case WM_CHAR:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_XBUTTONDOWN:
        case WM_POINTERDOWN:
        case WM_TOUCH:
        case WM_GESTURE:
        case WM_COMMAND:
        case WM_DROPFILES:
        case WM_COPYDATA:
            return true;
        default:
            return false;
    }
}

void gdiFrame1Release(App& app) {
    app.gdiFrame1State.reset();
    app.gdiFrame1Active = false;
}

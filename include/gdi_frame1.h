#ifndef TINTA_GDI_FRAME1_H
#define TINTA_GDI_FRAME1_H

#include "app.h"
#include <filesystem>

// DirectWrite-to-GDI DIB Frame-1 renderer (P3):
// Paints text-first reading documents and the Start Page directly into a
// 32-bit DIB via IDWriteBitmapRenderTarget + BitBlt without loading d2d1.dll
// or waiting on Direct2D's WARP software rasterizer. Hands off to hardware
// Direct2D on WM_APP_GPU_READY (or earlier if an interactive/D2D-only feature
// is triggered).

// True when the current app state and visible viewport can be rendered with
// full visual fidelity on the DirectWrite/GDI DIB path.
bool gdiFrame1CanPaint(const App& app);

// Renders the current frame into the cached 32-bit DIB (laying out the first
// viewport if layoutDirty) and presents it to `paintDc` via BitBlt when
// non-null. Returns false if the frame needs Direct2D fallback.
bool gdiFrame1Render(App& app, HDC paintDc);

// Saves the last painted DIB frame to a PNG via WIC (used by startup preview
// capture when Frame 1 ran on the GDI path before Direct2D existed).
bool gdiFrame1SavePng(App& app, const std::filesystem::path& path);

// Releases the GDI DIB / DirectWrite bitmap target state held on `app`.
void gdiFrame1Release(App& app);

#endif  // TINTA_GDI_FRAME1_H

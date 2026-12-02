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

// The last painted frame, top row first, each pixel 0x00RRGGBB. For the test
// that holds this painter to Direct2D's picture of the same layout.
bool gdiFrame1Pixels(App& app, std::vector<uint32_t>& out, int& width, int& height);

// The first frame is for looking at: the pointer may move over it and the
// wheel may scroll it. A key, a click, a touch or a file handed over runs
// commands, and those expect Direct2D's target (the print preview opened by
// Ctrl+P returns without one), so the window brings Direct2D before it
// handles the first such message. True for those messages.
bool gdiFrame1EndsOn(UINT message);

// Releases the GDI DIB / DirectWrite bitmap target state held on `app`.
void gdiFrame1Release(App& app);

#endif  // TINTA_GDI_FRAME1_H

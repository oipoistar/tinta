#ifndef TINTA_D2D_INIT_H
#define TINTA_D2D_INIT_H

#include "app.h"

bool initD2D(App& app);
// Lazily loads d2d1.dll and creates app.d2dFactory when startup deferred D2D
// in favor of the DirectWrite-to-GDI Frame-1 fast path.
bool ensureD2D(App& app);
ID2D1StrokeStyle* dashedConnectorStyle(App& app);
// Lazily initializes STA COM and WIC so text-only cold starts skip ole32/windowscodecs.
bool ensureCom(App& app);
bool ensureWic(App& app);
// Decodes the embedded app icon (IDI_ICON1) into top-down premultiplied BGRA pixels
// directly via GDI (no WIC, no Direct2D).
bool decodeAppIconPixels(int size, std::vector<BYTE>& outPixels, int& outW, int& outH);
// Decodes the embedded app icon (IDI_ICON1) directly via GDI without initializing WIC.
ID2D1Bitmap* createAppIconBitmap(ID2D1RenderTarget* rt, int size);
// Creates ClearType rendering parameters for `monitor` matching setMonitorText().
IDWriteRenderingParams* createMonitorRenderingParams(App& app, HMONITOR monitor);
void applyTheme(App& app, int themeIndex);
// Tints the native title bar/border to the current theme (Windows 11;
// Windows 10 falls back to the stock dark/light caption)
void applyWindowChrome(App& app);
void updateTextFormats(App& app);
void enumerateSystemFontFamilies(App& app);
// Which of a family's names a font list shows (#332): the one in the
// interface's language where the font has one, as Windows' own lists do
// (Microsoft YaHei under its Chinese name in a Chinese interface), else
// the en-US one, else its first. `locales` are the names' locales as the
// font gives them; -1 when there are none
int fontNameChoice(const std::vector<std::wstring>& locales, const std::wstring& uiLocale);
void updateOverlayFormats(App& app);
// Builds the overlay & editor formats that were deferred during startup Frame 1.
void ensureSecondaryFormats(App& app);
void ensureThemePreviewFormats(App& app);
// Attaches the document CJK/emoji font fallback once onto a document format.
void useDocumentFontFallback(const App& app, IDWriteTextFormat* format);
IDWriteFontCollection* ensureSystemFontCollection(App& app);
// Gives the interface the face app.uiFont names when it is installed, and
// Segoe UI when it is not or none is named (settings.ini's uiFont=, #343).
// Before the interface's formats are made
void applyUiFont(App& app);
// Interface text takes the fonts of a Chinese, Japanese or Korean interface
// language (#254); for other languages these leave the system fallback.
// The shared overlay formats already carry it; formats made on the spot
// and layouts of interface text in a document format need it set.
void useUiFontFallback(const App& app, IDWriteTextFormat* format);
void useUiFontFallback(const App& app, IDWriteTextLayout* layout);
// The face a document draws CJK ideographs in when set in family: the
// family itself when it has them, else the first installed CJK face of the
// document fallback. Word export names it as the East Asian font (#256).
std::wstring documentCjkFamily(App& app, const wchar_t* family);
// A face this PC lacks gives way to an installed one: for code the nearest
// of Cascadia Mono, Cascadia Code and Consolas, for text Segoe UI. Windows
// 10 has no Cascadia Code, and without the face DirectWrite drew every
// character from the fallback list, in no fixed pitch (#264).
const wchar_t* installedFace(App& app, const wchar_t* face, bool mono);
// The theme's body, heading and code faces as installedFace gives them; a
// heading face this PC lacks leaves the headings to the body's
void useInstalledFaces(App& app, D2DTheme& theme);
void createTypography(App& app);
bool createRenderTarget(App& app);
// Text is smoothed for the monitor the window is on: ClearType with that
// monitor's gamma, contrast and subpixel order, where it took the primary
// monitor's for every screen. createRenderTarget sets it up; this follows
// the window to another monitor, and with `reread` takes the monitor's
// values afresh (the displays or Windows' text settings changed). True when
// the target now draws with other values, so the window wants a repaint.
bool followMonitorText(App& app, bool reread = false);
// Where the above learns a window's monitor and a monitor's values; tests
// stand a second monitor in here
struct MonitorTextSource {
    HMONITOR (*monitorOf)(HWND window);
    HRESULT (*paramsOf)(IDWriteFactory* factory, HMONITOR monitor, IDWriteRenderingParams** params);
};
MonitorTextSource& monitorTextSource();

#endif // TINTA_D2D_INIT_H

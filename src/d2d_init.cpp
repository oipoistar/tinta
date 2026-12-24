#include "d2d_init.h"
#include "font_faces.h"
#include "page_style.h"
#include "tabs.h"
#include "math_render.h"
#include "utils.h"
#include "i18n.h"
#include "ui_paint.h"

#include <objbase.h>
#include <dwmapi.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <initializer_list>
#include <string>
#include <vector>

// Older SDK headers may lack these
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWA_CAPTION_COLOR
#define DWMWA_CAPTION_COLOR 35
#endif
#ifndef DWMWA_TEXT_COLOR
#define DWMWA_TEXT_COLOR 36
#endif

void applyWindowChrome(App& app) {
    if (!app.hwnd) return;

    auto toColorref = [](const D2D1_COLOR_F& c) {
        return RGB((BYTE)(c.r * 255.0f + 0.5f),
                   (BYTE)(c.g * 255.0f + 0.5f),
                   (BYTE)(c.b * 255.0f + 0.5f));
    };

    // Windows 10 fallback: at least pick the right caption variant, for
    // the strip's own colour when a CSS theme gives one (--ui-background)
    const bool stripDark = app.theme.uiBackground ? themeColorIsDark(*app.theme.uiBackground) : app.theme.isDark;
    BOOL dark = stripDark ? TRUE : FALSE;
    DwmSetWindowAttribute(app.hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE,
                          &dark, sizeof(dark));

    // Windows 11: exact theme colors (silently rejected on older builds).
    // The frame tint matches the drawn tab strip, so the window border and
    // any DWM-drawn transition flash blend with the custom caption.
    COLORREF caption = toColorref(tabStripBackground(app));
    DwmSetWindowAttribute(app.hwnd, DWMWA_CAPTION_COLOR,
                          &caption, sizeof(caption));
    // The window's border is the row's edge colour: a hairline of the
    // theme's own, where the row's own colour left the window without an
    // edge (a dark window on a dark desktop had none)
    COLORREF border = toColorref(tabStripEdge(app));
    app.windowBorder = border;
    DwmSetWindowAttribute(app.hwnd, DWMWA_BORDER_COLOR,
                          &border, sizeof(border));
    COLORREF text = toColorref(themeUiText(app.theme));
    DwmSetWindowAttribute(app.hwnd, DWMWA_TEXT_COLOR,
                          &text, sizeof(text));
}

bool initD2D(App& app) {
    auto t0 = Clock::now();

    if (!app.deferD2DInit) {
        HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &app.d2dFactory);
        if (FAILED(hr)) return false;
    }

    app.metrics.d2dInitUs = usElapsed(t0);
    t0 = Clock::now();

    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&app.dwriteFactory));
    if (app.dwriteFactory) {
        app.dwriteFactory->CreateTextAnalyzer(&app.textAnalyzer);
    }
    if (FAILED(hr)) return false;

    app.metrics.dwriteInitUs = usElapsed(t0);

    // COM and WIC initialize lazily in ensureWic() on the first real image,
    // export, or print operation so text-only cold starts skip ole32/WIC.
    return true;
}

bool ensureD2D(App& app) {
    if (app.d2dFactory) return true;
    auto t0 = Clock::now();
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &app.d2dFactory);
    app.metrics.d2dInitUs += usElapsed(t0);
    return SUCCEEDED(hr) && app.d2dFactory != nullptr;
}

// Printing may be the first drawing of a diagram. Create the factory
// resource on demand in either path, then reuse it across frames (#358).
ID2D1StrokeStyle* dashedConnectorStyle(App& app) {
    if (!app.dashedStrokeStyle && app.d2dFactory) {
        auto props = D2D1::StrokeStyleProperties();
        props.dashStyle = D2D1_DASH_STYLE_DASH;
        app.d2dFactory->CreateStrokeStyle(props, nullptr, 0, &app.dashedStrokeStyle);
    }
    return app.dashedStrokeStyle;
}

bool ensureCom(App& app) {
    if (app.comInitialized) return true;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE) {
        app.comInitialized = true;
        return true;
    }
    return false;
}

bool ensureWic(App& app) {
    if (app.wicFactory) return true;
    if (!ensureCom(app)) return false;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&app.wicFactory));
    return SUCCEEDED(hr) && app.wicFactory != nullptr;
}

bool decodeAppIconPixels(int size, std::vector<BYTE>& outPixels, int& outW, int& outH) {
    outPixels.clear();
    outW = outH = 0;
    if (size <= 0) return false;
    HICON icon = (HICON)LoadImageW(GetModuleHandleW(nullptr), L"IDI_ICON1",
                                   IMAGE_ICON, size, size, 0);
    if (!icon) return false;

    bool ok = false;
    ICONINFO ii{};
    if (GetIconInfo(icon, &ii)) {
        BITMAP bm{};
        if (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm) &&
            bm.bmWidth > 0 && bm.bmHeight > 0) {
            const int w = bm.bmWidth;
            const int h = bm.bmHeight;
            std::vector<BYTE> pixels((size_t)w * (size_t)h * 4);
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h;  // top-down
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            HDC hdc = GetDC(nullptr);
            if (hdc && GetDIBits(hdc, ii.hbmColor, 0, (UINT)h, pixels.data(),
                                 &bmi, DIB_RGB_COLORS)) {
                bool hasAlpha = false;
                for (size_t i = 3; i < pixels.size(); i += 4) {
                    if (pixels[i] != 0) { hasAlpha = true; break; }
                }
                if (hasAlpha) {
                    // Premultiply straight BGRA into PBGRA
                    for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
                        const UINT a = pixels[i + 3];
                        pixels[i + 0] = (BYTE)((pixels[i + 0] * a + 127) / 255);
                        pixels[i + 1] = (BYTE)((pixels[i + 1] * a + 127) / 255);
                        pixels[i + 2] = (BYTE)((pixels[i + 2] * a + 127) / 255);
                    }
                } else if (ii.hbmMask) {
                    std::vector<BYTE> mask((size_t)w * (size_t)h * 4);
                    if (GetDIBits(hdc, ii.hbmMask, 0, (UINT)h, mask.data(),
                                  &bmi, DIB_RGB_COLORS)) {
                        for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
                            if (mask[i] != 0) {
                                pixels[i + 0] = pixels[i + 1] = pixels[i + 2] = pixels[i + 3] = 0;
                            } else {
                                pixels[i + 3] = 255;
                            }
                        }
                    }
                }
                outPixels = std::move(pixels);
                outW = w;
                outH = h;
                ok = true;
            }
            if (hdc) ReleaseDC(nullptr, hdc);
        }
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
    }
    DestroyIcon(icon);
    return ok;
}

ID2D1Bitmap* createAppIconBitmap(ID2D1RenderTarget* rt, int size) {
    if (!rt || size <= 0) return nullptr;
    std::vector<BYTE> pixels;
    int w = 0, h = 0;
    if (!decodeAppIconPixels(size, pixels, w, h)) return nullptr;
    ID2D1Bitmap* bitmap = nullptr;
    const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                          D2D1_ALPHA_MODE_PREMULTIPLIED));
    rt->CreateBitmap(D2D1::SizeU((UINT32)w, (UINT32)h),
                     pixels.data(), (UINT32)(w * 4), props, &bitmap);
    return bitmap;
}

void applyTheme(App& app, int themeIndex) {
    if (themeIndex < 0 || themeIndex >= themeCount()) return;
    app.folderPreview = {};

    // In the faces it will draw with, so the check below compares like
    // with like
    D2DTheme newTheme = themeAt(themeIndex);
    useInstalledFaces(app, newTheme);

    // If the fonts are unchanged the existing text formats are identical —
    // skip recreating ~47 IDWriteTextFormat objects. Colors are baked into
    // the cached layout runs, so a relayout is still needed. The check is
    // against the faces the formats were built from, heading face included:
    // after a theme-editor save over the theme in use, app.theme's strings
    // already hold the new names, or were freed (#265).
    auto face = [](const wchar_t* name) { return std::wstring(name ? name : L""); };
    bool sameFonts = app.textFormat &&
        app.formatsFontFamily == face(newTheme.fontFamily) &&
        app.formatsCodeFontFamily == face(newTheme.codeFontFamily) &&
        app.formatsHeadingFontFamily == face(themeHeadingFont(newTheme)) &&
        app.formatsTypeKey == themeTypeKey(newTheme);

    app.currentThemeIndex = themeIndex;
    app.theme = newTheme;
    app.darkMode = newTheme.isDark;

    if (sameFonts) {
        app.layoutDirty = true;
    } else {
        updateTextFormats(app);
    }

    // Title bar follows the theme
    applyWindowChrome(app);

    // Force a redraw
    if (app.hwnd) {
        InvalidateRect(app.hwnd, nullptr, FALSE);
    }
}

namespace {

// Han unification shares code points across languages but the glyph shapes
// differ, so whichever family sits first decides the variant every
// ideograph renders with
enum CjkOrder { CJK_SIMPLIFIED, CJK_TRADITIONAL, CJK_JAPANESE, CJK_KOREAN };

// Ideograph faces per order; the first installed one with the glyph draws it
const wchar_t* kCjkFamilies[4][4] = {
    {L"Microsoft YaHei UI", L"Yu Gothic UI", L"Meiryo", L"Malgun Gothic"},
    {L"Microsoft JhengHei UI", L"Microsoft YaHei UI", L"Yu Gothic UI", L"Malgun Gothic"},
    {L"Yu Gothic UI", L"Meiryo", L"Microsoft YaHei UI", L"Malgun Gothic"},
    {L"Malgun Gothic", L"Microsoft YaHei UI", L"Yu Gothic UI", L"Meiryo"},
};

// Document text follows the Windows UI language. The default keeps
// Microsoft YaHei UI first (Chinese variants and a consistent Regular
// weight instead of Yu Gothic UI's visually-heavier strokes); Japanese and
// Korean systems reorder so kanji/hanja match the kana or hangul around
// them instead of coming out Simplified-Chinese (#155).
CjkOrder windowsCjkOrder() {
    WORD uiLang = PRIMARYLANGID(GetUserDefaultUILanguage());
    return uiLang == LANG_JAPANESE ? CJK_JAPANESE
         : uiLang == LANG_KOREAN   ? CJK_KOREAN
                                   : CJK_SIMPLIFIED;
}

// A Chinese, Japanese or Korean interface puts its own fonts first: left to
// the system fallback, an en-us format drew Simplified Chinese menus in a mix
// of Microsoft JhengHei UI and Yu Gothic UI (#254). -1 for other languages,
// whose interface text keeps the system fallback.
int interfaceCjkOrder(const App& app) {
    const std::string id = languageIdAt(app.currentLanguageIndex);
    auto is = [&](const char* tag) {
        size_t n = strlen(tag);
        return id.compare(0, n, tag) == 0 && (id.size() == n || id[n] == '-');
    };
    if (is("zh-tw") || is("zh-hk") || is("zh-mo") || is("zh-hant")) return CJK_TRADITIONAL;
    if (is("zh")) return CJK_SIMPLIFIED;
    if (is("ja")) return CJK_JAPANESE;
    if (is("ko")) return CJK_KOREAN;
    return -1;
}

// Kana, hangul and ideographs go to CJK families in the given order, a
// preferred one first (settings.ini's cjkFont=, #314). Only the document
// chain adds the emoji fonts; interface text leaves every other character
// to the system fallback, as it did before.
IDWriteFontFallback* createFontFallback(IDWriteFactory* factory, CjkOrder order,
                                        bool emoji, const std::wstring& preferred = L"") {
    IDWriteFontFallback* fallback = nullptr;
    IDWriteFactory2* factory2 = nullptr;
    if (SUCCEEDED(factory->QueryInterface(__uuidof(IDWriteFactory2),
            reinterpret_cast<void**>(&factory2)))) {
        IDWriteFontFallbackBuilder* builder = nullptr;
        if (SUCCEEDED(factory2->CreateFontFallbackBuilder(&builder))) {
            auto preferredFirst = [&](std::initializer_list<const wchar_t*> own) {
                std::vector<const wchar_t*> families;
                if (!preferred.empty()) families.push_back(preferred.c_str());
                families.insert(families.end(), own);
                return families;
            };
            // --- Japanese kana: Japanese fonts first ---
            auto jpFamilies = preferredFirst({L"Yu Gothic UI", L"Meiryo", L"Microsoft YaHei UI"});
            DWRITE_UNICODE_RANGE jpRanges[] = {
                { 0x3040, 0x309F },    // Hiragana
                { 0x30A0, 0x30FF },    // Katakana
                { 0x3190, 0x319F },    // Kanbun annotation marks
                { 0x31F0, 0x31FF },    // Katakana phonetic extensions
                { 0x32D0, 0x32FF },    // Circled katakana + era names (㋐ ㋿)
                { 0x3300, 0x3357 },    // Squared katakana words (㌔ ㌘)
                { 0xFF65, 0xFF9F },    // Halfwidth katakana
            };
            builder->AddMapping(jpRanges, 7, jpFamilies.data(), (UINT32)jpFamilies.size());

            // --- Korean: Korean font first ---
            auto krFamilies = preferredFirst({L"Malgun Gothic", L"Microsoft YaHei UI", L"Yu Gothic UI"});
            DWRITE_UNICODE_RANGE krRanges[] = {
                { 0x1100, 0x11FF },    // Hangul Jamo
                { 0x3130, 0x318F },    // Hangul compatibility Jamo
                { 0x3200, 0x321E },    // Parenthesized Hangul (㈀ ㈜)
                { 0x3260, 0x327F },    // Circled Hangul (㉠ ㉻)
                { 0xAC00, 0xD7AF },    // Hangul syllables
            };
            builder->AddMapping(krRanges, 5, krFamilies.data(), (UINT32)krFamilies.size());

            // --- CJK ideographs: in the requested order ---
            DWRITE_UNICODE_RANGE cjkRanges[] = {
                { 0x2E80, 0x303F },    // CJK radicals, Kangxi, CJK symbols & punctuation
                { 0x3100, 0x312F },    // Bopomofo
                { 0x31A0, 0x31EF },    // Bopomofo extended + CJK strokes
                { 0x3220, 0x325F },    // Parenthesized/circled ideographs (㈠ ㊿)
                { 0x3280, 0x32CF },    // Circled ideographs + months (㊀ ㋀)
                { 0x3358, 0x33FF },    // CJK compatibility: units (㎜ ㎡ ㏄)
                { 0x3400, 0x4DBF },    // CJK extension A
                { 0x4DC0, 0x4DFF },    // Yijing hexagrams
                { 0x4E00, 0x9FFF },    // CJK unified ideographs
                { 0xF900, 0xFAFF },    // CJK compatibility ideographs
                { 0xFE10, 0xFE1F },    // Vertical forms (CJK punctuation)
                { 0xFE30, 0xFE4F },    // CJK compatibility forms
                { 0xFF00, 0xFF64 },    // Fullwidth forms (Latin, punctuation, etc.)
                { 0xFFA0, 0xFFEF },    // Halfwidth/fullwidth forms (Hangul + rest)
                { 0x20000, 0x2FA1F },  // CJK extensions B-F
            };
            const wchar_t* const* own = kCjkFamilies[order];
            auto cjkFamilies = preferredFirst({own[0], own[1], own[2], own[3]});
            builder->AddMapping(cjkRanges, 15, cjkFamilies.data(), (UINT32)cjkFamilies.size());

            // Signs Segoe UI Emoji maps to the wrong glyph go to faces that
            // draw them first: it gave the square root the glyph of A with a
            // tilde, infinity the degree sign's, and not-equal a soft
            // hyphen's (#264)
            if (emoji) {
                const wchar_t* signFamilies[] = {
                    L"Segoe UI", L"Segoe UI Symbol", L"Cambria Math"
                };
                DWRITE_UNICODE_RANGE signRanges[] = {
                    { 0x02B0, 0x02FF },    // Spacing modifier letters (breve, dot above)
                    { 0x2200, 0x22FF },    // Mathematical operators
                    { 0xFB00, 0xFB06 },    // Latin ligatures (fi, fl)
                };
                builder->AddMapping(signRanges, 3, signFamilies, 3);
            }

            // Emoji/symbol fallback for everything else
            if (emoji) {
                const wchar_t* emojiFamilies[] = {
                    L"Segoe UI Emoji", L"Segoe UI Symbol"
                };
                DWRITE_UNICODE_RANGE fullRange = { 0x0000, 0x10FFFF };
                builder->AddMapping(&fullRange, 1, emojiFamilies, 2);
            }

            // Chain the system fallback so scripts not covered above
            // (Arabic, Thai, ...) still resolve instead of rendering tofu
            IDWriteFontFallback* systemFallback = nullptr;
            if (SUCCEEDED(factory2->GetSystemFontFallback(&systemFallback))) {
                builder->AddMappings(systemFallback);
                systemFallback->Release();
            }

            builder->CreateFontFallback(&fallback);
            builder->Release();
        }
        factory2->Release();
    }
    return fallback;
}

// Rebuilt only when the interface language moves to another CJK order
void updateUiFontFallback(App& app) {
    int order = interfaceCjkOrder(app);
    if (order == app.uiFontFallbackOrder && (app.uiFontFallback || order < 0)) return;
    if (app.uiFontFallback) {
        app.uiFontFallback->Release();
        app.uiFontFallback = nullptr;
    }
    if (order >= 0) {
        app.uiFontFallback = createFontFallback(app.dwriteFactory, (CjkOrder)order, false);
    }
    app.uiFontFallbackOrder = order;
}

} // namespace

void useUiFontFallback(const App& app, IDWriteTextFormat* format) {
    if (!format || !app.uiFontFallback) return;
    IDWriteTextFormat1* format1 = nullptr;
    if (SUCCEEDED(format->QueryInterface(__uuidof(IDWriteTextFormat1),
            reinterpret_cast<void**>(&format1)))) {
        format1->SetFontFallback(app.uiFontFallback);
        format1->Release();
    }
}

void useUiFontFallback(const App& app, IDWriteTextLayout* layout) {
    if (!layout || !app.uiFontFallback) return;
    IDWriteTextLayout2* layout2 = nullptr;
    if (SUCCEEDED(layout->QueryInterface(__uuidof(IDWriteTextLayout2),
            reinterpret_cast<void**>(&layout2)))) {
        layout2->SetFontFallback(app.uiFontFallback);
        layout2->Release();
    }
}

void useDocumentFontFallback(const App& app, IDWriteTextFormat* format) {
    if (!format || !app.fontFallback) return;
    IDWriteTextFormat1* format1 = nullptr;
    if (SUCCEEDED(format->QueryInterface(__uuidof(IDWriteTextFormat1),
            reinterpret_cast<void**>(&format1)))) {
        format1->SetFontFallback(app.fontFallback);
        format1->Release();
    }
}

IDWriteFontCollection* ensureSystemFontCollection(App& app) {
    if (app.systemFontCollection) return app.systemFontCollection;
    if (!app.dwriteFactory) return nullptr;
    app.dwriteFactory->GetSystemFontCollection(&app.systemFontCollection);
    return app.systemFontCollection;
}

// settings.ini's uiFont= (#343): the interface's text in an installed face
// of the user's, where it is Segoe UI. Called once at start, after the
// factory is there and before the first interface format: every format
// made after it takes the face. A name that is no installed family leaves
// Segoe UI. With no name nothing is looked up, and start costs what it did
void applyUiFont(App& app) {
    const wchar_t* face = L"";
    if (!app.uiFont.empty()) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        IDWriteFontCollection* fonts = ensureSystemFontCollection(app);
        if (fonts && SUCCEEDED(fonts->FindFamilyName(app.uiFont.c_str(), &index, &exists)) && exists) {
            face = app.uiFont.c_str();
        }
    }
    paint::setUiFace(face);
}

static bool isInboxWindowsFont(const wchar_t* name) {
    if (!name || !name[0]) return false;
    static const wchar_t* const kInbox[] = {
        L"Segoe UI", L"Consolas", L"Georgia", L"Cambria", L"Calibri",
        L"Arial", L"Courier New", L"Times New Roman", L"Verdana", L"Tahoma",
    };
    for (const wchar_t* f : kInbox) {
        if (_wcsicmp(name, f) == 0) return true;
    }
    return false;
}

std::wstring documentCjkFamily(App& app, const wchar_t* family) {
    IDWriteFontCollection* fonts = ensureSystemFontCollection(app);
    if (!fonts) return L"";
    // A face draws ideographs itself when it has a common one such as 中
    auto drawsHan = [&](const wchar_t* name) {
        UINT32 index = 0;
        BOOL exists = FALSE, han = FALSE;
        if (!name || !name[0] || FAILED(fonts->FindFamilyName(name, &index, &exists)) ||
            !exists) {
            return false;
        }
        IDWriteFontFamily* fontFamily = nullptr;
        IDWriteFont* font = nullptr;
        if (SUCCEEDED(fonts->GetFontFamily(index, &fontFamily)) &&
            SUCCEEDED(fontFamily->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font))) {
            font->HasCharacter(0x4E2D, &han);
        }
        if (font) font->Release();
        if (fontFamily) fontFamily->Release();
        return han != FALSE;
    };
    std::wstring face;
    if (drawsHan(family)) {
        face = family;
    } else if (drawsHan(app.cjkFont.c_str())) {
        face = app.cjkFont;  // settings.ini's cjkFont=, first as on screen (#314)
    } else {
        for (const wchar_t* candidate : kCjkFamilies[windowsCjkOrder()]) {
            if (drawsHan(candidate)) {
                face = candidate;
                break;
            }
        }
    }
    return face;
}

const wchar_t* installedFace(App& app, const wchar_t* face, bool mono) {
    // Fast path: guaranteed Windows inbox families need no DirectWrite font
    // collection lookup unless a CSS theme overrode them via @font-face.
    // A theme with no face named (an empty font= in themes.ini) has none
    // installed and gets the stand-in below, as any missing face does
    if (face && face[0]) {
        if (!fontfaces::hasAny() && isInboxWindowsFont(face)) return face;
        if (fontfaces::has(face)) return face;
    }
    IDWriteFontCollection* fonts = ensureSystemFontCollection(app);
    if (!fonts) return face;
    auto installed = [fonts](const wchar_t* name) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        return name && name[0] &&
               (fontfaces::has(name) || (SUCCEEDED(fonts->FindFamilyName(name, &index, &exists)) && exists));
    };
    // Nearest first; Consolas and Segoe UI come with every Windows
    auto firstInstalled = [&](std::initializer_list<const wchar_t*> names) -> const wchar_t* {
        for (const wchar_t* name : names) {
            if (installed(name)) return name;
        }
        return nullptr;
    };
    const wchar_t* found = face;
    if (!installed(face)) {
        const wchar_t* standIn = mono
            ? firstInstalled({L"Cascadia Mono", L"Cascadia Code", L"Consolas", L"Courier New"})
            : firstInstalled({L"Segoe UI", L"Arial"});
        if (standIn) found = standIn;
    }
    return found;
}

void useInstalledFaces(App& app, D2DTheme& theme) {
    theme.fontFamily = installedFace(app, theme.fontFamily, false);
    theme.codeFontFamily = installedFace(app, theme.codeFontFamily, true);
    if (theme.headingFontFamily && theme.headingFontFamily[0] &&
        installedFace(app, theme.headingFontFamily, false) != theme.headingFontFamily) {
        theme.headingFontFamily = nullptr;
    }
}

void updateTextFormats(App& app) {
    app.inlineLayouts.reset();
    // Editor line layouts hold the old format/size
    app.clearEditorLineLayoutCache();
    // Math boxes were laid out against the old theme font
    mathClearCache();
    // Baselines measured per format: a new format may reuse a freed address
    app.formatBaselines.clear();
    // and so may the faces a CSS theme's elements were given (page_style.h)
    page::releaseFormats(app);
    // Release existing formats
    if (app.textFormat) { app.textFormat->Release(); app.textFormat = nullptr; }
    if (app.headingFormat) { app.headingFormat->Release(); app.headingFormat = nullptr; }
    if (app.codeFormat) { app.codeFormat->Release(); app.codeFormat = nullptr; }
    if (app.boldFormat) { app.boldFormat->Release(); app.boldFormat = nullptr; }
    if (app.italicFormat) { app.italicFormat->Release(); app.italicFormat = nullptr; }
    if (app.boldItalicFormat) { app.boldItalicFormat->Release(); app.boldItalicFormat = nullptr; }
    if (app.codeBoldFormat) { app.codeBoldFormat->Release(); app.codeBoldFormat = nullptr; }
    if (app.codeItalicFormat) { app.codeItalicFormat->Release(); app.codeItalicFormat = nullptr; }
    if (app.codeBoldItalicFormat) { app.codeBoldItalicFormat->Release(); app.codeBoldItalicFormat = nullptr; }
    if (app.supSubFormat) { app.supSubFormat->Release(); app.supSubFormat = nullptr; }
    for (auto& fmt : app.headingFormats) {
        if (fmt) { fmt->Release(); fmt = nullptr; }
    }
    for (auto& fmt : app.headingItalicFormats) {
        if (fmt) { fmt->Release(); fmt = nullptr; }
    }
    for (auto& fmt : app.headingScriptFormats) {
        if (fmt) { fmt->Release(); fmt = nullptr; }
    }

    // Faces this PC lacks give way before any format takes them, here for
    // the theme set at startup or for printing. With Cascadia Code missing,
    // DirectWrite drew the editor and code blocks from the fallback list,
    // whose emoji face showed the square root as A with a tilde (#264).
    // Diagrams, exports and maths read the same faces from app.theme.
    useInstalledFaces(app, app.theme);

    // Create text formats with current zoom and theme fonts
    float scale = app.contentScale * app.zoomFactor;
    // A CSS theme may size the type (docs/specs/theming.md)
    float fontSize = (app.theme.bodySize > 0 ? app.theme.bodySize : 16.0f) * scale;
    float codeSize = (app.theme.codeSize > 0 ? app.theme.codeSize : 14.0f) * scale;

    const wchar_t* fontFamily = app.theme.fontFamily;
    const wchar_t* codeFont = app.theme.codeFontFamily;

    app.dwriteFactory->CreateTextFormat(fontfaces::name(fontFamily), fontfaces::collection(fontFamily),
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &app.textFormat);

    app.dwriteFactory->CreateTextFormat(fontfaces::name(themeHeadingFont(app.theme)), fontfaces::collection(themeHeadingFont(app.theme)),
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        28.0f * scale, L"en-us", &app.headingFormat);

    app.dwriteFactory->CreateTextFormat(fontfaces::name(codeFont), fontfaces::collection(codeFont),
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &app.codeFormat);

    app.dwriteFactory->CreateTextFormat(fontfaces::name(fontFamily), fontfaces::collection(fontFamily),
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &app.boldFormat);

    app.dwriteFactory->CreateTextFormat(fontfaces::name(fontFamily), fontfaces::collection(fontFamily),
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &app.italicFormat);

    // Inline spans nest, so every weight/style combination needs a format:
    // ***both***, **`code`**, *`code`*
    app.dwriteFactory->CreateTextFormat(fontfaces::name(fontFamily), fontfaces::collection(fontFamily),
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        fontSize, L"en-us", &app.boldItalicFormat);

    app.dwriteFactory->CreateTextFormat(fontfaces::name(codeFont), fontfaces::collection(codeFont),
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &app.codeBoldFormat);

    app.dwriteFactory->CreateTextFormat(fontfaces::name(codeFont), fontfaces::collection(codeFont),
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &app.codeItalicFormat);

    app.dwriteFactory->CreateTextFormat(fontfaces::name(codeFont), fontfaces::collection(codeFont),
        DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
        codeSize, L"en-us", &app.codeBoldItalicFormat);

    // Small format for ^superscript^ / ~subscript~ spans
    app.dwriteFactory->CreateTextFormat(fontfaces::name(fontFamily), fontfaces::collection(fontFamily),
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        fontSize * 0.68f, L"en-us", &app.supSubFormat);

    // Heading formats by level: the theme's heading face, which inherits
    // the main font unless the theme sets headingfont= (#155). Abyss pins
    // its headings to Segoe UI in data - bolding its Light body family
    // would render faux-bold.
    const wchar_t* headingFont = themeHeadingFont(app.theme);
    float headingSizes[] = {32, 26, 22, 18, 16, 14};
    for (int i = 0; i < 6; i++) {
        if (app.theme.headingSize[i] > 0) headingSizes[i] = app.theme.headingSize[i];
        const DWRITE_FONT_WEIGHT weight = app.theme.headingWeight[i] > 0
            ? (DWRITE_FONT_WEIGHT)app.theme.headingWeight[i] : DWRITE_FONT_WEIGHT_BOLD;
        app.dwriteFactory->CreateTextFormat(fontfaces::name(headingFont), fontfaces::collection(headingFont),
            weight, app.theme.headingItalic[i] ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, headingSizes[i] * scale, L"en-us", &app.headingFormats[i]);
        app.dwriteFactory->CreateTextFormat(fontfaces::name(headingFont), fontfaces::collection(headingFont),
            DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL,
            headingSizes[i] * scale, L"en-us", &app.headingItalicFormats[i]);
        app.dwriteFactory->CreateTextFormat(fontfaces::name(headingFont), fontfaces::collection(headingFont),
            DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            headingSizes[i] * scale * 0.68f, L"en-us", &app.headingScriptFormats[i]);
    }

    // Build font fallback chain for emoji and CJK support, and attach it once
    // onto each document format so individual IDWriteTextLayouts inherit it
    // without a per-layout QueryInterface(IDWriteTextLayout2) + SetFontFallback.
    if (!app.fontFallback) {
        app.fontFallback = createFontFallback(app.dwriteFactory, windowsCjkOrder(), true, app.cjkFont);
    }

    auto finishDocFormat = [&](IDWriteTextFormat* fmt) {
        if (!fmt) return;
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        useDocumentFontFallback(app, fmt);
    };
    finishDocFormat(app.textFormat);
    finishDocFormat(app.headingFormat);
    finishDocFormat(app.codeFormat);
    finishDocFormat(app.boldFormat);
    finishDocFormat(app.italicFormat);
    finishDocFormat(app.boldItalicFormat);
    finishDocFormat(app.codeBoldFormat);
    finishDocFormat(app.codeItalicFormat);
    finishDocFormat(app.codeBoldItalicFormat);
    finishDocFormat(app.supSubFormat);
    for (auto* fmt : app.headingFormats) finishDocFormat(fmt);
    for (auto* fmt : app.headingItalicFormats) finishDocFormat(fmt);
    for (auto* fmt : app.headingScriptFormats) finishDocFormat(fmt);

    // Cache space widths
    if (app.textFormat) app.spaceWidthText = measureText(app, L" ", app.textFormat);
    if (app.boldFormat) app.spaceWidthBold = measureText(app, L" ", app.boldFormat);
    if (app.italicFormat) app.spaceWidthItalic = measureText(app, L" ", app.italicFormat);
    if (app.codeFormat) app.spaceWidthCode = measureText(app, L" ", app.codeFormat);

    // What applyTheme compares a new theme with
    app.formatsFontFamily = fontFamily ? fontFamily : L"";
    app.formatsCodeFontFamily = codeFont ? codeFont : L"";
    app.formatsHeadingFontFamily = headingFont ? headingFont : L"";
    app.formatsTypeKey = themeTypeKey(app.theme);

    updateOverlayFormats(app);
    app.appliedZoomFactor = app.zoomFactor;
    app.layoutDirty = true;
}

// The reader's line numbers and vertical tabs share the small UI label
// with signal chips. Only this one format is needed on their first frame.
static void createSmallLabelFormat(App& app) {
    if (!app.signalSmallFormat) {
        app.dwriteFactory->CreateTextFormat(paint::uiFace(), nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            11.0f * app.contentScale, L"en-us", &app.signalSmallFormat);
        if (app.signalSmallFormat) {
            app.signalSmallFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            useUiFontFallback(app, app.signalSmallFormat);
        }
    }
}

static void createSecondaryOverlayFormats(App& app) {
    if (!app.dwriteFactory) return;
    float scale = app.contentScale;

    // Search overlay format
    if (!app.searchTextFormat) {
        app.dwriteFactory->CreateTextFormat(fontfaces::name(app.theme.fontFamily), fontfaces::collection(app.theme.fontFamily),
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            16.0f * scale, L"en-us", &app.searchTextFormat);
        useUiFontFallback(app, app.searchTextFormat);
    }

    createSmallLabelFormat(app);

    // A dialog's title, in the scale's Title role (ui_scale.h): 20 semibold,
    // where it was 28 light
    if (!app.themeTitleFormat) {
        app.dwriteFactory->CreateTextFormat(paint::uiFace(), nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            20.0f * scale, L"en-us", &app.themeTitleFormat);
        useUiFontFallback(app, app.themeTitleFormat);
    }

    if (!app.themeHeaderFormat) {
        app.dwriteFactory->CreateTextFormat(paint::uiFace(), nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            11.0f * scale, L"en-us", &app.themeHeaderFormat);
        useUiFontFallback(app, app.themeHeaderFormat);
    }

    // Theme preview formats (3 per theme, several distinct font families) are
    // created lazily by ensureThemePreviewFormats when the chooser first opens
    // — they were ~30 CreateTextFormat calls on the startup critical path.

    // Stats overlay format: fixed UI size so zooming the document cannot
    // overflow the fixed stats box
    if (!app.statsFormat) {
        app.dwriteFactory->CreateTextFormat(fontfaces::name(app.theme.codeFontFamily), fontfaces::collection(app.theme.codeFontFamily),
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            13.0f * scale, L"en-us", &app.statsFormat);
        useUiFontFallback(app, app.statsFormat);
    }

    // TOC formats
    auto configureTocFormat = [&](IDWriteTextFormat* format) {
        if (!format) return;
        format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        IDWriteInlineObject* ellipsis = nullptr;
        if (SUCCEEDED(app.dwriteFactory->CreateEllipsisTrimmingSign(format, &ellipsis)) &&
            ellipsis) {
            format->SetTrimming(&trimming, ellipsis);
            ellipsis->Release();
        }
        useUiFontFallback(app, format);
    };
    if (!app.tocFormatBold) {
        app.dwriteFactory->CreateTextFormat(paint::uiFace(), nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            13.0f * scale, L"en-us", &app.tocFormatBold);
        configureTocFormat(app.tocFormatBold);
    }
    if (!app.tocFormat) {
        app.dwriteFactory->CreateTextFormat(paint::uiFace(), nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            12.0f * scale, L"en-us", &app.tocFormat);
        configureTocFormat(app.tocFormat);
    }

    // Editor text format (monospace, same size as body)
    float editorScale = app.contentScale * app.zoomFactor;
    float editorFontSize = 14.0f * editorScale;
    if (!app.editorTextFormat) {
        app.dwriteFactory->CreateTextFormat(fontfaces::name(app.theme.codeFontFamily), fontfaces::collection(app.theme.codeFontFamily),
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            editorFontSize, L"en-us", &app.editorTextFormat);
        if (app.editorTextFormat) {
            app.editorTextFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            float naturalHeight = 0.0f, naturalBaseline = 0.0f;
            IDWriteTextLayout* measureLayout = nullptr;
            app.dwriteFactory->CreateTextLayout(L"M", 1, app.editorTextFormat,
                10000.0f, 100.0f, &measureLayout);
            if (measureLayout) {
                DWRITE_TEXT_METRICS metrics{};
                measureLayout->GetMetrics(&metrics);
                app.editorCharWidth = metrics.widthIncludingTrailingWhitespace;
                DWRITE_LINE_METRICS lm{};
                UINT32 lineCount = 0;
                if (SUCCEEDED(measureLayout->GetLineMetrics(&lm, 1, &lineCount)) &&
                    lineCount >= 1) {
                    naturalHeight = lm.height;
                    naturalBaseline = lm.baseline;
                }
                measureLayout->Release();
            }
            float editorLineHeight = editorFontSize * 1.5f;
            float editorBaseline = (naturalHeight > 0.0f && naturalBaseline > 0.0f)
                ? naturalBaseline + (editorLineHeight - naturalHeight) * 0.5f
                : editorFontSize * 1.2f;
            app.editorTextFormat->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                editorLineHeight, editorBaseline);
        }
        app.editorRowMetricsWidth = -1.0f;
        app.clearEditorLineLayoutCache();
    }

    // Slim line-number gutter (design t11): small mono digits,
    // right-aligned against the gutter's inner edge
    if (!app.editorGutterFormat) {
        app.dwriteFactory->CreateTextFormat(L"Consolas", nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, 9.5f * editorScale, L"en-us",
            &app.editorGutterFormat);
        if (app.editorGutterFormat) {
            app.editorGutterFormat->SetTextAlignment(
                DWRITE_TEXT_ALIGNMENT_TRAILING);
            app.editorGutterFormat->SetParagraphAlignment(
                DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            app.editorGutterFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }
}

void ensureSecondaryFormats(App& app) {
    app.deferSecondaryFormats = false;
    if (app.editorTextFormat && app.searchTextFormat) return;
    createSecondaryOverlayFormats(app);
}

void updateOverlayFormats(App& app) {
    app.releaseOverlayFormats();
    updateUiFontFallback(app);

    float scale = app.contentScale;

    // Folder browser / title-bar tab strip format: always created eagerly
    // because renderTabStrip draws on Frame 1.
    app.dwriteFactory->CreateTextFormat(paint::uiFace(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        13.0f * scale, L"en-us", &app.folderBrowserFormat);
    if (app.folderBrowserFormat) {
        app.folderBrowserFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
        IDWriteInlineObject* ellipsis = nullptr;
        app.dwriteFactory->CreateEllipsisTrimmingSign(app.folderBrowserFormat, &ellipsis);
        if (ellipsis) {
            app.folderBrowserFormat->SetTrimming(&trimming, ellipsis);
            ellipsis->Release();
        }
        useUiFontFallback(app, app.folderBrowserFormat);
    }

    app.editorRowMetricsWidth = -1.0f;
    app.clearEditorLineLayoutCache();

    if (!app.deferSecondaryFormats) {
        createSecondaryOverlayFormats(app);
    } else if (app.readerLines || app.verticalTabs) {
        createSmallLabelFormat(app);
    }
}

void ensureThemePreviewFormats(App& app) {
    if (!app.themePreviewFormats.empty()) return;

    float scale = app.contentScale;
    // A card's specimen in the scale's sizes: 13, 12 and 11 (ui_scale.h)
    app.themePreviewFormats.resize(themeCount());
    for (int i = 0; i < themeCount(); i++) {
        // In the faces the theme will draw with
        D2DTheme t = themeAt(i);
        useInstalledFaces(app, t);
        app.dwriteFactory->CreateTextFormat(fontfaces::name(t.fontFamily), fontfaces::collection(t.fontFamily),
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            13.0f * scale, L"en-us", &app.themePreviewFormats[i].name);
        app.dwriteFactory->CreateTextFormat(fontfaces::name(t.fontFamily), fontfaces::collection(t.fontFamily),
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            12.0f * scale, L"en-us", &app.themePreviewFormats[i].preview);
        app.dwriteFactory->CreateTextFormat(fontfaces::name(t.codeFontFamily), fontfaces::collection(t.codeFontFamily),
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            11.0f * scale, L"en-us", &app.themePreviewFormats[i].code);
        useUiFontFallback(app, app.themePreviewFormats[i].name);
        useUiFontFallback(app, app.themePreviewFormats[i].preview);
        useUiFontFallback(app, app.themePreviewFormats[i].code);
    }
}

void createTypography(App& app) {
    app.inlineLayouts.reset();
    // Release existing typography objects
    if (app.bodyTypography) { app.bodyTypography->Release(); app.bodyTypography = nullptr; }
    if (app.codeTypography) { app.codeTypography->Release(); app.codeTypography = nullptr; }

    // Body typography - standard ligatures, kerning, contextual alternates
    app.dwriteFactory->CreateTypography(&app.bodyTypography);
    if (app.bodyTypography) {
        app.bodyTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1});
        app.bodyTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_KERNING, 1});
        app.bodyTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_CONTEXTUAL_ALTERNATES, 1});
    }

    // Code typography - programming ligatures (for fonts like Cascadia Code, Fira Code)
    app.dwriteFactory->CreateTypography(&app.codeTypography);
    if (app.codeTypography) {
        app.codeTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, 1});
        app.codeTypography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_DISCRETIONARY_LIGATURES, 1});
    }
}

namespace {
HMONITOR windowMonitor(HWND window) { return MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST); }
HRESULT monitorParams(IDWriteFactory* factory, HMONITOR monitor, IDWriteRenderingParams** params) {
    return factory->CreateMonitorRenderingParams(monitor, params);
}
MonitorTextSource g_monitorText{windowMonitor, monitorParams};

// Gives the target the text settings of `monitor`: its gamma, contrast and
// subpixel order as ClearType's tuner left them, which differ from screen to
// screen (a panel with its subpixels in another order shows coloured edges
// under the primary monitor's). True when they are not the ones it had.
bool setMonitorText(App& app, HMONITOR monitor) {
    if (!app.renderTarget || !app.dwriteFactory) return false;
    IDWriteRenderingParams* base = nullptr;
    if (!monitor || FAILED(g_monitorText.paramsOf(app.dwriteFactory, monitor, &base)) || !base) {
        base = nullptr;
        app.dwriteFactory->CreateRenderingParams(&base);  // the primary monitor's
    }
    if (!base) return false;
    const float gamma = base->GetGamma();
    const float contrast = base->GetEnhancedContrast();
    const int geometry = (int)base->GetPixelGeometry();
    base->Release();

    IDWriteRenderingParams* params = nullptr;
    app.dwriteFactory->CreateCustomRenderingParams(
        gamma, contrast,
        1.0f,  // ClearType level
        (DWRITE_PIXEL_GEOMETRY)geometry,
        DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
        &params);
    if (!params) return false;
    app.renderTarget->SetTextRenderingParams(params);
    params->Release();

    const bool changed = gamma != app.textGamma || contrast != app.textContrast ||
                         geometry != app.textPixelGeometry;
    app.textMonitor = monitor;
    app.textGamma = gamma;
    app.textContrast = contrast;
    app.textPixelGeometry = geometry;
    return changed;
}
}  // namespace

IDWriteRenderingParams* createMonitorRenderingParams(App& app, HMONITOR monitor) {
    if (!app.dwriteFactory) return nullptr;
    IDWriteRenderingParams* base = nullptr;
    if (!monitor || FAILED(g_monitorText.paramsOf(app.dwriteFactory, monitor, &base)) || !base) {
        base = nullptr;
        app.dwriteFactory->CreateRenderingParams(&base);  // the primary monitor's
    }
    if (!base) return nullptr;
    const float gamma = base->GetGamma();
    const float contrast = base->GetEnhancedContrast();
    const int geometry = (int)base->GetPixelGeometry();
    base->Release();

    IDWriteRenderingParams* params = nullptr;
    app.dwriteFactory->CreateCustomRenderingParams(
        gamma, contrast,
        1.0f,  // ClearType level
        (DWRITE_PIXEL_GEOMETRY)geometry,
        DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
        &params);
    if (params) {
        app.textMonitor = monitor;
        app.textGamma = gamma;
        app.textContrast = contrast;
        app.textPixelGeometry = geometry;
    }
    return params;
}

bool createRenderTarget(App& app) {
    if (!ensureD2D(app)) return false;
    // Layout and the lightbox now retain their own image references. Drop
    // every old-target drawing before recreating device resources (#220).
    // On initial target creation, preserve a pre-built target-independent
    // DirectWrite layout (which holds no render-target-bound bitmaps).
    const bool hadPreviousTarget = (app.renderTarget != nullptr);
    if (hadPreviousTarget || !app.layoutBitmaps.empty()) {
        app.clearLayoutCache();
        app.layoutDirty = true;
    }
    app.folderPreview = {};
    ++app.renderTargetGeneration;
    if (app.lightboxBitmap) {
        app.lightboxBitmap->Release();
        app.lightboxBitmap = nullptr;
    }
    app.showLightbox = false;
    app.lightboxDragging = false;
    if (app.renderTarget) {
        app.renderTarget->Release();
        app.renderTarget = nullptr;
    }
    if (app.brush) {
        app.brush->Release();
        app.brush = nullptr;
    }

    // D2D bitmaps are tied to the render target, so cached images must go.
    // Entries are ERASED, not just nulled: getOrLoadImage returns any
    // existing entry as-is, so a kept-but-empty entry would render as the
    // alt-text placeholder forever instead of reloading. In-flight
    // downloads keep their entry — the arriving result creates its bitmap
    // on whatever target exists then.
    app.imageCacheBytes = 0;
    for (auto it = app.imageCache.begin(); it != app.imageCache.end();) {
        it->second.bitmap.Reset();
        it->second.bytes = 0;
        if (it->second.pending) { ++it; }
        else { it = app.imageCache.erase(it); }
    }
    // The title-bar icon is a device bitmap too; the strip recreates it
    if (app.titleIconBitmap) {
        app.titleIconBitmap->Release();
        app.titleIconBitmap = nullptr;
    }
    if (app.startPageIconBitmap) {
        app.startPageIconBitmap->Release();
        app.startPageIconBitmap = nullptr;
    }

    RECT rc;
    GetClientRect(app.hwnd, &rc);

    D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties();
    rtProps.type = app.useHardwareRT ? D2D1_RENDER_TARGET_TYPE_DEFAULT
                                     : D2D1_RENDER_TARGET_TYPE_SOFTWARE;
    rtProps.dpiX = 96.0f;
    rtProps.dpiY = 96.0f;
    rtProps.usage = D2D1_RENDER_TARGET_USAGE_NONE;
    rtProps.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;

    HRESULT hr = app.d2dFactory->CreateHwndRenderTarget(
        rtProps,
        D2D1::HwndRenderTargetProperties(app.hwnd, size, D2D1_PRESENT_OPTIONS_IMMEDIATELY),
        &app.renderTarget
    );
    if (FAILED(hr)) return false;

    hr = app.renderTarget->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1), &app.brush);
    if (FAILED(hr)) return false;

    // Cache device context for color emoji rendering
    if (app.deviceContext) { app.deviceContext->Release(); app.deviceContext = nullptr; }
    app.renderTarget->QueryInterface(__uuidof(ID2D1DeviceContext),
        reinterpret_cast<void**>(&app.deviceContext));

    // Enable high-quality text, smoothed for the window's monitor
    app.renderTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    setMonitorText(app, g_monitorText.monitorOf(app.hwnd));

    return true;
}

MonitorTextSource& monitorTextSource() { return g_monitorText; }

bool followMonitorText(App& app, bool reread) {
    if (!app.renderTarget || !app.hwnd) return false;
    HMONITOR monitor = g_monitorText.monitorOf(app.hwnd);
    // A window dragged about asks on every move: the same monitor is no work
    if (monitor == app.textMonitor && !reread) return false;
    return setMonitorText(app, monitor);
}

static std::wstring loweredLocale(std::wstring locale) {
    for (auto& ch : locale) ch = static_cast<wchar_t>(towlower(ch));
    return locale;
}

// Simplified and Traditional Chinese name a font differently: 1 and 2,
// and 0 for every other language
static int chineseScript(const std::wstring& locale) {
    if (locale.rfind(L"zh", 0) != 0) return 0;
    for (const wchar_t* traditional : {L"zh-tw", L"zh-hk", L"zh-mo", L"zh-hant"}) {
        if (locale.rfind(traditional, 0) == 0) return 2;
    }
    return 1;
}

int fontNameChoice(const std::vector<std::wstring>& locales, const std::wstring& uiLocale) {
    const std::wstring want = loweredLocale(uiLocale);
    const std::wstring language = want.substr(0, want.find(L'-'));
    int sameLanguage = -1, english = -1;
    for (size_t i = 0; i < locales.size(); i++) {
        const std::wstring have = loweredLocale(locales[i]);
        if (have == want) return static_cast<int>(i);
        if (sameLanguage < 0 && !language.empty() && have.substr(0, have.find(L'-')) == language &&
            chineseScript(have) == chineseScript(want)) {
            sameLanguage = static_cast<int>(i);
        }
        if (english < 0 && have == L"en-us") english = static_cast<int>(i);
    }
    if (sameLanguage >= 0) return sameLanguage;
    if (english >= 0) return english;
    return locales.empty() ? -1 : 0;
}

// System font families for the theme editor font picker (#82), sorted as
// the interface's language sorts them. A theme keeps a family's en-US
// name, or its first where it has none, so localized-only families still
// appear; the list shows the name in the interface's language (#332).
// Enumerated once, and again when the language changes.
void enumerateSystemFontFamilies(App& app) {
    if (!app.dwriteFactory) return;
    if (!app.systemFontFamilies.empty() && app.systemFontLanguage == app.currentLanguageIndex) return;
    app.systemFontFamilies.clear();
    app.systemFontLabels.clear();
    app.systemFontLanguage = app.currentLanguageIndex;
    IDWriteFontCollection* fonts = nullptr;
    if (FAILED(app.dwriteFactory->GetSystemFontCollection(&fonts)) || !fonts) return;
    const std::wstring uiLocale = dateLocale(app.currentLanguageIndex);
    struct Row { std::wstring family, label; };
    std::vector<Row> rows;
    UINT32 count = fonts->GetFontFamilyCount();
    rows.reserve(count);
    for (UINT32 i = 0; i < count; i++) {
        IDWriteFontFamily* family = nullptr;
        if (FAILED(fonts->GetFontFamily(i, &family)) || !family) continue;
        IDWriteLocalizedStrings* names = nullptr;
        if (SUCCEEDED(family->GetFamilyNames(&names)) && names) {
            std::vector<std::wstring> locales, strings;
            for (UINT32 n = 0; n < names->GetCount(); n++) {
                UINT32 localeLength = 0, length = 0;
                names->GetLocaleNameLength(n, &localeLength);
                names->GetStringLength(n, &length);
                std::wstring locale(localeLength + 1, L'\0'), name(length + 1, L'\0');
                if (FAILED(names->GetLocaleName(n, locale.data(), localeLength + 1))) locale.clear();
                if (FAILED(names->GetString(n, name.data(), length + 1))) name.clear();
                locale.resize(wcslen(locale.c_str()));
                name.resize(wcslen(name.c_str()));
                locales.push_back(locale);
                strings.push_back(name);
            }
            const int kept = fontNameChoice(locales, L"en-US");
            const int shown = fontNameChoice(locales, uiLocale);
            if (kept >= 0 && !strings[kept].empty()) {
                rows.push_back({strings[kept], strings[shown].empty() ? strings[kept] : strings[shown]});
            }
            names->Release();
        }
        family->Release();
    }
    fonts->Release();
    std::sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        const int order = CompareStringEx(uiLocale.c_str(), LINGUISTIC_IGNORECASE, a.label.c_str(),
                                          static_cast<int>(a.label.size()), b.label.c_str(),
                                          static_cast<int>(b.label.size()), nullptr, nullptr, 0);
        if (order && order != CSTR_EQUAL) return order == CSTR_LESS_THAN;
        return a.label != b.label ? a.label < b.label : a.family < b.family;
    });
    for (auto& row : rows) {
        app.systemFontFamilies.push_back(std::move(row.family));
        app.systemFontLabels.push_back(std::move(row.label));
    }
}

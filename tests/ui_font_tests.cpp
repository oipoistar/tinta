#include "d2d_init.h"
#include "editor.h"
#include "editrail.h"
#include "i18n.h"
#include "input.h"
#include "overlays.h"
#include "startpage.h"
#include "tabs.h"
#include "settings.h"
#include "settings_preview.h"
#include "ui_paint.h"

#include "glyph_fonts.h"

#include <dwrite_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using glyphfonts::RunFonts;

// Interface text takes the CJK fonts of the interface language (#254).
// With Tinta in Simplified Chinese, menus, settings and tab titles were
// left to the system fallback of an en-us format, which drew them in
// Microsoft JhengHei UI, a Traditional Chinese face.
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

// Wraps the interface fallback and keeps the text every layout sent
// through it, so a surface shows whether its labels took that fallback
class FallbackRecorder : public IDWriteFontFallback {
public:
    explicit FallbackRecorder(IDWriteFontFallback* wrapped) : inner(wrapped) { inner->AddRef(); }
    std::wstring seen;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IDWriteFontFallback)) {
            *out = static_cast<IDWriteFontFallback*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = (ULONG)InterlockedDecrement(&refs);
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE MapCharacters(IDWriteTextAnalysisSource* source,
            UINT32 position, UINT32 length, IDWriteFontCollection* collection,
            const WCHAR* family, DWRITE_FONT_WEIGHT weight, DWRITE_FONT_STYLE style,
            DWRITE_FONT_STRETCH stretch, UINT32* mappedLength, IDWriteFont** mappedFont,
            FLOAT* scale) override {
        const WCHAR* text = nullptr;
        UINT32 available = 0;
        if (SUCCEEDED(source->GetTextAtPosition(position, &text, &available)) && text) {
            seen.append(text, std::min(available, length));
            seen += L'\n';
        }
        return inner->MapCharacters(source, position, length, collection, family, weight,
                                    style, stretch, mappedLength, mappedFont, scale);
    }

private:
    ~FallbackRecorder() { inner->Release(); }
    IDWriteFontFallback* inner;
    LONG refs = 1;
};

bool installed(IDWriteFontCollection* fonts, const wchar_t* family) {
    UINT32 index = 0;
    BOOL exists = FALSE;
    return SUCCEEDED(fonts->FindFamilyName(family, &index, &exists)) && exists;
}

// The families a layout of the text draws with: the format's own fallback
// unless another is given
std::wstring fontsOf(App& app, IDWriteFontCollection* fonts, IDWriteTextFormat* format,
                     const std::wstring& text, IDWriteFontFallback* fallback = nullptr) {
    if (!format) return L"(no format)";
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(app.dwriteFactory->CreateTextLayout(text.c_str(), (UINT32)text.size(), format,
                                                   2000.0f, 200.0f, &layout)))
        return L"(no layout)";
    if (fallback) {
        ComPtr<IDWriteTextLayout2> layout2;
        if (SUCCEEDED(layout.As(&layout2))) layout2->SetFontFallback(fallback);
    }
    RunFonts runs(fonts);
    layout->Draw(nullptr, &runs, 0, 0);
    return runs.families;
}

// Ideographs, kana and hangul. CJK punctuation is left out: it shares the
// Common script with Latin, so a layout may map it with the Latin before it
bool isCjkLetter(wchar_t c) {
    return (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3040 && c <= 0x30FF) ||
           (c >= 0x3130 && c <= 0x318F) || (c >= 0x3400 && c <= 0x4DBF) ||
           (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) ||
           (c >= 0xF900 && c <= 0xFAFF);
}

// A label reached the interface fallback when every CJK stretch of it did
void expectMapped(const FallbackRecorder& recorder, const std::wstring& label,
                  const std::string& where) {
    std::vector<std::wstring> runs;
    std::wstring run;
    for (wchar_t c : label + L" ") {
        if (isCjkLetter(c)) { run += c; continue; }
        if (!run.empty()) runs.push_back(run);
        run.clear();
    }
    check(!runs.empty(), where + ": the label is translated: " + utf8(label));
    for (const std::wstring& part : runs) {
        check(recorder.seen.find(part) != std::wstring::npos,
              where + " draws " + utf8(label) + " through the interface fallback");
    }
}

// Picks a language the way the Settings dropdown does
void pickLanguage(App& app, int index) {
    app.showSettings = true;
    app.settingsAnimation = 1.0f;
    app.settingsSection = 0;
    app.settingsLangOpen = true;
    const D2D1_RECT_F panel = settingsPanelRect(app);
    app.settingsHits.clear();
    app.settingsHits.push_back({D2D1::RectF(panel.left + 10, panel.top + 10, panel.left + 110,
                                            panel.top + 40),
                                SET_LANG_PICK_BASE + 1 + index});
    const LPARAM point = MAKELPARAM((int)panel.left + 30, (int)panel.top + 20);
    handleMouseDown(app, app.hwnd, MK_LBUTTON, point);
    handleMouseUp(app, app.hwnd, 0, point);
    app.showSettings = false;
}

std::vector<IDWriteTextFormat*> interfaceFormats(App& app) {
    std::vector<IDWriteTextFormat*> formats = {
        app.folderBrowserFormat, app.signalSmallFormat, app.themeTitleFormat,
        app.themeHeaderFormat, app.tocFormat, app.tocFormatBold, app.searchTextFormat,
        app.statsFormat};
    ensureThemePreviewFormats(app);
    for (const auto& preview : app.themePreviewFormats) {
        formats.push_back(preview.name);
        formats.push_back(preview.preview);
    }
    return formats;
}

// Every interface format, and a label laid out in the code font, draws
// the language's ideographs in its own face
void interfaceFont(App& app, IDWriteFontCollection* fonts, const char* id,
                   const std::wstring& text, const std::wstring& expected) {
    const int index = languageIndexById(id);
    check(index >= 0, std::string(id) + " is a known interface language");
    if (index < 0 || !installed(fonts, expected.c_str())) {
        std::cout << "skipped " << id << ": " << utf8(expected) << " is not installed\n";
        return;
    }
    pickLanguage(app, index);
    check(app.currentLanguageIndex == index, std::string("Settings switches to ") + id);
    for (IDWriteTextFormat* format : interfaceFormats(app)) {
        const std::wstring got = fontsOf(app, fonts, format, text);
        check(got == expected, std::string(id) + " interface text uses " + utf8(expected) +
                                   ", not " + utf8(got));
    }
    ComPtr<IDWriteTextLayout> pill;
    app.dwriteFactory->CreateTextLayout(text.c_str(), (UINT32)text.size(), app.codeFormat,
                                        2000.0f, 200.0f, &pill);
    useUiFontFallback(app, pill.Get());
    RunFonts runs(fonts);
    if (pill) pill->Draw(nullptr, &runs, 0, 0);
    check(runs.families == expected,
          std::string(id) + " labels in the code font use " + utf8(expected));
}

bool ownFallback(IDWriteTextFormat* format) {
    ComPtr<IDWriteTextFormat1> format1;
    ComPtr<IDWriteFontFallback> fallback;
    return format && SUCCEEDED(format->QueryInterface(IID_PPV_ARGS(&format1))) &&
           SUCCEEDED(format1->GetFontFallback(&fallback)) && fallback;
}

// Other interface languages leave interface text to the system fallback,
// as before
void systemFallback(App& app, const char* id) {
    const int index = languageIndexById(id);
    check(index >= 0, std::string(id) + " is a known interface language");
    if (index < 0) return;
    pickLanguage(app, index);
    check(app.currentLanguageIndex == index, std::string("Settings switches to ") + id);
    check(!app.uiFontFallback, std::string(id) + " builds no interface fallback");
    for (IDWriteTextFormat* format : interfaceFormats(app)) {
        check(!ownFallback(format),
              std::string(id) + " interface formats keep the system fallback");
    }
}

void surfaces(App& app, FallbackRecorder& recorder) {
    auto paint = [&](const char* what, auto&& draw) {
        recorder.seen.clear();
        app.renderTarget->BeginDraw();
        draw();
        check(SUCCEEDED(app.renderTarget->EndDraw()), std::string(what) + " renders");
    };

    for (int section = 0; section < 4; ++section) {
        app.showSettings = true;
        app.settingsAnimation = 1.0f;
        app.settingsSection = section;
        app.settingsLangOpen = false;
        paint("settings", [&] { renderSettingsOverlay(app); });
        expectMapped(recorder, tr(app, "settings.title"), "the settings panel");
        expectMapped(recorder, tr(app, "settings.section.general"), "the settings panel");
    }
    app.showSettings = false;

    openContextMenu(app, 40.0f, 80.0f, true);
    app.contextMenuAnimation = 1.0f;
    paint("context menu", [&] { renderContextMenu(app); });
    int menuLabels = 0;
    for (const ContextMenuEntry& entry : contextMenuEntries(app)) {
        if (!entry.key) continue;
        expectMapped(recorder, tr(app, entry.key), "the context menu");
        ++menuLabels;
    }
    check(menuLabels > 5, "the context menu lists its entries");
    app.showContextMenu = false;

    app.helpAnimation = 1.0f;
    app.showHelp = true;
    paint("help", [&] { renderHelpOverlay(app); });
    expectMapped(recorder, tr(app, "help.title"), "the shortcut list");
    app.showHelp = false;

    paint("start page", [&] { renderStartPage(app); });
    expectMapped(recorder, tr(app, "start.tagline"), "the start page");

    app.tabs.resize(2);
    app.tabs[0].title = L"\u8BFB\u4E66\u7B14\u8BB0.md";  // 读书笔记.md
    app.tabs[1].title = L"\u4F1A\u8BAE\u8BB0\u5F55.md";  // 会议记录.md
    app.activeTab = 0;
    paint("tab strip", [&] { renderTabStrip(app); });
    expectMapped(recorder, app.tabs[0].title, "the tab strip");
    expectMapped(recorder, app.tabs[1].title, "the tab strip");

    app.editMode = true;
    app.editRailAnim = 1.0f;
    app.editRailHover = 1;  // Bold
    app.editCtxOpen = false;
    paint("edit rail", [&] { renderEditRail(app); });
    expectMapped(recorder, tr(app, "rail.bold"), "the edit rail");
    app.editRailHover = 0;

    app.showWordCount = true;
    app.editorText = L"# \u6807\u9898\n\n\u4E2D\u6587 text\n";
    rebuildLineStarts(app);
    app.editorDocCountsStale = true;
    paint("Read button and count", [&] {
        renderEditorReadingButton(app);
        renderEditorWordCount(app);
    });
    expectMapped(recorder, tr(app, "editor.read"), "the Read button");
    expectMapped(recorder, tr(app, "editor.count.words"), "the word count");
    expectMapped(recorder, tr(app, "editor.count.chars"), "the word count");
    app.editMode = false;
}
} // namespace

std::wstring familyOf(IDWriteTextFormat* format) {
    if (!format) return L"(no format)";
    wchar_t name[128] = L"";
    format->GetFontFamilyName(name, 128);
    return name;
}

// The interface formats that are in the interface's own face (the find
// field is in the document's, the statistics in the code face)
std::vector<IDWriteTextFormat*> ownFaceFormats(App& app) {
    return {app.folderBrowserFormat, app.signalSmallFormat, app.themeTitleFormat,
            app.themeHeaderFormat, app.tocFormat, app.tocFormatBold,
            paint::textFormat(app, paint::uiFace(), 13.0f * app.contentScale, DWRITE_FONT_WEIGHT_NORMAL, false),
            paint::textFormat(app, paint::uiFace(), 11.0f * app.contentScale, DWRITE_FONT_WEIGHT_SEMI_BOLD)};
}

float widthIn(App& app, IDWriteTextFormat* format, const std::wstring& text) {
    ComPtr<IDWriteTextLayout> layout;
    if (!format || FAILED(app.dwriteFactory->CreateTextLayout(text.c_str(), (UINT32)text.size(), format, 2000.0f,
                                                              200.0f, &layout)))
        return 0.0f;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.width;
}

void face(App& app, const wchar_t* name) {
    app.uiFont = name;
    applyUiFont(app);
    updateOverlayFormats(app);
}

std::string fileText(const std::wstring& path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// settings.ini's uiFont= (#343): the interface in an installed face of the
// user's. Segoe UI without it, and when the face it names is not installed
void ownFace(App& app, IDWriteFontCollection* fonts, const std::wstring& hanzi) {
    const std::wstring label = L"Settings and Recent files";
    pickLanguage(app, languageIndexById("en"));
    face(app, L"");
    check(std::wstring(paint::uiFace()) == L"Segoe UI", "with no uiFont the interface's face is Segoe UI");
    for (IDWriteTextFormat* format : ownFaceFormats(app)) {
        check(familyOf(format) == L"Segoe UI" && fontsOf(app, fonts, format, label) == L"Segoe UI",
              "with no uiFont an interface format is in Segoe UI, not " + utf8(familyOf(format)));
    }
    const float plainWidth = widthIn(app, app.folderBrowserFormat, label);
    std::error_code ec;
    std::filesystem::create_directories("frames", ec);
    saveSettingsPreview(app, std::filesystem::current_path() / "frames" / "ui-font-default.png");

    if (!installed(fonts, L"Georgia")) {
        std::cout << "skipped uiFont: Georgia is not installed\n";
        return;
    }
    face(app, L"Georgia");
    check(std::wstring(paint::uiFace()) == L"Georgia", "uiFont=Georgia makes Georgia the interface's face");
    for (IDWriteTextFormat* format : ownFaceFormats(app)) {
        check(familyOf(format) == L"Georgia" && fontsOf(app, fonts, format, label) == L"Georgia",
              "with uiFont=Georgia an interface format draws in Georgia, not " + utf8(fontsOf(app, fonts, format, label)));
    }
    const float ownWidth = widthIn(app, app.folderBrowserFormat, label);
    check(plainWidth > 0.0f && std::fabs(ownWidth - plainWidth) > 0.25f,
          "a label is another width in the other face (" + std::to_string(plainWidth) + " and " + std::to_string(ownWidth) + ")");
    saveSettingsPreview(app, std::filesystem::current_path() / "frames" / "ui-font-georgia.png");
    // The document's formats are the theme's, whatever the interface is in
    check(familyOf(app.textFormat) != L"Georgia" || std::wstring(app.theme.fontFamily ? app.theme.fontFamily : L"") == L"Georgia",
          "the document keeps its theme's face");
    // A name is matched as Windows matches family names
    face(app, L"georgia");
    check(fontsOf(app, fonts, app.folderBrowserFormat, label) == L"Georgia", "the name is not case-sensitive");

    // A Chinese interface: letters the face has are drawn in it, and the
    // ones it does not have still go to the language's own face
    face(app, L"Georgia");
    pickLanguage(app, languageIndexById("zh"));
    check(std::wstring(paint::uiFace()) == L"Georgia", "changing the language keeps the face");
    if (installed(fonts, L"Microsoft YaHei UI")) {
        check(fontsOf(app, fonts, app.folderBrowserFormat, hanzi) == L"Microsoft YaHei UI",
              "Chinese that Georgia has no letters for is drawn in the language's face, not " +
                  utf8(fontsOf(app, fonts, app.folderBrowserFormat, hanzi)));
        check(fontsOf(app, fonts, app.folderBrowserFormat, label) == L"Georgia", "and Latin beside it in Georgia");
    }
    for (const wchar_t* han : {L"SimSun", L"Microsoft JhengHei", L"DengXian"}) {
        if (!installed(fonts, han)) continue;
        face(app, han);
        const std::wstring drawn = fontsOf(app, fonts, app.folderBrowserFormat, hanzi);
        check(drawn == han, std::string("a face that has Chinese (") + utf8(han) + ") draws the interface's Chinese itself, not " +
                                utf8(drawn));
        break;
    }
    pickLanguage(app, languageIndexById("en"));

    // A face that is not installed, and no face
    face(app, L"No Such Face 343");
    check(std::wstring(paint::uiFace()) == L"Segoe UI", "a face that is not installed leaves Segoe UI");
    check(familyOf(app.folderBrowserFormat) == L"Segoe UI", "and the formats in it");
    face(app, L"");
    check(std::wstring(paint::uiFace()) == L"Segoe UI" && familyOf(app.tocFormat) == L"Segoe UI",
          "taking the name away brings Segoe UI back");
    check(std::fabs(widthIn(app, app.folderBrowserFormat, label) - plainWidth) < 0.01f, "and a label its width");

    // settings.ini keeps the name, and leaves the line out when there is none
    const std::wstring path = getSettingsPath();
    const std::string kept = fileText(path);
    { std::ofstream(std::filesystem::path(path), std::ios::binary | std::ios::trunc)
          << "[Settings]\nlanguage=en\nuiFont=Source Han Sans SC\ncjkFont=DengXian\n"; }
    Settings read = loadSettings();
    check(read.uiFont == "Source Han Sans SC" && read.cjkFont == "DengXian", "uiFont= is read, beside cjkFont=");
    saveSettings(read);
    check(fileText(path).find("\nuiFont=Source Han Sans SC") != std::string::npos, "and written back as it was");
    read.uiFont.clear();
    saveSettings(read);
    check(fileText(path).find("uiFont=") == std::string::npos, "with no face there is no uiFont= line");
    check(loadSettings().uiFont.empty(), "and none is read");
    { std::ofstream(std::filesystem::path(path), std::ios::binary | std::ios::trunc) << kept; }
}

int runUiFontTests() {
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Interface font tests", WS_POPUP, 0, 0, 1050,
                               900, nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1050;
    app.height = 900;
    app.currentLanguageIndex = languageIndexById("en");
    updateTextFormats(app);
    ComPtr<IDWriteFontCollection> fonts;
    app.dwriteFactory->GetSystemFontCollection(&fonts);

    // Documents keep the Windows order whatever the interface language
    const std::wstring hanzi = L"\u9605\u8BFB\u8BBE\u7F6E\uFF0C";  // 阅读设置，
    IDWriteFontFallback* const documentFallback = app.fontFallback;
    const std::wstring documentFont =
        fontsOf(app, fonts.Get(), app.textFormat, hanzi, app.fontFallback);
    check(!documentFont.empty() && documentFont.find(L'|') == std::wstring::npos,
          "the document draws the sample in one CJK face");

    // The CJK languages take their own face; others keep the system fallback
    systemFallback(app, "en");
    interfaceFont(app, fonts.Get(), "zh", hanzi, L"Microsoft YaHei UI");
    const std::wstring shared = L"\u8A2D\u5B9A";  // 設定, in all four faces
    interfaceFont(app, fonts.Get(), "zh-tw", shared, L"Microsoft JhengHei UI");
    interfaceFont(app, fonts.Get(), "ja", shared, L"Yu Gothic UI");
    interfaceFont(app, fonts.Get(), "ko", shared, L"Malgun Gothic");
    systemFallback(app, "de");
    systemFallback(app, "ru");
    check(app.fontFallback == documentFallback &&
              fontsOf(app, fonts.Get(), app.textFormat, hanzi, app.fontFallback) == documentFont,
          "switching the interface language leaves documents alone");

    // Only CJK moves: symbols, emoji and other scripts resolve as before
    pickLanguage(app, languageIndexById("zh"));
    ComPtr<IDWriteTextFormat> plain;
    app.dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.0f * app.contentScale,
        L"en-us", &plain);
    for (const wchar_t* sample : {L"Settings", L"\u270E", L"\u25C8", L"\u2318", L"\u2610",
                                  L"\u25A6", L"\u2605", L"\u2713", L"\U0001F600",
                                  L"\u0639\u0631\u0628\u064A", L"\u0E44\u0E17\u0E22",
                                  L"\u05E2\u05D1\u05E8", L"\u0939\u093F\u0928"}) {
        check(fontsOf(app, fonts.Get(), app.folderBrowserFormat, sample) ==
                  fontsOf(app, fonts.Get(), plain.Get(), sample),
              "interface text outside CJK keeps the system font: " + utf8(sample));
    }

    // The surfaces route their labels through the interface fallback
    check(app.uiFontFallback != nullptr, "a Chinese interface builds its fallback");
    if (app.uiFontFallback && installed(fonts.Get(), L"Microsoft YaHei UI")) {
        auto* recorder = new FallbackRecorder(app.uiFontFallback);
        app.uiFontFallback->Release();
        app.uiFontFallback = recorder;  // same language: kept by the rebuild
        recorder->AddRef();
        updateOverlayFormats(app);
        surfaces(app, *recorder);
        pickLanguage(app, languageIndexById("zh"));
        check(app.uiFontFallback == recorder, "picking the same language keeps the fallback");
        recorder->Release();
    }

    ownFace(app, fonts.Get(), hanzi);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Interface fonts: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

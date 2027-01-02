#ifndef TINTA_APP_H
#define TINTA_APP_H

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dwrite_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <string>
#include <memory>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <chrono>
#include <utility>
#include <optional>
#include <algorithm>
#include <cmath>

#include "markdown.h"
#include "mermaid.h"
#include "keymap.h"
#include "plantuml.h"
#include "plantuml_queue.h"
#include "wordcount.h"

using namespace qmd;

struct EditorRowMetrics;

// Timing helpers
using Clock = std::chrono::high_resolution_clock;
inline int64_t usElapsed(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count();
}

// Timer IDs (TIMER_FILE_WATCH=1 lives in file_utils.h, TIMER_EDITOR_REPARSE=2 in editor.cpp)
#define TIMER_CURSOR_BLINK 3
#define TIMER_NOTIFICATION 4
#define TIMER_ZOOM_APPLY 5
#define TIMER_IMAGE_REFLOW 6
#define TIMER_FOLDER_SEARCH 7
#define TIMER_SELECT_SCROLL 8
#define TIMER_LINK_PEEK 9
#define TIMER_UPDATE_CHECK 10
#define TIMER_SIDE_PANEL_SCROLLBARS 12
#define TIMER_TAB_HOVER_CARD 13
#define TIMER_TOUCH_HOLD 14
#define TIMER_TOUCH_FLING 15
#define TIMER_EDITOR_DRAG_SCROLL 16
#define TIMER_AUTO_SCROLL 17
#define TIMER_TOUCH_SELECTION 18

// Posted to continue an incomplete document layout in time-budgeted chunks
#define WM_APP_LAYOUT_CHUNK (WM_APP + 1)

// Posted by an image download worker thread when a remote image finished
// loading (lParam = AsyncImageResult*, ownership transfers to the handler)
#define WM_APP_IMAGE_READY (WM_APP + 2)

// Posted by the GPU warm-up thread once the D3D driver is initialized: the
// software render target used for the instant first paint is then swapped
// for a hardware one (cheap now that the driver is warm)
#define WM_APP_GPU_READY (WM_APP + 3)

// Posted by the folder-search worker with its scan results
// (lParam = FolderScanMsg*, ownership transfers to the handler)
#define WM_APP_FOLDER_SEARCH (WM_APP + 4)

// Posted by the update-check worker with the latest release tag
// (lParam = std::string* "X.Y.Z", ownership transfers to the handler;
// empty string = the check failed and is retried another day)
#define WM_APP_UPDATE_CHECK (WM_APP + 5)

// Pandoc worker finished; wParam = success (pandoc.cpp)
#define WM_APP_PANDOC_DONE (WM_APP + 6)

// PlantUML render-queue worker finished a render for `key`; the queue's
// completion callback posts this from the worker thread with (WPARAM)key
// (todo 5 wires the handler; no App state is touched here yet)
#define WM_APP_PLANTUML_READY (WM_APP + 7)

// Zotero's picker answered the rail's Cite button (zotero.h): wParam the
// request's number, lParam a zotero::Answer* the handler deletes
#define WM_APP_ZOTERO (WM_APP + 8)

// Startup metrics
struct StartupMetrics {
    int64_t windowInitUs = 0;
    int64_t d2dInitUs = 0;
    int64_t dwriteInitUs = 0;
    int64_t renderTargetUs = 0;
    int64_t fileLoadUs = 0;
    int64_t showWindowUs = 0;
    int64_t consoleInitUs = 0;
    int64_t totalStartupUs = 0;
};

// Syntax highlighting token types
enum class SyntaxTokenType { Plain, Keyword, String, Comment, Number, Function, TypeName, Operator, ControlFlow };

// Diagram colours a CSS theme gives with Mermaid's theme variables, written
// --mermaid-primary-color and so on (docs/css-themes.md). Each is the first
// of its variables the sheet sets; a missing one keeps what Tinta derives
// from the page for that part of a diagram
struct DiagramColors {
    std::optional<D2D1_COLOR_F> nodeFill;       // mainBkg, primaryColor
    std::optional<D2D1_COLOR_F> nodeBorder;     // nodeBorder, primaryBorderColor
    std::optional<D2D1_COLOR_F> nodeText;       // nodeTextColor, primaryTextColor: flowchart labels
    std::optional<D2D1_COLOR_F> text;           // textColor, primaryTextColor
    std::optional<D2D1_COLOR_F> line;           // lineColor
    std::optional<D2D1_COLOR_F> link;           // defaultLinkColor: flowchart edges, else line
    std::optional<D2D1_COLOR_F> secondary;      // secondaryColor: notes, activations, bands
    std::optional<D2D1_COLOR_F> edgeLabel;      // edgeLabelBackground, secondaryColor
    std::optional<D2D1_COLOR_F> clusterFill;    // clusterBkg, tertiaryColor
    std::optional<D2D1_COLOR_F> clusterBorder;  // clusterBorder, tertiaryBorderColor
    std::optional<D2D1_COLOR_F> clusterText;    // titleColor, tertiaryTextColor
    std::optional<D2D1_COLOR_F> background;     // background
    std::optional<D2D1_COLOR_F> series[12];     // pie1..pie12: every chart's series
};

// Theme colors
struct D2DTheme {
    const wchar_t* name;
    const wchar_t* fontFamily;        // Main font
    const wchar_t* headingFontFamily; // Headings; null/empty inherits fontFamily
    const wchar_t* codeFontFamily;    // Monospace font
    bool isDark;
    D2D1_COLOR_F background;
    D2D1_COLOR_F text;
    D2D1_COLOR_F heading;
    D2D1_COLOR_F link;
    D2D1_COLOR_F code;
    D2D1_COLOR_F codeBackground;
    D2D1_COLOR_F blockquoteBorder;
    D2D1_COLOR_F accent;             // For UI elements
    // Syntax highlighting colors
    D2D1_COLOR_F syntaxKeyword;
    D2D1_COLOR_F syntaxString;
    D2D1_COLOR_F syntaxComment;
    D2D1_COLOR_F syntaxNumber;
    D2D1_COLOR_F syntaxFunction;
    D2D1_COLOR_F syntaxType;
    D2D1_COLOR_F syntaxControlFlow;
    // Optional themes.ini override. Missing means inherit code (#197).
    std::optional<D2D1_COLOR_F> inlineCode = std::nullopt;
    // Optional inline-code background (#278): missing inherits
    // codeBackground; "none" is stored as a fully transparent colour
    std::optional<D2D1_COLOR_F> inlineCodeBackground = std::nullopt;
    std::optional<D2D1_COLOR_F> headingColors[6]{};
    std::optional<D2D1_COLOR_F> highlightBackground = std::nullopt;
    std::optional<D2D1_COLOR_F> highlightText = std::nullopt;
    // Optional colours for bold, italic and text that is both (#310);
    // missing keeps the colour around them
    std::optional<D2D1_COLOR_F> boldText = std::nullopt;
    std::optional<D2D1_COLOR_F> italicText = std::nullopt;
    std::optional<D2D1_COLOR_F> boldItalicText = std::nullopt;
    // The selection's hue, drawn as translucent as each view's own; and
    // the horizontal rule's colour, else blockquoteBorder
    std::optional<D2D1_COLOR_F> selection = std::nullopt;
    std::optional<D2D1_COLOR_F> rule = std::nullopt;
    // A CSS theme's caret-color for the editors' caret; else the text's
    std::optional<D2D1_COLOR_F> caret = std::nullopt;
    // Type sizes a CSS theme sets (docs/specs/theming.md), in pixels at
    // 100%; 0 keeps Tinta's (body 16, code 14, headings 32/26/22/18/16/14,
    // bold, line height 1.7 times the size)
    float bodySize = 0, codeSize = 0, lineHeight = 0;
    float headingSize[6] = {};
    int headingWeight[6] = {};
    bool headingItalic[6] = {};
    // 1: the built-in themes' design, their type sizes and rules. A theme
    // made in Settings takes it from the theme it was made from and keeps
    // it as design=1 in its themes.ini section, whose CSS file then starts
    // from a built-in theme's rules; 0 is the look every section had up to
    // 4.0.3, which a section without the key keeps
    int design = 0;
    // The file a CSS theme came from, for following its changes; else empty
    const wchar_t* sourcePath = nullptr;
    // The window around the page as a CSS theme sets it with --ui-* on
    // :root (docs/specs/theming.md, phase 3): the tab strip and caption,
    // the chrome's text and accent, panels, menus, popups and cards, and
    // their edges. A missing one keeps what the page gives that part
    std::optional<D2D1_COLOR_F> uiBackground, uiText, uiAccent, uiPanel, uiBorder;
    DiagramColors mermaid;
};

// What a theme's type sizes are, as text: text formats are rebuilt when it
// changes, as they are for a change of face
inline std::string themeTypeKey(const D2DTheme& theme) {
    std::string key = std::to_string(theme.bodySize) + "/" + std::to_string(theme.codeSize);
    for (int i = 0; i < 6; i++) {
        key += "/" + std::to_string(theme.headingSize[i]) + ":" + std::to_string(theme.headingWeight[i]) +
               (theme.headingItalic[i] ? "i" : "");
    }
    return key;
}

// The body's line height as a multiple of the type size
inline float themeLineHeight(const D2DTheme& theme) {
    return theme.lineHeight > 0 ? theme.lineHeight : 1.7f;
}

inline D2D1_COLOR_F themeInlineCodeColor(const D2DTheme& theme) {
    return theme.inlineCode.value_or(theme.code);
}

// The box behind inline code; alpha 0 means the theme asked for none
inline D2D1_COLOR_F themeInlineCodeBackground(const D2DTheme& theme) {
    return theme.inlineCodeBackground.value_or(theme.codeBackground);
}

inline D2D1_COLOR_F themeHeadingColor(const D2DTheme& theme, int level) {
    return level >= 1 && level <= 6 ? theme.headingColors[level - 1].value_or(theme.heading) : theme.heading;
}
inline D2D1_COLOR_F themeHighlightBackground(const D2DTheme& theme) {
    return theme.highlightBackground.value_or(theme.isDark
        ? D2D1::ColorF(0.98f, 0.80f, 0.25f, 0.28f)
        : D2D1::ColorF(1.00f, 0.88f, 0.20f, 0.45f));
}
// The colour of bold and/or italic text, if the theme sets one. Text that
// is both takes bolditalic=, else bold=, else italic=
inline std::optional<D2D1_COLOR_F> themeEmphasisColor(const D2DTheme& theme, bool bold, bool italic) {
    if (bold && italic) {
        if (theme.boldItalicText) return theme.boldItalicText;
        return theme.boldText ? theme.boldText : theme.italicText;
    }
    return bold ? theme.boldText : italic ? theme.italicText : std::nullopt;
}
// A link already opened (App::visitedLinks): its colour taken part of the
// way to the text's, so it reads as followed on a light page and on a dark
// one, and keeps the place and width of the link it was
inline D2D1_COLOR_F themeVisitedLinkColor(const D2DTheme& theme, D2D1_COLOR_F link) {
    constexpr float toText = 0.45f;
    return D2D1::ColorF(link.r + (theme.text.r - link.r) * toText, link.g + (theme.text.g - link.g) * toText,
                        link.b + (theme.text.b - link.b) * toText, link.a);
}
inline D2D1_COLOR_F themeRuleColor(const D2DTheme& theme) {
    return theme.rule.value_or(theme.blockquoteBorder);
}
// A view's selection fill: the theme's selection= at the view's own
// strength, or the view's own colour
inline D2D1_COLOR_F themeSelectionColor(const D2DTheme& theme, D2D1_COLOR_F own) {
    if (!theme.selection) return own;
    D2D1_COLOR_F color = *theme.selection;
    color.a = own.a;
    return color;
}

// The chrome's colours (--ui-*): the theme's where it sets them, else the
// page's, so a theme without them draws its window as before. Out of line
// (themes.cpp): the chrome calls them in a few hundred places
D2D1_COLOR_F themeUiText(const D2DTheme& theme);
D2D1_COLOR_F themeUiAccent(const D2DTheme& theme);
// Strong chrome text (a panel's title, the row in use): --ui-text, else
// the page's heading colour
D2D1_COLOR_F themeUiHeading(const D2DTheme& theme);
// A panel, menu, popup or card's fill: --ui-panel at the surface's own
// opacity (its fade and translucency), else the surface's own colour
D2D1_COLOR_F themeUiPanel(const D2DTheme& theme, D2D1_COLOR_F own);
// Their edges and dividers: --ui-border as it is, faded in with the
// surface, else the surface's own
D2D1_COLOR_F themeUiBorder(const D2DTheme& theme, D2D1_COLOR_F own, float fade = 1.0f);
// Whether a colour reads as dark, as the CSS compiler decides a page is
bool themeColorIsDark(const D2D1_COLOR_F& c);
// Whether the chrome's panels are dark: --ui-panel's when the theme sets
// it, else the page's
bool themeUiDark(const D2DTheme& theme);

// Helper to create color from hex
inline D2D1_COLOR_F hexColor(uint32_t hex, float alpha = 1.0f) {
    return D2D1::ColorF(
        ((hex >> 16) & 0xFF) / 255.0f,
        ((hex >> 8) & 0xFF) / 255.0f,
        (hex & 0xFF) / 255.0f,
        alpha
    );
}

// Forward declare App for dpi() helper
struct InlineLayoutCache;
struct App;
// A sheet open in a tab (sheet_ui.h)
struct SheetDoc;

// DPI scaling helper for UI chrome elements.
// Scales by contentScale only (not zoomFactor) so UI chrome tracks monitor DPI.
inline float dpi(const App& app, float value);

// The built-in themes (themes.cpp). Each is a CSS file under
// resources/themes, read into the theme Tinta draws with when it is first
// asked for. THEMES[i] reads as the table they were once written in did
const D2DTheme& builtinTheme(int index);
struct BuiltinThemes {
    const D2DTheme& operator[](int index) const { return builtinTheme(index); }
};
inline constexpr BuiltinThemes THEMES{};
extern const int THEME_COUNT;

// Dynamic theme registry (#82): the built-ins plus user themes loaded from
// %APPDATA%\Tinta\themes.ini. Custom themes own their strings and live at
// stable addresses for the app lifetime, so D2DTheme's const wchar_t*
// members stay valid. Indices: [0, THEME_COUNT) built-in, then customs.
struct CustomTheme {
    std::wstring name, fontFamily, headingFontFamily, codeFontFamily;
    std::wstring sourcePath;  // a CSS theme's sheet
    D2DTheme theme;
};
int themeCount();
const D2DTheme& themeAt(int index);  // out-of-range clamps to theme 0
// A theme as what a new one is made from in the theme editor: its copy,
// without the hairline colour when that is only the design's own
D2DTheme themeAsBase(int index);
// Where the theme of that name (UTF-8) stands now: at `index` when it is
// still there, else wherever it moved; -1 when no theme has the name. With
// no name, `index` as it is
int themeIndexNamed(const std::string& name, int index);
// Whether a saved choice (a name, and the index it had) is certainly one of
// the built-in themes, which startup asks before the user's themes are
// loaded: an index past the built-in ones is a theme of the user's, and
// that one may carry a built-in theme's name ("Midnight.css" in the themes
// folder), so only loading the themes can tell which was meant
bool themeChoiceIsBuiltin(const std::string& name, int index);
std::string themeNameAt(int index);  // UTF-8; empty out of range

// The face headings render with: headingfont= when the theme sets one,
// else the theme's main font - so font= means the whole document (#155)
inline const wchar_t* themeHeadingFont(const D2DTheme& t) {
    return (t.headingFontFamily && t.headingFontFamily[0])
               ? t.headingFontFamily
               : t.fontFamily;
}
void loadCustomThemes();
// themes.ini was written by something else, a hand edit, since it was last
// read or written here (#310)
bool customThemesChangedOnDisk();
// What a new themes.ini starts with: a commented example naming every
// key, headingfont= and codefont= included (#256)
const char* themesIniTemplate();
// Adds or replaces (by name) a user theme and rewrites themes.ini.
// Returns the theme's registry index, or -1 on failure.
int saveCustomTheme(const D2DTheme& t, const std::wstring& name,
                    const std::wstring& fontFamily,
                    const std::wstring& codeFontFamily,
                    const std::wstring& headingFontFamily = L"");

// CSS themes (docs/specs/theming.md): <config>\themes\*.css, registered
// after the themes.ini ones, each named by its file. One that follows
// Windows (color-scheme: light dark) is drawn as Windows is set
void themesSetSystemDark(bool dark);
bool themeFollowsSystem(int index);
// The sheet a CSS theme came from, else empty. A themes.ini section has
// a CSS file too (themes.cpp), written from it and followed by it; that
// file is the theme's source only once somebody changed it by hand
std::wstring themeSourcePath(int index);
// Off, themes.ini sections are drawn without a sheet, as when their
// files cannot be written. For tests of that drawing
bool& themesIniBecomesCss();
// Reads a CSS theme again when its file, or one it imports, changed;
// true when it did, and the theme is to be applied again
bool themeReloadIfChanged(int index);
// What its sheet holds that Tinta cannot use, a line each ("Ink.css,
// line 14: `display` has no effect..."); empty for other themes
std::vector<std::wstring> themeProblems(int index);
// The sheet as CSS, its imports inlined, for the HTML export; else empty
std::string themeSheetCss(int index);
// The sheet itself, which layout asks for each element's style
// (page_style.h); null for themes that are not CSS
namespace css { struct Sheet; }
std::shared_ptr<const css::Sheet> themeSheet(int index);
namespace page { struct State; }
struct InspectorCard;

// Persistent settings
enum class SidePanel { None, Contents, Browser };
// The side panels' scrolling lists (#287): the Contents outline, the file
// browser, the search results
enum class PanelList { None, Contents, Browser, Search };
// What a finger drives (#286): the page (the reader or the docked
// preview), the editor's text, or a side panel's list
enum class TouchTarget {
    None, Document, Editor, List, Sheet, Help, Lightbox, Settings, Properties, Themes, Fonts, Colors
};

// The view a Markdown file opens in (#322): the reading view, or the
// editor on the page (Live) or on its source
enum OpenMode { OPEN_READING = 0, OPEN_LIVE = 1, OPEN_SOURCE = 2 };

struct Settings {
    int themeIndex = 5;          // Default to Midnight
    float zoomFactor = 1.0f;
    int windowX = CW_USEDEFAULT;
    int windowY = CW_USEDEFAULT;
    int windowWidth = 1024;
    int windowHeight = 768;
    bool windowMaximized = false;
    // The title bar's pin, kept from the last time it was pressed: a window
    // opens on top when it was left so (#312)
    bool alwaysOnTop = false;
    bool hasAskedFileAssociation = false;
    bool editorShowPreview = true;
    bool editorWordWrap = false;
    // Edit sessions that showed the new-user hints (#245): the first few
    // teach Esc and the Read button, later sessions stay quiet
    int editHintsShown = 0;
    // Auto theme: follow the Windows light/dark preference with a preferred
    // theme for each mode
    bool followSystemTheme = false;
    int lightThemeIndex = 0;   // Paper
    int darkThemeIndex = 5;    // Midnight
    // The three themes by name as well (UTF-8): the list changes when a
    // theme is added or taken away, and a place in it then means another
    // theme. Empty in a settings.ini written before names were kept
    std::string themeName, lightThemeName, darkThemeName;
    // Search results panel (#246): other open tabs and sibling markdown
    // files join the current document's matches
    bool folderSearchEnabled = true;
    bool tabSearchEnabled = true;
    bool searchNamesOnly = false;  // results panel only (#349)
    // B opens the folder browser with the path box focused (#81)
    bool browserFocusPath = false;
    // Plain file launches join the existing window as a new tab (Win11
    // Notepad model); off restores one window per document
    bool openInTabs = true;
    bool keepDeletedTabs = false; // retain viewer source in RAM until close
    // Bottom-right info and success messages (#273); warnings, errors and
    // messages that ask something always show
    bool showNotifications = true;
    // Whether a launch brings the last session's tabs back (#323). Off,
    // only the pinned ones are kept and come back
    bool reopenTabs = true;
    // Last session's open tabs, restored on the next plain launch
    std::vector<std::string> sessionTabs;
    int sessionActive = 0;
    // Which of them were pinned, first in the row again (#312)
    std::vector<std::string> sessionPinned;
    // Reading positions: most-recent-first, capped (#77). zoom = 0 means
    // "no per-document zoom": the document keeps the current zoom.
    struct ReadingPosition { std::string path; float scrollY; float zoom = 0.0f; };
    std::vector<ReadingPosition> readingPositions;
    // [Keys] overrides from settings.ini: action name -> key name (#77)
    std::vector<std::pair<std::string, std::string>> keyOverrides;
    // Shortcut profile: "windows" (default), "vim", or "custom" ([Keys])
    std::string keyProfile = "windows";
    // Reading column as a percentage of the window width (#82): 100 = full.
    // Windowed and fullscreen (zen) modes keep separate preferences.
    int readingWidthPct = 100;
    int zenWidthPct = 60;
    bool readerLines = false;
    bool verticalTabs = false;
    // Separator line under level 1 and 2 headings (#154): off renders
    // the heading text alone
    bool headingRules = true;
    // Long lines in code blocks wrap at the block's edge (#324): off, the
    // block grows as wide as its longest line and the page scrolls sideways
    bool wrapCode = true;
    bool strictLineBreaks = true;  // join soft breaks in prose (#351)
    bool escapeToExit = true;      // only the final Escape in reading view (#348)
    bool middleClickScroll = true;  // a middle click scrolls the view towards the pointer (#331)
    // Folding sections in the reading view (#316): the arrows beside
    // headings, and whether documents open with every section folded
    bool foldSections = true;
    bool foldOnOpen = false;
    // The view a Markdown file opens in (#322), an OpenMode
    int openMode = 0;
    // Table of contents panel side: false = right (default), true = left
    bool tocOnLeft = false;
    // Pinned side panels (#156): a pinned panel stops dismissing on
    // document clicks and hands the keyboard back to the document
    bool tocPinned = false;
    bool browserPinned = false;
    float tocWidth = 280.0f;      // preferred logical pixels, independent of zoom
    float browserWidth = 300.0f;
    // UI language id ("auto" follows the Windows display language; else a
    // registry id like "en"/"zh"/"de" — see i18n.h). Persisted as a string
    // because languages.ini languages have no stable numeric index.
    // Credit: multilingual groundwork by wxh-777 (PR #84).
    std::string language = "auto";
    // Update check: portable builds ask GitHub for the latest release at
    // most once a day (Store installs update through the Store and never
    // check). dismissedUpdate remembers a version the user closed away.
    bool checkUpdates = true;
    std::string lastUpdateCheck;   // YYYY-MM-DD of the last completed check
    std::string dismissedUpdate;   // "X.Y.Z" the user dismissed
    // Recently opened files for the start page: most-recent-first,
    // capped at 10. when = FILETIME ticks of the last open.
    struct RecentFile { unsigned long long when = 0; std::string path; };
    std::vector<RecentFile> recentFiles;
    // Editor markdown assists (list continuation, Tab indent, Ctrl+B/I)
    // master switch
    bool editorAssists = true;
    // Markdown in the source editor in colour (#268, source_style.h)
    bool editorHighlight = true;
    // Live: the page typed in where it reads, instead of the source beside
    // its preview (docs/live-editor.md)
    bool editorLive = false;
    // Word and character count beside the editor's Read button (#240)
    bool showWordCount = true;
    // Closing a window with unsaved edits skips the dialog and leaves them
    // as drafts, offered back on the next launch (#252)
    bool closeKeepsDrafts = false;
    // What the date and time's key writes while editing (#378, timestamp.h)
    std::string timestampFormat = "yyyy-MM-dd HH:mm";
    // Page margins on every side when printing and exporting PDF, in mm
    // (#257): the preview offers 12.7, 19.05 (0.75 in) and 25.4
    float printMarginMm = 19.05f;
    fm::Settings frontmatter;
    // User-chosen pandoc executable ("" = auto-detect)
    std::string pandocPath;
    // User-chosen PlantUML tool: plantuml.exe or plantuml.jar ("" = PATH)
    std::string plantumlPath;
    // A math face to set equations in, for one with a MATH table such as
    // Latin Modern Math (#314); "" or one not installed: Cambria Math
    std::string mathFont;
    // A face a document's Chinese, Japanese and Korean letters fall back
    // to before Tinta's own (#314); "": Microsoft YaHei UI and the others
    std::string cjkFont;
    // An installed face for the interface's own text: tabs, menus, panels,
    // Settings and the start page (#343); "": Segoe UI
    std::string uiFont;
};

// Application state
struct App {
    struct SkipDefaultTheme {};
    App() = default;
    explicit App(SkipDefaultTheme) : theme{} {}

    // Win32
    HWND hwnd = nullptr;
    int width = 1024;
    int height = 768;
    bool running = true;

    // Direct2D
    ID2D1Factory* d2dFactory = nullptr;
    ID2D1HwndRenderTarget* renderTarget = nullptr;
    // The first render target is software: it creates in ~20 ms while a
    // hardware one pays ~200 ms of D3D device + GPU driver initialization.
    // The warm-up thread flips this and the target is recreated on
    // WM_APP_GPU_READY, after the first frame is already on screen.
    bool useHardwareRT = false;
    // The colour last given to the window's border (applyWindowChrome)
    COLORREF windowBorder = 0;
    // The monitor the target's text is smoothed for, and that monitor's
    // gamma, contrast and subpixel order (followMonitorText, d2d_init.h)
    HMONITOR textMonitor = nullptr;
    float textGamma = 0.0f;
    float textContrast = 0.0f;
    int textPixelGeometry = -1;

    // Cached dashed stroke for mermaid edges (factory object: created once,
    // survives render-target recreation)
    ID2D1StrokeStyle* dashedStrokeStyle = nullptr;

    // Editor paint-path line layouts, keyed by line start offset. Cleared on
    // any text/format/width/wrap change; between changes the 500 ms cursor
    // blink and idle repaints stop reshaping every visible line.
    struct EditorCachedLayout {
        IDWriteTextLayout* layout = nullptr;
        size_t len = 0;
        unsigned long long lastUsed = 0;
    };
    std::unordered_map<size_t, EditorCachedLayout> editorLineLayoutCache;
    unsigned long long editorLayoutUseClock = 0;
    static constexpr size_t EDITOR_LAYOUT_CACHE_MAX = 256;
    void clearEditorLineLayoutCache() {
        for (auto& [start, entry] : editorLineLayoutCache) {
            if (entry.layout) entry.layout->Release();
        }
        editorLineLayoutCache.clear();
        editorLayoutUseClock = 0;
    }
    ID2D1SolidColorBrush* brush = nullptr;
    ID2D1DeviceContext* deviceContext = nullptr;  // For color emoji rendering

    // WIC (Windows Imaging Component) for image loading (initialized lazily)
    bool comInitialized = false;
    IWICImagingFactory* wicFactory = nullptr;
    // Cached system font collection (avoids repeated GetSystemFontCollection calls)
    IDWriteFontCollection* systemFontCollection = nullptr;
    // When true during startup, initD2D initializes only DirectWrite and defers
    // D2D1CreateFactory (and delay-loaded d2d1.dll) until ensureD2D() is needed.
    bool deferD2DInit = false;
    // DirectWrite-to-GDI DIB Frame-1 renderer state (active from first paint
    // until GPU handoff or first D2D-only feature; released on shutdown).
    bool gdiFrame1Active = false;
    std::shared_ptr<void> gdiFrame1State;
    // When true during startup, updateOverlayFormats builds only folderBrowserFormat
    // eagerly and defers the remaining overlay/editor formats to ensureSecondaryFormats().
    bool deferSecondaryFormats = false;
    // Cached start-page text formats (released in releaseOverlayFormats)
    struct StartPageFormatEntry {
        float sizeDip = 0.0f;
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
        bool wrap = false;
        bool ellipsis = false;
        IDWriteTextFormat* format = nullptr;
    };
    std::vector<StartPageFormatEntry> startPageFormats;

    // Image cache
    struct ImageEntry {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        int width = 0;
        int height = 0;
        bool failed = false;
        bool pending = false;  // remote image download in flight
        bool blocked = false;  // on another computer's share, left unopened
        size_t bytes = 0;      // estimated decoded bitmap memory
        unsigned long long lastUsed = 0;
        unsigned pass = 0;     // the layout pass that last asked for it; 0 for none
    };
    std::unordered_map<std::string, ImageEntry> imageCache;
    size_t imageCacheBytes = 0;
    unsigned long long imageCacheUseClock = 0;
    // The layout pass in progress and the last one finished, by number. An
    // image either of them asked for is one the page shows: it stays in the
    // cache whatever the budget. A document with more images than the cache
    // holds had each one put out by the next, on every pass: its files
    // decoded again at every resize, its downloads fetched again without end
    unsigned imagePass = 0, imagePassShown = 0;
    bool imagePassActive = false;
    static constexpr size_t IMAGE_CACHE_BUDGET = 64ull * 1024ull * 1024ull;
    static constexpr size_t IMAGE_CACHE_MAX_ENTRIES = 256;

    void touchImageCacheEntry(ImageEntry& entry) {
        entry.lastUsed = ++imageCacheUseClock;
        if (imagePassActive) entry.pass = imagePass;
    }
    bool imageOnPage(const ImageEntry& entry) const {
        return entry.pass != 0 && (entry.pass == imagePassShown || (imagePassActive && entry.pass == imagePass));
    }

    void storeImageCacheEntry(const std::string& key, ImageEntry entry) {
        const auto pixels = entry.bitmap ? entry.bitmap->GetPixelSize() : D2D1_SIZE_U{};
        entry.bytes = static_cast<size_t>(pixels.width) * pixels.height * 4;
        touchImageCacheEntry(entry);

        auto it = imageCache.find(key);
        if (it != imageCache.end()) {
            imageCacheBytes -= it->second.bytes;
            it->second = std::move(entry);
            imageCacheBytes += it->second.bytes;
        } else {
            auto result = imageCache.emplace(key, std::move(entry));
            imageCacheBytes += result.first->second.bytes;
        }

        // Keep the just-stored key alive: layout may immediately use the
        // returned entry even when a single oversized image exceeds the cap.
        while (imageCache.size() > IMAGE_CACHE_MAX_ENTRIES ||
               imageCacheBytes > IMAGE_CACHE_BUDGET) {
            auto victim = imageCache.end();
            for (auto candidate = imageCache.begin(); candidate != imageCache.end(); ++candidate) {
                if (candidate->first == key || candidate->second.pending) continue;
                if (imageOnPage(candidate->second)) continue;
                if (victim == imageCache.end() ||
                    candidate->second.lastUsed < victim->second.lastUsed) {
                    victim = candidate;
                }
            }
            if (victim == imageCache.end()) break;
            imageCacheBytes -= victim->second.bytes;
            imageCache.erase(victim);
        }
    }

    // Layout bitmaps (document coordinates)
    struct LayoutBitmap {
        // Layout owns a reference independently of the LRU cache (#220).
        // Copies, measurement rollback and relayout all release via RAII.
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
        D2D1_RECT_F destRect{};
        float opacity = 1.0f;  // a CSS theme's img { opacity }
    };
    std::vector<LayoutBitmap> layoutBitmaps;

    // Image lightbox: clicking an inline image views it full size over a
    // dimmed backdrop; wheel zooms, drag pans, Esc or a click closes
    bool showLightbox = false;
    ID2D1Bitmap* lightboxBitmap = nullptr;  // AddRef'd while open
    float lightboxZoom = 1.0f;              // multiplier over fit-to-view
    float lightboxPanX = 0.0f;
    float lightboxPanY = 0.0f;
    bool lightboxDragging = false;
    int lightboxDragStartX = 0;
    int lightboxDragStartY = 0;
    float lightboxDragPanX = 0.0f;
    float lightboxDragPanY = 0.0f;
    bool lightboxDragMoved = false;
    int lightboxHudHover = 0;  // the zoom bar's button under the pointer (lightboxHudHitTest)

    // DirectWrite
    IDWriteFactory* dwriteFactory = nullptr;
    IDWriteFontFallback* fontFallback = nullptr;  // For emoji font fallback
    // Interface text in a Chinese, Japanese or Korean interface: that
    // language's fonts first (#254). Null for other languages, which keep
    // the system fallback; uiFontFallbackOrder is the order it was built for
    IDWriteFontFallback* uiFontFallback = nullptr;
    int uiFontFallbackOrder = -1;
    IDWriteTextAnalyzer* textAnalyzer = nullptr;  // UAX#14 line-break analysis
    IDWriteTextFormat* textFormat = nullptr;
    IDWriteTextFormat* supSubFormat = nullptr;  // document font for ^sup^/~sub~
    // Latin-text baseline of each document format, for lining up code and
    // fallback-font runs (#259); emptied whenever the formats are rebuilt
    std::vector<std::pair<IDWriteTextFormat*, float>> formatBaselines;
    IDWriteTextFormat* headingFormat = nullptr;
    IDWriteTextFormat* codeFormat = nullptr;
    IDWriteTextFormat* boldFormat = nullptr;
    IDWriteTextFormat* italicFormat = nullptr;
    // Nested inline spans: **bold *italic***, **`code`**, *`code`*
    IDWriteTextFormat* boldItalicFormat = nullptr;
    IDWriteTextFormat* codeBoldFormat = nullptr;
    IDWriteTextFormat* codeItalicFormat = nullptr;
    IDWriteTextFormat* codeBoldItalicFormat = nullptr;
    IDWriteTextFormat* headingFormats[6] = {};
    // *Emphasis* inside a heading keeps the heading's size and face
    IDWriteTextFormat* headingItalicFormats[6] = {};
    // Superscripts and subscripts in a heading, in proportion to it
    IDWriteTextFormat* headingScriptFormats[6] = {};
    // The faces the document formats above were built from. A theme switch
    // compares with these, not with app.theme: saving the theme in use from
    // the theme editor rewrites the strings app.theme points into (#265)
    std::wstring formatsFontFamily, formatsCodeFontFamily, formatsHeadingFontFamily;
    std::string formatsTypeKey;  // and the type sizes (themeTypeKey)
    std::wstring themeProblemsShown;  // the CSS theme's problems last reported
    // The active document's bibliographies and style file as last seen
    // (docs/specs/scholar.md): a change formats its citations again
    std::map<std::wstring, FILETIME> scholarFileTimes;
    int themeProblemsIndex = -1;      // and the theme they were for

    // Overlay text formats (cached)
    IDWriteTextFormat* searchTextFormat = nullptr;
    IDWriteTextFormat* themeTitleFormat = nullptr;
    IDWriteTextFormat* themeHeaderFormat = nullptr;

    struct ThemePreviewFormats {
        IDWriteTextFormat* name = nullptr;
        IDWriteTextFormat* preview = nullptr;
        IDWriteTextFormat* code = nullptr;
    };
    std::vector<ThemePreviewFormats> themePreviewFormats;

    // OpenType typography
    IDWriteTypography* bodyTypography = nullptr;
    IDWriteTypography* codeTypography = nullptr;
    // A CSS theme's styles as layout reads them, element by element, with
    // the text formats made for them (page_style.h)
    std::shared_ptr<page::State> pageState;
    // The CSS inspector's card (inspector.h)
    std::shared_ptr<InspectorCard> inspector;
    // A folder's own sheet (docs/specs/theming.md): the tinta.css styling
    // the document, empty when none does; the documents it is turned off
    // for, by path; and the page's background when a sheet sets the body's
    std::wstring folderSheetPath;
    FILETIME folderSheetTime{};  // as the file timer last saw it
    std::vector<std::string> folderSheetOff;
    std::optional<D2D1_COLOR_F> pageBackground;

    // Folder browser text format
    IDWriteTextFormat* folderBrowserFormat = nullptr;

    // TOC text formats
    IDWriteTextFormat* tocFormat = nullptr;
    IDWriteTextFormat* tocFormatBold = nullptr;

    // Signal chips: subtitles, badges, and the tiny PINNED/HELD labels
    IDWriteTextFormat* signalSmallFormat = nullptr;

    // Stats overlay: UI chrome, so it must not follow the document zoom
    IDWriteTextFormat* statsFormat = nullptr;

    // Markdown
    MarkdownParser parser;
    ElementPtr root;
    std::string currentFile;
    bool focusMermaidOnNextLayout = false;
    size_t parseTimeUs = 0;
    float contentHeight = 0;
    float contentWidth = 0;

    // State
    float scrollY = 0;
    float scrollX = 0;
    float targetScrollY = 0;
    float targetScrollX = 0;
    float contentScale = 1.0f;  // DPI scale
    float zoomFactor = 1.0f;    // User zoom (Ctrl+scroll)
    float appliedZoomFactor = 1.0f;  // zoomFactor last baked into text formats
    bool zoomApplyPending = false;   // TIMER_ZOOM_APPLY armed to coalesce zoom ticks
    bool darkMode = true;
    bool showStats = false;
    // Zen mode: borderless fullscreen with a centered reading column (F11)
    bool zenMode = false;
    WINDOWPLACEMENT zenRestorePlacement{};
    bool followSystemTheme = false;
    int lightThemeIndex = 0;
    int darkThemeIndex = 5;
    int currentThemeIndex = 5;  // Default to "Midnight" (first dark theme)
    D2DTheme theme = THEMES[5];

    // Theme chooser overlay (design t12): hit rects rebuilt each paint;
    // ids >= 0 pick a theme, -1 follow toggle, -2 close, -3 edit theme.
    // Hovering a card live-previews it; themeChooserPreviewBase remembers
    // the committed theme to restore on leave/close (-1 = not previewing).
    bool showThemeChooser = false;
    bool quickThemeMenu = false;  // Compact chooser anchored to the title strip
    int hoveredThemeIndex = -1;
    float themeChooserAnimation = 0.0f;  // 0 to 1 for fade in
    std::vector<std::pair<D2D1_RECT_F, int>> themeChooserHits;
    D2D1_RECT_F themeChooserPanel{};
    // More themes than the dialog has room for scroll in it (the wheel)
    float themeChooserScroll = 0.0f;
    float themeChooserScrollMax = 0.0f;
    D2D1_RECT_F themeChooserViewport{};
    int themeChooserPreviewBase = -1;

    // One step of the editor's undo history (undoStack, redoStack)
    struct EditAction {
        enum Type { Insert, Delete, Replace };
        Type type;
        size_t position;
        std::wstring text;
        size_t cursorBefore, cursorAfter;
        std::wstring replacement; // atomic automatic metadata change
        // Actions sharing a nonzero group undo and redo as one step: an
        // edit at several carets, a line move (#251)
        unsigned group = 0;
    };

    // --- Tabbed interface (Win11 Notepad-style tabs in the title bar) ---
    // Keep the last readable source too: temporary files can disappear
    // while their tabs are still open. nullopt differs from an empty file.
    // View-mode scroll positions ride the existing reading-position memory.
    struct DocTab {
        int id = 0;                // stable identity across reorders/closes
        std::string path;          // empty = untitled quick note buffer
        std::wstring title;        // display name (file name / Untitled)
        bool editMode = false;     // switched away while editing
        bool editorDirty = false;
        bool fileMissing = false;  // deleted/renamed on disk (red-grey dot)
        std::optional<std::string> viewerSource;
        FILETIME lastWrite{};      // for external-change conflicts (dirty tabs)
        FILETIME failedActivationWrite{};  // don't repeat the same failed reload every timer tick
        // Pinned (#312): first in the row, narrow, spared by Close others
        // and the left and right sweeps, and back with the session
        bool pinned = false;
        // Not shown yet since it was opened: its first showing puts it in
        // the view Markdown files open in (#322)
        bool openModePending = false;
        std::wstring editorText;   // parked edit buffer (editMode only)
        std::vector<EditAction> undoStack, redoStack;  // and its history (#388)
        bool editorBom = false;    // its file starts with a byte order mark
        float editorScrollY = 0.0f;
        size_t editorCursor = 0;
        bool wordWrap = true;
        std::unordered_set<std::string> tocCollapsed;
    };
    std::vector<DocTab> tabs;
    int activeTab = 0;
    int verticalFirst = 0, verticalShownId = -1;
    bool showTabSwitcher = false;      // chevron dropdown (open-files list)
    // Ctrl+G's go-to-line prompt (#276): open, and the digits typed so far
    bool gotoLineOpen = false;
    std::wstring gotoLineInput;
    // The rail's Cite button (docs/citations.md): the request Zotero's
    // picker is answering, while it is, and the tab (its id) that asked
    unsigned citeRequest = 0;
    bool citeWaiting = false;
    int citeTab = -1;
    // The wheel over the tab strip steps through tabs (#272): notches of a
    // high-resolution wheel or touchpad add up here, and a pause resets
    float tabWheelAccum = 0.0f;
    std::chrono::steady_clock::time_point tabWheelLast{};
    int tabSwitcherHover = -1;
    int tabSwitcherFirst = 0;
    int tabSwitcherWheel = 0;
    int hoveredTab = -1;               // strip hover for close-button reveal
    // Tab hover card (#246): a resting pointer shows the tab's full name
    // and folder below the strip; a click, key or wheel turn puts it away
    int tabHoverCardTab = -1;          // tab whose card is up
    int tabHoverCardPending = -1;      // tab the dwell timer waits on
    int tabHoverCardQuiet = -1;        // dismissed over this tab: wait for a move
    ULONGLONG tabHoverCardHiddenAt = 0;  // neighbours of a closed card come quickly
    D2D1_RECT_F tabHoverCardRect{};    // client coords, zero while hidden
    int captionButtonHover = 0;        // 0 none, 1 min, 2 max, 3 close
    int captionButtonPressed = 0;
    bool tabNewTabIntent = false;      // Ctrl+T: next browser pick -> new tab

    // Caption button hit rects (client coords), refreshed by renderTabStrip
    D2D1_RECT_F tabStripRects[3] = {};  // min, max, close
    struct TabHit {
        D2D1_RECT_F rect{};
        int index = -1;    // tab index; -2 = plus, -3 = chevron, -4 = pin, -5 = themes, -6 = files
        D2D1_RECT_F closeRect{};
        bool hasClose = false;
        // The lone title accepts right-clicks while remaining draggable.
        D2D1_RECT_F contextRect{};
        D2D1_RECT_F labelRect{};  // room the title had (zero: none drawn)
    };
    std::vector<TabHit> tabHits;       // refreshed by renderTabStrip
    // Pin button in the title bar: keeps this window above every other,
    // and is remembered for the next window when pressed (#312)
    bool alwaysOnTop = false;

    // Update-available chip (bottom right): non-blocking, once per
    // session, absent entirely for Store installs
    bool updatesManagedByStore = false;
    bool updateCheckEnabled = true;
    bool updateCheckRunning = false;
    bool updateAvailable = false;
    bool updateDismissed = false;   // this session
    std::string updateVersion;      // "X.Y.Z" offered by the chip
    std::string updateLastCheck;    // mirrors Settings on save
    std::string updateDismissedVersion;
    D2D1_RECT_F updateChipRect{};   // screen coords, zero while hidden
    D2D1_RECT_F updateCloseRect{};
    // Draft recovery: crash leftovers found at startup, offered via a chip
    std::vector<std::wstring> recoveredDrafts;
    D2D1_RECT_F draftChipRect{};    // screen coords, zero while hidden
    D2D1_RECT_F draftCloseRect{};
    std::vector<std::pair<D2D1_RECT_F, int>> tabSwitcherHits;
    // Closing a dirty tab routes through the unsaved-changes dialog; the
    // close completes from confirmExitAction once the user decides
    int pendingTabClose = -1;
    // Window close with dirty buffers: resolve them one dialog at a time,
    // then let the close proceed (Keep editing cancels it)
    bool pendingWindowClose = false;
    // Tab dragging: press arms a potential drag, moving past the threshold
    // starts reordering, leaving the strip vertically detaches the tab
    // into its own window
    int tabDragIndex = -1;       // pressed/dragged tab slot
    int tabFirstVisible = 0;    // retained overflow viewport; active tab stays visible
    bool tabDragging = false;    // threshold crossed
    float tabDragOffsetX = 0.0f; // grab point within the tab
    int tabDragStartX = 0;
    int tabDragStartY = 0;
    // Pulled clear of the strip: the tab floats as a ghost card until
    // release decides (drop into another window / new window / snap back)
    bool tabDragDetached = false;
    HWND tabGhostWnd = nullptr;
    // A native move/size loop is in progress; the starting rect tells a
    // pure move (a possible strip drop) apart from a resize on exit
    bool windowMoveTracking = false;
    RECT windowMoveStartRect = {};
    // Right-click tab context menu (NPP-style close operations)
    bool showTabMenu = false;
    int tabMenuIndex = -1;          // tab the menu targets
    int tabMenuHover = -1;
    float tabMenuX = 0.0f;
    float tabMenuY = 0.0f;
    float tabMenuW = 0.0f;          // measured as it opens: the widest label
                                    // with its shortcut, in any language
    float tabMenuAnimation = 0.0f;
    // Bulk close (others / left / right) survives the per-tab
    // unsaved-changes dialogs by re-finding the kept tab by id
    int tabBulkCloseMode = 0;       // 0 none, 1 others, 2 left, 3 right
    int tabBulkKeepId = 0;
    int tabIdCounter = 0;           // DocTab.id source
    // Closed tabs for Ctrl+Shift+T, newest last: where each stood and,
    // closed in the editor, its buffer. The tabs one sweep closes share a
    // group and reopen together. Memory only: nothing goes to disk
    struct ClosedTab {
        std::string path;           // empty: an untitled note
        std::string after;          // the file to its left, if any: it goes back beside it
        int index = 0;
        int group = 0;
        bool pinned = false;
        bool editMode = false;
        bool editorDirty = false;
        std::wstring editorText;
        bool editorBom = false;
        float editorScrollY = 0.0f;
        size_t editorCursor = 0;
        bool wordWrap = true;
        FILETIME lastWrite{};
    };
    std::vector<ClosedTab> closedTabs;
    int closedTabGroups = 0;        // the last group number handed out
    int tabBulkCloseGroup = 0;      // the group of the sweep under way
    // The buffer "Don't save" threw away, for the tab close it answered:
    // reopened, the text comes back unsaved (tab id 0: nothing kept)
    ClosedTab discardedEdit;
    int discardedEditTabId = 0;
    // Drag-out satellites keep the tab row even with a single tab
    bool forceTabStrip = false;
    // Quick-note empty state: "Open a file" button in the preview pane of
    // an untitled, still-empty buffer (rect refreshed by its renderer)
    D2D1_RECT_F quickNoteButtonRect = {};
    bool quickNoteButtonHover = false;
    D2D1_RECT_F quickNoteSheetRect = {};  // New sheet, beside Open a file
    bool quickNoteSheetHover = false;
    // Editor pane scrollbar dragging (#121)
    bool editorScrollbarDragging = false;
    float editorScrollbarDragStartY = 0.0f;
    float editorScrollbarDragStartScroll = 0.0f;
    // The bar along the editor's foot while unwrapped lines run past the
    // pane (#314), dragged as the side one is
    bool editorScrollbarHDragging = false;
    float editorScrollbarHDragStartX = 0.0f;
    float editorScrollbarHDragStartScroll = 0.0f;
    // The selection dragged to move it, or with Ctrl to copy it (#289):
    // armed by a press on the selection, a drag once the pointer passes
    // the system's drag distance
    struct EditorTextDrag {
        bool armed = false;
        bool active = false;
        int startX = 0, startY = 0;
        int x = 0, y = 0;            // the pointer, for the edge scrolling
        size_t pressPos = 0;         // a click without a drag puts the caret here
        size_t dropPos = SIZE_MAX;   // where the text lands; SIZE_MAX off the text
        float scrollVel = 0.0f;      // edge scrolling per timer tick
    } editorTextDrag;
    // Only the primary window persists the tab session; satellites
    // (--cascade/--new/drag-outs) neither restore nor overwrite it
    bool sessionOwner = true;
    // 16px window icon drawn in the strip (device bitmap: recreated with
    // the render target)
    ID2D1Bitmap* titleIconBitmap = nullptr;

    // Start page (design t7): the launcher that replaced the sample
    // document. It is the universal empty state: any tab with no
    // document and no edit buffer shows it, and Ctrl+T opens one fresh.
    // An embedded Learn document showing in place of the launcher;
    // cleared when anything else takes the view over
    bool startPageEmbeddedOpen = false;
    // Tracks appearance transitions so recents reload from settings.ini
    // each time the launcher comes back into view
    bool startPageShowing = false;
    struct RecentDoc { std::string path; unsigned long long when = 0; };
    std::vector<RecentDoc> startPageRecents;
    int startPageHover = 0;  // hit id under the mouse, 0 = none
    std::vector<std::pair<D2D1_RECT_F, int>> startPageHits;  // rebuilt each paint
    ID2D1Bitmap* startPageIconBitmap = nullptr;  // hero icon (device bitmap)

    // Sheets (sheet_ui.h): each sheet file opened this session, by its
    // lowercased path, keeps its camera, selection, undo and card drawings
    // across tab switches
    std::unordered_map<std::string, std::shared_ptr<SheetDoc>> sheetDocs;
    // Counts render target recreations: bitmaps made for an older target are redrawn
    unsigned renderTargetGeneration = 0;

    // Folder browser overlay
    bool showFolderBrowser = false;
    bool folderFilesOnly = false;  // Follow the active document's directory
    float folderBrowserAnimation = 0.0f;  // 0 to 1 for slide-in from left
    std::wstring folderBrowserPath;       // Current directory being browsed
    struct FolderItem {
        std::wstring name;
        bool isDirectory;
    };
    std::vector<FolderItem> folderItems;
    struct FolderPreview {
        int row = -1;
        POINT click{};
        DWORD time = 0;
        unsigned generation = 0;
        bool openOnly = false;
        std::string source;
        std::vector<std::string> pendingImages;
        std::vector<uint64_t> pendingDiagrams;
        bool collecting = false;
        Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    } folderPreview;
    int hoveredFolderIndex = -1;
    float folderBrowserScroll = 0.0f;     // Scroll offset for folder list

    // Path header editing + new file/folder creation (#52)
    bool folderBrowserEditingPath = false;   // Path header is an edit box
    int folderBrowserNaming = 0;             // 0 = off, 1 = naming a new file, 2 = a new folder
    std::wstring folderBrowserInput;         // Single-line buffer shared by both inputs
    bool folderBrowserInputSelectAll = false; // Whole input selected: next keystroke replaces it
    bool folderInputJustOpened = false;      // Swallow the WM_CHAR of the key that opened it
    bool folderBrowserInputError = false;    // Last commit failed (bad path/name): red border

    // Shared document context menu / icon application menu
    bool showContextMenu = false;
    bool applicationMenu = false;
    bool appMenuHover = false;
    bool appMenuPressed = false; // click on release, native window drag on movement
    POINT appMenuPressPoint{};
    bool contextMenuKeyboard = false;
    // The mouse-up of a menu-item click must not reach the overlay handlers:
    // an action that opens the TOC or theme chooser would otherwise be
    // closed instantly by its own click's release landing "outside the panel"
    bool swallowNextMouseUp = false;
    float contextMenuX = 0.0f;        // Top-left, clamped into the window
    float contextMenuY = 0.0f;
    int hoveredContextMenuItem = -1;
    float contextMenuAnimation = 0.0f;

    // Help overlay
    bool showHelp = false;
    float helpAnimation = 0.0f;
    float helpScroll = 0.0f;
    float helpContentHeight = 0.0f;   // Total content height (set during render)
    float helpVisibleHeight = 0.0f;   // Visible area height (set during render)
    float helpScrollbarTop = 0.0f;    // Scrollbar track top Y (set during render)
    bool helpScrollbarDragging = false;
    float helpScrollbarDragStartY = 0;
    float helpScrollbarDragStartScroll = 0;
    // Where the shortcut list's rows were drawn (set in render)
    std::vector<D2D1_RECT_F> helpRows;

    // Settings overlay (Ctrl+,): section rail + rows of toggles/chips.
    // Hit rects are stored during render (print-preview pattern); each
    // entry pairs a rect with a SettingsAction id for the mouse-up test.
    bool showSettings = false;
    float settingsAnimation = 0.0f;
    int settingsSection = 0;  // 0 General, 1 Appearance, 2 Editor
    std::vector<std::pair<D2D1_RECT_F, int>> settingsHits;
    // A page taller than the dialog's room scrolls in it (the wheel)
    float settingsScroll = 0.0f;
    float settingsScrollMax = 0.0f;
    D2D1_RECT_F settingsViewport{};
    // Where the page's parts were drawn: each row with its label's and its
    // control's place, the groups' cards and labels (set in render)
    struct SettingsRowBox {
        int group = 0;
        D2D1_RECT_F row{}, text{}, control{};
        bool stacked = false;       // the control went under the label
        bool titleTrimmed = false;  // the label did not fit and ends in an ellipsis
        bool hintTrimmed = false;   // nor did the line under it
    };
    std::vector<SettingsRowBox> settingsRows;
    std::vector<D2D1_RECT_F> settingsCards;
    std::vector<D2D1_RECT_F> settingsGroupLabels;
    int readingWidthPct = 100;  // mirrors Settings (#82); 100 = full width
    int zenWidthPct = 60;
    bool readerLines = false;
    bool verticalTabs = false;
    bool headingRules = true;   // mirrors Settings (#154)
    bool wrapCode = true;
    bool strictLineBreaks = true;  // join soft breaks in prose (#351)
    bool escapeToExit = true;
    bool middleClickScroll = true;  // mirrors Settings (#331)
    // Folding sections (#316), mirroring Settings: the arrows beside
    // headings, and documents opening with every section folded
    bool foldSections = true;
    bool foldOnOpen = false;
    // This document's folds (folding.h): every heading folded when foldAll,
    // but the ones in foldToggled, which flip it. Kept for each file left
    // this session.
    bool foldAll = false;
    std::vector<std::string> foldToggled;
    struct FoldState {
        bool all = false;
        std::vector<std::string> toggled;
    };
    std::unordered_map<std::string, FoldState> foldStates;
    // Laid out with the page: the arrow of each heading that has a section
    // to fold, and the page's top-level blocks a folded one hides
    struct FoldArrow {
        D2D1_RECT_F arrow{};  // the arrow's box, left of the heading
        D2D1_RECT_F line{};   // the heading's first line, from the arrow on
        size_t heading = 0;   // into headings
        size_t block = 0;     // the heading's index among root's children
        size_t endBlock = 0;  // the first block after its section
        bool folded = false;
    };
    std::vector<FoldArrow> foldArrows;
    int hoveredFold = -1;     // the heading line under the mouse
    int layoutFoldArrow = -1; // while laying out: the folded arrow skipping blocks
    int settingsDragSlider = 0;         // SET_SLIDER_* while dragging, else 0
    D2D1_RECT_F settingsSliderTrack[2]{};  // 0 window, 1 fullscreen (set in render)

    // Theme editor ("+ New" in settings): a working copy of a theme edited
    // through hex fields and a system-font list, previewed live in an ink
    // specimen. Saving goes through saveCustomTheme into themes.ini.
    bool showThemeEditor = false;
    D2DTheme themeEditorTheme{};        // working colors (string ptrs unused)
    std::wstring themeEditorName;
    std::wstring themeEditorFont;       // main font family
    std::wstring themeEditorHeadingFont;  // empty: headings use the main font
    std::wstring themeEditorCodeFont;
    int themeEditorFontRole = 0;        // the face the list sets: 0 text, 1 headings, 2 code
    std::wstring themeEditorHex[14];     // base colours, h1-h6, highlight bg/text
    int themeEditorField = -1;          // focused field: 0..13 hex, 14 = name
    int themeEditorBase = 0;            // registry index the colors started from
    float themeEditorFontScroll = 0.0f;  // below 0: centre the chosen face when next drawn
    float themeEditorFontScrollMax = 0.0f, themeEditorColorScrollMax = 0.0f;
    bool themeEditorHeadingsOpen = false;
    float themeEditorColorScroll = 0.0f;
    D2D1_RECT_F themeEditorColorListRect{};
    std::vector<std::wstring> systemFontFamilies;  // enumerated on first open; the name a theme keeps
    std::vector<std::wstring> systemFontLabels;    // each family's name in the interface's language (#332)
    int systemFontLanguage = -1;                   // the language the labels were read in
    std::vector<std::pair<D2D1_RECT_F, int>> themeEditorHits;
    D2D1_RECT_F themeEditorFontListRect{};  // for wheel routing (set in render)

    // UI language: languageSetting is the chosen registry index (-1 =
    // follow system), currentLanguageIndex is what tr() reads every call
    int languageSetting = -1;
    int currentLanguageIndex = 0;
    bool settingsLangOpen = false;      // language dropdown popup expanded
    D2D1_RECT_F settingsLangBox{};      // dropdown value box (set in render)

    // Shortcut profile state (mirrors Settings.keyProfile; the dropdown in
    // Settings switches it live)
    std::string keyProfile = "windows";
    bool settingsKeysOpen = false;      // profile dropdown popup expanded
    D2D1_RECT_F settingsKeysBox{};      // dropdown value box (set in render)
    bool settingsStampOpen = false;     // the date and time formats' (#378)
    D2D1_RECT_F settingsStampBox{};
    // Session copy of the [Keys] overrides (the custom profile); the
    // shortcut editor edits these, WM_DESTROY writes them back
    std::vector<std::pair<std::string, std::string>> keyOverrides;
    // Shortcut editor overlay: click an action row, press its new key
    bool showShortcutEditor = false;
    int shortcutEditorRow = -1;         // row armed for key capture, -1 none
    std::vector<std::pair<D2D1_RECT_F, int>> shortcutHits;  // rebuilt each paint

    // Resolved single-key bindings, indexed like KEY_ACTIONS (#77).
    // Filled by applyKeymap; each binding retains its input message kind.
    KeyBinding keymap[KEY_ACTION_COUNT] = {};

    // Reading position restore (#77): applied once enough of the document is
    // laid out for the target to be reachable (chunked layout grows
    // contentHeight, so applying immediately would clamp to a partial height)
    float pendingScrollRestore = -1.0f;

    // Mouse back/forward navigation: link jumps push where they came from;
    // XBUTTON1/Alt+Left walks back, XBUTTON2/Alt+Right forward, each entry
    // restoring its document and scroll position
    struct NavEntry {
        std::string path;
        float scrollY = 0.0f;
    };
    std::vector<NavEntry> navBack;
    std::vector<NavEntry> navForward;

    // Review annotations (#126 experiment): notes stored as HTML comments
    // in the source markdown; rendered as tinted text plus a marker rail
    // beside the scrollbar. The file is the only model — every change is
    // written to disk and re-derived on the watcher reload.
    struct Annotation {
        std::string quote;        // whitespace-collapsed anchor (may elide " ... ")
        std::string note;         // raw markdown note
        size_t commentStart = 0;  // byte range of the comment in sourceText
        size_t commentEnd = 0;
        int commentLine = 0;      // 1-based source line of the comment
        int lineFrom = 0;         // reported selection lines (block above comment)
        int lineTo = 0;
        size_t docStart = (size_t)-1;  // anchor in docText; (size_t)-1 = unresolved
        size_t docEnd = (size_t)-1;
        bool anchorTried = false;
    };
    std::vector<Annotation> annotations;
    std::string sourceText;       // raw markdown of currentFile (viewer)
    int hoveredAnnotation = -1;
    bool annotEditorOpen = false;

    // Link peek: dwelling on a local .md link previews the target, fully
    // rendered at the live theme beside the link
    std::string linkPeekUrl;    // hoveredLink value the dwell timer armed for
    std::wstring linkPeekTitle;
    bool linkPeekActive = false;
    // Peeking a plain-text file: the whole-file code block drops its card
    // chrome, since the peek panel already frames the content
    bool peekFrameless = false;
    ID2D1Bitmap* linkPeekBitmap = nullptr;  // owned while active
    D2D1_RECT_F linkPeekAnchorDoc{};        // hovered link rect (doc coords)
    D2D1_RECT_F linkPeekPanel{};            // placed panel (screen coords)
    int annotEditorIndex = -1;    // -1 = creating a new annotation
    // The note the editor is open on, by what it says: its place in the
    // text is found again when it is written, as the text may have changed
    std::string annotEditorQuote, annotEditorNote;
    int annotEditorOrdinal = 0;   // which of the notes that say the same, in the text's order
    size_t annotPendingSource = 0;  // the text a new note's place was found in, hashed
    std::wstring annotEditorText;
    size_t annotEditorCaret = 0;
    size_t annotPendingInsert = (size_t)-1;  // source offset for the new comment line
    std::string annotPendingQuote;
    int annotPendingLineFrom = 0;
    int annotPendingLineTo = 0;
    // Rebuilt each frame by renderAnnotations (screen coords, hit-testing)
    struct AnnotationMark {
        D2D1_RECT_F square{};
        int index = -1;
        bool onText = false;  // level with visible text vs parked at an edge
    };
    std::vector<AnnotationMark> annotationMarks;
    D2D1_RECT_F annotCopyBtnRect{};  // zero-sized while the rail is hidden

    // Print preview overlay. While it is open the document is held in print
    // layout — width, theme, zoom and scroll are hijacked by enterPrintLayout —
    // and the real screen state lives in printSaved. Screen dimensions and UI
    // scale must therefore be read from printSaved, not app.width/contentScale.
    struct PrintSavedView {
        int width = 0, height = 0;
        float contentScale = 1.0f, zoomFactor = 1.0f, appliedZoomFactor = 1.0f;
        float scrollX = 0, scrollY = 0, targetScrollX = 0, targetScrollY = 0;
        D2DTheme theme{};
        // Edit mode is suspended during print layout: the layout width comes
        // from documentViewportWidth, which in edit mode is the preview
        // pane — printing from the editor wrapped at half the page (#81)
        bool editMode = false;
        bool showToc = false, showFolderBrowser = false, showSearchPanel = false;
    };
    bool showPrintPreview = false;
    PrintSavedView printSaved;
    // Whether the active document is in the editor, and whether it holds
    // edits not saved. The print preview lays the page out with the editor
    // put aside, editMode off until it closes: asked by editMode alone, a
    // document being previewed has nothing to lose, and closing the window
    // over it lost the edits without a word
    bool editingNow() const { return showPrintPreview ? printSaved.editMode : editMode; }
    bool unsavedNow() const { return editingNow() && editorDirty; }
    // Laying out for paper: the page margins frame the text, so the screen's
    // side padding, title-strip offset and reading column stay out (#257)
    bool printLayout = false;
    std::vector<float> printPreviewBounds;    // page boundaries in doc Y (pages + 1)
    int printPreviewPage = 0;
    float printPreviewPageW = 794.0f;         // page size in DIPs (A4 fallback)
    float printPreviewPageH = 1123.0f;
    float printPreviewFit = 1.0f;             // page DIPs -> screen pixels
    std::vector<uint8_t> printPreviewPixels;  // current page, premultiplied BGRA
    unsigned printPreviewPxW = 0, printPreviewPxH = 0;
    int printPreviewPaper = -1;               // index into PRINT_PAPERS (-1: detect)
    bool printPreviewLandscape = false;
    float printMarginMm = 19.05f;             // mirrors Settings (#257)
    D2D1_RECT_F printPreviewPrintBtn{};       // hit rects (set during render)
    D2D1_RECT_F printPreviewCancelBtn{};
    D2D1_RECT_F printPreviewPaperBtn[4]{};
    D2D1_RECT_F printPreviewOrientBtn[2]{};   // 0 portrait, 1 landscape
    D2D1_RECT_F printPreviewMarginBtn[3]{};   // PRINT_MARGINS_MM presets
    // Paper export (docs/specs/scholar.md, phase 3). The preview's choices
    // for one document, -1 following its front matter; a margin chip
    // clicked overrides the front matter's geometry
    struct PrintChoices {
        std::string file;
        int columns = -1, pageNumbers = -1, runningHeads = -1;
        bool ownMargin = false;
    };
    PrintChoices printChoices;
    // What the open preview prints with: two columns, page numbers,
    // running heads (PrintOption order), and the heads' words
    bool printOptionOn[3] = {};
    D2D1_RECT_F printPreviewOptionBtn[3]{};
    std::wstring printHeadLeft, printHeadRight;
    float printPreviewMarginMm = 19.05f;      // the margin it prints with

    // Where the laid-out document lands on paper: a page's stretch in one
    // column, each column's in two, the title block above them
    struct PrintFrame {
        int page = 0;
        float yStart = 0, yEnd = 0;  // document Y
        float x = 0, y = 0;          // where yStart lands on the page
        D2D1_RECT_F clip{};          // the stretch's box on the page; empty draws unclipped
    };
    std::vector<PrintFrame> printPreviewFrames;
    // Set while print lays a paper out: its front matter lays out as a
    // title block (paper.h) across `width`, and says where it ended
    struct PaperPrint {
        bool titleBlock = false;
        float width = 0;
        float titleBottom = 0;
    } paperPrint;

    // Blocks wider than the printable area (mermaid diagrams, wide tables)
    // are shrunk uniformly to fit the margins when printing; each band is a
    // vertical slice of the document drawn at `scale` about its own top-left
    struct PrintShrinkBand { float top, bottom, scale; };
    std::vector<PrintShrinkBand> printShrinkBands;

    // Table of contents overlay
    bool showToc = false;
    bool tocOnLeft = false;     // panel side (persisted)
    // Pinned panels (#156, persisted): no dismissal on document clicks,
    // the document keeps hover, selection, and the keyboard
    bool tocPinned = false;
    bool browserPinned = false;
    float tocWidth = 280.0f;
    float browserWidth = 300.0f;
    struct PanelResize {
        SidePanel panel = SidePanel::None;
        float startX = 0, startWidth = 0;
        float oldTocWidth = 0, oldBrowserWidth = 0;
    } panelResize;
    // A drag on a side panel list's scrollbar (#287); grab is the
    // pointer's offset into the thumb
    struct PanelScrollbarDrag {
        PanelList list = PanelList::None;
        float grab = 0;
    } panelScrollbarDrag;
    // Touch (#286): the finger in charge of a gesture and what it drives.
    // A second finger can zoom the same surface. Neither finger can then
    // click, even after the other lifts. Further contacts are consumed.
    struct TouchGesture {
        enum Phase { Idle, Pending, Panning, Holding, Pinching, Adjusting, SheetDrag };
        enum class View { Reader, Source, Split, Live, Preview, Sheet };
        Phase phase = Idle;
        bool active = false;  // a finger is in charge
        UINT32 pointer = 0;
        std::vector<UINT32> extra;
        bool multi = false;  // another finger came down
        bool braking = false;  // this press caught its target's fling
        bool sheetControl = false;
        TouchTarget target = TouchTarget::None;
        PanelList list = PanelList::None;
        POINT start{}, last{};
        UINT32 partner = 0;
        POINT partnerPoint{};
        float pinchSpan = 0;
        D2D1_POINT_2F pinchCenter{};
        bool pinchMoved = false;
        size_t editorWordStart = 0, editorWordEnd = 0;
        // Only selections made with a finger have handles. Keep the other
        // offset fixed even when a dragged end crosses it.
        TouchTarget handles = TouchTarget::None;
        bool compactMenu = false;
        std::vector<std::pair<D2D1_RECT_F, int>> menuHits;
        size_t fixedEnd = 0;
        D2D1_POINT_2F grab{};
        int contextTab = -1;
        std::string contextFile;
        View contextView = View::Reader;
        int settingsSection = 0;
        int axis = 0;  // while panning: 1 vertical, 2 horizontal, 3 both
        float originX = 0, originY = 0;
        struct Sample { double ms; float x, y; };
        std::vector<Sample> samples;  // recent positions, for a flick's speed
        // The last tap, so a second one nearby is a double tap
        POINT tapPoint{};
        double tapMs = 0;
        TouchTarget tapTarget = TouchTarget::None;
        bool flinging = false;
        TouchTarget flingTarget = TouchTarget::None;
        PanelList flingList = PanelList::None;
        float flingX = 0, flingY = 0;    // where the fling has got to
        float flingVX = 0, flingVY = 0;  // pixels per ms, as the finger went
        double flingMs = 0;
    } touch;
    // Middle-click autoscroll (#331, autoscroll.h)
    struct AutoScroll {
        bool active = false;
        bool held = false;     // the middle button that began it is still down
        bool dragged = false;  // and has left the mark: letting go ends it
        TouchTarget target = TouchTarget::None;
        bool across = false;   // a page wider than its view goes sideways too
        POINT origin{}, pointer{};
        float x = 0, y = 0;    // where the view has got to, fractions kept
        double ms = 0;         // the last step's time
        int tab = -1;
        std::string file;
        bool edit = false;
        UINT swallowUp = 0;    // the release of the click that ended it
    } autoScroll;
    float tocAnimation = 0.0f;  // 0 to 1 slide-in from the chosen side
    // A clicked heading stays the active row even when the scroll cannot
    // reach it (short documents); any real scroll hands back to the spy
    int tocSpyOverride = -1;
    float tocSpyOverrideScroll = 0.0f;  // targetScrollY at the jump
    struct HeadingInfo {
        std::wstring text;
        int level;       // 1-6
        float y;         // document Y coordinate
        std::string id;  // GitHub-style slug for anchor links
        // In a folded section (#316): the folded heading's index, whose y
        // this one takes; -1 when laid out
        int hiddenUnder = -1;
    };
    std::vector<HeadingInfo> headings;
    std::unordered_map<std::string, int> headingSlugCounts;
    std::unordered_map<std::string, float> footnoteAnchors;
    // <a id>/<a name> link targets and their document Y, in document order:
    // the first of a repeated id wins, as in a browser (#255)
    std::vector<std::pair<std::string, float>> htmlAnchors;
    int hoveredTocIndex = -1;
    float tocScroll = 0.0f;
    // Typed while the panel is open: case-insensitive substring filter
    std::wstring tocFilter;

    // Mouse
    bool mouseDown = false;
    int mouseX = 0;
    int mouseY = 0;

    // Vertical scrollbar
    bool scrollbarHovered = false;
    bool scrollbarDragging = false;
    bool verticalScrollbarVisible = false;
    float scrollbarContentHeight = 0.0f;
    float scrollbarDragStartY = 0;
    float scrollbarDragStartScroll = 0;
    ULONGLONG lastPanelScrollActivity = 0;
    float panelObservedScrollX = 0, panelObservedScrollY = 0;
    struct ScrollbarFade {
        float opacity = 0, from = 0, target = 0;
        ULONGLONG started = 0;
        bool running = false;
    } panelScrollbarFade;
    bool panelScrollbarTimerActive = false;

    // Horizontal scrollbar
    bool hScrollbarHovered = false;
    bool hScrollbarDragging = false;
    float hScrollbarDragStartX = 0;
    float hScrollbarDragStartScroll = 0;

    // Links - tracked during render for click detection
    struct LinkRect {
        D2D1_RECT_F bounds;
        std::string url;
        std::string anchor;  // the span's own anchor: cite-N, xref-N, a footnote mark's
    };
    // Scholar's hover cards (docs/specs/scholar.md): each reference's text by
    // its anchor (ref-key) and each figure's or table's caption by its id;
    // and the keys each citation (cite-N) cites
    std::unordered_map<std::string, std::wstring> referenceCards;
    std::unordered_map<std::string, std::string> citationKeys;
    std::vector<LinkRect> linkRects;
    std::string hoveredLink;
    // What links have opened since Tinta started: a file by its full path,
    // anything else by its address (input.h, linkVisited). Links to them
    // draw in themeVisitedLinkColor
    std::unordered_set<std::string> visitedLinks;

    // Code block info - tracked for copy button
    struct CodeBlockInfo {
        D2D1_RECT_F bounds;       // Full background rect in document coordinates
        std::wstring codeText;    // The code content (diagram source for diagrams)
        bool isDiagram = false;   // adds the copy-as-image button
        unsigned fitKey = 0;      // per-layout ordinal for the fit toggle
        bool fitCandidate = false;
        bool fitActive = false;
        // Rendered PlantUML diagram: the cached PNG's render key and
        // format (0=png), so copy-as-image can find the image again
        bool isPlantuml = false;
        uint64_t plantumlKey = 0;
        int plantumlFormat = 0;
    };
    std::vector<CodeBlockInfo> codeBlocks;
    int hoveredCodeBlock = -1;

    // Tables - tracked for the copy-as-TSV button
    struct TableInfo {
        D2D1_RECT_F bounds{};  // document coordinates
        std::wstring tsv;      // cells joined by tabs, rows by newlines
        unsigned fitKey = 0;   // per-layout ordinal for the fit toggle
        bool fitCandidate = false;  // wider than the column at natural size
        bool fitActive = false;
        size_t sourceOffset = SIZE_MAX;  // Table element source (#148)
    };
    std::vector<TableInfo> tableRects;
    int hoveredTable = -1;

    // In-place table editing in the rendered preview (#148, edit mode).
    // Cells are identified by the table's source offset plus row/col so
    // they survive relayouts; rects are document coordinates.
    struct TableCellRect {
        size_t tableSrc = 0;  // Table element sourceOffset (first cell text)
        int row = 0, col = 0; // row 0 = header
        D2D1_RECT_F rect{};
    };
    std::vector<TableCellRect> tableCellRects;  // filled in edit mode only
    bool tableEditActive = false;
    size_t tableEditSrc = 0;
    int tableEditRow = -1, tableEditCol = -1;
    std::wstring tableEditText;
    size_t tableEditCaret = 0;
    size_t tableEditAnchor = 0;
    bool tableEditSelecting = false;
    float tableEditScrollY = 0;
    struct TableEditSnapshot { std::wstring text; size_t caret = 0, anchor = 0; };
    std::vector<TableEditSnapshot> tableEditUndo, tableEditRedo;
    // Hover affordances: + row under the table, + column at its right edge
    size_t tableAddSrc = 0;              // table the buttons belong to
    D2D1_RECT_F tableAddRowRect{};       // document coordinates
    D2D1_RECT_F tableAddColRect{};

    // Fit-to-width overrides for oversized tables/diagrams, keyed by their
    // per-layout ordinal (cleared when the document changes)
    std::vector<unsigned> fitBlocks;
    unsigned layoutTableSeq = 0;
    unsigned layoutDiagramSeq = 0;
    // Above 0 while a table cell is laid out only to be measured and taken
    // back: its text is not given to the selection's lines (#318)
    int layoutMeasuring = 0;

    // Text bounds - tracked for cursor changes and selection (document coordinates)
    struct TextRect {
        D2D1_RECT_F rect;
        size_t docStart = 0;   // Start position in docText
        size_t docLength = 0;  // Length in docText
        // Index into layoutTextRuns of the run whose layout covers this
        // rect's doc range (SIZE_MAX = none; hit-testing interpolates).
        // Both vectors rebuild together on relayout, so the index is stable.
        size_t runIndex = (size_t)-1;
    };
    std::vector<TextRect> textRects;

    // Line buckets for fast hit-testing/selection
    struct LineBucket {
        float top = 0;
        float bottom = 0;
        float minX = 0;
        float maxX = 0;
        std::vector<size_t> textRectIndices;
    };
    std::vector<LineBucket> lineBuckets;

    // Search match info
    struct SearchMatch {
        size_t textRectIndex;       // Index into textRects
        size_t startPos;            // Character offset in text
        size_t length;              // Match length
        D2D1_RECT_F highlightRect;  // Computed highlight bounds
    };
    std::vector<SearchMatch> searchMatches;
    bool overText = false;

    // Files beyond the open document for the results panel: other open
    // tabs and the sibling .md files of its folder, matched by a worker
    // thread while the panel is up (#246)
    bool folderSearchEnabled = true;
    bool tabSearchEnabled = true;
    bool searchNamesOnly = false;  // results panel only (#349)
    bool folderSearchPending = false;  // waiting on the debounce or the scan
    // B opens the folder browser with the path box focused (#81)
    bool browserFocusPath = false;
    // Plain file launches join this window as tabs (settings toggle)
    bool openInTabs = true;
    // Settings > General > Reopen tabs from last time (#323). Kept when
    // toggled; the launch and the close read settings.ini's own value
    bool reopenTabs = true;
    bool keepDeletedTabs = false;
    bool showNotifications = true;  // settings toggle (#273), see signals.h
    int folderSearchGeneration = 0;
    struct FolderMatch {
        std::wstring snippet;
        size_t matchStart = 0;
        size_t matchLen = 0;
        int line = 0;  // 1-based source line
    };
    struct FolderFileResult {
        std::wstring fileName;
        std::wstring fullPath;
        std::vector<FolderMatch> matches;  // first few only
        int totalMatches = 0;
        bool openTab = false;  // from another tab rather than the folder
    };
    std::vector<FolderFileResult> folderResults;
    // Search results panel (#246): Ctrl+Shift+F lists every match of the
    // search bar's query in the Contents slot, grouped under headings,
    // with the other files below. It lives no longer than the search bar
    // and stands in for Contents while it is up.
    bool showSearchPanel = false;
    bool searchPanelRestoreToc = false;  // Contents returns on close
    float searchPanelScroll = 0.0f;
    int searchPanelFollow = -1;  // current match last scrolled into view

    // Text selection (#83): a pair of character offsets into docText.
    // Highlights and copies derive from the same range, and offsets survive
    // relayout (zoom, resize) where pixel rects would not.
    bool selecting = false;
    size_t selAnchor = 0;  // where the drag started
    size_t selFocus = 0;   // where the mouse is now
    bool hasSelection = false;
    // Dragging past the viewport edge scrolls (px per TIMER_SELECT_SCROLL
    // tick, sign = direction)
    float selAutoScrollVel = 0.0f;
    // Shift+click extends: finalize as a selection even without a drag
    bool selShiftExtend = false;

    // Multi-click selection (double/triple click)
    std::chrono::steady_clock::time_point lastClickTime;
    int clickCount = 0;
    int lastClickX = 0, lastClickY = 0;
    enum class SelectionMode { Normal, Word, Line } selectionMode = SelectionMode::Normal;
    // The word/line originally clicked; drag extension unions the current
    // word/line with this range
    size_t selAnchorRangeStart = 0, selAnchorRangeEnd = 0;

    // Document text built during render (used for search/mapping)
    std::wstring docText;
    std::wstring docTextLower;
    // docText ranges set in **bold** and *italic*, and web and mail links,
    // each ascending and disjoint; a copy from the viewer carries them to
    // mail and word processors as HTML
    std::vector<std::pair<size_t, size_t>> docBoldRanges;
    std::vector<std::pair<size_t, size_t>> docItalicRanges;
    struct DocLinkRange { size_t start, end; std::string url; };
    std::vector<DocLinkRange> docLinkRanges;
    // docText ranges of list items, in document order (a nested item
    // follows its parent and lies inside it), so a copy pastes real lists
    struct DocListItem {
        size_t start, end;
        int depth;       // 0 for a top-level list
        bool ordered;
        int number;      // an ordered item's number
        int task;        // 0 no checkbox, 1 open, 2 done
        const void* list;  // the list it belongs to: items of one list share it
    };
    std::vector<DocListItem> docListItems;

    // Cached space widths for common formats
    float spaceWidthText = 0.0f;
    float spaceWidthBold = 0.0f;
    float spaceWidthItalic = 0.0f;
    float spaceWidthCode = 0.0f;

    // Layout cache (document coordinates)
    struct LayoutTextRun {
        IDWriteTextLayout* layout = nullptr;
        D2D1_POINT_2F pos{};
        D2D1_RECT_F bounds{};
        D2D1_COLOR_F color{};
        size_t docStart = 0;
        size_t docLength = 0;
        bool selectable = false;
        // #340: the layout is a twin that DirectWrite has not shaped since
        // (render.h, restTextLayouts); or one that cannot have a twin
        bool rested = false;
        bool pinned = false;
        // For an immutable inline segment, the original text is already in
        // docText. Its layout can include spaces beyond the final word rect.
        UINT32 inlineLength = 0;
    };
    struct LayoutRect {
        D2D1_RECT_F rect{};
        D2D1_COLOR_F color{};
        // A CSS theme's box (page_style.h): rounded corners and an edge
        float radius = 0.0f;
        D2D1_COLOR_F stroke{};
        float strokeWidth = 0.0f;
    };
    struct LayoutLine {
        D2D1_POINT_2F p1{};
        D2D1_POINT_2F p2{};
        D2D1_COLOR_F color{};
        float stroke = 1.0f;
    };
    enum class LayoutShapeType {
        Rectangle,
        RoundedRectangle,
        Diamond,
        Stadium,
        Ellipse,
        Hexagon,
        // Arbitrary geometry built eagerly at layout time (pie slices,
        // arrowheads, crow's feet); `geometry` is in local space with the
        // origin at rect top-left, rect doubles as the culling bounds
        Path,
    };
    struct LayoutShape {
        LayoutShapeType type = LayoutShapeType::Rectangle;
        D2D1_RECT_F rect{};
        D2D1_COLOR_F fill{};
        D2D1_COLOR_F stroke{};
        float strokeWidth = 1.0f;
        float radius = 0.0f;
        // Cached polygon outline in LOCAL space (origin = rect top-left),
        // built lazily on first draw. Local space keeps it valid across the
        // exterior-lane x-shift that moves rects after layout.
        ID2D1PathGeometry* geometry = nullptr;
    };
    struct LayoutConnector {
        std::vector<D2D1_POINT_2F> points;
        D2D1_RECT_F bounds{};
        D2D1_COLOR_F color{};
        float stroke = 1.0f;
        float arrowSize = 8.0f;
        mermaid::EdgeMark startMark = mermaid::EdgeMark::None;
        mermaid::EdgeMark endMark = mermaid::EdgeMark::None;
        bool dashed = false;
    };
    // Clickable task checkboxes (document coordinates)
    struct TaskRect {
        D2D1_RECT_F rect{};
        size_t markOffset = SIZE_MAX;  // source offset of the [x]/[ ] mark char
        bool checked = false;
    };
    std::vector<TaskRect> taskRects;

    // Viewport width at the last layout: a change (folder browser toggle,
    // preview split drag) triggers a relayout in the render loop
    float lastViewportWidth = -1.0f;
    std::vector<LayoutTextRun> layoutTextRuns;
    // Consecutive groups, in paint order. Table cells need not be sorted by Y.
    struct TextBand { float top, bottom; };
    static constexpr size_t textBandSize = 128;
    std::vector<TextBand> textBands;
    // Runs already rested or pinned by restTextLayouts. Drawing a rested
    // run puts it back against the budget without recounting the whole page.
    size_t inactiveTextRuns = 0;
    void noteTextDrawn(LayoutTextRun& run) {
        if (run.rested) {
            run.rested = false;
            --inactiveTextRuns;
        }
    }
    std::vector<LayoutRect> layoutRects;
    std::vector<LayoutLine> layoutLines;
    std::vector<LayoutShape> layoutShapes;
    std::vector<LayoutConnector> layoutConnectors;
    bool layoutDirty = true;

    // Incremental layout: the first paint lays out ~2 viewports, the rest
    // continues in WM_APP_LAYOUT_CHUNK time slices (see render.cpp)
    bool layoutComplete = true;
    size_t layoutNextBlock = 0;   // next top-level block to lay out
    float layoutCursorY = 0.0f;   // y where the next block starts
    float layoutIndent = 0.0f;
    float layoutMaxWidth = 0.0f;
    size_t layoutTimeUs = 0;      // total layout time for the current cycle
    // #340: how many shaped text layouts a document keeps before the ones
    // far from the window are rested, and how many runs there were when
    // layout last looked. About 19 KB a layout in the body face: 80 MB
    size_t textLayoutBudget = 4096;
    size_t textRunsAtLastRest = 0;
    std::shared_ptr<InlineLayoutCache> inlineLayouts;
    // Active intra-block continuation state for huge code blocks / tables
    std::shared_ptr<void> pendingLayoutBlock;

    // Plain-text .md reference existence per resolved path (#127); cleared
    // with the layout so reload and file changes re-check the disk
    std::unordered_map<std::string, bool> fileRefCache;

    // Scroll sync anchors: source byte offset → rendered Y position
    struct ScrollAnchor {
        size_t sourceOffset;
        float renderedY;
    };
    std::vector<ScrollAnchor> scrollAnchors;
    // Only allocated for a reader that shows source numbers. The first
    // run places the label below block spacing even during partial layout.
    struct ReaderLine {
        size_t sourceOffset, firstRun;
        unsigned sourceLine;
        float top;
    };
    std::vector<ReaderLine> readerLineMarks;
    // Every top-level block the layout placed, in order: its first source
    // offset (SIZE_MAX when it has no text) and the stretch of the page it
    // takes, its spacing included. Live finds its blocks on the page here.
    struct BlockSpan {
        size_t sourceOffset;
        float top, bottom;
    };
    std::vector<BlockSpan> blockSpans;
    unsigned layoutSerial = 0;  // counts layouts begun
    std::vector<size_t> editorLineByteOffsets;  // UTF-8 byte offset per editor line
    size_t editorSourceBytes = 0;               // and where the last line ends

    size_t searchMatchCursor = 0;

    // Signal chips (design t13): one anatomy for every notification.
    // Active chips stack bottom-right and drain over a visible rail;
    // dismissed or drained chips park in the bell tray with their
    // actions still live.
    struct SignalChip {
        int id = 0;
        int severity = 0;      // SIG_INFO/SUCCESS/WARN/ERROR
        int icon = 0;          // SignalIcon
        std::wstring text;     // regular part
        std::wstring emph;     // bold tail (file name, shortcut)
        std::wstring traySub;  // context line once parked
        int action = 0;        // SignalAction run on chip/tray click
        int closeAction = 0;   // SignalClose run when X resolves state
        bool drains = true;    // false = stays until answered
        float remaining = 4.0f;   // drain seconds left
        float lifetime = 4.0f;    // full drain span, the rail's scale
        bool transient = false;   // hint: fades out, never parks (#245)
        bool pinned = false;
        float tuckT = -1.0f;      // >=0: parking animation progress
        bool anchored = false;    // mini pill at docAnchor (Copied)
        D2D1_RECT_F docAnchor{};  // document coords when anchored
        // refreshed by the renderer each frame
        D2D1_RECT_F rect{}, pinRect{}, closeRect{};
    };
    std::vector<SignalChip> signalChips;   // active, oldest first
    std::vector<SignalChip> signalTray;    // parked, newest first (cap 20)
    int signalIdCounter = 1;
    int signalUnseen = 0;                  // bell badge
    bool signalTrayOpen = false;
    int signalHoverChip = 0;               // id under cursor (drain hold)
    double signalLastTick = 0.0;           // seconds, drain integration
    D2D1_RECT_F signalBellRect{};
    D2D1_RECT_F signalTrayRect{}, signalTrayClearRect{};
    // The unsaved-exit / create-file prompt chip occupies the corner slot;
    // the chip stack starts above it (set by the prompt renderers)
    D2D1_RECT_F promptChipRect{};
    // Close cross and pin on the floating Contents card (t13/#156)
    D2D1_RECT_F tocCloseRect{};
    D2D1_RECT_F tocPinRect{};
    D2D1_RECT_F tocExpandRect{}, tocCollapseRect{};
    D2D1_RECT_F folderPinRect{};  // pin button on the browser card
    // Breadcrumb segments on the browser card: rect -> number of path
    // components the click keeps (refreshed by renderFolderBrowser)
    std::vector<std::pair<D2D1_RECT_F, int>> folderCrumbHits;
    std::vector<std::pair<D2D1_RECT_F, int>> signalTrayHits;  // action row: chip id

    // Cursor blink state, toggled by TIMER_CURSOR_BLINK (editor + search cursor)
    bool cursorBlinkOn = true;

    // Search overlay
    bool showSearch = false;
    float searchAnimation = 0.0f;
    std::wstring searchQuery;
    bool searchRegexMode = false;
    bool searchReplaceInvalid = false;
    std::shared_ptr<const class SearchRegex> searchRegex;
    D2D1_RECT_F searchRegexButton{};
    int searchCurrentIndex = 0;
    bool searchActive = false;
    struct SearchField {
        size_t caret = 0, anchor = 0;
        float scrollX = 0;
        D2D1_RECT_F textRect{}, hitRect{};
    };
    SearchField searchFields[2];
    // The original half-open range stays independent of the current match.
    // Even an emptied range must not silently become the whole file (#366).
    struct SearchScope {
        size_t start = 0, end = 0;
        bool enabled = false;
        bool available() const { return enabled || start < end; }
    } searchScope;
    D2D1_RECT_F searchScopeButton{};
    int searchSelectingField = -1;
    // The word the bar was closed with and the match it was on, for F3
    // with the bar closed (#335)
    struct SearchMemory {
        bool regex = false;
        std::wstring query;
        bool hasPos = false;
        size_t pos = 0;     // the match's start in the text searched
        bool edit = false;  // found in the editor's text, not the page's
        std::string file;
    } searchLast;

    // File watching (auto-reload)
    FILETIME lastFileWriteTime = {};
    bool fileWatchEnabled = true;

    // Edit mode
    bool editMode = false;
    float editorSplitRatio = 0.5f;
    // Full-width reading of the live buffer; editMode still owns its data.
    bool editorReadingPreview = false;
    // New-user hints (#245): the persisted count of edit sessions that
    // showed them, and whether the current session is one of those
    int editHintsShown = 0;
    bool editHintSession = false;
    // The Read button fades in for a hint session's intro and while the
    // pointer rests on it; otherwise it stays hidden over the text (#245)
    float readButtonAlpha = 0.0f;
    bool readButtonHover = false;
    double readButtonIntroUntil = 0.0;  // steady-clock seconds
    double readButtonLastTick = 0.0;
    // The pointer is on the split seam: its hairline takes the accent
    bool editSeamHover = false;
    bool draggingSeparator = false;
    float separatorDragStartX = 0;
    float separatorDragStartRatio = 0;

    // Double-ESC detection
    std::chrono::steady_clock::time_point lastEscTime;
    bool escPressedOnce = false;
    bool confirmExitPending = false;  // Unsaved-changes dialog is showing
    // It asks about the file changed on disk under unsaved edits: Reload
    // or Keep mine, instead of Save and exit or Discard (#311)
    bool confirmExitExternal = false;
    // Dialog open time: keys arriving within the grace window are ignored
    // so ESC-smashing lands on a visible, stable dialog
    std::chrono::steady_clock::time_point confirmExitOpenedAt;
    std::vector<std::pair<D2D1_RECT_F, int>> confirmExitHits;  // rebuilt each paint

    // Create-missing-reference dialog: a clicked ghost ref offers to
    // create its target and start typing
    bool createRefPending = false;
    std::string createRefPath;  // resolved absolute target
    bool createRefOpens = false;  // the dialog asks whether to open createRefPath, a link's target
    std::vector<std::pair<D2D1_RECT_F, int>> createRefHits;  // rebuilt each paint
    // WM_CHARs arriving in this window are dropped so the keystroke that
    // resolved the dialog cannot type into the editor it just opened
    // (one keydown can yield more than one WM_CHAR)
    std::chrono::steady_clock::time_point swallowCharsUntil{};

    // Editor notification

    // Pandoc bridge (pandoc.cpp): resolved executable, the user's
    // settings override, and the single in-flight conversion guard
    std::wstring pandocExe;
    std::wstring pandocUserPath;
    bool pandocChecked = false;
    bool pandocRunning = false;

    // PlantUML bridge (plantuml_app.cpp): the resolved tool (a plantuml.exe
    // or java.exe + plantuml.jar), the user's settings override, and the
    // resolve-once guard
    plantuml::Tool plantumlTool;
    std::wstring plantumlUserPath;
    bool plantumlChecked = false;

    // Equations: settings.ini's math face, and the numbers the document's
    // \tag gives its \label names, gathered as the layout starts (#314)
    std::wstring mathFont;
    std::map<std::wstring, std::wstring> mathLabels;
    // settings.ini's face for a document's CJK letters, read at start (#314)
    std::wstring cjkFont;
    // settings.ini's face for the interface, read at start (#343)
    std::wstring uiFont;
    // Async render queue (created lazily by plantumlEnsureQueue) and the
    // per-process work root under %TEMP%; unique_ptr keeps App.h the only
    // owner and joins the worker before exit via WM_DESTROY
    std::unique_ptr<plantuml::PlantumlRenderQueue> plantumlQueue;
    std::wstring plantumlWorkRoot;
    // Print/PDF re-layouts run synchronously without a message pump: the
    // async queue can never complete there, so the layout may render
    // inline under this flag and the shared millisecond budget
    bool plantumlPrintLayout = false;
    int plantumlPrintBudgetMsLeft = 0;

    // Unified editor (design t11): one raw buffer, live render beside it;
    // the left tool rail slides in with edit mode carrying the controls
    bool editorAssists = true;
    bool editorHighlight = true;     // #268
    bool showWordCount = true;       // #240
    bool closeKeepsDrafts = false;   // #252
    std::string timestampFormat = "yyyy-MM-dd HH:mm";  // #378
    fm::Settings frontmatter;
    float editRailAnim = 0.0f;       // rail slide-in 0..1
    // Whether the last frame painted showed the rail: edit mode slides it
    // in only after a frame without it (#317)
    bool editRailShown = false;
    int editRailHover = 0;           // hit id under the mouse, 0 = none
    std::vector<std::pair<D2D1_RECT_F, int>> editRailHits;  // rebuilt each paint

    // Raw editor insert menu (design t9): right-click drops markdown at
    // the caret; Table and Diagram open flyout submenus. The rail's
    // table/diagram buttons open the same submenus standalone.
    bool editCtxOpen = false;
    bool editCtxRailOnly = false;  // submenu only, anchored at the rail
    float editCtxX = 0.0f;
    float editCtxY = 0.0f;
    int editCtxHover = 0;
    int editCtxSub = 0;       // 0 none, 1 table grid, 2 diagram templates
    int editCtxSubHover = 0;
    int editCtxGridC = 0;     // hovered table size
    int editCtxGridR = 0;
    std::vector<std::pair<D2D1_RECT_F, int>> editCtxHits;     // rebuilt each paint
    std::vector<std::pair<D2D1_RECT_F, int>> editCtxSubHits;

    // Editor document
    std::wstring editorText;
    bool editorDirty = false;
    // The file starts with a UTF-8 byte order mark. The mark stays out of
    // editorText, so the caret never sits before it, and saves write it back.
    bool editorBom = false;
    std::vector<size_t> editorLineStarts;
    // Counts every change to the source's text: what is worked out from it
    // (the highlighting's line kinds) knows when to work it out again
    unsigned long long editorTextRevision = 0;
    float editorScrollX = 0.0f;  // horizontal scroll, non-wrap mode only (#77)
    // The widest line in columns, a wide (CJK) letter two, for the
    // horizontal scrollbar's reach (#314)
    size_t editorWidestColumns = 0;

    // Editor view options (persisted)
    bool editorShowPreview = true;
    bool editorWordWrap = false;
    // Live (docs/live-editor.md): the page typed in where it reads; the
    // rail's Source | Live pill slides its knob over editorLiveAnim
    bool editorLive = false;
    float editorLiveAnim = 0.0f;
    // A plain-text, Mermaid or PlantUML file is its own source: no Live
    bool editorRawDocument = false;
    // The view a Markdown file opens in (#322), an OpenMode; held, a file
    // opens in the reading view whatever it says
    int openMode = 0;
    bool readOnly = false;  // --read-only applies to the whole window, never saved (#346)
    bool openModeHeld = false;

    // Soft-wrap metrics: cumulative visual rows before each logical line
    // (editorRowStarts.size() == lines + 1). Only maintained while
    // editorWordWrap is on; rebuilt when text or wrap width changes.
    std::vector<size_t> editorRowStarts;
    size_t editorTotalRows = 0;
    float editorRowMetricsWidth = -1.0f;  // wrap width the metrics were built for
    // Source wrapping retains row counts for unchanged lines across edits.
    std::shared_ptr<EditorRowMetrics> editorRowMetrics;

    // Editor cursor & selection
    size_t editorCursorPos = 0;
    // A trailing hit at a soft wrap belongs to the preceding visual row.
    // Store its insertion position so unrelated cursor moves default to leading.
    size_t editorCaretUpstreamPos = std::wstring::npos;
    int editorDesiredCol = -1;
    float editorDesiredX = -1.0f;  // desired caret x for Up/Down in wrap mode
    bool editorSelecting = false;
    // What a double- or triple-click took, which a drag after it keeps
    // while it grows by words (2) or lines (3); 1 for a plain click (#313)
    int editorSelectUnit = 1;
    size_t editorUnitFrom = 0, editorUnitTo = 0;
    size_t editorSelStart = 0;
    size_t editorSelEnd = 0;
    bool editorHasSelection = false;

    // Extra carets (#251) beside the primary one above. Alt+click,
    // Ctrl+Alt+Up/Down and Ctrl+D add them; typing, deleting and moving act
    // on every caret, and Esc or a plain click returns to one.
    struct EditorCaret {
        size_t pos = 0;
        size_t anchor = 0;
        bool hasSelection = false;
        int desiredCol = -1;
        float desiredX = -1.0f;
        size_t upstream = std::wstring::npos;
    };
    std::vector<EditorCaret> editorExtraCarets;
    // An Alt+click happened during this Alt press: its release must not
    // put the window into system-menu mode
    bool altClickGuard = false;

    // Word and character count (#240): the document's totals refresh with
    // the reparse debounce; the selection's are cached by its range
    TextCounts editorDocCounts;
    bool editorDocCountsStale = true;
    TextCounts editorSelCounts;
    std::wstring editorSelCountsKey;
    D2D1_RECT_F editorWordCountRect{};  // last painted chip, empty when hidden

    // Editor scroll
    float editorScrollY = 0;
    float editorContentHeight = 0;

    // Editor search
    struct EditorSearchMatch {
        size_t startPos;
        size_t length;
    };
    std::vector<EditorSearchMatch> editorSearchMatches;
    int editorSearchCurrentIndex = 0;
    unsigned long long editorSearchRevision = 0;  // the editorTextRevision the matches were found in

    // Editor find & replace (#121): Ctrl+H adds a replace row to search
    bool searchReplaceMode = false;
    std::wstring replaceText;
    bool replaceFieldActive = false;    // keyboard goes to the replace row
    // Hit rects refreshed by renderSearchOverlay: 1 query field,
    // 2 replace field, 3 Replace button, 4 Replace-all button
    std::vector<std::pair<D2D1_RECT_F, int>> searchReplaceHits;

    std::unordered_map<std::string, std::string> frontmatterFirstSeen;
    // Strip rules and the Table preview share the active scroll bounds.
    float frontmatterScroll = 0, frontmatterScrollMax = 0, frontmatterUiScale = 1;
    D2D1_RECT_F frontmatterListRect{}, frontmatterMenuRect{};
    std::vector<D2D1_RECT_F> frontmatterRows;
    int frontmatterDrag = -1, frontmatterDrop = -1, frontmatterMenu = -1;
    struct PropertyOverflow { D2D1_RECT_F rect; std::wstring text; };
    std::vector<PropertyOverflow> frontmatterOverflow;

    // Undo/redo of the buffer in the editor; a parked tab keeps its own
    std::vector<EditAction> undoStack;
    std::vector<EditAction> redoStack;
    unsigned editorUndoGroup = 0;        // group of the edit in progress
    unsigned editorUndoGroupSerial = 0;

    // Editor text format (monospace)
    IDWriteTextFormat* editorTextFormat = nullptr;
    float editorCharWidth = 0.0f; // Measured monospace char width
    // Slim in-editor line-number gutter (design t11)
    IDWriteTextFormat* editorGutterFormat = nullptr;

    // Metrics
    StartupMetrics metrics;
    size_t drawCalls = 0;

    ~App() { shutdown(); }

    void clearLayoutCache() {
        for (auto& run : layoutTextRuns) {
            if (run.layout) {
                run.layout->Release();
            }
        }
        for (auto& shape : layoutShapes) {
            if (shape.geometry) {
                shape.geometry->Release();
            }
        }
        layoutTextRuns.clear();
        textBands.clear();
        inactiveTextRuns = 0;
        layoutRects.clear();
        blockSpans.clear();
        pendingLayoutBlock.reset();
        inlineLayouts.reset();
        textRunsAtLastRest = 0;
        ++layoutSerial;
        frontmatterOverflow.clear();
        layoutLines.clear();
        layoutShapes.clear();
        layoutConnectors.clear();
        layoutBitmaps.clear();
        taskRects.clear();
        linkRects.clear();
        codeBlocks.clear();
        tableRects.clear();
        tableCellRects.clear();
        textRects.clear();
        lineBuckets.clear();
        docText.clear();
        docTextLower.clear();
        docBoldRanges.clear();
        docItalicRanges.clear();
        docLinkRanges.clear();
        docListItems.clear();
        headings.clear();
        headingSlugCounts.clear();
        foldArrows.clear();
        footnoteAnchors.clear();
        referenceCards.clear();
        citationKeys.clear();
        htmlAnchors.clear();
        fileRefCache.clear();
        for (auto& a : annotations) {
            a.docStart = a.docEnd = (size_t)-1;
            a.anchorTried = false;  // re-anchor against the fresh docText
        }
    }

    void releaseOverlayFormats() {
        if (signalSmallFormat) { signalSmallFormat->Release(); signalSmallFormat = nullptr; }
        if (searchTextFormat) { searchTextFormat->Release(); searchTextFormat = nullptr; }
        if (themeTitleFormat) { themeTitleFormat->Release(); themeTitleFormat = nullptr; }
        if (themeHeaderFormat) { themeHeaderFormat->Release(); themeHeaderFormat = nullptr; }
        if (folderBrowserFormat) { folderBrowserFormat->Release(); folderBrowserFormat = nullptr; }
        if (tocFormat) { tocFormat->Release(); tocFormat = nullptr; }
        if (tocFormatBold) { tocFormatBold->Release(); tocFormatBold = nullptr; }
        if (statsFormat) { statsFormat->Release(); statsFormat = nullptr; }
        if (editorTextFormat) { editorTextFormat->Release(); editorTextFormat = nullptr; }
        if (editorGutterFormat) { editorGutterFormat->Release(); editorGutterFormat = nullptr; }
        for (auto& fmt : themePreviewFormats) {
            if (fmt.name) { fmt.name->Release(); fmt.name = nullptr; }
            if (fmt.preview) { fmt.preview->Release(); fmt.preview = nullptr; }
            if (fmt.code) { fmt.code->Release(); fmt.code = nullptr; }
        }
        themePreviewFormats.clear();
        for (auto& entry : startPageFormats) {
            if (entry.format) { entry.format->Release(); entry.format = nullptr; }
        }
        startPageFormats.clear();
    }

    void releaseImageCache() {
        imageCache.clear();
        imageCacheBytes = 0;
        imageCacheUseClock = 0;
        imagePassShown = 0;
        if (titleIconBitmap) {
            titleIconBitmap->Release();
            titleIconBitmap = nullptr;
        }
        if (startPageIconBitmap) {
            startPageIconBitmap->Release();
            startPageIconBitmap = nullptr;
        }
    }

    void shutdown() {
        if (lightboxBitmap) {
            lightboxBitmap->Release();
            lightboxBitmap = nullptr;
        }
        if (linkPeekBitmap) {
            linkPeekBitmap->Release();
            linkPeekBitmap = nullptr;
        }
        clearLayoutCache();
        gdiFrame1State.reset();
        gdiFrame1Active = false;
        releaseOverlayFormats();
        releaseImageCache();
        if (wicFactory) { wicFactory->Release(); wicFactory = nullptr; }
        if (systemFontCollection) { systemFontCollection->Release(); systemFontCollection = nullptr; }
        if (brush) { brush->Release(); brush = nullptr; }
        if (dashedStrokeStyle) { dashedStrokeStyle->Release(); dashedStrokeStyle = nullptr; }
        if (deviceContext) { deviceContext->Release(); deviceContext = nullptr; }
        if (renderTarget) { renderTarget->Release(); renderTarget = nullptr; }
        if (fontFallback) { fontFallback->Release(); fontFallback = nullptr; }
        if (uiFontFallback) { uiFontFallback->Release(); uiFontFallback = nullptr; }
        if (textAnalyzer) { textAnalyzer->Release(); textAnalyzer = nullptr; }
        if (textFormat) { textFormat->Release(); textFormat = nullptr; }
        if (supSubFormat) { supSubFormat->Release(); supSubFormat = nullptr; }
        if (headingFormat) { headingFormat->Release(); headingFormat = nullptr; }
        if (codeFormat) { codeFormat->Release(); codeFormat = nullptr; }
        if (boldFormat) { boldFormat->Release(); boldFormat = nullptr; }
        if (italicFormat) { italicFormat->Release(); italicFormat = nullptr; }
        if (boldItalicFormat) { boldItalicFormat->Release(); boldItalicFormat = nullptr; }
        if (codeBoldFormat) { codeBoldFormat->Release(); codeBoldFormat = nullptr; }
        if (codeItalicFormat) { codeItalicFormat->Release(); codeItalicFormat = nullptr; }
        if (codeBoldItalicFormat) { codeBoldItalicFormat->Release(); codeBoldItalicFormat = nullptr; }
        for (auto& fmt : headingFormats) {
            if (fmt) { fmt->Release(); fmt = nullptr; }
        }
        for (auto& fmt : headingItalicFormats) {
            if (fmt) { fmt->Release(); fmt = nullptr; }
        }
        for (auto& fmt : headingScriptFormats) {
            if (fmt) { fmt->Release(); fmt = nullptr; }
        }
        if (bodyTypography) { bodyTypography->Release(); bodyTypography = nullptr; }
        if (codeTypography) { codeTypography->Release(); codeTypography = nullptr; }
        if (dwriteFactory) { dwriteFactory->Release(); dwriteFactory = nullptr; }
        if (d2dFactory) { d2dFactory->Release(); d2dFactory = nullptr; }
    }
};

inline float dpi(const App& app, float value) {
    return value * app.contentScale;
}

// Width of the editor pane in edit mode (full window when preview is hidden)
// Desk gap (design 10a): the sliver of desk between the source column
// and the floating render sheet; it doubles as the split drag handle.
// Its center sits at width * editorSplitRatio.
inline float editSeamWidth(const App& app) {
    return dpi(app, 16.0f);
}

// Live (docs/live-editor.md): the page is typed in where it reads
inline bool editorLiveOn(const App& app) {
    return app.editMode && app.editorLive && !app.editorReadingPreview && !app.editorRawDocument;
}

inline float editorPaneWidth(const App& app) {
    if (app.editorReadingPreview || editorLiveOn(app)) return 0;
    return app.editorShowPreview
        ? app.width * app.editorSplitRatio - editSeamWidth(app) * 0.5f
        : static_cast<float>(app.width);
}

// Left tool rail (design t8/t11): slides in with edit mode, carries the
// formatting controls
inline float editRailWidth(const App& app) {
    if (!app.editMode || app.editorReadingPreview) return 0.0f;
    return dpi(app, 48.0f) * app.editRailAnim;
}

// Slim in-editor line-number column right of the rail (design t11)
inline float editorGutterWidth(const App& app) {
    return dpi(app, 34.0f);
}

inline bool editorWrapOn(const App& app) {
    return app.editorWordWrap;
}

// Folder browser panel width — shared by input hit-testing, the panel
// renderer, and the viewport shift
// Title-bar strip height: the custom caption hosting the tab strip. Zero
// in zen mode (borderless fullscreen hides all chrome).
inline float chromeTopHeight(const App& app) {
    if (app.zenMode) return 0.0f;
    return dpi(app, 40.0f);
}

// The Contents slot holds the outline or, while it is up, the search
// results panel (#246): one width, one side, never both at once
inline bool contentsSlotOpen(const App& app) {
    return app.showToc || app.showSearchPanel;
}

// The folder list and the vertical tabs share the same resizable slot.
inline bool verticalTabLayout(const App& app) {
    return app.verticalTabs && !app.editMode && !app.printLayout && !app.zenMode &&
           !app.currentFile.empty();
}

inline float sidePanelBudget(const App& app) {
    const float width = std::max(0.0f, static_cast<float>(app.width));
    // The persistent Tabs/Files sidebar otherwise takes most of a snapped
    // window. Keep the saved width for when the window grows again.
    if (verticalTabLayout(app) && !contentsSlotOpen(app))
        return width - std::min(dpi(app, 300.0f), width * 0.60f);
    return width - std::min(dpi(app, 240.0f), width * 0.4f);
}

inline bool verticalTabsVisible(const App& app) {
    return verticalTabLayout(app) && !app.showFolderBrowser;
}

inline bool browserSlotOpen(const App& app) {
    return app.showFolderBrowser || verticalTabsVisible(app);
}

inline float browserSlide(const App& app) {
    return app.showFolderBrowser ? app.folderBrowserAnimation : 1.0f;
}

struct SidePanelWidths { float toc = 0, browser = 0; };

// Clamp the displayed widths together, without changing saved preferences
// when a window shrinks. Keep room for the document even with both panels open.
inline SidePanelWidths sidePanelWidths(const App& app) {
    const float minToc = contentsSlotOpen(app) ? dpi(app, 180.0f) : 0;
    const float minBrowser = browserSlotOpen(app) ? dpi(app, 200.0f) : 0;
    SidePanelWidths widths{
        contentsSlotOpen(app) ? dpi(app, std::clamp(std::isfinite(app.tocWidth) ? app.tocWidth : 280.0f, 180.0f, 4000.0f)) : 0,
        browserSlotOpen(app) ? dpi(app, std::clamp(std::isfinite(app.browserWidth) ? app.browserWidth : 300.0f, 200.0f, 4000.0f)) : 0};
    const float budget = sidePanelBudget(app);
    if (widths.toc + widths.browser > budget) {
        const float minimum = minToc + minBrowser;
        if (budget <= minimum) {
            const float ratio = minimum > 0 ? budget / minimum : 0;
            widths = {minToc * ratio, minBrowser * ratio};
        } else {
            const float extra = widths.toc + widths.browser - minimum;
            const float ratio = (budget - minimum) / extra;
            widths = {minToc + (widths.toc - minToc) * ratio,
                      minBrowser + (widths.browser - minBrowser) * ratio};
        }
    }
    return widths;
}

inline float folderBrowserPanelWidth(const App& app) { return sidePanelWidths(app).browser; }
inline float tocPanelWidth(const App& app) { return sidePanelWidths(app).toc; }

inline float documentViewportX(const App& app) {
    if (app.editMode && app.editorReadingPreview) return 0;
    if (!app.editMode) {
        // Side panels push the content aside instead of covering it; the
        // shift follows the panel's slide-in animation. A right-docked TOC
        // leaves x at 0 and only narrows the viewport. Both panels can be
        // up at once (#156): left-side occupants add up.
        float x = 0.0f;
        if (browserSlotOpen(app)) {
            x += folderBrowserPanelWidth(app) * browserSlide(app);
        }
        if (contentsSlotOpen(app) && app.tocOnLeft) {
            x += tocPanelWidth(app) * app.tocAnimation;
        }
        return x;
    }
    // Live: the page beside the rail, at the rail's full width so sliding
    // it in does not lay the page out again
    if (editorLiveOn(app)) return dpi(app, 48.0f);
    // Preview hidden: zero-width viewport at the right edge — document
    // rendering flows through unchanged and clips to nothing
    if (!app.editorShowPreview) {
        return static_cast<float>(app.width);
    }
    return app.width * app.editorSplitRatio + editSeamWidth(app) * 0.5f;
}

inline bool editorPreviewVisible(const App& app) {
    return app.editMode && (app.editorShowPreview || app.editorReadingPreview || editorLiveOn(app));
}

// The split editor is up: the source with the preview docked beside it,
// a flat pane below the full-width tab strip that runs from the seam to
// the window's right and bottom edges, like the side panels (#213, #245).
// The full-width reading view (#236) is no split and wears the reader's
// chrome (#242). The seam and the pane chrome ask this; document
// rendering keeps asking editorPreviewVisible, which is true in both.
inline bool editSplitPreview(const App& app) {
    return app.editMode && app.editorShowPreview && !app.editorReadingPreview && !editorLiveOn(app);
}

// The Read / Edit pill floats over the bottom-left corner in edit mode
// (#242): its band in DIPs above the window bottom
constexpr float kReadPillLift = 12.0f;
constexpr float kReadPillHeight = 30.0f;

// Room the source and the reading view keep above the window bottom, so
// the caret line and the last line always scroll clear of the pill (#250)
inline float readPillClearance(const App& app) {
    return dpi(app, kReadPillLift + kReadPillHeight + 6.0f);
}

// The hairline between source and preview sits at the seam's center
inline float editSplitDividerX(const App& app) {
    return std::floor(app.width * app.editorSplitRatio);
}

// The page's first line sits below the tab strip, in the reader, the
// reading view and the docked preview alike
inline float documentContentTop(const App& app) {
    return chromeTopHeight(app) + 20.0f * (app.contentScale * app.zoomFactor);
}

inline D2D1_COLOR_F editSurfaceMix(D2D1_COLOR_F c, float to, float t) {
    c.r += (to - c.r) * t;
    c.g += (to - c.g) * t;
    c.b += (to - c.b) * t;
    c.a = 1.0f;
    return c;
}

// The desk the source sits on: lifted a shade off the window in the dark,
// dimmed a touch in the light, so the docked preview on the reader's own
// background reads as the page (#245)
inline D2D1_COLOR_F editDeskColor(const App& app) {
    return app.theme.isDark
               ? editSurfaceMix(app.theme.background, 1.0f, 0.03f)
               : editSurfaceMix(app.theme.background, 0.0f, 0.045f);
}

inline float documentViewportWidth(const App& app) {
    float width;
    if (app.editMode) {
        // The docked preview runs to the window's right edge (#245)
        width = static_cast<float>(app.width) - documentViewportX(app);
    } else {
        width = static_cast<float>(app.width);
        // Snap to the panel's final width (not the animated position) so
        // the reading column relayouts once per toggle, not per frame.
        // Both panels can be up together (#156).
        if (browserSlotOpen(app)) width -= folderBrowserPanelWidth(app);
        if (contentsSlotOpen(app)) width -= tocPanelWidth(app);
    }
    return width > 0.0f ? width : 0.0f;
}

// Cursor blink runs on a timer instead of per-frame InvalidateRect so the
// app is fully idle between blinks. Call after editMode/search state changes.
inline void updateBlinkTimer(App& app) {
    if (!app.hwnd) return;
    if (app.editMode || (app.showSearch && app.searchActive) ||
        (app.showFolderBrowser &&
         (app.folderBrowserEditingPath || app.folderBrowserNaming != 0))) {
        app.cursorBlinkOn = true;
        SetTimer(app.hwnd, TIMER_CURSOR_BLINK, 500, nullptr);
    } else {
        KillTimer(app.hwnd, TIMER_CURSOR_BLINK);
        app.cursorBlinkOn = true;
    }
}

// Restart the blink phase so the cursor stays visible while typing
inline void resetCursorBlink(App& app) {
    app.cursorBlinkOn = true;
    if (app.hwnd) SetTimer(app.hwnd, TIMER_CURSOR_BLINK, 500, nullptr);
}

// Notification fades repaint on this timer; the WM_TIMER handler kills it
// once no notification is active.
inline void startNotificationTimer(App& app) {
    if (app.hwnd) SetTimer(app.hwnd, TIMER_NOTIFICATION, 33, nullptr);
}

#endif // TINTA_APP_H

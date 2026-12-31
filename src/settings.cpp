#include "settings.h"
#include "document.h"
#include "i18n.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <appmodel.h>
#include <cctype>
#include <charconv>
#include <cmath>
#include <fstream>
#include <string>
#include <string_view>

static int settingsLanguageIndex(const Settings& settings) {
    if (settings.language != "auto") {
        int index = languageIndexById(settings.language);
        if (index >= 0) return index;
    }
    return detectSystemLanguage();
}

// tintaConfigDir (portable mode #147) lives in config_dir.cpp so test
// targets can link it without this translation unit.

std::wstring getSettingsPath() {
    std::wstring dir = tintaConfigDir();
    if (dir.empty()) return L"";
    return dir + L"\\settings.ini";
}

// settings.ini has the view by its name, for a hand that edits it; a
// name it does not know is the reading view
const char* openModeName(int mode) {
    return mode == OPEN_LIVE ? "live" : mode == OPEN_SOURCE ? "source" : "reading";
}

int openModeByName(const std::string& name) {
    std::string lower;
    for (char c : name) {
        if (c != ' ' && c != '\t' && c != '\r') lower += (char)tolower((unsigned char)c);
    }
    return lower == "live" ? OPEN_LIVE : lower == "source" ? OPEN_SOURCE : OPEN_READING;
}

void saveSettings(const Settings& settings) {
    std::wstring path = getSettingsPath();
    if (path.empty()) return;

    std::ofstream file(path);
    if (!file) return;

    file << "[Settings]\n";
    file << "themeIndex=" << settings.themeIndex << "\n";
    if (!settings.themeName.empty()) file << "themeName=" << settings.themeName << "\n";
    file << "zoomFactor=" << settings.zoomFactor << "\n";
    file << "windowX=" << settings.windowX << "\n";
    file << "windowY=" << settings.windowY << "\n";
    file << "windowWidth=" << settings.windowWidth << "\n";
    file << "windowHeight=" << settings.windowHeight << "\n";
    file << "windowMaximized=" << (settings.windowMaximized ? 1 : 0) << "\n";
    file << "alwaysOnTop=" << (settings.alwaysOnTop ? 1 : 0) << "\n";
    file << "hasAskedFileAssociation=" << (settings.hasAskedFileAssociation ? 1 : 0) << "\n";
    file << "editorShowPreview=" << (settings.editorShowPreview ? 1 : 0) << "\n";
    file << "editorWordWrap=" << (settings.editorWordWrap ? 1 : 0) << "\n";
    file << "editHintsShown=" << settings.editHintsShown << "\n";
    file << "editorAssists=" << (settings.editorAssists ? 1 : 0) << "\n";
    file << "editorHighlight=" << (settings.editorHighlight ? 1 : 0) << "\n";
    file << "editorLive=" << (settings.editorLive ? 1 : 0) << "\n";
    file << "showWordCount=" << (settings.showWordCount ? 1 : 0) << "\n";
    file << "closeKeepsDrafts=" << (settings.closeKeepsDrafts ? 1 : 0) << "\n";
    file << "timestampFormat=" << settings.timestampFormat << "\n";
    file << "printMarginMm=" << settings.printMarginMm << "\n";
    if (!settings.pandocPath.empty()) {
        file << "pandocPath=" << settings.pandocPath << "\n";
    }
    if (!settings.plantumlPath.empty()) {
        file << "plantumlPath=" << settings.plantumlPath << "\n";
    }
    if (!settings.mathFont.empty()) {
        file << "mathFont=" << settings.mathFont << "\n";
    }
    if (!settings.cjkFont.empty()) {
        file << "cjkFont=" << settings.cjkFont << "\n";
    }
    if (!settings.uiFont.empty()) {
        file << "uiFont=" << settings.uiFont << "\n";
    }
    file << "followSystemTheme=" << (settings.followSystemTheme ? 1 : 0) << "\n";
    file << "lightThemeIndex=" << settings.lightThemeIndex << "\n";
    file << "darkThemeIndex=" << settings.darkThemeIndex << "\n";
    if (!settings.lightThemeName.empty()) file << "lightThemeName=" << settings.lightThemeName << "\n";
    if (!settings.darkThemeName.empty()) file << "darkThemeName=" << settings.darkThemeName << "\n";
    file << "folderSearchEnabled=" << (settings.folderSearchEnabled ? 1 : 0) << "\n";
    file << "tabSearchEnabled=" << (settings.tabSearchEnabled ? 1 : 0) << "\n";
    file << "browserFocusPath=" << (settings.browserFocusPath ? 1 : 0) << "\n";
    file << "openInTabs=" << (settings.openInTabs ? 1 : 0) << "\n";
    file << "reopenTabs=" << (settings.reopenTabs ? 1 : 0) << "\n";
    file << "keepDeletedTabs=" << (settings.keepDeletedTabs ? 1 : 0) << "\n";
    file << "showNotifications=" << (settings.showNotifications ? 1 : 0) << "\n";
    file << "readingWidthPct=" << settings.readingWidthPct << "\n";
    file << "zenWidthPct=" << settings.zenWidthPct << "\n";
    file << "readerLines=" << (settings.readerLines ? 1 : 0) << "\n";
    file << "verticalTabs=" << (settings.verticalTabs ? 1 : 0) << "\n";
    file << "headingRules=" << (settings.headingRules ? 1 : 0) << "\n";
    file << "strictLineBreaks=" << (settings.strictLineBreaks ? 1 : 0) << "\n";
    file << "escapeToExit=" << (settings.escapeToExit ? 1 : 0) << "\n";
    file << "searchNamesOnly=" << (settings.searchNamesOnly ? 1 : 0) << "\n";
    file << "wrapCode=" << (settings.wrapCode ? 1 : 0) << "\n";
    file << "middleClickScroll=" << (settings.middleClickScroll ? 1 : 0) << "\n";
    file << "foldSections=" << (settings.foldSections ? 1 : 0) << "\n";
    file << "foldOnOpen=" << (settings.foldOnOpen ? 1 : 0) << "\n";
    file << "openMode=" << openModeName(settings.openMode) << "\n";
    file << "tocOnLeft=" << (settings.tocOnLeft ? 1 : 0) << "\n";
    file << "tocPinned=" << (settings.tocPinned ? 1 : 0) << "\n";
    file << "browserPinned=" << (settings.browserPinned ? 1 : 0) << "\n";
    file << "tocWidth=" << settings.tocWidth << "\n";
    file << "browserWidth=" << settings.browserWidth << "\n";
    file << "language=" << settings.language << "\n";
    file << "keyProfile=" << settings.keyProfile << "\n";
    file << "checkUpdates=" << (settings.checkUpdates ? 1 : 0) << "\n";
    if (!settings.lastUpdateCheck.empty()) {
        file << "lastUpdateCheck=" << settings.lastUpdateCheck << "\n";
    }
    if (!settings.dismissedUpdate.empty()) {
        file << "dismissedUpdate=" << settings.dismissedUpdate << "\n";
    }

    // Remappable keys ("custom" profile), written with every save so the
    // section documents itself: change a value, restart Tinta
    file << "frontmatterTable=" << settings.frontmatter.table << "\n";
    file << "frontmatterShown=" << settings.frontmatter.shown << "\n";
    file << "frontmatterOther=" << settings.frontmatter.showOther << "\n";
    for (const auto& rule : settings.frontmatter.rules)
        file << "frontmatterRule=" << fm::encodeRule(rule) << "\n";

    file << "[Keys]\n";
    file << "; single letters/digits, Tab, Space, F1-F12, or one character\n";
    for (int i = 0; i < KEY_ACTION_COUNT; i++) {
        std::string value = keyIniName({KEY_ACTIONS[i].defaultKey, KEY_ACTIONS[i].isChar});
        for (const auto& kv : settings.keyOverrides) {
            if (kv.first == KEY_ACTIONS[i].name) { value = kv.second; break; }
        }
        file << KEY_ACTIONS[i].name << "=" << value << "\n";
    }

    if (!settings.sessionTabs.empty()) {
        // Open tabs from the last session, restored on the next plain launch
        file << "[Session]\n";
        file << "sessionActive=" << settings.sessionActive << "\n";
        for (const auto& tabPath : settings.sessionTabs) {
            file << "tab=" << tabPath << "\n";
        }
        for (const auto& tabPath : settings.sessionPinned) {
            file << "pinnedTab=" << tabPath << "\n";
        }
    }

    if (!settings.recentFiles.empty()) {
        // Recently opened files for the start page, most recent first
        file << "[Recent]\n";
        for (const auto& recent : settings.recentFiles) {
            file << "recent=" << recent.when << "|" << recent.path << "\n";
        }
    }

    if (!settings.readingPositions.empty()) {
        file << "[Positions]\n";
        for (const auto& pos : settings.readingPositions) {
            // Windows paths cannot contain '|'; the second field is the
            // per-document zoom (0 = none)
            file << "pos=" << pos.scrollY << "|" << pos.zoom << "|"
                 << pos.path << "\n";
        }
    }
}

void applyKeymap(App& app, const Settings& settings) {
    resolveKeymap(app.keymap, settings.keyProfile, settings.keyOverrides);
    app.keyProfile = settings.keyProfile;
}

void rememberReadingPosition(Settings& settings, const std::string& path,
                             float scrollY, float zoom) {
    if (path.empty()) return;
    auto& list = settings.readingPositions;
    for (size_t i = 0; i < list.size(); i++) {
        if (_stricmp(list[i].path.c_str(), path.c_str()) == 0) {
            if (zoom <= 0.0f) zoom = list[i].zoom;  // keep a known zoom
            list.erase(list.begin() + i);
            break;
        }
    }
    list.insert(list.begin(), {path, scrollY, zoom});
    if (list.size() > 50) list.resize(50);
}

void persistReadingPosition(const std::string& path, float scrollY,
                            float zoom) {
    if (path.empty()) return;
    Settings settings = loadSettings();
    rememberReadingPosition(settings, path, scrollY, zoom);
    saveSettings(settings);
}

// The editor assists toggle and the Source | Live pill persist
// immediately so fresh windows pick them up without waiting for this
// one's exit save
void persistEditorMode(const App& app) {
    Settings settings = loadSettings();
    settings.editorAssists = app.editorAssists;
    settings.editorHighlight = app.editorHighlight;
    settings.editorLive = app.editorLive;
    saveSettings(settings);
}

// The word count (#240) and "Close without asking" (#252) switches
// persist on their own the moment they change, and the exit save leaves
// them as on disk: an older window must not write back a value another
// window changed since
void persistWordCount(const App& app) {
    Settings settings = loadSettings();
    settings.showWordCount = app.showWordCount;
    saveSettings(settings);
}

// The view Markdown files open in (#322) is kept when picked, as
// openInTabs is: the next window started reads it from the file
void persistOpenMode(const App& app) {
    Settings settings = loadSettings();
    settings.openMode = app.openMode;
    saveSettings(settings);
}

void persistCloseKeepsDrafts(const App& app) {
    Settings settings = loadSettings();
    settings.closeKeepsDrafts = app.closeKeepsDrafts;
    saveSettings(settings);
}

// The date and time's format (#378) is kept when picked, and the exit save
// leaves the file's: one written into settings.ini by hand stays there
void persistTimestampFormat(const App& app) {
    Settings settings = loadSettings();
    settings.timestampFormat = app.timestampFormat;
    saveSettings(settings);
}

void persistPrintMargin(const App& app) {
    Settings settings = loadSettings();
    settings.printMarginMm = app.printMarginMm;
    saveSettings(settings);
}

// The results panel's scope chips (#246) keep their state for the next
// search and the next window
void persistSearchScopes(const App& app) {
    Settings settings = loadSettings();
    settings.folderSearchEnabled = app.folderSearchEnabled;
    settings.tabSearchEnabled = app.tabSearchEnabled;
    settings.searchNamesOnly = app.searchNamesOnly;
    saveSettings(settings);
}

// "Open files in tabs" persists the moment it is toggled: the join-or-
// spawn decision is made by the NEXT launched process reading
// settings.ini, so an exit-time save would leave every Explorer open on
// the old mode until all windows closed (#147 follow-up). The ini is the
// single source of truth for this flag - the exit save leaves it alone.
void persistOpenInTabs(const App& app) {
    Settings settings = loadSettings();
    settings.openInTabs = app.openInTabs;
    saveSettings(settings);
}

// "Reopen tabs from last time" (#323) is kept when toggled, as openInTabs
// is: the window that closes and the next one started both read the file
void persistReopenTabs(const App& app) {
    Settings settings = loadSettings();
    settings.reopenTabs = app.reopenTabs;
    saveSettings(settings);
}

// The title bar's pin is kept when pressed, as openInTabs is, so the next
// window opens on top or not as this one was left (#312)
void persistAlwaysOnTop(const App& app) {
    Settings settings = loadSettings();
    settings.alwaysOnTop = app.alwaysOnTop;
    saveSettings(settings);
}

// Start page recents: every successful document open moves (or inserts)
// its path at the head of the [Recent] list
void persistRecentFile(const std::string& path) {
    if (path.empty()) return;
    Settings settings = loadSettings();
    auto& list = settings.recentFiles;
    for (size_t i = 0; i < list.size(); i++) {
        if (_stricmp(list[i].path.c_str(), path.c_str()) == 0) {
            list.erase(list.begin() + i);
            break;
        }
    }
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER now;
    now.LowPart = ft.dwLowDateTime;
    now.HighPart = ft.dwHighDateTime;
    list.insert(list.begin(), {now.QuadPart, path});
    if (list.size() > 10) list.resize(10);
    saveSettings(settings);
}

void clearRecentFiles() {
    Settings settings = loadSettings();
    settings.recentFiles.clear();
    saveSettings(settings);
}

float findReadingPosition(const Settings& settings, const std::string& path) {
    for (const auto& pos : settings.readingPositions) {
        if (_stricmp(pos.path.c_str(), path.c_str()) == 0) return pos.scrollY;
    }
    return -1.0f;
}

float findReadingZoom(const Settings& settings, const std::string& path) {
    for (const auto& pos : settings.readingPositions) {
        if (_stricmp(pos.path.c_str(), path.c_str()) == 0) return pos.zoom;
    }
    return 0.0f;
}

namespace {

// Read settings.ini in a single Win32 ReadFile call into a stack buffer
// (falling back to heap only for unusually large files).
std::string_view readSettingsFileFast(const std::wstring& path,
                                      char* stackBuf, size_t stackCap,
                                      std::string& heapBuf) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 8LL * 1024 * 1024) {
        CloseHandle(h);
        return {};
    }
    const size_t total = static_cast<size_t>(sz.QuadPart);
    char* dst = stackBuf;
    if (total > stackCap) {
        heapBuf.resize(total);
        dst = heapBuf.data();
    }
    size_t got = 0;
    while (got < total) {
        DWORD chunk = 0;
        const DWORD want = static_cast<DWORD>(std::min<size_t>(total - got, 1u << 20));
        if (!ReadFile(h, dst + got, want, &chunk, nullptr) || chunk == 0) break;
        got += chunk;
    }
    CloseHandle(h);
    return std::string_view(dst, got);
}

bool parseIntPrefix(std::string_view sv, int& out) {
    // Match std::stoi leading-whitespace + prefix tolerance
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    auto res = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return res.ec == std::errc{};
}

bool parseIntExact(std::string_view sv, int& out) {
    auto res = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return res.ec == std::errc{} && res.ptr == sv.data() + sv.size();
}

bool parseFloatPrefix(std::string_view sv, float& out) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    auto res = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return res.ec == std::errc{};
}

bool parseFloatExact(std::string_view sv, float& out) {
    auto res = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return res.ec == std::errc{} && res.ptr == sv.data() + sv.size();
}

bool parseUllPrefix(std::string_view sv, unsigned long long& out) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1);
    auto res = std::from_chars(sv.data(), sv.data() + sv.size(), out);
    return res.ec == std::errc{};
}

}  // namespace

bool fastReadOpenInTabs() {
    std::wstring path = getSettingsPath();
    if (path.empty()) return true;
    char stackBuf[16384];
    std::string heapBuf;
    std::string_view data = readSettingsFileFast(path, stackBuf, sizeof(stackBuf), heapBuf);
    if (data.empty()) return true;
    // The last line that sets it stands, as it does for loadSettings()
    bool openInTabs = true;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t nl = data.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
            ? data.substr(pos) : data.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? data.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.size() >= 11 && line.compare(0, 11, "openInTabs=") == 0) {
            openInTabs = line.substr(11) == "1";
        }
    }
    return openInTabs;
}

Settings loadSettings() {
    Settings settings;
    std::wstring path = getSettingsPath();
    if (path.empty()) return settings;

    char stackBuf[16384];
    std::string heapBuf;
    std::string_view data = readSettingsFileFast(path, stackBuf, sizeof(stackBuf), heapBuf);
    if (data.empty()) return settings;

    bool sawKeyProfile = false, sawFrontmatterRules = false;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t nl = data.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
            ? data.substr(pos) : data.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? data.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line[0] == '[' || line[0] == ';') continue;

        size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;

        std::string_view key = line.substr(0, eq);
        std::string_view value = line.substr(eq + 1);

        if (key == "frontmatterShown") {
            settings.frontmatter.shown = value == "1";
        } else if (key == "frontmatterTable") {
            settings.frontmatter.table = value == "1";
        } else if (key == "frontmatterOther") {
            settings.frontmatter.showOther = value == "1";
        } else if (key == "frontmatterRule") {
            fm::Rule rule;
            if (fm::decodeRule(std::string(value), rule)) {
                if (!sawFrontmatterRules) { settings.frontmatter.rules.clear(); sawFrontmatterRules = true; }
                if (!fm::find(settings.frontmatter, rule.key) && settings.frontmatter.rules.size() < 256)
                    settings.frontmatter.rules.push_back(std::move(rule));
            }
        } else if (key == "themeIndex") {
            int idx = 0;
            if (parseIntPrefix(value, idx) && idx >= 0) settings.themeIndex = idx;
        } else if (key == "themeName") {
            settings.themeName.assign(value.data(), value.size());
        } else if (key == "lightThemeName") {
            settings.lightThemeName.assign(value.data(), value.size());
        } else if (key == "darkThemeName") {
            settings.darkThemeName.assign(value.data(), value.size());
        } else if (key == "zoomFactor") {
            float z = 0.0f;
            if (parseFloatPrefix(value, z) && z >= 0.5f && z <= 3.0f) settings.zoomFactor = z;
        } else if (key == "windowX") {
            int v = 0;
            if (parseIntPrefix(value, v)) settings.windowX = v;
        } else if (key == "windowY") {
            int v = 0;
            if (parseIntPrefix(value, v)) settings.windowY = v;
        } else if (key == "windowWidth") {
            int w = 0;
            if (parseIntPrefix(value, w) && w >= 200) settings.windowWidth = w;
        } else if (key == "windowHeight") {
            int h = 0;
            if (parseIntPrefix(value, h) && h >= 200) settings.windowHeight = h;
        } else if (key == "readingWidthPct") {
            int w = 0;
            if (parseIntPrefix(value, w) && w >= 30 && w <= 100) settings.readingWidthPct = w;
        } else if (key == "zenWidthPct") {
            int w = 0;
            if (parseIntPrefix(value, w) && w >= 30 && w <= 100) settings.zenWidthPct = w;
        } else if (key == "readerLines") {
            settings.readerLines = (value == "1");
        } else if (key == "verticalTabs") {
            settings.verticalTabs = (value == "1");
        } else if (key == "headingRules") {
            settings.headingRules = (value == "1");
        } else if (key == "strictLineBreaks") {
            settings.strictLineBreaks = (value != "0");
        } else if (key == "escapeToExit") {
            settings.escapeToExit = (value != "0");
        } else if (key == "searchNamesOnly") {
            settings.searchNamesOnly = (value == "1");
        } else if (key == "wrapCode") {
            settings.wrapCode = (value != "0");
        } else if (key == "middleClickScroll") {
            settings.middleClickScroll = (value != "0");
        } else if (key == "foldSections") {
            settings.foldSections = (value == "1");
        } else if (key == "foldOnOpen") {
            settings.foldOnOpen = (value == "1");
        } else if (key == "openMode") {
            settings.openMode = openModeByName(std::string(value));
        } else if (key == "tocOnLeft") {
            settings.tocOnLeft = (value == "1");
        } else if (key == "tocPinned") {
            settings.tocPinned = (value == "1");
        } else if (key == "browserPinned") {
            settings.browserPinned = (value == "1");
        } else if (key == "tocWidth" || key == "browserWidth") {
            float width = 0.0f;
            if (parseFloatExact(value, width) && std::isfinite(width) &&
                width >= (key == "tocWidth" ? 180.0f : 200.0f) && width <= 4000.0f) {
                if (key == "tocWidth") settings.tocWidth = width;
                else settings.browserWidth = width;
            }
        } else if (key == "language") {
            if (!value.empty()) settings.language.assign(value.data(), value.size());
        } else if (key == "keyProfile") {
            std::string valStr(value);
            if (valStr == "custom" || keyProfileIndexById(valStr) >= 0) {
                settings.keyProfile = std::move(valStr);
                sawKeyProfile = true;
            }
        } else if (key == "languageIndex") {
            int idx = 0;
            if (parseIntPrefix(value, idx)) {
                const char* ids[] = {"en", "zh", "ja", "ko"};
                settings.language = (idx >= 0 && idx < 4) ? ids[idx] : "auto";
            }
        } else if (key == "folderSearchEnabled") {
            settings.folderSearchEnabled = (value == "1");
        } else if (key == "tabSearchEnabled") {
            settings.tabSearchEnabled = (value == "1");
        } else if (key == "browserFocusPath") {
            settings.browserFocusPath = (value == "1");
        } else if (key == "openInTabs") {
            settings.openInTabs = (value == "1");
        } else if (key == "reopenTabs") {
            settings.reopenTabs = (value != "0");
        } else if (key == "keepDeletedTabs") {
            settings.keepDeletedTabs = (value == "1");
        } else if (key == "showNotifications") {
            settings.showNotifications = (value != "0");
        } else if (key == "checkUpdates") {
            settings.checkUpdates = (value == "1");
        } else if (key == "lastUpdateCheck") {
            settings.lastUpdateCheck.assign(value.data(), value.size());
        } else if (key == "dismissedUpdate") {
            settings.dismissedUpdate.assign(value.data(), value.size());
        } else if (key == "followSystemTheme") {
            settings.followSystemTheme = (value == "1");
        } else if (key == "lightThemeIndex") {
            int idx = 0;
            if (parseIntPrefix(value, idx) && idx >= 0) settings.lightThemeIndex = idx;
        } else if (key == "darkThemeIndex") {
            int idx = 0;
            if (parseIntPrefix(value, idx) && idx >= 0) settings.darkThemeIndex = idx;
        } else if (key == "windowMaximized") {
            settings.windowMaximized = (value == "1");
        } else if (key == "alwaysOnTop") {
            settings.alwaysOnTop = (value == "1");
        } else if (key == "hasAskedFileAssociation") {
            settings.hasAskedFileAssociation = (value == "1");
        } else if (key == "editorShowPreview") {
            settings.editorShowPreview = (value == "1");
        } else if (key == "editorWordWrap") {
            settings.editorWordWrap = (value == "1");
        } else if (key == "editHintsShown") {
            int shown = 0;
            if (parseIntExact(value, shown) && shown >= 0) settings.editHintsShown = shown;
        } else if (key == "editorAssists") {
            settings.editorAssists = (value == "1");
        } else if (key == "editorHighlight") {
            settings.editorHighlight = (value == "1");
        } else if (key == "editorLive") {
            settings.editorLive = (value == "1");
        } else if (key == "showWordCount") {
            settings.showWordCount = (value == "1");
        } else if (key == "closeKeepsDrafts") {
            settings.closeKeepsDrafts = (value == "1");
        } else if (key == "timestampFormat") {
            if (!value.empty()) settings.timestampFormat.assign(value.data(), value.size());
        } else if (key == "printMarginMm") {
            float mm = 0.0f;
            if (parseFloatExact(value, mm) && std::isfinite(mm) && mm >= 5.0f && mm <= 50.0f)
                settings.printMarginMm = mm;
        } else if (key == "pandocPath") {
            settings.pandocPath.assign(value.data(), value.size());
        } else if (key == "plantumlPath") {
            settings.plantumlPath.assign(value.data(), value.size());
        } else if (key == "mathFont") {
            settings.mathFont.assign(value.data(), value.size());
        } else if (key == "cjkFont") {
            settings.cjkFont.assign(value.data(), value.size());
        } else if (key == "uiFont") {
            settings.uiFont.assign(value.data(), value.size());
        } else if (key == "sessionActive") {
            int idx = 0;
            if (parseIntPrefix(value, idx) && idx >= 0) settings.sessionActive = idx;
        } else if (key == "tab") {
            if (!value.empty() && settings.sessionTabs.size() < 64) {
                settings.sessionTabs.emplace_back(value);
            }
        } else if (key == "pinnedTab") {
            if (!value.empty() && settings.sessionPinned.size() < 64) {
                settings.sessionPinned.emplace_back(value);
            }
        } else if (key == "recent") {
            // when(FILETIME)|path, most recent first
            size_t sep = value.find('|');
            if (sep != std::string_view::npos && sep + 1 < value.size() &&
                settings.recentFiles.size() < 10) {
                unsigned long long when = 0;
                std::string_view recentPath = value.substr(sep + 1);
                if (parseUllPrefix(value.substr(0, sep), when) && !recentPath.empty()) {
                    settings.recentFiles.push_back({when, std::string(recentPath)});
                }
            }
        } else if (key == "pos") {
            // New format: scrollY|zoom|path; legacy: scrollY|path
            size_t sep = value.find('|');
            if (sep != std::string_view::npos && sep + 1 < value.size()) {
                float y = 0.0f;
                if (parseFloatPrefix(value.substr(0, sep), y)) {
                    float zoom = 0.0f;
                    std::string_view documentPath = value.substr(sep + 1);
                    size_t sep2 = documentPath.find('|');
                    if (sep2 != std::string_view::npos && sep2 + 1 < documentPath.size()) {
                        if (parseFloatPrefix(documentPath.substr(0, sep2), zoom)) {
                            documentPath = documentPath.substr(sep2 + 1);
                        }
                    }
                    if (y >= 0.0f && !documentPath.empty()) {
                        settings.readingPositions.push_back({std::string(documentPath), y, zoom});
                    }
                }
            }
        } else {
            for (int i = 0; i < KEY_ACTION_COUNT; i++) {
                if (key == KEY_ACTIONS[i].name) {
                    settings.keyOverrides.emplace_back(std::string(key), std::string(value));
                    break;
                }
            }
        }
    }
    if (settings.readingPositions.size() > 50) settings.readingPositions.resize(50);

    // Migration from pre-profile builds (#77-era [Keys] only): users who
    // had customized any binding keep exactly what they had via the custom
    // profile; everyone else gets the Windows profile (':' and '?' stay
    // hardwired, so nothing they know stops working)
    if (!sawKeyProfile) {
        bool customized = false;
        for (const auto& kv : settings.keyOverrides) {
            for (int i = 0; i < KEY_ACTION_COUNT; i++) {
                if (kv.first == KEY_ACTIONS[i].name &&
                    kv.second != keyIniName({KEY_ACTIONS[i].defaultKey, KEY_ACTIONS[i].isChar})) {
                    customized = true;
                    break;
                }
            }
            if (customized) break;
        }
        settings.keyProfile = customized ? "custom" : "windows";
    }
    return settings;
}

// Packaged (MSIX/Store) installs declare file associations in AppxManifest.xml;
// runtime registry writes would only land in the package's virtual registry.
static bool isRunningPackaged() {
    UINT32 length = 0;
    return GetCurrentPackageFullName(&length, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
}

static bool hasRegisteredFileAssociation(std::wstring_view extension) {
    HKEY hKey;
    LONG result = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        L"Software\\Tinta\\Capabilities\\FileAssociations",
        0, KEY_READ, &hKey);
    if (result != ERROR_SUCCESS) return false;

    wchar_t value[64] = {};
    DWORD type = 0;
    DWORD size = sizeof(value);
    result = RegQueryValueExW(
        hKey, extension.data(), nullptr, &type,
        reinterpret_cast<BYTE*>(value), &size);
    RegCloseKey(hKey);
    return result == ERROR_SUCCESS &&
        type == REG_SZ &&
        wcscmp(value, L"Tinta.MarkdownFile") == 0;
}

bool registerFileAssociation() {
    // Get the path to the current executable
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);

    HKEY hKey;
    LONG result;
    const wchar_t* progId = L"Tinta.MarkdownFile";

    // Create ProgID entry in Classes
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\Tinta.MarkdownFile", 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result != ERROR_SUCCESS) return false;
    const wchar_t* desc = L"Tinta Document";
    RegSetValueExW(hKey, nullptr, 0, REG_SZ, (BYTE*)desc, (DWORD)((wcslen(desc) + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);

    // Create DefaultIcon entry
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\Tinta.MarkdownFile\\DefaultIcon", 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result != ERROR_SUCCESS) return false;
    std::wstring iconPath = exePath;
    iconPath += L",0";
    RegSetValueExW(hKey, nullptr, 0, REG_SZ, (BYTE*)iconPath.c_str(), (DWORD)((iconPath.length() + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);

    // Create shell\open\command entry
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\Tinta.MarkdownFile\\shell\\open\\command", 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result != ERROR_SUCCESS) return false;
    std::wstring command = L"\"";
    command += exePath;
    command += L"\" \"%1\"";
    RegSetValueExW(hKey, nullptr, 0, REG_SZ, (BYTE*)command.c_str(), (DWORD)((command.length() + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);

    // Register app capabilities (required for Windows 10/11)
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Tinta\\Capabilities", 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result != ERROR_SUCCESS) return false;
    const wchar_t* appName = L"Tinta";
    const wchar_t* appDesc = L"A fast, lightweight Markdown and Mermaid reader";
    RegSetValueExW(hKey, L"ApplicationName", 0, REG_SZ, (BYTE*)appName, (DWORD)((wcslen(appName) + 1) * sizeof(wchar_t)));
    RegSetValueExW(hKey, L"ApplicationDescription", 0, REG_SZ, (BYTE*)appDesc, (DWORD)((wcslen(appDesc) + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);

    // Register file associations in capabilities
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Tinta\\Capabilities\\FileAssociations", 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result != ERROR_SUCCESS) return false;
    for (std::wstring_view extension : DOCUMENT_FILE_EXTENSIONS) {
        result = RegSetValueExW(
            hKey, extension.data(), 0, REG_SZ, (BYTE*)progId,
            (DWORD)((wcslen(progId) + 1) * sizeof(wchar_t)));
        if (result != ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return false;
        }
    }
    RegCloseKey(hKey);

    // Add to RegisteredApplications
    result = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", 0, nullptr,
                              REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (result != ERROR_SUCCESS) return false;
    const wchar_t* capPath = L"Software\\Tinta\\Capabilities";
    RegSetValueExW(hKey, L"Tinta", 0, REG_SZ, (BYTE*)capPath, (DWORD)((wcslen(capPath) + 1) * sizeof(wchar_t)));
    RegCloseKey(hKey);

    for (std::wstring_view extension : DOCUMENT_FILE_EXTENSIONS) {
        std::wstring keyPath = L"Software\\Classes\\";
        keyPath.append(extension);
        keyPath += L"\\OpenWithProgids";
        result = RegCreateKeyExW(
            HKEY_CURRENT_USER, keyPath.c_str(), 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
        if (result != ERROR_SUCCESS) return false;
        result = RegSetValueExW(hKey, progId, 0, REG_NONE, nullptr, 0);
        RegCloseKey(hKey);
        if (result != ERROR_SUCCESS) return false;
    }

    // Notify shell of the change
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    return true;
}

void openDefaultAppsSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
}

void askAndRegisterFileAssociation(Settings& settings) {
    int lang = settingsLanguageIndex(settings);
    if (isRunningPackaged()) {
        // Store installs: the package manifest already registers the file
        // types, so only the "make default" choice is missing. Ask once per
        // install (settings.ini lives in the package's private AppData, so
        // it resets on uninstall) and deep-link straight to Tinta's page in
        // Settings > Default apps. Windows 10 ignores the query part and
        // opens the general Default Apps page instead.
        if (settings.hasAskedFileAssociation) return;
        int result = MessageBoxW(
            nullptr,
            tr(lang, "fileassoc.packaged.ask_body"),
            tr(lang, "fileassoc.packaged.title"),
            MB_YESNO | MB_ICONQUESTION);
        if (result == IDYES) {
            ShellExecuteW(nullptr, L"open",
                L"ms-settings:defaultapps?registeredAppUser=Tinta%20Markdown%20Viewer",
                nullptr, nullptr, SW_SHOWNORMAL);
        }
        settings.hasAskedFileAssociation = true;
        saveSettings(settings);
        return;
    }
    if (settings.hasAskedFileAssociation) {
        if (hasRegisteredFileAssociation(L".md") &&
            (!hasRegisteredFileAssociation(L".mmd") ||
             !hasRegisteredFileAssociation(L".puml") ||
             !hasRegisteredFileAssociation(L".plantuml")) &&
            !registerFileAssociation()) {
            MessageBoxW(
                nullptr,
                tr(lang, "fileassoc.add_new_failed_body"),
                tr(lang, "fileassoc.title"),
                MB_OK | MB_ICONWARNING);
        }
        return;
    }

    int result = MessageBoxW(
        nullptr,
        tr(lang, "fileassoc.ask_body"),
        tr(lang, "fileassoc.title"),
        MB_YESNO | MB_ICONQUESTION
    );

    if (result == IDYES) {
        if (registerFileAssociation()) {
            MessageBoxW(nullptr,
                       tr(lang, "fileassoc.done_body"),
                       tr(lang, "fileassoc.done_title"),
                       MB_OK | MB_ICONINFORMATION);
            openDefaultAppsSettings();
        } else {
            MessageBoxW(nullptr, tr(lang, "fileassoc.register_failed_body"),
                       tr(lang, "error.title"), MB_OK | MB_ICONWARNING);
        }
    }

    settings.hasAskedFileAssociation = true;
    saveSettings(settings);
}

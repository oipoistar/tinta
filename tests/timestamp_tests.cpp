// The date and time a key writes while editing (#378), as F5 does in Notepad:
// what a format's letters write, the key in the source, in Live, in a table's
// cell and in a sheet's card, and where the key and the format are picked.
//
// The key is a function key: every other one types. The shortcut editor's row
// for it takes no other, and settings.ini's line is held to the same.
#include "d2d_init.h"
#include "document.h"
#include "editor.h"
#include "frame_preview.h"
#include "i18n.h"
#include "input.h"
#include "keystroke.h"
#include "live_editor.h"
#include "overlays.h"
#include "render.h"
#include "search.h"
#include "settings.h"
#include "sheet_ui.h"
#include "tableedit.h"
#include "tabs.h"
#include "timestamp.h"
#include "utils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (ok) return;
    if (failures < 60) std::cerr << "FAIL timestamp: " << message << '\n';
    ++failures;
}

std::string readBytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void writeBytes(const fs::path& path, const std::string& bytes) { std::ofstream(path, std::ios::binary) << bytes; }

// --- The format ---------------------------------------------------------------

std::wstring windowsDate(const wchar_t* locale, DWORD flags, const SYSTEMTIME& when) {
    wchar_t text[128]{};
    GetDateFormatEx(locale, flags, &when, nullptr, text, 128, nullptr);
    return text;
}
std::wstring windowsTime(const wchar_t* locale, DWORD flags, const SYSTEMTIME& when) {
    wchar_t text[128]{};
    GetTimeFormatEx(locale, flags, &when, nullptr, text, 128);
    return text;
}

void formats() {
    SYSTEMTIME when{};  // Wednesday 30 December 2026, 15:04:09
    when.wYear = 2026;
    when.wMonth = 12;
    when.wDay = 30;
    when.wHour = 15;
    when.wMinute = 4;
    when.wSecond = 9;
    const struct {
        const wchar_t *format, *locale, *text;
        const char* what;
    } cases[] = {
        {L"yyyy-MM-dd HH:mm", L"en-US", L"2026-12-30 15:04", "the format it starts with"},
        {L"yyyy-MM-dd HH:mm", L"de-DE", L"2026-12-30 15:04", "the same in German"},
        // Windows counts these regions' years from elsewhere
        {L"yyyy-MM-dd HH:mm", L"th-TH", L"2026-12-30 15:04", "the same in Thai, not the year 2569"},
        {L"yyyy-MM-dd HH:mm", L"ar-SA", L"2026-12-30 15:04", "the same in Arabic, not the year 1448"},
        {L"HH:mm", L"en-US", L"15:04", "the time alone"},
        {L"H:m:s", L"en-US", L"15:4:9", "one letter is a number without its zero"},
        {L"HH:mm:ss", L"en-US", L"15:04:09", "seconds"},
        {L"h:mm tt", L"en-US", L"3:04 PM", "twelve hours with the region's PM"},
        {L"d/M/yy", L"de-DE", L"30/12/26", "a separator is written as it stands, not as the region's"},
        {L"dd.MM.yyyy HH.mm", L"en-US", L"30.12.2026 15.04", "points in both"},
        {L"HH:mm dd.MM.yyyy", L"en-US", L"15:04 30.12.2026", "the time first"},
        {L"dddd, d MMMM yyyy", L"en-US", L"Wednesday, 30 December 2026", "names"},
        {L"d. MMMM yyyy, HH:mm", L"de-DE", L"30. Dezember 2026, 15:04", "the region's names"},
        {L"d MMMM yyyy, HH:mm", L"ru-RU", L"30 \x0434\x0435\x043A\x0430\x0431\x0440\x044F 2026, 15:04",
         "a month beside its day in the form Russian gives it there"},
        {L"yyyy\x5E74M\x6708" L"d\x65E5", L"ja-JP", L"2026\x5E74" L"12\x6708" L"30\x65E5", "Japanese"},
        {L"yyyy-MM-dd'T'HH:mm:ss", L"en-US", L"2026-12-30T15:04:09", "a letter in quotes is itself"},
        {L"'day' d 'of' MMM", L"en-US", L"day 30 of Dec", "words in quotes"},
        {L"HH 'o''clock'", L"en-US", L"15 o'clock", "a doubled quote is one that is written"},
        {L"d 'o''clock' HH", L"en-US", L"30 o'clock 15", "in a date's picture too"},
        {L"yyyy 'left open", L"en-US", L"2026 left open", "a quote nobody closes runs to the end"},
        {L"HH''mm", L"en-US", L"1504", "empty quotes write nothing"},
        {L"[yyyy-MM-dd] #", L"en-US", L"[2026-12-30] #", "brackets and other marks are themselves"},
        {L"KW HH", L"en-US", L"KW 15", "letters no picture knows are themselves"},
        {L"", L"en-US", L"", "no format writes nothing"},
        {L"''", L"en-US", L"", "nor do empty quotes alone"},
    };
    for (const auto& c : cases) {
        const std::wstring text = timestampText(c.format, when, c.locale);
        check(text == c.text, std::string(c.what) + ": " + toUtf8(c.format) + " wrote \"" + toUtf8(text) + "\"");
    }
    for (const wchar_t* locale : {L"en-US", L"de-DE", L"ja-JP", L"ru-RU"}) {
        check(timestampText(L"short", when, locale) ==
                  windowsDate(locale, DATE_SHORTDATE, when) + L" " + windowsTime(locale, TIME_NOSECONDS, when),
              "short is the region's short date and its time without seconds in " + toUtf8(locale));
        check(timestampText(L"long", when, locale) == windowsDate(locale, DATE_LONGDATE, when),
              "long is the region's long date in " + toUtf8(locale));
    }
    // Every minute of a day, and a leap day
    when.wMonth = 2;
    when.wDay = 29;
    when.wYear = 2028;
    bool all = true;
    for (int minute = 0; minute < 24 * 60; ++minute) {
        when.wHour = (WORD)(minute / 60);
        when.wMinute = (WORD)(minute % 60);
        wchar_t want[32];
        swprintf_s(want, L"2028-02-29 %02d:%02d", minute / 60, minute % 60);
        all = all && timestampText(L"yyyy-MM-dd HH:mm", when) == want;
    }
    check(all, "each minute of a leap day in the user's own region");
}

// --- The key --------------------------------------------------------------------

// Presses the key and compares what is there with what a moment between just
// before and just after it would have written: the minute may turn meanwhile
template <typename Read, typename Want>
bool writes(App& app, Read read, Want want, unsigned vk = VK_F5) {
    const std::wstring before = timestampNow(app);
    keystroke(app, vk);
    const std::wstring after = timestampNow(app), text = read();
    return text == want(before) || text == want(after);
}

void place(App& app, const std::wstring& text, const std::vector<size_t>& carets) {
    app.editorText = text;
    rebuildLineStarts(app);
    app.editorExtraCarets.clear();
    for (size_t i = 0; i + 1 < carets.size(); ++i) {
        App::EditorCaret caret;
        caret.pos = caret.anchor = carets[i];
        app.editorExtraCarets.push_back(caret);
    }
    app.editorCursorPos = carets.back();
    app.editorSelStart = app.editorSelEnd = app.editorCursorPos;
    app.editorHasSelection = false;
    app.editorDesiredCol = -1;
    app.undoStack.clear();
    app.redoStack.clear();
}

void select(App& app, size_t from, size_t to) {
    app.editorSelStart = from;
    app.editorSelEnd = app.editorCursorPos = to;
    app.editorHasSelection = true;
}

const std::wstring kLog = L"# Log\n\nStarted: now\n\nEnded: now\n";

void inSource(App& app) {
    check(app.editMode && !editorLiveOn(app), "the source is open");
    auto text = [&] { return app.editorText; };
    const size_t first = kLog.find(L"now"), second = kLog.rfind(L"now");

    place(app, kLog, {first});
    app.editorDirty = false;
    check(writes(app, text, [&](const std::wstring& s) { return std::wstring(kLog).insert(first, s); }),
          "F5 writes the date and time at the caret");
    check(app.editorCursorPos == first + timestampNow(app).size() && !app.editorHasSelection && app.editorDirty,
          "the caret stands after it, and there is something to save");
    keystroke(app, 'Z', {true});
    check(app.editorText == kLog && app.editorCursorPos == first, "one undo takes it out");
    keystroke(app, 'Y', {true});
    check(app.editorText.size() == kLog.size() + timestampNow(app).size(), "and redo writes it again");

    // Typing around it is undone on its own
    place(app, kLog, {first});
    typeKeys(app, L"at ");
    keystroke(app, VK_F5);
    const std::wstring stamped = app.editorText;
    typeKeys(app, L" ok");
    keystroke(app, 'Z', {true});
    check(app.editorText == stamped, "what is typed after it is an undo of its own");
    keystroke(app, 'Z', {true});
    check(app.editorText == std::wstring(kLog).insert(first, L"at "), "and what was typed before it stays");

    // In place of a selection
    place(app, kLog, {first});
    select(app, first, first + 3);
    check(writes(app, text, [&](const std::wstring& s) { return std::wstring(kLog).replace(first, 3, s); }),
          "a selection gives way to it");
    keystroke(app, 'Z', {true});
    check(app.editorText == kLog, "and one undo brings it back");

    // At every caret
    place(app, kLog, {second, first});
    check(writes(app, text, [&](const std::wstring& s) {
              return std::wstring(kLog).insert(second, s).insert(first, s);
          }), "each of two carets gets one");
    keystroke(app, 'Z', {true});
    check(app.editorText == kLog, "with one undo for both");

    // The key alone: with another held it is some other shortcut
    for (KeyMods mods : {KeyMods{true, false, false}, KeyMods{false, true, false}, KeyMods{false, false, true},
                         KeyMods{true, true, false}}) {
        place(app, kLog, {first});
        keystroke(app, VK_F5, mods);
        check(app.editorText == kLog, "Ctrl, Shift or Alt with it writes nothing");
    }

    // The find bar has the keyboard while it is open, and the preview shows
    place(app, kLog, {first});
    openSearchInput(app, false);
    keystroke(app, VK_F5);
    check(app.editorText == kLog, "nothing is written behind the find bar");
    closeSearchInput(app);
    app.editorReadingPreview = true;
    keystroke(app, VK_F5);
    check(app.editorText == kLog, "nor behind the full-width preview");
    app.editorReadingPreview = false;
    app.confirmExitPending = true;
    keystroke(app, VK_F5);
    check(app.editorText == kLog, "nor under the unsaved-changes question");
    app.confirmExitPending = false;
    app.showSettings = true;
    keystroke(app, VK_F5);
    check(app.editorText == kLog, "nor under Settings");
    app.showSettings = false;

    // A format of the user's own, and one that comes to nothing
    app.timestampFormat = "'['HH:mm']'";
    place(app, kLog, {first});
    check(writes(app, text, [&](const std::wstring& s) { return std::wstring(kLog).insert(first, s); }) &&
              app.editorText[first] == L'[' && app.editorText[first + 6] == L']',
          "a format from settings.ini is written");
    app.timestampFormat = "''";
    place(app, kLog, {first});
    keystroke(app, VK_F5);
    check(app.editorText.size() == kLog.size() + 16 && app.editorText[first + 4] == L'-',
          "one that writes nothing gives the usual date and time");
    app.timestampFormat = TIMESTAMP_FORMATS[0];
}

void paintPage(App& app) {
    ensureLayoutComplete(app);
    app.renderTarget->BeginDraw();
    if (editorLiveOn(app)) renderLivePage(app);
    renderTableEditOverlay(app);
    check(SUCCEEDED(app.renderTarget->EndDraw()), "the page paints");
}

// The fixture opened, every "now" selected as Ctrl+D selects them, and saved
void inFile(App& app, const fs::path& path) {
    const std::string bytes = readBytes(path);
    check(bytes.find("\r\n") != std::string::npos && bytes.find("Last line: now") != std::string::npos,
          "the fixture has Windows line ends");
    app.editorLive = false;
    check(openDocumentInViewer(app, path.wstring()), "the fixture opens");

    // Reading, the key is no command
    const std::wstring page = app.docText;
    keystroke(app, VK_F5);
    check(!app.editMode && !app.showSearch && !app.showHelp && !app.showToc && app.docText == page &&
              readBytes(path) == bytes,
          "while reading F5 does nothing");

    enterEditMode(app);
    const std::wstring source = app.editorText;
    size_t count = 0;
    for (size_t at = source.find(L"now\n"); at != std::wstring::npos; at = source.find(L"now\n", at + 1)) ++count;
    const size_t last = source.rfind(L"now");
    place(app, source, {last});
    select(app, last, last + 3);
    auto stamped = [&](const std::wstring& s) { return std::wstring(source).replace(last, 3, s); };
    check(writes(app, [&] { return app.editorText; }, stamped), "the fixture's last word becomes the date and time");
    const std::wstring edited = app.editorText;
    saveEditorFile(app, app.hwnd);
    std::string want = bytes;
    want.replace(want.rfind("now"), 3, toUtf8(edited.substr(last, edited.size() - source.size() + 3)));
    check(readBytes(path) == want, "saved, the file differs in that word alone");

    // Ctrl+D finds the others: every one written with a single undo
    place(app, source, {last});
    select(app, last, last + 3);
    for (int i = 0; i < 40; ++i) keystroke(app, 'D', {true});
    const size_t carets = app.editorExtraCarets.size() + 1;
    check(carets >= count && carets >= 5, "Ctrl+D has every one of them: " + std::to_string(carets));
    keystroke(app, VK_F5);
    check(app.editorText.find(L"now,") == std::wstring::npos && app.editorText.find(L"now ") == std::wstring::npos &&
              app.editorText.size() == source.size() + carets * (timestampNow(app).size() - 3),
          "each becomes the date and time");
    keystroke(app, 'Z', {true});
    check(app.editorText == source, "and one undo brings all of them back");
    app.editorDirty = false;
}

App::TableCellRect cellAt(App& app, int row, int col) {
    ensureLayoutComplete(app);
    for (const auto& cell : app.tableCellRects)
        if (cell.row == row && cell.col == col) return cell;
    check(false, "the table has the cell");
    return {};
}

void inCell(App& app) {
    const std::wstring table = L"# Hours\n\n| Job | Start |\n|---|---|\n| Layout | now |\n";
    app.editorLive = false;
    app.editorShowPreview = true;
    restoreEditBuffer(app, table, false, 0, 0);
    app.layoutDirty = true;
    app.scrollY = app.targetScrollY = 0;
    paintPage(app);
    const auto cell = cellAt(app, 1, 1);
    const LPARAM at = MAKELPARAM((int)(documentViewportX(app) + cell.rect.left - app.scrollX + 10),
                                 (int)(cell.rect.top - app.scrollY + 12));
    handleMouseDown(app, app.hwnd, MK_LBUTTON, at);
    handleMouseUp(app, app.hwnd, 0, at);
    check(app.tableEditActive && app.tableEditText == L"now", "a click opens the cell");
    keystroke(app, 'A', {true});
    check(writes(app, [&] { return app.tableEditText; }, [](const std::wstring& s) { return s; }),
          "in an open cell F5 writes over what is selected");
    const std::wstring stamp = app.tableEditText;
    check(app.editorText == table, "the source waits for the cell");
    keystroke(app, 'Z', {true});
    check(app.tableEditText == L"now", "one undo takes it out of the cell");
    keystroke(app, 'Y', {true});
    keystroke(app, VK_RETURN);
    const size_t row = app.editorText.find(L"| Layout");
    check(!app.tableEditActive && app.editorText.find(stamp, row) != std::wstring::npos,
          "and Enter puts it in the table's row");
    app.editorDirty = false;
}

void inLive(App& app, const fs::path& path) {
    check(openDocumentInViewer(app, path.wstring()), "the fixture opens for Live");
    enterEditMode(app);
    setEditorLive(app, app.hwnd, true);
    check(editorLiveOn(app), "Live is on");
    const std::wstring source = app.editorText;
    // In a paragraph, a list, a quote, a table's row, code and the last line
    for (const wchar_t* before : {L"Started: **", L"the printer: ", L"*emphasis*: ", L"Quoted: ", L"| Layout | ",
                                  L"log entry: ", L"Last line: "}) {
        app.undoStack.clear();
        app.redoStack.clear();
        const size_t at = source.find(before) + wcslen(before);
        app.editorCursorPos = app.editorSelStart = app.editorSelEnd = at + 3;
        app.editorHasSelection = false;
        paintPage(app);
        const std::string where = toUtf8(before);
        check(writes(app, [&] { return app.editorText; },
                     [&](const std::wstring& s) { return std::wstring(source).insert(at + 3, s); }),
              "in Live F5 writes at the caret after \"" + where + "\"");
        keystroke(app, 'Z', {true});
        check(app.editorText == source, "with one undo, after \"" + where + "\"");
        select(app, at, at + 3);
        paintPage(app);
        check(writes(app, [&] { return app.editorText; },
                     [&](const std::wstring& s) { return std::wstring(source).replace(at, 3, s); }),
              "in Live a selection gives way to it after \"" + where + "\"");
        keystroke(app, 'Z', {true});
        check(app.editorText == source, "and comes back, after \"" + where + "\"");
    }
    keystroke(app, VK_F5, {false, true, false});
    check(app.editorText == source, "Shift+F5 writes nothing in Live");
    setEditorLive(app, app.hwnd, false);
    app.editorDirty = false;
}

void inSheet(App& app, const fs::path& dir) {
    using namespace sheetui;
    writeBytes(dir / "Log.md", "# Log\n\nStarted: ");
    writeBytes(dir / "Plan.smd",
               "# Plan\n\n- [Log](Log.md)\n\n```json canvas\n{\"nodes\":[{\"id\":\"log\",\"type\":\"file\","
               "\"file\":\"Log.md\",\"x\":0,\"y\":0,\"width\":320,\"height\":200}],\"edges\":[]}\n```\n");
    tabOpenPath(app, app.hwnd, toUtf8((dir / "Plan.smd").wstring()));
    SheetDoc* doc = activeSheet(app);
    check(doc && doc->model.nodes.size() == 1, "a sheet with a note opens");
    if (!doc || doc->model.nodes.empty()) return;
    doc->selected = {"log"};
    startEdit(app, *doc, SheetDoc::Edit::Card, "log");
    const std::wstring note = doc->edit.text;
    doc->edit.caret = doc->edit.anchor = note.size();
    check(writes(app, [&] { return doc->edit.text; }, [&](const std::wstring& s) { return note + s; }),
          "in a sheet's card F5 writes at the caret");
    const std::wstring stamp = doc->edit.text.substr(note.size());
    keystroke(app, 'Z', {true});
    check(doc->edit.text == note, "with one undo");
    keystroke(app, VK_F5);
    keystroke(app, VK_ESCAPE);
    check(readBytes(dir / "Log.md").find("Started: " + toUtf8(stamp).substr(0, 10)) != std::string::npos,
          "and the note's file has it");
}

// --- Where they are picked --------------------------------------------------------

LPARAM middle(const D2D1_RECT_F& r) {
    return MAKELPARAM((int)((r.left + r.right) / 2), (int)((r.top + r.bottom) / 2));
}
void click(App& app, const D2D1_RECT_F& r) {
    handleMouseDown(app, app.hwnd, MK_LBUTTON, middle(r));
    handleMouseUp(app, app.hwnd, 0, middle(r));
}
void frame(App& app, const fs::path& path, const std::function<void()>& draw) {
    check(saveFramePreview(app, path, draw), "frame saved: " + path.filename().string());
}
bool clickSetting(App& app, int action) {
    app.renderTarget->BeginDraw();
    renderSettingsOverlay(app);
    app.renderTarget->EndDraw();
    for (const auto& hit : app.settingsHits) {
        if (hit.second != action) continue;
        const D2D1_RECT_F box = hit.first;
        click(app, box);
        return true;
    }
    return false;
}
int rowsOffered(App& app) {
    app.renderTarget->BeginDraw();
    renderSettingsOverlay(app);
    app.renderTarget->EndDraw();
    return (int)std::count_if(app.settingsHits.begin(), app.settingsHits.end(),
                              [](const auto& hit) { return hit.second >= SET_STAMP_PICK_BASE && hit.second < 3000; });
}

void openEditorPage(App& app) {
    app.showSettings = true;
    app.settingsAnimation = 1.0f;
    app.settingsSection = 2;
    app.settingsScroll = 0.0f;
}

void inSettings(App& app, const fs::path& out) {
    Settings settings = loadSettings();
    check(settings.timestampFormat == TIMESTAMP_FORMATS[0] && app.timestampFormat == TIMESTAMP_FORMATS[0],
          "a settings.ini without the line has the usual format");
    settings.zenWidthPct = 77;
    saveSettings(settings);

    openEditorPage(app);
    check(rowsOffered(app) == 0 && clickSetting(app, SET_STAMP_DROPDOWN) && app.settingsStampOpen,
          "Settings, Editor has the format's list");
    check(rowsOffered(app) == TIMESTAMP_FORMAT_COUNT, "with the formats it offers");
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        frame(app, out / (std::string("settings-") + (theme ? "dark" : "light") + ".png"),
              [&] { renderSettingsOverlay(app); });
    }
    applyTheme(app, 0);
    check(clickSetting(app, SET_STAMP_PICK_BASE + 2) && !app.settingsStampOpen && app.timestampFormat == "HH:mm",
          "a click picks one and closes the list");
    settings = loadSettings();
    check(settings.timestampFormat == "HH:mm" && settings.zenWidthPct == 77, "it is kept at once, and alone");

    // One of the user's own stands in the list with them, and picking it
    // changes nothing
    settings.timestampFormat = "d MMMM yyyy";
    saveSettings(settings);
    app.timestampFormat = loadSettings().timestampFormat;
    check(app.timestampFormat == "d MMMM yyyy", "a format written into settings.ini is read");
    clickSetting(app, SET_STAMP_DROPDOWN);
    check(rowsOffered(app) == TIMESTAMP_FORMAT_COUNT + 1, "and is a row of its own in the list");
    frame(app, out / "settings-own-format.png", [&] { renderSettingsOverlay(app); });
    check(clickSetting(app, SET_STAMP_PICK_BASE + TIMESTAMP_FORMAT_COUNT) && !app.settingsStampOpen &&
              app.timestampFormat == "d MMMM yyyy" && loadSettings().timestampFormat == "d MMMM yyyy",
          "which stays as it is when picked");

    // The longest of them, in a window short and narrow: the list stays in it
    const int width = app.width, height = app.height;
    for (const char* language : {"en", "de", "ru"}) {
        app.currentLanguageIndex = languageIndexById(language);
        app.timestampFormat = "long";
        app.width = 650;
        app.height = 560;
        openEditorPage(app);
        rowsOffered(app);  // measures the page, so that it can scroll
        app.settingsScroll = app.settingsScrollMax;
        const std::string name = std::string("a short window in ") + language;
        check(clickSetting(app, SET_STAMP_DROPDOWN) && rowsOffered(app) == TIMESTAMP_FORMAT_COUNT,
              name + ": the list opens");
        for (const auto& hit : app.settingsHits) {
            if (hit.second < SET_STAMP_PICK_BASE) continue;
            check(hit.first.left >= 0 && hit.first.right <= 650 && hit.first.top >= 0 && hit.first.bottom <= 560,
                  name + ": every format is in the window");
        }
        frame(app, out / (std::string("settings-short-") + language + ".png"), [&] { renderSettingsOverlay(app); });
        app.settingsStampOpen = false;
    }
    app.currentLanguageIndex = languageIndexById("en");
    app.width = width;
    app.height = height;
    app.timestampFormat = "d MMMM yyyy";
    openEditorPage(app);

    // Another click closes the list, as it does the page's others
    clickSetting(app, SET_STAMP_DROPDOWN);
    clickSetting(app, SET_SECTION_GENERAL);
    check(!app.settingsStampOpen, "another section closes the list");
    app.showSettings = false;
    app.timestampFormat = TIMESTAMP_FORMATS[0];
    settings = loadSettings();
    settings.timestampFormat = TIMESTAMP_FORMATS[0];
    saveSettings(settings);
}

bool armRow(App& app, int action) {
    app.renderTarget->BeginDraw();
    renderShortcutEditor(app);
    app.renderTarget->EndDraw();
    for (const auto& hit : app.shortcutHits) {
        if (hit.second != action) continue;
        const D2D1_RECT_F box = hit.first;
        click(app, box);
        return app.shortcutEditorRow == action;
    }
    return false;
}

void inShortcuts(App& app, const fs::path& out) {
    const std::wstring source = kLog;
    auto windows = [&] {
        Settings s;
        s.keyProfile = "windows";
        app.keyOverrides.clear();
        applyKeymap(app, s);
        app.showShortcutEditor = true;
        app.shortcutEditorRow = -1;
    };
    // One key changed in the Windows profile: the others stay as shown
    windows();
    check(armRow(app, KA_TOC), "a click on a row waits for its key");
    keystroke(app, 'I');
    check(app.keyProfile == "custom" && app.keymap[KA_TOC].key == 'I' && app.shortcutEditorRow == -1,
          "the next key is the action's");
    KeyBinding stock[KEY_ACTION_COUNT];
    resolveKeymap(stock, "windows", {});
    bool others = true;
    for (int i = 0; i < KEY_ACTION_COUNT; ++i) {
        if (i == KA_TOC) continue;
        others = others && app.keymap[i].key == stock[i].key && app.keymap[i].isChar == stock[i].isChar;
    }
    check(others, "and the Windows profile's other keys stay: E edits and F1 is Help");
    // They come back from settings.ini as they were
    Settings settings = loadSettings();
    settings.keyProfile = app.keyProfile;
    settings.keyOverrides = app.keyOverrides;
    saveSettings(settings);
    settings = loadSettings();
    KeyBinding read[KEY_ACTION_COUNT];
    resolveKeymap(read, settings.keyProfile, settings.keyOverrides);
    bool same = true;
    for (int i = 0; i < KEY_ACTION_COUNT; ++i)
        same = same && read[i].key == app.keymap[i].key && read[i].isChar == app.keymap[i].isChar;
    check(same && readBytes(getSettingsPath()).find("timestamp=F5") != std::string::npos,
          "settings.ini keeps them all, the date's among them");

    // The date and time's row takes a function key and nothing else
    windows();
    check(armRow(app, KA_TIMESTAMP), "the date and time has a row");
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        frame(app, out / (std::string("shortcuts-") + (theme ? "dark" : "light") + ".png"),
              [&] { renderShortcutEditor(app); });
    }
    applyTheme(app, 0);
    keystroke(app, 'G');
    keystroke(app, VK_OEM_2, {false, true, false});
    keystroke(app, VK_SPACE);
    keystroke(app, VK_F1);  // Help's, also while editing
    keystroke(app, VK_F10);  // the application menu's
    check(app.shortcutEditorRow == KA_TIMESTAMP && app.keymap[KA_TIMESTAMP].key == VK_F5 && app.keyProfile == "windows",
          "a letter, a mark, Space, Help's F1 and F10 leave it waiting");
    keystroke(app, VK_F8);
    check(app.shortcutEditorRow == -1 && app.keymap[KA_TIMESTAMP].key == VK_F8 && app.keymap[KA_EDIT].key == 'E' &&
              app.keymap[KA_HELP].key == VK_F1,
          "F8 is taken, and E and F1 stay");
    app.showShortcutEditor = false;

    place(app, source, {source.size()});
    keystroke(app, VK_F5);
    check(app.editorText == source, "F5 writes nothing any more");
    check(writes(app, [&] { return app.editorText; }, [&](const std::wstring& s) { return source + s; }, VK_F8),
          "F8 does");
    // F3 is the next match's unless the date and time has it
    app.keymap[KA_TIMESTAMP] = {VK_F3};
    place(app, source, {source.size()});
    check(writes(app, [&] { return app.editorText; }, [&](const std::wstring& s) { return source + s; }, VK_F3) &&
              !app.showSearch,
          "on F3 it is written, and no search opens");
    keystroke(app, VK_F3, {false, true, false});
    check(app.showSearch, "Shift+F3 still finds");
    closeSearchInput(app);

    // A window too short for the dialog: its rows draw closer
    windows();
    const int height = app.height;
    for (int h : {900, 560, 420}) {
        app.height = h;
        app.renderTarget->BeginDraw();
        renderShortcutEditor(app);
        app.renderTarget->EndDraw();
        int rows = 0;
        bool shown = true;
        for (const auto& hit : app.shortcutHits) {
            rows += hit.second < KEY_ACTION_COUNT;
            shown = shown && hit.first.top >= 0 && hit.first.bottom <= h;
        }
        check(rows == KEY_ACTION_COUNT && (shown || h < 500 * app.contentScale),
              "every action has its row in a window " + std::to_string(h) + " high");
        frame(app, out / ("shortcuts-" + std::to_string(h) + "-high.png"), [&] { renderShortcutEditor(app); });
    }
    app.height = height;
    app.showShortcutEditor = false;
    windows();
    app.showShortcutEditor = false;
    app.editorDirty = false;
}

void helpNames(App& app, const fs::path& out) {
    app.showHelp = true;
    app.helpAnimation = 1.0f;
    app.helpScroll = 0.0f;
    frame(app, out / "help.png", [&] { renderHelpOverlay(app); });
    app.showHelp = false;
}
}  // namespace

int runTimestampTests(const char* fixture) {
    formats();

    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Timestamp tests", WS_POPUP, 0, 0, 1050, 900, nullptr, nullptr,
                               nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1050;
    app.height = 900;
    updateTextFormats(app);
    updateOverlayFormats(app);
    loadLanguageOverrides();  // German and Russian
    Settings settings;
    settings.keyProfile = "windows";
    applyKeymap(app, settings);
    applyTheme(app, 0);

    std::error_code ec;
    const fs::path dir = fs::current_path() / "documents", out = fs::current_path() / "frames";
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    fs::create_directories(out, ec);
    const fs::path doc = dir / "Log of a day.md";
    std::string bytes = readBytes(fixture);
    bytes.erase(std::remove(bytes.begin(), bytes.end(), '\r'), bytes.end());
    for (size_t at = 0; (at = bytes.find('\n', at)) != std::string::npos; at += 2) bytes.insert(at, 1, '\r');
    writeBytes(doc, bytes);

    tabsInit(app);
    inFile(app, doc);
    inSource(app);
    inCell(app);
    writeBytes(doc, bytes);
    exitEditMode(app);
    inLive(app, doc);
    exitEditMode(app);
    enterEditMode(app);
    inShortcuts(app, out);
    exitEditMode(app);
    inSettings(app, out);
    helpNames(app, out);
    inSheet(app, dir);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    std::cout << "Timestamp: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

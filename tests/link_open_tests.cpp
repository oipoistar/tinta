// Links a document may have the shell open (input.h, linkOpening). A click
// handed the address to ShellExecute as written: a program by its path or by
// its bare name, a script beside the document, a file on a server the
// document chose, any registered program's own address. Checked here: what
// each kind of address is read as, and through the mouse and key handlers
// what opens at once, what asks first and what the dialog's answer does. The
// shell is not called: the test takes what would go to it.
#include "d2d_init.h"
#include "editor.h"
#include "frame_preview.h"
#include "input.h"
#include "keystroke.h"
#include "overlays.h"
#include "render.h"
#include "settings.h"
#include "tabs.h"
#include "utils.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

int failures = 0;
void check(bool ok, const std::string& message) {
    if (!ok) {
        std::cerr << "FAIL link opening: " << message << '\n';
        ++failures;
    }
}

std::wstring normal(const wchar_t* path) { return fs::path(path).lexically_normal().wstring(); }

// What an address is read as, for a document in C:/notes
void reads(const char* address, LinkKind kind, bool ask, const wchar_t* target = nullptr, const wchar_t* folder = L"C:/notes") {
    const LinkOpening opening = linkOpening(address, normal(folder));
    const std::string name = std::string(1, '"') + address + '"';
    check(opening.kind == kind, name + " is read as the kind it is");
    check(opening.ask == ask, name + (ask ? " asks first" : " opens without asking"));
    if (target && kind == LinkKind::Path) {
        check(opening.target == normal(target), name + " is the file " + toUtf8(normal(target)) + ": " + toUtf8(opening.target));
    }
    if (target && kind != LinkKind::Path) check(opening.target == target, name + " goes to the shell as written");
}

void rules() {
    reads("https://example.com/a?b=1#c", LinkKind::Web, false, L"https://example.com/a?b=1#c");
    reads("HTTP://Example.com", LinkKind::Web, false);
    reads("  mailto:someone@example.com ", LinkKind::Web, false, L"mailto:someone@example.com");
    // Any other program's own address
    for (const char* address : {"ms-settings:display", "vscode://file/c:/x", "zotero://select/items/1", "obsidian://open?vault=a",
                                "shell:startup", "javascript:alert(1)"}) {
        reads(address, LinkKind::Address, true);
    }
    // Programs and scripts: by path, beside the document, and by a bare name
    reads("C:/Windows/System32/calc.exe", LinkKind::Path, true, L"C:/Windows/System32/calc.exe");
    reads("notepad.exe", LinkKind::Path, true, L"C:/notes/notepad.exe");
    for (const char* address : {"run.cmd", "tools/install.bat", "a.lnk", "setup.msi", "page.hta", "x.vbs", "x.js", "x.scr", "x.com"}) {
        reads(address, LinkKind::Path, true);
    }
    // Documents open in their own application
    reads("report.pdf", LinkKind::Path, false, L"C:/notes/report.pdf");
    reads("report%20final.pdf#page=3", LinkKind::Path, false, L"C:/notes/report final.pdf");
    reads("../other/data.csv", LinkKind::Path, false, L"C:/other/data.csv");
    reads("D:/shared/deck.pptx", LinkKind::Path, false, L"D:/shared/deck.pptx");
    reads("file:///C:/notes/a%20b.pdf", LinkKind::Path, false, L"C:/notes/a b.pdf");
    reads("file:///C:/Windows/System32/calc.exe", LinkKind::Path, true, L"C:/Windows/System32/calc.exe");
    for (const char* address : {"photo.png", "notes.txt", "sheet.xlsx", "movie.mp4", "folder/inner"}) {
        reads(address, LinkKind::Path, false);
    }
    // A server the document chose asks, whatever the file; its own does not
    reads("//server/share/doc.pdf", LinkKind::Path, true, L"//server/share/doc.pdf");
    reads("file://server/share/doc.pdf", LinkKind::Path, true, L"//server/share/doc.pdf");
    check(linkOpening("//server/share/doc.pdf", normal(L"C:/notes")).remote, "a file on another server is one not to look for");
    reads("//server/share/doc.pdf", LinkKind::Path, false, L"//server/share/doc.pdf", L"//server/share/docs");
    reads("//other/share/doc.pdf", LinkKind::Path, true, nullptr, L"//server/share/docs");
    reads("tool.exe", LinkKind::Path, true, L"//server/share/docs/tool.exe", L"//server/share/docs");
    // Nothing to open
    reads("", LinkKind::None, false);
    reads("   ", LinkKind::None, false);
    check(linkOpening("report.pdf", L"").kind == LinkKind::None, "a name alone with no document folder opens nothing");
}

// A click on the link whose address holds `part`, through the mouse handlers
bool clickLink(App& app, const std::string& part) {
    ensureLayoutComplete(app);
    for (const auto& link : app.linkRects) {
        if (link.url.find(part) == std::string::npos) continue;
        if (link.bounds.bottom - app.scrollY > app.height - 100.0f) {
            // Further down the page: scrolled to first
            app.pendingScrollRestore = -1.0f;
            app.scrollY = app.targetScrollY = std::max(0.0f, std::min(link.bounds.top - 300.0f, app.contentHeight - app.height));
        }
        const int x = (int)((link.bounds.left + link.bounds.right) / 2);
        const int y = (int)((link.bounds.top + link.bounds.bottom) / 2 - app.scrollY);
        handleMouseMove(app, app.hwnd, MAKELPARAM(x, y));
        handleMouseDown(app, app.hwnd, MK_LBUTTON, MAKELPARAM(x, y));
        handleMouseUp(app, app.hwnd, 0, MAKELPARAM(x, y));
        return true;
    }
    return false;
}

// The text of each link whose address holds `part`: where it is and the
// colour it is drawn in
struct LinkLook {
    D2D1_RECT_F bounds{};
    D2D1_COLOR_F color{};
};
std::vector<LinkLook> linkLooks(App& app, const std::string& part) {
    ensureLayoutComplete(app);
    std::vector<LinkLook> looks;
    for (const auto& link : app.linkRects) {
        if (link.url.find(part) == std::string::npos) continue;
        for (const auto& run : app.layoutTextRuns) {
            if (run.bounds.left >= link.bounds.left - 0.5f && run.bounds.left < link.bounds.right &&
                run.bounds.top < link.bounds.bottom && run.bounds.bottom > link.bounds.top) {
                looks.push_back({link.bounds, run.color});
                break;
            }
        }
    }
    return looks;
}
bool sameColor(D2D1_COLOR_F a, D2D1_COLOR_F b) {
    return std::fabs(a.r - b.r) < 0.003f && std::fabs(a.g - b.g) < 0.003f && std::fabs(a.b - b.b) < 0.003f &&
           std::fabs(a.a - b.a) < 0.003f;
}
bool samePlace(D2D1_RECT_F a, D2D1_RECT_F b) {
    return std::fabs(a.left - b.left) < 0.5f && std::fabs(a.top - b.top) < 0.5f && std::fabs(a.right - b.right) < 0.5f &&
           std::fabs(a.bottom - b.bottom) < 0.5f;
}
// Every link that holds `part` is drawn in `color`; and there are `count`
// at least (a narrow page can wrap one onto two lines)
bool drawnIn(App& app, const std::string& part, D2D1_COLOR_F color, size_t count) {
    const auto looks = linkLooks(app, part);
    bool all = looks.size() >= count;
    for (const auto& look : looks) all = all && sameColor(look.color, color);
    return all;
}

void clicks(App& app, const char* fixture, const fs::path& out) {
    const fs::path dir = fs::current_path() / "link-opening";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "pics", ec);
    const fs::path doc = dir / "Links.md";
    fs::copy_file(fixture, doc, ec);
    check(!ec, "the fixture copies");
    std::ofstream(dir / "report.pdf", std::ios::binary) << "%PDF-1.4\n";
    std::ofstream(dir / "run.cmd", std::ios::binary) << "@echo off\n";

    std::vector<std::wstring> opened;
    shellOpenHook() = [&](const std::wstring& what) {
        opened.push_back(what);
        if (what != L"https://example.com/tinta") return;
        // The shell can pump mouse messages before the browser appears (#368).
        check(!app.selecting && !app.mouseDown && GetCapture() != app.hwnd,
              "the click has ended before the shell starts");
        const size_t focus = app.selFocus;
        handleMouseMove(app, app.hwnd, MAKELPARAM(120, 5));
        check(app.selFocus == focus && !app.hasSelection && !app.selAutoScrollVel,
              "moving during launch cannot extend a selection");
    };
    auto asks = [&](const std::wstring& target) {
        return app.createRefPending && app.createRefOpens && toWide(app.createRefPath) == target && opened.empty();
    };

    tabsInit(app);
    check(openDocumentInViewer(app, doc.wstring()), "the fixture opens");
    // No link has been opened yet: each is in the link colour
    const auto web = linkLooks(app, "example.com");
    const D2D1_COLOR_F unvisited = web.empty() ? app.theme.link : web[0].color;
    const D2D1_COLOR_F visited = themeVisitedLinkColor(app.theme, unvisited);
    check(web.size() == 2 && app.visitedLinks.empty() && drawnIn(app, "example.com", unvisited, 2) &&
              drawnIn(app, "report.pdf", unvisited, 2),
          "links not opened yet are all in the link colour, in the table, the list and the quote");
    check(!sameColor(visited, unvisited) && visited.r + visited.g + visited.b < unvisited.r + unvisited.g + unvisited.b,
          "on a light page the visited colour is darker than the link colour");

    // Opened at once
    check(clickLink(app, "example.com") && opened.size() == 1 && opened[0] == L"https://example.com/tinta" && !app.createRefPending,
          "a web address opens at a click");
    opened.clear();
    // From then on it is visited, wherever the page has it, in the same place
    check(drawnIn(app, "example.com", visited, 2), "a web address opened is drawn in the visited colour, in the table and in the quote");
    {
        const auto seen = linkLooks(app, "example.com");
        check(seen.size() == 2 && samePlace(seen[0].bounds, web[0].bounds) && samePlace(seen[1].bounds, web[1].bounds),
              "a visited link stays where it was: only its colour changes");
    }
    check(drawnIn(app, "report.pdf", unvisited, 2), "a link not opened keeps the link colour");
    check(clickLink(app, "report.pdf") && opened.size() == 1 && opened[0] == (dir / "report.pdf").wstring() && !app.createRefPending,
          "a document beside the file opens in its own application, by its full path");
    opened.clear();
    check(drawnIn(app, "report.pdf", visited, 2), "a file opened is visited too, in the table and in the list");
    check(app.visitedLinks.size() == 2 && !linkVisited(app, "#links-a-document-may-open") && !linkVisited(app, "tinta:folder-sheet"),
          "each is kept once; a jump inside the page and Tinta's own chips never are visited");
    check(clickLink(app, "pics") && opened.size() == 1 && opened[0] == (dir / "pics").wstring() && !app.createRefPending, "a folder opens");
    opened.clear();

    // A script beside the document: asked, and Esc opens nothing
    check(clickLink(app, "run.cmd") && asks((dir / "run.cmd").wstring()), "a script beside the document asks first, with its full path");
    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        for (int width : {1050, 560}) {
            app.width = width;
            app.layoutDirty = true;
            ensureLayoutComplete(app);
            // Light and dark, wide and narrow: what was opened is visited,
            // beside a link that was not (another program's address)
            const auto plain = linkLooks(app, "ms-settings");
            const std::string where = "theme " + std::to_string(theme) + " at " + std::to_string(width) + ": ";
            check(!plain.empty() && !sameColor(themeVisitedLinkColor(app.theme, plain[0].color), plain[0].color) &&
                      drawnIn(app, "example.com", themeVisitedLinkColor(app.theme, plain[0].color), 2) &&
                      drawnIn(app, "report.pdf", themeVisitedLinkColor(app.theme, plain[0].color), 2),
                  where + "opened links are in the visited colour, the others in the link colour");
            const fs::path file = out / ("open-link-theme" + std::to_string(theme) + "-" + std::to_string(width) + ".png");
            check(saveFramePreview(app, file, [&] { renderCreateRefDialog(app); }), "frame saved: " + file.filename().string());
        }
    }
    applyTheme(app, 0);
    app.width = 1050;
    app.layoutDirty = true;
    keystroke(app, VK_ESCAPE);
    check(!app.createRefPending && !app.createRefOpens && opened.empty(), "Esc closes the dialog and opens nothing");
    check(drawnIn(app, "run.cmd", unvisited, 1), "a link whose dialog was cancelled opened nothing and is not visited");
    // And Enter opens it (a press soon after another on the same spot is a double-click)
    Sleep(GetDoubleClickTime() + 30);
    check(clickLink(app, "run.cmd") && asks((dir / "run.cmd").wstring()), "the script asks again");
    keystroke(app, VK_RETURN);
    check(!app.createRefPending && opened.size() == 1 && opened[0] == (dir / "run.cmd").wstring(), "Enter opens what was asked about");
    check(drawnIn(app, "run.cmd", visited, 1), "and its link is visited then");
    opened.clear();
    check(!fs::exists(dir / "run.cmd.md") && fs::file_size(dir / "run.cmd") == 10, "nothing is created or changed by the dialog");

    // A bare name is a file beside the document, and there is none
    check(clickLink(app, "notepad.exe") && opened.empty() && !app.createRefPending, "a program's bare name opens nothing: no such file is beside the document");
    // A program by its path, another program's address, a file on a server
    check(clickLink(app, "calc.exe") && asks(normal(L"C:/Windows/System32/calc.exe")), "a program asks first");
    keystroke(app, VK_ESCAPE);
    check(clickLink(app, "ms-settings") && asks(L"ms-settings:display"), "another program's address asks first, shown as written");
    keystroke(app, VK_ESCAPE);
    check(clickLink(app, "tinta-test-server") && asks(normal(L"//tinta-test-server.invalid/share/tool.exe")), "a file on a server the document chose asks first");
    keystroke(app, VK_ESCAPE);
    check(opened.empty() && !app.createRefPending, "none of them opened");

    // The dialog's other question is as it was: a missing text file is offered to be created
    app.hoveredLink = "fileref-missing:" + toUtf8((dir / "not-there.md").wstring());
    handleMouseUp(app, app.hwnd, 0, MAKELPARAM(100, 100));
    check(app.createRefPending && !app.createRefOpens, "a missing file's link still asks to create it");
    keystroke(app, VK_ESCAPE);
    check(!app.createRefPending && !fs::exists(dir / "not-there.md"), "and Esc creates nothing");
    shellOpenHook() = nullptr;
}

// A link is visited by the file it opened, not by its text: a note that is
// not there never is, and one name in two folders is two notes
void visitedFiles(App& app, const char* fixture) {
    const fs::path from = fs::path(fixture).parent_path();
    const fs::path dir = fs::current_path() / "visited-files";
    const fs::path other = dir / "link-opening-other";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "pics", ec);
    fs::copy(from / "link-opening-other", other, fs::copy_options::recursive, ec);
    check(!ec, "the other folder copies");
    fs::create_directories(other / "pics", ec);
    fs::copy_file(fixture, dir / "Links.md", ec);
    check(!ec, "the fixture copies again");
    fs::copy_file(from / "link-opening-note.md", dir / "link-opening-note.md", ec);
    check(!ec, "the note copies");

    size_t shellOpened = 0;
    shellOpenHook() = [&](const std::wstring&) { ++shellOpened; };
    app.visitedLinks.clear();
    auto show = [&](const fs::path& file) {
        check(openDocumentInViewer(app, file.wstring()) && !app.editMode, "opens in the reader: " + file.filename().string());
        app.pendingScrollRestore = -1.0f;
        app.scrollY = app.targetScrollY = 0.0f;
        app.layoutDirty = true;
    };
    auto click = [&](const std::string& part) {
        Sleep(GetDoubleClickTime() + 30);  // never the second half of a double-click
        return clickLink(app, part);
    };
    auto at = [&](const fs::path& file) { return _wcsicmp(toWide(app.currentFile).c_str(), file.wstring().c_str()) == 0; };
    const std::string note = "wiki:link-opening-note", upper = "wiki:LINK-OPENING-NOTE", missing = "wiki:no-such-note";
    const D2D1_COLOR_F fresh = app.theme.link;
    const D2D1_COLOR_F seen = themeVisitedLinkColor(app.theme, fresh);

    show(dir / "Links.md");
    check(click(missing) && at(dir / "Links.md") && app.visitedLinks.empty() && drawnIn(app, missing, fresh, 1),
          "a wiki link to a note that is not there opens nothing and is not visited");
    check(click(note) && at(dir / "link-opening-note.md"), "a wiki link opens the note beside the file");
    show(dir / "Links.md");
    check(drawnIn(app, note, seen, 1) && drawnIn(app, upper, seen, 1), "the note opened is visited, however its name is written");
    check(drawnIn(app, missing, fresh, 1), "the note that is not there still is not");
    check(click("pics") && shellOpened == 1 && drawnIn(app, "pics", seen, 2), "a folder opened is visited");

    show(other / "links.md");
    check(drawnIn(app, note, fresh, 1), "the same name in another folder is another note");
    check(drawnIn(app, "pics", fresh, 1), "and another folder");
    check(drawnIn(app, "link-opening-note.md", seen, 1), "a plain link to the note opened is visited too");
    check(click(note) && at(other / "link-opening-note.md"), "the other note opens");
    show(other / "links.md");
    check(drawnIn(app, note, seen, 1), "and is visited then");
    fs::remove(other / "link-opening-note.md", ec);
    show(other / "links.md");
    check(drawnIn(app, note, fresh, 1), "a note deleted since is not visited");
    shellOpenHook() = nullptr;
}

}  // namespace

int runLinkOpenTests(const char* fixture) {
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Link opening tests", WS_POPUP, 0, 0, 1050, 800, nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1050;
    app.height = 800;
    updateTextFormats(app);
    Settings settings;
    settings.keyProfile = "windows";
    applyKeymap(app, settings);
    applyTheme(app, 0);

    const fs::path out = fs::current_path() / "frames";
    std::error_code ec;
    fs::create_directories(out, ec);
    rules();
    clicks(app, fixture, out);
    visitedFiles(app, fixture);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    std::cout << "Link opening: " << failures << " failures\n";
    return failures ? 1 : 0;
}

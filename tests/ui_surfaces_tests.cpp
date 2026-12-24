#include "d2d_init.h"
#include "i18n.h"
#include "input.h"
#include "keystroke.h"
#include "editor.h"
#include "sheet_ui.h"
#include "overlays.h"
#include "render.h"
#include "settings.h"
#include "startpage.h"
#include "editrail.h"
#include "tabs.h"
#include "sidepanels.h"
#include "ui_frame.h"
#include "ui_scale.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace uiframe;

// The interface's surfaces on its scale (ui_scale.h), one after the other
// as they are moved onto it. Each is drawn through the window's own context
// and checked where its parts went.
namespace {
int failures = 0, checks = 0;
void check(bool ok, const std::string& message) {
    ++checks;
    if (!ok) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

namespace fs = std::filesystem;
fs::path g_frames;
void shot(App& app, const Frame& frame, const char* name) {
    save(app, frame, (g_frames / (std::string(name) + ".png")).wstring());
}

void wheel(App& app, int notches, float x, float y) {
    handleMouseWheel(app, app.hwnd, MAKEWPARAM(0, (WORD)(short)(notches * WHEEL_DELTA)),
                     MAKELPARAM((int)x, (int)y));
}
void moveTo(App& app, float x, float y) {
    app.mouseX = (int)x;
    app.mouseY = (int)y;
    handleMouseMove(app, app.hwnd, MAKELPARAM((int)x, (int)y));
}
void click(App& app, const D2D1_RECT_F& r) {
    handleMouseDown(app, app.hwnd, MK_LBUTTON, centre(r));
    handleMouseUp(app, app.hwnd, 0, centre(r));
}

// --- The theme chooser ----------------------------------------------------
//
// Its cards shrank to fit: with 18 light themes in an 800-high window a card
// was 26 high and each name lay over its sample. A card has one size now and
// the columns scroll.

const D2D1_RECT_F* chooserHit(const App& app, int id) {
    for (const auto& hit : app.themeChooserHits)
        if (hit.second == id) return &hit.first;
    return nullptr;
}
Frame chooser(App& app, int w, int h, bool opening = false) {
    app.width = w;
    app.height = h;
    openThemeChooser(app);
    app.themeChooserAnimation = opening ? 0.0f : 1.0f;
    Frame frame = draw(app, [&] { renderThemeChooser(app); });
    if (opening) {
        // The opening frames run to their end
        for (int i = 0; i < 12 && app.themeChooserAnimation < 1.0f; i++) frame = draw(app, [&] { renderThemeChooser(app); });
    }
    return frame;
}

// What the chooser keeps, however many themes there are
void chooserStructure(App& app, const std::string& name) {
    using namespace uiscale;
    const float s = app.contentScale;
    const D2D1_RECT_F panel = app.themeChooserPanel, view = app.themeChooserViewport;
    bool sized = true, placed = true, inPanel = true, apart = true;
    std::vector<D2D1_RECT_F> cards;
    for (const auto& hit : app.themeChooserHits) {
        if (!inside(hit.first, panel)) inPanel = false;
        if (hit.second < 0) continue;
        cards.push_back(hit.first);
        // A card is 72 high unless the room's edge cuts it
        const bool cut = about(hit.first.top, view.top) || about(hit.first.bottom, view.bottom);
        if (!about(height(hit.first), 72.0f * s) && !cut) sized = false;
        if (height(hit.first) > 72.0f * s + 0.5f) sized = false;
        if (!inside(hit.first, view)) placed = false;
        const float col = hit.first.left - panel.left;
        if (!about(col, sp24 * s) && !about(col, sp24 * s + width(hit.first) + sp16 * s)) placed = false;
    }
    for (size_t i = 0; i < cards.size(); i++)
        for (size_t j = i + 1; j < cards.size(); j++) {
            if (overlap(cards[i], cards[j])) apart = false;
            // Cards in a column are a card and a gap apart
            if (about(cards[i].left, cards[j].left) && std::fabs(cards[i].top - cards[j].top) < 72.0f * s + 7.5f * s &&
                !about(cards[i].top, view.top) && !about(cards[j].top, view.top)) {
                apart = false;
            }
        }
    check(!cards.empty() && sized, name + ": every card is 72 high, however many themes there are");
    check(placed, name + ": the cards stand in two columns inside their room, a dialog's padding from its edge");
    check(apart, name + ": no card lies over another, and a column's cards are a gap apart");
    check(inPanel && chooserHit(app, -1) && chooserHit(app, -2) && chooserHit(app, -3),
          name + ": the switch, the close cross and the edit entry are in the dialog");
    check(about(view.top - panel.top, (sp24 + 28.0f + sp16 + 16.0f + sp8) * s) &&
              about(panel.bottom - view.bottom, (sp16 + 16.0f + sp24) * s) && onGrid(app, height(panel)),
          name + ": the header, the columns' labels and the footer take the scale's steps");
    check(height(panel) <= app.height - 64.0f * s + 0.5f || height(view) <= 72.0f * 1.5f * s + 0.5f,
          name + ": the dialog keeps to the window");
}

void quickThemes(App& app) {
    app.width = 1050;
    app.height = 600;
    auto frame = [&] {
        return draw(app, [&] {
            renderTabStrip(app);
            if (app.showThemeChooser) renderThemeChooser(app);
        });
    };
    auto pick = [&](int id) {
        const auto* box = chooserHit(app, id);
        check(box != nullptr, "quick theme item present: " + std::to_string(id));
        if (box) click(app, *box);
    };
    auto hover = [&](int id) {
        const auto* box = chooserHit(app, id);
        check(box && about(height(*box), dpi(app, 72)) && width(*box) >= dpi(app, 300),
              "the quick chooser uses a full-size specimen card");
        if (box) moveTo(app, box->left + 12, box->top + 12);
    };
    frame();
    const auto button = themeButtonRect(app);
    check(about(button.right, pinButtonRect(app).left) && titleDragRect(app).right <= button.left,
          "the theme button sits between the drag area and the pin");
    keystroke(app, VK_F1);
    click(app, filesButtonRect(app));
    check(app.showHelp && !app.showFolderBrowser, "Help blocks the current folder button");
    click(app, button);
    check(app.showHelp && !app.showThemeChooser, "Help owns the screen until dismissed");
    keystroke(app, VK_ESCAPE);
    click(app, button);
    shot(app, frame(), "quick-light");
    check(app.showThemeChooser && app.quickThemeMenu && app.themeChooserHits.size() == 6 &&
          chooserHit(app, 0) && !chooserHit(app, 5), "one switch and five light themes");
    const int saved = loadSettings().themeIndex;
    hover(1);
    keystroke(app, 'G', {true});
    check(app.showThemeChooser && !app.gotoLineOpen && app.currentThemeIndex == 1,
          "Ctrl+G cannot open a second prompt while previewing a theme");
    shot(app, frame(), "quick-light-hover");
    check(app.currentThemeIndex == 1 && app.themeChooserPreviewBase == 0 && loadSettings().themeIndex == saved,
          "hover previews Sakura without saving it");
    hover(2);
    moveTo(app, button.left + 4, button.bottom / 2);
    check(app.currentThemeIndex == 0 && app.themeChooserPreviewBase < 0,
          "moving across cards and back to the strip restores the original");
    hover(1);
    keystroke(app, VK_ESCAPE);
    check(!app.showThemeChooser && app.currentThemeIndex == 0, "Escape cancels a quick preview");
    click(app, button);
    frame();
    pick(-4);
    app.width = 430;
    shot(app, frame(), "quick-dark");
    check(app.theme.isDark && app.showThemeChooser && !chooserHit(app, 0) && chooserHit(app, 5) &&
          app.themeChooserPanel.left >= 0 && app.themeChooserPanel.right <= app.width,
          "the switch applies dark mode and keeps only dark themes on screen");
    hover(6);
    frame();
    check(app.currentThemeIndex == 6 && app.themeChooserPreviewBase == 5 && !chooserHit(app, 0) &&
          loadSettings().themeIndex == 5, "a dark preview stays in the dark list without committing");
    pick(6);
    check(!app.showThemeChooser && app.currentThemeIndex == 6 && loadSettings().themeIndex == 6,
          "a quick choice applies, saves and closes");
    click(app, themeButtonRect(app));
    frame();
    pick(-4);
    frame();
    check(app.currentThemeIndex == 0, "the previous light theme returns");
    pick(-4);
    frame();
    check(app.currentThemeIndex == 6, "the chosen dark theme returns");
    click(app, themeButtonRect(app));
    check(!app.showThemeChooser, "a second button press dismisses the menu");
    applyTheme(app, 0);
    app.editMode = app.editorDirty = true;
    openThemeChooser(app, true);
    frame();
    hover(1);
    closeThemeChooser(app);
    check(windowCloseAsks(app, app.hwnd), "closing over a dirty document asks before exit");
    app.confirmExitOpenedAt -= std::chrono::seconds(1);
    keystroke(app, VK_ESCAPE);
    check(!app.confirmExitPending && !app.pendingWindowClose && !app.showThemeChooser &&
          app.themeChooserHits.empty() && app.currentThemeIndex == 0 && app.editorDirty,
          "one Escape cancels closing without reviving the menu or its hover");
    app.editMode = app.editorDirty = false;
    frame();
}

void themeChooser(App& app) {
    using namespace uiscale;
    const float s = app.contentScale;

    // The ten built-in themes: five and five, nothing to scroll
    applyTheme(app, 0);
    Frame builtin = chooser(app, 1050, 800, true);
    check(themeCount() == 10 && themeChooserRows() == 5, "ten built-in themes are five rows of cards");
    chooserStructure(app, "built-in themes");
    check(app.themeChooserScrollMax == 0.0f && app.themeChooserScroll == 0.0f &&
              about(height(app.themeChooserPanel), (sp24 * 2 + 44.0f + 24.0f + 5 * 72.0f + 4 * sp8 + 32.0f) * s),
          "with ten themes the dialog is as tall as its five rows and does not scroll");
    int shown = 0;
    for (const auto& hit : app.themeChooserHits) shown += hit.second >= 0;
    check(shown == 10, "all ten cards are in reach");
    shot(app, builtin, "chooser-builtin");
    wheel(app, -1, 500, 400);
    check(app.themeChooserScroll == 0.0f, "the wheel moves nothing when all cards fit");
    // The same ten in a short window scroll
    chooser(app, 1050, 460);
    chooserStructure(app, "built-in themes in a short window");
    check(app.themeChooserScrollMax > 0.0f, "in a short window the ten cards scroll");

    // Eighteen more themes: twenty light ones in one column
    std::error_code ec;
    fs::copy_file(g_frames.parent_path() / "fixture-themes.ini", g_frames.parent_path() / "themes.ini",
                  fs::copy_options::overwrite_existing, ec);
    loadCustomThemes();
    updateOverlayFormats(app);  // the cards' specimens are made anew
    check(themeCount() == 28 && themeChooserRows() == 20, "the fixture's themes make twenty rows of light cards");
    applyTheme(app, 0);
    persistThemeChoice(app);
    const auto ini = g_frames.parent_path() / "themes.ini";
    const auto stamp = fs::last_write_time(ini);
    chooser(app, 1050, 800, true);
    if (const auto* custom = chooserHit(app, 10)) moveTo(app, custom->left + 8, custom->top + 8);
    check(app.currentThemeIndex == 10 && app.themeChooserPreviewBase == 0, "preview a custom theme before reload");
    {
        std::ofstream updated(ini);
        updated << "[theme]\nname=Inserted\ndark=0\n\n" << std::ifstream(g_frames.parent_path() / "fixture-themes.ini").rdbuf();
    }
    fs::last_write_time(ini, stamp + std::chrono::seconds(5));
    reloadThemesIniIfChanged(app, app.hwnd);
    check(themeCount() == 29 && !app.showThemeChooser && app.themeChooserPreviewBase < 0 &&
          app.currentThemeIndex == 0 && loadSettings().themeIndex == 0, "reload never commits a hovered theme");
    fs::copy_file(g_frames.parent_path() / "fixture-themes.ini", ini, fs::copy_options::overwrite_existing);
    reloadThemesIniIfChanged(app, app.hwnd);
    app.height = 460;
    openThemeChooser(app, true);
    draw(app, [&] { renderThemeChooser(app); });
    const auto viewport = app.themeChooserViewport;
    wheel(app, -30, viewport.left + 20, viewport.top + 20);
    draw(app, [&] { renderThemeChooser(app); });
    check(app.themeChooserScrollMax > 0 && about(app.themeChooserScroll, app.themeChooserScrollMax) &&
          !chooserHit(app, 0) && chooserHit(app, -4), "custom themes scroll under the fixed switch");
    keystroke(app, VK_ESCAPE);
    check(!app.showThemeChooser && app.currentThemeIndex == 0, "Escape dismisses the quick menu without a choice");
    Frame many = chooser(app, 1050, 800, true);
    chooserStructure(app, "28 themes");
    const D2D1_RECT_F view = app.themeChooserViewport;
    check(app.themeChooserScrollMax > 500.0f * s && app.themeChooserScroll == 0.0f,
          "with twenty rows the columns have more than fits, and open at the top with the first theme in use");
    check(chooserHit(app, 0) && about(height(*chooserHit(app, 0)), 72.0f * s) && !chooserHit(app, themeCount() - 4),
          "the first card is whole and the last light one out of reach");
    shot(app, many, "chooser-many");

    // The wheel, through the app's handler
    wheel(app, -1, view.left + 40, view.top + 40);
    check(about(app.themeChooserScroll, 80.0f * s), "a notch of the wheel moves the columns by a card and its gap");
    Frame moved = chooser(app, 1050, 800);
    check(!chooserHit(app, 0) && many.differs(moved, view), "the first card scrolled out of reach and the cards moved");
    const D2D1_RECT_F panel = app.themeChooserPanel;
    check(!many.differs(moved, D2D1::RectF(panel.left, panel.top, panel.right, view.top - 6.0f * s)) &&
              !many.differs(moved, D2D1::RectF(panel.left, view.bottom + 6.0f * s, view.right, panel.bottom)),
          "the header, the columns' labels and the footer stay where they are");
    for (int i = 0; i < 60; i++) wheel(app, -1, view.left + 40, view.top + 40);
    Frame end = chooser(app, 1050, 800);
    chooserStructure(app, "28 themes scrolled to the end");
    int lastLight = -1;
    for (int i = 0; i < themeCount(); i++)
        if (!themeAt(i).isDark) lastLight = i;
    const D2D1_RECT_F* last = chooserHit(app, lastLight);
    check(about(app.themeChooserScroll, app.themeChooserScrollMax) && last && about(last->bottom, view.bottom) &&
              about(height(*last), 72.0f * s),
          "the columns stop with the last card whole at the foot of their room");
    const D2D1_RECT_F* lastDark = chooserHit(app, themeCount() - 1);
    check(lastDark && about(lastDark->bottom, view.bottom) && about(height(*lastDark), 72.0f * s),
          "the shorter dark column stopped with its own last card there: no half of the dialog is empty");
    shot(app, end, "chooser-scrolled");

    // Resting on a card shows its theme behind; the wheel takes that back
    if (last) {
        moveTo(app, (last->left + last->right) / 2, (last->top + last->bottom) / 2);
        check(app.themeChooserPreviewBase == 0 && app.currentThemeIndex == lastLight,
              "resting on a card shows its theme behind the dialog");
        wheel(app, 1, (last->left + last->right) / 2, (last->top + last->bottom) / 2);
        check(app.themeChooserPreviewBase == -1 && app.currentThemeIndex == 0,
              "the wheel puts the theme in use back: another card is under the pointer now");
        for (int i = 0; i < 3; i++) wheel(app, -1, view.left + 40, view.top + 40);
        chooser(app, 1050, 800);
        last = chooserHit(app, lastLight);
        if (last) click(app, *last);
        check(last && app.currentThemeIndex == lastLight && !app.showThemeChooser,
              "a click on a card scrolled into reach picks its theme and closes the dialog");
    }

    // Opened with a theme far down in use: it is in sight
    app.themeChooserScroll = 0.0f;
    Frame reopened = chooser(app, 1050, 800, true);
    const D2D1_RECT_F* chosen = chooserHit(app, lastLight);
    check(app.themeChooserScroll > 0.0f && chosen && about(height(*chosen), 72.0f * s) &&
              inside(*chosen, app.themeChooserViewport),
          "opened again, the dialog shows the theme in use without scrolling to it");
    shot(app, reopened, "chooser-reopened");
    // Its name stops before the check at the card's corner
    int longName = 0;
    for (int i = 0; i < themeCount(); i++)
        if (std::wstring(themeAt(i).name).size() > 30) longName = i;
    applyTheme(app, longName);
    Frame longFrame = chooser(app, 650, 800, true);  // narrow cards: the name is longer than its room
    const D2D1_RECT_F* longCard = chooserHit(app, longName);
    check(longCard && std::wstring(themeAt(longName).name).size() > 30, "the long-named theme has a card");
    if (longCard) {
        // The bead at the corner is the accent, not letters of the name
        const D2D1_COLOR_F bead = longFrame.at(longCard->right - 20.0f * s - 5.0f * s, longCard->top + 20.0f * s - 5.0f * s);
        const D2D1_COLOR_F accent = themeAt(longName).accent;
        // and beside the bead, on the name's own line, is the card's ground
        const D2D1_COLOR_F card = themeAt(longName).background;
        bool clear = true;
        for (float x = longCard->right - 60.0f * s; x < longCard->right - 32.0f * s; x += 1.0f)
            for (float y = longCard->top + 10.0f * s; y < longCard->top + 24.0f * s; y += 1.0f) {
                const D2D1_COLOR_F c = longFrame.at(x, y);
                if (std::fabs(c.r - card.r) > 0.03f || std::fabs(c.g - card.g) > 0.03f || std::fabs(c.b - card.b) > 0.03f) clear = false;
            }
        check(std::fabs(bead.r - accent.r) < 0.08f && std::fabs(bead.g - accent.g) < 0.08f &&
                  std::fabs(bead.b - accent.b) < 0.08f && clear,
              "a long name ends before the chosen card's check");
    }
    shot(app, longFrame, "chooser-long-name");

    // The switch and the other header controls
    const bool follow = app.followSystemTheme;
    if (const D2D1_RECT_F* sw = chooserHit(app, -1)) click(app, *sw);
    check(app.followSystemTheme != follow && app.showThemeChooser, "the Follow Windows theme switch flips and the dialog stays");
    app.followSystemTheme = follow;
    chooser(app, 1050, 800);
    if (const D2D1_RECT_F* close = chooserHit(app, -2)) click(app, *close);
    check(!app.showThemeChooser, "the close cross closes it");

    // Narrow, and in a dark theme
    applyTheme(app, 5);
    Frame narrow = chooser(app, 650, 800, true);
    chooserStructure(app, "28 themes at 650");
    check(about(width(app.themeChooserPanel), 650.0f * s - 64.0f * s), "at 650 the dialog takes the window's width");
    shot(app, narrow, "chooser-650-dark");
    app.showThemeChooser = false;
    app.themeChooserPreviewBase = -1;
    applyTheme(app, 0);
}
// --- The menus --------------------------------------------------------------
//
// The reading view's menu, a tab's menu and the two editors' menus were four
// drawings: rows of 30 and of 34, paddings of 4 and 6, corners of 6 and 8,
// shortcuts in the interface's face here and in the code face there. They
// share a row, a padding, a separator, a corner and their type now.

// The heights of a menu's rows, read off its hit test down a column
std::vector<float> rowRuns(const std::function<int(float)>& itemAt, float top, float bottom) {
    std::vector<float> runs;
    int current = -2;
    float start = top;
    for (float y = top; y <= bottom; y += 1.0f) {
        const int item = y < bottom ? itemAt(y) : -3;
        if (item == current) continue;
        if (current >= 0) runs.push_back(y - start);
        current = item;
        start = y;
    }
    return runs;
}

void menus(App& app) {
    using namespace uiscale;
    const float s = app.contentScale;
    applyTheme(app, 0);
    app.width = 1050;
    app.height = 900;

    check(rowMenu == 32.0f && rowList == 28.0f && menuPad == 4.0f && menuSeparator == 8.0f && menuLabelRow == 24.0f,
          "a menu's row is 32, a list's 28, a menu's padding 4, a separator's room 8 and a label's row 24");

    // The reading view's menu
    openContextMenu(app, 260.0f, 160.0f, false);
    app.contextMenuAnimation = 1.0f;
    app.hoveredContextMenuItem = contextMenuEntries(app)[1].action;
    Frame reading = draw(app, [&] { renderContextMenu(app); });
    const auto& entries = contextMenuEntries(app);
    check(about(contextMenuItemHeight(app), rowMenu * s) && about(contextMenuPadding(app), menuPad * s) &&
              about(contextMenuSeparatorHeight(app), menuSeparator * s),
          "the reading view's menu has the scale's row, padding and separator");
    float wanted = menuPad * 2 * s;
    for (const auto& entry : entries) wanted += rowMenu * s + (entry.separatorAfter ? menuSeparator * s : 0.0f);
    check(about(contextMenuHeight(app), wanted) && onGrid(app, contextMenuHeight(app)) && onGrid(app, contextMenuWidth(app)),
          "and is as tall as its rows, on the scale's base");
    {
        // The second row is lit: the light is the row less the padding, the page's ground shows beside it
        const float top = app.contextMenuY + contextMenuItemTop(app, 1);
        const float mid = top + rowMenu * s * 0.5f;
        const D2D1_COLOR_F lit = reading.at(app.contextMenuX + contextMenuWidth(app) * 0.5f, top + 3.0f * s);
        const D2D1_COLOR_F ground = reading.at(app.contextMenuX + contextMenuWidth(app) * 0.5f,
                                               app.contextMenuY + contextMenuItemTop(app, 0) + 3.0f * s);
        const D2D1_COLOR_F edge = reading.at(app.contextMenuX + 2.0f * s, mid);
        check(contrast(lit, ground) > 1.02f && contrast(edge, ground) < 1.02f,
              "a lit row's light stops a padding short of the menu's edge");
    }
    shot(app, reading, "menu-reading");
    closeContextMenu(app);
    // In a short window its rows give way so that every entry stays in reach
    app.height = 420;
    openContextMenu(app, 260.0f, 60.0f, false);
    check(contextMenuHeight(app) <= 420.0f * s - chromeTopHeight(app) + 0.5f && contextMenuItemHeight(app) < rowMenu * s,
          "in a short window the menu's rows give way and every entry stays in reach");
    closeContextMenu(app);
    app.height = 900;
    // The application's menu is the same rows, wider
    openContextMenu(app, 0.0f, chromeTopHeight(app), true);
    app.contextMenuAnimation = 1.0f;
    Frame application = draw(app, [&] { renderContextMenu(app); });
    check(about(contextMenuItemHeight(app), rowMenu * s) && about(contextMenuWidth(app), 260.0f * s),
          "the application's menu has the same rows");
    shot(app, application, "menu-application");
    closeContextMenu(app);

    // A tab's menu
    app.tabs.resize(3);
    app.tabs[0].title = L"Harbour log.md";
    app.tabs[1].title = L"Tide table.md";
    app.tabs[2].title = L"Crew list.md";
    app.activeTab = 0;
    openTabMenu(app, 1, 240.0f, 40.0f);
    app.tabMenuAnimation = 1.0f;
    app.mouseX = (int)(app.tabMenuX + 40.0f);
    app.mouseY = (int)(app.tabMenuY + menuPad * s + rowMenu * s * 1.5f);
    Frame tab = draw(app, [&] { renderTabMenu(app); });
    {
        const float x = app.tabMenuX + 40.0f * s;
        const std::vector<float> runs = rowRuns([&](float y) { return tabMenuItemAt(app, x, y); }, app.tabMenuY,
                                                app.tabMenuY + 600.0f * s);
        bool rows = runs.size() >= 6;
        for (float run : runs) rows = rows && about(run, rowMenu * s);
        check(rows, "a tab's menu has rows of the same height as the reading view's");
        check(tabMenuItemAt(app, x, app.tabMenuY + menuPad * s * 0.5f) < 0 &&
                  tabMenuItemAt(app, x, app.tabMenuY + menuPad * s + 1.0f) == 0,
              "and the same padding above its first row");
    }
    shot(app, tab, "menu-tab");
    closeTabMenu(app);
    app.tabs.clear();
    app.mouseX = app.mouseY = -100;

    // The Source editor's menu
    app.editMode = true;
    app.editCtxOpen = true;
    app.editCtxRailOnly = false;
    app.editCtxSub = 0;
    app.editCtxX = 300.0f;
    app.editCtxY = 140.0f;
    Frame source = draw(app, [&] { renderEditCtxMenu(app); });
    {
        bool rows = app.editCtxHits.size() >= 7, stacked = true;
        float left = 0.0f, right = 0.0f;
        for (size_t i = 0; i < app.editCtxHits.size(); i++) {
            const D2D1_RECT_F& r = app.editCtxHits[i].first;
            rows = rows && about(height(r), rowMenu * s);
            if (i == 0) { left = r.left; right = r.right; }
            if (!about(r.left, left) || !about(r.right, right)) stacked = false;
        }
        check(rows, "the Source editor's menu has rows of the same height");
        check(stacked && onGrid(app, right - left + menuPad * 2 * s), "its rows share their edges, a padding inside the menu");
    }
    shot(app, source, "menu-source");
    // Its diagram submenu
    app.editCtxSub = 2;
    Frame sub = draw(app, [&] { renderEditCtxMenu(app); });
    {
        bool rows = app.editCtxSubHits.size() >= 8, touching = true;
        for (size_t i = 0; i < app.editCtxSubHits.size(); i++) {
            rows = rows && about(height(app.editCtxSubHits[i].first), rowMenu * s);
            if (i && !about(app.editCtxSubHits[i].first.top, app.editCtxSubHits[i - 1].first.bottom)) touching = false;
        }
        check(rows && touching, "its submenu's rows are the same height and stand one on the other");
    }
    shot(app, sub, "menu-source-diagrams");
    app.editCtxOpen = false;
    app.editCtxSub = 0;
    app.editMode = false;
}

// --- The side panels --------------------------------------------------------
//
// Contents, the folder browser and the search results had rows of 24 and
// 26, section labels and footers at 10 and a bold where the rest of the
// interface is semibold. Their rows are a list's rows now and their small
// text the scale's smallest role.

float inkCentre(const Frame& frame, const D2D1_RECT_F& box, D2D1_COLOR_F ground, float within);

void currentFolder(App& app, const fs::path& fixtures) {
    const auto dir = g_frames.parent_path() / L"Current folder-\u6587\u6863";
    const auto other = dir / L"Other-\u6587\u6863";
    fs::create_directories(other);
    for (auto name : {"surfaces.md", "neighbors.md", "themes.ini"})
        fs::copy_file(fixtures / name, dir / name, fs::copy_options::overwrite_existing);
    std::ofstream(dir / "Data.canvas") << R"({"nodes":[{"id":"a","type":"text","text":"Card","x":0,"y":0,"width":200,"height":120}],"edges":[]})";
    for (auto name : {"Notes.MARKDOWN", "Chart.mmd", "Model.puml", "Classes.plantuml",
                      "summary.txt", "cover.png", "Z.smd"})
        std::ofstream(dir / name) << "# Example";
    std::ofstream(other / "Child.md") << "# Child";
    std::ofstream(dir / "values.JSON") << std::string(256 * 1024, ' ');
    const auto page = dir / "surfaces.md";
    std::ofstream(page, std::ios::app) << "\n- [ ] Preview guard\n";
    check(openDocumentInViewer(app, page.generic_wstring()), "open the file list fixture with forward slashes");
    app.width = 1050;
    app.height = 540;
    auto frame = [&] {
        return draw(app, [&] {
            if (app.showFolderBrowser) renderFolderBrowser(app);
            else if (verticalTabsVisible(app)) renderVerticalTabs(app);
            renderTabStrip(app);
        });
    };
    frame();
    const auto single = frame();
    const auto button = filesButtonRect(app);
    // Compare the strongest title stroke with the contrast of full-strength UI text.
    if (!single.empty()) {
        const auto bg = single.at(2, 4), fg = themeUiText(app.theme);
        float contrast = 0;
        for (int y = 8; y < 32; ++y)
            for (int x = (int)button.right + 4; x < (int)button.right + 70; ++x)
                contrast = std::max(contrast, std::abs(single.at((float)x, (float)y).g - bg.g));
        check(contrast > 0.74f * std::abs(bg.g - fg.g), "a single document title uses active ink");
    }
    check(about(button.left, appMenuButtonRect(app).right) && width(button) > 0,
          "the file list sits immediately after the application icon");
    keystroke(app, VK_TAB);
    check(app.showToc && !app.tocPinned, "open a transient outline first");
    keystroke(app, 'B', {true});
    check(!app.showToc && app.showFolderBrowser, "Ctrl+B dismisses a transient outline before the first click");
    click(app, button);
    app.showToc = app.tocPinned = true;
    click(app, button);
    check(app.showToc && app.tocPinned, "opening files preserves a pinned outline");
    app.showToc = app.tocPinned = false;
    check(app.showFolderBrowser && app.folderFilesOnly && app.folderBrowserPath == dir.wstring(),
          "the title button opens the document's folder");
    std::vector<std::wstring> names;
    for (const auto& file : app.folderItems) names.push_back(file.name);
    check(names == std::vector<std::wstring>{L"Chart.mmd", L"Classes.plantuml", L"Data.canvas", L"Model.puml",
                                             L"neighbors.md", L"Notes.MARKDOWN", L"summary.txt", L"surfaces.md",
                                             L"themes.ini", L"values.JSON", L"Z.smd"},
          "supported siblings including plain text in case-insensitive order, no directories or images");
    app.folderBrowserAnimation = 1;
    const auto list = frame();
    shot(app, list, "current-folder-light");
    // The 100-character section label must not wrap beside Chart.mmd.
    const auto metrics = folderBrowserMetrics(app);
    const float firstY = metrics.listStartY + folderItemContentY(metrics, 0);
    const auto blank = D2D1::RectF(metrics.cardRight - dpi(app, 100), firstY,
                                   metrics.cardRight - dpi(app, 20), firstY + metrics.itemHeight);
    check(!list.empty() && inkCentre(list, blank, list.at(metrics.cardLeft + 3, firstY), 0.04f) < 0,
          "the long section label stays above the first file");
    auto pick = [&](int index) {
        const auto g = folderBrowserMetrics(app);
        const float y = g.listStartY + folderItemContentY(g, index) - app.folderBrowserScroll;
        moveTo(app, (g.cardLeft + g.cardRight) / 2, y + g.itemHeight / 2);
        click(app, D2D1::RectF(g.cardLeft, y, g.cardRight, y + g.itemHeight));
    };
    const auto original = app.currentFile;
    const auto originalRoot = app.root;
    const auto originalText = app.sourceText;
    pick(4);
    check(app.showFolderBrowser && app.folderPreview.bitmap && app.folderPreview.row == 4 &&
          app.tabs.size() == 1 && app.currentFile == original && app.root == originalRoot &&
          app.sourceText == originalText, "single-click previews without replacing the current page");
    shot(app, frame(), "folder-preview-light");
    const auto card = folderPreviewRect(app);
    app.browserPinned = true;
    for (const std::string mode : {"reader", "full screen", "go to line"}) {
        app.zenMode = mode == "full screen";
        if (!app.folderPreview.bitmap) pick(4);
        if (mode == "go to line") keystroke(app, 'G', {true});
        const auto popup = folderPreviewRect(app);
        auto task = popup;
        task.left -= documentViewportX(app);
        task.right -= documentViewportX(app);
        app.taskRects = {{task, originalText.find("[ ] Preview guard") + 1, false}};
        moveTo(app, (popup.left + popup.right) / 2, (popup.top + popup.bottom) / 2);
        app.lastClickTime = {};
        click(app, popup);
        std::ifstream after(page);
        const std::string disk{std::istreambuf_iterator<char>(after), std::istreambuf_iterator<char>()};
        check(width(popup) > 0 && !app.folderPreview.bitmap && !app.gotoLineOpen && disk == originalText,
              mode + ": dismissing a pinned preview cannot toggle a covered task on disk");
        app.taskRects.clear();
    }
    pick(4);
    keystroke(app, 'T');
    draw(app, [&] { renderThemeChooser(app); });
    check(app.showThemeChooser && !app.folderPreview.bitmap, "the chooser takes priority over a pinned preview");
    if (const auto* chosen = chooserHit(app, app.currentThemeIndex)) click(app, *chosen);
    check(!app.showThemeChooser, "the first click reaches the chooser");
    app.fitBlocks = {0x40000000u, 0x80000000u};
    app.foldAll = true;
    pick(4);
    const auto fitted = frame();
    check(app.fitBlocks == std::vector<unsigned>{0x40000000u, 0x80000000u} &&
          app.folderPreview.bitmap && !fitted.empty(), "the reader keeps its table and diagram fit choices");
    app.fitBlocks.clear();
    app.folderPreview.time -= GetDoubleClickTime() + 1;
    pick(4);
    check(!fitted.differs(frame(), card), "the source's fit choices do not affect the preview");
    check(about(height(folderPreviewRect(app)), height(card)) && app.foldAll,
          "folding the source does not hide the sibling's body");
    app.foldAll = false;
    app.folderPreview.time -= GetDoubleClickTime() + 1;
    app.showToc = app.tocPinned = true;
    app.tocAnimation = 1;
    for (int w : {1050, 430}) {
        app.width = w;
        for (bool left : {true, false}) {
            app.tocOnLeft = left;
            app.foldAll = true;
            pick(4);
            const auto box = folderPreviewRect(app);
            check(width(box) > 0 && box.left >= documentViewportX(app) &&
                  box.right <= documentViewportX(app) + documentViewportWidth(app) && app.foldAll,
                  "preview fits beside either outline and preserves folds");
            app.foldAll = false;
            app.folderPreview.time -= GetDoubleClickTime() + 1;
        }
    }
    app.width = 1050;
    app.showToc = app.tocPinned = app.browserPinned = false;
    app.tocAnimation = 0;
    check(createRenderTarget(app) && app.folderPreview.row == -1 && !app.folderPreview.bitmap,
          "target recreation drops both preview and double-click state");
    pick(4);
    app.folderPreview.time -= GetDoubleClickTime() + 1;
    pick(4);
    check(app.tabs.size() == 1 && app.folderPreview.bitmap, "a later click is still just a preview");
    pick(4);
    check(app.tabs.size() == 2 && app.activeTab == 1 && app.tabs.front().path == original &&
          app.currentFile.find("neighbors.md") != std::string::npos && !app.folderPreview.bitmap,
          "double-click opens the sibling in a second tab and dismisses its preview");
    const auto sibling = app.currentFile;
    // A parked editor has newer contents than the folder entry on disk.
    pick(7);
    const auto diskFrame = frame();
    const auto peek = folderPreviewRect(app);
    auto& parked = app.tabs.front();
    parked.editMode = parked.editorDirty = true;
    parked.editorText = L"# Draft\n\nOnly in the editor";
    app.folderPreview.time -= GetDoubleClickTime() + 1;
    pick(7);
    check(app.folderPreview.bitmap && diskFrame.differs(frame(), peek) &&
          parked.editorText == L"# Draft\n\nOnly in the editor" && parked.editorDirty &&
          app.currentFile == sibling, "preview uses unsaved text without changing either tab");
    parked.editorText.assign(45000, L'\u6587'); // fits in UTF-16 units, exceeds 128 KiB in UTF-8
    app.folderPreview.time -= GetDoubleClickTime() + 1;
    pick(7);
    check(app.folderPreview.openOnly && !app.folderPreview.bitmap && parked.editorDirty,
          "oversized unsaved text offers opening instead of previewing stale disk content");
    parked.editMode = parked.editorDirty = false;
    parked.editorText.clear();
    app.folderPreview = {};
    app.signalChips.clear();
    applyTheme(app, 5);
    app.width = 430;
    pick(7);
    pick(6);
    check(app.currentFile == sibling && app.tabs.size() == 2 && app.folderPreview.row == 6 &&
          app.folderPreview.bitmap, "different rows only change the preview, even in rapid succession");
    shot(app, frame(), "current-folder-dark");
    pick(6);
    check(app.tabs.size() == 3 && app.currentFile.find("summary.txt") != std::string::npos,
          "a third tab preserves both previous tabs");
    pick(7);
    pick(7);
    check(app.tabs.size() == 3 && app.currentFile == original && app.activeTab == 0,
          "double-clicking an open file returns to its existing tab");
    app.width = 1050;
    shot(app, frame(), "folder-tabs-dark");
    for (auto hit : app.tabHits) {
        if (hit.index != 1) continue;
        click(app, hit.rect);
        break;
    }
    check(app.currentFile == sibling && app.activeTab == 1 && app.tabs.size() == 3,
          "the retained document is reachable by clicking its tab");
    frame();
    pick(4);
    check(keystroke(app, 'B', {true}) && !app.showFolderBrowser && !app.folderPreview.bitmap,
          "Ctrl+B closes the list and drops the preview");
    check(!app.verticalTabs && !app.readerLines, "the reader defaults to horizontal tabs without numbers");
    app.verticalTabs = true;
    const auto savedSidebarWidth = app.browserWidth;
    app.browserWidth = 250;
    auto reader = [&] {
        layoutDocument(app);
        return draw(app, [&] {
            app.renderTarget->SetTransform(D2D1::Matrix3x2F::Translation(documentViewportX(app), 0));
            for (const auto& run : app.layoutTextRuns) {
                if (!run.layout) continue;
                app.brush->SetColor(run.color);
                app.renderTarget->DrawTextLayout(run.pos, run.layout, app.brush);
            }
            renderReaderLines(app);
            app.renderTarget->SetTransform(D2D1::Matrix3x2F::Identity());
            if (verticalTabsVisible(app)) renderVerticalTabs(app);
            renderTabStrip(app);
        });
    };
    shot(app, reader(), "tabs-sidebar-dark");
    check(!tabStripVisible(app) && about(documentViewportX(app), 250) &&
          about(documentViewportWidth(app), 800), "vertical tabs occupy one reading column");
    check(sidePanelResizeAt(app, 250, 168) == SidePanel::Browser, "the tab list is resizable");
    for (const auto& hit : app.tabHits) {
        if (hit.hasClose) check(hit.index == 1, "the single caption closes the active vertical tab");
    }
    const float top = chromeTopHeight(app);
    auto press = [&](float x, float y) {
        moveTo(app, x, top + y);
        click(app, D2D1::RectF(x - 1, top + y - 1, x + 1, top + y + 1));
    };
    press(60, 58);
    check(app.activeTab == 0 && app.currentFile == original, "selecting the first vertical tab");
    frame();
    press(180, 20);
    check(app.showFolderBrowser && app.folderFilesOnly && about(documentViewportX(app), 250),
          "switching to Files shares the tab list width");
    app.readerLines = true;
    frame();
    pick(4);
    check(app.folderPreview.bitmap && app.readerLines && app.verticalTabs &&
          about(documentViewportWidth(app), 800) && app.currentFile == original,
          "a neighboring file borrows neither the tab list nor the number gutter");
    app.readerLines = false;
    press(60, 20);
    check(verticalTabsVisible(app), "switching back to Tabs");
    frame();
    press(60, 90);
    check(app.activeTab == 1 && app.currentFile == sibling, "another tab restores its document");
    app.height = 140;
    frame();
    scrollVerticalTabs(app, -1);
    check(verticalTabAt(app, 40, top + 58) == 2, "short panel scrolls to the final tab");
    app.height = 540;
    app.width = 430;
    applyTheme(app, 0);
    shot(app, reader(), "tabs-sidebar-narrow");
    check(documentViewportWidth(app) >= 258 && about(app.browserWidth, 250),
          "a narrow window gives the page at least 60 percent without changing the saved tab width");
    app.width = 1050;
    check(about(folderBrowserPanelWidth(app), 250), "the sidebar regains its width on a wider screen");
    app.verticalTabs = false;
    app.browserWidth = savedSidebarWidth;
    app.readerLines = true;
    for (int widthPx : {1050, 430}) {
        app.width = widthPx;
        applyTheme(app, widthPx == 1050 ? 0 : 5);
        app.scrollY = app.scrollX = 0;
        layoutDocument(app);
        check(!app.readerLineMarks.empty(), "the Markdown fixture has source numbers");
        for (const auto& a : app.readerLineMarks) {
            check(a.sourceOffset <= app.sourceText.size() &&
                  a.sourceLine == 1 + std::count(app.sourceText.begin(), app.sourceText.begin() + a.sourceOffset, '\n'),
                  "line label follows source newlines at both widths");
        }
        auto panel = draw(app, [&] { renderReaderLines(app); });
        auto plain = draw(app, [] {});
        auto sample = reader();
        shot(app, sample, widthPx == 1050 ? "numbers-light" : "numbers-dark");
        check(!panel.empty() && panel.differs(plain, D2D1::RectF(0, top, app.layoutIndent, (float)app.height)),
              "the reader paints visible labels in its margin");
    }
    app.readerLines = false;
    app.width = 1050;
    layoutDocument(app);
    check(tabStripVisible(app) && !app.scrollAnchors.empty() && app.readerLineMarks.empty(),
          "turning both options off restores the default layout");
    check(keystroke(app, 'B', {true}) && app.showFolderBrowser && app.folderFilesOnly, "Ctrl+B opens the list");
    app.folderBrowserAnimation = 1;
    frame();
    withKeysHeld({true}, [&] { pick(5); });
    check(app.tabs.size() == 4 && app.currentFile.find("Notes.MARKDOWN") != std::string::npos,
          "Ctrl-click opens a sibling in a new tab");
    auto enterPath = [&](const fs::path& file) {
        app.folderBrowserEditingPath = true;
        app.folderBrowserInput = file.wstring();
        keystroke(app, VK_RETURN);
    };
    enterPath(dir / "Model.puml");
    check(app.tabs.size() == 5 && app.tabs[3].path == toUtf8((dir / "Notes.MARKDOWN").wstring()) &&
          app.currentFile == toUtf8((dir / "Model.puml").wstring()) && !app.folderBrowserEditingPath,
          "entering a file path in Ctrl+B preserves the active document in its tab");
    enterPath(page);
    check(app.tabs.size() == 5 && app.activeTab == 0 && app.currentFile == original,
          "entering an already open path reuses its tab across slash styles");
    enterPath(dir / "not-present.md");
    check(app.folderBrowserEditingPath && app.folderBrowserInputError && app.activeTab == 0 &&
          app.tabs.size() == 5 && app.currentFile == original,
          "a bad path stays editable without changing tabs");
    keystroke(app, VK_ESCAPE);
    for (int length : {MAX_PATH - 1, MAX_PATH, MAX_PATH + 150}) {
        const std::wstring input = L"C:\\" + std::wstring(length - 6, L'x') + L".md";
        enterPath(input);
        check(app.folderBrowserInputError && app.folderBrowserInput == input && app.currentFile == original,
              "long nonexistent paths preserve the input and current document");
        keystroke(app, VK_ESCAPE);
    }
    SetEnvironmentVariableW(L"TINTA_TEST_EXPANSION", std::wstring(400, L'x').c_str());
    enterPath(L"%TINTA_TEST_EXPANSION%.md");
    check(app.folderBrowserInputError && app.currentFile == original && app.tabs.size() == 5,
          "an expansion beyond MAX_PATH cannot open a truncated path");
    keystroke(app, VK_ESCAPE);
    SetEnvironmentVariableW(L"TINTA_TEST_EXPANSION", nullptr);
    check(wcslen(tr(app, "browser.files")) == 100, "the folder footer rendered the long translation");
    pick(9);
    check(!app.folderPreview.bitmap && app.folderPreview.row == 9 && !app.signalChips.empty(),
          "a large document offers opening instead of synchronous preview");
    app.showNotifications = false;
    app.signalChips.clear();
    const auto smallSource = app.sourceText;
    app.sourceText.resize(200 * 1024, ' ');
    pick(4);
    check(app.folderPreview.openOnly && app.signalChips.empty(), "a large source leaves an inline hint even for a small target");
    app.sourceText = smallSource;
    pick(2);
    check(app.folderPreview.openOnly && app.signalChips.empty(), "muted canvas hint stays in the sidebar");
    pick(9);
    check(app.folderPreview.openOnly && app.signalChips.empty(), "muted large-file hint stays in the sidebar");
    moveTo(app, 800, 400);
    shot(app, frame(), "folder-open-only");
    app.showNotifications = true;
    fs::remove(dir / "values.JSON");
    withKeysHeld({true}, [&] { pick(9); });
    check(app.folderItems.size() == 10 && app.folderItems.back().name == L"Z.smd" &&
          !app.signalChips.empty() && app.signalChips.back().emph == L"values.JSON",
          "a missing file is reported and removed from the list");
    pick(2);
    check(!app.folderPreview.bitmap && app.folderPreview.row == 2 && !app.signalChips.empty() &&
          app.signalChips.back().emph == L"Data.canvas", "a canvas offers opening rather than a JSON preview");
    pick(2);
    auto* doc = activeSheet(app);
    check(doc && doc->model.nodes.size() == 1, "a second click opens the actual canvas");
    if (doc) {
        doc->editing = SheetDoc::Edit::Card;
        doc->editId = "a";
        doc->edit.text = L"Card";
        doc->edit.anchor = 0;
        doc->edit.caret = 4;
        frame();
        click(app, themeButtonRect(app));
        check(app.showThemeChooser, "the quick menu opens over the card");
        keystroke(app, 'X');
        keystroke(app, VK_ESCAPE);
        check(!app.showThemeChooser && doc->edit.text == L"Card" && doc->edit.anchor == 0 && doc->edit.caret == 4,
              "the menu protects the card selection and text");
        app.browserPinned = true;
        for (int naming : {0, 1, 2}) {
            app.folderBrowserEditingPath = naming == 0;
            app.folderBrowserNaming = naming;
            app.folderBrowserInput.clear();
            keystroke(app, 'X');
            keystroke(app, VK_OEM_1, {false, true}, L':');
            check(app.folderBrowserInput == L"x:" && !app.editMode && doc->edit.text == L"Card" && doc->edit.anchor == 0 &&
                  doc->edit.caret == 4, "the folder field owns typing while a card selection exists");
            keystroke(app, VK_ESCAPE);
        }
        app.browserPinned = false;
    }
    app.folderBrowserNaming = 1;
    app.folderBrowserInput = L"unfinished";
    tabOpenPath(app, app.hwnd, toUtf8((other / "Child.md").wstring()), true);
    check(app.folderItems.size() == 1 && app.folderItems.front().name == L"Child.md" &&
          !app.folderBrowserNaming && app.folderBrowserInput.empty(),
          "switching folders cancels naming and refreshes the open file list");
    {
        std::ifstream canvas(dir / "Data.canvas");
        const std::string saved{std::istreambuf_iterator<char>(canvas), std::istreambuf_iterator<char>()};
        check(saved.find("Card") != std::string::npos, "leaving the sheet did not save sidebar typing into the card");
    }
    const auto added = other / L"\u00C9cole.md";
    std::ofstream(added) << "# New sibling";
    enterPath(added);
    check(app.folderItems.size() == 2 && app.currentFile == toUtf8(added.wstring()),
          "opening a new sibling refreshes the same directory");
    const auto tabCount = app.tabs.size();
    enterPath(other / L"Child.md");
    enterPath(other / L"\u00E9cole.md");
    check(app.tabs.size() == tabCount && app.currentFile == toUtf8(added.wstring()),
          "Unicode case aliases reuse the existing tab");
    enterPath(other / L"Child.md");
    fs::remove(added);
    std::ofstream(other / "Saved.md") << "# Child";
    app.currentFile = toUtf8((other / "Saved.md").wstring());
    syncCurrentFolder(app, true);
    check(app.folderItems.size() == 2, "a same-directory Save As refreshes the list");
    app.currentFile = toUtf8((other / "Child.md").wstring());
    fs::remove(other / "Saved.md");
    click(app, filesButtonRect(app));
    check(!app.showFolderBrowser, "the button toggles the list closed");
    keystroke(app, 'B');
    check(app.showFolderBrowser && !app.folderFilesOnly && !app.folderItems.empty() && app.folderItems.front().isDirectory,
          "B keeps its full directory browser");
    const auto before = app.tabs.size();
    enterPath(dir / "neighbors.md");
    check(app.tabs.size() == before && app.currentFile == sibling,
          "the ordinary B browser still opens a typed path in place");
    keystroke(app, VK_ESCAPE);
    keystroke(app, 'B', {true});
    keystroke(app, 'T', {true});
    check(startPageActive(app) && !app.showFolderBrowser && !app.folderFilesOnly,
          "Ctrl+T closes a document-only sidebar");
    app.tabs.resize(8);
    for (int i = 0; i < 8; ++i) {
        app.tabs[i].pinned = i < 6;
        app.tabs[i].path = toUtf8((dir / names[i]).wstring());
        app.tabs[i].title = names[i];
    }
    app.activeTab = 7;
    check(openDocumentInViewer(app, page.wstring()), "open the unpinned document in the short window");
    app.width = 580;
    app.height = 200;
    frame();
    for (auto hit : app.tabHits) {
        if (hit.index == -3) { click(app, hit.rect); break; }
    }
    draw(app, [&] { renderTabSwitcher(app); });
    check(app.showTabSwitcher && app.tabSwitcherHits.size() == 3, "the switcher only exposes rows that fit");
    wheel(app, -3, 180, 80);
    shot(app, draw(app, [&] { renderTabStrip(app); renderTabSwitcher(app); }), "short-switcher");
    for (auto hit : app.tabSwitcherHits) {
        check(hit.first.bottom <= app.height, "scrolled switcher row stays in the client area");
        if (hit.second == 5) { click(app, hit.first); break; }
    }
    check(app.activeTab == 5 && !app.showTabSwitcher, "the sixth pinned tab is reachable by mouse");
    auto checkNarrowTabs = [&](float scale, int first, int last) {
        app.contentScale = scale;
        app.width = (int)(220 * scale);
        app.height = (int)(360 * scale);
        updateTextFormats(app);
        for (int active : {first, last}) {
            tabActivate(app, app.hwnd, active);
            const auto narrow = frame();
            if (scale == 1 && active == 7) shot(app, narrow, "narrow-overflow");
            D2D1_RECT_F tab{}, overflow{};
            for (const auto& hit : app.tabHits) {
                if (hit.index == active) tab = hit.rect;
                if (hit.index == -3) overflow = hit.rect;
            }
            check(width(tab) > 0 && width(overflow) > 0 && tab.right <= overflow.left &&
                  overflow.right <= themeButtonRect(app).left, "narrow tabs and overflow clear the theme control");
            click(app, overflow);
            check(app.showTabSwitcher, "the narrow overflow button receives the click");
            keystroke(app, VK_ESCAPE);
        }
    };
    for (float scale : {1.0f, 1.5f, 2.0f}) checkNarrowTabs(scale, 5, 7);
    tabActivate(app, app.hwnd, 0);
    app.tabs.resize(2);
    for (auto& tab : app.tabs) tab.pinned = false;
    for (float scale : {1.0f, 1.5f, 2.0f}) checkNarrowTabs(scale, 0, 1);
    app.contentScale = 1;
    updateTextFormats(app);
    tabActivate(app, app.hwnd, 0);
    app.tabs.resize(1);
    app.height = 540;
    for (float scale : {1.0f, 1.5f, 2.0f}) {
        app.contentScale = scale;
        app.width = (int)(265 * scale);
        updateTextFormats(app);
        frame();
        check(width(themeButtonRect(app)) == 0 && width(filesButtonRect(app)) == 0,
              "a narrow document keeps its filename ahead of optional title controls");
        bool separate = false;
        for (auto hit : app.tabHits)
            if (hit.hasClose) separate = hit.closeRect.left >= filesButtonRect(app).right;
        check(separate, "the 265-DIP close box stays clear of the files button");
    }
    for (auto hit : app.tabHits) {
        if (hit.hasClose) { click(app, hit.closeRect); break; }
    }
    check(startPageActive(app) && !app.showFolderBrowser, "clicking the close box closes the file");
    app.contentScale = 1;
    app.width = 1050;
    updateTextFormats(app);
    check(openDocumentInViewer(app, page.wstring()), "reopen for the close shortcut");
    keystroke(app, 'B', {true});
    keystroke(app, 'W', {true});
    check(startPageActive(app) && !app.showFolderBrowser && !app.folderFilesOnly,
          "closing the last document clears its sidebar");
    app.signalChips.clear();
    app.signalTray.clear();
    app.tabs.clear();
    app.activeTab = 0;
    applyTheme(app, 0);
    app.width = 1050;
    app.height = 900;
}

void sidePanels(App& app) {
    using namespace uiscale;
    const float s = app.contentScale;
    applyTheme(app, 0);
    app.width = 1050;
    app.height = 900;
    updateOverlayFormats(app);

    // The text the panels share is the scale's
    auto is = [&](IDWriteTextFormat* f, float size, DWRITE_FONT_WEIGHT weight) {
        return f && about(f->GetFontSize(), size * s) && f->GetFontWeight() == weight;
    };
    check(is(app.folderBrowserFormat, fontSize(Type::Body), DWRITE_FONT_WEIGHT_NORMAL) &&
              is(app.tocFormat, fontSize(Type::Small), DWRITE_FONT_WEIGHT_NORMAL),
          "the panels' rows are set in Body and Small");
    check(is(app.tocFormatBold, fontSize(Type::Strong), DWRITE_FONT_WEIGHT_SEMI_BOLD),
          "the row in use and a panel's title are semibold, as Strong is, not bold");
    check(is(app.signalSmallFormat, fontSize(Type::Micro), DWRITE_FONT_WEIGHT_SEMI_BOLD) &&
              is(app.themeHeaderFormat, fontSize(Type::Micro), DWRITE_FONT_WEIGHT_SEMI_BOLD),
          "section labels, footers and badges are in Micro: nothing in a panel is under 11");

    // Contents: a row for every heading of the fixture
    layoutDocument(app);
    app.showToc = true;
    app.tocAnimation = 1.0f;
    app.tocFilter.clear();
    Frame contents = draw(app, [&] { renderToc(app); });
    check(app.headings.size() >= 6 && about(tocListContentHeight(app), (float)app.headings.size() * rowList * s),
          "the contents panel has a list's row for every heading");
    shot(app, contents, "panel-contents");
    app.showToc = false;
    app.tocAnimation = 0.0f;

    // The folder browser
    app.showFolderBrowser = true;
    app.folderBrowserAnimation = 1.0f;
    Frame browser = draw(app, [&] { renderFolderBrowser(app); });
    const FolderBrowserMetrics g = folderBrowserMetrics(app);
    check(about(g.itemHeight, rowList * s) && about(g.cardBottom - g.listBottom, rowList * s),
          "the folder browser's rows and its footer are a list's row high");
    shot(app, browser, "panel-browser");
    app.showFolderBrowser = false;
    app.folderBrowserAnimation = 0.0f;
}

// --- The shortcut list ------------------------------------------------------
//
// One column of some sixty rows, 520 wide, whatever the window: most of it
// was out of sight. In a window wide enough its groups stand in two columns.

Frame help(App& app, int w, int h) {
    app.width = w;
    app.height = h;
    app.showHelp = true;
    app.helpAnimation = 1.0f;
    return draw(app, [&] { renderHelpOverlay(app); });
}

void shortcutList(App& app) {
    using namespace uiscale;
    const float s = app.contentScale;
    applyTheme(app, 0);
    app.helpScroll = 0.0f;
    Frame two = help(app, 1050, 900);
    const D2D1_RECT_F panel = helpPanelRect(app);
    std::vector<float> lefts;
    bool rows = app.helpRows.size() > 55, inPanel = true;
    for (const D2D1_RECT_F& r : app.helpRows) {
        rows = rows && about(height(r), 24.0f * s);
        if (r.left < panel.left + sp24 * s - 0.5f || r.right > panel.right - sp24 * s + 0.5f) inPanel = false;
        if (std::none_of(lefts.begin(), lefts.end(), [&](float x) { return about(x, r.left); })) lefts.push_back(r.left);
    }
    check(rows, "every shortcut has a row of 24");
    check(lefts.size() == 2 && inPanel && about(std::fabs(lefts[1] - lefts[0]), (416.0f + sp32) * s),
          "at 1050 the groups stand in two columns, a dialog's padding inside it");
    bool apart = true;
    for (size_t i = 0; i < app.helpRows.size(); i++)
        for (size_t j = i + 1; j < app.helpRows.size(); j++)
            if (overlap(app.helpRows[i], app.helpRows[j])) apart = false;
    check(apart, "no two rows share a place");
    const float twoHeight = app.helpContentHeight;
    check(app.helpContentHeight > app.helpVisibleHeight && about(height(panel), 900.0f * s - 40.0f * s),
          "what does not fit a 900-high window scrolls");
    shot(app, two, "help-two-columns");
    wheel(app, -3, 500, 400);
    Frame scrolled = help(app, 1050, 900);
    check(app.helpScroll > 0.0f && two.differs(scrolled, panel), "the wheel scrolls the list");
    const D2D1_RECT_F head = D2D1::RectF(panel.left, panel.top, panel.right, panel.top + (sp24 + 28.0f) * s);
    check(!two.differs(scrolled, head), "under the title, which stays");
    app.helpScroll = 0.0f;

    // A window tall enough holds both columns whole
    help(app, 1050, 1200);
    check(app.helpContentHeight <= app.helpVisibleHeight + 0.5f &&
              about(height(helpPanelRect(app)), (sp24 * 2 + 28.0f + sp16) * s + app.helpContentHeight),
          "in a window tall enough the dialog is as tall as its columns and nothing scrolls");

    // Narrow: one column, as it was
    applyTheme(app, 5);
    Frame one = help(app, 700, 900);
    lefts.clear();
    for (const D2D1_RECT_F& r : app.helpRows)
        if (std::none_of(lefts.begin(), lefts.end(), [&](float x) { return about(x, r.left); })) lefts.push_back(r.left);
    check(lefts.size() == 1 && app.helpContentHeight > twoHeight * 1.5f,
          "at 700 the groups are one column, more than half again as long");
    shot(app, one, "help-one-column-dark");
    app.showHelp = false;
    app.helpScroll = 0.0f;
    applyTheme(app, 0);
}

// --- The editors' dialogs and the start page ---------------------------------
//
// The shortcut editor and the theme editor had their titles at 28 light and
// rows of 30; the start page had text at 11.5, 12.5 and 13.5.

void dialogsAndStart(App& app) {
    using namespace uiscale;
    const float s = app.contentScale;
    applyTheme(app, 0);
    app.width = 1050;
    app.height = 900;
    updateOverlayFormats(app);
    check(app.themeTitleFormat && about(app.themeTitleFormat->GetFontSize(), fontSize(Type::Title) * s) &&
              app.themeTitleFormat->GetFontWeight() == DWRITE_FONT_WEIGHT_SEMI_BOLD,
          "the editors' titles are in the scale's Title: 20 semibold, where they were 28 light");

    // The shortcut editor
    app.showShortcutEditor = true;
    app.shortcutEditorRow = -1;
    Frame keys = draw(app, [&] { renderShortcutEditor(app); });
    int rows = 0;
    bool rowsOk = true, touching = true;
    float lastBottom = -1.0f;
    for (const auto& hit : app.shortcutHits) {
        if (width(hit.first) < 300.0f * s) continue;  // a row, not a button
        ++rows;
        rowsOk = rowsOk && about(height(hit.first), rowMenu * s - 4.0f * s);
        if (lastBottom >= 0.0f && !about(hit.first.top - lastBottom, 4.0f * s)) touching = false;
        lastBottom = hit.first.bottom;
    }
    check(rows >= 10 && rowsOk && touching, "the shortcut editor's rows are a menu's row apart");
    shot(app, keys, "shortcut-editor");
    app.showShortcutEditor = false;

    // The theme editor, opened as Settings opens it
    app.showSettings = true;
    app.settingsAnimation = 1.0f;
    app.settingsSection = 1;
    draw(app, [&] { renderSettingsOverlay(app); });
    for (const auto& hit : app.settingsHits)
        if (hit.second == SET_NEW_THEME) { click(app, hit.first); break; }
    check(app.showThemeEditor && !app.showSettings, "Settings' New opens the theme editor");
    Frame editor = draw(app, [&] { renderThemeEditor(app); });
    shot(app, editor, "theme-editor");
    app.showThemeEditor = false;
    app.showSettings = false;

    // The start page
    Frame start = draw(app, [&] { renderStartPage(app); });
    check(!start.empty(), "the start page draws");
    shot(app, start, "start-page");
}

// --- The tab row and the window's edge ---------------------------------------
//
// The window had no edge (its border was the tab row's own colour), the row
// and the page were 4.5% apart with no line between, the chosen tab was held
// apart by a shadow, tabs at rest had no shape, and the names, the + and the
// window's buttons stood on three lines (20, 23 and 25).

bool same(D2D1_COLOR_F a, D2D1_COLOR_F b, float within = 0.02f) {
    return std::fabs(a.r - b.r) <= within && std::fabs(a.g - b.g) <= within && std::fabs(a.b - b.b) <= within;
}

// The middle of what is drawn in a box, top to bottom: the rows in which a
// pixel is not the box's ground. Negative when nothing is drawn.
float inkCentre(const Frame& frame, const D2D1_RECT_F& box, D2D1_COLOR_F ground, float within = 0.10f) {
    int first = -1, last = -1;
    for (int y = (int)box.top; y < (int)box.bottom; y++)
        for (int x = (int)box.left; x < (int)box.right; x++)
            if (!same(frame.at((float)x, (float)y), ground, within)) {
                if (first < 0) first = y;
                last = y;
                break;
            }
    return first < 0 ? -1.0f : (first + last + 1) * 0.5f;
}

const App::TabHit* tabHit(const App& app, int index) {
    for (const auto& hit : app.tabHits)
        if (hit.index == index) return &hit;
    return nullptr;
}

void tabRow(App& app) {
    const float s = app.contentScale;
    app.width = 1050;
    app.height = 300;
    app.tabs.resize(3);
    app.activeTab = 0;
    app.hoveredTab = -1;
    app.mouseX = app.mouseY = -100;
    // The chosen tab takes the open document's name; the others get the
    // same one, so that the letters measured stand alike
    draw(app, [&] { renderTabStrip(app); });
    for (auto& tab : app.tabs) tab.title = app.tabs[0].title;

    for (int theme : {0, 5}) {
        applyTheme(app, theme);
        const std::string name = theme ? "Midnight" : "Paper";
        Frame row = draw(app, [&] { renderTabStrip(app); });
        const float stripH = chromeTopHeight(app);
        const float centre = tabRowCentre(app);
        const D2D1_COLOR_F ground = tabStripBackground(app), edge = tabStripEdge(app), page = app.theme.background;
        const App::TabHit* chosen = tabHit(app, 0);
        const App::TabHit* second = tabHit(app, 1);
        const App::TabHit* third = tabHit(app, 2);
        const App::TabHit* plus = tabHit(app, -2);
        check(chosen && second && third && plus, name + ": the row has its three tabs and the +");
        if (!chosen || !second || !third || !plus) continue;

        // The line under the row, open under the chosen tab
        const float lineY = stripH - 0.5f;
        check(same(row.at((second->rect.left + second->rect.right) * 0.5f, lineY), edge) &&
                  same(row.at(app.width - 200.0f * s, lineY), edge) && same(row.at(2.0f, lineY), edge),
              name + ": a hairline in the edge's colour parts the row from the page");
        check(same(row.at((chosen->rect.left + chosen->rect.right) * 0.5f, lineY), page),
              name + ": the line is open where the chosen tab meets the page");
        check(contrast(edge, ground) >= 1.25f, name + ": the edge stands out from the row's ground");

        // The chosen tab has an edge and no shadow
        const float midY = (chosen->rect.top + stripH) * 0.5f;
        check(!same(row.at((chosen->rect.left + chosen->rect.right) * 0.5f, chosen->rect.top + 0.5f), page) &&
                  !same(row.at(chosen->rect.left + 0.5f, midY), page) &&
                  same(row.at((chosen->rect.left + chosen->rect.right) * 0.5f, midY + 6.0f * s), page),
              name + ": the chosen tab is the page's colour inside an edge of its own");
        check(same(row.at(chosen->rect.left - 4.0f * s, midY), ground, 0.004f) &&
                  same(row.at(chosen->rect.left + 60.0f * s, chosen->rect.top - 2.0f * s), ground, 0.004f),
              name + ": and casts no shadow on the row around it");

        // Names, the + and the window's close cross on one line
        const D2D1_RECT_F nameChosen = D2D1::RectF(chosen->rect.left + 12.0f * s, chosen->rect.top + 3.0f * s,
                                                   chosen->rect.left + 110.0f * s, stripH - 3.0f * s);
        const D2D1_RECT_F nameSecond = D2D1::RectF(second->rect.left + 12.0f * s, chosen->rect.top + 3.0f * s,
                                                   second->rect.left + 110.0f * s, stripH - 3.0f * s);
        // A name at rest is fainter: its faintest rows count too. The names were 2 apart.
        const float a = inkCentre(row, nameChosen, page, 0.03f), b = inkCentre(row, nameSecond, ground, 0.03f);
        check(a > 0.0f && b > 0.0f && std::fabs(a - b) < 0.6f,
              name + ": a tab's name stands at the same height chosen or not");
        check(std::fabs(a - centre) < 2.6f * s, name + ": on the row's centre line");
        const float plusInk = inkCentre(row, plus->rect, ground);
        const D2D1_RECT_F closeBox = captionButtonRect(app, 2);
        const float closeInk = inkCentre(row, D2D1::RectF(closeBox.left + 4.0f, closeBox.top + 2.0f, closeBox.right - 4.0f,
                                                          stripH - 3.0f),
                                         ground);
        check(std::fabs(plusInk - centre) < 0.8f && std::fabs(closeInk - centre) < 0.8f,
              name + ": the + and the window's close cross are centred on that line too");

        // A line between two tabs at rest, none beside the chosen one
        const float gapRest = second->rect.right + 1.0f, gapChosen = chosen->rect.right + 1.0f;
        check(!same(row.at(gapRest, centre), ground) && same(row.at(gapRest, chosen->rect.top + 1.0f), ground, 0.004f),
              name + ": a thin line stands between two tabs at rest, shorter than the row");
        check(same(row.at(gapChosen, centre), ground, 0.004f), name + ": none beside the chosen tab");
        app.hoveredTab = 1;
        Frame hovered = draw(app, [&] { renderTabStrip(app); });
        check(same(hovered.at(gapRest, centre), ground, 0.004f), name + ": none beside a tab under the pointer");
        app.hoveredTab = -1;
        shot(app, row, theme ? "tab-row-dark" : "tab-row-light");
    }

    // The window's border is that edge, in every built-in theme
    bool edged = true, stepped = true;
    for (int theme = 0; theme < 10; theme++) {
        applyTheme(app, theme);
        applyWindowChrome(app);
        const D2D1_COLOR_F edge = tabStripEdge(app), ground = tabStripBackground(app);
        const COLORREF wanted = RGB((BYTE)(edge.r * 255.0f + 0.5f), (BYTE)(edge.g * 255.0f + 0.5f), (BYTE)(edge.b * 255.0f + 0.5f));
        const COLORREF row = RGB((BYTE)(ground.r * 255.0f + 0.5f), (BYTE)(ground.g * 255.0f + 0.5f), (BYTE)(ground.b * 255.0f + 0.5f));
        if (app.windowBorder != wanted || app.windowBorder == row || contrast(edge, ground) < 1.25f) edged = false;
        if (!app.theme.isDark && contrast(app.theme.background, ground) < 1.12f) stepped = false;
    }
    check(edged, "in all ten themes the window's border is the row's edge colour, not the row's own");
    check(stepped, "and in the light ones the row is a clear step under the page");
    applyTheme(app, 0);
    applyWindowChrome(app);
    app.tabs.clear();
    app.height = 900;
}

}  // namespace

int runUiSurfacesTests(const char* fixtures) {
    const auto dir = fs::current_path();
    g_frames = dir / "frames";
    fs::create_directories(g_frames);
    std::error_code ec;
    fs::copy_file(fs::path(fixtures) / "themes.ini", dir / "fixture-themes.ini", fs::copy_options::overwrite_existing, ec);
    loadLanguageOverrides();
    auto state = std::make_unique<App>();
    App& app = *state;
    app.hwnd = CreateWindowExW(0, L"STATIC", L"Interface surface tests", WS_POPUP, 0, 0, 1050, 900,
                               nullptr, nullptr, nullptr, nullptr);
    if (!app.hwnd || !initD2D(app) || !createRenderTarget(app)) return 2;
    app.width = 1050;
    app.height = 900;
    updateTextFormats(app);
    Settings settings;
    settings.keyProfile = "windows";
    applyKeymap(app, settings);
    applyTheme(app, 0);
    currentFolder(app, fixtures);
    check(openDocumentInViewer(app, (fs::path(fixtures) / "surfaces.md").wstring()), "the fixture opens behind the surfaces");

    quickThemes(app);
    themeChooser(app);
    menus(app);
    sidePanels(app);
    shortcutList(app);
    dialogsAndStart(app);
    tabRow(app);

    DestroyWindow(app.hwnd);
    app.hwnd = nullptr;
    state.reset();
    CoUninitialize();
    std::cout << "Interface surfaces: " << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}

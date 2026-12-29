#ifndef TINTA_UTILS_H
#define TINTA_UTILS_H

#include "app.h"
#include <string>
#include <string_view>

// Simple inline element rendering
struct InlineSpan {
    std::wstring text;
    D2D1_COLOR_F color;
    IDWriteTextFormat* format;
    std::string linkUrl;
    bool underline;
};

std::wstring toWide(const std::string& str);
float measureText(App& app, const std::wstring& text, IDWriteTextFormat* format);
// A letter's lower case for matching without regard to case, one entry per
// UTF-16 code unit: every capital Windows lowers one to one (accented Latin,
// Greek, Cyrillic and the rest), where the C library's towlower knows only
// A to Z in the locale Tinta runs in. A unit in gives a unit out, so an
// offset in folded text is the same offset in the text. Built on first use,
// from any thread.
const wchar_t* caseFoldTable();
// The text with every letter folded through caseFoldTable
std::wstring toLower(const std::wstring& str);
std::wstring_view textViewForRect(const App& app, const App::TextRect& tr);

// Word/line boundary helpers (offset-based word/line selection lives in
// selection.h)
bool isWordBoundary(wchar_t c);
const App::TextRect* findTextRectAt(const App& app, int x, int y);

void updateWindowTitle(App& app);
// Ctrl+N: spawns a second Tinta window on an untitled quick note
void launchQuickNoteWindow();
void openUrl(const std::string& url);
// Opens the clipboard, trying again for up to about 50 ms: Remote Desktop's
// clipboard sync, clipboard history and clipboard managers hold it open for
// a moment after each change. held is set when it stayed held.
bool openClipboard(HWND hwnd, bool* held = nullptr);
// A copy that found the clipboard held for longer copied nothing: a
// warning says so (warnings show with notifications off too)
void signalClipboardBusy(App& app);
bool copyToClipboard(HWND hwnd, const std::wstring& text, bool* held = nullptr);
// The clipboard's text, or nothing when it holds none or stays held
std::wstring readClipboardText(HWND hwnd);
// Plain text plus an HTML fragment ("HTML Format") for rich paste targets
bool copyRichTextToClipboard(HWND hwnd, const std::wstring& text,
                             const std::wstring& htmlFragment, bool* held = nullptr);
// The CF_HTML payload (UTF-8, with its offset header) for a fragment
std::string clipboardHtml(const std::wstring& htmlFragment);
// Outlook's compose font (its ComposeFontComplex style) as CSS that only
// Word-based editors read: a paste into Outlook matches the mail around
// it, and web mail keeps its own font
std::string composeFontCss(const std::string& style);
// What a code block's Copy button puts on the clipboard: its lines without
// the line break that ends the last one (#269)
std::wstring codeCopyText(const std::wstring& code);
// Resolve UTF-8 document paths without a MAX_PATH-sized buffer (#203).
std::wstring absoluteFilePath(const std::string& path);
// Compare normalized Windows paths or individual components independent of the CRT locale.
bool samePathText(std::wstring_view a, std::wstring_view b);
void copyFilePath(App& app, HWND hwnd, const std::string& path);
void extractText(const ElementPtr& elem, std::wstring& out);

std::string slugifyHeading(const std::wstring& text);
void scrollToHeadingY(App& app, float headingY);
// Document Y of an in-document link target: a footnote, a heading slug, or
// an <a id>/<a name> anchor (#255)
bool documentTargetY(App& app, const std::string& id, float& y);
bool scrollToHeadingId(App& app, const std::string& id);
void handleLinkClick(App& app);
// A link clicked that leaves the page (a web address, a file, a note) is
// visited from now on, and the page is laid out again in its new colour.
// A jump inside the page, a missing file's offer and Tinta's own chips are
// not. True when it was not visited before.
bool markLinkVisited(App& app, const std::string& url);

#endif // TINTA_UTILS_H

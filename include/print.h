#ifndef TINTA_PRINT_H
#define TINTA_PRINT_H

#include "app.h"

// Prints the current document through the Windows print pipeline
// (ID2D1PrintControl). The user picks any installed printer — including
// "Microsoft Print to PDF" — from the standard dialog. Rendering uses a
// dedicated light print palette in the active theme's fonts.
bool printDocument(App& app);
// What the print queue and a PDF's properties call the document: its file's
// name, as an HTML export has it, and never the folder it is in (#384)
std::wstring printJobName(const App& app);

// Print preview overlay: Ctrl+P opens it, the user flips through the
// paginated pages, then confirms into the printer dialog or cancels.
// Pages are previewed at the default printer's paper size (A4 fallback);
// printDocument re-paginates for whatever printer is finally chosen.
void openPrintPreview(App& app, HWND hwnd);
void closePrintPreview(App& app, HWND hwnd);
void printPreviewSetPage(App& app, int page);   // clamps and re-rasterizes
void printPreviewConfirm(App& app, HWND hwnd);  // close overlay, run the dialog

// Paper formats offered by the preview. The choice is preset into the
// printer dialog's DEVMODE, and the dialog's final answer still wins.
struct PrintPaper {
    const wchar_t* name;
    float w, h;      // portrait DIPs at 96/inch
    short dmPaper;   // DMPAPER_* constant
};
inline constexpr PrintPaper PRINT_PAPERS[] = {
    {L"A4",     794.0f,  1123.0f, 9},   // DMPAPER_A4
    {L"Letter", 816.0f,  1056.0f, 1},   // DMPAPER_LETTER
    {L"Legal",  816.0f,  1344.0f, 5},   // DMPAPER_LEGAL
    {L"A3",     1123.0f, 1587.0f, 8},   // DMPAPER_A3
};
inline constexpr int PRINT_PAPER_COUNT = 4;

// Re-paginates the open preview for a new paper size / orientation
void printPreviewSetFormat(App& app, int paper, bool landscape);

// Lays the open preview out again: an image or a PlantUML diagram that
// finished while it was open takes its place in the pages (no-op when closed)
void printPreviewRefresh(App& app);
// The print palette: a white page in the screen theme's faces
D2DTheme printTheme(const D2DTheme& screen);

// Page margins the preview offers, in mm: 0.5, 0.75 (the default) and 1 in.
// settings.ini's printMarginMm takes any value from 5 to 50 (#257).
inline constexpr float PRINT_MARGINS_MM[] = {12.7f, 19.05f, 25.4f};
inline constexpr int PRINT_MARGIN_COUNT = 3;

// Sets the margin on every side, re-paginates an open preview and saves it.
// It wins over a paper's geometry: margin= for the document.
void printPreviewSetMargin(App& app, float mm);

// Paper options (docs/specs/scholar.md, phase 3). A paper's front matter
// sets them - pandoc's classoption: twocolumn, and page numbers and
// running heads for a title block - and the preview toggles them for the
// document in a row of its own under the header.
enum PrintOption { PRINT_TWO_COLUMNS, PRINT_PAGE_NUMBERS, PRINT_RUNNING_HEADS, PRINT_OPTION_COUNT };
inline constexpr float PRINT_OPTION_ROW_H = 36.0f;  // DIPs at 100%
void printPreviewToggle(App& app, int option);

// Debug/testing: renders each paginated page to <outDir>\page-N.png using
// the same layout and pagination as printing. Returns the page count.
int printDebugPages(App& app, const std::wstring& outDir);

// Link peek: renders the top of another markdown file at the live theme
// into a 2x bitmap (caller releases). heightDips shrinks to the target's
// content height when the document is shorter than the request.
// Sheets: lay out the current document at a width (print layout must be
// entered by the caller), then replay a slice of it into a device context.
// Live replays the screen's own layout in slices the same way, its text in
// colour fonts.
void layoutForWidth(App& app, float widthDips);
void drawLayoutRange(App& app, ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush,
                     float yStart, float yEnd, float offsetX, float offsetY,
                     D2D1_DRAW_TEXT_OPTIONS textOptions = D2D1_DRAW_TEXT_OPTIONS_NONE);

ID2D1Bitmap* renderPeekSource(App& app, const std::wstring& path, const std::string& source,
                              float widthDips, float& heightDips, bool folderPreview = false);
ID2D1Bitmap* renderPeekBitmap(App& app, const std::wstring& path,
                              float widthDips, float& heightDips);

#endif // TINTA_PRINT_H

#ifndef TINTA_EXPORT_H
#define TINTA_EXPORT_H

#include "app.h"
#include "mermaid_ext.h"
#include <windows.h>
#include <string>

// "Export as..." (#export_as): a save dialog whose file-type filter picks
// the format. HTML is generated directly from the element tree with the
// active theme inlined; diagrams and math become standalone SVG. DOCX packs
// OOXML into a stored zip, with diagrams and math rasterized to PNG through
// the same primitives.

// Opens the dialog and dispatches on the chosen filter/extension
void exportDocumentAs(App& app, HWND hwnd);

// A read-only window can export a copy, but never over one of its
// documents, including a different name for the same file (#346).
bool exportWouldOverwriteSource(const App& app, const std::wstring& path);

// Direct writers (also callable from tests/tools)
bool exportHtmlFile(App& app, const std::wstring& path);
bool exportDocxFile(App& app, const std::wstring& path);
// PDF rides the print pipeline into the Microsoft Print to PDF driver with
// the job output redirected to the file: vector pages, embedded fonts, no
// dialog (print.cpp)
bool exportPdfFile(App& app, const std::wstring& path);

// Any native diagram source -> prims at the given scale; flowcharts go
// through their export mirror, other families through mermaidext. ok=false
// means the caller should show the source instead. (export_html.cpp)
mermaidext::Built buildDiagramPrims(App& app, const std::string& sourceUtf8,
                                    float scale);
mermaidext::Built buildFlowchartPrims(App& app, const std::string& sourceUtf8,
                                      float scale);

// Rasterizes a diagram at 2x and puts it on the clipboard as CF_DIB plus
// a PNG stream, for pasting into slides/chats/documents (export_docx.cpp).
// held is set when the clipboard stayed held by another program.
bool copyDiagramImage(App& app, HWND hwnd, const std::string& sourceUtf8,
                      bool* held = nullptr);

// Rasterizes a native Mermaid diagram into a high-DPI ID2D1Bitmap for the
// viewer lightbox (caller owns the returned reference). (export_docx.cpp)
ID2D1Bitmap* renderDiagramBitmap(App& app, const std::string& sourceUtf8,
                                 float scale = 3.0f);

// Puts a rendered PlantUML PNG (the queue's cached file) on the clipboard
// at 2x, composited over the active theme background (export_docx.cpp)
bool copyPlantumlImageToClipboard(App& app, const std::wstring& pngPath,
                                  bool* held = nullptr);

// Clipboard bitmap -> PNG file (editor image paste; export_docx.cpp)
bool clipboardImageToPngFile(App& app, HWND hwnd, const std::wstring& path);

#endif  // TINTA_EXPORT_H

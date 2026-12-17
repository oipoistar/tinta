#ifndef TINTA_SEARCH_H
#define TINTA_SEARCH_H

#include "app.h"

// Returns false for an invalid pattern. Ordinary Find never compiles a regex.
bool prepareSearch(App& app);
void performSearch(App& app);
void mapSearchMatchesToLayout(App& app);
void scrollToCurrentMatch(App& app);

// A piece of a match as it is marked on the page: the part of the match
// that lies on one text rect, in document coordinates
struct SearchHighlight {
    D2D1_RECT_F rect;
    size_t matchIndex;
};

// The marks of the matches on the lines between two heights of the
// document. A frame asks for the lines it draws: a letter found two hundred
// thousand times was measured two hundred thousand times for every frame.
void searchHighlightRects(const App& app, float top, float bottom,
                          std::vector<SearchHighlight>& out);

// Find/Replace share real single-line editing and exclusive typing focus (#223).
void openSearchInput(App& app, bool replace = false);
void focusSearchInput(App& app, bool replace);
void releaseSearchInput(App& app);
void closeSearchInput(App& app);
void focusSourceEditor(App& app);
bool sourceEditorHasFocus(const App& app);
bool searchInputKeyDown(App& app, HWND hwnd, WPARAM key);
// F3 and Shift+F3 (#335): the next or the previous match of the open bar,
// wherever the keyboard is. With the bar closed it opens on the word
// searched last, at the match after (or before) the one it was closed on
void searchInputRepeat(App& app, HWND hwnd, bool backward);
void searchInputChar(App& app, HWND hwnd, wchar_t ch);
bool searchInputMouseDown(App& app, HWND hwnd, float x, float y, bool fromTouch = false);
bool searchInputMouseMove(App& app, float x, float y);
void searchInputMouseUp(App& app);
void renderSearchField(App& app, int field, const D2D1_RECT_F& textRect,
                       const D2D1_RECT_F& hitRect, const wchar_t* placeholder, float alpha);
bool searchInputCaretPoint(App& app, D2D1_POINT_2F& point);

// Folder-wide search: scans sibling .md files for the current query on a
// worker thread; results arrive via WM_APP_FOLDER_SEARCH
void startFolderSearchScan(App& app);
void completeFolderSearch(App& app, void* results);
void clearFolderSearch(App& app);

#endif // TINTA_SEARCH_H

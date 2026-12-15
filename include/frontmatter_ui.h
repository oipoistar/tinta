#pragma once
#include "app.h"

enum FrontmatterAction {
    FM_HIDDEN=3000, FM_SHOWN, FM_OTHER, FM_TABLE,
    FM_PICK=7000, FM_LIMIT_DOWN=7100, FM_LIMIT_UP,
    FM_ROW=10000 // row * 8 + drag, show, left, right, label, format
};
void persistFrontmatter(const App& app);
void observeFrontmatter(App& app, const std::vector<fm::Property>& properties);
std::string frontmatterSeenKey(const App& app);
void renderFrontmatterSettings(App& app, const D2D1_RECT_F& area);
bool frontmatterAction(App& app, int action);
bool frontmatterMouseDown(App& app, float x, float y);
void frontmatterMouseMove(App& app, float x, float y);
bool frontmatterMouseUp(App& app, float x, float y);
void frontmatterScroll(App& app, float delta);
// A value as the property strip shows it, dates and counts in the words of
// the language at that index
std::wstring frontmatterValue(int language, const fm::Property& property, fm::Format format,
                              const std::string& now);
// Same layout for the document and the settings preview.
float layoutFrontmatterStrip(App& app, const std::vector<fm::Property>& properties,
                             float x, float y, float width, float scale, bool preview=false);
void renderFrontmatterOverflow(App& app);

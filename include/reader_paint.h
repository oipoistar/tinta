#pragma once

#include "app.h"

// Both first-frame GDI and interactive Direct2D use the same positions,
// labels and clipping for the optional reader margin and tab sidebar.
struct ReaderPainter {
    virtual void fill(D2D1_RECT_F box, float radius, D2D1_COLOR_F color) = 0;
    virtual void label(const wchar_t* text, D2D1_RECT_F box, D2D1_COLOR_F color) = 0;
    virtual void mark(D2D1_ELLIPSE dot, bool filled, D2D1_COLOR_F color) = 0;
    virtual void line(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_COLOR_F color, float width) = 0;
protected:
    ~ReaderPainter() = default;
};

IDWriteTextLayout* panelLabelLayout(App& app, const wchar_t* text, const D2D1_RECT_F& rect);
void paintReaderLines(App& app, ReaderPainter& painter);
void paintVerticalTabs(App& app, ReaderPainter& painter);

#ifndef TINTA_RENDER_H
#define TINTA_RENDER_H

#include "app.h"
#include "mermaid_ext.h"

#include <functional>

// Full synchronous layout of the whole document
void layoutDocument(App& app);

// Lays out from the top through ~2 viewports past the current scroll, then
// returns so the first frame can present. If blocks remain, layoutComplete is
// false and the caller posts WM_APP_LAYOUT_CHUNK to continue.
void layoutDocumentViewportFirst(App& app);

// Continues an incomplete layout for at most budgetUs. Returns true when done.
bool layoutDocumentContinue(App& app, int64_t budgetUs);

// Synchronously finishes any incomplete/dirty layout (search, TOC, End key)
void ensureLayoutComplete(App& app);

// The arrowheads, circles and crosses a flowchart edge ends in, on screen
// and on paper: moved by (dx, dy) and in the brush's colour. Says how many
// drawing calls that took.
int drawConnectorMarks(ID2D1RenderTarget* target, ID2D1Brush* brush,
                       const App::LayoutConnector& connector, float dx, float dy);

// #340: a shaped text layout holds some 19 KB that nothing gives back while
// it lives. Past app.textLayoutBudget shaped layouts, restFarTextLayouts
// gives the runs far from the window a twin that is not shaped yet, which
// draws and hit-tests the same once it is asked to. restTextLayouts does it
// for every run `keep` does not hold on to and says how many it rested
void restFarTextLayouts(App& app);
size_t restTextLayouts(App& app, const std::function<bool(const App::LayoutTextRun&)>& keep);

// Only skip whole groups whose complete vertical extent misses the view.
// Incremental layouts do not yet have an index and take the linear path.
template<class Draw>
void drawTextInView(App& app, float top, float bottom, Draw draw) {
    auto& runs = app.layoutTextRuns;
    auto visit = [&](size_t first, size_t last) {
        for (size_t i = first; i < last; ++i) {
            auto& run = runs[i];
            if (run.bounds.bottom < top || run.bounds.top > bottom) continue;
            draw(run);
        }
    };
    if (app.textBands.empty()) {
        visit(0, runs.size());
        return;
    }
    size_t first = 0;
    for (const auto& band : app.textBands) {
        const size_t last = std::min(first + App::textBandSize, runs.size());
        if (band.bottom >= top && band.top <= bottom) visit(first, last);
        first = last;
    }
}

// UI-thread completion for WM_APP_IMAGE_READY: takes ownership of the
// AsyncImageResult, updates the image cache, and triggers a reflow
void completeAsyncImage(App& app, void* asyncResult);
void discardAsyncImage(void* asyncResult);

// Theme color for a diagram primitive's role (shared with the exporters),
// after a CSS theme's --mermaid-* variables; PlantUML's preamble takes the
// page's own, the variables being Mermaid's
D2D1_COLOR_F resolveDiagramRole(const App& app, const mermaidext::Prim& prim,
                                mermaidext::Role role);
D2D1_COLOR_F plantumlRoleColor(const App& app, mermaidext::Role role);

// What a flowchart draws with: a CSS theme's --mermaid-* variables where
// it sets them (docs/css-themes.md), else the page's colours. The reading
// view and the exports share it
struct FlowchartColors {
    D2D1_COLOR_F nodeFill, nodeBorder, nodeText;
    D2D1_COLOR_F line;                                     // edges and their arrows
    D2D1_COLOR_F labelFill, labelBorder, labelText;        // the chips on edges
    D2D1_COLOR_F clusterFill, clusterBorder, clusterText;  // subgraphs
};
FlowchartColors flowchartColors(const App& app);

// A list item's bullet as the page and Live draw it: a disc, a circle, then
// a square by how deep its list sits, and the next level round again (#315).
// It stands a little before the item's text at `textX`, halfway up the
// letters on `baseline`.
App::LayoutShape listBullet(float textX, float baseline, float em, int depth, D2D1_COLOR_F color);

// Under the pointer resting on a citation, the references it cites; on a
// reference to a figure or table, its caption (docs/specs/scholar.md).
// Drawn in document coordinates, as the front matter's overflow card is
void renderReferenceCard(App& app);

#endif // TINTA_RENDER_H

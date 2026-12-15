// Live text, drawn (live_text.h): the text laid out with its Markdown
// showing only on the caret's line, the slash menu and [[ names under the
// caret, and the format bar over a selection.

// DirectWrite does the work here: compiled for size
#pragma optimize("s", on)

#include "live_text.h"
#include "d2d_init.h"
#include "font_faces.h"
#include "page_style.h"
#include "i18n.h"
#include "render.h"
#include "syntax.h"
#include "ui_paint.h"
#include "utils.h"

#include <dwrite_3.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <map>

using Microsoft::WRL::ComPtr;

namespace live {

namespace {

// Drawn in place of Markdown's own characters on the lines away from the
// caret: nothing at all, a bullet, a task box (ticked or not), a quote's
// bar or a divider's rule. The text stays as typed; only its look changes.
class MarkObject final : public IDWriteInlineObject {
public:
    enum Kind { Hidden, Bullet, Box, Checked, Quote, Rule, Space };
    MarkObject(Kind kind, float size, float width, ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush, D2D1_COLOR_F text,
               D2D1_COLOR_F accent, std::optional<D2D1_COLOR_F> rule = std::nullopt, int depth = 0)
        : kind_(kind), size_(size), width_(width), target_(target), brush_(brush), text_(text), accent_(accent), rule_(rule),
          depth_(depth) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteInlineObject)) {
            *out = static_cast<IDWriteInlineObject*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = (ULONG)InterlockedDecrement(&refs_);
        if (!left) delete this;
        return left;
    }

    HRESULT STDMETHODCALLTYPE Draw(void*, IDWriteTextRenderer*, FLOAT x, FLOAT y, BOOL, BOOL, IUnknown*) override {
        if (!target_ || !brush_ || kind_ == Hidden) return S_OK;
        float u = size_;
        float mid = y + u * 0.8f - u * 0.3f;  // halfway up a lowercase letter
        auto color = [&](D2D1_COLOR_F c, float a) {
            c.a = a;
            brush_->SetColor(c);
        };
        if (kind_ == Bullet) {
            // The page's bullet for its depth, as far before the text; with
            // no room for a step it keeps to the mark's own place
            App::LayoutShape bullet = listBullet(width_ > 0 ? x + width_ : x + u * 0.76f, y + u * 0.8f, u, depth_, text_);
            color(text_, 1.0f);
            const D2D1_RECT_F& r = bullet.rect;
            if (bullet.type == App::LayoutShapeType::Rectangle) {
                target_->FillRectangle(r, brush_);
            } else {
                D2D1_ELLIPSE disc = D2D1::Ellipse(D2D1::Point2F((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f),
                                                  (r.right - r.left) * 0.5f, (r.bottom - r.top) * 0.5f);
                if (bullet.fill.a > 0.0f) target_->FillEllipse(disc, brush_);
                else target_->DrawEllipse(disc, brush_, bullet.strokeWidth);
            }
        } else if (kind_ == Box || kind_ == Checked) {
            D2D1_ROUNDED_RECT box =
                D2D1::RoundedRect(D2D1::RectF(x + u * 0.08f, mid - u * 0.36f, x + u * 0.8f, mid + u * 0.36f), u * 0.14f, u * 0.14f);
            if (kind_ == Checked) {
                color(accent_, 1.0f);
                target_->FillRoundedRectangle(box, brush_);
                color(D2D1::ColorF(1, 1, 1), 1.0f);
                target_->DrawLine(D2D1::Point2F(x + u * 0.24f, mid), D2D1::Point2F(x + u * 0.4f, mid + u * 0.17f), brush_, u * 0.1f);
                target_->DrawLine(D2D1::Point2F(x + u * 0.4f, mid + u * 0.17f), D2D1::Point2F(x + u * 0.66f, mid - u * 0.2f),
                                  brush_, u * 0.1f);
            } else {
                color(text_, 0.6f);
                target_->DrawRoundedRectangle(box, brush_, u * 0.07f);
            }
        } else if (kind_ == Quote) {
            color(accent_, 0.6f);
            target_->FillRectangle(D2D1::RectF(x + u * 0.08f, y - u * 0.2f, x + u * 0.2f, y + u * 1.25f), brush_);
        } else if (kind_ == Rule) {
            // The theme's hr= as the page draws it, else the text faintly
            if (rule_) color(*rule_, 1.0f);
            else color(text_, 0.3f);
            target_->FillRectangle(D2D1::RectF(x, mid, x + width_, mid + std::max(1.0f, u * 0.07f)), brush_);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* metrics) override {
        // No taller than the line's own letters, so lines keep their height
        static const float widths[] = {0.0f, 0.55f, 1.05f, 1.05f, 0.45f, 0.0f, 0.0f};
        metrics->width = width_ > 0 || kind_ == Rule || kind_ == Space ? width_ : widths[kind_] * size_;
        metrics->height = size_;
        metrics->baseline = size_ * 0.8f;
        metrics->supportsSideways = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* overhangs) override {
        *overhangs = {};
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBreakConditions(DWRITE_BREAK_CONDITION* before, DWRITE_BREAK_CONDITION* after) override {
        *before = *after = DWRITE_BREAK_CONDITION_NEUTRAL;
        return S_OK;
    }

private:
    volatile LONG refs_ = 1;
    Kind kind_;
    float size_, width_;
    ID2D1RenderTarget* target_;
    ID2D1SolidColorBrush* brush_;
    D2D1_COLOR_F text_, accent_;
    std::optional<D2D1_COLOR_F> rule_;
    int depth_;
};

// Formats the engine lays text out with, kept for the factory's life
IDWriteTextFormat* baseFormat(App& app, const std::wstring& face, float size, bool wrap) {
    static std::map<std::wstring, IDWriteTextFormat*> cache;
    static IDWriteFactory* owner = nullptr;
    if (owner != app.dwriteFactory) {
        for (auto& entry : cache) {
            if (entry.second) entry.second->Release();
        }
        cache.clear();
        owner = app.dwriteFactory;
    }
    std::wstring key = face + L"|" + std::to_wstring((int)std::lround(size * 8)) + (wrap ? L"w" : L"n");
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    IDWriteTextFormat* fmt = nullptr;
    const wchar_t* family = face.empty() ? L"Segoe UI" : face.c_str();
    app.dwriteFactory->CreateTextFormat(fontfaces::name(family), fontfaces::collection(family), DWRITE_FONT_WEIGHT_NORMAL,
                                        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, std::max(1.0f, size), L"en-us",
                                        &fmt);
    if (fmt) {
        useUiFontFallback(app, fmt);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        if (!wrap) fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    cache[key] = fmt;
    return fmt;
}

// A line's own height in a format, over its size
float naturalHeight(App& app, IDWriteTextFormat* fmt) {
    static std::map<IDWriteTextFormat*, float> cache;
    auto it = cache.find(fmt);
    if (it != cache.end()) return it->second;
    float ratio = 1.33f;
    IDWriteTextLayout* probe = nullptr;
    app.dwriteFactory->CreateTextLayout(L"Ag", 2, fmt, 1000.0f, 1000.0f, &probe);
    if (probe) {
        DWRITE_LINE_METRICS line{};
        UINT32 count = 0;
        if (SUCCEEDED(probe->GetLineMetrics(&line, 1, &count)) && count && fmt->GetFontSize() > 0) {
            ratio = line.height / fmt->GetFontSize();
        }
        probe->Release();
    }
    cache[fmt] = ratio;
    return ratio;
}

std::wstring lookKey(const Look& look) {
    wchar_t buf[96];
    swprintf_s(buf, L"|%.2f|%.2f|%.2f|%.2f|%d|%.3f%.3f%.3f|%.1f|%.1f", look.size, look.codeSize, look.headingSize[0],
               look.lineHeight, look.markdown ? 1 : 0, look.text.r, look.accent.g, look.code.b, look.codeInset,
               look.listIndent);
    std::wstring key = look.face + L"|" + look.headingFace + L"|" + look.codeFace + buf;
    // And what a part keeps from the look it was made with: parts outlive a
    // key, so all of it is told apart here
    for (float value : {look.headingSize[1], look.headingSize[2], look.headingSize[3], look.headingSize[4], look.headingSize[5],
                        look.listIndent}) {
        swprintf_s(buf, L"|%.2f", value);
        key += buf;
    }
    for (const D2D1_COLOR_F* color : {&look.text, &look.accent, &look.codeBack, &look.inlineCodeBack, &look.mark}) {
        swprintf_s(buf, L"|%.3f%.3f%.3f%.3f", color->r, color->g, color->b, color->a);
        key += buf;
    }
    // The theme's emphasis and rule colours are drawn into the layout too
    for (const auto* color : {&look.bold, &look.italic, &look.rule}) {
        wchar_t part[40] = L"|-";
        if (*color) swprintf_s(part, L"|%.3f%.3f%.3f", (*color)->r, (*color)->g, (*color)->b);
        key += part;
    }
    return key;
}

bool blankLine(std::wstring_view s) { return s.find_first_not_of(L" \t") == std::wstring_view::npos; }

// ---, *** or ___ alone on a line
bool dividerLine(std::wstring_view s) {
    wchar_t c = 0;
    int n = 0;
    for (wchar_t ch : s) {
        if (ch == L' ') continue;
        if (ch != L'-' && ch != L'*' && ch != L'_') return false;
        if (c && ch != c) return false;
        c = ch;
        ++n;
    }
    return n >= 3;
}

}  // namespace

Look pageLook(const App& app) {
    Look look;
    const D2DTheme& th = app.theme;
    float scale = app.contentScale * app.zoomFactor;
    look.face = th.fontFamily && *th.fontFamily ? th.fontFamily : L"Segoe UI";
    look.headingFace = th.headingFontFamily && *th.headingFontFamily ? th.headingFontFamily : look.face;
    look.codeFace = th.codeFontFamily && *th.codeFontFamily ? th.codeFontFamily : L"Consolas";
    // The reading view's sizes (d2d_init.cpp) and line height (render.cpp)
    look.size = (th.bodySize > 0 ? th.bodySize : 16.0f) * scale;
    look.codeSize = (th.codeSize > 0 ? th.codeSize : 14.0f) * scale;
    const float headings[] = {32, 26, 22, 18, 16, 14};
    for (int i = 0; i < 6; ++i) {
        look.headingSize[i] = (th.headingSize[i] > 0 ? th.headingSize[i] : headings[i]) * scale;
        look.heading[i] = themeHeadingColor(th, i + 1);
    }
    look.lineHeight = themeLineHeight(th);
    look.codeInset = 12.0f * scale;
    look.listIndent = 24.0f * scale;
    // A CSS theme's code blocks, lists and quotes (page_style.h), as the
    // reading view draws them
    App& page = const_cast<App&>(app);
    if (const page::Style pre = page::lookup(page, {"pre"}); pre.has(css::Prop::PaddingLeft)) {
        look.codeInset = std::max(0.0f, pre->padding[3] * scale);
    }
    if (const page::Style list = page::lookup(page, {"ul"}); list.has(css::Prop::PaddingLeft)) {
        look.listIndent = std::max(0.0f, list->padding[3] * scale);
    }
    look.text = th.text;
    look.accent = th.accent;
    look.link = th.link;
    look.code = th.code;
    look.codeBack = th.codeBackground;
    look.inlineCodeBack = themeInlineCodeBackground(th);
    look.quote = th.blockquoteBorder;
    if (const page::Style quote = page::lookup(page, {"blockquote"}); quote.has(css::Prop::BorderLeftColor)) {
        look.quote = page::color(quote->border[3].color);
    }
    look.mark = themeHighlightBackground(th);
    look.bold = themeEmphasisColor(th, true, false);
    look.italic = themeEmphasisColor(th, false, true);
    look.selection = th.selection;
    look.rule = th.rule;
    return look;
}

size_t caretLineOf(const LiveText& e, size_t from, size_t to) {
    // A selection keeps the Markdown on the line it started from: the lines
    // it grows over stay as the page reads them, so nothing reflows under
    // the pointer or the keys while it grows (#313)
    const size_t at = e.hasSelection() ? e.anchor : e.caret;
    if (at < from || at > to) return (size_t)-1;
    return (size_t)std::count(e.text.begin() + (std::ptrdiff_t)from, e.text.begin() + (std::ptrdiff_t)at, L'\n');
}

namespace {

// The lines a part holds. A range costs time with the ranges its layout
// holds, so parts are small; a layout has a cost of its own, so not tiny
size_t partLineLimit = 32;
LayoutWork work;

bool sameCarry(const Laid::Carry& a, const Laid::Carry& b) {
    return a.inFence == b.inFence && a.inMath == b.inMath && a.inFront == b.inFront && a.frontCloses == b.frontCloses &&
           a.language == b.language && a.items == b.items && sameState(a.syntax, b.syntax);
}

// Whether front matter opened by the text's first line closes in the text
bool frontMatterCloses(const std::wstring& t) {
    size_t start = t.find(L'\n');
    while (start != std::wstring::npos) {
        ++start;
        size_t end = t.find(L'\n', start);
        const size_t stop = end == std::wstring::npos ? t.size() : end;
        size_t lead = start;
        while (lead < stop && t[lead] == L' ') ++lead;
        if (stop - lead == 3 && t.compare(lead, 3, L"---") == 0) return true;
        start = end;
    }
    return false;
}

// One part laid out and dressed: its lines as Markdown has them, after what
// the lines before it left open (part.in). Everything of the part but its
// place in the text and on the page is made here
bool buildPart(App& app, const Look& look, LayoutCache& cache, IDWriteTextFormat* fmt, const std::wstring& t, float width,
               Laid::Part& part) {
    part.layout.Reset();
    part.backs.clear();
    part.out = part.in;
    part.height = 0;
    IDWriteTextLayout* layout = nullptr;
    app.dwriteFactory->CreateTextLayout(t.data() + part.at, (UINT32)part.length, fmt, std::max(1.0f, width), 1.0e6f, &layout);
    if (!layout) return false;
    part.layout.Attach(layout);
    ++work.parts;
    if (look.lineHeight > 0) {
        ComPtr<IDWriteTextLayout3> spaced;
        if (SUCCEEDED(layout->QueryInterface(IID_PPV_ARGS(&spaced)))) {
            cache.laid.factor = look.lineHeight / naturalHeight(app, fmt);
            DWRITE_LINE_SPACING spacing{};
            spacing.method = DWRITE_LINE_SPACING_METHOD_PROPORTIONAL;
            spacing.height = cache.laid.factor;
            spacing.baseline = cache.laid.factor;
            spacing.leadingBefore = 0.0f;
            spacing.fontLineGapUsage = DWRITE_FONT_LINE_GAP_USAGE_DEFAULT;
            spaced->SetLineSpacing(&spacing);
        }
    }
    // Its lines: the break that ends the part is its last line's own
    const std::wstring_view body(t.data() + part.at, part.length - (part.broken ? 1 : 0));
    // How far down the page the part reaches: its lines' heights, without
    // the empty line a layout has after that break. (A position's place in a
    // layout is its letters' top, under what the line's spacing adds.)
    auto measure = [&] {
        part.tall = part.height = paint::metrics(layout).height;
        UINT32 count = 0;
        layout->GetLineMetrics(nullptr, 0, &count);
        std::vector<DWRITE_LINE_METRICS> lines(count);
        if (!count || FAILED(layout->GetLineMetrics(lines.data(), count, &count)) || !count) return;
        part.tall = 0;
        for (UINT32 i = 0; i + (part.broken ? 1 : 0) < count; ++i) part.tall += lines[i].height;
        part.height = (float)part.tall;
    };
    if (!look.markdown || !cache.markBrush) {
        work.lines += part.lines;
        measure();
        return true;
    }
    Laid::Carry& open = part.out;

    bool here = false;
    float lineSize = look.size;
    auto range = [](size_t at, size_t length) { return DWRITE_TEXT_RANGE{(UINT32)at, (UINT32)length}; };
    // A mark: muted on the caret's line, where it shows as typed, and
    // replaced by `kind` away from it
    auto mark = [&](size_t at, size_t length, MarkObject::Kind kind, float objectWidth = 0, int depth = 0) {
        if (!length) return;
        if (here) {
            layout->SetDrawingEffect(cache.markBrush.Get(), range(at, length));
            return;
        }
        MarkObject* object = new MarkObject(kind, lineSize, objectWidth, app.renderTarget, cache.glyphBrush.Get(), look.text,
                                            look.accent, look.rule, depth);
        layout->SetInlineObject(object, range(at, length));
        object->Release();
    };
    auto code = [&](size_t at, size_t length) {
        layout->SetFontFamilyName(look.codeFace.c_str(), range(at, length));
        layout->SetFontSize(look.codeSize * lineSize / look.size, range(at, length));
        layout->SetDrawingEffect(cache.codeBrush.Get(), range(at, length));
    };
    // A brush for a token's colour, made once per colour
    auto tokenBrush = [&](D2D1_COLOR_F c) -> ID2D1SolidColorBrush* {
        unsigned key = ((unsigned)(c.r * 255) << 24) | ((unsigned)(c.g * 255) << 16) | ((unsigned)(c.b * 255) << 8) |
                       (unsigned)(c.a * 255);
        for (auto& entry : cache.tokenBrushes) {
            if (entry.first == key) return entry.second.Get();
        }
        ComPtr<ID2D1SolidColorBrush> brush;
        app.renderTarget->CreateSolidColorBrush(c, &brush);
        cache.tokenBrushes.push_back({key, brush});
        return brush.Get();
    };
    std::vector<InlineSpan> spans;
    // How deep a line's item is, among the items it sits in
    auto depthOf = [&](size_t indent) {
        std::vector<size_t>& items = open.items;
        while (!items.empty() && items.back() >= indent) items.pop_back();
        items.push_back(indent);
        return (int)items.size() - 1;
    };
    size_t start = 0, lineIndex = 0;
    // Where the lines of a fenced block or of front matter begin in this
    // part: a block's background is drawn a part at a time
    size_t blockStart = 0;
    while (start <= body.size()) {
        size_t end = body.find(L'\n', start);
        if (end == std::wstring_view::npos) end = body.size();
        here = lineIndex == part.caretLine;
        lineSize = look.size;
        std::wstring_view lineText = body.substr(start, end - start);
        size_t lead = lineText.find_first_not_of(L' ');
        std::wstring_view rest = lead == std::wstring_view::npos ? std::wstring_view() : lineText.substr(lead);
        bool fence = rest.size() >= 3 && (rest.compare(0, 3, L"```") == 0 || rest.compare(0, 3, L"~~~") == 0);
        // (backticks with another backtick after them are a code span and open nothing)
        if (fence && !open.inFence && rest[0] == L'`' && rest.find(L'`', rest.find_first_not_of(L'`')) != std::wstring_view::npos) fence = false;
        bool mathFence = rest.size() >= 2 && rest.compare(0, 2, L"$$") == 0 && !open.inFence;
        if (open.inFront) {
            // Front matter: the properties as typed, in the code face
            code(start, end - start);
            if ((lineIndex > 0 || !part.first) && rest == L"---") {
                // Only front matter that closes has a background: a rule on
                // a document's first line opens none
                if (open.frontCloses) part.backs.push_back({blockStart, end - blockStart, look.codeBack, true, false});
                open.inFront = open.frontCloses = false;
            }
        } else if (fence || open.inFence) {
            code(start, end - start);
            if (fence) {
                layout->SetDrawingEffect(cache.markBrush.Get(), range(start, end - start));
                if (!open.inFence) {
                    // Its language, after the fence's marks
                    blockStart = start;
                    size_t marks = rest.find_first_not_of(rest[0]);
                    std::wstring_view info = marks == std::wstring_view::npos ? std::wstring_view() : rest.substr(marks);
                    size_t word = info.find_first_of(L" {");
                    open.language = detectLanguage(std::wstring(info.substr(0, word)));
                    open.syntax = SyntaxState();
                } else {
                    part.backs.push_back({blockStart, end - blockStart, look.codeBack, true, false});
                    // Closed: it leaves nothing for the lines after it
                    open.language = 0;
                    open.syntax = SyntaxState();
                }
                open.inFence = !open.inFence;
            } else if (open.language && end > start) {
                // Its tokens in the page's colours
                std::wstring line(lineText);
                for (const SyntaxToken& token : tokenizeLine(line, open.language, open.syntax)) {
                    if (token.text.empty()) continue;
                    size_t at = (size_t)(token.text.data() - line.data());
                    layout->SetDrawingEffect(tokenBrush(getTokenColor(app.theme, token.tokenType)), range(start + at, token.text.size()));
                }
            }
        } else if (mathFence || open.inMath) {
            code(start, end - start);
            if (mathFence) {
                layout->SetDrawingEffect(cache.markBrush.Get(), range(start, 2 + lead));
                // $$x$$ on one line closes where it opens
                if (!(rest.size() > 4 && rest.substr(rest.size() - 2) == L"$$")) open.inMath = !open.inMath;
            }
        } else if (lead != std::wstring_view::npos && rest[0] == L'|') {
            // A table row: its pipes line up in the code face, muted with the
            // row under the header
            code(start, end - start);
            bool delimiter = rest.find_first_not_of(L" |:-") == std::wstring_view::npos;
            layout->SetDrawingEffect(delimiter ? cache.markBrush.Get() : nullptr, range(start, end - start));
            for (size_t i = 0; i < lineText.size() && !delimiter; ++i) {
                if (lineText[i] == L'|' && (i == 0 || lineText[i - 1] != L'\\')) {
                    layout->SetDrawingEffect(cache.markBrush.Get(), range(start + i, 1));
                }
            }
        } else if (!here && dividerLine(lineText) && !lineText.empty()) {
            mark(start, end - start, MarkObject::Rule, std::max(0.0f, width - 2.0f));
        } else {
            // Up to three spaces may come before a heading's marks
            size_t h0 = lead != std::wstring_view::npos && lead <= 3 ? lead : 0;
            size_t hashes = 0;
            while (h0 + hashes < lineText.size() && lineText[h0 + hashes] == L'#') ++hashes;
            if (hashes >= 1 && hashes <= 6 && h0 + hashes < lineText.size() && lineText[h0 + hashes] == L' ') {
                DWRITE_TEXT_RANGE whole = range(start, end - start);
                lineSize = look.headingSize[hashes - 1];
                layout->SetFontFamilyName(look.headingFace.c_str(), whole);
                layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, whole);
                layout->SetFontSize(lineSize, whole);
                layout->SetDrawingEffect(cache.headingBrush[hashes - 1].Get(), whole);
                mark(start, h0 + hashes + 1, MarkObject::Hidden);
            } else if (lead != std::wstring_view::npos) {
                // List, task and quote marks
                size_t at = start + lead;
                if (rest[0] == L'>') {
                    size_t marks = 1;
                    while (marks < rest.size() && (rest[marks] == L'>' || rest[marks] == L' ')) ++marks;
                    mark(at, marks, MarkObject::Quote);
                } else if (rest.size() >= 2 && (rest[0] == L'-' || rest[0] == L'*' || rest[0] == L'+') && rest[1] == L' ') {
                    bool task = rest.size() >= 5 && rest[2] == L'[' && rest[4] == L']' && (rest.size() == 5 || rest[5] == L' ');
                    const int depth = depthOf(lead);
                    // On the page a list's items stand a step in per level,
                    // their text a step past the mark
                    float step = look.listIndent;
                    if (step > 0 && lead) mark(start, lead, MarkObject::Space, step * (float)(lead / 2));
                    if (task) {
                        bool done = rest[3] == L'x' || rest[3] == L'X';
                        size_t length = rest.size() >= 6 ? 6 : 5;
                        if (step > 0) {
                            mark(at, length, done ? MarkObject::Checked : MarkObject::Box, step);
                        } else {
                            mark(at, 2, MarkObject::Hidden);
                            mark(at + 2, 3, done ? MarkObject::Checked : MarkObject::Box);
                        }
                        if (done && !here && end > at + 6) {
                            DWRITE_TEXT_RANGE text = range(at + 6, end - at - 6);
                            layout->SetDrawingEffect(cache.markBrush.Get(), text);
                            layout->SetStrikethrough(TRUE, text);
                        }
                    } else if (step > 0) {
                        mark(at, 2, MarkObject::Bullet, step, depth);
                    } else {
                        mark(at, 1, MarkObject::Bullet, 0, depth);
                    }
                } else if (look.listIndent > 0 && iswdigit(rest[0])) {
                    // A number keeps its digits; the space after it reaches the item's text
                    size_t digits = 0;
                    while (digits < rest.size() && iswdigit(rest[digits])) ++digits;
                    if (digits < 10 && digits + 1 < rest.size() && (rest[digits] == L'.' || rest[digits] == L')') &&
                        rest[digits + 1] == L' ') {
                        depthOf(lead);
                        if (lead) mark(start, lead, MarkObject::Space, look.listIndent * (float)(lead / 3));
                        if (!here) {
                            IDWriteTextLayout* number = nullptr;
                            app.dwriteFactory->CreateTextLayout(rest.data(), (UINT32)(digits + 1), fmt, 1000.0f, 1000.0f, &number);
                            float used = number ? paint::metrics(number).widthIncludingTrailingWhitespace : 0;
                            if (number) number->Release();
                            mark(at + digits + 1, 1, MarkObject::Space, std::max(look.size * 0.25f, look.listIndent - used));
                        }
                    }
                }
            }
            // Inline spans, past the line's mark: a task's box is no link. On
            // the page their marks go; links, notes and footnotes take the
            // link colour, code its face, a picture's words go faint
            LineMark lineMarks = lineMark(t, part.at + start);
            spans.clear();
            inlineSpans(lineText, lineMarks.kind == LineMark::None ? 0 : lineMarks.indent + lineMarks.length, spans);
            for (const InlineSpan& span : spans) {
                size_t at = start + span.at, n = span.length;
                switch (span.kind) {
                    case INL_CODE_MARK:
                        code(at, n);
                        mark(at, n, MarkObject::Hidden);
                        break;
                    case INL_CODE:
                        code(at, n);
                        part.backs.push_back({at, n, look.inlineCodeBack, false, false});
                        break;
                    case INL_MATH_MARK:
                        code(at, n);
                        layout->SetDrawingEffect(cache.markBrush.Get(), range(at, n));
                        break;
                    case INL_MATH:
                        code(at, n);
                        break;
                    case INL_WIKI:
                    case INL_FOOTNOTE:
                    case INL_CITE:
                    case INL_LINK:
                    case INL_ADDRESS:
                        layout->SetDrawingEffect(cache.linkBrush.Get(), range(at, n));
                        break;
                    case INL_IMAGE:
                        layout->SetDrawingEffect(cache.markBrush.Get(), range(at, n));
                        layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range(at, n));
                        break;
                    case INL_WIKI_MARK:
                    case INL_LINK_MARK:
                    case INL_IMAGE_MARK:
                    case INL_STRIKE_MARK:
                    case INL_HIGHLIGHT_MARK:
                        mark(at, n, MarkObject::Hidden);
                        break;
                    case INL_STRONG_MARK:
                    case INL_STRONG:
                        layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, range(at, n));
                        if (span.kind == INL_STRONG_MARK) mark(at, n, MarkObject::Hidden);
                        // The theme's bold colour (#310); a line's spans do not nest
                        else if (look.bold) layout->SetDrawingEffect(tokenBrush(*look.bold), range(at, n));
                        break;
                    case INL_EM_MARK:
                    case INL_EM:
                        layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, range(at, n));
                        if (span.kind == INL_EM_MARK) mark(at, n, MarkObject::Hidden);
                        else if (look.italic) layout->SetDrawingEffect(tokenBrush(*look.italic), range(at, n));
                        break;
                    case INL_STRIKE:
                        layout->SetStrikethrough(TRUE, range(at, n));
                        break;
                    case INL_HIGHLIGHT:
                        part.backs.push_back({at, n, look.mark, false, false});
                        break;
                    default:
                        break;
                }
            }
        }
        ++lineIndex;
        if (end == body.size()) break;
        start = end + 1;
    }
    // A fence still open at the part's end runs to it, and so does front
    // matter that closes further down: on into the next part, when one follows
    if ((open.inFence || (open.inFront && open.frontCloses)) && part.length > blockStart) {
        part.backs.push_back({blockStart, part.length - blockStart, look.codeBack, true, part.broken});
    }
    work.lines += lineIndex;
    measure();
    return true;
}

}  // namespace

const Laid* layoutOf(App& app, const LiveText& e, size_t from, size_t to, float width, const Look& look, LayoutCache& cache,
                     size_t caretLine) {
    from = std::min(from, e.text.size());
    to = std::clamp(to, from, e.text.size());
    const size_t size = to - from;
    const std::wstring key = lookKey(look);
    const bool sameTarget = cache.generation == app.renderTargetGeneration;
    const bool same = cache.made && sameTarget && std::fabs(cache.width - width) < 0.01f && cache.key == key;
    if (same && cache.from == from && cache.caretLine == caretLine && cache.text.size() == size &&
        e.text.compare(from, size, cache.text) == 0) {
        return &cache.laid;
    }
    Laid& laid = cache.laid;
    std::vector<Laid::Part>& parts = laid.parts;
    cache.made = false;
    IDWriteTextFormat* fmt = baseFormat(app, look.face, look.size, look.markdown);
    if (!fmt) {
        parts.clear();
        return nullptr;
    }
    if (!sameTarget || !cache.markBrush) {
        cache.markBrush.Reset();
        cache.linkBrush.Reset();
        cache.glyphBrush.Reset();
        cache.codeBrush.Reset();
        cache.tokenBrushes.clear();
        for (auto& b : cache.headingBrush) b.Reset();
        app.renderTarget->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &cache.markBrush);
        app.renderTarget->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &cache.linkBrush);
        app.renderTarget->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &cache.glyphBrush);
        app.renderTarget->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &cache.codeBrush);
        for (auto& b : cache.headingBrush) app.renderTarget->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &b);
    }
    cache.generation = app.renderTargetGeneration;
    const bool dressed = look.markdown && cache.markBrush;
    if (dressed) {
        D2D1_COLOR_F muted = look.text;
        muted.a = 0.45f;
        cache.markBrush->SetColor(muted);
        cache.linkBrush->SetColor(look.link);
        cache.codeBrush->SetColor(look.code);
        for (int i = 0; i < 6; ++i) {
            if (cache.headingBrush[i]) cache.headingBrush[i]->SetColor(look.heading[i]);
        }
    }

    // What the text shares with the one the parts were made from: its start
    // and its end, around what a key changed
    const wchar_t* now = e.text.data() + from;
    const size_t oldSize = cache.text.size();
    size_t shared = 0, sharedEnd = 0;
    if (same && cache.dressed == dressed) {
        const size_t most = std::min(oldSize, size);
        shared = (size_t)(std::mismatch(cache.text.data(), cache.text.data() + most, now).first - cache.text.data());
        while (sharedEnd < most - shared && cache.text[oldSize - 1 - sharedEnd] == now[size - 1 - sharedEnd]) ++sharedEnd;
    } else {
        parts.clear();
        laid.factor = 1.0f;
    }
    // The parts before the change stay as they are. The text's last part has
    // no break after it: it stays only while it ends the text
    size_t head = 0;
    while (head < parts.size()) {
        const Laid::Part& part = parts[head];
        const size_t end = part.at + part.length;
        if (end > shared || (!part.broken && end != size)) break;
        ++head;
    }
    // The parts after it move with the text, while they still start a line
    size_t tail = parts.size();
    while (tail > head) {
        const Laid::Part& part = parts[tail - 1];
        if (part.at < oldSize - sharedEnd) break;
        const size_t at = part.at + size - oldSize;
        if (at && now[at - 1] != L'\n') break;
        --tail;
    }
    const bool whole = head && !parts[head - 1].broken;      // the kept parts reach the text's end
    const bool toEnd = tail == parts.size();
    const size_t gapStart = head ? parts[head - 1].at + parts[head - 1].length : 0;
    const size_t gapEnd = toEnd ? size : parts[tail].at + size - oldSize;
    // The lines between them, in parts of a like size
    std::vector<Laid::Part> made;
    size_t lines = whole ? 0 : (size_t)std::count(now + gapStart, now + gapEnd, L'\n') + (toEnd ? 1 : 0);
    const size_t limit = std::max<size_t>(1, partLineLimit);
    const size_t count = lines / limit + (lines % limit ? 1 : 0);
    made.reserve(count);
    for (size_t k = 0, at = gapStart, line = 0; k < count; ++k) {
        Laid::Part part;
        part.at = at;
        if (toEnd && k + 1 == count) {
            part.length = size - at;
            part.lines = lines - line;
        } else {
            // The lines before the next part: an even share of them, taken
            // in two steps so that lines of any number multiply safely
            const size_t upTo = lines / count * (k + 1) + lines % count * (k + 1) / count;
            size_t end = at;
            for (size_t i = line; i < upTo; ++i) end = (size_t)(std::find(now + end, now + gapEnd, L'\n') - now) + 1;
            part.length = end - at;
            part.lines = upTo - line;
            part.broken = true;
            line = upTo;
        }
        at += part.length;
        made.push_back(std::move(part));
    }
    for (size_t i = tail; i < parts.size(); ++i) parts[i].at += size - oldSize;
    parts.erase(parts.begin() + (std::ptrdiff_t)head, parts.begin() + (std::ptrdiff_t)tail);
    parts.insert(parts.begin() + (std::ptrdiff_t)head, std::make_move_iterator(made.begin()),
                 std::make_move_iterator(made.end()));

    cache.text.assign(e.text, from, size);
    cache.from = from;
    cache.width = width;
    cache.key = key;
    cache.caretLine = caretLine;
    cache.dressed = dressed;
    const std::wstring& t = cache.text;
    // Down the parts, each after what the one before it left open. A part is
    // made again when that changed, or the line shown as typed came to it or
    // left it: a key lays out the part it is in, and the parts after it only
    // as far as it changed how their lines read
    Laid::Carry entry;
    entry.inFront = dressed && from == 0 && t.compare(0, 3, L"---") == 0;
    entry.frontCloses = entry.inFront && frontMatterCloses(t);
    const Laid::Carry* carry = &entry;
    // Thousands of line heights added up as floats drift by a share of a
    // pixel, and by another with every other way of adding them: summed
    // exactly, a line stays where it is whatever parts the lines above are in
    double top = 0;
    size_t line = 0;
    for (size_t i = 0; i < parts.size(); ++i) {
        Laid::Part& part = parts[i];
        const size_t own = caretLine != (size_t)-1 && caretLine >= line && caretLine - line < part.lines ? caretLine - line
                                                                                                         : (size_t)-1;
        if (!part.layout || part.first != (i == 0) || part.caretLine != own || !sameCarry(part.in, *carry)) {
            part.first = i == 0;
            part.caretLine = own;
            part.in = *carry;
            if (!buildPart(app, look, cache, fmt, t, width, part)) {
                parts.clear();
                return nullptr;
            }
        }
        part.top = (float)top;
        top += part.tall;
        line += part.lines;
        carry = &part.out;
    }
    laid.length = size;
    laid.width = std::max(1.0f, width);
    laid.height = (float)top;
    cache.made = true;
    return &laid;
}

namespace {

// The part a position of the layout's text is in. A part's end is the next
// part's start, and belongs to that one: its line begins there
const Laid::Part* partOf(const Laid* laid, size_t at) {
    if (!laid || laid->parts.empty()) return nullptr;
    auto it = std::upper_bound(laid->parts.begin(), laid->parts.end(), at,
                               [](size_t value, const Laid::Part& part) { return value < part.at; });
    return it == laid->parts.begin() ? &laid->parts.front() : &*(it - 1);
}

// The part at a height of the layout, and that height in the part
const Laid::Part* partAt(const Laid* laid, float& y) {
    if (!laid || laid->parts.empty()) return nullptr;
    auto it = std::upper_bound(laid->parts.begin(), laid->parts.end(), y,
                               [](float value, const Laid::Part& part) { return value < part.top; });
    const Laid::Part* part = it == laid->parts.begin() ? &laid->parts.front() : &*(it - 1);
    y -= part->top;
    // Under a part's last line its layout has an empty one, after the break:
    // the next part's first line is there
    if (part->broken) y = std::min(y, std::nextafter(part->height, 0.0f));
    return part;
}

// Where a position of the layout's text is, from the layout's top
bool pointOf(const Laid* laid, size_t at, float& x, float& y, DWRITE_HIT_TEST_METRICS& m,
             bool trailing = false) {
    if (laid) at = std::min(at, laid->length);
    if (trailing && at > 0) --at;
    else trailing = false;
    const Laid::Part* part = partOf(laid, at);
    if (!part || FAILED(part->layout->HitTestTextPosition((UINT32)(at - part->at), trailing, &x, &y, &m))) return false;
    y += part->top;
    m.top += part->top;
    return true;
}

}  // namespace

bool caretPoint(const Laid* laid, size_t from, size_t at, float& x, float& y, float& height, bool trailing) {
    if (!laid || at < from) return false;
    DWRITE_HIT_TEST_METRICS m{};
    if (!pointOf(laid, at - from, x, y, m, trailing)) return false;
    height = m.height;
    return true;
}

size_t positionAt(const Laid* laid, size_t from, size_t to, float x, float y) {
    const Laid::Part* part = partAt(laid, y);
    if (!part) return from;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    part->layout->HitTestPoint(x, y, &trailing, &inside, &m);
    size_t at = m.textPosition + (trailing ? m.length : 0);
    if (part->broken) at = std::min(at, part->length - 1);
    return std::min(from + part->at + at, to);
}

size_t taskBoxAt(const Laid* laid, const LiveText& e, size_t from, size_t to, float x, float y) {
    const Laid::Part* part = partAt(laid, y);
    if (!part) return (size_t)-1;
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    part->layout->HitTestPoint(x, y, &trailing, &inside, &m);
    if (!inside) return (size_t)-1;
    size_t at = from + part->at + m.textPosition;
    if (at > to) return (size_t)-1;
    size_t ls = lineStart(e.text, at);
    LineMark mark = lineMark(e.text, ls);
    if (mark.kind != LineMark::Task) return (size_t)-1;
    size_t box = ls + mark.indent + 2;
    // On the caret's line the box is typed text, not a box
    if (lineStart(e.text, e.caret) == ls || at < ls + mark.indent || at >= box + 3) return (size_t)-1;
    return ls;
}

float firstBaseline(const Laid* laid) {
    if (!laid || laid->parts.empty()) return 0;
    IDWriteTextLayout* layout = laid->parts.front().layout.Get();
    UINT32 count = 0;
    layout->GetLineMetrics(nullptr, 0, &count);
    if (!count) return 0;
    std::vector<DWRITE_LINE_METRICS> lines(count);
    if (FAILED(layout->GetLineMetrics(lines.data(), count, &count))) return 0;
    return lines[0].baseline;
}

size_t& partLines() { return partLineLimit; }

LayoutWork& layoutWork() { return work; }

void draw(App& app, const LiveText& e, const Laid* laid, size_t from, const Look& look, bool caretOn, float pixel,
          float viewTop, float viewBottom) {
    if (!laid || laid->parts.empty()) return;
    ID2D1RenderTarget* rt = app.renderTarget;
    const float width = laid->width;
    const size_t length = laid->length;
    // The parts in view, and a few lines past it: a glyph may reach out of
    // its line. Parts away from it cost nothing
    const float slack = look.size * 4;
    const std::vector<Laid::Part>& parts = laid->parts;
    size_t first = (size_t)(std::upper_bound(parts.begin(), parts.end(), viewTop - slack,
                                             [](float value, const Laid::Part& part) { return value < part.top; }) -
                            parts.begin());
    if (first) --first;
    size_t last = first;
    while (last < parts.size() && parts[last].top <= viewBottom + slack) ++last;
    auto rects = [](const Laid::Part& part, size_t at, size_t count, std::vector<DWRITE_HIT_TEST_METRICS>& out) {
        out.clear();
        UINT32 n = 0;
        part.layout->HitTestTextRange((UINT32)at, (UINT32)count, 0, part.top, nullptr, 0, &n);
        out.resize(n);
        if (n && FAILED(part.layout->HitTestTextRange((UINT32)at, (UINT32)count, 0, part.top, out.data(), n, &n))) out.clear();
        out.resize(n);
    };
    std::vector<DWRITE_HIT_TEST_METRICS> hits, row;
    // Backgrounds: fenced blocks across the box. A block that runs through
    // several parts is one band, from its first line's letters to its last's
    bool band = false, runsOn = false;
    float bandTop = 0, bandBottom = 0;
    D2D1_COLOR_F bandColor{};
    auto fillBand = [&] {
        if (!band) return;
        app.brush->SetColor(bandColor);
        rt->FillRectangle(D2D1::RectF(-look.codeInset, bandTop, width + look.codeInset, bandBottom), app.brush);
        band = false;
    };
    for (size_t i = first; i < last; ++i) {
        const Laid::Part& part = parts[i];
        // What the part before left running goes on with this one's first line
        bool joins = runsOn;
        runsOn = false;
        for (const auto& back : part.backs) {
            if (!back.block || (back.at >= part.length && part.length)) continue;
            float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            DWRITE_HIT_TEST_METRICS start{}, end{};
            part.layout->HitTestTextPosition((UINT32)back.at, FALSE, &x0, &y0, &start);
            size_t lastAt = back.length ? back.at + back.length - 1 : back.at;
            part.layout->HitTestTextPosition((UINT32)std::min(lastAt, part.length), FALSE, &x1, &y1, &end);
            const float top = part.top + start.top, bottom = part.top + end.top + end.height;
            if (band && joins && back.at == 0) {
                bandBottom = bottom;
            } else {
                fillBand();
                band = true;
                bandTop = top;
                bandBottom = bottom;
                bandColor = back.color;
            }
            joins = false;
            runsOn = back.on;
        }
    }
    fillBand();
    // And spans behind their text
    for (size_t i = first; i < last; ++i) {
        const Laid::Part& part = parts[i];
        for (const auto& back : part.backs) {
            if (back.block || !back.length || (back.at >= part.length && part.length)) continue;
            rects(part, back.at, back.length, row);
            for (const auto& h : row) {
                paint::fillRound(app, D2D1::RectF(h.left - 2 * pixel, h.top + h.height * 0.12f, h.left + h.width + 2 * pixel,
                                                  h.top + h.height * 0.92f),
                                 3 * pixel, back.color);
            }
        }
    }
    // The selection, one band a line: the pieces of a line join first, as
    // a hidden ** between bold and plain words is a piece of no width, and
    // each one drawn alone laid a darker strip there (#313)
    if (e.hasSelection()) {
        size_t a = std::max(e.selStart(), from), b = std::min(e.selEnd(), from + length);
        if (b > a) {
            a -= from;
            b -= from;
            for (size_t i = first; i < last; ++i) {
                const Laid::Part& part = parts[i];
                const size_t pa = std::max(a, part.at), pb = std::min(b, part.at + part.length);
                if (pb <= pa) continue;
                rects(part, pa - part.at, pb - pa, row);
                // A range that takes in no whole letter, some of a task box's
                // marks, comes back as a place of no length. As the end of
                // a longer selection it is no part of it
                const bool some = pa > a || pb < b;
                for (const auto& h : row) {
                    // The line after a part's break is the next part's
                    if (part.broken && h.top >= part.top + part.height - 0.5f * pixel) continue;
                    if (some && !h.length) continue;
                    hits.push_back(h);
                }
            }
            std::sort(hits.begin(), hits.end(), [](const DWRITE_HIT_TEST_METRICS& p, const DWRITE_HIT_TEST_METRICS& q) {
                return p.top != q.top ? p.top < q.top : p.left < q.left;
            });
            app.brush->SetColor(paint::alpha(look.selection ? *look.selection : look.accent, 0.28f));
            for (size_t i = 0; i < hits.size();) {
                float left = hits[i].left, right = left + hits[i].width;
                float top = hits[i].top, bottom = top + hits[i].height;
                size_t j = i + 1;
                for (; j < hits.size() && std::fabs(hits[j].top - hits[i].top) < pixel && hits[j].left <= right + pixel; ++j) {
                    right = std::max(right, hits[j].left + hits[j].width);
                    bottom = std::max(bottom, hits[j].top + hits[j].height);
                }
                // A selected empty line still shows
                rt->FillRectangle(D2D1::RectF(left, top, std::max(right, left + 4 * pixel), bottom), app.brush);
                i = j;
            }
        }
    }
    app.brush->SetColor(look.text);
    for (size_t i = first; i < last; ++i) {
        rt->DrawTextLayout(D2D1::Point2F(0, parts[i].top), parts[i].layout.Get(), app.brush, D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }
    if (e.caret < from || e.caret > from + length) return;
    if (look.markdown) {
        // The caret's line starts #word: a mark where the heading's space belongs
        size_t ls = lineStart(e.text, e.caret);
        size_t hashes = 0;
        while (ls + hashes < e.text.size() && e.text[ls + hashes] == L'#') ++hashes;
        if (ls >= from && hashes >= 1 && hashes <= 6 && ls + hashes < e.text.size() && e.text[ls + hashes] != L' ' &&
            e.text[ls + hashes] != L'\n' && e.text[ls + hashes] != L'#') {
            float gx = 0, gy = 0;
            DWRITE_HIT_TEST_METRICS gm{};
            pointOf(laid, ls + hashes - from, gx, gy, gm);
            float base = gm.top + gm.height - gm.height * (1.0f - 1.0f / laid->factor) * 0.1f;
            app.brush->SetColor(paint::alpha(look.accent, 0.9f));
            rt->FillRectangle(D2D1::RectF(gx - 3.5f * pixel, base - 1.5f * pixel, gx + 3.5f * pixel, base), app.brush);
            rt->FillRectangle(D2D1::RectF(gx - 0.75f * pixel, base - 5.0f * pixel, gx + 0.75f * pixel, base), app.brush);
        }
    }
    if (caretOn) {
        float cx = 0, cy = 0;
        DWRITE_HIT_TEST_METRICS hm{};
        pointOf(laid, e.caret - from, cx, cy, hm);
        // As tall as the line's letters, not its spacing
        float h = hm.height / laid->factor;
        float top = hm.top + (hm.height - h) * 0.72f;
        app.brush->SetColor(app.theme.caret.value_or(look.accent));
        rt->FillRectangle(D2D1::RectF(cx - 0.75f * pixel, top, cx + 1.25f * pixel, top + h), app.brush);
    }
}

// --- The popup and the format bar ---------------------------------------------

// A row's badge in the slash menu: a few letters, or a little drawing
void drawBadge(App& app, int insert, const D2D1_RECT_F& r) {
    paint::Surface s = paint::surface(app);
    paint::fillRound(app, r, dpi(app, 5.0f), paint::alpha(s.text, 0.07f));
    float cx = (r.left + r.right) * 0.5f, cy = (r.top + r.bottom) * 0.5f, u = dpi(app, 1.0f);
    D2D1_COLOR_F ink = paint::alpha(s.text, 0.75f);
    auto L = [&](float x0, float y0, float x1, float y1) {
        paint::line(app, D2D1::Point2F(cx + x0 * u, cy + y0 * u), D2D1::Point2F(cx + x1 * u, cy + y1 * u), ink, 1.4f * u,
                    paint::roundStyle(app));
    };
    auto R = [&](float x0, float y0, float x1, float y1, float rad) {
        paint::strokeRound(app, D2D1::RectF(cx + x0 * u, cy + y0 * u, cx + x1 * u, cy + y1 * u), rad * u, ink, 1.4f * u);
    };
    switch (insert) {
        case INS_TASKS:
            R(-5, -5, 5, 5, 2);
            L(-2.5f, 0, -0.5f, 2.2f);
            L(-0.5f, 2.2f, 3, -2);
            return;
        case INS_TABLE:
            R(-6, -5, 6, 5, 1.5f);
            L(-6, -1.5f, 6, -1.5f);
            L(-6, 1.8f, 6, 1.8f);
            L(0, -5, 0, 5);
            return;
        case INS_IMAGE:
            R(-6, -5, 6, 5, 1.5f);
            L(-4.5f, 3, -1, -1);
            L(-1, -1, 1.5f, 1.5f);
            L(1.5f, 1.5f, 3, 0);
            L(3, 0, 4.5f, 3);
            return;
        case INS_LINK:
            R(-6.5f, -2.5f, 0.5f, 2.5f, 2.5f);
            R(-0.5f, -2.5f, 6.5f, 2.5f, 2.5f);
            return;
        case INS_GANTT:
            L(-5, -3.5f, 1, -3.5f);
            L(-2, 0, 4, 0);
            L(1, 3.5f, 5.5f, 3.5f);
            return;
        case kBadgeAlignLeft:
        case kBadgeAlignCenter:
        case kBadgeAlignRight: {
            // Lines of a paragraph set as the column is
            const float widths[] = {11, 7, 9};
            for (int i = 0; i < 3; ++i) {
                float w = widths[i], x0 = insert == kBadgeAlignLeft ? -5.5f : insert == kBadgeAlignRight ? 5.5f - w : -w * 0.5f;
                L(x0, -4.0f + 4.0f * (float)i, x0 + w, -4.0f + 4.0f * (float)i);
            }
            return;
        }
        default:
            break;
    }
    const wchar_t* glyph = L"";
    bool tiny = false;
    switch (insert) {
        case INS_H1: glyph = L"H1"; break;
        case INS_H2: glyph = L"H2"; break;
        case INS_H3: glyph = L"H3"; break;
        case INS_QUOTE: glyph = L"\x201C"; break;
        case INS_DIVIDER: glyph = L"\x2014"; break;
        case INS_BULLETS: glyph = L"\x2022"; break;
        case INS_NUMBERS: glyph = L"1."; break;
        case INS_NOTE: glyph = L"i"; break;
        case INS_TIP: glyph = L"\x2605"; break;
        case INS_IMPORTANT: glyph = L"!"; break;
        case INS_WARNING: glyph = L"\x25B3"; break;
        case INS_CAUTION: glyph = L"\x00D7"; break;
        case INS_CODE: glyph = L"{ }"; tiny = true; break;
        case INS_INLINE_MATH: glyph = L"x\x00B2"; break;
        case INS_MATH: glyph = L"\x2211"; break;
        case INS_FLOWCHART: glyph = L"\x2192"; break;
        case INS_SEQUENCE: glyph = L"\x21C4"; break;
        case INS_CLASS: glyph = L"\x25AD"; break;
        case INS_STATE: glyph = L"\x25D0"; break;
        case INS_PIE: glyph = L"\x25D4"; break;
        case INS_MINDMAP: glyph = L"\x25CB"; break;
        case INS_PLANTUML: glyph = L"UML"; tiny = true; break;
        case INS_FOOTNOTE: glyph = L"\x00B9"; break;
        case INS_PROPERTIES: glyph = L"\x2261"; break;
        case kBadgeText: glyph = L"T"; break;
        default: break;
    }
    IDWriteTextLayout* l = paint::makeLayout(app, glyph, paint::textFormat(app, paint::uiFace(), dpi(app, tiny ? 9.5f : 12.0f),
                                                                         DWRITE_FONT_WEIGHT_SEMI_BOLD, false),
                                             r.right - r.left, r.bottom - r.top);
    if (!l) return;
    DWRITE_TEXT_METRICS m = paint::metrics(l);
    paint::drawText(app, l, cx - m.width * 0.5f, cy - m.height * 0.5f, ink);
    l->Release();
}

bool formatOn(const LiveText& e, int format) {
    const std::wstring& t = e.text;
    size_t a = e.selStart(), b = e.selEnd();
    if (a == b && format < FMT_H1) {
        // No selection: the word at the caret, as the format keys take it
        while (a > 0 && isWordChar(t[a - 1])) --a;
        while (b < t.size() && isWordChar(t[b])) ++b;
        if (a == b) return false;
    }
    auto wrapped = [&](const std::wstring& m) {
        size_t n = m.size();
        if (a >= n && t.compare(a - n, n, m) == 0 && t.compare(b, n, m) == 0) {
            if (m == L"*") return !(a >= 2 && t[a - 2] == L'*') || (a >= 3 && t[a - 3] == L'*');
            return true;
        }
        return b - a >= 2 * n && t.compare(a, n, m) == 0 && t.compare(b - n, n, m) == 0;
    };
    switch (format) {
        case FMT_BOLD: return wrapped(L"**");
        case FMT_ITALIC: return wrapped(L"*") || wrapped(L"_");
        case FMT_STRIKE: return wrapped(L"~~");
        case FMT_CODE: return wrapped(L"`");
        case FMT_MARK: return wrapped(L"==");
        case FMT_H1:
        case FMT_H2:
        case FMT_H3: {
            LineMark m = lineMark(t, lineStart(t, a));
            return m.kind == LineMark::Heading && m.number == format - FMT_H1 + 1;
        }
        default: return false;
    }
}

void applyFormat(LiveText& e, int format) {
    switch (format) {
        case FMT_BOLD: toggleWrap(e, L"**"); break;
        case FMT_ITALIC: toggleWrap(e, L"*"); break;
        case FMT_STRIKE: toggleWrap(e, L"~~"); break;
        case FMT_CODE: toggleWrap(e, L"`"); break;
        case FMT_MARK: toggleWrap(e, L"=="); break;
        case FMT_LINK: makeLink(e); break;
        case FMT_H1:
        case FMT_H2:
        case FMT_H3: setHeading(e, format - FMT_H1 + 1); break;
        default: break;
    }
}

void drawPopup(App& app, LiveText& e, D2D1_POINT_2F caretTop, float caretBottom, const D2D1_RECT_F& bounds) {
    e.popupHits.clear();
    if (e.popup == LiveText::Popup::None || e.choices.empty()) return;
    paint::Surface s = paint::surface(app);
    const bool slash = e.popup == LiveText::Popup::Slash;
    // Citations: each key in the editor's face and its work beside it
    const bool cite = e.popup == LiveText::Popup::Cite;
    const float rowH = dpi(app, slash ? 32.0f : 26.0f), pad = dpi(app, 4.0f);
    float w = dpi(app, slash ? 300.0f : 280.0f);
    const int count = (int)e.choices.size();
    const int shown = std::min(count, 8);
    if (e.choice < e.popupTop) e.popupTop = e.choice;
    if (e.choice >= e.popupTop + shown) e.popupTop = e.choice - shown + 1;
    e.popupTop = std::clamp(e.popupTop, 0, std::max(0, count - shown));
    const wchar_t* face = cite && app.theme.codeFontFamily && *app.theme.codeFontFamily ? app.theme.codeFontFamily : paint::uiFace();
    IDWriteTextFormat* nameFormat =
        paint::textFormat(app, face, dpi(app, cite ? 12.5f : 13.0f), DWRITE_FONT_WEIGHT_NORMAL, false);
    IDWriteTextFormat* detailFormat = paint::textFormat(app, slash ? L"Consolas" : paint::uiFace(), dpi(app, 11.0f),
                                                        DWRITE_FONT_WEIGHT_NORMAL, false);
    // The keys shown make a column, at most half the list, their works after
    // it; the list as wide as they need, up to the room there is
    float keys = 0;
    if (cite) {
        const float room = std::max(dpi(app, 200.0f), std::min(dpi(app, 460.0f), bounds.right - bounds.left - dpi(app, 12.0f)));
        float works = 0;
        for (int k = e.popupTop; k < e.popupTop + shown; ++k) {
            IDWriteTextLayout* l = paint::makeLayout(app, e.choices[k].label, nameFormat, room, rowH);
            keys = std::max(keys, paint::metrics(l).width);
            if (l) l->Release();
            l = paint::makeLayout(app, e.choices[k].detail, detailFormat, room, rowH);
            works = std::max(works, paint::metrics(l).width);
            if (l) l->Release();
        }
        keys = std::min(keys, (room - pad * 2) * 0.5f);
        w = std::clamp(keys + works + pad * 2 + dpi(app, 38.0f), std::min(room, dpi(app, 240.0f)), room);
    }
    float h = rowH * (float)shown + pad * 2;
    float x = std::clamp(caretTop.x - dpi(app, 10.0f), bounds.left + dpi(app, 6.0f),
                         std::max(bounds.left + dpi(app, 6.0f), bounds.right - w - dpi(app, 6.0f)));
    float y = caretBottom + dpi(app, 6.0f);
    if (y + h > bounds.bottom - dpi(app, 6.0f)) y = std::max(bounds.top + dpi(app, 6.0f), caretTop.y - h - dpi(app, 6.0f));
    D2D1_RECT_F box = D2D1::RectF(x, y, x + w, y + h);
    paint::shadow(app, box, dpi(app, 8.0f), s.shadow, 1.4f);
    paint::fillRound(app, box, dpi(app, 8.0f), s.fill);
    paint::strokeRound(app, box, dpi(app, 8.0f), s.border, dpi(app, 1.0f));
    for (int k = e.popupTop; k < e.popupTop + shown; ++k) {
        const LiveText::Choice& item = e.choices[k];
        float top = box.top + pad + rowH * (float)(k - e.popupTop);
        D2D1_RECT_F row = D2D1::RectF(box.left + pad, top, box.right - pad, top + rowH);
        if (k == e.choice) paint::fillRound(app, row, dpi(app, 5.0f), paint::alpha(s.accent, 0.18f));
        else if (k == e.hoverHit) paint::fillRound(app, row, dpi(app, 5.0f), paint::alpha(s.text, 0.06f));
        float textLeft = row.left + dpi(app, 8.0f);
        if (cite) {
            IDWriteTextLayout* nl = paint::makeLayout(app, item.label, nameFormat, std::max(1.0f, keys + 1.0f), rowH);
            DWRITE_TEXT_METRICS nm = paint::metrics(nl);
            paint::drawText(app, nl, textLeft, (row.top + row.bottom - nm.height) * 0.5f, s.text);
            const float detailLeft = textLeft + keys + dpi(app, 14.0f);
            IDWriteTextLayout* dl =
                paint::makeLayout(app, item.detail, detailFormat, std::max(1.0f, row.right - dpi(app, 8.0f) - detailLeft), rowH);
            DWRITE_TEXT_METRICS dm = paint::metrics(dl);
            paint::drawText(app, dl, detailLeft, (row.top + row.bottom - dm.height) * 0.5f, paint::alpha(s.text, 0.5f));
            if (nl) nl->Release();
            if (dl) dl->Release();
            e.popupHits.push_back({row, k});
            continue;
        }
        if (slash) {
            float b = dpi(app, 22.0f);
            D2D1_RECT_F mark = D2D1::RectF(row.left + dpi(app, 5.0f), (row.top + row.bottom - b) * 0.5f, row.left + dpi(app, 5.0f) + b,
                                           (row.top + row.bottom + b) * 0.5f);
            drawBadge(app, item.insert, mark);
            textLeft = mark.right + dpi(app, 9.0f);
        }
        IDWriteTextLayout* dl = paint::makeLayout(app, item.detail, detailFormat, 400, rowH);
        DWRITE_TEXT_METRICS dm = paint::metrics(dl);
        IDWriteTextLayout* nl =
            paint::makeLayout(app, item.label, nameFormat, std::max(1.0f, row.right - textLeft - dm.width - dpi(app, 18.0f)), rowH);
        DWRITE_TEXT_METRICS nm = paint::metrics(nl);
        paint::drawText(app, nl, textLeft, (row.top + row.bottom - nm.height) * 0.5f, s.text);
        paint::drawText(app, dl, row.right - dm.width - dpi(app, 8.0f), (row.top + row.bottom - dm.height) * 0.5f,
                        paint::alpha(s.text, 0.45f));
        if (nl) nl->Release();
        if (dl) dl->Release();
        e.popupHits.push_back({row, k});
    }
    // More rows than shown: where the window is among them
    if (count > shown) {
        float trackTop = box.top + pad * 2, trackH = h - pad * 4;
        float thumbH = std::max(dpi(app, 16.0f), trackH * (float)shown / (float)count);
        float thumbTop = trackTop + (trackH - thumbH) * (float)e.popupTop / (float)(count - shown);
        paint::fillRound(app, D2D1::RectF(box.right - dpi(app, 4.5f), thumbTop, box.right - dpi(app, 2.0f), thumbTop + thumbH),
                         dpi(app, 1.25f), paint::alpha(s.text, 0.25f));
    }
}

void drawFormatButton(App& app, int f, const D2D1_RECT_F& r, bool on, bool hover, bool enabled) {
    paint::Surface s = paint::surface(app);
    on = on && enabled;
    if (on) paint::fillRound(app, r, dpi(app, 5.0f), paint::alpha(s.accent, 0.22f));
    else if (hover && enabled) paint::fillRound(app, r, dpi(app, 5.0f), paint::alpha(s.text, 0.08f));
    D2D1_COLOR_F ink = on ? s.accent : paint::alpha(s.text, enabled ? 0.85f : 0.3f);
    float cx = (r.left + r.right) * 0.5f, cy = (r.top + r.bottom) * 0.5f, u = dpi(app, 1.0f);
    if (f == FMT_LINK) {
        paint::strokeRound(app, D2D1::RectF(cx - 7.5f * u, cy - 3 * u, cx + 0.5f * u, cy + 3 * u), 3 * u, ink, 1.5f * u);
        paint::strokeRound(app, D2D1::RectF(cx - 0.5f * u, cy - 3 * u, cx + 7.5f * u, cy + 3 * u), 3 * u, ink, 1.5f * u);
        return;
    }
    const wchar_t* glyph = L"";
    const wchar_t* face = paint::uiFace();
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_SEMI_BOLD;
    switch (f) {
        case FMT_BOLD: glyph = L"B"; weight = DWRITE_FONT_WEIGHT_BOLD; break;
        case FMT_ITALIC: glyph = L"I"; face = L"Georgia"; weight = DWRITE_FONT_WEIGHT_NORMAL; break;
        case FMT_STRIKE: glyph = L"S"; weight = DWRITE_FONT_WEIGHT_NORMAL; break;
        case FMT_CODE: glyph = L"</>"; face = L"Consolas"; weight = DWRITE_FONT_WEIGHT_NORMAL; break;
        case FMT_MARK: glyph = L"A"; weight = DWRITE_FONT_WEIGHT_NORMAL; break;
        case FMT_H1: glyph = L"H1"; break;
        case FMT_H2: glyph = L"H2"; break;
        default: glyph = L"H3"; break;
    }
    float px = dpi(app, f == FMT_CODE ? 11.5f : f >= FMT_H1 ? 12.5f : 14.0f);
    float side = r.bottom - r.top;
    IDWriteTextLayout* l = paint::makeLayout(app, glyph, paint::textFormat(app, face, px, weight, false), side * 2, side);
    if (!l) return;
    if (f == FMT_ITALIC) l->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, {0, 1});
    DWRITE_TEXT_METRICS m = paint::metrics(l);
    if (f == FMT_MARK) {
        paint::fillRound(app, D2D1::RectF(cx - 7 * u, cy + 3 * u, cx + 7 * u, cy + 7 * u), 1.5f * u, themeHighlightBackground(app.theme));
    }
    paint::drawText(app, l, cx - m.width * 0.5f, cy - m.height * 0.5f - (f == FMT_MARK ? 1.5f * u : 0), ink);
    if (f == FMT_STRIKE) paint::line(app, D2D1::Point2F(cx - 6 * u, cy), D2D1::Point2F(cx + 6 * u, cy), ink, 1.3f * u);
    l->Release();
}

void drawFormatBar(App& app, LiveText& e, D2D1_POINT_2F top, float bottom, const D2D1_RECT_F& bounds) {
    e.barHits.clear();
    if (!e.hasSelection() || e.selectingWithMouse || e.popup != LiveText::Popup::None || !e.multiline || e.menu.open) return;
    if (e.text.find(L'\n', e.selStart()) < e.selEnd()) return;  // one line's words, not a passage
    paint::Surface s = paint::surface(app);
    const float b = dpi(app, 30.0f), pad = dpi(app, 4.0f), gap = dpi(app, 7.0f);
    const int count = FMT_COUNT;
    float w = b * count + pad * 2 + gap;
    float h = b + pad * 2;
    float x = std::clamp(top.x - w * 0.3f, bounds.left + dpi(app, 6.0f),
                         std::max(bounds.left + dpi(app, 6.0f), bounds.right - w - dpi(app, 6.0f)));
    const float clearance = dpi(app, app.touch.handles == TouchTarget::None ? 8.0f : 26.0f);
    float y = top.y - h - clearance;
    if (y < bounds.top + dpi(app, 6.0f)) y = bottom + clearance;
    D2D1_RECT_F box = D2D1::RectF(x, y, x + w, y + h);
    paint::shadow(app, box, dpi(app, 8.0f), s.shadow, 1.3f);
    paint::fillRound(app, box, dpi(app, 8.0f), s.fill);
    paint::strokeRound(app, box, dpi(app, 8.0f), s.border, dpi(app, 1.0f));
    float bx = box.left + pad;
    for (int f = 0; f < count; ++f) {
        if (f == FMT_H1) {
            float sx = bx + gap * 0.5f;
            paint::line(app, D2D1::Point2F(sx, box.top + pad * 2), D2D1::Point2F(sx, box.bottom - pad * 2), s.border, dpi(app, 1.0f));
            bx += gap;
        }
        D2D1_RECT_F r = D2D1::RectF(bx, box.top + pad, bx + b, box.top + pad + b);
        drawFormatButton(app, f, r, formatOn(e, f), e.hoverHit == 1000 + f);
        e.barHits.push_back({r, 1000 + f});
        bx += b;
    }
}

int hitAt(const LiveText& e, float x, float y) {
    for (const auto& hit : e.popupHits) {
        if (x >= hit.first.left && x < hit.first.right && y >= hit.first.top && y < hit.first.bottom) return hit.second;
    }
    for (const auto& hit : e.barHits) {
        if (x >= hit.first.left && x < hit.first.right && y >= hit.first.top && y < hit.first.bottom) return hit.second;
    }
    return -1;
}

}  // namespace live

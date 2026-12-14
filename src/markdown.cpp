#include "markdown.h"
#include "footnotes.h"
#include <cstdint>
#include <md4c.h>
extern "C" {
#include <entity.h>
}
#include <fstream>
#include <sstream>
#include <chrono>
#include <cstring>
#include <stack>
#include <regex>
#include <unordered_map>
#include <algorithm>
#include <cctype>

namespace qmd {

// Extensions that get the live/broken file-reference treatment. The
// plain-path scanner, explicit [text](target) links, and the click
// handler (#162) all share this gate. .pdf rides along so a relative
// link resolves against the document and opens with the registered
// viewer instead of going through the generic URL route
const char* const kFileRefExtensions[] = {
    ".markdown", ".json", ".yaml", ".toml", ".mmd", ".yml",
    ".ini",      ".csv",  ".log",  ".txt",  ".md",  ".xml",
    ".pdf",      ".puml", ".plantuml",
};

static bool endsWithNoCase(const std::string& s, const char* suffix) {
    size_t len = strlen(suffix);
    return s.size() > len &&
           _strnicmp(s.c_str() + s.size() - len, suffix, len) == 0;
}

bool fileRefKnownExtension(const std::string& path) {
    for (const char* ext : kFileRefExtensions) {
        if (endsWithNoCase(path, ext)) return true;
    }
    return false;
}

bool fileRefIsMarkdown(const std::string& path) {
    return endsWithNoCase(path, ".md") || endsWithNoCase(path, ".mmd") ||
           endsWithNoCase(path, ".markdown") ||
           endsWithNoCase(path, ".puml") ||
           endsWithNoCase(path, ".plantuml");
}

bool fileRefIsExternal(const std::string& path) {
    return endsWithNoCase(path, ".pdf");
}

// Every walk over the tree (layout, exports, copy, even freeing it) goes
// one call deeper per level, and lists or quotes nested about a thousand
// deep overflowed the stack. Past kMaxBlockNesting a quote or list adds
// no level: a quote's content joins the deepest open block and a nested
// list's items join the deepest list. Spans and other HTML elements stop
// nesting a little deeper, their text joining the enclosing element.
constexpr size_t kMaxBlockNesting = 100;
constexpr size_t kMaxNesting = kMaxBlockNesting + 32;

static size_t treeDepth(const Element* elem) {
    size_t depth = 0;
    for (; elem && elem->parent; elem = elem->parent) depth++;
    return depth;
}

// Parser context for MD4C callbacks
struct ParserContext {
    ElementPtr root;
    std::stack<Element*> elementStack;
    std::string currentText;
    std::vector<size_t> literalBrackets;
    FootnoteData* notes = nullptr;
    size_t inputLength = 0;
    const char* inputStart = nullptr;  // start of markdown source for offset tracking
    int openAnchors = 0;  // inline <a id> tags of this block awaiting their </a>
    // Inline <sub>, <sup>, <ins>... spans still open in this block (#263)
    std::vector<Element*> htmlSpans;
    // Inline raw HTML waiting for the next callback. md4c hands it over
    // line by line, with each line break inside it as a "\n" piece of its
    // own, so a tag or comment spread over lines is only read whole.
    std::string pendingTag;
    // One entry per quote or list, and per span, md4c opened: whether it
    // added an element, so its leave pops only that (see kMaxBlockNesting)
    std::vector<bool> nestPushed;
    std::vector<bool> spanPushed;
    bool escapedSigns = false;  // some text holds an escaped-sign stand-in
    // An HTML block that ended, at a blank line, with its <table> still
    // open (#325): the HTML blocks right after it are the rest of it, and
    // it is read once they are in
    Element* openTable = nullptr;

    void readOpenTable() {
        if (!openTable) return;
        parseHtmlIntoElements(openTable->text, openTable);
        openTable->text.clear();
        openTable = nullptr;
    }

    ParserContext() {
        root = std::make_shared<Element>(ElementType::Document);
        elementStack.push(root.get());
    }

    Element* current() {
        return elementStack.empty() ? nullptr : elementStack.top();
    }

    void pushElement(ElementPtr elem) {
        if (Element* parent = current()) pushElementInto(std::move(elem), parent);
    }

    // Opens elem as a child of parent rather than of the open element
    void pushElementInto(ElementPtr elem, Element* parent) {
        elem->parent = parent;
        parent->children.push_back(elem);
        elementStack.push(elem.get());
    }

    void popElement() {
        if (elementStack.size() > 1) {
            elementStack.pop();
        }
    }

    // Close the inline HTML spans opened inside the current Markdown span
    // or block, as md4c closes it: they cannot outlive it
    void closeHtmlSpans() {
        while (!htmlSpans.empty() && current() == htmlSpans.back()) {
            flushText();
            popElement();
            htmlSpans.pop_back();
        }
    }

    // A close tag for an open HTML span. Whatever opened inside the span
    // closes with it, and Markdown spans among those open again right
    // after, the way a browser reads the misnested <ins>a *b</ins> c*.
    void closeHtmlSpan(Element* span) {
        std::vector<Element*> reopen;
        for (Element* e = current(); e != span; e = e->parent) {
            // Copying an image or a code span would draw it twice
            if (!e || e->type == ElementType::Image || e->type == ElementType::Code ||
                e->type == ElementType::MathInline) {
                return;
            }
            if (std::find(htmlSpans.begin(), htmlSpans.end(), e) == htmlSpans.end()) {
                reopen.push_back(e);
            }
        }
        flushText();
        while (current() != span) {
            htmlSpans.erase(std::remove(htmlSpans.begin(), htmlSpans.end(), current()),
                            htmlSpans.end());
            popElement();
        }
        popElement();
        htmlSpans.erase(std::remove(htmlSpans.begin(), htmlSpans.end(), span), htmlSpans.end());
        for (auto it = reopen.rbegin(); it != reopen.rend(); ++it) {
            auto copy = std::make_shared<Element>((*it)->type);
            copy->url = (*it)->url;
            copy->title = (*it)->title;
            pushElement(copy);
        }
    }


    void flushText() {
        if (!currentText.empty() && current()) {
            // For HTML blocks, accumulate raw HTML in the element's text field
            if (current()->type == ElementType::HtmlBlock) {
                current()->text += currentText;
            } else if (notes && !notes->definitions.empty()) {
                appendFootnoteText(current(), currentText, literalBrackets, *notes);
            } else {
                auto textElem = std::make_shared<Element>(ElementType::Text);
                textElem->text = currentText;
                textElem->parent = current();
                current()->children.push_back(textElem);
            }
            currentText.clear();
            literalBrackets.clear();
        }
    }

    void addText(const char* text, MD_SIZE size) {
        if (notes && inputStart) {
            auto start = reinterpret_cast<uintptr_t>(inputStart);
            auto pointer = reinterpret_cast<uintptr_t>(text);
            if (pointer >= start && pointer - start < inputLength) {
                size_t offset = pointer - start;
                for (size_t i = 0; i < size; ++i) if (text[i] == '[') {
                    size_t slashes = 0, p = offset + i;
                    while (p && inputStart[--p] == '\\') ++slashes;
                    if (slashes % 2) literalBrackets.push_back(currentText.size() + i);
                }
            } else {
                // Raw HTML read whole from its pieces is a copy: its
                // backslashes are in the text itself
                for (size_t i = 0; i < size; ++i) if (text[i] == '[') {
                    size_t slashes = 0, p = i;
                    while (p && text[--p] == '\\') ++slashes;
                    if (slashes % 2) literalBrackets.push_back(currentText.size() + i);
                }
            }
        }
        currentText.append(text, size);
    }
};

static void flushPendingHtml(ParserContext* ctx);

// Whether raw HTML leaves a <table> open: more of them start than end. One
// named in a comment (a review note's words) is no table
static bool leavesTableOpen(const std::string& html) {
    int open = 0;
    for (size_t at = html.find('<'); at != std::string::npos; at = html.find('<', at + 1)) {
        if (html.compare(at, 4, "<!--") == 0) {
            at = html.find("-->", at);
            if (at == std::string::npos) break;
            continue;
        }
        const bool closing = at + 1 < html.size() && html[at + 1] == '/';
        const size_t name = at + (closing ? 2 : 1);
        if (html.size() < name + 5) break;
        static const char kTable[] = "table";
        size_t k = 0;
        while (k < 5 && tolower((unsigned char)html[name + k]) == kTable[k]) k++;
        if (k < 5) continue;
        const char after = name + 5 < html.size() ? html[name + 5] : '>';
        if (after != '>' && after != '/' && !isspace((unsigned char)after)) continue;
        open = std::max(0, open + (closing ? -1 : 1));
    }
    return open > 0;
}

// MD4C callbacks
static int enterBlockCallback(MD_BLOCKTYPE type, void* detail, void* userdata) {
    auto* ctx = static_cast<ParserContext*>(userdata);
    flushPendingHtml(ctx);
    ctx->flushText();
    if (ctx->openTable) {
        if (type == MD_BLOCK_HTML && ctx->current() == ctx->openTable->parent) {
            ctx->openTable->text += '\n';
            ctx->elementStack.push(ctx->openTable);
            ctx->openTable = nullptr;
            return 0;
        }
        ctx->readOpenTable();
    }
    ctx->openAnchors = 0;  // inline HTML pairs up within one block
    // A nested block (a sublist after a tight item's text) ends the
    // parent's open inline HTML spans rather than landing inside them
    ctx->closeHtmlSpans();
    ctx->htmlSpans.clear();

    ElementPtr elem;
    switch (type) {
        case MD_BLOCK_DOC:
            // Root already exists
            return 0;

        case MD_BLOCK_P:
            elem = std::make_shared<Element>(ElementType::Paragraph);
            break;

        case MD_BLOCK_H: {
            auto* h = static_cast<MD_BLOCK_H_DETAIL*>(detail);
            elem = std::make_shared<Element>(ElementType::Heading);
            elem->level = h->level;
            ctx->root->docFlags |= DocFlagHeading;
            break;
        }

        case MD_BLOCK_CODE: {
            auto* code = static_cast<MD_BLOCK_CODE_DETAIL*>(detail);
            elem = std::make_shared<Element>(ElementType::CodeBlock);
            if (code->lang.text && code->lang.size > 0) {
                elem->language = std::string(code->lang.text, code->lang.size);
                if (_stricmp(elem->language.c_str(), "plantuml") == 0 ||
                    _stricmp(elem->language.c_str(), "puml") == 0 ||
                    _stricmp(elem->language.c_str(), "pu") == 0) {
                    ctx->root->docFlags |= DocFlagPlantUml;
                } else if (_stricmp(elem->language.c_str(), "mermaid") == 0) {
                    ctx->root->docFlags |= DocFlagMermaid;
                }
            }
            break;
        }

        case MD_BLOCK_QUOTE:
            // Too deep, a quote adds no level: its content joins the
            // deepest open block
            ctx->nestPushed.push_back(treeDepth(ctx->current()) < kMaxBlockNesting);
            if (!ctx->nestPushed.back()) return 0;
            elem = std::make_shared<Element>(ElementType::BlockQuote);
            ctx->root->docFlags |= DocFlagBlockQuote;
            break;

        case MD_BLOCK_UL:
        case MD_BLOCK_OL: {
            // Too deep, a list nested in an item adds no level: its items
            // join the item's own list (MD_BLOCK_LI)
            Element* open = ctx->current();
            ctx->nestPushed.push_back(!(open && open->type == ElementType::ListItem &&
                                        treeDepth(open) >= kMaxBlockNesting));
            if (!ctx->nestPushed.back()) return 0;
            elem = std::make_shared<Element>(ElementType::List);
            elem->ordered = type == MD_BLOCK_OL;
            if (elem->ordered) elem->start = static_cast<MD_BLOCK_OL_DETAIL*>(detail)->start;
            break;
        }

        case MD_BLOCK_LI: {
            elem = std::make_shared<Element>(ElementType::ListItem);
            auto* li = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
            if (li && li->is_task) {
                elem->isTask = true;
                elem->taskChecked = (li->task_mark == 'x' || li->task_mark == 'X');
                elem->taskMarkOffset = li->task_mark_offset;
            }
            // An item whose list added no level follows the open item
            Element* open = ctx->current();
            if (open && open->type == ElementType::ListItem && open->parent) {
                ctx->pushElementInto(elem, open->parent);
                return 0;
            }
            break;
        }

        case MD_BLOCK_HR:
            elem = std::make_shared<Element>(ElementType::HorizontalRule);
            break;

        case MD_BLOCK_TABLE: {
            elem = std::make_shared<Element>(ElementType::Table);
            auto* table = static_cast<MD_BLOCK_TABLE_DETAIL*>(detail);
            elem->col_count = (int)table->col_count;
            ctx->root->docFlags |= DocFlagTable;
            break;
        }

        case MD_BLOCK_THEAD:
        case MD_BLOCK_TBODY:
            // Skip these, handle rows directly
            return 0;

        case MD_BLOCK_TR:
            elem = std::make_shared<Element>(ElementType::TableRow);
            break;

        case MD_BLOCK_TH:
        case MD_BLOCK_TD: {
            elem = std::make_shared<Element>(ElementType::TableCell);
            auto* td = static_cast<MD_BLOCK_TD_DETAIL*>(detail);
            elem->align = (int)td->align;
            break;
        }

        case MD_BLOCK_HTML:
            elem = std::make_shared<Element>(ElementType::HtmlBlock);
            ctx->root->docFlags |= DocFlagHtmlBlock;
            break;

        default:
            return 0;
    }

    if (elem) {
        ctx->pushElement(elem);
    }
    return 0;
}

static int leaveBlockCallback(MD_BLOCKTYPE type, void* /*detail*/, void* userdata) {
    auto* ctx = static_cast<ParserContext*>(userdata);
    flushPendingHtml(ctx);
    ctx->flushText();
    ctx->readOpenTable();
    // An unclosed <sub> or <ins> ends with its block, as in a browser
    ctx->closeHtmlSpans();
    ctx->htmlSpans.clear();

    switch (type) {
        case MD_BLOCK_DOC:
        case MD_BLOCK_THEAD:
        case MD_BLOCK_TBODY:
            return 0;
        case MD_BLOCK_QUOTE:
        case MD_BLOCK_UL:
        case MD_BLOCK_OL: {
            const bool pushed = ctx->nestPushed.empty() || ctx->nestPushed.back();
            if (!ctx->nestPushed.empty()) ctx->nestPushed.pop_back();
            if (pushed) ctx->popElement();
            break;
        }
        case MD_BLOCK_HTML: {
            // Parse HTML content and convert to elements
            Element* htmlBlock = ctx->current();
            if (htmlBlock && htmlBlock->type == ElementType::HtmlBlock && !htmlBlock->text.empty()) {
                if (leavesTableOpen(htmlBlock->text)) {
                    ctx->openTable = htmlBlock;  // read with what follows it
                } else {
                    parseHtmlIntoElements(htmlBlock->text, htmlBlock);
                    htmlBlock->text.clear(); // Clear raw HTML after parsing
                }
            }
            ctx->popElement();
            break;
        }
        default:
            ctx->popElement();
            break;
    }
    return 0;
}

static int enterSpanCallback(MD_SPANTYPE type, void* detail, void* userdata) {
    auto* ctx = static_cast<ParserContext*>(userdata);
    flushPendingHtml(ctx);
    ctx->flushText();

    ElementPtr elem;
    switch (type) {
        case MD_SPAN_EM:
            elem = std::make_shared<Element>(ElementType::Emphasis);
            break;

        case MD_SPAN_STRONG:
            elem = std::make_shared<Element>(ElementType::Strong);
            break;

        case MD_SPAN_CODE:
            elem = std::make_shared<Element>(ElementType::Code);
            break;

        case MD_SPAN_LATEXMATH:
            elem = std::make_shared<Element>(ElementType::MathInline);
            ctx->root->docFlags |= DocFlagMathInline;
            break;

        case MD_SPAN_LATEXMATH_DISPLAY:
            elem = std::make_shared<Element>(ElementType::MathDisplay);
            ctx->root->docFlags |= DocFlagMathDisplay;
            break;

        case MD_SPAN_A: {
            auto* a = static_cast<MD_SPAN_A_DETAIL*>(detail);
            elem = std::make_shared<Element>(ElementType::Link);
            if (a->href.text && a->href.size > 0) {
                elem->url = std::string(a->href.text, a->href.size);
            }
            if (a->title.text && a->title.size > 0) {
                elem->title = std::string(a->title.text, a->title.size);
            }
            break;
        }

        case MD_SPAN_IMG: {
            auto* img = static_cast<MD_SPAN_IMG_DETAIL*>(detail);
            elem = std::make_shared<Element>(ElementType::Image);
            ctx->root->docFlags |= DocFlagImage;
            if (img->src.text && img->src.size > 0) {
                elem->url = std::string(img->src.text, img->src.size);
            }
            if (img->title.text && img->title.size > 0) {
                elem->title = std::string(img->title.text, img->title.size);
            }
            break;
        }

        default:
            return 0;
    }

    // Too deep, a span adds no level: its text joins the enclosing one
    ctx->spanPushed.push_back(treeDepth(ctx->current()) < kMaxNesting);
    if (ctx->spanPushed.back()) {
        ctx->pushElement(elem);
    }
    return 0;
}

static int leaveSpanCallback(MD_SPANTYPE type, void* /*detail*/, void* userdata) {
    auto* ctx = static_cast<ParserContext*>(userdata);
    flushPendingHtml(ctx);
    ctx->flushText();

    switch (type) {
        case MD_SPAN_EM:
        case MD_SPAN_STRONG:
        case MD_SPAN_CODE:
        case MD_SPAN_A:
        case MD_SPAN_IMG:
        case MD_SPAN_LATEXMATH:
        case MD_SPAN_LATEXMATH_DISPLAY: {
            ctx->closeHtmlSpans();
            const bool pushed = ctx->spanPushed.empty() || ctx->spanPushed.back();
            if (!ctx->spanPushed.empty()) ctx->spanPushed.pop_back();
            if (pushed) ctx->popElement();
            break;
        }
        default:
            break;
    }
    return 0;
}

// Matches <br>, <br/>, <br /> etc., case-insensitively
static bool isBrTag(const MD_CHAR* text, MD_SIZE size) {
    if (size < 4 || text[0] != '<' || text[size - 1] != '>') return false;
    std::string norm;
    for (MD_SIZE i = 0; i < size; i++) {
        if (!isspace((unsigned char)text[i])) norm += (char)tolower((unsigned char)text[i]);
    }
    return norm == "<br>" || norm == "<br/>";
}

// Some Markdown producers wrap every cell and paragraph in a presentational
// <font> tag. It has no semantic value for the native renderer, and keeping
// it in a Text node makes the tag visible and inflates table column widths.
static bool isTransparentFontTag(const MD_CHAR* text, MD_SIZE size) {
    if (size < 6 || text[0] != '<' || text[size - 1] != '>') return false;

    MD_SIZE nameStart = 1;
    if (text[nameStart] == '/') nameStart++;
    if (nameStart + 4 >= size) return false;
    if (tolower((unsigned char)text[nameStart]) != 'f' ||
        tolower((unsigned char)text[nameStart + 1]) != 'o' ||
        tolower((unsigned char)text[nameStart + 2]) != 'n' ||
        tolower((unsigned char)text[nameStart + 3]) != 't') {
        return false;
    }

    // Do not mistake tags such as <fontface> for <font>.
    MD_SIZE afterName = nameStart + 4;
    return afterName == size - 1 ||
           isspace((unsigned char)text[afterName]) ||
           text[afterName] == '/';
}

// Inline HTML that has a native span (#263): <sub>, <sup>, <ins> and <u>
// (underline), <del>, <s> and <strike>, <mark>. The opening tag may carry
// attributes; self-closing forms such as <sub/> mean nothing.
static bool htmlSpanTag(const MD_CHAR* text, MD_SIZE size, ElementType& type, bool& closing) {
    if (size < 3 || text[0] != '<' || text[size - 1] != '>') return false;
    MD_SIZE i = 1;
    closing = text[i] == '/';
    if (closing) i++;
    std::string name;
    while (i < size - 1 && isalpha((unsigned char)text[i])) {
        name += (char)tolower((unsigned char)text[i++]);
    }
    const std::string rest(text + i, size - 1 - i);
    if (!rest.empty() && !isspace((unsigned char)rest[0])) return false;
    size_t last = rest.find_last_not_of(" \t\r\n");
    if (last != std::string::npos && (closing || rest[last] == '/')) return false;
    // A '>' inside a quoted attribute value does not end the tag
    char quote = 0;
    for (char c : rest) {
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
    }
    if (quote) return false;
    static const std::pair<const char*, ElementType> kTags[] = {
        {"sub", ElementType::Subscript},     {"sup", ElementType::Superscript},
        {"ins", ElementType::Underline},     {"u", ElementType::Underline},
        {"del", ElementType::Strikethrough}, {"s", ElementType::Strikethrough},
        {"strike", ElementType::Strikethrough}, {"mark", ElementType::Highlight},
    };
    for (const auto& tag : kTags) {
        if (name == tag.first) {
            type = tag.second;
            return true;
        }
    }
    return false;
}

// <a id="x"> or <a name="x"> without an href only marks a link target, the
// way documents written for GitHub link into themselves (#255). Close is a
// bare </a>; Open and SelfClosed set the target's id.
enum class AnchorTag { None, Open, SelfClosed, Close };

static AnchorTag anchorTag(const MD_CHAR* text, MD_SIZE size, std::string& id) {
    if (size < 4 || text[0] != '<' || text[size - 1] != '>') return AnchorTag::None;
    const std::string tag(text + 1, size - 2);
    if (tag[0] == '/') {
        size_t end = tag.find_last_not_of(" \t\r\n");
        return end == 1 && tolower((unsigned char)tag[1]) == 'a' ? AnchorTag::Close
                                                                 : AnchorTag::None;
    }
    if (tolower((unsigned char)tag[0]) != 'a' ||
        (tag.size() > 1 && !isspace((unsigned char)tag[1]) && tag[1] != '/')) {
        return AnchorTag::None;
    }
    std::string idValue, nameValue;
    bool href = false;
    size_t i = 1;
    while (i < tag.size()) {
        while (i < tag.size() && (isspace((unsigned char)tag[i]) || tag[i] == '/')) i++;
        size_t nameStart = i;
        while (i < tag.size() && !isspace((unsigned char)tag[i]) && tag[i] != '=' &&
               tag[i] != '/') {
            i++;
        }
        std::string attr = tag.substr(nameStart, i - nameStart);
        for (char& c : attr) c = (char)tolower((unsigned char)c);
        while (i < tag.size() && isspace((unsigned char)tag[i])) i++;
        std::string value;
        if (i < tag.size() && tag[i] == '=') {
            i++;
            while (i < tag.size() && isspace((unsigned char)tag[i])) i++;
            if (i < tag.size() && (tag[i] == '"' || tag[i] == '\'')) {
                size_t close = tag.find(tag[i], i + 1);
                if (close == std::string::npos) close = tag.size();
                value = tag.substr(i + 1, close - i - 1);
                i = close + 1;
            } else {
                size_t valueStart = i;
                while (i < tag.size() && !isspace((unsigned char)tag[i])) i++;
                value = tag.substr(valueStart, i - valueStart);
            }
        }
        if (attr == "href") href = true;
        else if (attr == "id") idValue = value;
        else if (attr == "name") nameValue = value;
    }
    id = !idValue.empty() ? idValue : nameValue;
    if (href || id.empty()) return AnchorTag::None;
    return tag.back() == '/' ? AnchorTag::SelfClosed : AnchorTag::Open;
}

// Whether a raw HTML piece from md4c is a whole tag: it ends with '>'
// outside any quoted attribute value. Comments and declarations end at
// their own '>' whatever quotes they hold.
static bool rawTagComplete(const std::string& tag) {
    if (tag.empty() || tag.back() != '>') return false;
    if (tag.size() > 1 && (tag[1] == '!' || tag[1] == '?')) return true;
    char quote = 0;
    for (char c : tag) {
        if (quote) { if (c == quote) quote = 0; }
        else if (c == '"' || c == '\'') quote = c;
    }
    return quote == 0;
}

// Raw HTML met inside a paragraph, heading or cell: the tags Tinta draws
// natively become elements, the rest stays literal text
static void inlineHtml(ParserContext* ctx, const MD_CHAR* text, MD_SIZE size) {
    // Inline <br> becomes a hard line break (#45)
    if (ctx->current() && ctx->current()->type != ElementType::HtmlBlock &&
        isBrTag(text, size)) {
        ctx->flushText();
        auto elem = std::make_shared<Element>(ElementType::HardBreak);
        elem->parent = ctx->current();
        ctx->current()->children.push_back(elem);
        return;
    }
    if (ctx->current() && ctx->current()->type != ElementType::HtmlBlock &&
        isTransparentFontTag(text, size)) {
        return;
    }
    if (ctx->current() && ctx->current()->type != ElementType::HtmlBlock) {
        std::string id;
        AnchorTag anchor = anchorTag(text, size, id);
        if (anchor == AnchorTag::Open || anchor == AnchorTag::SelfClosed) {
            ctx->flushText();
            auto elem = std::make_shared<Element>(ElementType::Anchor);
            elem->title = id;
            elem->parent = ctx->current();
            ctx->current()->children.push_back(elem);
            if (anchor == AnchorTag::Open) ctx->openAnchors++;
            return;
        }
        // Only the </a> of an anchor goes; others stay literal text
        if (anchor == AnchorTag::Close && ctx->openAnchors > 0) {
            ctx->openAnchors--;
            return;
        }
        ElementType spanType;
        bool closing = false;
        if (htmlSpanTag(text, size, spanType, closing)) {
            if (!closing) {
                // Too deep, the tag adds no level (see kMaxNesting)
                if (treeDepth(ctx->current()) >= kMaxNesting) return;
                ctx->flushText();
                auto elem = std::make_shared<Element>(spanType);
                ctx->pushElement(elem);
                ctx->htmlSpans.push_back(elem.get());
                return;
            }
            // The innermost open span of this kind takes the close tag; a
            // stray one draws nothing, as on GitHub
            auto open = std::find_if(ctx->htmlSpans.rbegin(), ctx->htmlSpans.rend(),
                [&](const Element* span) { return span->type == spanType; });
            if (open != ctx->htmlSpans.rend()) ctx->closeHtmlSpan(*open);
            return;
        }
    }
    ctx->addText(text, size);
}

// Reads the raw HTML waiting in pendingTag. A tag spread over lines is
// still one tag; anything else spread over lines, such as a comment,
// stays literal text whatever tags it mentions.
static void flushPendingHtml(ParserContext* ctx) {
    if (ctx->pendingTag.empty()) return;
    std::string html;
    html.swap(ctx->pendingTag);
    bool tag = html.size() > 1 && html[0] == '<' &&
               (isalpha((unsigned char)html[1]) || html[1] == '/');
    if (html.find('\n') != std::string::npos && !(tag && rawTagComplete(html))) {
        ctx->addText(html.data(), (MD_SIZE)html.size());
        return;
    }
    inlineHtml(ctx, html.data(), (MD_SIZE)html.size());
}

// Whether the character at `text` follows an odd run of backslashes in the
// source, so the last of them escapes it
static bool escapedInSource(const ParserContext* ctx, const MD_CHAR* text) {
    if (!ctx->inputStart) return false;
    const auto start = reinterpret_cast<uintptr_t>(ctx->inputStart);
    const auto at = reinterpret_cast<uintptr_t>(text);
    if (at < start || at - start >= ctx->inputLength) return false;
    size_t slashes = 0;
    for (size_t p = at - start; p > 0 && ctx->inputStart[p - 1] == '\\'; --p) ++slashes;
    return slashes % 2 == 1;
}

// An escaped ~, = or ^ stands in as a control byte while the extension
// pass runs; restoreEscapedSigns puts the sign back
static char escapedSignStandIn(char sign) {
    return sign == '~' ? '\x02' : sign == '=' ? '\x03' : sign == '^' ? '\x04' : '\0';
}

static void appendUtf8(std::string& out, uint32_t code) {
    if (code < 0x80) {
        out += (char)code;
    } else if (code < 0x800) {
        out += (char)(0xC0 | (code >> 6));
        out += (char)(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += (char)(0xE0 | (code >> 12));
        out += (char)(0x80 | ((code >> 6) & 0x3F));
        out += (char)(0x80 | (code & 0x3F));
    } else {
        out += (char)(0xF0 | (code >> 18));
        out += (char)(0x80 | ((code >> 12) & 0x3F));
        out += (char)(0x80 | ((code >> 6) & 0x3F));
        out += (char)(0x80 | (code & 0x3F));
    }
}

// A character reference, written with its & and ;, as the text it stands
// for: any of HTML's named ones (&emsp; &copy; &rarr; ...) or a number,
// &#8195; or &#x2003;. A number naming no character (0, a surrogate, past
// U+10FFFF) is U+FFFD, as in CommonMark. False for a name HTML does not
// have, which then stays as written (#352)
static bool decodeCharRef(const char* ref, size_t size, std::string& out) {
    if (size < 4 || ref[0] != '&' || ref[size - 1] != ';') return false;
    if (ref[1] == '#') {
        const bool hex = ref[2] == 'x' || ref[2] == 'X';
        size_t i = hex ? 3 : 2;
        if (i >= size - 1) return false;
        uint32_t code = 0;
        for (; i < size - 1; i++) {
            const char c = ref[i];
            uint32_t digit;
            if (c >= '0' && c <= '9') digit = c - '0';
            else if (hex && c >= 'a' && c <= 'f') digit = c - 'a' + 10;
            else if (hex && c >= 'A' && c <= 'F') digit = c - 'A' + 10;
            else return false;
            code = code * (hex ? 16 : 10) + digit;
            if (code > 0x10FFFF) code = 0x110000;  // stays out of range, never wraps
        }
        // Control characters other than tab and line ends are U+FFFD too:
        // Tinta's own stand-ins are among them
        if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF) ||
            (code < 0x20 && code != '\t' && code != '\n' && code != '\r'))
            code = 0xFFFD;
        appendUtf8(out, code);
        return true;
    }
    const ENTITY* entity = entity_lookup(ref, size);
    if (!entity) return false;
    appendUtf8(out, entity->codepoints[0]);
    if (entity->codepoints[1]) appendUtf8(out, entity->codepoints[1]);
    return true;
}

static int textCallback(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
    auto* ctx = static_cast<ParserContext*>(userdata);

    // Track source offset: set on the current element if not already set,
    // and only from text inside the source. md4c hands some text over from
    // its own static strings (a code line's indentation, line breaks); an
    // offset taken from one of those pointed nowhere in the document, and
    // the preview stopped following the editor at that block (#267).
    if (ctx->inputStart && ctx->current() && ctx->current()->sourceOffset == SIZE_MAX) {
        const auto start = reinterpret_cast<uintptr_t>(ctx->inputStart);
        const auto at = reinterpret_cast<uintptr_t>(text);
        if (at >= start && at - start <= ctx->inputLength) {
            ctx->current()->sourceOffset = (size_t)(at - start);
        }
    }

    if (type != MD_TEXT_HTML) flushPendingHtml(ctx);

    switch (type) {
        case MD_TEXT_HTML:
            // Raw HTML inside an HtmlBlock keeps accumulating so
            // parseHtmlIntoElements sees it all
            if (ctx->current() && ctx->current()->type != ElementType::HtmlBlock) {
                // A line break, or the blanks before it, continues the
                // element before it, and so does the line after one
                bool blank = true;
                for (MD_SIZE k = 0; k < size && blank; k++) {
                    blank = text[k] == ' ' || text[k] == '\t' || text[k] == '\n';
                }
                bool continues = !ctx->pendingTag.empty() &&
                                 (blank || ctx->pendingTag.back() == '\n');
                if (!continues) flushPendingHtml(ctx);
                ctx->pendingTag.append(text, size);
                break;
            }
            inlineHtml(ctx, text, size);
            break;
        case MD_TEXT_NORMAL:
            // md4c hands an escaped character over alone, past its
            // backslash. An escaped ~, = or ^ waits as a stand-in the
            // extension pass does not read, so \~~**x**~~ stays text
            if (size == 1 && escapedInSource(ctx, text)) {
                if (char standIn = escapedSignStandIn(*text)) {
                    ctx->addText(&standIn, 1);
                    ctx->escapedSigns = true;
                    break;
                }
            }
            ctx->addText(text, size);
            break;
        case MD_TEXT_CODE:
            ctx->addText(text, size);
            break;

        case MD_TEXT_LATEXMATH:
            // Raw TeX accumulates directly on the math span element
            if (ctx->current() &&
                (ctx->current()->type == ElementType::MathInline ||
                 ctx->current()->type == ElementType::MathDisplay)) {
                ctx->current()->text.append(text, size);
            } else {
                ctx->addText(text, size);
            }
            break;

        case MD_TEXT_SOFTBR:
            ctx->flushText();
            {
                auto elem = std::make_shared<Element>(ElementType::SoftBreak);
                elem->parent = ctx->current();
                if (ctx->current()) {
                    ctx->current()->children.push_back(elem);
                }
            }
            break;

        case MD_TEXT_BR:
            ctx->flushText();
            {
                auto elem = std::make_shared<Element>(ElementType::HardBreak);
                elem->parent = ctx->current();
                if (ctx->current()) {
                    ctx->current()->children.push_back(elem);
                }
            }
            break;

        case MD_TEXT_ENTITY:
            // A character reference as the character: &emsp; &copy; &#8195;
            // (#352). &nbsp; stays the plain space it has always been here
            if (size == 6 && strncmp(text, "&nbsp;", 6) == 0) {
                ctx->addText(" ", 1);
            } else {
                std::string decoded;
                if (decodeCharRef(text, size, decoded)) {
                    // A ~, = or ^ written as a number is text, like an
                    // escaped one: &#61;&#61;x&#61;&#61; marks nothing
                    if (decoded.size() == 1) {
                        if (char standIn = escapedSignStandIn(decoded[0])) {
                            decoded[0] = standIn;
                            ctx->escapedSigns = true;
                        }
                    }
                    ctx->addText(decoded.data(), (MD_SIZE)decoded.size());
                } else {
                    ctx->addText(text, size);  // a name HTML does not have
                }
            }
            break;

        default:
            ctx->addText(text, size);
            break;
    }
    return 0;
}

// MarkdownParser implementation
// --- Inline extension post-pass (==highlight==, ^sup^, ~sub~) ---
//
// md4c has no extension hooks for these Obsidian/Typora spans, so a pass
// over the finished tree splits Text nodes, keeping intervening inline
// math and spans opaque, then splits each new span's content the same
// way. Code spans, code blocks, and Mermaid sources are never touched.

namespace {

struct ExtensionMatch {
    size_t start;       // index of the opening delimiter
    size_t contentLen;  // bytes between the delimiters
    size_t delimLen;    // 2 for ==, 1 for ^ and ~
    ElementType type;
};

// The code point starting at byte i of UTF-8 text (0 at either end)
static uint32_t codePointAt(const std::string& text, size_t i) {
    if (i >= text.size()) return 0;
    const unsigned char lead = static_cast<unsigned char>(text[i]);
    const int extra = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
    uint32_t c = extra == 3 ? lead & 0x07 : extra == 2 ? lead & 0x0F : extra == 1 ? lead & 0x1F : lead;
    for (int k = 1; k <= extra && i + k < text.size(); k++) {
        c = (c << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
    }
    return c;
}

static uint32_t codePointBefore(const std::string& text, size_t i) {
    if (i == 0) return 0;
    size_t j = i - 1;
    while (j > 0 && (static_cast<unsigned char>(text[j]) & 0xC0) == 0x80) j--;
    return codePointAt(text, j);
}

// A digit, or a Chinese, Japanese or Korean letter
static bool rangeEnd(uint32_t c) {
    return (c >= '0' && c <= '9') ||
           (c >= 0x3040 && c <= 0x30FF) ||    // kana
           (c >= 0x3400 && c <= 0x4DBF) ||    // CJK extension A
           (c >= 0x4E00 && c <= 0x9FFF) ||    // CJK unified ideographs
           (c >= 0xAC00 && c <= 0xD7AF) ||    // Hangul syllables
           (c >= 0xF900 && c <= 0xFAFF) ||    // CJK compatibility ideographs
           (c >= 0x20000 && c <= 0x2FA1F);    // CJK extensions B-F
}

// A single tilde between two digits or two CJK letters writes a range, as
// Chinese, Japanese and Korean text does (50~100mm, 周一~周五): it neither
// opens nor closes a ~subscript~, or two ranges in a paragraph turned the
// text between them into one (#277). H~2~O has a Latin letter beside each
// tilde and stays a subscript.
static bool isRangeTilde(const std::string& text, size_t i) {
    return rangeEnd(codePointBefore(text, i)) && rangeEnd(codePointAt(text, i + 1));
}

// Whitespace as md4c reads it: ASCII blanks and Unicode spaces (Zs). Either
// end of the text counts as blank; an opaque part (\x01) does not.
static bool isBlank(uint32_t c) {
    return c == 0 || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f' ||
           c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F ||
           c == 0x205F || c == 0x3000;
}

// == is two signs alone, so a === b is no delimiter
static bool isEqualsPair(const std::string& text, size_t i) {
    return text.compare(i, 2, "==") == 0 && (i == 0 || text[i - 1] != '=') &&
           (i + 2 >= text.size() || text[i + 2] != '=');
}

// ~~ and == open before a non-blank and close after one, the rule md4c
// gives its own ~~ (left to this pass for ~sub~'s sake). So x ~~ y and
// `a` == `b` stay text, while ~~**bold**~~ pairs around the opaque part.
// This finds the first ~~ or == at or after `from` that can close; a run
// of the sign that cannot is passed whole.
static size_t findCloser(const std::string& text, size_t from, char sign) {
    const char pair[] = {sign, sign, '\0'};
    for (size_t at = text.find(pair, from); at != std::string::npos; at = text.find(pair, at)) {
        if ((sign != '=' || isEqualsPair(text, at)) && !isBlank(codePointBefore(text, at))) return at;
        while (at < text.size() && text[at] == sign) at++;
    }
    return std::string::npos;
}

static bool findExtensionSpan(const std::string& text, size_t from, ExtensionMatch& match);

// True when scanning text[from, end) the way splitInlineExtensions will
// leaves a span closing exactly at `end`
static bool spanClosesAt(const std::string& text, size_t from, size_t end) {
    const std::string inner = text.substr(from, end - from);
    ExtensionMatch m;
    for (size_t cursor = 0; findExtensionSpan(inner, cursor, m);) {
        cursor = m.start + m.delimLen + m.contentLen + m.delimLen;
        if (cursor == inner.size()) return true;
    }
    return false;
}

// Find the first extension span at or after `from`. Delimiters are ASCII,
// so byte scanning is UTF-8 safe.
static bool findExtensionSpan(const std::string& text, size_t from, ExtensionMatch& match) {
    for (size_t i = from; i < text.size(); i++) {
        char c = text[i];
        if (c == '=' && isEqualsPair(text, i) && !isBlank(codePointAt(text, i + 2))) {
            size_t close = findCloser(text, i + 2, '=');
            if (close != std::string::npos) {
                match = {i, close - (i + 2), 2, ElementType::Highlight};
                return true;
            }
        } else if (c == '~' && i + 1 < text.size() && text[i + 1] == '~') {
            size_t close = isBlank(codePointAt(text, i + 2)) ? std::string::npos
                                                             : findCloser(text, i + 2, '~');
            if (close != std::string::npos && close > i + 2) {
                // ~~a ~b~~~: a subscript inside closes on the first tilde
                // of the run and the strikethrough takes the last two
                if (close + 2 < text.size() && text[close + 2] == '~' &&
                    spanClosesAt(text, i + 2, close + 1)) {
                    close++;
                }
                match = {i, close - (i + 2), 2, ElementType::Strikethrough};
                return true;
            }
            // No closing ~~: fall through to try a single-tilde subscript
            size_t single = text.find('~', i + 2);
            if (single == std::string::npos) continue;
            i++;  // retry from the second tilde as a potential single opener
            continue;
        } else if (c == '^' || c == '~') {
            if (c == '^' && i && text[i - 1] == '[') continue;
            if (c == '~' && isRangeTilde(text, i)) continue;
            size_t close = text.find(c, i + 1);
            while (c == '~' && close != std::string::npos && isRangeTilde(text, close)) {
                close = text.find(c, close + 1);
            }
            if (close == std::string::npos || close == i + 1) continue;
            // Typora rule: no whitespace inside sup/sub spans
            bool hasSpace = false;
            for (size_t j = i + 1; j < close; j++) {
                unsigned char uc = static_cast<unsigned char>(text[j]);
                if (uc == ' ' || uc == '\t' || uc == '\n') { hasSpace = true; break; }
            }
            if (hasSpace) continue;
            match = {i, close - (i + 1), 1,
                     c == '^' ? ElementType::Superscript : ElementType::Subscript};
            return true;
        }
    }
    return false;
}

static ElementPtr makeTextElement(std::string text, Element* parent) {
    auto node = std::make_shared<Element>(ElementType::Text);
    node->text = std::move(text);
    node->parent = parent;
    return node;
}

// GitHub alerts: a blockquote whose first line is exactly [!NOTE], [!TIP],
// [!IMPORTANT], [!WARNING] or [!CAUTION] renders as a styled callout.
// The marker must be alone on its line, matching github.com behavior.
static void detectGitHubAlerts(const ElementPtr& parent, bool inHtml = false) {
    // Markdown keeps a quote in these; an HTML block may nest one in
    // anything it has (a <p>, an <a>), so all of it is looked through
    if (!inHtml) {
        switch (parent->type) {
            case ElementType::Document:
            case ElementType::BlockQuote:
            case ElementType::List:
            case ElementType::ListItem:
            case ElementType::Footnotes:
            case ElementType::FootnoteDefinition:
            case ElementType::HtmlBlock:
                break;
            default:
                return;
        }
    }
    static const char* MARKERS[] = {"[!note]", "[!tip]", "[!important]", "[!warning]", "[!caution]"};

    const bool html = inHtml || parent->type == ElementType::HtmlBlock;
    for (auto& child : parent->children) {
        detectGitHubAlerts(child, html);
    }

    if (parent->type != ElementType::BlockQuote || parent->children.empty()) return;
    const ElementPtr& para = parent->children.front();
    if (para->type != ElementType::Paragraph || para->children.empty()) return;
    const ElementPtr& first = para->children.front();
    if (first->type != ElementType::Text) return;

    std::string marker = first->text;
    while (!marker.empty() && (marker.back() == ' ' || marker.back() == '\t')) marker.pop_back();
    for (auto& c : marker) c = (char)tolower((unsigned char)c);

    int kind = 0;
    for (int i = 0; i < 5; i++) {
        if (marker == MARKERS[i]) { kind = i + 1; break; }
    }
    if (kind == 0) return;

    // Marker must be the whole first line: alone in the paragraph, or
    // followed by a line break
    if (para->children.size() > 1 &&
        para->children[1]->type != ElementType::SoftBreak &&
        para->children[1]->type != ElementType::HardBreak) {
        return;
    }

    parent->alertKind = kind;
    size_t remove = std::min<size_t>(2, para->children.size());  // marker text + line break
    para->children.erase(para->children.begin(), para->children.begin() + remove);
    if (para->children.empty()) {
        parent->children.erase(parent->children.begin());
    }
}

// Inline HTML spans (#263) sit inside a run of text the post-passes read
// as one string, so ~~H<sub>2</sub>O~~ and [[Water|H<sub>2</sub>O]] still
// pair. At this point these element types only come from inline HTML.
static bool isInlineHtmlSpan(ElementType type) {
    return type == ElementType::Subscript || type == ElementType::Superscript ||
           type == ElementType::Underline || type == ElementType::Strikethrough ||
           type == ElementType::Highlight;
}

// What a run of text the extension pass reads may hold besides text, each
// part opaque: math, inline HTML spans, and md4c's own spans, so a span
// wraps them as GitHub's ~~ does (~~**bold**~~, ==[a link](x)==,
// ~~`code`~~). Line breaks end a run.
static bool joinsRun(ElementType type) {
    switch (type) {
        case ElementType::Text:
        case ElementType::MathInline:
        case ElementType::Emphasis:
        case ElementType::Strong:
        case ElementType::Link:
        case ElementType::Code:
        case ElementType::Image:
        case ElementType::FootnoteReference:
        case ElementType::Anchor:
        case ElementType::Ruby:
            return true;
        default:
            return isInlineHtmlSpan(type);
    }
}

// How many levels of elements sit below elem
static size_t heightOf(const Element* elem) {
    size_t most = 0;
    for (const auto& child : elem->children) most = std::max(most, 1 + heightOf(child.get()));
    return most;
}

// Adjacent siblings [begin, end) read as one string: text as itself, any
// other part (math, an inline HTML or Markdown span) as one opaque \x01.
// append() hands out pieces of that string in order, moving opaque parts
// whole.
class SiblingRun {
public:
    // breaksAsSpaces: a soft line break reads as the space it stands for
    // (a citation may run onto the next line), still moved whole
    SiblingRun(const ElementPtr& parent, size_t begin, size_t end, bool breaksAsSpaces = false)
        : parent_(parent), begin_(begin) {
        if (end == begin + 1 && parent->children[begin]->type == ElementType::Text) {
            single_ = &parent->children[begin]->text;  // the usual case: no copy
            return;
        }
        offsets_.push_back(0);
        for (size_t j = begin; j < end; ++j) {
            const auto& part = parent->children[j];
            if (part->type == ElementType::Text) combined_ += part->text;
            else if (breaksAsSpaces && part->type == ElementType::SoftBreak) combined_ += ' ';
            else combined_ += '\x01';
            offsets_.push_back(combined_.size());
        }
    }

    const std::string& text() const { return single_ ? *single_ : combined_; }

    void append(size_t start, size_t end, const ElementPtr& owner, std::vector<ElementPtr>& output) {
        if (single_) {
            if (end > start) output.push_back(makeTextElement(single_->substr(start, end - start), owner.get()));
            return;
        }
        while (partIndex_ + 1 < offsets_.size() && offsets_[partIndex_] < end) {
            size_t lo = std::max(start, offsets_[partIndex_]);
            size_t hi = std::min(end, offsets_[partIndex_ + 1]);
            if (lo < hi) {
                auto part = parent_->children[begin_ + partIndex_];
                if (part->type == ElementType::Text) {
                    output.push_back(makeTextElement(combined_.substr(lo, hi - lo), owner.get()));
                } else {
                    part->parent = owner.get();
                    output.push_back(part);
                }
            }
            if (offsets_[partIndex_ + 1] > end) break;
            ++partIndex_;
        }
    }

    // The most levels an opaque part in [start, end) holds below itself
    size_t heightWithin(size_t start, size_t end) const {
        if (single_) return 0;
        size_t most = 0;
        // From the part holding `start`: offsets_ ascend from 0
        size_t k = std::upper_bound(offsets_.begin(), offsets_.end(), start) - offsets_.begin() - 1;
        for (; k + 1 < offsets_.size() && offsets_[k] < end; ++k) {
            const auto& part = parent_->children[begin_ + k];
            if (part->type != ElementType::Text) most = std::max(most, heightOf(part.get()));
        }
        return most;
    }

private:
    const ElementPtr& parent_;
    size_t begin_;
    const std::string* single_ = nullptr;
    std::string combined_;
    std::vector<size_t> offsets_;
    size_t partIndex_ = 0;
};

// partsSplit: parent is a span this pass just made, whose opaque parts
// were split before they moved into it
static void splitInlineExtensions(const ElementPtr& parent, bool partsSplit = false) {
    if (parent->type == ElementType::Code ||
        parent->type == ElementType::CodeBlock ||
        parent->type == ElementType::MermaidDiagram) {
        return;
    }

    // TeX, inline HTML spans and md4c's spans are opaque atoms between text
    // nodes: ==before $x$ after== wraps the equation without interpreting
    // delimiters inside it, and ~~**bold**~~ wraps the bold. Line breaks
    // and block boundaries end a run.
    std::vector<ElementPtr> rebuilt;
    bool changed = false;
    auto ensureRebuilt = [&](size_t upto) {
        if (!changed) {
            changed = true;
            rebuilt.reserve(parent->children.size());
            rebuilt.insert(rebuilt.end(), parent->children.begin(), parent->children.begin() + upto);
        }
    };
    size_t depth = SIZE_MAX;  // parent's, once a span is found
    for (size_t i = 0; i < parent->children.size();) {
        const auto& child = parent->children[i];
        if (!joinsRun(child->type)) {
            splitInlineExtensions(child);
            if (changed) rebuilt.push_back(child);
            ++i;
            continue;
        }
        size_t begin = i;
        while (i < parent->children.size() && joinsRun(parent->children[i]->type)) {
            // A part's own text is split first, then it moves whole
            if (!partsSplit && parent->children[i]->type != ElementType::Text) {
                splitInlineExtensions(parent->children[i]);
            }
            ++i;
        }
        if (i == begin + 1 && child->type != ElementType::Text) {
            if (changed) rebuilt.push_back(child);
            continue;
        }
        // Most runs hold no sign at all: they stay as they are, unread
        bool signs = false;
        for (size_t j = begin; j < i && !signs; ++j) {
            const auto& part = parent->children[j];
            signs = part->type == ElementType::Text && part->text.find_first_of("~=^") != std::string::npos;
        }
        if (!signs) {
            if (changed) rebuilt.insert(rebuilt.end(), parent->children.begin() + begin, parent->children.begin() + i);
            continue;
        }
        SiblingRun run(parent, begin, i);
        const std::string& text = run.text();
        size_t cursor = 0;  // end of the text handed out so far
        size_t from = 0;    // where the next span is looked for
        ExtensionMatch m;
        bool any = false;
        while (findExtensionSpan(text, from, m)) {
            const size_t contentStart = m.start + m.delimLen;
            const size_t contentEnd = contentStart + m.contentLen;
            // A span puts all it wraps a level deeper. Past kMaxNesting it
            // adds none, as md4c's spans do, and its delimiters stay text:
            // ~~**a ~~**a ... b**~~ b**~~ would otherwise double the depth
            if (depth == SIZE_MAX) depth = treeDepth(parent.get());
            if (depth + 1 + run.heightWithin(contentStart, contentEnd) > kMaxNesting) {
                from = m.start + 1;
                continue;
            }
            if (!any) {
                any = true;
                ensureRebuilt(begin);
            }
            run.append(cursor, m.start, parent, rebuilt);
            auto span = std::make_shared<Element>(m.type);
            span->parent = parent.get();
            run.append(contentStart, contentEnd, span, span->children);
            // Spans nest: ~~struck x^2^~~, ==mark H~2~O==. A span's text
            // holds none of its own delimiter, so this ends within four levels
            splitInlineExtensions(span, true);
            rebuilt.push_back(std::move(span));
            cursor = from = contentEnd + m.delimLen;
        }
        if (!any) {
            if (changed) {
                rebuilt.insert(rebuilt.end(), parent->children.begin() + begin,
                               parent->children.begin() + i);
            }
            continue;
        }
        run.append(cursor, text.size(), parent, rebuilt);
    }
    if (changed) parent->children = std::move(rebuilt);
}

// Once the extension pass is done, each escaped sign's stand-in is the
// sign again, for the passes after it and the page
static void restoreEscapedSigns(const ElementPtr& elem) {
    if (elem->type == ElementType::Text) {
        for (char& c : elem->text) {
            if (c == '\x02') c = '~';
            else if (c == '\x03') c = '=';
            else if (c == '\x04') c = '^';
        }
    }
    for (const auto& child : elem->children) restoreEscapedSigns(child);
}

// Obsidian [[wiki links]]: [[Target]] and [[Target|shown text]] become
// Link elements with a wiki: scheme URL; the click handler resolves the
// target against the current file's folder. Runs after the extension
// splitter, skipping code the same way. The shown text may hold inline
// HTML spans; the target is plain text.
static void splitWikiLinks(const ElementPtr& parent) {
    if (parent->type == ElementType::Code ||
        parent->type == ElementType::CodeBlock ||
        parent->type == ElementType::MermaidDiagram ||
        parent->type == ElementType::Link) {
        return;
    }

    auto inRun = [](ElementType type) { return type == ElementType::Text || isInlineHtmlSpan(type); };
    std::vector<ElementPtr> rebuilt;
    bool changed = false;
    auto ensureRebuilt = [&](size_t upto) {
        if (!changed) {
            changed = true;
            rebuilt.reserve(parent->children.size());
            rebuilt.insert(rebuilt.end(), parent->children.begin(), parent->children.begin() + upto);
        }
    };
    for (size_t i = 0; i < parent->children.size();) {
        const auto& child = parent->children[i];
        if (!inRun(child->type)) {
            splitWikiLinks(child);
            if (changed) rebuilt.push_back(child);
            ++i;
            continue;
        }
        size_t begin = i;
        bool hasBracket = false;
        while (i < parent->children.size() && inRun(parent->children[i]->type)) {
            const auto& part = parent->children[i];
            if (part->type != ElementType::Text) splitWikiLinks(part);
            else if (!hasBracket && part->text.find('[') != std::string::npos) hasBracket = true;
            ++i;
        }
        if ((i == begin + 1 && child->type != ElementType::Text) || !hasBracket) {
            if (changed) {
                rebuilt.insert(rebuilt.end(), parent->children.begin() + begin, parent->children.begin() + i);
            }
            continue;
        }

        SiblingRun run(parent, begin, i);
        const std::string& text = run.text();
        size_t cursor = 0;  // end of the text handed out so far
        size_t from = 0;    // where the next [[ is looked for
        bool any = false;
        while (true) {
            size_t open = text.find("[[", from);
            if (open == std::string::npos) break;
            size_t close = text.find("]]", open + 2);
            if (close == std::string::npos) break;
            std::string inner = text.substr(open + 2, close - open - 2);
            if (inner.empty() || inner.find('\n') != std::string::npos) {
                from = open + 2;
                continue;
            }
            size_t pipe = inner.find('|');
            std::string target = pipe == std::string::npos ? inner : inner.substr(0, pipe);
            size_t shownStart = pipe == std::string::npos ? open + 2 : open + 2 + pipe + 1;
            if (target.empty() || shownStart >= close ||
                target.find('\x01') != std::string::npos) {
                from = open + 2;
                continue;
            }
            if (!any) {
                any = true;
                ensureRebuilt(begin);
            }
            run.append(cursor, open, parent, rebuilt);
            auto link = std::make_shared<Element>(ElementType::Link);
            link->parent = parent.get();
            link->url = "wiki:" + target;
            // The brackets, the target and its pipe are left out
            run.append(shownStart, close, link, link->children);
            rebuilt.push_back(std::move(link));
            cursor = from = close + 2;
        }
        if (!any) {
            if (changed) {
                rebuilt.insert(rebuilt.end(), parent->children.begin() + begin,
                               parent->children.begin() + i);
            }
            continue;
        }
        run.append(cursor, text.size(), parent, rebuilt);
    }
    if (changed) parent->children = std::move(rebuilt);
}

// Citations and cross-references (Scholar, docs/specs/scholar.md): where the
// finder parseDocument hands over says a run of text cites, those bytes
// become a Citation or CrossReference holding the Markdown as written;
// scholar.cpp gives it what it reads as. Runs after the wiki links, so
// [[a@b]] stays a link, and before file references and emoji shortcodes,
// which would take @tbl:x.csv or :100: apart.
static void splitCitations(const ElementPtr& parent, const CitationFinder& find, uint32_t& rootFlags) {
    switch (parent->type) {
        case ElementType::Code:
        case ElementType::CodeBlock:
        case ElementType::MermaidDiagram:
        case ElementType::Link:
        case ElementType::Image:
        case ElementType::MathInline:
        case ElementType::MathDisplay:
        case ElementType::HtmlBlock:
            return;
        default:
            break;
    }
    auto inRun = [](ElementType type) {
        return type == ElementType::Text || type == ElementType::SoftBreak || isInlineHtmlSpan(type);
    };
    std::vector<ElementPtr> rebuilt;
    bool changed = false;
    auto ensureRebuilt = [&](size_t upto) {
        if (!changed) {
            changed = true;
            rebuilt.reserve(parent->children.size());
            rebuilt.insert(rebuilt.end(), parent->children.begin(), parent->children.begin() + upto);
        }
    };
    for (size_t i = 0; i < parent->children.size();) {
        const auto& child = parent->children[i];
        if (!inRun(child->type)) {
            splitCitations(child, find, rootFlags);
            if (changed) rebuilt.push_back(child);
            ++i;
            continue;
        }
        size_t begin = i;
        bool hasAt = false;
        while (i < parent->children.size() && inRun(parent->children[i]->type)) {
            const auto& part = parent->children[i];
            if (part->type == ElementType::Text) {
                if (!hasAt && part->text.find('@') != std::string::npos) hasAt = true;
            } else if (part->type != ElementType::SoftBreak) {
                splitCitations(part, find, rootFlags);
            }
            ++i;
        }
        if (!hasAt) {
            if (changed) {
                rebuilt.insert(rebuilt.end(), parent->children.begin() + begin, parent->children.begin() + i);
            }
            continue;
        }
        SiblingRun run(parent, begin, i, true);
        const std::string& text = run.text();
        std::vector<CitationSpan> spans = find(text);
        size_t cursor = 0;
        bool any = false;
        for (const auto& span : spans) {
            if (span.begin < cursor || span.end <= span.begin || span.end > text.size()) continue;
            std::string written = text.substr(span.begin, span.end - span.begin);
            if (written.find('\x01') != std::string::npos) continue;  // spans an element: not ours
            if (!any) {
                any = true;
                ensureRebuilt(begin);
            }
            run.append(cursor, span.begin, parent, rebuilt);
            auto cite = std::make_shared<Element>(span.crossReference ? ElementType::CrossReference
                                                                       : ElementType::Citation);
            rootFlags |= span.crossReference ? DocFlagCrossRef : DocFlagCitation;
            cite->parent = parent.get();
            cite->text = written;
            cite->children.push_back(makeTextElement(written, cite.get()));
            // The parts it spans go with it: their bytes are in its text
            std::vector<ElementPtr> spanned;
            run.append(span.begin, span.end, cite, spanned);
            rebuilt.push_back(std::move(cite));
            cursor = span.end;
        }
        if (!any) {
            if (changed) {
                rebuilt.insert(rebuilt.end(), parent->children.begin() + begin, parent->children.begin() + i);
            }
            continue;
        }
        run.append(cursor, text.size(), parent, rebuilt);
    }
    if (changed) parent->children = std::move(rebuilt);
}

// Plain-text references to local Markdown files ("docs/auth.md",
// "./setup.md") become fileref: Link elements; layout resolves the target
// against the current file's folder and badges it live or broken (#127).
// Agent-written notes drop these in constantly without wrapping them as
// links. Runs after the wiki pass, skipping code the same way.

static bool isFileRefChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' ||
           c == '-' || c == '.' || c == '/' || c == '\\' || c == '~' ||
           c == ':';
}

// The extension ends at `end` (exclusive): the next character must not
// extend the file name (".mdx", "setup.md.bak" are different files; a
// sentence-ending ".md." is fine)
static bool fileRefBoundary(const std::string& text, size_t end) {
    if (end >= text.size()) return true;
    char next = text[end];
    if (std::isalnum(static_cast<unsigned char>(next)) || next == '_' ||
        next == '-') {
        return false;
    }
    if (next == '.' && end + 1 < text.size() &&
        std::isalnum(static_cast<unsigned char>(text[end + 1]))) {
        return false;
    }
    return true;
}

// Token shape check: a plausible local path, not a URL, not UNC (a dead
// server would stall the existence check), drive colon only as "C:"
static bool isFileRefToken(const std::string& token, size_t extLength) {
    if (token.size() <= extLength) return false;  // bare ".md"
    if (token.find("://") != std::string::npos) return false;
    if (token.rfind("//", 0) == 0 || token.rfind("\\\\", 0) == 0) {
        return false;
    }
    char beforeExt = token[token.size() - extLength - 1];
    if (beforeExt == '/' || beforeExt == '\\') return false;  // "docs/.md"
    for (size_t i = 0; i < token.size(); i++) {
        if (token[i] == ':' &&
            !(i == 1 && std::isalpha(static_cast<unsigned char>(token[0])))) {
            return false;
        }
    }
    return true;
}

// GitHub-style :shortcode: emoji. Names are the common GitHub set; the
// replacements are UTF-8 byte sequences (DirectWrite's emoji fallback
// renders them in color).
struct EmojiEntry {
    const char* name;
    const char* utf8;
};
static const EmojiEntry kEmoji[] = {
    {"+1", "\xF0\x9F\x91\x8D"}, {"-1", "\xF0\x9F\x91\x8E"},
    {"100", "\xF0\x9F\x92\xAF"}, {"airplane", "\xE2\x9C\x88\xEF\xB8\x8F"},
    {"alarm_clock", "\xE2\x8F\xB0"}, {"alien", "\xF0\x9F\x91\xBD"},
    {"anchor", "\xE2\x9A\x93"}, {"angry", "\xF0\x9F\x98\xA0"},
    {"arrow_down", "\xE2\xAC\x87\xEF\xB8\x8F"},
    {"arrow_left", "\xE2\xAC\x85\xEF\xB8\x8F"},
    {"arrow_right", "\xE2\x9E\xA1\xEF\xB8\x8F"},
    {"arrow_up", "\xE2\xAC\x86\xEF\xB8\x8F"},
    {"art", "\xF0\x9F\x8E\xA8"}, {"balloon", "\xF0\x9F\x8E\x88"},
    {"bar_chart", "\xF0\x9F\x93\x8A"}, {"battery", "\xF0\x9F\x94\x8B"},
    {"bear", "\xF0\x9F\x90\xBB"}, {"bee", "\xF0\x9F\x90\x9D"},
    {"beer", "\xF0\x9F\x8D\xBA"}, {"bell", "\xF0\x9F\x94\x94"},
    {"bike", "\xF0\x9F\x9A\xB2"}, {"birthday", "\xF0\x9F\x8E\x82"},
    {"blossom", "\xF0\x9F\x8C\xBC"}, {"blue_circle", "\xF0\x9F\x94\xB5"},
    {"bomb", "\xF0\x9F\x92\xA3"}, {"book", "\xF0\x9F\x93\x96"},
    {"bookmark", "\xF0\x9F\x94\x96"}, {"books", "\xF0\x9F\x93\x9A"},
    {"boom", "\xF0\x9F\x92\xA5"}, {"brain", "\xF0\x9F\xA7\xA0"},
    {"bug", "\xF0\x9F\x90\x9B"}, {"bulb", "\xF0\x9F\x92\xA1"},
    {"bus", "\xF0\x9F\x9A\x8C"}, {"butterfly", "\xF0\x9F\xA6\x8B"},
    {"cake", "\xF0\x9F\x8D\xB0"}, {"calendar", "\xF0\x9F\x93\x85"},
    {"camera", "\xF0\x9F\x93\xB7"}, {"candle", "\xF0\x9F\x95\xAF\xEF\xB8\x8F"},
    {"car", "\xF0\x9F\x9A\x97"}, {"cat", "\xF0\x9F\x90\xB1"},
    {"cd", "\xF0\x9F\x92\xBF"},
    {"chart_with_downwards_trend", "\xF0\x9F\x93\x89"},
    {"chart_with_upwards_trend", "\xF0\x9F\x93\x88"},
    {"checkered_flag", "\xF0\x9F\x8F\x81"},
    {"clap", "\xF0\x9F\x91\x8F"}, {"clapper", "\xF0\x9F\x8E\xAC"},
    {"clipboard", "\xF0\x9F\x93\x8B"},
    {"cloud", "\xE2\x98\x81\xEF\xB8\x8F"},
    {"clown_face", "\xF0\x9F\xA4\xA1"}, {"coffee", "\xE2\x98\x95"},
    {"comet", "\xE2\x98\x84\xEF\xB8\x8F"},
    {"computer", "\xF0\x9F\x92\xBB"},
    {"construction", "\xF0\x9F\x9A\xA7"},
    {"crescent_moon", "\xF0\x9F\x8C\x99"},
    {"crossed_fingers", "\xF0\x9F\xA4\x9E"}, {"crown", "\xF0\x9F\x91\x91"},
    {"cry", "\xF0\x9F\x98\xA2"}, {"dart", "\xF0\x9F\x8E\xAF"},
    {"date", "\xF0\x9F\x93\x85"}, {"deciduous_tree", "\xF0\x9F\x8C\xB3"},
    {"desktop_computer", "\xF0\x9F\x96\xA5\xEF\xB8\x8F"},
    {"dog", "\xF0\x9F\x90\xB6"}, {"dollar", "\xF0\x9F\x92\xB5"},
    {"electric_plug", "\xF0\x9F\x94\x8C"},
    {"email", "\xE2\x9C\x89\xEF\xB8\x8F"},
    {"envelope", "\xE2\x9C\x89\xEF\xB8\x8F"},
    {"evergreen_tree", "\xF0\x9F\x8C\xB2"},
    {"exclamation", "\xE2\x9D\x97"}, {"eyes", "\xF0\x9F\x91\x80"},
    {"factory", "\xF0\x9F\x8F\xAD"}, {"file_folder", "\xF0\x9F\x93\x81"},
    {"fire", "\xF0\x9F\x94\xA5"}, {"flashlight", "\xF0\x9F\x94\xA6"},
    {"floppy_disk", "\xF0\x9F\x92\xBE"},
    {"four_leaf_clover", "\xF0\x9F\x8D\x80"},
    {"fox_face", "\xF0\x9F\xA6\x8A"}, {"game_die", "\xF0\x9F\x8E\xB2"},
    {"gear", "\xE2\x9A\x99\xEF\xB8\x8F"}, {"gem", "\xF0\x9F\x92\x8E"},
    {"ghost", "\xF0\x9F\x91\xBB"}, {"gift", "\xF0\x9F\x8E\x81"},
    {"globe_with_meridians", "\xF0\x9F\x8C\x90"},
    {"green_circle", "\xF0\x9F\x9F\xA2"}, {"grin", "\xF0\x9F\x98\x81"},
    {"guitar", "\xF0\x9F\x8E\xB8"}, {"hammer", "\xF0\x9F\x94\xA8"},
    {"handshake", "\xF0\x9F\xA4\x9D"},
    {"heart", "\xE2\x9D\xA4\xEF\xB8\x8F"},
    {"heart_eyes", "\xF0\x9F\x98\x8D"},
    {"heavy_check_mark", "\xE2\x9C\x94\xEF\xB8\x8F"},
    {"heavy_minus_sign", "\xE2\x9E\x96"},
    {"heavy_plus_sign", "\xE2\x9E\x95"},
    {"hospital", "\xF0\x9F\x8F\xA5"}, {"hourglass", "\xE2\x8C\x9B"},
    {"hourglass_flowing_sand", "\xE2\x8F\xB3"},
    {"house", "\xF0\x9F\x8F\xA0"}, {"inbox_tray", "\xF0\x9F\x93\xA5"},
    {"information_source", "\xE2\x84\xB9\xEF\xB8\x8F"},
    {"iphone", "\xF0\x9F\x93\xB1"}, {"jack_o_lantern", "\xF0\x9F\x8E\x83"},
    {"joy", "\xF0\x9F\x98\x82"}, {"key", "\xF0\x9F\x94\x91"},
    {"keyboard", "\xE2\x8C\xA8\xEF\xB8\x8F"},
    {"label", "\xF0\x9F\x8F\xB7\xEF\xB8\x8F"},
    {"leaves", "\xF0\x9F\x8D\x83"}, {"link", "\xF0\x9F\x94\x97"},
    {"lock", "\xF0\x9F\x94\x92"}, {"loud_sound", "\xF0\x9F\x94\x8A"},
    {"loudspeaker", "\xF0\x9F\x93\xA2"}, {"mag", "\xF0\x9F\x94\x8D"},
    {"mega", "\xF0\x9F\x93\xA3"}, {"memo", "\xF0\x9F\x93\x9D"},
    {"microphone", "\xF0\x9F\x8E\xA4"}, {"microscope", "\xF0\x9F\x94\xAC"},
    {"moneybag", "\xF0\x9F\x92\xB0"}, {"movie_camera", "\xF0\x9F\x8E\xA5"},
    {"muscle", "\xF0\x9F\x92\xAA"}, {"musical_note", "\xF0\x9F\x8E\xB5"},
    {"mute", "\xF0\x9F\x94\x87"}, {"neutral_face", "\xF0\x9F\x98\x90"},
    {"new", "\xF0\x9F\x86\x95"}, {"newspaper", "\xF0\x9F\x93\xB0"},
    {"no_entry", "\xE2\x9B\x94"}, {"ok", "\xF0\x9F\x86\x97"},
    {"ok_hand", "\xF0\x9F\x91\x8C"},
    {"open_file_folder", "\xF0\x9F\x93\x82"},
    {"outbox_tray", "\xF0\x9F\x93\xA4"}, {"owl", "\xF0\x9F\xA6\x89"},
    {"package", "\xF0\x9F\x93\xA6"},
    {"page_facing_up", "\xF0\x9F\x93\x84"},
    {"panda_face", "\xF0\x9F\x90\xBC"}, {"paperclip", "\xF0\x9F\x93\x8E"},
    {"pencil2", "\xE2\x9C\x8F\xEF\xB8\x8F"},
    {"penguin", "\xF0\x9F\x90\xA7"}, {"pill", "\xF0\x9F\x92\x8A"},
    {"pizza", "\xF0\x9F\x8D\x95"}, {"point_left", "\xF0\x9F\x91\x88"},
    {"point_right", "\xF0\x9F\x91\x89"}, {"poop", "\xF0\x9F\x92\xA9"},
    {"popcorn", "\xF0\x9F\x8D\xBF"}, {"pray", "\xF0\x9F\x99\x8F"},
    {"pushpin", "\xF0\x9F\x93\x8C"}, {"puzzle_piece", "\xF0\x9F\xA7\xA9"},
    {"question", "\xE2\x9D\x93"}, {"rabbit", "\xF0\x9F\x90\xB0"},
    {"rainbow", "\xF0\x9F\x8C\x88"}, {"raised_hands", "\xF0\x9F\x99\x8C"},
    {"recycle", "\xE2\x99\xBB\xEF\xB8\x8F"},
    {"red_circle", "\xF0\x9F\x94\xB4"}, {"robot", "\xF0\x9F\xA4\x96"},
    {"rocket", "\xF0\x9F\x9A\x80"}, {"roll_eyes", "\xF0\x9F\x99\x84"},
    {"rose", "\xF0\x9F\x8C\xB9"},
    {"rotating_light", "\xF0\x9F\x9A\xA8"},
    {"round_pushpin", "\xF0\x9F\x93\x8D"}, {"runner", "\xF0\x9F\x8F\x83"},
    {"satellite", "\xF0\x9F\x9B\xB0\xEF\xB8\x8F"},
    {"school", "\xF0\x9F\x8F\xAB"}, {"scissors", "\xE2\x9C\x82\xEF\xB8\x8F"},
    {"scream", "\xF0\x9F\x98\xB1"}, {"seedling", "\xF0\x9F\x8C\xB1"},
    {"shield", "\xF0\x9F\x9B\xA1\xEF\xB8\x8F"}, {"ship", "\xF0\x9F\x9A\xA2"},
    {"shrug", "\xF0\x9F\xA4\xB7"}, {"skull", "\xF0\x9F\x92\x80"},
    {"sleeping", "\xF0\x9F\x98\xB4"}, {"smile", "\xF0\x9F\x98\x84"},
    {"smirk", "\xF0\x9F\x98\x8F"}, {"snail", "\xF0\x9F\x90\x8C"},
    {"snowflake", "\xE2\x9D\x84\xEF\xB8\x8F"}, {"sob", "\xF0\x9F\x98\xAD"},
    {"sos", "\xF0\x9F\x86\x98"}, {"sparkles", "\xE2\x9C\xA8"},
    {"speech_balloon", "\xF0\x9F\x92\xAC"}, {"star", "\xE2\xAD\x90"},
    {"star2", "\xF0\x9F\x8C\x9F"}, {"stopwatch", "\xE2\x8F\xB1\xEF\xB8\x8F"},
    {"sunglasses", "\xF0\x9F\x98\x8E"},
    {"sunny", "\xE2\x98\x80\xEF\xB8\x8F"},
    {"sweat_smile", "\xF0\x9F\x98\x85"}, {"tada", "\xF0\x9F\x8E\x89"},
    {"telephone", "\xE2\x98\x8E\xEF\xB8\x8F"},
    {"telescope", "\xF0\x9F\x94\xAD"}, {"thinking", "\xF0\x9F\xA4\x94"},
    {"thought_balloon", "\xF0\x9F\x92\xAD"},
    {"thumbsdown", "\xF0\x9F\x91\x8E"}, {"thumbsup", "\xF0\x9F\x91\x8D"},
    {"top", "\xF0\x9F\x94\x9D"}, {"trophy", "\xF0\x9F\x8F\x86"},
    {"tulip", "\xF0\x9F\x8C\xB7"}, {"turtle", "\xF0\x9F\x90\xA2"},
    {"umbrella", "\xE2\x98\x94"}, {"unicorn", "\xF0\x9F\xA6\x84"},
    {"video_camera", "\xF0\x9F\x93\xB9"},
    {"video_game", "\xF0\x9F\x8E\xAE"},
    {"warning", "\xE2\x9A\xA0\xEF\xB8\x8F"},
    {"wastebasket", "\xF0\x9F\x97\x91\xEF\xB8\x8F"},
    {"wave", "\xF0\x9F\x91\x8B"}, {"whale", "\xF0\x9F\x90\xB3"},
    {"white_check_mark", "\xE2\x9C\x85"},
    {"white_circle", "\xE2\x9A\xAA"}, {"wink", "\xF0\x9F\x98\x89"},
    {"world_map", "\xF0\x9F\x97\xBA\xEF\xB8\x8F"},
    {"wrench", "\xF0\x9F\x94\xA7"}, {"x", "\xE2\x9D\x8C"},
    {"yellow_circle", "\xF0\x9F\x9F\xA1"}, {"zap", "\xE2\x9A\xA1"},
    {"zzz", "\xF0\x9F\x92\xA4"},
};

static const char* emojiFor(const std::string& name) {
    for (const auto& entry : kEmoji) {
        if (name == entry.name) return entry.utf8;
    }
    return nullptr;
}

static bool isEmojiNameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '+' || c == '-';
}

// Replaces :shortcode: with its emoji, in place, in every Text node
// outside code. `replaced` is set when one was
static void splitEmojiShortcodes(const ElementPtr& parent, bool& replaced) {
    if (parent->type == ElementType::Code ||
        parent->type == ElementType::CodeBlock ||
        parent->type == ElementType::MermaidDiagram) {
        return;
    }
    for (auto& child : parent->children) {
        if (child->type != ElementType::Text) {
            splitEmojiShortcodes(child, replaced);
            continue;
        }
        std::string& text = child->text;
        size_t pos = 0;
        while ((pos = text.find(':', pos)) != std::string::npos) {
            size_t end = pos + 1;
            while (end < text.size() && isEmojiNameChar(text[end]) &&
                   end - pos <= 40) {
                end++;
            }
            if (end >= text.size() || text[end] != ':' || end == pos + 1) {
                pos = end;
                continue;
            }
            const char* emoji =
                emojiFor(text.substr(pos + 1, end - pos - 1));
            if (emoji) {
                text.replace(pos, end - pos + 1, emoji);
                pos += strlen(emoji);
                replaced = true;
            } else {
                // The closing colon may open the next shortcode
                pos = end;
            }
        }
    }
}

static void splitFileRefs(const ElementPtr& parent) {
    if (parent->type == ElementType::Code ||
        parent->type == ElementType::CodeBlock ||
        parent->type == ElementType::MermaidDiagram ||
        parent->type == ElementType::Link) {
        return;
    }

    std::vector<ElementPtr> rebuilt;
    bool changed = false;
    auto ensureRebuilt = [&](size_t upto) {
        if (!changed) {
            changed = true;
            rebuilt.reserve(parent->children.size());
            rebuilt.insert(rebuilt.end(), parent->children.begin(), parent->children.begin() + upto);
        }
    };
    for (size_t idx = 0; idx < parent->children.size(); ++idx) {
        const auto& child = parent->children[idx];
        if (child->type != ElementType::Text) {
            splitFileRefs(child);
            if (changed) rebuilt.push_back(child);
            continue;
        }

        const std::string& text = child->text;
        size_t cursor = 0;
        bool any = false;
        size_t scan = 0;
        while (scan < text.size()) {
            size_t dot = text.find('.', scan);
            if (dot == std::string::npos) break;
            // Fast skip: every known file-ref extension begins with an ASCII
            // letter (skips sentence-ending periods, decimals, ellipses).
            if (dot + 2 >= text.size() || !std::isalpha(static_cast<unsigned char>(text[dot + 1]))) {
                scan = dot + 1;
                continue;
            }
            size_t extLength = 0;
            for (const char* extension : kFileRefExtensions) {
                size_t length = strlen(extension);
                if (dot + length <= text.size() &&
                    _strnicmp(text.c_str() + dot, extension, length) == 0 &&
                    fileRefBoundary(text, dot + length)) {
                    extLength = length;
                    break;
                }
            }
            if (extLength == 0) {
                scan = dot + 1;
                continue;
            }
            size_t end = dot + extLength;
            size_t start = dot;
            while (start > 0 && isFileRefChar(text[start - 1])) start--;
            // ':' and '-' cannot open a path
            while (start < dot &&
                   (text[start] == ':' || text[start] == '-')) {
                start++;
            }
            std::string token = text.substr(start, end - start);
            if (start < cursor || !isFileRefToken(token, extLength)) {
                scan = end;
                continue;
            }
            if (!any) {
                any = true;
                ensureRebuilt(idx);
            }
            if (start > cursor) {
                rebuilt.push_back(makeTextElement(
                    text.substr(cursor, start - cursor), parent.get()));
            }
            auto link = std::make_shared<Element>(ElementType::Link);
            link->parent = parent.get();
            link->url = "fileref:" + token;
            link->children.push_back(makeTextElement(token, link.get()));
            rebuilt.push_back(std::move(link));
            cursor = end;
            scan = end;
        }
        if (!any) {
            if (changed) rebuilt.push_back(child);
            continue;
        }
        if (cursor < text.size()) {
            rebuilt.push_back(
                makeTextElement(text.substr(cursor), parent.get()));
        }
    }
    if (changed) parent->children = std::move(rebuilt);
}

} // namespace

// --- pandoc-crossref figures, table captions and equation ids (Scholar,
// docs/specs/scholar.md). Numbers come later, in document order, from the
// front matter's words (scholar.cpp) ---

// A copy of an element and everything under it, owned by `parent`
static ElementPtr cloneElement(const ElementPtr& elem, Element* parent) {
    auto copy = std::make_shared<Element>(*elem);
    copy->parent = parent;
    for (auto& child : copy->children) child = cloneElement(child, copy.get());
    return copy;
}

// Text that is nothing but {#prefix:name ...}, maybe with spaces around:
// the id, else empty. Attributes after the id are pandoc's and ignored
static std::string attributeId(const std::string& text, const char* prefix) {
    size_t begin = text.find_first_not_of(" \t\r\n");
    size_t end = text.find_last_not_of(" \t\r\n");
    if (begin == std::string::npos || text[begin] != '{' || text[end] != '}') return {};
    std::string inner = text.substr(begin + 1, end - begin - 1);
    const std::string head = std::string("#") + prefix + ":";
    if (inner.compare(0, head.size(), head) != 0) return {};
    size_t stop = inner.find_first_of(" \t}", 1);
    std::string id = inner.substr(1, stop == std::string::npos ? std::string::npos : stop - 1);
    return id.size() > head.size() - 1 ? id : std::string();
}

// Drops a trailing {#prefix:name} from the end of the last text child;
// returns the id, else empty
static std::string takeTrailingId(const ElementPtr& block, const char* prefix) {
    for (size_t i = block->children.size(); i-- > 0;) {
        auto& last = block->children[i];
        if (last->type == ElementType::SoftBreak) continue;
        if (last->type != ElementType::Text) return {};
        size_t open = last->text.rfind('{');
        if (open == std::string::npos) return {};
        std::string id = attributeId(last->text.substr(open), prefix);
        if (id.empty()) return {};
        last->text.erase(open);
        while (!last->text.empty() && (last->text.back() == ' ' || last->text.back() == '\t')) last->text.pop_back();
        if (last->text.empty()) block->children.erase(block->children.begin() + i);
        return id;
    }
    return {};
}

// "Table: caption" or ": caption" (pandoc), the marker dropped
static bool takeTableCaption(const ElementPtr& paragraph) {
    if (paragraph->type != ElementType::Paragraph || paragraph->children.empty()) return false;
    auto& first = paragraph->children.front();
    if (first->type != ElementType::Text) return false;
    std::string& text = first->text;
    size_t skip = 0;
    if (text.compare(0, 6, "Table:") == 0) skip = 6;
    else if (text.size() > 2 && text[0] == ':' && text[1] == ' ') skip = 1;
    else return false;
    while (skip < text.size() && text[skip] == ' ') ++skip;
    text.erase(0, skip);
    if (text.empty()) paragraph->children.erase(paragraph->children.begin());
    return true;
}

static bool startsTableCaption(const ElementPtr& block) {
    if (block->type != ElementType::Paragraph || block->children.empty()) return false;
    const auto& first = block->children.front();
    return first->type == ElementType::Text &&
           (first->text.compare(0, 6, "Table:") == 0 ||
            (first->text.size() > 2 && first->text[0] == ':' && first->text[1] == ' '));
}

static ElementPtr makeCaption(const ElementPtr& paragraph, Element* parent) {
    auto caption = std::make_shared<Element>(ElementType::Caption);
    caption->parent = parent;
    caption->sourceOffset = paragraph->sourceOffset;
    caption->children = std::move(paragraph->children);
    for (auto& child : caption->children) child->parent = caption.get();
    return caption;
}

// pandoc's heading attributes, # Methods {#sec:methods .unnumbered}: the id
// goes to title, where a link finds it before the heading's slug, and {-}
// or .unnumbered keep the heading out of the section numbers. Text that is
// not all attributes ({a, b}) stays
static void takeHeadingAttributes(const ElementPtr& heading) {
    if (heading->children.empty() || heading->children.back()->type != ElementType::Text) return;
    std::string& text = heading->children.back()->text;
    size_t end = text.find_last_not_of(" \t");
    if (end == std::string::npos || text[end] != '}') return;
    size_t open = text.rfind('{', end);
    if (open == std::string::npos) return;
    std::string id;
    bool unnumbered = false;
    size_t at = open + 1;
    while (at < end) {
        while (at < end && text[at] == ' ') ++at;
        size_t stop = text.find(' ', at);
        if (stop == std::string::npos || stop > end) stop = end;
        const std::string token = text.substr(at, stop - at);
        at = stop;
        if (token.empty()) continue;
        if (token == "-" || token == ".unnumbered") unnumbered = true;
        else if (token[0] == '#' && token.size() > 1) id = token.substr(1);
        else if (token[0] == '.' && token.size() > 1) continue;
        else if (token.find('=') != std::string::npos && token[0] != '=') continue;
        else return;  // not attributes
    }
    if (id.empty() && !unnumbered) return;
    text.erase(open);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
    if (text.empty()) heading->children.pop_back();
    heading->title = id;
    if (unnumbered) heading->language = "unnumbered";
}

static void attachCaptions(const ElementPtr& parent, uint32_t& rootFlags) {
    switch (parent->type) {
        case ElementType::Document:
        case ElementType::BlockQuote:
        case ElementType::List:
        case ElementType::ListItem:
        case ElementType::Footnotes:
        case ElementType::FootnoteDefinition:
            break;
        default:
            return;
    }
    std::vector<ElementPtr> rebuilt;
    bool changed = false;
    auto& kids = parent->children;
    auto ensureRebuilt = [&](size_t upto) {
        if (!changed) {
            changed = true;
            rebuilt.reserve(kids.size());
            rebuilt.insert(rebuilt.end(), kids.begin(), kids.begin() + upto);
        }
    };
    const bool checkMath = (rootFlags & (DocFlagMathDisplay | DocFlagHtmlBlock)) != 0;
    const bool checkImage = (rootFlags & (DocFlagImage | DocFlagHtmlBlock)) != 0;
    const bool checkTable = (rootFlags & (DocFlagTable | DocFlagHtmlBlock)) != 0;
    for (size_t i = 0; i < kids.size(); ++i) {
        const ElementPtr& child = kids[i];
        attachCaptions(child, rootFlags);
        if (child->type == ElementType::Heading) takeHeadingAttributes(child);
        // $$...$$ {#eq:id}: the id names the equation
        if (checkMath && child->type == ElementType::Paragraph && child->children.size() > 1) {
            for (size_t k = 0; k + 1 < child->children.size(); ++k) {
                if (child->children[k]->type != ElementType::MathDisplay) continue;
                size_t next = k + 1;
                while (next < child->children.size() && child->children[next]->type == ElementType::SoftBreak) ++next;
                if (next >= child->children.size() || child->children[next]->type != ElementType::Text) continue;
                std::string id = attributeId(child->children[next]->text, "eq");
                if (id.empty()) continue;
                child->children[k]->title = id;
                child->children.erase(child->children.begin() + k + 1, child->children.begin() + next + 1);
            }
        }
        // ![caption](image){#fig:id}, alone in its paragraph
        if (checkImage && child->type == ElementType::Paragraph && child->children.size() >= 2) {
            bool hasImg = false;
            for (const auto& part : child->children) {
                if (part->type == ElementType::Image) { hasImg = true; break; }
            }
            if (hasImg) {
                std::vector<ElementPtr> parts;
                for (const auto& part : child->children) {
                    if (part->type == ElementType::SoftBreak) continue;
                    if (part->type == ElementType::Text && part->text.find_first_not_of(" \t") == std::string::npos) continue;
                    parts.push_back(part);
                }
                std::string id = parts.size() == 2 && parts[0]->type == ElementType::Image &&
                                         parts[1]->type == ElementType::Text
                                     ? attributeId(parts[1]->text, "fig")
                                     : std::string();
                if (!id.empty()) {
                    ensureRebuilt(i);
                    auto figure = std::make_shared<Element>(ElementType::Figure);
                    figure->parent = parent.get();
                    figure->language = "fig";
                    figure->title = id;
                    figure->sourceOffset = child->sourceOffset;
                    child->children = {parts[0]};
                    child->parent = figure.get();
                    auto caption = std::make_shared<Element>(ElementType::Caption);
                    caption->parent = figure.get();
                    for (const auto& alt : parts[0]->children) caption->children.push_back(cloneElement(alt, caption.get()));
                    figure->children = {child, caption};
                    rebuilt.push_back(figure);
                    rootFlags |= DocFlagFigure;
                    continue;
                }
            }
        }
        // A table with a caption paragraph right before or after it
        if (checkTable) {
            const bool captionFirst = startsTableCaption(child) && i + 1 < kids.size() &&
                                      kids[i + 1]->type == ElementType::Table;
            const bool captionAfter = child->type == ElementType::Table && i + 1 < kids.size() &&
                                      startsTableCaption(kids[i + 1]);
            if (captionFirst || captionAfter) {
                ensureRebuilt(i);
                const ElementPtr& paragraph = captionFirst ? child : kids[i + 1];
                const ElementPtr& table = captionFirst ? kids[i + 1] : child;
                auto figure = std::make_shared<Element>(ElementType::Figure);
                figure->parent = parent.get();
                figure->language = "tbl";
                takeTableCaption(paragraph);
                figure->title = takeTrailingId(paragraph, "tbl");
                auto caption = makeCaption(paragraph, figure.get());
                table->parent = figure.get();
                if (captionFirst) figure->children = {caption, table};
                else figure->children = {table, caption};
                figure->sourceOffset = captionFirst ? paragraph->sourceOffset : table->sourceOffset;
                rebuilt.push_back(figure);
                rootFlags |= DocFlagFigure;
                ++i;
                continue;
            }
        }
        if (changed) rebuilt.push_back(child);
    }
    if (changed) parent->children = std::move(rebuilt);
}

MarkdownParser::MarkdownParser() = default;
MarkdownParser::~MarkdownParser() = default;

// Fast single-pass byte probe over raw markdown so post-parse AST walks skip
// completely when their trigger characters never appear in the document.
struct RawSyntaxHints {
    bool hasInlineExt = false;  // '~', '=', '^'
    bool hasWiki = false;       // "[["
    bool hasAt = false;         // '@'
    bool hasDotAlpha = false;   // '.' followed by ASCII letter (potential file ref)
    bool hasColon = false;      // ':'
    // An emoji or a sign the system's fonts are likely to draw in colour
    // (DocFlagColorGlyph): U+1F000 and up, U+2300 to U+23FF, U+2600 to
    // U+27BF, U+2B00 to U+2B7F, the emoji variation selector, a numbered
    // character reference, an alert's [!NAME]. (A :shortcode: is one once
    // it is replaced; the parse sets the flag for it then.)
    bool mayHoldColor = false;
};

static RawSyntaxHints scanRawSyntaxHints(const std::string& markdown) {
    RawSyntaxHints h;
    const char* p = markdown.data();
    const size_t n = markdown.size();
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(p[i]);
        switch (c) {
            case '~':
            case '=':
            case '^':
                h.hasInlineExt = true;
                break;
            case '[':
                // "[[", and the two that read as it once md4c is through:
                // an escaped second bracket and a tag that leaves no element
                if (i + 1 < n && (p[i + 1] == '[' || p[i + 1] == '\\' || p[i + 1] == '<')) h.hasWiki = true;
                // > [!TIP]: an alert has a sign before its title
                if (i + 2 < n && p[i + 1] == '!' && std::isalpha(static_cast<unsigned char>(p[i + 2]))) h.mayHoldColor = true;
                break;
            case '@':
                h.hasAt = true;
                break;
            case '.':
                if (i + 2 < n && (std::isalpha(static_cast<unsigned char>(p[i + 1])) || p[i + 1] == '<')) h.hasDotAlpha = true;
                break;
            case '&':
                // A numbered character reference can be any of the signs
                // above once an HTML block's text is decoded
                if (i + 1 < n && p[i + 1] == '#') {
                    h.hasInlineExt = h.hasWiki = h.hasAt = h.hasDotAlpha = h.hasColon = true;
                    h.mayHoldColor = true;
                }
                break;
            case ':':
                h.hasColon = true;
                break;
            case 0xF0:
                // U+1F000 to U+1FFFF: emoji and their kin
                if (i + 1 < n && static_cast<unsigned char>(p[i + 1]) == 0x9F) h.mayHoldColor = true;
                break;
            case 0xE2: {
                // U+2300 to U+23FF (watch, hourglass, play and stop), U+2600
                // to U+27BF (signs and dingbats), U+2B00 to U+2B7F (stars,
                // arrows): fonts draw many of these in colour
                const unsigned char next = i + 1 < n ? static_cast<unsigned char>(p[i + 1]) : 0;
                if ((next >= 0x8C && next <= 0x8F) || (next >= 0x98 && next <= 0x9E) || next == 0xAC || next == 0xAD) {
                    h.mayHoldColor = true;
                }
                break;
            }
            case 0xEF:
                // U+FE0F: asks for the emoji form of the character before it
                if (i + 2 < n && static_cast<unsigned char>(p[i + 1]) == 0xB8 &&
                    static_cast<unsigned char>(p[i + 2]) == 0x8F) {
                    h.mayHoldColor = true;
                }
                break;
            default:
                break;
        }
    }
    return h;
}

static ParseResult parseCore(const std::string& markdown, FootnoteData* notes,
                             const CitationFinder& citations, bool relaxedEmphasis) {
    ParseResult result;

    auto startTime = std::chrono::high_resolution_clock::now();

    ParserContext ctx;
    ctx.inputStart = markdown.c_str();
    ctx.inputLength = markdown.size();
    ctx.notes = notes;
    ctx.root->docFlags = DocFlagTracked;

    MD_PARSER parser = {
        0, // abi_version
        static_cast<unsigned>(
            (relaxedEmphasis ? MD_FLAG_TINTA_RELAXED_EMPHASIS : 0) |
            MD_FLAG_TABLES |
            // Strikethrough is handled in the extension post-pass: md4c's
            // implementation also consumes single ~tilde~ pairs, which we
            // need for ~subscript~
            MD_FLAG_PERMISSIVEAUTOLINKS |
            MD_FLAG_PERMISSIVEURLAUTOLINKS |
            MD_FLAG_TASKLISTS |
            // Real-world notes (especially AI-chat exports) indent list
            // continuations far enough that CommonMark turns them into code
            // blocks — literal ** markers, no wrapping (#24). Fenced ```
            // blocks are unaffected and remain the way to write code.
            MD_FLAG_NOINDENTEDCODEBLOCKS |
            MD_FLAG_LATEXMATHSPANS
        ),
        enterBlockCallback,
        leaveBlockCallback,
        enterSpanCallback,
        leaveSpanCallback,
        textCallback,
        nullptr, // debug_log
        nullptr  // syntax
    };

    int ret = md_parse(markdown.c_str(), static_cast<MD_SIZE>(markdown.size()), &parser, &ctx);

    auto endTime = std::chrono::high_resolution_clock::now();
    result.parseTimeUs = std::chrono::duration_cast<std::chrono::microseconds>(endTime - startTime).count();

    if (ret != 0) {
        result.success = false;
        result.error = "Failed to parse markdown";
        return result;
    }

    ctx.flushText();
    const RawSyntaxHints hints = scanRawSyntaxHints(markdown);
    if (hints.mayHoldColor) ctx.root->docFlags |= DocFlagColorGlyph;
    if (hints.hasInlineExt || ctx.escapedSigns) splitInlineExtensions(ctx.root);
    if (ctx.escapedSigns) restoreEscapedSigns(ctx.root);
    if (hints.hasWiki) splitWikiLinks(ctx.root);
    if (citations && hints.hasAt) splitCitations(ctx.root, citations, ctx.root->docFlags);
    if (hints.hasDotAlpha) splitFileRefs(ctx.root);
    if (hints.hasColon) {
        // A shortcode that became an emoji is a glyph in colour as much as
        // one written out; one inside code stays the text it is
        bool replaced = false;
        splitEmojiShortcodes(ctx.root, replaced);
        if (replaced) ctx.root->docFlags |= DocFlagColorGlyph;
    }
    if (ctx.root->docFlags & (DocFlagBlockQuote | DocFlagHtmlBlock)) detectGitHubAlerts(ctx.root);
    if (ctx.root->docFlags & (DocFlagHeading | DocFlagTable | DocFlagImage | DocFlagMathDisplay | DocFlagHtmlBlock)) {
        attachCaptions(ctx.root, ctx.root->docFlags);
    }
    result.root = ctx.root;
    result.success = true;
    return result;
}

ParseResult MarkdownParser::parse(const std::string& markdown) {
    // Fast path: when no "[^" sequence appears anywhere in the document, skip
    // copying the full source string and per-line footnote scanning completely.
    if (markdown.find("[^") == std::string::npos) {
        return parseCore(markdown, nullptr, m_citations, m_relaxedEmphasis);
    }
    auto notes = extractFootnotes(markdown);
    auto result = parseCore(notes.source, &notes, m_citations, m_relaxedEmphasis);
    if (result.success) appendFootnotes(result.root, notes, [&](const std::string& body) {
        auto sub = parseCore(body, nullptr, m_citations, m_relaxedEmphasis); // Nested footnote references stay literal.
        if (sub.success && sub.root && result.root) result.root->docFlags |= sub.root->docFlags;
        return sub;
    });
    return result;
}

ParseResult MarkdownParser::parseFile(const std::string& path) {
    ParseResult result;

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        result.success = false;
        result.error = "Failed to open file: " + path;
        return result;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();

    return parse(buffer.str());
}

// Utility functions
std::string elementTypeToString(ElementType type) {
    switch (type) {
        case ElementType::Document: return "Document";
        case ElementType::Paragraph: return "Paragraph";
        case ElementType::Heading: return "Heading";
        case ElementType::CodeBlock: return "CodeBlock";
        case ElementType::MermaidDiagram: return "MermaidDiagram";
        case ElementType::Highlight: return "Highlight";
        case ElementType::Strikethrough: return "Strikethrough";
        case ElementType::Underline: return "Underline";
        case ElementType::Superscript: return "Superscript";
        case ElementType::Subscript: return "Subscript";
        case ElementType::BlockQuote: return "BlockQuote";
        case ElementType::List: return "List";
        case ElementType::ListItem: return "ListItem";
        case ElementType::HorizontalRule: return "HorizontalRule";
        case ElementType::Table: return "Table";
        case ElementType::TableRow: return "TableRow";
        case ElementType::TableCell: return "TableCell";
        case ElementType::HtmlBlock: return "HtmlBlock";
        case ElementType::Text: return "Text";
        case ElementType::Code: return "Code";
        case ElementType::Emphasis: return "Emphasis";
        case ElementType::Strong: return "Strong";
        case ElementType::Link: return "Link";
        case ElementType::Image: return "Image";
        case ElementType::SoftBreak: return "SoftBreak";
        case ElementType::HardBreak: return "HardBreak";
        case ElementType::Ruby: return "Ruby";
        case ElementType::RubyText: return "RubyText";
        case ElementType::Anchor: return "Anchor";
        default: return "Unknown";
    }
}

void debugPrintElement(const ElementPtr& elem, int indent) {
    if (!elem) return;

    std::string pad(indent * 2, ' ');
    printf("%s%s", pad.c_str(), elementTypeToString(elem->type).c_str());

    if (!elem->text.empty()) {
        printf(": \"%s\"", elem->text.c_str());
    }
    if (elem->level > 0) {
        printf(" (level=%d)", elem->level);
    }
    if (!elem->url.empty()) {
        printf(" [url=%s]", elem->url.c_str());
    }
    printf("\n");

    for (const auto& child : elem->children) {
        debugPrintElement(child, indent + 1);
    }
}

// Simple HTML tag parser
struct HtmlTag {
    std::string name;
    bool isClosing = false;
    bool isSelfClosing = false;
    std::string href;
    std::string title;
    std::string id;
};

static std::string toLower(const std::string& s) {
    std::string result = s;
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

static std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\n\r");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\n\r");
    return s.substr(start, end - start + 1);
}

static std::string extractAttribute(const std::string& tag, const std::string& attr) {
    // Cache compiled regexes - regex compilation is very expensive
    static std::unordered_map<std::string, std::regex> regexCache;
    auto it = regexCache.find(attr);
    if (it == regexCache.end()) {
        std::string pattern = attr + "\\s*=\\s*[\"']([^\"']*)[\"']";
        it = regexCache.emplace(attr, std::regex(pattern, std::regex::icase)).first;
    }
    std::smatch match;
    if (std::regex_search(tag, match, it->second) && match.size() > 1) {
        return match[1].str();
    }
    return "";
}

static HtmlTag parseTag(const std::string& tagStr) {
    HtmlTag tag;

    // Check if closing tag
    size_t start = 1;
    if (tagStr.length() > 1 && tagStr[1] == '/') {
        tag.isClosing = true;
        start = 2;
    }

    // Extract tag name
    size_t end = tagStr.find_first_of(" \t\n\r/>", start);
    if (end == std::string::npos) end = tagStr.length() - 1;
    tag.name = toLower(tagStr.substr(start, end - start));

    // Check for self-closing
    if (tagStr.find("/>") != std::string::npos) {
        tag.isSelfClosing = true;
    }

    // Extract common attributes, of a tag that has any: a table is
    // hundreds of bare <tr> and <td>
    if (tagStr.find('=') != std::string::npos) {
        tag.href = extractAttribute(tagStr, "href");
        tag.title = extractAttribute(tagStr, "title");
        tag.id = extractAttribute(tagStr, "id");
    }

    return tag;
}

// Elements that start on their own line inside an HTML block; text after
// one of them starts fresh, with no space carried over
static bool isHtmlBlockLevel(ElementType type) {
    switch (type) {
        case ElementType::Paragraph: case ElementType::Heading: case ElementType::List:
        case ElementType::ListItem: case ElementType::CodeBlock: case ElementType::BlockQuote:
        case ElementType::HorizontalRule: case ElementType::HardBreak:
        case ElementType::Table: case ElementType::TableRow: case ElementType::TableCell:
        case ElementType::Caption:
            return true;
        default:
            return false;
    }
}

// Whether an element draws any text: an empty anchor, or a link around an
// image the block ignores, only takes a place
static bool hasDrawnText(const Element* elem) {
    if (elem->type == ElementType::Text) return !elem->text.empty();
    for (const auto& child : elem->children) {
        if (hasDrawnText(child.get())) return true;
    }
    return false;
}

// Whether an element's drawn text ends in a space
static bool endsInSpace(const Element* elem) {
    if (elem->type == ElementType::Text) {
        return !elem->text.empty() && isspace((unsigned char)elem->text.back());
    }
    for (auto it = elem->children.rbegin(); it != elem->children.rend(); ++it) {
        if (!hasDrawnText(it->get())) continue;
        return endsInSpace(it->get());
    }
    return false;
}

// What text added at the end of `container` follows on its line: whether
// that is inline content and whether it already ends in a space. An empty
// inline element continues the line of the content before it.
static void precedingInline(const Element* container, const Element* root,
                            bool& afterInline, bool& afterSpace) {
    afterInline = afterSpace = false;
    const Element* child = nullptr;  // look before this child; null: at the end
    for (const Element* e = container; e; child = e, e = e->parent) {
        auto end = e->children.end();
        if (child) {
            end = std::find_if(e->children.begin(), e->children.end(),
                               [&](const ElementPtr& c) { return c.get() == child; });
        }
        for (auto it = std::make_reverse_iterator(end); it != e->children.rend(); ++it) {
            // Inline content without text (an empty anchor, a linked
            // image) only takes a place
            if (!isHtmlBlockLevel((*it)->type) && !hasDrawnText(it->get())) continue;
            afterInline = !isHtmlBlockLevel((*it)->type);
            afterSpace = endsInSpace(it->get());
            return;
        }
        if (e == root || isHtmlBlockLevel(e->type)) return;
    }
}

// Drops the trailing space of an element's last drawn text
static void trimTrailingSpace(Element* elem) {
    for (auto it = elem->children.rbegin(); it != elem->children.rend(); ++it) {
        if (!hasDrawnText(it->get())) continue;
        if ((*it)->type != ElementType::Text) {
            trimTrailingSpace(it->get());
            return;
        }
        std::string& text = (*it)->text;
        while (!text.empty() && isspace((unsigned char)text.back())) text.pop_back();
        if (text.empty()) elem->children.erase(std::next(it).base());
        return;
    }
}

// A wrapper left with nothing in it (<sub> alone on its line, ahead of the
// Markdown it was meant to wrap) would only draw an empty line
static void pruneEmptyWrappers(Element* elem) {
    for (const auto& child : elem->children) pruneEmptyWrappers(child.get());
    auto empty = [](const ElementPtr& child) {
        switch (child->type) {
            case ElementType::Strong: case ElementType::Emphasis: case ElementType::Subscript:
            case ElementType::Superscript: case ElementType::Underline:
            case ElementType::Strikethrough: case ElementType::Highlight:
                return child->children.empty();
            default:
                return false;
        }
    };
    elem->children.erase(std::remove_if(elem->children.begin(), elem->children.end(), empty),
                         elem->children.end());
}

// The tags parseHtmlIntoElements opens an element for. Lists and quotes
// nest as blocks (kMaxBlockNesting), the rest as spans (kMaxNesting).
static bool htmlTagNests(const std::string& name, bool& block) {
    static const char* const kBlocks[] = {"ul", "ol", "li", "blockquote"};
    static const char* const kOthers[] = {
        "p", "h1", "h2", "h3", "h4", "h5", "h6", "pre", "a", "strong", "b", "em", "i", "code",
        "sub", "sup", "ins", "u", "del", "s", "strike", "mark", "ruby", "rt"};
    for (const char* tag : kBlocks)
        if (name == tag) return block = true;
    block = false;
    for (const char* tag : kOthers)
        if (name == tag) return true;
    return false;
}

// Runs of spaces and line breaks read as one space, as in a browser. Kept
// as written, the line breaks of an HTML block made lines its layout never
// counted: they overlapped each other and the block after them (#325).
static void collapseSpace(std::string& text) {
    size_t out = 0;
    bool space = false;
    for (char c : text) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') {
            space = true;
            continue;
        }
        if (space && out > 0) text[out++] = ' ';
        space = false;
        text[out++] = c;
    }
    if (space && out > 0) text[out++] = ' ';
    text.resize(out);
}

// The character references raw HTML and a table of keys are written with:
// any named one (&lt; &emsp; &copy; ...) or a number, as in Markdown text,
// with &nbsp; a no-break space. A name HTML does not have stays as written.
static void decodeEntities(std::string& text) {
    size_t amp = text.find('&');
    if (amp == std::string::npos) return;
    std::string out;
    out.reserve(text.size());
    size_t pos = 0;
    for (; amp != std::string::npos; amp = text.find('&', pos)) {
        out.append(text, pos, amp - pos);
        pos = amp;
        // The longest name HTML has is &CounterClockwiseContourIntegral;
        const size_t end = text.find(';', amp);
        std::string decoded;
        if (end != std::string::npos && end - amp >= 3 && end - amp <= 40) {
            if (text.compare(amp, end + 1 - amp, "&nbsp;") == 0) {
                decoded = "\xC2\xA0";
            } else {
                decodeCharRef(text.data() + amp, end + 1 - amp, decoded);
            }
        }
        if (decoded.empty()) {
            out += '&';
            pos = amp + 1;
        } else {
            out += decoded;
            pos = end + 1;
        }
    }
    out.append(text, pos, std::string::npos);
    text.swap(out);
}

// Tags Tinta draws no box for, whose content still stands on lines of its
// own, as in a browser: with line breaks read as spaces, a <summary> would
// run into the text under it and two <div>s into each other
static bool isPlainBlockTag(const std::string& name) {
    static const char* const kTags[] = {"div",    "details", "summary",    "section", "article", "header", "footer",
                                        "nav",    "aside",   "main",       "figure",  "figcaption", "address", "dl",
                                        "dt",     "dd",      "center",     "fieldset", "form",   "hgroup"};
    for (const char* tag : kTags)
        if (name == tag) return true;
    return false;
}

// A block's edge is a line break (level 1) only where a line follows it:
// at the end of what holds it, or before a block, it would be an empty line
static void pruneBlockEdges(Element* elem) {
    auto& kids = elem->children;
    for (size_t i = 0; i < kids.size();) {
        if (kids[i]->type == ElementType::HardBreak && kids[i]->level == 1) {
            const Element* next = i + 1 < kids.size() ? kids[i + 1].get() : nullptr;
            if (!next || (next->type != ElementType::HardBreak && isHtmlBlockLevel(next->type))) {
                kids.erase(kids.begin() + (ptrdiff_t)i);
                continue;
            }
        }
        i++;
    }
    for (const auto& kid : kids) pruneBlockEdges(kid.get());
}

// A cell or caption ends without the line breaks and the space its last
// block left behind
static void trimCell(Element* cell) {
    for (;;) {
        trimTrailingSpace(cell);
        if (cell->children.empty() || cell->children.back()->type != ElementType::HardBreak) return;
        cell->children.pop_back();
    }
}

// The tables of an HTML block, once it is read (#325): cells trimmed, the
// rows of the <tfoot> after the others wherever they were written, and a
// table with nothing in any cell (<table><tr><td> before a blank line,
// its content in the Markdown after it) taken out rather than drawn as
// an empty box
static void finishHtmlTables(Element* elem) {
    for (size_t i = 0; i < elem->children.size();) {
        Element* child = elem->children[i].get();
        if (child->type != ElementType::Table || child->language != "html") {
            finishHtmlTables(child);
            i++;
            continue;
        }
        bool any = false;
        for (const auto& row : child->children) {
            if (row->type == ElementType::Caption) {
                trimCell(row.get());
                any = any || !row->children.empty();
                continue;
            }
            for (const auto& cell : row->children) {
                trimCell(cell.get());
                any = any || !cell->children.empty();
            }
        }
        if (!any) {
            elem->children.erase(elem->children.begin() + (ptrdiff_t)i);
            continue;
        }
        std::stable_partition(child->children.begin(), child->children.end(), [](const ElementPtr& row) {
            return !(row->type == ElementType::TableRow && row->level == 2);
        });
        for (const auto& row : child->children) row->level = 0;
        i++;
    }
}

// An attribute's value, in quotes or bare (rowspan=2)
static std::string tagAttribute(const std::string& tag, const char* name) {
    const size_t length = strlen(name);
    for (size_t i = 1; i + length < tag.size(); i++) {
        if (!isspace((unsigned char)tag[i - 1])) continue;
        size_t k = 0;
        while (k < length && tolower((unsigned char)tag[i + k]) == name[k]) k++;
        if (k < length) continue;
        size_t p = i + length;
        while (p < tag.size() && isspace((unsigned char)tag[p])) p++;
        if (p >= tag.size() || tag[p] != '=') continue;
        p++;
        while (p < tag.size() && isspace((unsigned char)tag[p])) p++;
        if (p >= tag.size()) break;
        if (tag[p] == '"' || tag[p] == '\'') {
            const size_t end = tag.find(tag[p], p + 1);
            return end == std::string::npos ? std::string() : tag.substr(p + 1, end - p - 1);
        }
        size_t end = p;
        while (end < tag.size() && !isspace((unsigned char)tag[end]) && tag[end] != '>' && tag[end] != '/') end++;
        return tag.substr(p, end - p);
    }
    return {};
}

// The number a colspan or rowspan gives; `none` when it gives none
static int spanAttribute(const std::string& tag, const char* name, int none, int most) {
    const std::string value = trim(tagAttribute(tag, name));
    if (value.empty() || !isdigit((unsigned char)value[0])) return none;
    return (int)std::min<unsigned long>(strtoul(value.c_str(), nullptr, 10), (unsigned long)most);
}

// A cell's alignment, as a pipe table's column gives it: align="right" or
// a style with text-align
static int cellAlignment(const std::string& tag) {
    std::string value = toLower(trim(tagAttribute(tag, "align")));
    if (value.empty()) {
        const std::string style = toLower(tagAttribute(tag, "style"));
        const size_t at = style.find("text-align");
        if (at != std::string::npos) {
            const size_t colon = style.find(':', at);
            if (colon != std::string::npos) {
                value = trim(style.substr(colon + 1, style.find(';', colon) - colon - 1));
            }
        }
    }
    return value == "left" ? 1 : value == "center" ? 2 : value == "right" ? 3 : 0;
}

void parseHtmlIntoElements(const std::string& html, Element* parent) {
    if (!parent) return;

    std::stack<Element*> elementStack;
    elementStack.push(parent);
    // Every element opens on the top of the stack, so the stack tells the
    // open element's depth in the document
    const size_t baseDepth = treeDepth(parent);
    auto openDepth = [&] { return baseDepth + elementStack.size() - 1; };
    // Opening tags too deep to nest, per name: their close tags close nothing
    std::unordered_map<std::string, size_t> flattened;

    size_t pos = 0;
    std::string textBuffer;

    // Text between tags. Block tags trim it; beside an inline tag (<b>,
    // <sub>, <a>...) a space stays one space, as in a browser, where
    // trimming glued "a <ins>b</ins> c" into "abc" (#263)
    auto flushText = [&](bool inlineTag = false) {
        if (textBuffer.empty() || elementStack.empty()) {
            textBuffer.clear();
            return;
        }
        Element* top = elementStack.top();
        bool lead = isspace((unsigned char)textBuffer.front()) != 0;
        bool tail = isspace((unsigned char)textBuffer.back()) != 0;
        std::string text = trim(textBuffer);
        textBuffer.clear();
        bool inPre = false;
        for (Element* e = top; e && e != parent && !inPre; e = e->parent) inPre = e->type == ElementType::CodeBlock;
        if (!inPre) collapseSpace(text);
        decodeEntities(text);
        if (top->type == ElementType::Table || top->type == ElementType::TableRow) {
            // Text between a table's cells is no cell's: it goes above the
            // table, where a browser moves it
            if (text.empty()) return;
            Element* table = top->type == ElementType::Table ? top : top->parent;
            Element* around = table->parent;
            auto textElem = std::make_shared<Element>(ElementType::Text);
            textElem->text = text;
            textElem->parent = around;
            around->children.insert(std::find_if(around->children.begin(), around->children.end(),
                                                 [&](const ElementPtr& c) { return c.get() == table; }),
                                    textElem);
            return;
        }
        // What the text follows on its line: inline content (a space before
        // the text stays) that may already end in a space (it is not doubled)
        bool afterInline = false, afterSpace = false;
        precedingInline(top, parent, afterInline, afterSpace);
        if (text.empty()) {
            if (!(inlineTag && afterInline) || afterSpace) return;
            text = " ";  // the space between two inline elements
        } else {
            if (lead && afterInline && !afterSpace) text.insert(0, 1, ' ');
            if (tail && inlineTag) text += ' ';
        }
        auto textElem = std::make_shared<Element>(ElementType::Text);
        textElem->text = text;
        textElem->parent = top;
        top->children.push_back(textElem);
    };

    // A close tag closes the nearest open element of its kind and whatever
    // was left open inside it. One with nothing to close is ignored rather
    // than ending whichever element happens to be open.
    auto closeElement = [&](ElementType type, bool inlineTag, ElementType alsoType) {
        size_t depth = 0;
        for (Element* e = elementStack.top(); e && e != parent; e = e->parent, depth++) {
            if (e->type != type && e->type != alsoType) continue;
            flushText(inlineTag);
            for (size_t i = 0; i <= depth && elementStack.size() > 1; i++) elementStack.pop();
            // A block ends without the space kept before an inline tag
            // (<h2>Title <a><img></a></h2>), which would reach its slug
            if (isHtmlBlockLevel(e->type)) trimTrailingSpace(e);
            return;
        }
    };

    // Tables (#325). A table's rows and cells end where the next one
    // starts, as HTML lets them be written. A cell takes inline content
    // only, as a pipe table's does: a block inside it starts a line of its
    // own, a list's items are marked lines and a table is read as lines.
    int flatTables = 0;          // open tables read as lines: inside a cell, or too deep
    int tableSection = 0;        // 1 inside <thead>, 2 inside <tfoot>
    std::vector<int> cellLists;  // the open lists of a cell: 0 bulleted, else the next number
    auto tablePart = [&]() -> Element* {
        for (Element* e = elementStack.top(); e && e != parent; e = e->parent) {
            if (e->type == ElementType::Table || e->type == ElementType::TableRow ||
                e->type == ElementType::TableCell || e->type == ElementType::Caption) {
                return e;
            }
        }
        return nullptr;
    };
    auto openElement = [&](ElementType type) {
        auto elem = std::make_shared<Element>(type);
        elem->parent = elementStack.top();
        elementStack.top()->children.push_back(elem);
        elementStack.push(elem.get());
        return elem.get();
    };
    // Ends what is open inside `until`, which stays open
    auto closeInto = [&](Element* until) {
        flushText();
        while (elementStack.size() > 1 && elementStack.top() != until) {
            if (isHtmlBlockLevel(elementStack.top()->type)) trimTrailingSpace(elementStack.top());
            elementStack.pop();
        }
    };
    // What follows starts a line of its own, unless it starts one already:
    // after a block, after a line break, or first in what holds it
    auto ownLine = [&] {
        flushText();
        Element* top = elementStack.top();
        bool afterInline = false, afterSpace = false;
        precedingInline(top, parent, afterInline, afterSpace);
        if (!afterInline) return;
        auto elem = std::make_shared<Element>(ElementType::HardBreak);
        elem->level = 1;  // a block's edge (pruneBlockEdges)
        elem->parent = top;
        top->children.push_back(elem);
    };
    // A table starts outside the paragraph or the spans left open before
    // it, and ends a table left open
    auto openTable = [&] {
        Element* around = elementStack.top();
        while (around != parent && around->type != ElementType::ListItem &&
               around->type != ElementType::BlockQuote) {
            around = around->parent;
        }
        closeInto(around);
        Element* table = openElement(ElementType::Table);
        table->language = "html";
        tableSection = 0;
        cellLists.clear();
        return table;
    };
    // A table tag. False: the tag is not one, and is read as any other.
    auto tableTag = [&](const HtmlTag& tag, const std::string& tagStr) {
        const bool cellTag = tag.name == "td" || tag.name == "th";
        const bool section = tag.name == "thead" || tag.name == "tbody" || tag.name == "tfoot";
        if (!cellTag && !section && tag.name != "table" && tag.name != "tr" && tag.name != "caption") return false;
        Element* part = tablePart();
        const bool inCell = part && (part->type == ElementType::TableCell || part->type == ElementType::Caption);
        if (flatTables > 0 || (tag.name == "table" && !tag.isClosing &&
                               (inCell || (!part && openDepth() >= kMaxBlockNesting)))) {
            // A table read as lines: a row is a line, a space parts its cells
            if (tag.name == "table") {
                flatTables += tag.isClosing ? -1 : 1;
                ownLine();
            } else if (cellTag) {
                flushText(true);
                if (!tag.isClosing) textBuffer = " ";
            } else if (!tag.isClosing) {
                ownLine();
            }
            return true;
        }
        Element* table = part;
        while (table && table->type != ElementType::Table) table = table->parent;
        if (tag.name == "table") {
            if (tag.isClosing) {
                if (!table) return true;
                closeInto(table);
                elementStack.pop();
                return true;
            }
            openTable();
            return true;
        }
        if (tag.isClosing) {
            // An end tag ends its part and what is open inside it; one
            // with nothing of its own open ends nothing
            if (!table) return true;
            if (section) {
                closeInto(table);
                tableSection = 0;
                return true;
            }
            const ElementType type = tag.name == "tr" ? ElementType::TableRow :
                                     cellTag ? ElementType::TableCell : ElementType::Caption;
            for (Element* e = elementStack.top(); e != table; e = e->parent) {
                if (e->type != type || (cellTag && e->header != (tag.name == "th"))) continue;
                closeInto(e);
                trimCell(e);
                elementStack.pop();
                break;
            }
            return true;
        }
        if (!table) {
            // Rows or cells with no <table> around them (the rest of a
            // table after Markdown inside it) make a table of their own
            if (section || tag.name == "caption") return true;
            table = openTable();
        }
        if (section) {
            closeInto(table);
            tableSection = tag.name == "thead" ? 1 : tag.name == "tfoot" ? 2 : 0;
            return true;
        }
        if (tag.name == "caption") {
            closeInto(table);
            openElement(ElementType::Caption);
            return true;
        }
        if (tag.name == "tr") {
            closeInto(table);
        } else {
            // A cell ends the cell open before it, in the row they share
            Element* row = elementStack.top();
            while (row != table && row->type != ElementType::TableRow) row = row->parent;
            closeInto(row);
        }
        if (elementStack.top() == table) {
            Element* row = openElement(ElementType::TableRow);
            row->header = tableSection == 1;
            row->level = tableSection == 2 ? 2 : 0;  // a <tfoot> row, until finishHtmlTables
        }
        if (cellTag) {
            Element* cell = openElement(ElementType::TableCell);
            cell->header = tag.name == "th";
            if (tagStr.find('=') != std::string::npos) {
                cell->colSpan = (uint16_t)std::max(1, spanAttribute(tagStr, "colspan", 1, 1000));
                cell->rowSpan = (uint16_t)spanAttribute(tagStr, "rowspan", 1, 65534);
                cell->align = cellAlignment(tagStr);
            }
            cellLists.clear();
        }
        return true;
    };
    // A block tag inside a cell or a caption. False: the tag is not one.
    auto cellBlockTag = [&](const HtmlTag& tag) {
        const std::string& name = tag.name;
        const bool heading = name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6';
        if (name == "ul" || name == "ol") {
            if (!tag.isClosing) cellLists.push_back(name == "ol" ? 1 : 0);
            else if (!cellLists.empty()) cellLists.pop_back();
            ownLine();
        } else if (name == "li") {
            ownLine();
            if (!tag.isClosing) {
                int* number = cellLists.empty() || cellLists.back() == 0 ? nullptr : &cellLists.back();
                auto mark = std::make_shared<Element>(ElementType::Text);
                mark->text = number ? std::to_string((*number)++) + ". " : "\xE2\x80\xA2 ";
                mark->parent = elementStack.top();
                elementStack.top()->children.push_back(mark);
            }
        } else if (heading || name == "pre") {
            const ElementType type = heading ? ElementType::Strong : ElementType::Code;
            if (!tag.isClosing) {
                ownLine();
                openElement(type);
            } else {
                for (Element* e = elementStack.top(); e->type != ElementType::TableCell &&
                                                      e->type != ElementType::Caption; e = e->parent) {
                    if (e->type != type) continue;
                    closeInto(e);
                    elementStack.pop();
                    break;
                }
                ownLine();
            }
        } else if (name == "p" || name == "blockquote" || name == "hr" || isPlainBlockTag(name)) {
            ownLine();
        } else {
            return false;
        }
        return true;
    };

    while (pos < html.length()) {
        // Look for next tag
        size_t tagStart = html.find('<', pos);

        if (tagStart == std::string::npos) {
            // No more tags, add remaining text
            textBuffer += html.substr(pos);
            break;
        }

        // Add text before tag
        if (tagStart > pos) {
            textBuffer += html.substr(pos, tagStart - pos);
        }

        // Find end of tag
        size_t tagEnd = html.find('>', tagStart);
        if (tagEnd == std::string::npos) {
            // Malformed, add as text
            textBuffer += html.substr(tagStart);
            break;
        }

        std::string tagStr = html.substr(tagStart, tagEnd - tagStart + 1);
        HtmlTag tag = parseTag(tagStr);

        // Too deep, an opening tag adds no level: its content joins the
        // open element. A new <li> first ends the open item (below), so the
        // items of a list nested too deep go on in the deepest list.
        bool block = false;
        if (tag.isClosing) {
            auto skipped = flattened.find(tag.name);
            if (skipped != flattened.end() && skipped->second > 0) {
                skipped->second--;
                pos = tagEnd + 1;
                continue;
            }
        } else if (tag.name != "li" && htmlTagNests(tag.name, block) &&
                   openDepth() >= (block ? kMaxBlockNesting : kMaxNesting)) {
            // A tag written as closing itself (<b/>) opens its element like
            // any other and no close tag follows it: it counts against the
            // depth too, and leaves no close tag to skip
            if (!tag.isSelfClosing) flattened[tag.name]++;
            pos = tagEnd + 1;
            continue;
        }

        // A table's own tags; then, inside a cell, the tags of blocks. A
        // tag between a table's cells opens nothing there.
        if (tableTag(tag, tagStr)) {
            pos = tagEnd + 1;
            continue;
        }
        if (Element* part = tablePart(); part && tagStr.compare(0, 4, "<!--") != 0) {
            const bool inCell = part->type == ElementType::TableCell || part->type == ElementType::Caption;
            if (!inCell || cellBlockTag(tag)) {
                pos = tagEnd + 1;
                continue;
            }
        }

        // Handle different tags
        if (tag.name == "ul" || tag.name == "ol") {
            if (!tag.isClosing) {
                flushText();
                auto elem = std::make_shared<Element>(ElementType::List);
                elem->ordered = (tag.name == "ol");
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::List, false, ElementType::List);
            }
        }
        else if (tag.name == "li") {
            if (!tag.isClosing) {
                flushText();
                // A new <li> implicitly ends the previous item, including
                // unclosed spans, but must not cross a nested list boundary.
                for (Element* open = elementStack.top(); open && open != parent; open = open->parent) {
                    if (open->type == ElementType::List) break;
                    if (open->type == ElementType::ListItem) {
                        closeElement(ElementType::ListItem, false, ElementType::ListItem);
                        break;
                    }
                }
                // An item still too deep adds no level either; one level
                // more than a list, so the deepest list keeps its items
                if (openDepth() > kMaxBlockNesting) {
                    flattened["li"]++;
                    pos = tagEnd + 1;
                    continue;
                }
                auto elem = std::make_shared<Element>(ElementType::ListItem);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::ListItem, false, ElementType::ListItem);
            }
        }
        else if (tag.name == "a") {
            if (!tag.isClosing) {
                flushText(true);
                // Without an href, id= or name= only marks a link target (#255)
                std::string anchorId;
                if (tag.href.empty()) {
                    anchorId = !tag.id.empty() ? tag.id : extractAttribute(tagStr, "name");
                }
                auto elem = std::make_shared<Element>(
                    anchorId.empty() ? ElementType::Link : ElementType::Anchor);
                if (anchorId.empty()) {
                    elem->url = tag.href;
                    elem->title = tag.title;
                } else {
                    elem->title = anchorId;
                }
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                if (anchorId.empty() || !tag.isSelfClosing) elementStack.push(elem.get());
            } else {
                closeElement(ElementType::Link, true, ElementType::Anchor);
            }
        }
        else if (tag.name == "strong" || tag.name == "b") {
            if (!tag.isClosing) {
                flushText(true);
                auto elem = std::make_shared<Element>(ElementType::Strong);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::Strong, true, ElementType::Strong);
            }
        }
        else if (tag.name == "em" || tag.name == "i") {
            if (!tag.isClosing) {
                flushText(true);
                auto elem = std::make_shared<Element>(ElementType::Emphasis);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::Emphasis, true, ElementType::Emphasis);
            }
        }
        else if (tag.name == "code") {
            if (!tag.isClosing) {
                flushText(true);
                auto elem = std::make_shared<Element>(ElementType::Code);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::Code, true, ElementType::Code);
            }
        }
        else if (tag.name == "sub" || tag.name == "sup" || tag.name == "ins" ||
                 tag.name == "u" || tag.name == "del" || tag.name == "s" ||
                 tag.name == "strike" || tag.name == "mark") {
            // The inline spans of #263, as in a paragraph. Inside <pre> or
            // <code> the tags go and their text stays, as before.
            bool inCode = false;
            for (Element* e = elementStack.top(); e && e != parent; e = e->parent) {
                inCode = inCode || e->type == ElementType::CodeBlock || e->type == ElementType::Code;
            }
            ElementType type =
                tag.name == "sub" ? ElementType::Subscript :
                tag.name == "sup" ? ElementType::Superscript :
                tag.name == "mark" ? ElementType::Highlight :
                (tag.name == "ins" || tag.name == "u") ? ElementType::Underline :
                ElementType::Strikethrough;
            if (inCode) {
                // the text runs on inside the code
            } else if (!tag.isClosing && !tag.isSelfClosing) {
                flushText(true);
                auto elem = std::make_shared<Element>(type);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else if (tag.isClosing) {
                closeElement(type, true, type);
            }
        }
        else if (tag.name == "p") {
            if (!tag.isClosing) {
                flushText();
                auto elem = std::make_shared<Element>(ElementType::Paragraph);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::Paragraph, false, ElementType::Paragraph);
            }
        }
        else if (tag.name == "h1" || tag.name == "h2" || tag.name == "h3" ||
                 tag.name == "h4" || tag.name == "h5" || tag.name == "h6") {
            if (!tag.isClosing) {
                flushText();
                auto elem = std::make_shared<Element>(ElementType::Heading);
                elem->level = tag.name[1] - '0';
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::Heading, false, ElementType::Heading);
            }
        }
        else if (tag.name == "br") {
            flushText();
            auto elem = std::make_shared<Element>(ElementType::HardBreak);
            elem->parent = elementStack.top();
            elementStack.top()->children.push_back(elem);
        }
        else if (tag.name == "hr") {
            flushText();
            auto elem = std::make_shared<Element>(ElementType::HorizontalRule);
            elem->parent = elementStack.top();
            elementStack.top()->children.push_back(elem);
        }
        else if (tag.name == "pre") {
            if (!tag.isClosing) {
                flushText();
                auto elem = std::make_shared<Element>(ElementType::CodeBlock);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::CodeBlock, false, ElementType::CodeBlock);
            }
        }
        else if (tag.name == "blockquote") {
            if (!tag.isClosing) {
                flushText();
                auto elem = std::make_shared<Element>(ElementType::BlockQuote);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::BlockQuote, false, ElementType::BlockQuote);
            }
        }
        else if (tag.name == "ruby") {
            if (!tag.isClosing) {
                flushText(true);
                auto elem = std::make_shared<Element>(ElementType::Ruby);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::Ruby, true, ElementType::Ruby);
            }
        }
        else if (tag.name == "rt") {
            if (!tag.isClosing) {
                flushText();
                auto elem = std::make_shared<Element>(ElementType::RubyText);
                elem->parent = elementStack.top();
                elementStack.top()->children.push_back(elem);
                elementStack.push(elem.get());
            } else {
                closeElement(ElementType::RubyText, false, ElementType::RubyText);
            }
        }
        else if (tag.name == "rp") {
            // Discard <rp> content (fallback parens for non-ruby renderers)
            if (!tag.isClosing) {
                flushText(); // Flush any preceding text before discarding
            } else {
                textBuffer.clear(); // Discard rp content (e.g. parentheses)
            }
        }
        // A <div>, <details>, <summary> and their like draw no box, but what
        // they hold stands on lines of its own
        else if (isPlainBlockTag(tag.name)) {
            ownLine();
        }
        // Ignore span and other tags but process their content
        else if (tag.name == "span") {
            // Just continue processing content
        }
        // Skip comments
        else if (tagStr.substr(0, 4) == "<!--") {
            size_t commentEnd = html.find("-->", tagStart);
            if (commentEnd != std::string::npos) {
                tagEnd = commentEnd + 2;
            }
        }

        pos = tagEnd + 1;
    }

    flushText();
    // Blocks left open (an <h2> whose </h2> never came) end here, the same way
    while (elementStack.size() > 1) {
        if (isHtmlBlockLevel(elementStack.top()->type)) trimTrailingSpace(elementStack.top());
        elementStack.pop();
    }
    pruneEmptyWrappers(parent);
    pruneBlockEdges(parent);
    finishHtmlTables(parent);
}

TableGrid tableGrid(const Element& table) {
    // As many columns as md4c gives a pipe table at most
    constexpr int kMaxColumns = 128;
    TableGrid grid;
    for (const auto& child : table.children) {
        if (child->type == ElementType::TableRow) grid.rows.push_back(child.get());
    }
    grid.rowCount = (int)grid.rows.size();
    if (grid.rows.empty()) return grid;
    const bool html = table.language == "html";
    auto cellsOf = [](const Element* row) {
        int count = 0;
        for (const auto& cell : row->children) count += cell->type == ElementType::TableCell;
        return count;
    };

    if (!html) {
        grid.headerRows = 1;
        grid.colCount = table.col_count > 0 ? table.col_count : cellsOf(grid.rows[0]);
    } else {
        // The header: the rows of the <thead>, or the first rows whose
        // cells are all <th>
        for (const Element* row : grid.rows) {
            bool head = row->header;
            if (!head && !row->children.empty()) {
                head = std::all_of(row->children.begin(), row->children.end(),
                                   [](const ElementPtr& cell) { return cell->header; });
            }
            if (!head) break;
            grid.headerRows++;
        }
    }

    // How many more rows the cell above still covers in each column
    std::vector<int> covered(html ? kMaxColumns : 0, 0);
    for (int r = 0; r < grid.rowCount; r++) {
        const Element* row = grid.rows[(size_t)r];
        const int count = cellsOf(row);
        int col = 0, index = 0;
        for (const auto& cell : row->children) {
            if (cell->type != ElementType::TableCell) continue;
            TableGrid::Cell placed;
            placed.cell = cell.get();
            placed.row = r;
            placed.index = index++;
            placed.count = count;
            placed.header = r < grid.headerRows || (html && cell->header);
            if (html) {
                while (col < kMaxColumns && covered[(size_t)col] > 0) col++;
                if (col >= kMaxColumns) break;
                placed.colSpan = 1;
                while (placed.colSpan < cell->colSpan && col + placed.colSpan < kMaxColumns &&
                       covered[(size_t)(col + placed.colSpan)] == 0) {
                    placed.colSpan++;
                }
                const int below = grid.rowCount - r;
                placed.rowSpan = cell->rowSpan == 0 ? below : std::min<int>(cell->rowSpan, below);
                for (int k = 0; k < placed.colSpan; k++) covered[(size_t)(col + k)] = placed.rowSpan;
                grid.colCount = std::max(grid.colCount, col + placed.colSpan);
            } else if (col >= grid.colCount) {
                break;
            }
            placed.col = col;
            col += placed.colSpan;
            grid.cells.push_back(placed);
        }
        for (int& rows : covered) rows = std::max(0, rows - 1);
    }

    grid.slots.assign((size_t)grid.rowCount * (size_t)grid.colCount, -1);
    for (size_t i = 0; i < grid.cells.size(); i++) {
        const TableGrid::Cell& cell = grid.cells[i];
        for (int r = cell.row; r < cell.row + cell.rowSpan; r++) {
            for (int c = cell.col; c < cell.col + cell.colSpan; c++) {
                grid.slots[(size_t)r * (size_t)grid.colCount + (size_t)c] = (int)i;
            }
        }
    }
    return grid;
}

} // namespace qmd

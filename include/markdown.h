#ifndef TINTA_MARKDOWN_H
#define TINTA_MARKDOWN_H

#include "types.h"
#include "frontmatter.h"
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <cstdint>
#include <functional>

namespace qmd {

// Markdown element types
enum class ElementType {
    Document,
    // Block elements
    Paragraph,
    Heading,
    CodeBlock,
    MermaidDiagram,
    BlockQuote,
    List,
    ListItem,
    HorizontalRule,
    Table,
    TableRow,
    TableCell,
    HtmlBlock,      // Raw HTML block
    // Inline elements
    Text,
    Code,
    Emphasis,
    Strong,
    Link,
    Image,
    SoftBreak,
    HardBreak,
    Ruby,
    RubyText,
    // Raw <a id="x"> / <a name="x"> without an href: an invisible link
    // target (#255). title holds the id; children are any text it wraps.
    Anchor,
    // Synthetic first block built from YAML frontmatter (title + tags)
    Properties,
    Footnotes, FootnoteDefinition, FootnoteReference, FootnoteBacklink,
    // Obsidian/Typora inline extensions (parsed in a post-pass)
    Highlight,     // ==text==
    Superscript,   // ^text^
    Subscript,     // ~text~
    Strikethrough, // ~~text~~ (handled in the post-pass, not md4c)
    Underline,     // inline HTML <ins> or <u> (#263)
    // LaTeX math spans (#80): text carries the raw TeX source
    MathInline,    // $...$
    MathDisplay,   // $$...$$ (rendered as a centered block); title holds
                   // its {#eq:id}
    // Scholar (docs/specs/scholar.md). A figure (language "fig": the image's
    // paragraph, then its Caption) or a captioned table (language "tbl":
    // the Table and its Caption in the order written); title is its id,
    // level its number once given. A Caption holds its label and text
    Figure,
    Caption,
    // A citation, or a reference to a figure, table or equation: text is
    // the Markdown as written, children what it reads as, url where a
    // click goes, level 1 when it names something missing
    Citation,
    CrossReference,
    // The references after the last block: BibEntry children, each with
    // its anchor in title (ref-key) and its number column in text
    Bibliography,
    BibEntry,
};

// Forward declaration
struct Element;
using ElementPtr = std::shared_ptr<Element>;

// Document-level presence bitflags recorded on the root Element during parsing
// so post-parse passes, Scholar numbering, and layout can skip full-tree walks
// for features absent from the document.
enum DocFlags : uint32_t {
    DocFlagNone        = 0,
    DocFlagHeading     = 1u << 0,
    DocFlagBlockQuote  = 1u << 1,
    DocFlagTable       = 1u << 2,
    DocFlagImage       = 1u << 3,
    DocFlagMathDisplay = 1u << 4,
    DocFlagHtmlBlock   = 1u << 5,
    DocFlagFigure      = 1u << 6,
    DocFlagCrossRef    = 1u << 7,
    DocFlagCitation    = 1u << 8,
    DocFlagPlantUml    = 1u << 9,
    DocFlagMathInline  = 1u << 10,  // $...$: it may carry a \tag or a \label
    DocFlagMermaid     = 1u << 11,  // ```mermaid fenced diagram
    // The text may hold a glyph the fonts draw in colour: an emoji, written
    // out, as a :shortcode: or as a character reference, or an alert's sign.
    // Such a document's first frame is Direct2D's (gdi_frame1.h). A sign for
    // it in the source, not a reading of the fonts: it may be set for text
    // that turns out to have no colour in it.
    DocFlagColorGlyph  = 1u << 12,
    DocFlagTracked     = 1u << 31,  // set by MarkdownParser when flags are populated
};

// Base element structure
struct Element {
    ElementType type;
    uint32_t docFlags = DocFlagNone;  // populated on Document root by parser
    std::string text;
    std::vector<fm::Property> properties; // top-level YAML fields
    std::string url;          // for links/images
    std::string title;        // for links/images; a heading's {#id}
    int level = 0;            // for headings (1-6)
    bool ordered = false;     // for lists
    int start = 1;            // for ordered lists
    bool isTask = false;      // list item is a - [ ] / - [x] task
    bool taskChecked = false;
    // A table written in HTML (#325; its Table has language "html"). A
    // cell: whether it is a <th>, and the columns and rows it covers
    // (rowSpan 0: to the table's last row). A row: whether it is of the
    // <thead>
    bool header = false;
    uint16_t colSpan = 1, rowSpan = 1;
    size_t taskMarkOffset = SIZE_MAX;  // byte offset of the mark char in the source
    std::string language;     // for code blocks
    int align = 0;            // for table cells (0=default, 1=left, 2=center, 3=right)
    int col_count = 0;        // for tables (number of columns)
    int alertKind = 0;        // for blockquotes: GitHub alert (0=none, 1=note, 2=tip,
                              // 3=important, 4=warning, 5=caution)

    size_t sourceOffset = SIZE_MAX; // byte offset in original markdown source

    std::vector<ElementPtr> children;
    Element* parent = nullptr;

    Element(ElementType t) : type(t) {}
};

// Parse result
struct ParseResult {
    ElementPtr root;
    bool success = false;
    std::string error;
    size_t parseTimeUs = 0; // microseconds
    // What Scholar could not resolve (docs/specs/scholar.md), a line each
    std::vector<std::string> problems;
};

// Where a run of inline text cites (Scholar, docs/specs/scholar.md): the
// bytes [begin, end) become a Citation, or a CrossReference for @fig:id
// and friends
struct CitationSpan {
    size_t begin = 0, end = 0;
    bool crossReference = false;
};
using CitationFinder = std::function<std::vector<CitationSpan>(std::string_view text)>;

// Markdown parser using MD4C
class MarkdownParser {
public:
    MarkdownParser();
    ~MarkdownParser();

    ParseResult parse(const std::string& markdown);
    ParseResult parseFile(const std::string& path);

    // Set by parseDocument for a document that may cite; empty finds none
    void setCitationFinder(CitationFinder finder) { m_citations = std::move(finder); }

    // Options
    void setRelaxedEmphasis(bool enabled) { m_relaxedEmphasis = enabled; }
    bool relaxedEmphasis() const { return m_relaxedEmphasis; }
    void setTabWidth(int width) { m_tabWidth = width; }
    void setPermissiveAutoLinks(bool enabled) { m_permissiveAutoLinks = enabled; }
    void setPermissiveUrls(bool enabled) { m_permissiveUrls = enabled; }
    void setTables(bool enabled) { m_tables = enabled; }
    void setStrikethrough(bool enabled) { m_strikethrough = enabled; }
    void setTaskLists(bool enabled) { m_taskLists = enabled; }

private:
    bool m_relaxedEmphasis = false;
    int m_tabWidth = 4;
    bool m_permissiveAutoLinks = true;
    bool m_permissiveUrls = true;
    bool m_tables = true;
    bool m_strikethrough = true;
    bool m_taskLists = true;
    CitationFinder m_citations;
};

// File-reference extension gate (#127/#141/#162): true when the path
// ends in one of the extensions the plain-path scanner recognizes
bool fileRefKnownExtension(const std::string& path);
// True for Tinta's own document types (.md/.mmd/.markdown): these open
// in a tab, while other known text files open with their registered
// application (#162)
bool fileRefIsMarkdown(const std::string& path);
// True for binary documents Tinta cannot show itself (.pdf): a live link
// hands the file to its registered application, a missing one stays a
// ghost with no create-file offer, and the hover preview is skipped
bool fileRefIsExternal(const std::string& path);

// Utility functions
std::string elementTypeToString(ElementType type);
void debugPrintElement(const ElementPtr& elem, int indent = 0);

// Parse HTML content into markdown elements
void parseHtmlIntoElements(const std::string& html, Element* parent);

// Where the cells of a table sit. A pipe table is a plain grid under one
// header row. A table written in HTML (#325) has the header rows it marks
// (its <thead>, or its leading rows of <th> alone), which may be none, and
// cells that cover several columns or rows: a cell takes the first slot of
// its row that no cell from a row above covers.
struct TableGrid {
    struct Cell {
        const Element* cell = nullptr;
        int row = 0, col = 0;          // its first slot
        int rowSpan = 1, colSpan = 1;  // cut to the table and to its neighbours
        int index = 0, count = 0;      // its place among its row's cells, and how many they are
        bool header = false;           // a <th>, or a cell of a header row
    };
    int rowCount = 0, colCount = 0, headerRows = 0;
    std::vector<const Element*> rows;
    std::vector<Cell> cells;  // row by row, as written
    std::vector<int> slots;   // rowCount * colCount: the cell over each slot, -1 for none
    int at(int row, int col) const { return slots[(size_t)row * (size_t)colCount + (size_t)col]; }
};
TableGrid tableGrid(const Element& table);

} // namespace qmd

#endif // TINTA_MARKDOWN_H

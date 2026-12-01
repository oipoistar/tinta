#include "document.h"
#include "scholar.h"

#include <windows.h>

#include <chrono>
#include <memory>

namespace {

template <typename Character>
Character lowerAscii(Character c) {
    const Character upperA = static_cast<Character>('A');
    const Character upperZ = static_cast<Character>('Z');
    if (c >= upperA && c <= upperZ) {
        return static_cast<Character>(c - upperA + static_cast<Character>('a'));
    }
    return c;
}

template <typename Character>
bool hasExtension(std::basic_string_view<Character> path,
                  std::basic_string_view<Character> expected) {
    size_t dot = path.find_last_of(static_cast<Character>('.'));
    if (dot == std::basic_string_view<Character>::npos) return false;

    std::basic_string_view<Character> extension = path.substr(dot);
    if (extension.size() != expected.size()) return false;
    for (size_t i = 0; i < extension.size(); i++) {
        if (lowerAscii(extension[i]) != lowerAscii(expected[i])) return false;
    }
    return true;
}

// Sheets: Tinta's .smd and Obsidian's .canvas (sheet.h)
template <typename Character>
bool isSheetPath(std::basic_string_view<Character> path) {
    const Character smd[] = {
        static_cast<Character>('.'), static_cast<Character>('s'),
        static_cast<Character>('m'), static_cast<Character>('d'),
    };
    const Character canvas[] = {
        static_cast<Character>('.'), static_cast<Character>('c'), static_cast<Character>('a'),
        static_cast<Character>('n'), static_cast<Character>('v'), static_cast<Character>('a'),
        static_cast<Character>('s'),
    };
    return hasExtension(path, std::basic_string_view<Character>(smd, 4)) ||
           hasExtension(path, std::basic_string_view<Character>(canvas, 7));
}

template <typename Character>
bool isMermaidPath(std::basic_string_view<Character> path) {
    const Character extension[] = {
        static_cast<Character>('.'),
        static_cast<Character>('m'),
        static_cast<Character>('m'),
        static_cast<Character>('d'),
    };
    return hasExtension(path, std::basic_string_view<Character>(extension, 4));
}

template <typename Character>
bool isPlantUmlPath(std::basic_string_view<Character> path) {
    const Character puml[] = {
        static_cast<Character>('.'),
        static_cast<Character>('p'),
        static_cast<Character>('u'),
        static_cast<Character>('m'),
        static_cast<Character>('l'),
    };
    const Character plantuml[] = {
        static_cast<Character>('.'),
        static_cast<Character>('p'),
        static_cast<Character>('l'),
        static_cast<Character>('a'),
        static_cast<Character>('n'),
        static_cast<Character>('t'),
        static_cast<Character>('u'),
        static_cast<Character>('m'),
        static_cast<Character>('l'),
    };
    return hasExtension(path, std::basic_string_view<Character>(puml, 5)) ||
           hasExtension(path, std::basic_string_view<Character>(plantuml, 9));
}

// Lowercased ASCII extension incl. the dot; empty for none or non-ASCII
template <typename Character>
std::string extensionLower(std::basic_string_view<Character> path) {
    size_t dot = path.find_last_of(static_cast<Character>('.'));
    if (dot == std::basic_string_view<Character>::npos) return {};
    std::string out;
    for (size_t i = dot; i < path.size(); i++) {
        Character c = path[i];
        if (static_cast<unsigned long>(c) > 127) return {};
        out += static_cast<char>(lowerAscii(c));
    }
    return out;
}

template <typename Character>
bool isPlainTextPath(std::basic_string_view<Character> path) {
    std::string ext = extensionLower(path);
    return ext == ".txt" || ext == ".json" || ext == ".yaml" ||
           ext == ".yml" || ext == ".toml" || ext == ".ini" ||
           ext == ".csv" || ext == ".log" || ext == ".css";
}

// Fence language tag for a plain-text document's code block
template <typename Character>
const char* plainTextLanguage(std::basic_string_view<Character> path) {
    std::string ext = extensionLower(path);
    if (ext == ".json") return "json";
    if (ext == ".yaml" || ext == ".yml") return "yaml";
    if (ext == ".toml") return "toml";
    if (ext == ".ini") return "ini";
    if (ext == ".csv") return "csv";
    if (ext == ".log") return "log";
    if (ext == ".css") return "css";  // a CSS theme's sheet (docs/specs/theming.md)
    return "";
}

template <typename Character>
bool isSupportedPath(std::basic_string_view<Character> path) {
    const Character md[] = {
        static_cast<Character>('.'),
        static_cast<Character>('m'),
        static_cast<Character>('d'),
    };
    const Character markdown[] = {
        static_cast<Character>('.'),
        static_cast<Character>('m'),
        static_cast<Character>('a'),
        static_cast<Character>('r'),
        static_cast<Character>('k'),
        static_cast<Character>('d'),
        static_cast<Character>('o'),
        static_cast<Character>('w'),
        static_cast<Character>('n'),
    };
    return hasExtension(path, std::basic_string_view<Character>(md, 3)) ||
        hasExtension(path, std::basic_string_view<Character>(markdown, 9)) ||
        isMermaidPath(path) || isPlantUmlPath(path) || isPlainTextPath(path) ||
        isSheetPath(path);
}

// A plain-text file becomes one highlighted code block: peek, tabs, and
// export all reuse the normal code-block path
qmd::ParseResult createPlainTextDocument(const std::string& content,
                                         const char* language) {
    auto start = std::chrono::high_resolution_clock::now();

    qmd::ParseResult result;
    result.root = std::make_shared<qmd::Element>(qmd::ElementType::Document);
    auto block = std::make_shared<qmd::Element>(qmd::ElementType::CodeBlock);
    block->language = language;
    block->sourceOffset = 0;
    block->parent = result.root.get();
    auto text = std::make_shared<qmd::Element>(qmd::ElementType::Text);
    text->text = content;
    text->sourceOffset = 0;
    text->parent = block.get();
    block->children.push_back(std::move(text));
    result.root->children.push_back(std::move(block));
    result.success = true;
    result.parseTimeUs = static_cast<size_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::high_resolution_clock::now() - start).count());
    return result;
}

// A standalone .puml/.plantuml file becomes one PlantUML code block: the
// fence render paths (preview, HTML, DOCX) already handle that language
qmd::ParseResult createPlantUmlDocument(const std::string& content) {
    return createPlainTextDocument(content, "plantuml");
}

qmd::ParseResult createMermaidDocument(const std::string& content) {
    auto start = std::chrono::high_resolution_clock::now();

    qmd::ParseResult result;
    result.root = std::make_shared<qmd::Element>(qmd::ElementType::Document);
    auto diagram = std::make_shared<qmd::Element>(qmd::ElementType::MermaidDiagram);
    diagram->text = content;
    diagram->sourceOffset = 0;
    diagram->parent = result.root.get();
    result.root->children.push_back(std::move(diagram));
    result.success = true;
    result.parseTimeUs = static_cast<size_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::high_resolution_clock::now() - start).count());
    return result;
}

} // namespace

bool isMermaidDocumentPath(std::string_view path) {
    return isMermaidPath(path);
}

bool isMermaidDocumentPath(std::wstring_view path) {
    return isMermaidPath(path);
}

bool isPlantUmlDocumentPath(std::string_view path) {
    return isPlantUmlPath(path);
}

bool isPlantUmlDocumentPath(std::wstring_view path) {
    return isPlantUmlPath(path);
}

bool isPlainTextDocumentPath(std::string_view path) {
    return isPlainTextPath(path);
}

bool isPlainTextDocumentPath(std::wstring_view path) {
    return isPlainTextPath(path);
}

bool isSupportedDocumentPath(std::string_view path) {
    return isSupportedPath(path);
}

bool isSupportedDocumentPath(std::wstring_view path) {
    return isSupportedPath(path);
}

bool isSupportedDropPath(std::wstring_view path) {
    return isSupportedDocumentPath(path) || hasExtension(path, std::wstring_view(L".txt"));
}

// YAML frontmatter at the start of a file would otherwise render as a giant
// setext heading — the closing --- promotes the block above it (#61). The
// block is blanked in a copy rather than removed so byte offsets stay
// aligned with the raw source for edit-preview sync and scroll anchors.
// Only a block opened by --- on the very first line and closed by --- or
// ... counts; an unclosed fence renders as ordinary markdown.
//
// A UTF-8 byte order mark ahead of the first line is blanked the same way.
// md4c would read it as that line's first character: a heading there would
// stay literal text, and a frontmatter block would leave an empty paragraph
// behind. Its three bytes become line breaks, so the first line still
// starts a line of its own; spaces would indent it and change what a fence
// or a list item holds.
static bool blankPreamble(const std::string& content, const fm::Document& doc, std::string& out) {
    const bool bom = startsWithUtf8Bom(content);
    if (!doc.present && !bom) return false;
    out = content;
    if (doc.present) {
        for (size_t i = doc.begin; i < doc.end; ++i)
            if (out[i] != '\n' && out[i] != '\r') out[i] = ' ';
    }
    if (bom) out.replace(0, UTF8_BOM.size(), UTF8_BOM.size(), '\n');
    return true;
}

static void insertProperties(qmd::ParseResult& result, const std::string& content, fm::Document& doc) {
    if (!result.success || !result.root) return;
    if (!doc.present) return;
    auto props = std::make_shared<qmd::Element>(qmd::ElementType::Properties);
    props->parent = result.root.get();
    props->properties = std::move(doc.properties);
    // The YAML between the fences as written, for what the properties
    // leave opaque: a paper's block scalars and author lists (paper.h)
    const size_t opener = content.find('\n', doc.begin);
    if (opener != std::string::npos && doc.closing > opener)
        props->text = content.substr(opener + 1, doc.closing - opener - 1);
    result.root->children.insert(result.root->children.begin(), std::move(props));
}

// Markdown with Scholar (docs/specs/scholar.md): the front matter's
// bibliography is read before the parse, so a bare @key knows whether it
// cites; afterwards figures, tables and equations are numbered and the
// citations and references formatted, and what went wrong rides along
static qmd::ParseResult parseMarkdown(qmd::MarkdownParser& parser, const std::string& content,
                                      const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring folder = slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
    fm::Document fmDoc = fm::parse(content);
    const scholar::Session session = scholar::begin(fmDoc.properties, folder, content);
    parser.setCitationFinder(scholar::finder(session));
    std::string cleaned;
    qmd::ParseResult result;
    if (blankPreamble(content, fmDoc, cleaned)) {
        result = parser.parse(cleaned);
        insertProperties(result, content, fmDoc);
    } else {
        result = parser.parse(content);
    }
    parser.setCitationFinder({});
    if (result.success && result.root) result.problems = scholar::finish(result.root, session);
    return result;
}

qmd::ParseResult parseDocument(qmd::MarkdownParser& parser,
                               const std::string& content,
                               std::string_view path) {
    if (isMermaidDocumentPath(path)) return createMermaidDocument(content);
    if (isPlantUmlDocumentPath(path)) return createPlantUmlDocument(content);
    if (isPlainTextDocumentPath(path)) {
        return createPlainTextDocument(content, plainTextLanguage(path));
    }
    std::wstring wide(path.size(), L'\0');
    wide.resize((size_t)MultiByteToWideChar(CP_UTF8, 0, path.data(), (int)path.size(), wide.data(), (int)wide.size()));
    return parseMarkdown(parser, content, wide);
}

qmd::ParseResult parseDocument(qmd::MarkdownParser& parser,
                               const std::string& content,
                               std::wstring_view path) {
    if (isMermaidDocumentPath(path)) return createMermaidDocument(content);
    if (isPlantUmlDocumentPath(path)) return createPlantUmlDocument(content);
    if (isPlainTextDocumentPath(path)) {
        return createPlainTextDocument(content, plainTextLanguage(path));
    }
    return parseMarkdown(parser, content, std::wstring(path));
}

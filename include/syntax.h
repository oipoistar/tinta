#ifndef TINTA_SYNTAX_H
#define TINTA_SYNTAX_H

#include "app.h"
#include <vector>
#include <string>
#include <string_view>

// Token for syntax highlighting
struct SyntaxToken {
    std::wstring_view text;
    SyntaxTokenType tokenType;
};

// Keep the original language IDs stable; the extended lexers share block-local
// state, never state between unrelated fenced blocks.
enum SyntaxLanguage {
    LanguageSql = 8, LanguagePowerShell, LanguageJava, LanguagePhp,
    LanguageHtml, LanguageXml, LanguageCss, LanguageYaml, LanguageMarkdown
};

struct SyntaxState {
    enum class Mode { Normal, Comment, Quote, Delimited, HereString, Heredoc,
                      YamlBlock, MarkdownFence };
    Mode mode = Mode::Normal;
    bool inBlockComment = false; // Original language lexers.
    std::wstring delimiter;
    std::wstring commentOpen;
    int commentDepth = 0;
    wchar_t escape = 0;
    bool doubledQuote = false;
    bool inTag = false;
    bool tagName = false;
    bool closingTag = false;
    std::wstring tag;
    std::wstring rawTag;
    int braceDepth = 0;
    bool cssValue = false;
    size_t blockIndent = 0;
    size_t explicitIndent = 0;
};

// Whether two states read the lines after them alike: every field above
inline bool sameState(const SyntaxState& a, const SyntaxState& b) {
    return a.mode == b.mode && a.inBlockComment == b.inBlockComment && a.delimiter == b.delimiter &&
           a.commentOpen == b.commentOpen && a.commentDepth == b.commentDepth && a.escape == b.escape &&
           a.doubledQuote == b.doubledQuote && a.inTag == b.inTag && a.tagName == b.tagName &&
           a.closingTag == b.closingTag && a.tag == b.tag && a.rawTag == b.rawTag && a.braceDepth == b.braceDepth &&
           a.cssValue == b.cssValue && a.blockIndent == b.blockIndent && a.explicitIndent == b.explicitIndent;
}

int detectLanguage(const std::wstring& lang);
void tokenizeLineInto(std::wstring_view line, int language, SyntaxState& state,
                      std::vector<SyntaxToken>& tokens);
std::vector<SyntaxToken> tokenizeLine(const std::wstring& line, int language, SyntaxState& state);
std::vector<SyntaxToken> tokenizeExtendedLine(const std::wstring& line, int language, SyntaxState& state);
D2D1_COLOR_F getTokenColor(const D2DTheme& theme, SyntaxTokenType ttype);

#endif // TINTA_SYNTAX_H

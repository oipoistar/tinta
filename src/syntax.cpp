#include "syntax.h"

#include <algorithm>
#include <array>

namespace {

template <size_t N>
constexpr bool isSorted(const std::array<std::wstring_view, N>& table) {
    for (size_t i = 1; i < N; ++i) {
        if (!(table[i - 1] < table[i])) return false;
    }
    return true;
}

struct KeywordTable {
    const std::wstring_view* data;
    size_t size;

    bool contains(std::wstring_view word) const {
        return std::binary_search(data, data + size, word);
    }
};

template <size_t N>
constexpr KeywordTable makeTable(const std::array<std::wstring_view, N>& arr) {
    return {arr.data(), N};
}

constexpr std::array<std::wstring_view, 78> CPP_KEYWORDS = {{
    L"#define", L"#else", L"#endif", L"#if", L"#ifdef", L"#ifndef", L"#include", L"#pragma",
    L"alignof", L"auto", L"bool", L"break", L"case", L"catch", L"char", L"class", L"co_await",
    L"co_return", L"co_yield", L"concept", L"const", L"consteval", L"constexpr", L"constinit",
    L"continue", L"decltype", L"default", L"delete", L"do", L"double", L"else", L"enum",
    L"explicit", L"extern", L"false", L"final", L"float", L"for", L"friend", L"goto", L"if",
    L"inline", L"int", L"long", L"mutable", L"namespace", L"new", L"noexcept", L"nullptr",
    L"operator", L"override", L"private", L"protected", L"public", L"register", L"requires",
    L"return", L"short", L"signed", L"sizeof", L"static", L"static_assert", L"struct", L"switch",
    L"template", L"this", L"throw", L"true", L"try", L"typedef", L"typename", L"union",
    L"unsigned", L"using", L"virtual", L"void", L"volatile", L"while",
}};
static_assert(isSorted(CPP_KEYWORDS));

constexpr std::array<std::wstring_view, 41> CPP_TYPES = {{
    L"BOOL", L"BYTE", L"DWORD", L"FLOAT", L"HINSTANCE", L"HRESULT", L"HWND", L"ID2D1Factory",
    L"ID2D1RenderTarget", L"IDWriteFactory", L"IDWriteTextFormat", L"INT", L"LONG", L"LPARAM",
    L"LRESULT", L"UINT", L"ULONG", L"WORD", L"WPARAM", L"any", L"int16_t", L"int32_t", L"int64_t",
    L"int8_t", L"map", L"optional", L"set", L"shared_ptr", L"size_t", L"string", L"uint16_t",
    L"uint32_t", L"uint64_t", L"uint8_t", L"unique_ptr", L"unordered_map", L"unordered_set",
    L"variant", L"vector", L"weak_ptr", L"wstring",
}};
static_assert(isSorted(CPP_TYPES));

constexpr std::array<std::wstring_view, 37> PYTHON_KEYWORDS = {{
    L"False", L"None", L"True", L"and", L"as", L"assert", L"async", L"await", L"break", L"case",
    L"class", L"continue", L"def", L"del", L"elif", L"else", L"except", L"finally", L"for",
    L"from", L"global", L"if", L"import", L"in", L"is", L"lambda", L"match", L"nonlocal", L"not",
    L"or", L"pass", L"raise", L"return", L"try", L"while", L"with", L"yield",
}};
static_assert(isSorted(PYTHON_KEYWORDS));

constexpr std::array<std::wstring_view, 49> JS_KEYWORDS = {{
    L"=>", L"Infinity", L"NaN", L"as", L"async", L"await", L"break", L"case", L"catch", L"class",
    L"const", L"continue", L"debugger", L"default", L"delete", L"do", L"else", L"export",
    L"extends", L"false", L"finally", L"for", L"from", L"function", L"get", L"if", L"import",
    L"in", L"instanceof", L"let", L"new", L"null", L"of", L"return", L"set", L"static", L"super",
    L"switch", L"this", L"throw", L"true", L"try", L"typeof", L"undefined", L"var", L"void",
    L"while", L"with", L"yield",
}};
static_assert(isSorted(JS_KEYWORDS));

constexpr std::array<std::wstring_view, 43> RUST_KEYWORDS = {{
    L"Err", L"None", L"Ok", L"Self", L"Some", L"as", L"async", L"await", L"box", L"break",
    L"const", L"continue", L"crate", L"dyn", L"else", L"enum", L"extern", L"false", L"fn", L"for",
    L"if", L"impl", L"in", L"let", L"loop", L"match", L"mod", L"move", L"mut", L"pub", L"ref",
    L"return", L"self", L"static", L"struct", L"super", L"trait", L"true", L"type", L"unsafe",
    L"use", L"where", L"while",
}};
static_assert(isSorted(RUST_KEYWORDS));

constexpr std::array<std::wstring_view, 35> GO_KEYWORDS = {{
    L"append", L"break", L"cap", L"case", L"chan", L"const", L"continue", L"copy", L"default",
    L"defer", L"else", L"fallthrough", L"false", L"for", L"func", L"go", L"goto", L"if", L"import",
    L"interface", L"iota", L"len", L"make", L"map", L"new", L"nil", L"package", L"range",
    L"return", L"select", L"struct", L"switch", L"true", L"type", L"var",
}};
static_assert(isSorted(GO_KEYWORDS));

constexpr std::array<std::wstring_view, 38> BASH_KEYWORDS = {{
    L"alias", L"break", L"case", L"cd", L"continue", L"do", L"done", L"echo", L"elif", L"else",
    L"esac", L"eval", L"exec", L"exit", L"export", L"false", L"fi", L"for", L"function", L"if",
    L"in", L"local", L"printf", L"pwd", L"read", L"readonly", L"return", L"set", L"shift",
    L"source", L"test", L"then", L"trap", L"true", L"unalias", L"unset", L"until", L"while",
}};
static_assert(isSorted(BASH_KEYWORDS));

constexpr std::array<std::wstring_view, 19> CSHARP_CONTROL_FLOW = {{
    L"break", L"case", L"catch", L"continue", L"default", L"do", L"else", L"finally", L"for",
    L"foreach", L"goto", L"if", L"return", L"switch", L"throw", L"try", L"when", L"while",
    L"yield",
}};
static_assert(isSorted(CSHARP_CONTROL_FLOW));

constexpr std::array<std::wstring_view, 122> CSHARP_KEYWORDS = {{
    L"#define", L"#elif", L"#else", L"#endif", L"#endregion", L"#error", L"#if", L"#nullable",
    L"#pragma", L"#region", L"#undef", L"#warning", L"abstract", L"as", L"ascending", L"async",
    L"await", L"base", L"bool", L"break", L"by", L"byte", L"case", L"catch", L"char", L"checked",
    L"class", L"const", L"continue", L"decimal", L"default", L"delegate", L"descending", L"do",
    L"double", L"dynamic", L"else", L"enum", L"equals", L"event", L"explicit", L"extern", L"false",
    L"finally", L"fixed", L"float", L"for", L"foreach", L"from", L"get", L"global", L"goto",
    L"group", L"if", L"implicit", L"in", L"init", L"int", L"interface", L"internal", L"into",
    L"is", L"join", L"let", L"lock", L"long", L"managed", L"nameof", L"namespace", L"new", L"nint",
    L"nuint", L"null", L"object", L"on", L"operator", L"orderby", L"out", L"override", L"params",
    L"partial", L"private", L"protected", L"public", L"readonly", L"record", L"ref", L"required",
    L"return", L"sbyte", L"sealed", L"select", L"set", L"short", L"sizeof", L"stackalloc",
    L"static", L"string", L"struct", L"switch", L"this", L"throw", L"true", L"try", L"typeof",
    L"uint", L"ulong", L"unchecked", L"unmanaged", L"unsafe", L"ushort", L"using", L"value",
    L"var", L"virtual", L"void", L"volatile", L"when", L"where", L"while", L"with", L"yield",
}};
static_assert(isSorted(CSHARP_KEYWORDS));

constexpr std::array<std::wstring_view, 83> CSHARP_TYPES = {{
    L"Action", L"Attribute", L"Boolean", L"Byte", L"CancellationToken", L"CancellationTokenSource",
    L"Char", L"ConcurrentDictionary", L"Console", L"Convert", L"DateTime", L"DateTimeOffset",
    L"Decimal", L"Delegate", L"Dictionary", L"Double", L"Enumerable", L"Environment",
    L"EventHandler", L"Exception", L"FileStream", L"Func", L"Guid", L"HashSet", L"HttpClient",
    L"IApplicationBuilder", L"IAsyncDisposable", L"ICloneable", L"ICollection", L"IComparable",
    L"IConfiguration", L"IDictionary", L"IDisposable", L"IEnumerable", L"IEquatable",
    L"IHostBuilder", L"IList", L"ILogger", L"IReadOnlyCollection", L"IReadOnlyDictionary",
    L"IReadOnlyList", L"IServiceCollection", L"IWebHostBuilder", L"ImmutableArray",
    L"ImmutableList", L"Int16", L"Int32", L"Int64", L"JsonSerializer", L"LinkedList", L"List",
    L"Math", L"Memory", L"MemoryStream", L"Nullable", L"Object", L"ObservableCollection",
    L"Predicate", L"Queue", L"ReadOnlyMemory", L"ReadOnlySpan", L"Regex", L"SByte", L"Single",
    L"SortedDictionary", L"SortedList", L"SortedSet", L"Span", L"Stack", L"Stream",
    L"StreamReader", L"StreamWriter", L"String", L"StringBuilder", L"Task", L"TextReader",
    L"TextWriter", L"TimeSpan", L"Type", L"UInt16", L"UInt32", L"UInt64", L"ValueTask",
}};
static_assert(isSorted(CSHARP_TYPES));

constexpr KeywordTable kCppTypes = makeTable(CPP_TYPES);
constexpr KeywordTable kCsharpControlFlow = makeTable(CSHARP_CONTROL_FLOW);
constexpr KeywordTable kCsharpTypes = makeTable(CSHARP_TYPES);

KeywordTable getKeywordsForLanguage(int lang) {
    switch (lang) {
        case 1: return makeTable(CPP_KEYWORDS);
        case 2: return makeTable(PYTHON_KEYWORDS);
        case 3: return makeTable(JS_KEYWORDS);
        case 4: return makeTable(RUST_KEYWORDS);
        case 5: return makeTable(GO_KEYWORDS);
        case 6: return makeTable(BASH_KEYWORDS);
        case 7: return makeTable(CSHARP_KEYWORDS);
        default: return {nullptr, 0};
    }
}

}  // namespace

int detectLanguage(const std::wstring& lang) {
    std::wstring lower = lang;
    for (auto& c : lower) c = towlower(c);
    if (lower == L"cpp" || lower == L"c++" || lower == L"c" || lower == L"h" || lower == L"hpp" || lower == L"cxx")
        return 1;  // C/C++
    if (lower == L"python" || lower == L"py")
        return 2;  // Python
    if (lower == L"javascript" || lower == L"js" || lower == L"jsx" || lower == L"ts" || lower == L"typescript" || lower == L"tsx")
        return 3;  // JavaScript/TypeScript
    if (lower == L"json")
        return 3;  // JSON reads well under the JS rules (strings, numbers, null)
    if (lower == L"rust" || lower == L"rs")
        return 4;  // Rust
    if (lower == L"go" || lower == L"golang")
        return 5;  // Go
    if (lower == L"bash" || lower == L"shell" || lower == L"sh" || lower == L"zsh")
        return 6;  // Bash/Shell
    if (lower == L"csharp" || lower == L"cs" || lower == L"c#")
        return 7;  // C#
    if (lower == L"sql") return LanguageSql;
    if (lower == L"powershell" || lower == L"ps" || lower == L"pwsh") return LanguagePowerShell;
    if (lower == L"java") return LanguageJava;
    if (lower == L"php") return LanguagePhp;
    if (lower == L"html" || lower == L"htm") return LanguageHtml;
    if (lower == L"xml") return LanguageXml;
    if (lower == L"css") return LanguageCss;
    if (lower == L"yaml" || lower == L"yml") return LanguageYaml;
    if (lower == L"markdown" || lower == L"md") return LanguageMarkdown;
    return 0;  // Unknown
}

void tokenizeLineInto(std::wstring_view line, int language, SyntaxState& state,
                      std::vector<SyntaxToken>& tokens) {
    tokens.clear();
    if (language >= LanguageSql && language <= LanguageMarkdown) {
        std::wstring owned(line);
        tokens = tokenizeExtendedLine(owned, language, state);
        // Rebind views to the caller's line buffer (same offsets/lengths).
        for (auto& t : tokens) {
            if (!t.text.empty()) {
                size_t offset = static_cast<size_t>(t.text.data() - owned.data());
                t.text = line.substr(offset, t.text.size());
            }
        }
        return;
    }
    bool& inBlockComment = state.inBlockComment;
    const KeywordTable keywords = getKeywordsForLanguage(language);
    // Python and Bash comment only with '#': there '//' and '/*' are floor
    // division, URLs, paths and globs.
    const bool slashComments = language != 2 && language != 6;

    size_t i = 0;
    const size_t n = line.length();
    while (i < n) {
        // Handle block comment continuation
        if (inBlockComment) {
            size_t endComment = line.find(L"*/", i);
            if (endComment != std::wstring_view::npos) {
                tokens.push_back({line.substr(i, endComment + 2 - i),
                                  SyntaxTokenType::Comment});
                i = endComment + 2;
                inBlockComment = false;
            } else {
                tokens.push_back({line.substr(i), SyntaxTokenType::Comment});
                return;
            }
            continue;
        }

        wchar_t c = line[i];

        // Skip whitespace
        if (iswspace(c)) {
            size_t start = i;
            while (i < n && iswspace(line[i])) i++;
            tokens.push_back({line.substr(start, i - start), SyntaxTokenType::Plain});
            continue;
        }

        // Line comments
        if (i + 1 < n) {
            if ((slashComments && line[i] == L'/' && line[i + 1] == L'/') ||  // C/C++/JS/Rust/Go
                ((language == 2 || language == 6) && line[i] == L'#')) {      // Python + Bash
                tokens.push_back({line.substr(i), SyntaxTokenType::Comment});
                return;
            }
            // Block comment start
            if (slashComments && line[i] == L'/' && line[i + 1] == L'*') {
                size_t endComment = line.find(L"*/", i + 2);
                if (endComment != std::wstring_view::npos) {
                    tokens.push_back({line.substr(i, endComment + 2 - i),
                                      SyntaxTokenType::Comment});
                    i = endComment + 2;
                } else {
                    tokens.push_back({line.substr(i), SyntaxTokenType::Comment});
                    inBlockComment = true;
                    return;
                }
                continue;
            }
        }
        // Python/Bash single # comment
        if ((language == 2 || language == 6) && c == L'#') {
            tokens.push_back({line.substr(i), SyntaxTokenType::Comment});
            return;
        }

        // C# verbatim strings (@"...") and interpolated strings ($"...")
        if (language == 7 && (c == L'@' || c == L'$')) {
            size_t start = i;
            size_t prefixEnd = i + 1;
            if (prefixEnd < n && (line[prefixEnd] == L'@' || line[prefixEnd] == L'$') && line[prefixEnd] != c) {
                prefixEnd++;
            }
            if (prefixEnd < n && line[prefixEnd] == L'"') {
                bool isVerbatim = (c == L'@' || (prefixEnd > i + 1 && (line[i + 1] == L'@')));
                i = prefixEnd + 1;
                if (isVerbatim) {
                    while (i < n) {
                        if (line[i] == L'"') {
                            if (i + 1 < n && line[i + 1] == L'"') {
                                i += 2;
                            } else {
                                i++;
                                break;
                            }
                        } else {
                            i++;
                        }
                    }
                } else {
                    while (i < n) {
                        if (line[i] == L'\\' && i + 1 < n) {
                            i += 2;
                        } else if (line[i] == L'"') {
                            i++;
                            break;
                        } else {
                            i++;
                        }
                    }
                }
                tokens.push_back({line.substr(start, i - start), SyntaxTokenType::String});
                continue;
            }
        }

        // Strings
        if (c == L'"' || c == L'\'') {
            size_t start = i;
            wchar_t quote = c;
            i++;
            while (i < n) {
                if (line[i] == L'\\' && i + 1 < n) {
                    i += 2;
                } else if (line[i] == quote) {
                    i++;
                    break;
                } else {
                    i++;
                }
            }
            tokens.push_back({line.substr(start, i - start), SyntaxTokenType::String});
            continue;
        }

        // Numbers (including hex)
        if (iswdigit(c) || (c == L'.' && i + 1 < n && iswdigit(line[i + 1]))) {
            size_t start = i;
            if (c == L'0' && i + 1 < n && (line[i + 1] == L'x' || line[i + 1] == L'X')) {
                i += 2;
                while (i < n && iswxdigit(line[i])) i++;
            } else {
                while (i < n && (iswdigit(line[i]) || line[i] == L'.' ||
                       line[i] == L'e' || line[i] == L'E' || line[i] == L'f' || line[i] == L'L')) i++;
            }
            tokens.push_back({line.substr(start, i - start), SyntaxTokenType::Number});
            continue;
        }

        // Identifiers and keywords
        if (iswalpha(c) || c == L'_') {
            size_t start = i;
            while (i < n && (iswalnum(line[i]) || line[i] == L'_')) i++;
            std::wstring_view view = line.substr(start, i - start);

            // Check if it's a function call (followed by parenthesis)
            size_t next = i;
            while (next < n && iswspace(line[next])) next++;
            bool isFunction = (next < n && line[next] == L'(');

            if (language == 7 && kCsharpControlFlow.contains(view)) {
                tokens.push_back({view, SyntaxTokenType::ControlFlow});
            } else if (keywords.size && keywords.contains(view)) {
                tokens.push_back({view, SyntaxTokenType::Keyword});
            } else if (language == 1 && kCppTypes.contains(view)) {
                tokens.push_back({view, SyntaxTokenType::TypeName});
            } else if (language == 7 && kCsharpTypes.contains(view)) {
                tokens.push_back({view, SyntaxTokenType::TypeName});
            } else if (isFunction) {
                tokens.push_back({view, SyntaxTokenType::Function});
            } else if (language == 7 && iswupper(view[0]) && view.length() > 1) {
                tokens.push_back({view, SyntaxTokenType::TypeName});
            } else {
                tokens.push_back({view, SyntaxTokenType::Plain});
            }
            continue;
        }

        // Preprocessor directives (C/C++/C#)
        if ((language == 1 || language == 7) && c == L'#') {
            size_t start = i;
            i++;
            while (i < n && (iswalnum(line[i]) || line[i] == L'_')) i++;
            std::wstring_view view = line.substr(start, i - start);
            if (keywords.size && keywords.contains(view)) {
                tokens.push_back({view, SyntaxTokenType::Keyword});
            } else {
                tokens.push_back({view, SyntaxTokenType::Plain});
            }
            continue;
        }

        // Operators and punctuation
        tokens.push_back({line.substr(i, 1), SyntaxTokenType::Operator});
        i++;
    }
}

std::vector<SyntaxToken> tokenizeLine(const std::wstring& line, int language, SyntaxState& state) {
    if (language >= LanguageSql && language <= LanguageMarkdown)
        return tokenizeExtendedLine(line, language, state);
    std::vector<SyntaxToken> tokens;
    tokenizeLineInto(line, language, state, tokens);
    return tokens;
}

D2D1_COLOR_F getTokenColor(const D2DTheme& theme, SyntaxTokenType ttype) {
    switch (ttype) {
        case SyntaxTokenType::Keyword:     return theme.syntaxKeyword;
        case SyntaxTokenType::String:      return theme.syntaxString;
        case SyntaxTokenType::Comment:     return theme.syntaxComment;
        case SyntaxTokenType::Number:      return theme.syntaxNumber;
        case SyntaxTokenType::Function:    return theme.syntaxFunction;
        case SyntaxTokenType::TypeName:    return theme.syntaxType;
        case SyntaxTokenType::ControlFlow: return theme.syntaxControlFlow;
        case SyntaxTokenType::Operator:    return theme.code;
        default:                           return theme.code;
    }
}

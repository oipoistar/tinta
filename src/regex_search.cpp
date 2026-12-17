#include "regex_search.h"
#include "re2/re2.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unordered_map>

std::string htmlAttribute(const std::string& tag, const std::string& attr) {
    // All callers pass fixed attribute names. Compile each once per parser thread.
    thread_local std::unordered_map<std::string, re2::RE2> patterns;
    auto it = patterns.find(attr);
    if (it == patterns.end()) {
        re2::RE2::Options options;
        options.set_case_sensitive(false);
        it = patterns.try_emplace(attr, attr + R"(\s*=\s*["']([^"']*)["'])", options).first;
    }
    absl::string_view groups[2];
    if (it->second.Match(tag, 0, tag.size(), re2::RE2::UNANCHORED, groups, 2))
        return std::string(groups[1]);
    return {};
}

namespace {
std::string utf8(std::wstring_view text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), bytes.data(), n, nullptr, nullptr);
    return bytes;
}

// Walk disjoint spans once. Counting lead bytes avoids a per-document
// offset table. Supplementary characters occupy two UTF-16 code units.
size_t units(absl::string_view bytes) {
    size_t n = 0;
    for (unsigned char c : bytes) n += (c < 0x80 || c >= 0xc0) + (c >= 0xf0);
    return n;
}

// Keep startpos relative to the original input. Matching successive
// suffixes would make every suffix a new beginning of line or word.
template<class Visit>
void scan(const re2::RE2& re, absl::string_view text, int slots, Visit visit) {
    absl::string_view groups[10];
    size_t next = 0, last = std::string::npos;
    while (next <= text.size() &&
           re.Match(text, next, text.size(), re2::RE2::UNANCHORED, groups, slots)) {
        const size_t start = groups[0].data() - text.data();
        next = start + groups[0].size();
        // Like RE2's GlobalReplace, ignore an empty hit touching the
        // preceding match. Always advance by a whole Unicode character.
        if (next != last && !visit(start, next, groups)) break;
        last = next;
        if (groups[0].empty()) {
            if (next == text.size()) break;
            do { ++next; } while (next < text.size() && (text[next] & 0xc0) == 0x80);
        }
    }
}

// Translate the editor's $1 and $$ to RE2's rewrite syntax. Leave
// backslash-number and doubled backslash for RE2 to validate and expand.
std::string rewriteString(std::wstring_view format) {
    std::string out, bytes = utf8(format);
    for (size_t i = 0; i < bytes.size(); ++i) {
        char c = bytes[i];
        if (i + 1 < bytes.size()) {
            char d = bytes[i + 1];
            if (c == '$' && d == '$') { out += '$'; ++i; continue; }
            if (c == '$' && d >= '0' && d <= '9') c = '\\';
            if (c == '\\') {
                if (d == 'n') out += '\n';
                else if (d == 't') out += '\t';
                else { out += '\\'; out += d; }
                ++i;
                continue;
            }
        }
        out += c;
    }
    return out;
}
} // namespace

SearchRegex::SearchRegex(std::wstring pattern) : query(std::move(pattern)) {
    // A byte match can split a UTF-8 character, even inside a capture.
    for (size_t i = 0; i + 1 < query.size(); ++i)
        if (query[i] == L'\\' && query[++i] == L'C') return;
    re2::RE2::Options options;
    options.set_case_sensitive(false);
    options.set_log_errors(false);
    re = std::make_unique<re2::RE2>("(?m)" + utf8(query), options);
}

SearchRegex::~SearchRegex() = default;
bool SearchRegex::valid() const { return re && re->ok(); }

bool SearchRegex::contains(std::wstring_view text) const {
    const auto bytes = utf8(text);
    return re->Match(bytes, 0, bytes.size(), re2::RE2::UNANCHORED, nullptr, 0);
}

void SearchRegex::find(std::wstring_view text, const std::function<void(size_t, size_t)>& hit) const {
    const auto bytes = utf8(text);
    size_t prev = 0, pos = 0;
    scan(*re, bytes, 1, [&](size_t start, size_t end, const absl::string_view* groups) {
        pos += units(absl::string_view(bytes.data() + prev, start - prev));
        const size_t length = units(groups[0]);
        hit(pos, length);
        pos += length;
        prev = end;
        return true;
    });
}

bool SearchRegex::replace(std::wstring_view text, size_t first, size_t count,
                          std::wstring_view format, std::wstring& result, size_t& caret) const {
    const std::string rewrite = rewriteString(format);
    std::string error;
    if (!re->CheckRewriteString(rewrite, &error)) return false;
    const int slots = 1 + re2::RE2::MaxSubmatch(rewrite);
    const auto bytes = utf8(text);
    std::string out;
    size_t index = 0, prev = 0;
    scan(*re, bytes, slots, [&](size_t start, size_t end, const absl::string_view* groups) {
        if (index++ < first) return true;
        if (index > first + 1) out.append(bytes, prev, start - prev);
        if (!re->Rewrite(&out, rewrite, groups, slots)) return false;
        if (index == first + 1) caret = units(out);
        prev = end;
        return --count != 0;
    });
    if (count || out.size() > INT_MAX) return false;
    const int n = MultiByteToWideChar(CP_UTF8, 0, out.data(), (int)out.size(), nullptr, 0);
    result.resize(n);
    if (n) MultiByteToWideChar(CP_UTF8, 0, out.data(), (int)out.size(), result.data(), n);
    return true;
}

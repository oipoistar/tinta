#pragma once
#include <functional>
#include <memory>
#include <string>
#include <string_view>

std::string htmlAttribute(const std::string& tag, const std::string& attr);

namespace re2 { class RE2; }

// Immutable once compiled. The folder worker can keep its own reference
// while the Find field changes or closes on the UI thread.
class SearchRegex {
public:
    explicit SearchRegex(std::wstring pattern);
    ~SearchRegex();
    const std::wstring query;
    bool valid() const;
    bool contains(std::wstring_view text) const;
    void find(std::wstring_view text, const std::function<void(size_t, size_t)>& hit) const;

    // Keep the entire scope as context for anchors and word boundaries.
    // Return only the changed span, ready for one undo entry.
    bool replace(std::wstring_view text, size_t first, size_t count,
                 std::wstring_view format, std::wstring& result, size_t& caret) const;
private:
    std::unique_ptr<re2::RE2> re;
};

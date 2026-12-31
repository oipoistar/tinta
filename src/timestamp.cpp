#include "timestamp.h"

#include "utils.h"

#include <algorithm>

namespace {

std::wstring dateText(const wchar_t* locale, DWORD flags, const SYSTEMTIME& when, const wchar_t* picture) {
    const int size = GetDateFormatEx(locale, flags, &when, picture, nullptr, 0, nullptr);
    if (size <= 1) return {};
    std::wstring text((size_t)size, L'\0');
    if (GetDateFormatEx(locale, flags, &when, picture, text.data(), size, nullptr) != size) return {};
    text.pop_back();  // the terminator
    return text;
}

std::wstring timeText(const wchar_t* locale, DWORD flags, const SYSTEMTIME& when, const wchar_t* picture) {
    const int size = GetTimeFormatEx(locale, flags, &when, picture, nullptr, 0);
    if (size <= 1) return {};
    std::wstring text((size_t)size, L'\0');
    if (GetTimeFormatEx(locale, flags, &when, picture, text.data(), size) != size) return {};
    text.pop_back();
    return text;
}

}  // namespace

std::wstring timestampText(const std::wstring& format, const SYSTEMTIME& when, const wchar_t* locale) {
    if (format == L"short") {
        return dateText(locale, DATE_SHORTDATE, when, nullptr) + L" " +
               timeText(locale, TIME_NOSECONDS, when, nullptr);
    }
    if (format == L"long") return dateText(locale, DATE_LONGDATE, when, nullptr);
    // Windows writes dates and times with a function each. The time goes
    // into the date's picture as quoted text, so that one call writes the
    // date's parts together: a month beside its day takes the form the
    // language gives it there.
    std::wstring picture, text;
    bool dated = false, named = false;
    auto quoteText = [&] {
        if (text.empty()) return;
        picture += L'\'';
        for (wchar_t c : text) picture.append(c == L'\'' ? 2 : 1, c);
        picture += L'\'';
        text.clear();
    };
    for (size_t i = 0; i < format.size();) {
        const wchar_t c = format[i];
        if (c == L'\'') {
            // Text of the format's own, up to the closing quote; a doubled
            // quote in it is one that is written
            for (++i; i < format.size(); ++i) {
                if (format[i] == L'\'') {
                    if (i + 1 >= format.size() || format[i + 1] != L'\'') break;
                    ++i;
                }
                text += format[i];
            }
            ++i;
            continue;
        }
        const size_t end = std::min(format.find_first_not_of(c, i), format.size());
        const std::wstring run = format.substr(i, end - i);
        if (c == L'd' || c == L'M' || c == L'y' || c == L'g') {
            quoteText();
            picture += run;
            dated = true;
            named = named || c == L'g' || (c != L'y' && run.size() > 2);
        } else if (c == L'h' || c == L'H' || c == L'm' || c == L's' || c == L't') {
            text += timeText(locale, 0, when, run.c_str());
        } else {
            text += run;
        }
        i = end;
    }
    if (!dated) return text;
    quoteText();
    // Names of days and months are the region's. A date in numbers alone is
    // the calendar files are sorted by, wherever Windows counts other years
    return dateText(named ? locale : LOCALE_NAME_INVARIANT, 0, when, picture.c_str());
}

std::wstring timestampNow(const App& app) {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::wstring text = timestampText(toWide(app.timestampFormat), now);
    // A format that writes nothing (none at all, or AM/PM where Windows has
    // no words for them) leaves the key its usual date and time
    if (text.empty()) text = timestampText(toWide(TIMESTAMP_FORMATS[0]), now);
    return text;
}

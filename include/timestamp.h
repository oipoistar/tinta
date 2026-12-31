#ifndef TINTA_TIMESTAMP_H
#define TINTA_TIMESTAMP_H

#include "app.h"

#include <windows.h>
#include <string>

// The date and time a key writes while editing (#378), as Notepad's F5 does.
//
// A format is a picture in Windows' own letters, the date and the time in
// one: "yyyy-MM-dd HH:mm" writes 2026-12-30 15:24. Text of its own stands in
// 'quotes'. "short" is the short date and the time, and "long" the long
// date, as Windows' region settings write them.
inline constexpr const char* TIMESTAMP_FORMATS[] = {  // the ones Settings offers
    "yyyy-MM-dd HH:mm", "yyyy-MM-dd", "HH:mm", "short", "long",
};
inline constexpr int TIMESTAMP_FORMAT_COUNT = 5;

std::wstring timestampText(const std::wstring& format, const SYSTEMTIME& when,
                           const wchar_t* locale = LOCALE_NAME_USER_DEFAULT);
// This moment in the format picked, and what to insert: never empty
std::wstring timestampNow(const App& app);

#endif // TINTA_TIMESTAMP_H

#include "command_line.h"

std::vector<std::wstring> splitCommandLine(const wchar_t* commandLine) {
    std::vector<std::wstring> args;
    if (!commandLine) return args;
    const wchar_t* s = commandLine;
    auto blank = [](wchar_t c) { return c == L' ' || c == L'\t'; };

    // The program's name ends at the next quote when it starts with one,
    // and at the first blank when it does not; a backslash is a backslash.
    // A line that starts with a blank has an empty name
    std::wstring arg;
    if (*s == L'"') {
        ++s;
        while (*s) {
            if (*s == L'"') {
                ++s;
                break;
            }
            arg.push_back(*s++);
        }
    } else {
        while (*s && !blank(*s)) arg.push_back(*s++);
    }
    args.push_back(arg);
    while (blank(*s)) ++s;
    if (!*s) return args;

    // The arguments. 2n backslashes before a quote are n backslashes and
    // the quote opens or closes a quoted stretch; 2n+1 are n backslashes and
    // a quote in the text. Of quotes in a row, every third is in the text
    // (so "" inside a quoted stretch is a quote and ends the stretch)
    arg.clear();
    int quotes = 0;        // 1 inside a quoted stretch
    size_t slashes = 0;    // backslashes just before this character
    bool open = true;      // an argument is being read
    while (*s) {
        if (blank(*s) && quotes == 0) {
            args.push_back(arg);
            arg.clear();
            slashes = 0;
            do {
                ++s;
            } while (blank(*s));
            open = *s != 0;
        } else if (*s == L'\\') {
            arg.push_back(*s++);
            ++slashes;
        } else if (*s == L'"') {
            if ((slashes & 1) == 0) {
                arg.resize(arg.size() - slashes / 2);
                ++quotes;
            } else {
                arg.resize(arg.size() - slashes / 2 - 1);
                arg.push_back(L'"');
            }
            ++s;
            slashes = 0;
            while (*s == L'"') {
                if (++quotes == 3) {
                    arg.push_back(L'"');
                    quotes = 0;
                }
                ++s;
            }
            if (quotes == 2) quotes = 0;
        } else {
            arg.push_back(*s++);
            slashes = 0;
        }
    }
    if (open) args.push_back(arg);
    return args;
}

#ifndef TINTA_COMMAND_LINE_H
#define TINTA_COMMAND_LINE_H

#include <string>
#include <vector>

// A process's command line as its arguments, split the way Windows'
// CommandLineToArgvW splits it, without loading shell32.dll for it: the
// program's name first, by its own rule (to the closing quote, or to the
// first blank), then the arguments with their backslashes and quotes.
// tests/command_line_tests.cpp holds it to the real function.
std::vector<std::wstring> splitCommandLine(const wchar_t* commandLine);

#endif

#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Appearance uses the parser's character set, including fullwidth punctuation. */
int tinta_has_cjk_utf8(const char* text, size_t size);
int tinta_has_cjk_utf16(const wchar_t* text, size_t size);

#ifdef __cplusplus
}
#endif

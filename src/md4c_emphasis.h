/* Included in the pinned UTF-8 md4c translation unit by CMake (#360). */
#include "emphasis.h"
#include "emphasis_tables.inc"

static int tinta_cjk(unsigned c)
{
    size_t lo = 0, hi = sizeof(tinta_cjk_ranges) / sizeof(tinta_cjk_ranges[0]);
    if(c < 0x1100) return 0;
    while(lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if(c < tinta_cjk_ranges[mid][0]) hi = mid;
        else if(c > tinta_cjk_ranges[mid][1]) lo = mid + 1;
        else return 1;
    }
    return 0;
}

static int tinta_closing_punctuation(unsigned c)
{
    size_t lo = 0, hi = sizeof(tinta_close_punctuation) / sizeof(tinta_close_punctuation[0]);
    if(c < 128) return c == ')' || c == ']' || c == '}';
    while(lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if(c < tinta_close_punctuation[mid]) hi = mid;
        else if(c > tinta_close_punctuation[mid]) lo = mid + 1;
        else return 1;
    }
    return 0;
}

/* Called only between punctuation and a non-space, non-punctuation character.
 * Let the normal pairing and rule of three handle the newly eligible runs.
 * Language preferences never enter the parser. */
static int tinta_relax_stars(MD_CTX* ctx, OFF beg, OFF off, OFF after, OFF end, int closing)
{
    unsigned left = md_decode_utf8_before__(ctx, off);
    unsigned right = md_decode_utf8__(STR(after), end - after, NULL);
    /* Outside CJK, accept closing brackets, final quotes and colons.
     * Currency symbols and opening brackets inside nested emphasis stay literal. */
    if(closing && (left == ':' || tinta_closing_punctuation(left))) return 1;

    /* Text and ideographic variation selectors belong to the preceding
     * character. Never cross a line boundary. U+FE0F requests emoji. */
    if(left >= 0xFE00 && left <= 0xFE0E && off - beg > 3)
        left = md_decode_utf8_before__(ctx, off - 3);
    else if(left >= 0xE0100 && left <= 0xE01EF && off - beg > 4)
        left = md_decode_utf8_before__(ctx, off - 4);
    return tinta_cjk(left) || tinta_cjk(right);
}

int tinta_has_cjk_utf8(const char* text, size_t size)
{
    size_t i;
    for(i = 0; i < size; ++i) {
        unsigned c;
        /* All candidates are at least three bytes long. */
        if((unsigned char)text[i] < 0xE0) continue;
        c = md_decode_utf8__(text + i, (SZ)(size - i > 4 ? 4 : size - i), NULL);
        if(c != 0x3000 && tinta_cjk(c)) return 1;
    }
    return 0;
}

int tinta_has_cjk_utf16(const wchar_t* text, size_t size)
{
    size_t i;
    for(i = 0; i < size; ++i) {
        unsigned c = text[i];
        if(c >= 0xD800 && c <= 0xDBFF && i + 1 < size &&
           text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF) {
            c = 0x10000 + ((c - 0xD800) << 10) + (text[++i] - 0xDC00);
        }
        if(c != 0x3000 && tinta_cjk(c)) return 1;
    }
    return 0;
}

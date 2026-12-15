/* Included in the pinned UTF-8 md4c translation unit by CMake (#360). */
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

/* md4c calls this only for an asterisk run with punctuation on one side
 * and a non-space, non-punctuation character on the other. Decide locally
 * so that a CJK passage never changes unrelated runs in the same file.
 * md4c still pairs the delimiters and applies the rule of three. */
static int tinta_cjk_boundary(MD_CTX* ctx, OFF beg, OFF off, OFF after, OFF end)
{
    unsigned left, right;
    SZ size;
    if((unsigned char)CH(off - 1) < 0x80 && (unsigned char)CH(after) < 0x80)
        return 0;

    left = md_decode_utf8_before__(ctx, off);
    /* Text and ideographic variation selectors belong to the preceding
     * character. Never cross a line boundary. U+FE0F requests emoji. */
    if(left >= 0xFE00 && left <= 0xFE0E && off - beg > 3)
        left = md_decode_utf8_before__(ctx, off - 3);
    else if(left >= 0xE0100 && left <= 0xE01EF && off - beg > 4)
        left = md_decode_utf8_before__(ctx, off - 4);

    if(tinta_cjk(left)) return 1;
    right = md_decode_utf8__(STR(after), end - after, &size);
    after += size;
    /* A wide text symbol followed by VS16 is an emoji on this side too. */
    return tinta_cjk(right) && (end - after < 3 ||
        md_decode_utf8__(STR(after), end - after, NULL) != 0xFE0F);
}

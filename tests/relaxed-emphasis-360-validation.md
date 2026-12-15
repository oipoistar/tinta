# Relaxed emphasis in Chinese, Japanese and Korean (#360)

This is the record of the earlier opt-in implementation at `ee066c3`.
The switch has since been removed. See [automatic CJK emphasis](cjk-emphasis-360-validation.md)
for current behavior and validation.

Windows x64 Release, comparing the local replacement with [0b4d658](https://github.com/oipoistar/tinta/commit/0b4d658c295bb0f1d211ecdc75c6e4f18a65b04d).
All launches used portable copies under the ignored build directory with private settings.

## Try it

1. Open [the English document](fixtures/settings-scale.md) with English menus.
   Appearance goes straight from Strict line breaks to Fold sections.
2. Open [the original mixed document](https://github.com/oipoistar/tinta/blob/ee066c3dd9237ebd111967273ecdae17b893af83/tests/fixtures/relaxed-emphasis.md). Turn on Relaxed emphasis
   between those two rows. Look at the Japanese quotes, Chinese parentheses,
   Korean suffixes, italic text and the table. The code fence keeps its stars.
3. Return to the English document. The row disappears but the preference still
   applies globally. A Chinese, Japanese or Korean interface always shows the row.
   The reader checks the source on demand and the editor checks unsaved text.
   This is a character check, so a fullwidth bracket alone can show the switch.
4. Turn the switch off in the mixed document. Ordinary CommonMark emphasis
   returns immediately. No source bytes change.

## Reference comparisons

The HTML export of each portable executable was checked for text and nesting of
`em` and `strong`. Each input was a separate paragraph. This measures the opt-in
extension. The experimental cases are separate from the published CommonMark suite.

| Examples | Default | Previous relaxed | New relaxed |
| --- | ---: | ---: | ---: |
| [cmark CJK](https://github.com/commonmark/cmark/blob/1c2e49a9e108ef2ee8ef29dd773ede4a1e8dbdf5/test/cjkemphasis.txt) | 15/86 | 45/86 | 86/86 |
| [CommonMark proposal #839](https://github.com/commonmark/commonmark-spec/pull/839/files) at `62a8e0b` | 4/14 | 6/14 | 14/14 |
| [Tinta #360](https://github.com/oipoistar/tinta/issues/360) | 0/6 | 6/6 | 6/6 |

A scratch driver linked the built `md4c.lib` to md4c's HTML renderer. With the new
option enabled, the normalized HTML matched all three reference sets above.
With both switch positions it matched all 132 emphasis examples (350–481) in
[CommonMark 0.31.2](https://spec.commonmark.org/0.31.2/).
Across all 652 spec inputs the HTML was byte-identical with the option off and
on, both with plain md4c flags and Tinta's extension flags. That comparison
measures changes between modes. It does not establish full spec conformance.

The tests cover opening and closing stars, nested emphasis, links, literal code,
escapes, underscores, whitespace, emoji and footnotes. U+FE00 through U+FE0E
and U+E0100 through U+E01EF let the preceding base character decide the boundary.
U+FE0F keeps its emoji behavior. Tinta also accepts closing brackets, final quotes
and the ASCII colon before closing stars, preserving `**Fin!»**suite` and the issue
examples. Regenerating the Unicode table with `regex==2024.9.11` reproduced it
byte for byte. Building Tinta does not require the Python package.

## Local checks

- The final Release suite passed 94/94 in 134.04 s. The separate clipboard-preserving
  `notification_setting` runner passed. The two unrelated clipboard-writing tests
  `copy_file_path` and `code_block_layout` were excluded.
- `settings_layout` and `code_wrap` checked geometry and visibility across English,
  German, French, Italian, Russian, Chinese, Japanese and Korean. Switching files,
  replacing the unsaved buffer, returning to the reader, reparse and persistence
  were exercised. An early reader test encoded invisible characters incorrectly.
  Explicit UTF-8 bytes fixed the test data.
- Inspected Paper at 1000 px and Midnight at 360 px in the reader, wide English
  Appearance over mixed text, narrow English and Chinese Appearance over English,
  and a Paper print page. The mixed fixture generated HTML, DOCX, PDF and one
  print page in each of Paper, Midnight and Paper with the switch off.
  Checked HTML markup, Word XML, PDF signatures and source bytes. Screenshots
  and exports stayed in `build/`.
- In separate builds, removing either CJK boundary, either selector range, the
  emoji exclusion, the colon, the bracket check or the French final quote case
  each failed `reading_options`. Restoring broad punctuation matching broke nested
  emphasis. Removing the interface check, file invalidation, editor revision
  check or conditional row measurement each failed `settings_layout`. All 13
  altered builds failed their intended checks.

## Size and first frame

Release grew from 5,425,664 to 5,429,248 bytes (+3,584). Instrumented builds,
31 fresh portable launches per case per build, median times in milliseconds.
Layout hashes and text-run counts agreed in each pair.

| Open | Previous | New |
| --- | ---: | ---: |
| Start page | 44.468 | 42.557 |
| Small file | 41.749 | 42.302 |
| README | 45.868 | 45.870 |

These are local first-frame checks with default settings. No cold disk cache,
memory benchmark, live IME typing, external Word or PDF viewer, Store package
or hosted CI run was tested. The experimental installation script was absent.
The tested executable was installed directly with a verified backup and an
unchanged settings hash.

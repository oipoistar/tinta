# Automatic CJK emphasis (#360)

Local Windows x64 Release checks against [ee066c3](https://github.com/oipoistar/tinta/commit/ee066c3dd9237ebd111967273ecdae17b893af83)
with its previous default. Tests used portable copies and private settings.
The earlier [opt-in experiment](relaxed-emphasis-360-validation.md) included
a broader punctuation rule that could turn a filename glob into italics.

## Behavior

Open [the mixed document](fixtures/cjk-emphasis.md) in any interface language.
Japanese quotations, Chinese parentheses and Korean suffixes work with single,
double and triple asterisks. Only the characters beside each run matter.
Fullwidth and halfwidth CJK punctuation can qualify even in Latin text.
The menu symbol, emoji, underscores and fenced code retain their usual behavior.
The filename `*[0-9]*report.csv` keeps its stars even beside a Japanese sentence.

The one Chinese example in [#360](https://github.com/oipoistar/tinta/issues/360)
now works out of the box. All five ASCII examples intentionally retain their
literal stars to preserve ordinary Markdown behavior. The old Appearance row,
language scan, parser flag and preference have been removed.

## Results

- The parser and HTML exports matched [86/86 cmark examples](https://github.com/commonmark/cmark/blob/1c2e49a9e108ef2ee8ef29dd773ede4a1e8dbdf5/test/cjkemphasis.txt)
  and [14/14 proposal examples](https://github.com/commonmark/commonmark-spec/pull/839/files)
  at `62a8e0b`. The exports compared text and nesting of `em` and `strong` in
  English, Japanese, Chinese and Korean interfaces.
- A temporary driver linked to each build's md4c library found identical HTML
  for all 652 [CommonMark 0.31.2](https://spec.commonmark.org/0.31.2/) inputs
  with both plain flags and Tinta's extensions. The new parser also matched
  all 132 expected emphasis outputs (350–481). The 652 comparison measures
  compatibility with the earlier build, not full spec conformance.
- The same driver compared 11,102 distinct generated inputs using non-CJK
  words, punctuation, currency, emoji, globs and one to three stars under
  Tinta's flags. Zero differences. An earlier draft treated ☰ and emoji-style
  〰️ as CJK because they are wide. Script and punctuation checks plus the
  emoji selector guard fixed those cases.
- All 94 standard checks passed in 136.01 seconds. The clipboard-preserving
  `notification_setting` runner passed separately. The unrelated clipboard-writing
  `copy_file_path` and `code_block_layout` checks stayed excluded.
- `settings_layout` and `code_wrap` verified the original Appearance layout
  across eight languages. Inspected narrow Chinese Appearance, the 1000 px
  Paper reader, the 360 px Midnight reader and the Paper print page.
- Verified HTML markup, Word XML across text runs, PDF signatures, source bytes
  and a single print page for the final fixture in six configurations. English
  HTML was byte-identical with no preference, `relaxedEmphasis=0` or
  `relaxedEmphasis=1`. Repeated `reading_options` after shortening the fixture.
- All 11 isolated regressions failed their checks as intended. Removing either
  CJK boundary, either variation selector range, either emoji guard or the
  entire rule broke `reading_options`. So did allowing the menu symbol, broad
  closing punctuation or file-wide activation. Restoring an extra row in the
  layout broke `settings_layout`. The left emoji test was refined so the far
  delimiter can close independently.

## Size and first frame

The executable shrank from 5,429,248 to 5,425,664 bytes. Medians in milliseconds
from 31 fresh launches per case per instrumented build follow. Layout hashes
and text-run counts agreed in each pair.

| Open | Previous default | Automatic |
| --- | ---: | ---: |
| Start page | 43.793 | 44.419 |
| Small file | 42.416 | 42.873 |
| README | 47.649 | 48.304 |

## Limits and follow-up

Both the previous and current build produced a blank second print page when the
test document filled almost the entire sheet. To reproduce, insert the paragraph
`Look for bold and italic text beside punctuation, without extra spaces.` and
a level-two `Notes` heading between the title and the list. The final fixture
omits that introduction. The print paginator is unchanged.

No hosted CI, external Word or PDF viewer, Store package, cold disk-cache test
or memory benchmark was run. The Experimental installer was absent. The
executable was replaced directly, with verified backup and settings hashes.

# Character references (#352)

Validated on Windows 11 Enterprise build 26200 with MSVC 14.52, x64 Release,
on 2026-12-09.

## What was reported

`&emsp;` (and `&ensp;`, `&thinsp;`, `&copy;`, `&reg;`, `&mdash;`,
`&#8195;`, `&#x2003;`) stood in the reading view as typed. A table of
contents indented with `&emsp;` showed the reference before each entry.
`&nbsp;` and `&amp;` worked.

## What it was

md4c reads every character reference HTML has, by name or by number, and
hands each to Tinta as an entity. Tinta translated five of them (`&lt;`
`&gt;` `&amp;` `&quot;` `&nbsp;`) and wrote the rest as they came. Raw HTML
had a decoder of its own with numbers and six names.

## What changed

- md4c's table of HTML's 2,125 names (`entity.c`, which md4c ships for its
  HTML renderer) is built into the md4c library, and one decoder in
  `markdown.cpp` reads a reference by name or by number for Markdown text
  and raw HTML alike.
- A number naming no character (0, a surrogate, past U+10FFFF) and a
  control character other than tab and line ends is U+FFFD, as CommonMark
  has it; Tinta's own stand-ins (`\x02`-`\x04`) can no longer be written
  as numbers.
- A `~`, `=` or `^` written as a number is text, as an escaped one is:
  `&#61;&#61;x&#61;&#61;` highlights nothing.
- `&nbsp;` is as it was: a plain space in Markdown text, a no-break space
  in raw HTML.
- A name HTML does not have (`&foo;`), inline code and fenced blocks stay
  as written.

## Fixture

`fixtures/html-entities-352.md`: the report's table of contents with
`&emsp;` before links (one with emphasis in it), every space reference,
signs, arrows, math, Greek, a two-code-point name, references in bold,
italic, a link, a nested list and a quote, unknown names, invalid numbers,
signs written as numbers, inline code, a fenced block and a raw HTML table.

## Checked

- `char_refs` (`input_tests --char-ref-tests`): 17 snippets parsed to their
  text (each space, signs, the longest name, a two-code-point name, an
  emoji by number, invalid numbers, a stand-in number, unknown names,
  emphasis, inline code, a fenced block), `&nbsp;` unchanged, signs written
  as numbers opening no highlight, sub- or superscript, and raw HTML. The
  fixture is laid out at 1000 and 360 px in Paper and Midnight: the page
  text holds `A`, U+2003, `B`, the copyright sign and the indented table
  entries, and no `&emsp;` as written. The HTML export holds the characters
  and escapes an unknown name as text; the Word export is written.
- `html_tables`: its raw-HTML cell case now expects `&copy;` as the sign,
  where it pinned the reference as written.
- The full test suite, 96 tests. Run 8 at a time, five window and
  clipboard tests (`find_bar`, `search_input_focus`, `wrapped_cursor_navigation`,
  `reopen_closed_tab`, `deleted_tab`) failed on focus and timing; run
  alone, as they are meant to be, they pass, and so do the other 91.
- The reporter's document (`A&emsp;B`, `&copy;`, `&#8195;`, the table of
  contents) opened in the built `tinta.exe`: every reference is drawn as
  its character.

## Limitations

- A link's URL and an image's path are taken as written: `&amp;` in a URL
  is not decoded (md4c marks it; a later change could read it the same way).
- Signs other than `~ = ^` written as numbers are still read by Tinta's
  own passes (a `&#58;smile&#58;` is an emoji shortcode).

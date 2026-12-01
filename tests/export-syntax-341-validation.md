# Code colours in the HTML export (#341)

Validated on Windows 11 Pro build 26300 with MSVC 19.51, x64 Release, on
2026-12-02.

## What was reported

With a CSS theme of the user's (GitHub Dark Default), an exported HTML page
had the theme's colours and no syntax colours in its code blocks, while the
reading view had them.

## What it was

The export never coloured code, under any theme: a fenced block was written
as `<pre><code class="language-yaml">` and its text. A theme's sheet was
embedded with its `.token.keyword` rules, and nothing in the page had those
classes. It showed with a user's theme because that is where one looks.

## What changed

- A fenced block in a language the page colours goes through the lexer the
  page uses, line by line, and each token is written in a span of the class
  a CSS theme colours it by: `token keyword`, `string`, `comment`,
  `number`, `function`, `class-name` (types) and `control`. Plain text and
  operators get no span. Neighbouring tokens of one class share a span, and
  no span runs over a line's end.
- The export's own style block gives each class the colour the page draws
  it in (`.token.keyword{color:#8b4513;}` and so on), from the theme as it
  is applied: a built-in theme, a `themes.ini` theme or a CSS theme. A CSS
  theme's sheet follows it in the page, as before, with its own rules.
- The text of a block is what it was, character for character. A block
  with no language, or one the page has no colours for, is written exactly
  as before. Mermaid and PlantUML blocks are still diagrams.

## Fixture

`fixtures/export-syntax-341.md`: YAML as in the report, C++ with a comment
over three lines and signs that need escaping, Python, HTML (whose own tags
must stay text), C# for its control flow, a language without colours, a
block with no language, blocks inside a quote and a list item, inline code,
a table and a Mermaid diagram.

## Automated checks

**`export_syntax`** (`export_syntax_tests.cpp`, 163 checks). The fixture
is exported under Paper, under Midnight and under a CSS theme written into
the test's `themes` folder with token colours of its own:

- all nine code blocks are in the export and the Mermaid one is a diagram;
- each block without its spans is the block's code, escaped, character for
  character;
- every span opens and closes on one line, none inside another, each of a
  known class;
- the seven blocks in coloured languages have spans; the other two are
  byte for byte what they were;
- the YAML comment, number and string, the three lines of the C++ comment
  (and nothing in it taken for code), C++ keywords, functions, types and
  numbers, C# control flow, Python keywords and strings, and the HTML
  comment have their classes; `<`, `>` and `&` inside a token are escaped;
- the style block gives each of the seven classes the colour
  `getTokenColor` gives the page, and the page's runs for `template` and
  for the YAML comment have those colours;
- under the user's theme the page takes `#ff00aa`, `#00aa55` and `#ffaa00`
  from the sheet and the export has them, before the sheet's own rules;
- inline code is as it was.

**Take-outs**: each of seven parts taken out in turn fails the test (list
at the end).

## Checked in the built program

- `tinta export-syntax-341.md --exporthtml out.html` from a portable copy
  of v4.1.3 and of this build: the nine blocks have the same text in both
  once the spans are taken out; v4.1.3's page has no token span and this
  build's has 68, and the seven colour rules.
- HTML export of 216 documents (every `.md` under `tests/fixtures`, `docs`,
  README, THEMES and CHANGELOG) by v4.1.3 and by this build: every one is
  v4.1.3's byte for byte once the seven rules and the token spans are taken
  out; 100 of them have coloured code.
- `html_spans` had a check that looked for a fence's escaped HTML in one
  piece; it now looks under the spans, and that the HTML is not live.
- Not opened in a browser here. That a browser colours the spans follows
  from the rules being in the page; the reporter's theme was not at hand.

## What remains

- The Word export still writes code in one colour.
- The colours are the lexer's: a Python string over several lines is
  coloured on its first and last line only, on the page and in the export
  alike.
- A theme imported from Typora or Obsidian is coloured where its token
  rules were translated on import (`css_import.cpp`); the export now has
  the colours the page ended up with either way.

## Take-outs

With the part taken out, the test fails; with all of them back it passes
(`out/audit/mutate_issues.py`).

- Tokens are in spans
- No span runs over a line's end
- A token's signs are escaped
- A comment goes on over lines
- The export has the tokens' colours
- Types are class-name
- Control flow has its own class

Not in the list, because taking them out changes nothing the lexers of today
can show: the text between two tokens and after the last one is written
too (every lexer covers its whole line), and a block in no known language
skips the lexer (which would give it back whole).

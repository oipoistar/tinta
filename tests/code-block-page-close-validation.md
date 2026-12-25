# A box cut by a page break closes on both pages (#379)

Validated on Windows with the Release build on 2026-12-26, on `701f96e`.

## What was wrong

Since pages are clipped to their stretch
([code-block-page-break-validation.md](code-block-page-break-validation.md)),
a code block cut by a page break stopped at the cut: its card ran to the
foot of the text with no bottom edge, no lower corners and no padding under
the last row, and came down from the top of the next page the same way, its
first row against the top of the text. A short block was cut as readily as a
long one, so a five-row block could leave one row at the foot of a page and
four on the next.

Seen in the PDF export of a document with a Python regression summary in a
`text` fence, and reproduced with `tinta.exe --printpages` on
[code-block-page-close.md](fixtures/code-block-page-close.md) with the
sources before this change (`b9f4708`): the summary's card on page 2 ran
open into the foot of the text and opened page 3 without an edge.

## What changed

- **A cut box closes and opens with its padding** (`cutPadding`,
  `cutWithin`, `drawDocumentRange` in `src/print.cpp`), as CSS's
  `box-decoration-break: clone` draws it. The page above the cut ends the
  card under the last row with the card's own bottom padding, border and
  corners; the next page starts the card at the top of the text with its top
  padding, then the first row. The padding comes out of the page's text area:
  a page with a cut box breaks one row sooner when the padding would not fit,
  and the next page's first stretch is shorter by the top padding. Nothing is
  drawn in the margins. A padding over 16 px is a theme's design, not a
  margin, and only 16 px of it is repeated.
- **At least two rows on either side** (`breakAfter`). A cut through a box
  that would leave one row on a page moves up: to the box's top when one row
  would stay above it, so the box goes to the next page whole, and to the row
  before the last when one would go below it. A box of three rows or fewer
  is never cut. Two is the initial value of CSS's `orphans` and `widows`.
- A box is what `boxEdges` already took for one: a painted rectangle with
  lines of text inside it, as a code block's card, a callout's tint or a
  table row's band. A chip or mark set in a line of text breaks with its
  line as before. Two columns follow the same rules in each column.
- The reading view, the editor's preview and a sheet's card peek draw
  through `drawDocumentRange` too; they do not close cut boxes (the
  argument is off for them), so nothing changes there.

## Checks

- `print_and_word_export` (`tests/print_export_tests.cpp`):
  - every page's clip starts at the top margin, holds its stretch and at
    most 16 px of padding on each side, and ends inside the bottom margin;
  - at every cut through the seventy-row block, in two themes and two
    margins: the card runs to the cut, closes under it with painted padding
    and no ink of a row, nothing of it is drawn under its closing edge, and
    the next page opens with the card's padding and no ink over the first
    row;
  - on the page-edge fixture's four-row block, a foot in the second or
    third row sends the block to the next page whole, a foot in the last row
    or the bottom padding breaks before the row before the last; the other
    cases break where they did.
- The whole suite (`ctest -C Release`, 97 tests) on `701f96e` with this
  change: 95 pass. `ui_font_language` ("the document draws the sample in
  one CJK face") and `wrapped_cursor_navigation` ("Down moves exactly one
  visual row") fail on this PC, and fail the same way on `701f96e` without
  the change; neither reaches the print code.
- `--printpages` on `code-block-page-close.md`, seven pages, all looked at:
  - the regression summary closes at the foot of page 2 with its padding,
    border and lower corners, and opens page 3 with its top padding;
  - the five-row block, whose page had room for one or two of its rows,
    opens page 5 whole;
  - the seventy-row block keeps four rows at the foot of page 5, closed,
    and goes on from page 6 with its padding, row 52 on page 7.

## Limits

- The summary in the fixture is 78 columns wide and wraps on A4 at the
  default margin (#324); this change does not touch wrapping.
- A box taller than a page is still sliced where it must be; each slice is
  closed.
- A paragraph that leads into a block can stay at the foot of a page when
  the block moves to the next one whole ("A short block of five rows" on
  page 4 of the fixture); keeping a lead-in with what follows is not part
  of this change.

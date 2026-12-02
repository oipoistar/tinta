# The first frame without Direct2D (PR #345): what it gains and what was put right before merging

Validated on Windows 11 Pro build 26300 with MSVC 19.51 (toolset 14.51),
x64 Release, on 2026-12-02. `tests/cold-start-344-validation.md` is the
record of the round before this one.

## What the pull request does

The first frame of the start page and of a document that is only text, in
the reading view of a window with one tab and no panel, is painted by a
second painter (`src/gdi_frame1.cpp`): DirectWrite draws the layout's text
into a GDI bitmap, the boxes, rules, bullets and the title bar are filled in
by hand, and the bitmap is copied to the window. `d2d1.dll`, `dwrite.dll`
and `dwmapi.dll` load when first called. Direct2D takes the window over when
the GPU's driver is ready, about 200 ms later, or sooner when something is
asked of the window that this painter does not draw. Everything else (a
picture, a diagram, tabs, a panel, the editor, a sheet) starts on Direct2D
as before.

## What it gains

Process creation to the end of the first visible frame, median of 11 fresh
processes per case and build, measured with `tools/benchmark_startup.py`
and, for the documents it does not make, `out/audit/bench_345.py`, on
profiling copies of v4.1.4 (`b80a4c3`) and of the merged tree. Same layout
hash and run count in every case.

| Document | v4.1.4 | As merged | |
| --- | ---: | ---: | --- |
| Start page | 68.0 ms | 52.4 | 15.6 sooner |
| Small mixed Markdown | 61.7 | 53.3 | 8.4 sooner |
| Repository README, remote images removed | 66.0 | 53.6 | 12.4 sooner |
| 10,000 paragraphs | 108.2 | 96.8 | 11.4 sooner |
| One aligned table with 4,000 rows | 179.9 | 169.4 | 10.5 sooner |
| One highlighted C++ block with 10,000 lines | 70.9 | 58.5 | 12.4 sooner |
| `first-frame-345/text.md` | 69.2 | 58.7 | 10.5 sooner |
| Equations (text and rules) | 62.4 | 53.9 | 8.5 sooner |
| `first-frame-345/emoji.md` (emoji in view) | 93.4 | 93.4 | the same |
| `first-frame-345/emoji-below.md` | 66.9 | 67.0 | the same |
| Mixed document with emoji and alerts | 83.4 | 83.3 | the same |
| A document with a Mermaid diagram | 63.3 | 62.2 | the same |
| A document with a Markdown picture | 75.6 | 82.5 | see below |

- These are warm-filesystem times on one machine whose desktop session was
  not being displayed, and they stop after the copy to the window (or after
  Direct2D's EndDraw). The same build measured again differs by up to 3 ms:
  v4.1.4's start page was 61.6, 62.4, 62.9, 65.3 and 68.0 ms over the day.
- **The picture.** Over five runs the document with a picture was 0.1, 1.3,
  3.1, 3.1 and 6.9 ms later than v4.1.4 (73.0 to 73.1, 79.0 to 80.3, 77.1 to
  80.2 with 25 launches, 78.9 to 82.0 with 21, 75.6 to 82.5): about 3 ms. A
  launch that has to wait for the software renderer's warm-up waits a
  little longer because the warm-up's thread now loads `d2d1.dll` itself,
  which the loader used to do before `WinMain`. A build with `d2d1.dll`
  loaded at start again measured 80.0 against 82.0 and v4.1.4's 78.9 in
  one run of 21, and cost the start page and `text.md` 1.5 and 1.2 ms: not
  clearly better, so the delay-load stays.
- The executable is 5,169,664 bytes, 53,248 more than v4.1.4 built here.

## What was put right

**1. Documents with a picture or a diagram opened later than in v4.1.4.**
As posted, the software renderer's warm-up started only once the file was
read and found to need it: a document with a picture took 71.7 ms in v4.1.4
and 82.2 as posted, one with a diagram 61.7 and 75.5 (and 75.5 to 82.3,
58.9 to 75.9 in an earlier run). The warm-up starts at the top of `WinMain`
again, for every launch that owns a window; a first frame that does not
need it does not wait for it. A Mermaid document is laid out beside the
warm-up again, as in v4.1.4 (the pull request had taken it out of that with
pictures). What remains is in the table above.

**2. Ctrl+P did nothing until the GPU was ready.** `openPrintPreview`
returns without a device context, and there was none until Direct2D took
over. The first frame is for looking at: the pointer may move over it and
the wheel may scroll it. The window now brings Direct2D before it handles
the first key, click, touch or file handed over (`gdiFrame1EndsOn`), so
every command runs with the target it always had.

**3. Emoji changed their look when Direct2D took over.** Direct2D paints an
emoji from the font's gradients; the painter had only the font's flat
layers. A frame with a glyph in colour is now Direct2D's:

- the parser sets `DocFlagColorGlyph` when the source has a sign of one (an
  emoji written out, U+2300 to U+23FF, U+2600 to U+27BF, U+2B00 to U+2B7F,
  the emoji selector U+FE0F, a `:shortcode:` that was replaced, a numbered
  character reference, an alert's `[!NAME]`), and such a document starts on
  Direct2D with nothing painted and thrown away: it opens as fast as in
  v4.1.4 (as posted it opened 28 ms sooner, with flat emoji);
- a glyph in colour with no such sign ends the painting (`sawColorGlyphs`)
  and the frame is left to Direct2D. Measured before the sign was added,
  that cost 3 to 5 ms against v4.1.4, which is why there is a sign.

The sign errs on colour's side: `[!word]` in running text and a tick
(U+2713) set it, and such a document opens as it did in v4.1.4.

**4. The pin could not be clicked by the first frame.** The painter's title
bar left out the pin's hit box, so a click on "keep on top" in the first
moments found nothing. Its needle was also drawn 1.1 wide where the title
bar draws 1.2. Both found by the new test's comparison of hit boxes.

**5. A document with a diagram is Direct2D's wherever the diagram is.** Laid
out before the window shows, such a document would have passed the rule for
layouts still to be made whenever its diagram was below the window.

**6. Nothing held the second painter to the first.** The pull request's
tests showed that it painted, not that it painted the same. See below.

## Automated checks

**`first_frame`** (`first_frame_tests.cpp`, 250 checks, 1 s):

- **The same picture.** At 1000 by 800 in Paper, at 440 by 700 in a dark
  theme and at 1400 by 900 at 150%, the start page (with two recent files),
  `text.md`, `text.md` scrolled, and `text.md` under a name too long for the
  title bar are painted both ways from one layout and compared pixel by
  pixel. Direct2D's frame is drawn by the test as `render()` draws the page,
  its scrollbars and the title bar. No pixel differs by more than 45 of 255
  in a channel and the mean difference is 0.03 to 0.31; the test allows 24
  pixels over 64 and a mean of 0.6. A missing rule, box or word, or one
  that stands a pixel away, is 26 to 20,000 pixels over 64 (see the
  take-outs).
- **The same hit boxes.** What each painter leaves for clicks in the title
  bar and on the start page is the same list of boxes.
- **Emoji.** `emoji.md` and `emoji-below.md` have the sign, are not laid out
  or painted by this painter, and are left to Direct2D. With the sign taken
  away again, `emoji.md` is given up while it is painted, `emoji-below.md`
  is painted while its emoji are below the window (and is then Direct2D's
  picture), and scrolled to them it is given up.
- **The sign.** Twelve texts that have it (written out, the heart, the
  tick, a selector, the hourglass, a star, shortcodes, a character
  reference, two alerts) and twelve that do not (accents, dashes, arrows,
  CJK, times of day, `std::string`, a table's `:---:` row, a shortcode in
  code, a task's box, a quote), and one that has it though it holds no
  colour (`[!bang]` in running text).
- **Diagrams.** A document with a Mermaid diagram below the window is not
  this painter's before or after it is laid out.
- **The messages that end it** are the fourteen that run commands, and
  eleven others (the pointer, the wheel, painting, sizing, timers) are not.

**`cold_start`** (187 checks): the pull request's own checks, with the emoji
taken out of its sample text.

**Take-outs**: each of 34 parts taken out in turn fails `first_frame` (list
at the end; `out/audit/mutate_345.py`).

92 of 92 tests pass without the three that use the clipboard
(`notification_setting`, `copy_file_path`, `code_block_layout`), which were
not run: nothing of theirs changed.

## Checked by hand

- **Every fixture's first frame against the real Direct2D frame.** A
  profiling copy with this painter switched off draws `render()` itself
  into a bitmap (`out/audit/pr345/make_d2d_copy.py`); the merged build
  saves the frame it painted. 134 documents (the start page, the 131
  Markdown fixtures, this round's three among them, and two documents kept
  outside the tree), at 1000 wide in Paper and at 440 wide in a dark theme. 92
  and 94 of them are painted without Direct2D. At 1000 wide 86 differ by at
  most 44 of 255 in any pixel and the rest by up to 70 on a few pixels of
  thin strokes in equations. At 440 wide the largest difference is 53 to 75
  except in nine, where the last dot of a title cut short differs (12
  pixels, see below).
- **The window between the two painters.** A review build that keeps it
  open for five seconds (`TINTA_GDI_HOLD`, not in the tree), 39 scenarios,
  each a fresh portable copy given one kind of input while it lasts
  (`out/audit/realapp_345.py`): the pointer over text, a link, a heading
  and the title bar, selecting, a double click, the wheel, the scroll keys,
  a right click, a task's box, the + and the tab's x, resizing, maximizing,
  minimizing, a second file from a second launch, the file changing on disk
  (a paragraph, a picture, a diagram), T, B, the editor, F1, F3, F11,
  Ctrl+F, Ctrl+P, Ctrl+E, Ctrl+T, Ctrl+N, Ctrl+comma, Ctrl+A, Ctrl+plus,
  Ctrl+W, and the start page. Every process answered while held, lived to
  the handover, answered after it and closed with exit 0. As posted, Ctrl+P
  then Esc ended the process (the preview had not opened, and Esc closes a
  window with nothing open); now the preview opens.
- No pictures of real windows: the desktop session was not being
  displayed, and a copy of a window comes back blank then.

## What remains

- **A second painter.** The page's drawing, the tabless title bar and the
  start page exist twice. A change to one of them has to be made in
  `gdi_frame1.cpp` too; `first_frame` fails when it is not, for what the
  test shows (text, boxes, rules, bullets, the scrollbar, the title bar,
  the start page with recent files). Hover states are mirrored and not
  compared.
- **A title cut short** can differ by its last dot at some widths (the
  clip's edge is rounded to a pixel here and not by Direct2D). Seen at 422
  wide in the real window, not at 440 in the test.
- **Colour that the sign and the fonts both miss.** On a system whose fonts
  draw an emoji only in flat layers the frame is still left to Direct2D;
  the gain is lost there, nothing else.
- **Not checked:** a monitor at another scale than the test's 100% and 150%
  in a real window, a machine with no hardware GPU (the code promotes to
  software Direct2D when the GPU's device cannot be made; not run), custom
  CSS themes beyond what the fixtures hold, and the time from the first
  frame to the first frame of Direct2D.

## Fixtures

`fixtures/first-frame-345/`: `text.md` (frontmatter, headings, emphasis, a
link, a quote, lists, tasks, a table, a rule, code, equations, a definition,
a footnote; no colour), `emoji.md` (emoji, a tip and a warning in view),
`emoji-below.md` (thirty paragraphs, then emoji).

## Take-outs

With the part taken out, the test fails; with all of them back it passes.

- A glyph in colour is noticed
- A frame with a glyph in colour is given up
- The page's boxes are filled
- Text stands where Direct2D puts it
- Text is scrolled with the page
- Text has its own colour
- Faint text is mixed with its ground
- Rules are where they are laid out
- Bullets are drawn
- The scrollbar is drawn
- The title bar has the file's name in its place
- The tab's x is drawn
- The window's buttons are drawn
- The pin has its box to be clicked by
- The + has its box where it is drawn
- Start page: the first button is filled
- Start page: a recent file's name is in its place
- Start page: the cards' titles are drawn
- Start page: its boxes are where its things are
- A document with a sign of colour is Direct2D's
- A document with a diagram is Direct2D's once laid out
- The scan's sign reaches the document
- An emoji written out is a sign
- Signs and dingbats are a sign
- The hourglass's block is a sign
- The stars' block is a sign
- The emoji selector is a sign
- A shortcode that was replaced is a sign
- A shortcode is one only when replaced
- An alert is a sign
- A character reference is a sign
- A key ends the first frame
- A click ends the first frame
- A file handed over ends the first frame

Not in the list: the painter's drawing of a diagram's round and square
boxes, which no document reaches now that one with a diagram is Direct2D's;
and the two changes in `WinMain` (the warm-up's start, Direct2D before a
key), which the benchmark and the 39 scenarios show.

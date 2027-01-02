# The reading view's memory in a long document (#340)

Validated on Windows 11 Pro build 26300 with MSVC 19.51, x64 Release, on
2026-12-02.

## What was reported

A 2.9 MB Markdown file of 12,000 short sections held 1.6 to 1.8 GB for as
long as it was open, about 0.6 GB for each megabyte of Markdown, while a
short note held 100 MB. The report named the cause: the reading view keeps
every run's `IDWriteTextLayout` until the next full layout.

## What it is

Measured here with a probe that made 20,000 layouts of one line each:

| Layout | Private bytes each |
| --- | ---: |
| made, never measured or drawn | 0.6 KB |
| measured (`GetMetrics`), body face (Segoe UI) | 19.0 KB |
| measured, code face | 1.8 KB |
| measured, then `SetMaxWidth` or `SetMaxHeight` changed | 19.1 KB |
| measured, released, and made again without measuring | 0.6 KB |

A layout is small until DirectWrite shapes it and large afterwards, and
nothing gives the difference back while the layout lives. Layout measures
every run, so every run's layout was shaped. The reporter's document has
about 108,000 runs: 2 GB.

## What changed

A document keeps at most `App::textLayoutBudget` shaped layouts (4,096,
about 80 MB) beside the ones near the window. Past that, a run far from the
window gets a **twin** of its layout: a new layout with the same text, the
same format and the same settings, which DirectWrite has not shaped yet.
The first one is released.

- A twin is made from the layout it replaces and nothing else: the text is
  read back from the layout's own glyph runs, the format is the layout
  itself (a layout is a format), and each per-range setting (face, weight,
  style, stretch, size, underline, strikethrough, locale, typography,
  character spacing, pair kerning, drawing effect) is read at the start and
  set on all of the twin, with the fallback and the rest of
  `IDWriteTextLayout2`'s. No run stores anything new but two flags.
- A layout whose text cannot be read back whole, or whose settings change
  inside it (justified lines are spaced space by space), or that holds an
  inline object, is left as it is. So is a layout that several runs draw
  with: a code block shares one layout among its repeated pieces and an
  equation's come from the equations' cache, and a twin for each run would
  cost more than the one shaped layout does.
- DirectWrite shapes a twin the first time it is drawn, measured or
  hit-tested, so nothing that reads a run had to change. The frame's and the
  printer's drawing loops note that a run was shaped again.
- What stays shaped: the runs within two windows above and three below the
  window, the place a scroll under way will end at, and a reading position
  to come back to.
- When: between two top-level blocks during layout (after every 4,096 new
  runs), after a frame, and after a printed page.
- A document under the budget is never touched: every layout it has is the
  one layout made. The editor's views (Source with its preview, Live) are
  left out: they read runs all over the document as they go.

## What it gains

`out/audit/mem_340.py`: the reporter's script's document (12,000 sections,
1.58 MB here: the sample text is shorter than theirs) opened in a portable
copy of each build, private bytes once they stop growing:

| Document | v4.1.3 | master before | With the change |
| --- | ---: | ---: | ---: |
| 12,000 sections | 2,194 MB | 2,084 MB | 265 MB (peak 307) |
| 1,200 sections, 160 KB | | 228 MB | 89 MB (peak 110) |
| 30 sections | | 25 MB | 25 MB |

- The long one settles in 10 s, as before (9 to 10 s). After End and Home
  sent to the window the figures are the same.
- What is left of the 265 MB: 108,000 layouts that are not shaped (65 MB),
  the document's text, its runs, rects and line buckets, and the shaped
  layouts within the budget.
- First frame, `tools/benchmark_startup.py`, master against the change, 11
  launches a case: 61.7 and 62.2 ms (start page), 58.0 and 59.1 (small
  file), 59.1 and 62.0 (README), 104.4 and 104.5 (10,000 paragraphs), 175.4
  and 175.1 (4,000-row table), 62.8 and 64.7 (10,000-line code block), with
  the same first-frame hash and run count in every case. Nothing rests
  before the first frame: a first layout is two windows of runs.
- The executable is 5,116,416 bytes, 11,776 more than the build of master
  before this round (5,104,640), all three issues of the round together.

## Fixture

`fixtures/long-document-340.md`: 600 sections, about 7,800 runs, with
paragraphs in bold, emphasis, code and links, tables with aligned columns,
C++ blocks, lists with struck words, quotes with formulas, and Chinese,
Japanese and an emoji every fiftieth section. Open it and watch the
process's memory.

## Automated checks

**`text_layout_rest`** (`text_layout_rest_tests.cpp`, 521 checks, 10 s):

- **A twin is the layout it stands for.** Every Markdown fixture (132 files)
  is laid out, in the light theme at 1000 wide, every fourth also in
  Midnight at 520, with the page's typography set as the window sets it:
  165 layouts of documents, 43,571 runs. Each run's layout
  is read out in full (text metrics, overhangs, each line's length, height
  and baseline, the alignments and the wrapping, where every fifth letter
  is, and what it draws: each glyph run's origin, size, glyph indices,
  advances and offsets, its face's metrics, its text, and each underline
  and strikethrough), then every run is rested, then read again. The two
  readings are the same byte for byte for all 43,571: 37,354 were rested,
  6,217 share a layout with other runs and kept it, and no other was left
  as it was. A second pass rests nothing more.
- **Under a sheet** with small capitals on a heading, `letter-spacing` on
  headings and list items and `text-align: justify` on paragraphs: the
  small capitals and the spaced runs are rested and read the same; the
  justified lines are left as they are.
- **The budget**, in a generated document of 2,500 sections (32,500 runs):
  laid out in steps and in one go it keeps at most twice the budget of
  shaped layouts; the window's own runs are not rested; without a budget
  every layout stays shaped and the process holds over 100 MB more (74 MB
  with the budget and 486 MB more without it, here); a frame from the middle of the document is the same
  PNG drawn from rested runs and from layouts never rested; in the editor
  nothing rests; the runs round a reading position to come back to stay.
  Both figures are counted from the same start since 2027-01-02 (#387). The
  second was counted from what the process held just before. On Arm that is at
  times some 50 MB that were freed and not given back yet, and the check failed
  there in 9 of 16 runs, 1 of them on #387 alone. Counted from one start, [60
  runs](https://github.com/oipoistar/tinta/actions/runs/53306389896), 48 of them
  on Arm, give 15 to 42 MB with the budget and at least 166 MB more without it.
  Only the measurement changed: the 100 MB the check asks for are as they were,
  though some 20 MB held before the second layout count toward them now.
- **A document under the budget**, the 300-row table, which is many
  windows long: it keeps every layout it laid out.

**Take-outs**: each of twelve parts of the change taken out in turn fails
the test (list at the end).

## Checked in the built program

- The memory figures above, from real windows of portable copies.
- HTML export of 216 documents by the build before this change and after
  it: all the same byte for byte (the export does not draw, and layout's
  results are unchanged).
- Not seen on screen: the desktop session was not being displayed, so there
  are no pictures of a real window scrolled through the long document. That
  the drawn frame is the same is known from the test's PNG pair and from
  the readings.

## What remains

- **A layout that was looked at stays shaped until the next pass**, and a
  pass runs only past the budget: a document of 5,000 runs read from end to
  end holds its 5,000 shaped layouts (about 95 MB) as before.
- **Kinds that are not layouts of text runs** are as they were: diagrams'
  geometries, images within their own budget, the equations' cache, which
  is not bounded.
- **The editor's views** keep every layout shaped, as before.
- **Unshaped layouts still cost** 0.6 KB each: 100,000 runs are 65 MB. The
  runs' own records, the text rects (one a word) and the line buckets are
  as they were. For this document the report's 0.6 GB per megabyte of
  Markdown (1.3 here, the sample text being shorter) is now about 0.17.
- **Search matches and annotations far from the window** shape the runs
  they measure; those are found again at the next pass only if they were
  drawn. Not measured.

## Take-outs

With the part taken out, the test fails; with all of them back it passes
(`out/audit/mutate_issues.py`).

- The far runs rest during layout
- The window's runs stay
- A place to come back to is a window
- Nothing rests in the editor
- A document under the budget is left alone
- A layout that runs share is kept
- A twin has the typography
- A twin has the letter spacing
- A layout with settings in parts is left as it is
- A twin has the font weight
- A twin has the font size
- A twin has all of the text

Not in the list: the twin's font fallback is set from the old layout's, and
taking that out changes no reading here, because making a layout from a
layout brings the fallback over as well. It is set all the same.

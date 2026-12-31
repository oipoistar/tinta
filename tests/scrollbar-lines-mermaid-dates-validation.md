# Scrollbars over tables, source lines, Mermaid links and dates (#372, #374, #375, #378)

Built on Windows x64 with Visual Studio 2022, Release, SSE2 and link-time
optimization. The starting point is 701f96e. Line numbers stay off by
default and F5 does nothing while reading, so a reader who changes no
setting sees only the scrollbar, Mermaid and print changes.

## Cases

### A scrollbar over a wide table (#372)

On 701f96e, with [scrollbar-over-table-372.md](fixtures/scrollbar-over-table-372.md)
open beside its source, a press on one of the preview's scrollbars opened
the cell under it or pressed the table's Copy button. The page did not move.
The table was asked for the press before the scrollbar was. The scrollbar
now comes first.

`split_scrollbars` presses and drags both bars over a cell and over the Copy
button, in the light and the dark theme, at 1050 and 650 pixels. A press just
beside a bar still opens the cell. Text typed in an open cell is kept when a
bar is taken next.

### Source line numbers (#374)

The first version numbered top-level blocks. The reporter then asked for
each list item and each line of code. Both have numbers now, a nested item
and an item with a paragraph of its own included. A wrapped row has none, as
before. Footnotes have none, because they are not where the source has them.

The lines of [source-lines-374.md](fixtures/source-lines-374.md) name
themselves ("Line 32"), so `reader_lines` can compare each number with the
text beside it. It does so in 48 layouts: two themes, two screen scales,
three zoom levels, 1050 and 430 pixels, code wrapped and not. It also covers

- code longer than the window, which is laid out in parts. The numbers of
  the first frame stay where they are when the rest arrives;
- a folded section, a plain text file, a diagram that shows its source,
  an empty list item and an empty code block;
- the setting off and the editor's preview, where no numbers are kept.

### Mermaid links (#375)

The reported chart has a `<==>` link and a database, `[(text)]`. The parser
did not know the link, so the page showed the chart's source.

| Written | Drawn |
| --- | --- |
| `<-->`, `<==>`, `<-.->` | An arrow at each end |
| `--o`, `o--o`, `--x`, `x--x`, also thick and dotted | A circle or a cross at the ends that have one |
| `~~~` | Nothing, but the second node keeps its place after the first |
| `A & B --> C & D` | A link for each pair |
| `A[(Text)]` | A cylinder. It was a box with round corners |

A mark at the start counts only when the end has the same one, as in Mermaid
11. `A <-> B`, `A <-- B` and nine other lines that are not Mermaid still
show the source. A chart that uses `&` may have no more than 2,000 links.

With `<==>` written `==>`, 701f96e drew the chart, but two of its link texts
stood away from their lines. A text that met another stepped on until it was
free, past the end of its line as well, and nothing kept it off a node. A
text that meets another, a node or a group's title now takes the nearest
clear place on its own line, along it or a little to its side. If the line
has no room, it stands right beside it.

`mermaid_parser` lays out every flowchart in the fixtures in all four
directions, those of [mermaid-links-375.md](fixtures/mermaid-links-375.md)
included. It checks that each text is on its link and clear of nodes, group
titles and other texts. In four crowded charts a text may stand beside its
line. I also laid out 1,500 random charts with 12,462 texts:

| Texts | 701f96e | This change |
| --- | ---: | ---: |
| Away from their line | 1,069, by 86 pixels on average | 810, by 36 pixels |
| On another text | 21 | 0 |
| On a node | 961 | 0 |
| On a group's title | 40 | 0 |

HTML and Word export draw the same marks and cylinders. A flowchart pasted
into a sheet keeps the way its links point, and exports it again.

### Shrunk blocks in print

The reported chart is wider than a page, so it is shrunk to fit. Pages were
still cut and filled by the size a block had before that. On 701f96e

- an empty page followed the reported chart;
- a chart of 61 steps printed seven of them, then seven empty pages;
- a wide code block of 120 lines, not wrapped, printed 57 of them;
- a wide table of 70 rows in a callout lost more than half of its rows,
  and one row was cut in two between pages.

Pages are now cut and filled by the size a block prints at. The chart takes
one page, the 61 steps take three, and no line is missing from the others.
I read the text of the PDFs back with `pdftotext` and timed three exports of
each document per build.

| Document | Pages | Letters in the PDF | Median time |
| --- | ---: | ---: | ---: |
| 61 steps | 9 → 4 | 444 → 2,090 | 1.15 → 0.79 s |
| Code, 120 lines | 3 → 3 | 6,671 → 14,536 | 0.75 → 0.86 s |
| Table in a callout | 4 → 4 | 1,470 → 4,478 | 0.92 → 0.93 s |
| Wide table, 300 rows | 43 → 43 | 46,065 → 46,065 | 4.70 → 4.71 s |
| README | 3 → 3 | 2,053 → 2,053 | 0.83 → 0.77 s |

`print_and_word_export` prints eleven documents with shrunk charts, tables
and callouts. It checks that each line of text is on exactly one page, that
no page is blank and that no table row leaves a strip of its tint on the
next page. A second case ends 46 charts at different heights, some at the
very foot of a page.

A wide table outside a callout still shrinks every second row by its lines
instead of as a whole, so its rows look uneven and a page can end inside
one. That is the same on 701f96e and not part of this change.

### The date and time (#378)

F5 writes `2026-12-30 15:04` at the caret in Source, Live, an open table cell
and a sheet's card, in place of a selection and at every caret. One undo
takes it out. While reading it does nothing. Settings → Editor lists five
formats, and `timestampFormat` in `settings.ini` takes any other.

`timestamp` checks 25 formats with a fixed date in English, German, Russian,
Japanese, Thai and Arabic regions, and every minute of a leap day. Formats
in numbers use the common calendar and Western digits everywhere, so the
Thai year is not 2569. The test then replaces a word of
[timestamp-378.md](fixtures/timestamp-378.md) with the date, saves, and
compares the file byte for byte: it differs in that word alone. The key has
to be one that types nothing. The shortcut dialog and `settings.ini` take
function keys only, except F10, which opens the menu. The dialog also
refuses F1 while it is Help's.

### One changed shortcut

Found while adding the key. Changing one shortcut in the Windows profile
moved the others to the Vim keys: Edit went from `E` to `:` and Help from
`F1` to `?`. Now only the chosen one changes. In a short window the dialog's
key names were drawn too low and cut off. They are centred.

## Regression controls

I compiled 54 variations of the native tests in separate copies, each with
one part of the change taken out. Each failed on the intended check. The
complete change passed before and after them.

| Test | Taken out |
| --- | --- |
| `split_scrollbars` | The scrollbar's turn before the table, before its cells only, before its buttons only |
| `mermaid_parser` | Marks at a link's start, `&`, its limit, invisible links that take no room and are not drawn. For texts on links: nodes, other texts, the room for an arrow, the way along a straight line, the way to the side, the end of a line, the order, the shortest way, the place beside a line |
| `print_and_word_export` | Start marks and circles, on the page and in HTML, the place of a database's text in both, and each of the seven parts of the print fix |
| `sheet_model`, `sheet_canvas` | The way back of a link that is imported or pasted, invisible links |
| `reader_lines` | Numbers of list items, of code lines, of long code, none for footnotes, the distance between numbers when zoomed out |
| `timestamp` | The key in the editor, in cells and in cards, one undo, F3 next to the search, the common calendar, formats read as a whole, the fallback for an empty format, saving, closing the list, the dialog's limits, the other shortcuts |
| `keymap` | The limits in `settings.ini`, no command while reading |

## Performance

Fresh processes of profiling copies made with instrument_startup.py, on the
documents of benchmark_startup.py. Three builds took turns, each on the same
logical processor: v4.3.0 (00ddea7), 701f96e and this change. The files were
in Windows' cache. Another program kept about 17% of the PC busy the whole
time. The percentages are medians of the changes within matched launches,
with 95% bootstrap intervals.

The executable is 5,778,432 bytes, 27.5 KiB more than 701f96e and 63.0 KiB
more than v4.3.0.

### Default settings

40 launches per build and document. Each document's first frame was laid out
the same by all three builds. Columns read v4.3.0 → 701f96e → this change.

| Input | First frame ms | First paint ms | Peak private MiB |
| --- | ---: | ---: | ---: |
| Start | 53.3 → 53.4 → 53.5 | 6.90 → 6.80 → 6.93 | 6.11 → 6.10 → 6.09 |
| Short Markdown | 51.3 → 51.5 → 52.1 | 2.88 → 2.89 → 2.87 | 6.31 → 6.31 → 6.32 |
| README without images | 56.1 → 55.9 → 55.8 | 3.86 → 3.73 → 3.73 | 7.94 → 7.98 → 7.93 |
| 10,000 paragraphs | 78.7 → 77.1 → 77.5 | 4.68 → 4.58 → 4.55 | 41.83 → 41.81 → 41.88 |
| 4,000 table rows | 109.7 → 109.1 → 109.6 | 3.30 → 3.30 → 3.43 | 17.37 → 17.26 → 17.34 |
| 10,000 lines of code | 55.8 → 56.0 → 56.4 | 4.17 → 3.90 → 3.95 | 11.27 → 11.27 → 11.27 |

Against v4.3.0 over all 240 pairs, the first frame changed by +0.10%
(−1.27% to +0.78%), the first paint by −0.19% (−3.99% to +2.89%) and peak
private memory by −0.05% (−0.16% to +0.09%). The table's first paint looked
slower. 110 more pairs of it against 701f96e gave −0.90% (−4.74% to +4.70%).

### Line numbers on

30 launches with `readerLines=1`, 701f96e → this change. The page now has up
to 40 numbers in view where it had one for a list or a code block.

| Input | First frame ms | First paint ms | Peak private MiB |
| --- | ---: | ---: | ---: |
| Short Markdown | 51.7 → 52.7 | 3.10 → 3.30 | 6.35 → 6.31 |
| README without images | 55.4 → 55.3 | 4.33 → 4.33 | 8.07 → 8.18 |
| 10,000 lines of code | 57.0 → 58.1 | 4.46 → 4.94 | 11.23 → 11.26 |
| 6,000 list items | 158.0 → 160.0 | 3.83 → 4.17 | 52.32 → 52.10 |

The first frame changed by +0.39% (−0.74% to +1.73%). The first paint took
0.2 to 0.5 ms longer where there are more numbers, +6.5% over all pairs
(+0.07% to +11.95%). Private memory did not change.

### Flowcharts

150 launches with charts that both builds can draw, 701f96e → this change.
The other tables were measured before the last change to texts on links,
which touches flowcharts only.

| Input | First frame ms | First paint ms | Peak private MiB |
| --- | ---: | ---: | ---: |
| 15 links with text | 62.9 → 63.0 | 8.05 → 8.05 | 15.15 → 15.22 |
| 299 links with text | 69.3 → 70.2 | 7.13 → 7.10 | 19.01 → 19.00 |

The large chart's first frame comes 1.27% later (+0.16% to +2.47%), the
small one's did not change (−1.94% to +1.25%). A random chart of 1,000 nodes
and 2,000 links takes 8.0 ms to lay out, 1.6 ms on 701f96e.

## Seen in the app

I opened copies of the build with their own settings and sent them real key
and mouse messages, because the tests draw the page themselves and not
through the window's own loop.

- #372. With the fixture beside its source, a press and drag on the bottom
  scrollbar over the table's header opened the "Part" cell on 701f96e and
  the page stayed. In this build the page scrolls and no cell opens.
- #374. Numbers stand beside list items, code lines and blank code lines in
  Paper. A wrapped row has none.
- #375. The reported chart in Paper, and every kind of link in Midnight at
  130% with the numbers on. I also looked at the HTML export in both themes
  at 1100 and 520 pixels, the Word export's pictures and all pages of the
  PDF. After the last change to texts on links I looked at printed pages and
  the HTML export only, because the screen was off and Windows drew no
  windows.
- #378. `F5` wrote the date at the caret of the source. I looked at the
  setting, its list and the shortcut dialog in light and dark, in eight
  languages and in short windows.

## Test coverage and limitations

The release build passed the CPU checks and all 96 eligible tests: 28 without
a window in parallel (7.85 seconds) and 68 with one, one after the other
(127.22 seconds). notification_setting, copy_file_path and code_block_layout
are left out on this PC because they write to its clipboard. The last one
draws Mermaid charts and code as well, so I ran it from a separate copy
without the part that presses Copy. It passed, and the clipboard's sequence
number did not change. No Windows build server has run this change yet. The
three complete tests are still to be run there.

I printed all 221 fixtures with 701f96e and with this build. 212 come out the
same, pixel for pixel. The other nine are

- two of the new files, with a chart and with a wide table;
- four with databases or texts on links;
- two whose shrunk chart now stays whole on the page of its heading;
- `deep-nesting.md`, which takes 17 pages instead of 18 because its pages are
  filled further down.

Failures on the way, all fixed or explained:

- The first page-cut fix cut a row of a table in a callout in two. Its test
  passed at first because the rows wrapped. With rows of one line it failed,
  and the code changed.
- A chart that ends at the very foot of a page still got an empty page after
  it. The case with 46 charts found it.
- `sheet_canvas` once failed "the big sheet opens in seconds" while three
  builds were running. It passed alone and in every full run.
- The first print timings measured empty PDFs because of a wrong path. The
  table above is from the repeat, which also counts the letters.
- My first rule for texts on links moved them past the end of their line to
  keep clear of a node. Three charts that 701f96e drew well came out worse,
  and the tests passed because they looked at the new charts only. Printing
  every fixture with both builds showed it. The tests now cover all charts.

`tests/check_russian_translations.py` fails at `fm.ago.minutes`, on 701f96e
as well. No build runs it, and this change leaves it alone.

Not checked: real touch hardware, a real printer, other graphics drivers,
a cold Windows start and the frame rate while scrolling.

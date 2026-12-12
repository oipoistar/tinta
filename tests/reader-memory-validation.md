# Reader memory on large blocks

Windows x64, Ryzen 9 9950X, MSVC 19.44.35221, Release, 2026-12-12.
Both builds include 8152c02 and the [Print and Find fixes](print-and-find-validation.md).
The only application source changed between them is
`src/render.cpp`. The executable grew from 5,394,432 to 5,401,088 bytes.

## Where the memory went

A log with thousands of lines can be one Markdown paragraph. Tinta used
to shape the entire block before it could release text far outside the
window. In the native layout harness the log alone used about 260 MiB
before that first pass and 44 MiB afterwards.

- Check the existing 4,096-run budget inside blocks, too. When the input
  count already exceeds the budget, check for batches of 768 new runs
  between lines, items or rows. This avoids scanning every preceding
  run on each batch. Finish the last partial group of oversized blocks.
  Keep the current view, scroll target and saved reading position warm.
  Shared layouts stay shared. Trial cell layouts cannot advance the count.
- Put the exact source span in the document before a wrapped line can
  be released. Once the first wrap rules out drawing the original
  full-span measurement, discard it. Its cluster widths are already saved.
- On completion, shrink spare layout buffers of 1 MiB or more when less
  than one eighth is used. This matters when opening a small document
  after a large one. A normal reflow can keep reusing its storage.

## Whole process memory

MiB, before → after, median of three fresh uninstrumented launches per
build and input in shuffled order. Paper, 1000 × 800, full reading width,
isolated portable settings. Peak is the Windows process commit high-water
mark (`PeakPagefileUsage`) through initial load, including the window and
renderer. Settled and return are private bytes sampled about every 7 ms,
after at least 1.35 s and 200 ms without a CPU time change, then again
after posting End followed by Home. These figures measure committed
memory. Physical RAM residency and disk activity were outside the test.

| Input | Peak commit | Settled | After End, Home |
| --- | ---: | ---: | ---: |
| 9,500 log lines | 331.4 → 134.6 (-59.4%) | 118.6 → 117.7 | 119.6 → 117.7 |
| 5,900 numbered items | 309.9 → 118.0 (-61.9%) | 108.2 → 110.2 | 108.6 → 110.3 |
| 8,300 quoted paragraphs | 252.8 → 116.9 (-53.8%) | 105.3 → 106.8 | 105.3 → 106.8 |
| 13,500 sentences in one span | 282.3 → 187.5 (-33.6%) | 110.2 → 109.0 | 110.2 → 109.0 |
| 4,200 unique ledger rows | 185.7 → 123.0 (-33.8%) | 114.8 → 117.9 | 114.8 → 117.9 |
| 4,000 table rows | 153.0 → 112.8 (-26.3%) | 116.1 → 110.5 | 116.1 → 110.5 |
| 10,000 lines of C++ | 143.7 → 118.2 (-17.8%) | 120.7 → 114.6 | 120.7 → 115.4 |
| 2,000 formatted rows | 107.8 → 96.1 (-10.8%) | 95.8 → 93.5 | 95.8 → 93.8 |
| 6,500 unique paragraphs | 177.0 → 178.0 (+0.6%) | 150.4 → 151.3 | 150.4 → 151.3 |
| Short note | 84.0 → 83.4 (-0.8%) | 81.9 → 81.0 | 81.9 → 81.0 |

The largest savings occur during load. The unique prose
control and short note have nearly unchanged peaks. Once idle, the list,
quote and ledger cost about 1.5–3.1 MiB more, while the table and C++
example save about 6 MiB each.

With both tabs open, switching to the same short note after 10,000
repeated paragraphs left 104.4 → 86.1 MiB in use. Switching back to
the large document and then to the note again gave 105.2 → 87.8 MiB.
After the C++ file the two visits to the note used 96.0 → 89.2 and
88.4 → 84.9 MiB. These are medians of three fresh processes per build,
sampled 600 ms after each switch to the note.

## Speed checks

Milliseconds, before → after. Positive percentages mean slower. The
first column uses the startup tools with additional generated Markdown,
11 shuffled fresh processes per build and input, through the first visible
draw. These are fresh process launches with normal OS caching. The
layout hashes and run counts matched on every input.

The last two columns use a separate native test executable linked with
the Release test objects. Layout includes viewport-first layout, 4 ms
continuations to completion and the final pass over distant text. Parsing
is separate. The draw column measures visible text with culling, the
memory check and EndDraw at 37 positions across the document. Each
process drew 55 frames, discarded five and reported the middle time.
The table shows medians across nine pairs, or 60 for the two repeats
below. Text, hit rectangles, line geometry, run positions and counts
matched. A dash means that measurement was skipped.

| Input | First visible frame | Complete layout | Visible text draw |
| --- | ---: | ---: | ---: |
| 9,500 log lines | 293.18 → 274.78 (-6.3%) | 236.10 → 223.78 (-5.2%) | 2.297 → 2.254 (-1.9%) |
| 5,900 numbered items | 243.82 → 225.52 (-7.5%) | 177.65 → 169.80 (-4.4%) | 0.977 → 0.993 (+1.6%) |
| 8,300 quoted paragraphs | 218.93 → 205.99 (-5.9%) | 155.97 → 148.29 (-4.9%) | 0.557 → 0.551 (-1.1%) |
| 13,500 sentences in one span | 407.69 → 411.11 (+0.8%) | 354.09 → 352.21 (-0.5%) | 1.327 → 1.335 (+0.6%) |
| 4,200 unique ledger rows | 112.02 → 112.81 (+0.7%) | 207.24 → 196.12 (-5.4%) | 0.819 → 0.808 (-1.3%) |
| 4,000 table rows | 89.30 → 89.15 (-0.2%) | 118.05 → 106.78 (-9.5%) | 0.522 → 0.507 (-2.9%) |
| 10,000 lines of C++ | 67.95 → 65.05 (-4.3%) | 247.57 → 231.81 (-6.4%) | 1.233 → 1.252 (+1.5%) |
| 2,000 formatted rows | 77.99 → 77.87 (-0.2%) | 47.60 → 48.46 (+1.8%) | 0.398 → 0.391 (-1.7%) |
| 6,500 unique paragraphs | 67.18 → 66.12 (-1.6%) | 144.77 → 144.19 (-0.4%) | 0.367 → 0.362 (-1.2%) |
| Short note | 60.98 → 62.60 (+2.7%) | 1.11 → 1.11 (+0.4%) | 0.100 → 0.098 (-1.4%) |
| 2,500 mixed sections | 79.03 → 80.80 (+2.2%) | 208.80 → 205.11 (-1.8%) | 0.307 → 0.296 (-3.6%) |
| 10,000 repeated paragraphs | — | 103.32 → 103.89 (+0.6%) | 0.391 → 0.393 (+0.4%) |
| README | 74.58 → 73.12 (-2.0%) | 20.01 → 19.70 (-1.6%) | 0.458 → 0.462 (+1.0%) |
| Start page | 64.44 → 64.61 (+0.3%) | — | — |

Some work moved from the first draw into layout. For example, the list
spent 132 → 163 ms in initial layout and 51 → 3 ms in the first draw.
The first visible frame includes both stages.

Two initial draw medians exceeded 3% in nine pairs. The short note was
0.096 → 0.100 ms and unique prose 0.349 → 0.376 ms. In 51 further pairs
they were 0.101 → 0.098 ms and 0.367 → 0.362 ms, respectively. The
table includes all runs.

In three cases the drawing portion of the first frame varied by more
than 3% initially. For the README, code and mixed documents it went
from 3.346 to 3.476, 3.243 to 3.566 and 2.890 to 3.130 ms.
In 31 extra launches each, those draws were 3.340 → 3.402, 3.697 → 3.388
and 2.984 → 3.050 ms. The corresponding whole first frames in the repeat
were 73.63 → 74.25, 67.98 → 66.83 and 79.57 → 81.59 ms. The startup
table keeps the initial 11 launches for each input.

A separate check sent the normal file-open request to switch between two
open tabs and called UpdateWindow, timing through that call and the title
check. After a warm-up round, 14 switches per direction across two
processes per build gave these medians. From the 10,000 paragraphs to
the note took 26.72 → 27.00 ms and the return took 39.36 → 39.63 ms.
From the C++ file to the note took 26.77 → 26.38 ms and the return took
18.55 → 18.36 ms. This checks response to the switch and excludes later
background layout and display latency.

## Correctness

- `performance_regressions` compares the text, rectangles, line buckets,
  run count and visible layouts with an unlimited budget, separately for
  synchronous and viewport-first layout. It uses a 2,048-run budget on
  about 3,400 runs to distinguish a check during the block from a single
  pass at the end. It then loads [the shift log](fixtures/shift-log.md)
  with oversized buffers at widths 440 and 1100 and checks their capacities,
  the document text, links and layout against the original.
- The native frame harness rendered the fixture alone and after either
  1,000 log lines or 1,000 sentences in one paragraph, in Paper and
  Midnight at both widths. All 32 PNG pairs matched byte for byte with
  the budget set to 192 and unlimited. Checked the top and bottom, plus
  the middle of the two longer files. Inspected the light wide and dark
  narrow fixture and text in the middle and at the end of long blocks.
- The fixture produced identical HTML, Word document XML and print-page
  PNGs from both application builds in Paper and Midnight. Repeated the
  real window checks for #355 and #356 on the combined build. All 18
  button points reached the preview. The edit after Esc was saved in
  both Source and Live.
- All 94 local tests passed in 133.42 s, excluding the three clipboard
  tests. The code-block layout test then passed separately with the
  clipboard-preserving runner. The unrelated notification and file path
  clipboard tests were skipped.
- No PDF driver, printer, physical input, ARM64, other Windows
  version, CI, Store build or low-memory device was tested. The timings
  cover this PC and these documents. No claim about editor memory,
  images, embedded diagrams or worst-case frame times.

## Removing each change

Built ten separate variants in the ignored build directory. Each removal
made `performance_regressions` fail with the updated tests in place.

| Part removed | Observed failure |
| --- | --- |
| Inline segment check | The log made no check within its 3,400 runs. |
| List item check | The list left 1,351 runs after the last check. |
| Quote child check | The quote left 1,351 runs. |
| Synchronous code check | The fence made no check within its 3,400 runs. |
| Synchronous table check | The table left 1,353 runs. |
| Passing line count for incremental code | The fence left 1,351 runs. |
| Passing cell count for incremental tables | The table left 1,353 runs. |
| Final partial group | Only 2,974 of 3,400 log runs were inactive. |
| Shrinking oversized buffers | The small document still held the oversized storage at width 440. |
| Shorter batches for large blocks | The log left 1,351 runs. |

The full-span measurement lifetime was checked separately with the long
paragraph. Before releasing the wrapped measurement early, the median
sampled peak was 208.4 MiB. It fell to 181.9 MiB in the final build.
These samples can miss a brief spike. The memory table above uses the
Windows high-water mark. The two extra buffer checks added at the same
time apply to table cells and links, absent in this paragraph.

## Repeating the checks

With Tinta closed, build x64 Release with BUILD_TESTING enabled. Use a
private `settings.ini` next to the executable. The regular regression
tests use deterministic counts and geometry without a timing threshold.

```powershell
ctest --test-dir build -C Release -j1 -E '^(notification_setting|copy_file_path|code_block_layout)$' --output-on-failure --timeout 180
```

These are the four large single-block inputs in Python. Write the UTF-8
bytes under `build/` without converting newlines. Start a fresh portable
process per input, allow the layout to finish, then read the process
commit peak before scrolling. The table and C++ fence use the generators
in `tools/benchmark_startup.py`.

```python
log = ''.join(f'line {i} from the log with a number {i:04}\n' for i in range(9500))
items = ''.join(f'{i+1}. Ship item {i} to the station at noon.\n' for i in range(5900))
quote = ''.join(f'> Item {i} from the worklog has number #{i:06}.\n>\n' for i in range(8300))
article = ' '.join(f'We sailed past station {i} just before the sun sank on the horizon.' for i in range(13500))
```

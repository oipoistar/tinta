# Reader performance against v4.2.0

Tested on 2026-12-12, Windows x64, Ryzen 9 9950X, Visual Studio 2022
(MSVC 19.44.35221), Release, SSE2 and link-time optimization enabled.
The comparison uses local builds of the v4.2.0 tag (3dca41e) and this
worktree with the same compiler and libraries. All launches used isolated
portable settings. The Store and GitHub release binaries use another build
environment.

## What changed

- Large resumable tables still measure every distinct string in each
  format, including the last row. From 512 distinct values, the UI thread
  can share measurement with up to two other threads. Page styles, layout
  and column sizing stay on the UI thread. The measurements have separate
  destinations and finish before any column is sized.
- Short inline segments with identical text, format, typography and line
  height can share the same shaped layout. The hash only selects candidates.
  The cache holds at most 128 entries per layout pass, even across a
  continuation. Positions, hit targets and colors remain per run. Justified
  text and nonzero letter spacing bypass sharing.
- The reader checks the layout budget between rows inside very large
  tables and code fences. Uniform segments can get an unshaped twin from
  their exact range in the document, including trailing spaces. Other
  runs keep the existing reconstruction path. The reader counts released
  and shared layouts as their state changes.
- A completed layout records the vertical extent of each 128 consecutive
  text runs. Drawing skips groups entirely outside the viewport. It keeps
  paint order, including for wrapped cells whose lines overlap vertically.
  Short and partial documents still use the linear path.

## What was ruled out

A multi-line DirectWrite measurement per group of cells was slower.
Releasing every last distant run on every long document made a fresh
screen of unique prose take 0.74 ms to draw instead of 0.39 ms in the
trial. The final change limits that last pass to oversized resumable blocks.
Four measuring threads raised CPU time on the all-unique ledger, so the
final version caps it at three and avoids reconstructing ordinary text
from glyphs.


## First visible frame

Milliseconds from process creation through the first visible draw, median
of 21 shuffled fresh launches per build and input, with portable settings,
1000 × 800 window and Paper theme. The startup tools use instrumented
copies of both sources. Layout hashes and text-run counts matched in
each case. The first six cases use the repository benchmark, the other
five use the same timing code with the documents described below.

| Input | v4.2.0 ms | New ms | Change |
| --- | ---: | ---: | ---: |
| Start page | 74.41 | 74.58 | +0.2% |
| Small note | 75.80 | 76.06 | +0.4% |
| README | 91.61 | 89.06 | -2.8% |
| 10,000 repeated paragraphs | 109.71 | 104.45 | -4.8% |
| 4,000-row table | 159.51 | 116.32 | -27.1% |
| 10,000 lines of code | 79.39 | 80.18 | +1.0% |
| 2,000-row formatted report | 172.49 | 104.28 | -39.5% |
| 4,200 unique ledger rows | 215.21 | 146.19 | -32.1% |
| 2,500 mixed sections | 95.25 | 94.11 | -1.2% |
| 600 mixed sections (#340) | 93.80 | 88.41 | -5.7% |
| 6,500 unique paragraphs | 85.31 | 80.92 | -5.2% |

## Layout and drawing

Each entry gives v4.2.0 → new, in ms. A temporary native probe linked
against each build's input_tests objects. It parses before starting the
layout timer, uses layoutDocumentViewportFirst and 4 ms continuation
budgets until complete, then runs the reader's memory check. Drawing
measures visible text through EndDraw with the same vertical and horizontal
culling margins in both builds. It excludes other UI and desktop composition.
The probe jumps among 37 positions and takes the median of 50 frames after
five warmups. Each figure below is the median of 11 fresh processes per
input per build, alternating order. Text, word ranges, line buckets, run
positions, bounds and line geometry were hashed. All runs matched.

| Input | Complete layout ms | Visible text ms |
| --- | ---: | ---: |
| Small note | 1.32 → 1.37 | 0.098 → 0.102 |
| README | 24.05 → 22.32 | 0.540 → 0.518 |
| 10,000 repeated paragraphs | 1,309.77 → 111.88 | 2.133 → 0.407 |
| 4,000-row table | 238.81 → 136.24 | 0.748 → 0.547 |
| 10,000 lines of code | 288.92 → 272.43 | 1.454 → 1.405 |
| 2,000-row formatted report | 275.63 → 56.97 | 1.215 → 0.427 |
| 4,200 unique ledger rows | 378.34 → 249.57 | 0.902 → 0.867 |
| 2,500 mixed sections | 656.24 → 245.72 | 0.625 → 0.319 |
| 600 mixed sections (#340) | 165.53 → 75.40 | 1.002 → 0.506 |
| 6,500 unique paragraphs | 166.05 → 157.54 | 0.406 → 0.411 |

## Private memory in the actual app

Each entry gives v4.2.0 → new in MiB. Medians of three shuffled launches
per input per build, using the uninstrumented Release executables.
Sample private bytes about every 7 ms through startup and layout. Wait at
least 1.35 s and for 0.2 s of stable CPU time before taking the settled
reading. Post End and Home through the window's message loop, sample
again, then post Q and verify the input file remains byte-identical.
The sampled peak is a lower bound. GPU initialization is included.

| Input | Peak MiB | Settled MiB | After End, Home MiB |
| --- | ---: | ---: | ---: |
| Small note | 82.7 → 83.4 | 80.7 → 81.8 | 80.7 → 81.8 |
| 10,000 repeated paragraphs | 280.3 → 140.3 | 246.6 → 137.9 | 246.6 → 137.9 |
| 4,000-row table | 316.7 → 150.4 | 117.5 → 115.5 | 117.8 → 115.5 |
| 10,000 lines of code | 460.7 → 143.9 | 121.9 → 121.8 | 122.9 → 121.8 |
| 2,000-row formatted report | 275.1 → 104.0 | 110.7 → 97.0 | 111.4 → 97.0 |
| 4,200 unique ledger rows | 331.9 → 184.4 | 119.0 → 120.8 | 119.3 → 120.8 |
| 2,500 mixed sections | 217.9 → 149.0 | 217.9 → 149.0 | 217.9 → 149.0 |
| 600 mixed sections (#340) | 180.6 → 125.8 | 148.6 → 123.6 | 151.8 → 126.9 |
| 6,500 unique paragraphs | 177.3 → 173.1 | 152.1 → 149.8 | 152.1 → 149.8 |

The formatted report repeats a bold label and inline code beside distinct
row names. The ledger contains unique order IDs, amounts and lot numbers.
The 2,500 sections use the #340 heading, paragraph, three-column table
and code pattern with varying numbers. The 600 sections use the checked-in
long-document-340.md. Unique prose varies the route IDs and passenger
counts in each paragraph. The harness README omits active image tags.
Repeated paragraphs are a high-reuse case and do not predict gains for
a book of unrelated paragraphs.

## Controls and tradeoffs

The local release executable grew from 5,384,704 to 5,394,432 bytes
(+9,728 bytes, 0.18%). A 4,200-row ledger of distinct cells needs no
repeated labels to benefit. The final limit of three measuring threads
brought the median process CPU time per ledger launch from 1.08 s to
0.97 s in the window runs, with three samples each. More than one core
can be busy during the shorter width pass. The ledger retained about
1.8 MiB more after settling despite its lower peak.

In the 11-pair layout runs, the small note took 0.051 ms longer to lay
out and 0.0034 ms longer to draw. Unique prose took 0.0054 ms longer
to draw. I rechecked the three controls with 32 more alternating pairs.
The machine was slower in this series, so compare builds within each row.

| Control | Complete layout ms | Visible text ms |
| --- | ---: | ---: |
| Short note | 1.495 → 1.529 | 0.134 → 0.129 |
| README | 30.93 → 27.79 | 0.560 → 0.565 |
| Unique paragraphs | 222.65 → 210.36 | 0.459 → 0.435 |

The start page, short note and long code fence were 0.17, 0.27 and
0.78 ms slower respectively to first frame. These results do not show
a general startup improvement for small documents.

Unique prose used 0.609 → 0.688 CPU seconds at startup in the first
three real-window samples. Eight further launches per build had identical
0.75 s medians, with 174.5 → 174.6 MiB peak. In 32 more native probe
runs per build, total process CPU was 422 → 406 ms and visible text was
0.470 → 0.463 ms. Thus there was no consistent slowdown in these controls.
These timings are local observations, not guarantees about other hardware.


## Correctness checks

- The new reader-layout.md fixture contains 320 rows, repeated normal and
  bold labels, multilingual text, a link, a quote, a list, code and the
  widest value in the final row. At 440 and 1100 px in Paper and Midnight,
  performance_regressions compares the serial table path with incremental
  layout after restoring a reading position. It checks all word ranges,
  widths, line wrapping, shared formats, the budget and visible paint order
  at eight positions, including a return to the start.
- An initial exact comparison found 0.143 px of accumulated height
  difference on a narrow 22,979 px document. The same difference was
  present on unmodified v4.2.0. Serial and incremental geometry hashes
  each matched their own baseline. The regression check allows less
  than 0.5 px of vertical rounding across those two paths and compares
  the horizontal coordinates and text ranges exactly.
- The text_layout_rest test reads the glyphs, lines, advances, typography,
  positions and hit tests back before and after releasing a layout. It
  also exercises CSS spacing, justification, near and restored positions,
  shared layouts and editor exclusions.
- Compared the four performance-layout.md images byte for byte with the
  baseline, and inspected the light wide and dark narrow renderings.
  For reader-layout.md compared HTML, word/document.xml and every page
  from the native print rasterizer.
- All 94 local suite tests passed in 158.20 s including 533 checks in
  text_layout_rest. Its fixture sweep covered 169 document layouts and
  53,930 runs. The standard local command excluded notification_setting,
  copy_file_path and code_block_layout to preserve the clipboard. The
  code-block test was also built and run separately with ClipboardSnapshot
  around the copy section and a guard against incomplete capture. It passed.
  The two unrelated clipboard tests were not run.

### Changes removed individually

Each variant was built separately in the ignored build directory. These
are deliberate failures of the native regression checks.

| Change removed or broken | What failed |
| --- | --- |
| Sharing identical text | No shared regular and bold groups |
| Budget check between table rows | Restoring a deep position retained every row |
| Recording text bands | A completed document had no index |
| Looking past the first run for a band's extent | Visible text or paint order differed |
| Counting released and pinned runs | The restored position showed no inactive runs |
| Storing each measured width | Serial and incremental geometry differed |
| Retaining spaces after the last word | Recreated glyphs differed |
| Applying the original typography | Recreated glyphs differed |

### Repeating the tests

~~~powershell
cmake -S . -B build -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -j1 -E '^(notification_setting|copy_file_path|code_block_layout)$' --output-on-failure --timeout 180
~~~

Use a private settings.ini beside any standalone executable. Run timings
serially with the build finished and no other Tinta windows open. The
standard six startup cases use tools/instrument_startup.py and
tools/benchmark_startup.py. The new reader check runs in
performance_regressions without a timing threshold.

### Limits

Measurements are local and depend on processor speed, DirectWrite, fonts,
the Windows desktop and background load. I did not test a different PC,
a low-core machine, a different Windows version, ARM64, a physical printer,
the Store package or GitHub Actions. Export checks compare files without
opening Word or sending a job to a printer. Full, non-resumable layout,
editor memory, diagrams and images were not the targets of the table
measurement or the row budget changes.

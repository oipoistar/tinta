# Reader and Replace validation (#370, #373, #374, #376)

Built on Windows x64 with Visual Studio 2022, Release, SSE2 and link-time
optimization. The starting point is the merged #377 tree at 7071f4c.
The new options are off by default. This record includes the #377 measurements
so the effects of the two sets of changes can be distinguished.

## Reader and editor cases

- #370. The single document caption uses the active foreground on both the
  GDI first frame and Direct2D redraw. The pixel test samples the Direct2D
  label. The first-frame harness compares the two painters separately.
- #373. Run the search input and Find bar tests with the mixed Markdown
  fixtures. Remove newlines from two disjoint ranges using the same open
  Replace bar. The second drag runs backwards. Its matches update on release.
  The third range stays unchanged. Check the selection tint with wrapping
  on and off, a click without a new selection, a non-drag selection, and
  an explicit switch back to whole-document search.
- #374. The mixed neighbors.md document has headings, prose, links, lists,
  quotes and a table. Compare the displayed blocks with newline counts in
  the Markdown at 1050 and 430 pixels. The number refers to the first
  available source anchor of a top-level block. Wrapped rows and cells
  do not each acquire a line number. No markers are retained when disabled.
  List items and lines of code have their own numbers since
  [the follow-up](scrollbar-lines-mermaid-dates-validation.md).
- #376. Select documents, switch from Tabs to Files and back, scroll in a
  short window, check the resize edge and the active title's close target,
  and preview another file while both preferences are enabled. Verify the
  preferred sidebar width survives a narrow window. Editing keeps horizontal
  tabs. The sidebar is for reading a file and is hidden in Zen mode.
- Check settings layout, defaults, saving and reloading both options, and
  translation coverage. Inspect the native screenshots of the light and
  dark reader, the settings pages and a narrow window. Screenshots live in
  ignored build directories.

## Regression controls

I compiled five variations of the native tests in separate build outputs,
each with one change reversed. Each failed on the intended check.

| Variation | Failure observed |
| --- | --- |
| Dim the single title again | Active label contrast |
| Hide the saved selection | Missing range tint in both wrap modes |
| Ignore a new selection | Stale range after mouse-up and wrong replacement |
| Skip drawing line numbers | Missing labels at both widths |
| Always target the first tab | Wrong close target in the active caption |

## Reader previews in #377

The contributor's original version showed stale text from disk for a dirty
tab. The follow-ups read the parked text, bound the UTF-8 conversion and
make room for both the title and window drag target. See
[reader-preview-validation.md](reader-preview-validation.md) for the
original failures and coverage of the fallbacks.

A timed copy of the interface harness exercised the actual file selection
handler 25 times at each size. Timings cover preview creation and restoration
of the current layout. The over-limit case offers to open the file instead.

| Input | Median ms | p95 ms |
| --- | ---: | ---: |
| 4 KiB | 7.49 | 8.97 |
| 128 KiB | 15.01 | 21.45 |
| 128 KiB + 1 byte | 0.37 | 0.92 |

A separate timed run on surfaces.md alternated light theme cards 50
times after three warm-ups. The median hover handler took 0.73 ms
(p95 3.11 ms). Including any requested viewport layout, the median
was 5.67 ms (p95 11.35 ms), excluding the final screen presentation.
The saved theme was unchanged and all 344 checks in the probe passed.

## Performance

Compared with v4.3.0 at 00ddea7 on this PC. Used instrument_startup.py
on separate copies and the inputs from benchmark_startup.py. Fresh
processes used portable settings on the same logical processor. The driver
shuffled the cases and alternated which build ran first within each pair.
Process memory counters were sampled after the first frame. These are
warm-cache launches and do not simulate rebooting Windows. Timings exclude
the earlier samples collected during a build.

### Patched #377 compared with 4.3.0

48 launches per build for each case. The first-frame hash and text-run
counts matched throughout. The executable grew from 5,713,920 to 5,736,960
bytes (+22.5 KiB). Each pair of columns reads from v4.3.0 to #377.

| Input | First frame ms | First paint ms | Private MiB | Working set MiB |
| --- | ---: | ---: | ---: | ---: |
| Start | 101.34 → 102.74 | 12.36 → 12.69 | 5.730 → 5.734 | 20.242 → 20.246 |
| Short Markdown | 97.71 → 97.26 | 5.44 → 5.47 | 5.926 → 5.922 | 20.566 → 20.578 |
| README without images | 110.35 → 109.05 | 8.61 → 8.02 | 7.465 → 7.412 | 21.783 → 21.791 |
| 10,000 paragraphs | 164.26 → 164.07 | 8.42 → 9.69 | 41.957 → 42.031 | 55.781 → 55.861 |
| 4,000 table rows | 232.60 → 226.28 | 5.74 → 6.16 | 17.354 → 17.430 | 31.480 → 31.506 |
| 10,000 lines of code | 113.59 → 109.71 | 9.40 → 9.63 | 10.734 → 10.729 | 23.324 → 23.340 |

The isolated first paint was slower on the long prose and table inputs in
this sample. I repeated the test with CPU counters, promoting the renderer
to Direct2D after the first frame and drawing the same viewport repeatedly.
After one warm-up, 24 redraws per process across 112 pairs for each of the
six documents gave 32,256 measured redraws. For each launch I used its
median redraw time, then compared matched launches. The percentages below
are medians of the percentage changes within pairs.

| Input | v4.3.0 redraw ms | #377 redraw ms | Paired change |
| --- | ---: | ---: | ---: |
| Start | 5.219 | 4.983 | −0.26% |
| Short Markdown | 2.131 | 2.361 | +10.30% |
| README | 2.918 | 3.017 | +0.39% |
| 10,000 paragraphs | 4.079 | 3.956 | +4.13% |
| 4,000 table rows | 2.604 | 2.722 | −2.04% |
| 10,000 lines of code | 3.940 | 4.296 | +1.95% |

Across 672 pairs the median change in first-paint time was −3.10% and
in redraw time +2.60% (95% paired bootstrap interval −0.41% to +5.71%).
Redraw thread cycles rose 2.88%. Short Markdown was the clearest regression,
about 0.23 ms per redraw (paired interval +3.06% to +20.80%). Before
EndDraw, drawing this page went from 0.119 to 0.127 ms. The remainder
includes the graphics submission and wait. This is a stationary redraw
benchmark, so it cannot establish a frame rate while scrolling.

### Initial issue build before the first-frame refinement

The earlier issue build was 5,747,712 bytes. These launches were in a
separate session. Compare each result to the baseline on the same row.
There were 28 fresh processes per build and input. Hashes and run counts
matched. The median paired change in first-frame time was −0.53% across
168 pairs (95% paired bootstrap interval −7.62% to +3.95%).

| Input | First frame ms | First paint ms | Private MiB | Working set MiB |
| --- | ---: | ---: | ---: | ---: |
| Start | 123.29 → 118.07 | 13.75 → 13.97 | 5.738 → 5.736 | 20.242 → 20.238 |
| Short Markdown | 126.78 → 118.96 | 8.04 → 8.22 | 5.906 → 5.910 | 20.541 → 20.537 |
| README without images | 124.89 → 132.88 | 10.70 → 11.36 | 7.418 → 7.646 | 21.799 → 21.854 |
| 10,000 paragraphs | 201.90 → 198.78 | 11.93 → 10.69 | 41.953 → 41.998 | 55.801 → 55.834 |
| 4,000 table rows | 275.30 → 274.14 | 8.59 → 7.65 | 17.414 → 17.408 | 31.494 → 31.510 |
| 10,000 lines of code | 134.83 → 135.50 | 10.52 → 10.53 | 10.721 → 10.852 | 23.318 → 23.342 |

The README first frame in that batch was 6.4% slower by separate
medians. In a separate 88-pair README check without a build or tests
running, median first frame was 117.471 → 117.456 ms, first paint was
8.518 → 8.297 ms and private memory was 7.461 → 7.480 MiB. The paired
change over all 116 README pairs was −0.77% (95% interval −4.98% to
+4.06%). This did not reproduce a consistent slowdown.

## Reader startup with the preferences enabled

In the first implementation, selecting either option started Direct2D
immediately. A 16-launch sample of short Markdown took 82.84 ms with
both options off, 126.45 ms with numbers and 126.21 ms with tabs.
Private memory rose from 5.92 MiB to over 12 MiB. The final implementation
shares label layout and geometry between Direct2D and the lightweight
first-frame painter. The existing fallbacks, including multi-tab sessions,
still use Direct2D.

The native first-frame fixture now keeps the open source text, just as
the application does. Check reader lines and vertical tabs independently
and together at 1000 × 800, 440 × 700 and 1400 × 900. With secondary
formats deferred, fresh-process images showed an empty tab row and no
line numbers. All nine new checks reproduced this. Making the small UI
label available before the editor formats fixed them. The 376 checks
passed and I inspected fresh-process frames of the README with both
options on. The sidebar, active title and gutter are visible at startup.

The five-configuration run used 32 launches per build and input with
the same profiling harness. The sidebar reduces the reading area. The
line-number gutter can also change the text wrapping, so layout hashes
are compared only between the two default builds.

| Input | v4.3.0 ms | New defaults ms | Numbers ms | Tabs ms | Both ms | Private MiB, default → both |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Start | 151.70 | 146.46 | 137.15 | 150.15 | 155.29 | 6.156 → 6.145 |
| Short Markdown | 128.21 | 124.30 | 142.46 | 153.94 | 139.14 | 6.330 → 6.340 |
| README | 147.65 | 188.14 | 169.36 | 175.28 | 153.89 | 8.053 → 8.234 |
| 10,000 paragraphs | 198.51 | 221.64 | 215.07 | 212.32 | 199.83 | 41.719 → 42.006 |
| 4,000 table rows | 265.69 | 307.14 | 296.85 | 257.30 | 277.05 | 17.445 → 17.438 |
| 10,000 lines of code | 157.10 | 151.78 | 168.31 | 158.60 | 164.51 | 11.197 → 11.301 |

The original 6–7 MiB increase is gone. The first draw still has extra
text and controls to paint. The short document's paint rose from
4.93 ms with the preferences off to 6.81 ms with both on. With defaults
the five-way run showed larger differences than earlier in loading,
window creation and font setup, particularly for the README and table.
The second comparison below keeps the two default binaries adjacent.

### Final issue build at default settings

The experimental executable is 5,750,272 bytes (+35.5 KiB against v4.3.0).
48 matched pairs per input, same order alternation and portable settings
as the original comparison. Layout hashes and text-run counts matched.

| Input | First frame ms | First paint ms | Private MiB | Working set MiB |
| --- | ---: | ---: | ---: | ---: |
| Start | 141.07 → 144.49 | 11.81 → 11.82 | 6.143 → 6.162 | 21.316 → 21.355 |
| Short Markdown | 132.09 → 126.72 | 5.15 → 4.75 | 6.385 → 6.342 | 21.660 → 21.668 |
| README without images | 136.34 → 140.23 | 7.40 → 7.74 | 8.084 → 8.000 | 23.016 → 22.959 |
| 10,000 paragraphs | 191.41 → 213.21 | 8.10 → 8.50 | 41.750 → 41.750 | 55.584 → 55.609 |
| 4,000 table rows | 276.30 → 263.30 | 5.65 → 5.09 | 17.447 → 17.523 | 31.883 → 31.912 |
| 10,000 lines of code | 152.59 → 150.50 | 7.93 → 7.44 | 11.303 → 11.322 | 24.539 → 24.541 |

Across the 288 pairs the median change was +0.39% to first frame
(95% bootstrap interval −2.94% to +3.66%), −0.61% to first paint and
+0.004 MiB of private memory. The separate first-frame medians for the
long-prose case differed by +11.39%. Its median matched-pair change was
+0.51% (interval −4.99% to +10.53%). These variable timings do not rule
out a slowdown on individual files.

## Test coverage and limitations

The main local CTest runs omitted notification_setting, copy_file_path and
code_block_layout on this PC. For the PR, the parallel run had failures
in find_bar, live_editor, word_delete and editor_drag_move. The serial
run passed those and failed clipboard_keys. Running these five twice
each in sequence passed. Together the results cover all 94 eligible
cases. Window focus, clipboard access and mouse capture are shared,
so use serial CTest for this suite.

The first Windows run passed 96 of 97 cases. The read-only default mode
of copy_file_path reproduced 80 failures at fixed coordinates that now
belong to Files. Commit a886c2c changes only tests and documentation.
I ran its read-only executable in isolation with a clipboard sequence
guard on both the PR and combined trees. Both passed without a change
to the clipboard sequence.

The combined tree's first full run failed the previous Reopen tabs
row-order assertion, plus the test that simulates a busy clipboard. The
updated assertion checks all four Files and tabs rows including Vertical
tabs. The clipboard test passed untouched on the next full run. All 94
eligible tests passed in 227.79 seconds on that run.

Native exports of neighbors.md and find-bar-319.md with both settings
disabled and then enabled produced byte-identical HTML, DOCX and five
print-page PNGs. PDF bytes differed, but all five PDF pages rendered to
identical pixels with PyMuPDF. The source documents were unchanged.
I checked the 430-pixel view again after limiting the sidebar to 40% of
the narrow window. The heading wraps at word boundaries there.

After optimizing the first-frame path, touch_gestures and live_editor
failed in one run and both passed twice on retry. I strengthened the
first-frame test to match deferred UI initialization and reran the whole
local suite with the corrected build. All 94 eligible cases passed
together in 260.15 seconds.

The [final Windows run](https://github.com/oipoistar/tinta/actions/runs/51465033308)
passed the release CPU checks and all 97 tests in 110.79 seconds of CTest.
The tested files match the tree of #377 at a886c2c and merge 7071f4c.
Only the temporary test workflow differed. Its branch was removed.
The local issue edits were outside this Windows CI run.

Limitations include real touch hardware, network folders, a full Windows
cold boot and timing with other devices or graphics drivers. The reporter's
Mermaid chart for #375 arrived later. See
[its record](scrollbar-lines-mermaid-dates-validation.md).

# Regular expression search and replacement

Checked on 2026-12-17 against `606ad1b`. Both builds used MSVC 19.44,
x64 Release, SSE2 and link-time optimization. The single executable grew
from 5,449,216 to 5,713,920 bytes, up 258.5 KiB (4.86%). Its imports added
no DLLs. The linker map contains RE2 and no `std::basic_regex`. The binary
contains both dependency licenses.

## Functional checks

- The native Find bar harness opened [the mixed document](fixtures/find-bar-319.md)
  and found four tickets in a link, emphasis, code and a quote. Inspected the
  light and dark bar images at 1,050 and 330 pixels respectively. The query,
  toggle and results button have separate targets. Word boundaries draw
  insertion markers.
- The editor tests exercise the mouse and keyboard toggle, F3 recall, Unicode
  offsets after a supplementary character, inline case flags, multiple lines,
  line anchors, captures, dollar signs, tab and newline replacement, scoped
  edits, deletion, invalid input and undo. A separate comparison checks the
  literal scan against a folded string search for every selection in a mixed
  Latin, Croatian and Greek sample.
- The folder and folding tests check CRLF input, match lengths, filenames,
  invalidated results and opening only matching sections. Existing HTML,
  export, startup and rendering tests passed.
- The local Release run passed 94 of 94 eligible groups. The clipboard-writing
  groups `notification_setting`, `copy_file_path` and `code_block_layout`
  were excluded. The release CPU check passed. A separate pass over the
  linked regex library objects found no unexpected AVX instructions under
  that check.
- In disposable copies of the input harness, removing surrogate-pair
  accounting broke the emoji offset assertion. Removing dollar expansion
  broke the capture and invalid-reference tests. Disabling multiline anchors
  broke the line-start and insertion tests. The unmodified control passed.

## First visible frame

Used `tools/instrument_startup.py` and `tools/benchmark_startup.py` with
isolated settings and a warm filesystem. Medians in milliseconds over 41
shuffled fresh processes per build and input. The first batch showed higher
start page and README timings, so those two cases include another 81 launches
per build, pooled before computing the medians. That gives 816 launches in all.
First frame ends at the first visible draw. Render is the time spent drawing that
frame. All layout hashes and text-run counts matched.

| Input | First before | First after | Change | Render before | Render after | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Start page | 41.495 | 42.240 | +1.80% | 5.899 | 6.034 | +2.29% |
| Short note | 41.568 | 40.987 | -1.40% | 2.080 | 2.023 | -2.74% |
| README without images | 45.227 | 45.623 | +0.88% | 3.208 | 3.433 | +7.01% |
| 10,000 paragraphs | 69.251 | 69.104 | -0.21% | 4.111 | 3.953 | -3.84% |
| 4,000 table rows | 77.065 | 77.324 | +0.34% | 2.317 | 2.361 | +1.90% |
| 10,000 code lines | 46.112 | 46.054 | -0.13% | 3.582 | 3.507 | -2.09% |

The README draw took 0.225 ms longer in the pooled measurements, although
its first frame was within 1% of baseline. To reduce scheduling differences
the start page and README were also checked in 61 shuffled launches per
build and input with both processes restricted to the same logical processor.
These 244 samples are separate from the table above.

| Input | First before | First after | Change | Render before | Render after | Change |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Start page | 58.447 | 58.913 | +0.80% | 5.328 | 5.264 | -1.20% |
| README without images | 60.475 | 60.562 | +0.14% | 2.757 | 2.852 | +3.45% |

For subsequent frames the profiling copies switched from GDI to Direct2D,
drew one warm-up frame and timed another 40 README draws. The median of
the per-process medians across 24 launches per build on one logical
processor was 0.9355 ms before and 0.9430 ms after (+0.80%).
This measures stationary redraws. Scrolling latency was not measured.

## Search and parsing

A temporary harness in the two profiling builds called `performEditorSearch`
on 20,000 copies of the line `Some text with an item-0025 and a long line of text.`
with LF endings (1,060,000 UTF-16 units). Each case had one warm-up per
process. Parser inputs used bold prose with a Markdown link, or a div with
an anchor, mixed-case href and quoted title. Each pair of builds ran on the
same logical processor in alternating order. Times below are medians in
microseconds across 12 processes per build, 30 measured searches or 15
parses and regex scans per process. Regex timing uses a compiled pattern.

| Operation | Before | After | Change |
| --- | ---: | ---: | ---: |
| Find `item`, 20,000 hits | 231.4 | 194.9 | -15.76% |
| Find `zebra`, no hits | 201.1 | 125.4 | -37.63% |
| Find `e`, 100,000 hits | 250.6 | 229.7 | -8.34% |
| Parse 1,000 Markdown paragraphs | 1941.0 | 1891.4 | -2.56% |
| Parse 1,000 HTML blocks | 5864.0 | 2247.8 | -61.67% |
| Find `item-([0-9]+)`, 20,000 hits | — | 2518.4 | — |

An earlier version of this branch slowed the common literal query on the
controlled run. The final scan handles a single character separately and
checks four possible starts per iteration for longer queries.

These checks cover this Windows machine and the specified inputs. Cold disk
caches, other CPU architectures, individual localized layouts, network
folders and arbitrary user patterns were not benchmarked. No remote CI ran.

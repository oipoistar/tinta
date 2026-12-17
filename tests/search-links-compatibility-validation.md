# Selection search, processor compatibility and links (#366–368)

Checked on 2026-12-16 on Windows x64, MSVC 19.44.35221, Release,
SSE2 target, link-time optimization on. The starting revision was
v4.2.2 (8ce8ff1).

## Find and Replace (#366)

- The mixed [editor fixture](fixtures/find-table-focus.md) exercises
  a backward selection with identical words on either side. The input
  tests use the window's key handlers for Find, F3, Replace and Replace All.
  They check both boundaries, adjacent and overlapping candidates, growth,
  shrinkage, deleting the entire range, toggling Selection twice and a
  reloaded shorter file. A source change outside Replace invalidates a scoped
  search. It must never extend Replace All to the rest of the file.
- The [reader fixture](fixtures/find-bar-319.md) checks absolute highlight
  offsets, a click to expand the scope and transfer of a unique literal
  passage into Markdown. When the source range is ambiguous, the editor
  asks for a fresh selection. The results panel still searches across files.
  Replace All treats spaces literally, including those after heading markers.
- Inspected native frames of the reader bar at 1050 px in Paper and
  330 px in Midnight. The label, query, counter and results button were
  distinct. The suite also exercised Source, Split and Live drags and
  the magnifier and Selection pointer targets. I did not inspect every
  language, system scale or physical touch keyboard.
- In isolated copies I removed each search boundary separately. Initially
  a missing reader start bound passed because there was no earlier match.
  I added one to the fixture and verified both missing bounds now fail.
  Removing the length adjustment, the stale-range guard, the Selection
  toggle or the reader-to-editor transfer also failed the relevant test.

## Opening files without AVX (#367)

The published x64 v4.2.2 binary (linker 14.52) at the reporter's RVA
`0x2935d3` contains `c5 f9 ef c0`, a VPXOR on XMM registers. This
instruction requires AVX. The release configuration already requested
SSE2. I could not isolate which compiler or link step emitted it.

The release job now selects Visual Studio 2022 x64 on Windows Server 2022.
[The release check](check_release_cpu.py) reads the MSVC linker map and
disassembles the final executable with the build's linker. It checks for
AVX instructions on XMM registers attributed to application code. It
excludes library members and wider vector loops because the runtime and
inlined string comparisons include CPU-dispatched implementations. The
local build passed (998,476 application instructions scanned). A separate
`-DTINTA_ARCH=AVX` build failed on VPXOR and other VEX instructions as
intended. This check targets the observed failure. It cannot certify every
possible processor path. I did not run on a pre-AVX CPU, on the reporter's
PC or on GitHub Actions.

## Clicking links (#368)

The [link fixture](fixtures/link-opening.md) uses the normal mouse handlers.
The shell hook verifies that the gesture and capture have ended, then moves
the pointer near a scroll edge while the browser would be launching. The
selection focus and autoscroll stay unchanged. The original code failed
the press-state check. Leaving selection active in a test copy reproduced
both failures. No browser or external program was launched by this test.

## Validation and timing

All 94 local tests passed in the first parallel run and the final serial
run. One intermediate parallel run failed a paste assertion in
`sheet_canvas` while `live_editor` was running. Both use the system
clipboard with snapshots, so interference is possible. The cause was
not established. No sheet code changed. The local runs excluded `notification_setting`,
`copy_file_path` and `code_block_layout` to preserve the clipboard.
Portable settings were isolated. Tinta exported all three fixtures to HTML,
DOCX and PDF. I checked representative text or links in HTML and DOCX,
the DOCX archives, PDF signatures and that the input files were unchanged.
I did not inspect printed output or open the exports in Office.

The ordinary executable grew from 5,444,608 to 5,449,216 bytes (+4,608)
compared with the local v4.2.2 build. The GitHub executable uses a different
toolchain. The [startup harness](../tools/benchmark_startup.py) compared
profiling copies of both trees built with the same compiler, using shuffled
fresh processes, isolated settings and a warm filesystem. The first visible
draw ends at EndDraw. All layout hashes and run counts matched.

Median milliseconds from two batches of 41 and 40 launches per input per
build, 486 launches in total. The README case omits remote images.

| Input | First frame v4.2.2 | First frame new | Render v4.2.2 | Render new |
| --- | ---: | ---: | ---: | ---: |
| Start page | 29.906 | 30.113 | 5.826 | 5.921 |
| Short note | 28.847 | 29.097 | 1.896 | 1.879 |
| README | 32.643 | 32.192 | 3.004 | 3.004 |

The first-frame medians changed between −1.38% and +0.87%. Rendering
changed between −0.90% and +1.63%. The variation between batches was
larger than the differences between builds on this machine.

## 4.3 release check for switch tables (#367)

[The first 4.3 run](https://github.com/oipoistar/tinta/actions/runs/50061020725)
flagged two apparent AVX instructions at offsets 0x172A20 and 0x21C664.
The runner did not retain the binary. The local Release build has switch
tables in the corresponding renderer and editor functions. Reconstructing
their addresses at the reported offsets in two data-only COFF objects
reproduced both exact disassemblies with LINK. The renderer entry
`C5 F8 16 00` decodes as `vmovhps xmm0,xmm0,qword ptr [rax]`. Two adjacent
editor entries contain `42 C4 21 00 58 C4`, decoded as `vaddps xmm8,xmm15,xmm4`.

The check now verifies the image-base load, indexed lookup, addition and
indirect jump. Only contiguous entries targeting instruction boundaries
in that function before the table are classified as data. Unknown layouts
still fail. The local checker identified 23 and 5 destinations respectively.
`python -B tests/test_release_cpu.py` exercises both layouts and rejects
unverified ranges. The x64 release passed and the deliberately AVX-enabled
build still failed on genuine instructions including `vpxor`. No physical
pre-AVX CPU was available.

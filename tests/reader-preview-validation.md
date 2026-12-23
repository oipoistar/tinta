# Reader previews (#377)

Compared the two commits through 45ce597 with the follow-up on Windows x64,
VS 2022 Release, SSE2 and link-time optimization. The executable grew from
5,713,920 bytes in v4.3.0 to 5,736,960 bytes with the PR.

The native ui_surfaces test uses the mixed neighbors.md and surfaces.md
fixtures. With the new assertions and the original PR code, the view showed
the saved text of a dirty tab, missed the open-only hint for a 135,000-byte
UTF-8 draft and crowded the filename at 265 DIPs at 100%, 150% and 200%.
All five assertions failed. With both fixes the group passed. Checked the
light 1050 px preview, dark 430 px preview and the 220 px overflow image.
The harness checks that the current document and the parked buffer survive.
The large active document, oversized destination, canvas, pending image and
PlantUML cases exercise fallbacks. Network paths and touch hardware were
not tested manually.

For the comparison use tools/instrument_startup.py on the release and the
PR and tools/benchmark_startup.py with isolated portable settings, fresh
processes and all six default inputs. The first 23 runs per input and build
overlapped compilation. All layout hashes and run counts matched but the
timings were noisy, so use an idle rerun for performance decisions.

The wider window_drag_and_title_space matrix also found 30 cases where the
first adjustment left too little space to drag the title bar. The final
layout reserves drag space before offering either optional button.

The first complete Windows run passed 96 of 97 tests. copy_file_path
right-clicked fixed coordinates at 48 and 60 DIPs. In reading mode these
landed on the new Files button. The same 80 assertions failed locally.
Probe the caption past Files instead, verify that Files itself cannot open
the tab menu, and repeat for a detached tab. Both cases passed locally in
the default read-only mode with the clipboard sequence unchanged. This
follow-up changes only test code and this record. The application remains
the build measured at 79d8959.

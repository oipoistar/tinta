# Reading, search and copy (#346, #348, #349, #350, #351)

Checked locally on 2026-12-12 with Windows x64, MSVC 19.44.35221, CMake Release
and the default architecture and link-time optimization. The starting point
was master at a3e7814, including #354. The build directory and all the
application launches used private portable settings.

## What was checked

- **Read-only window (#346)**. Launched two private copies of the Release
  executable with open-in-tabs enabled. The ordinary copy stayed open while
  the second opened a file with spaces in its name using both --read-only
  and --edit with openMode=source. The second had its own window, marked
  read-only. Posted E, X, F, Esc, Esc and Q through its message loop. It
  stayed open until Q, preserved the file byte for byte and left the source
  preference intact. The reading_options test also exercises editing and
  replacement shortcuts, the menus, a review note, a checkbox click, and
  HTML, Word and PDF exports aimed at the input. Exporting HTML elsewhere
  still worked. The first_frame test compares the read-only start page in
  the GDI and Direct2D renderers, including the controls that respond to clicks.
  A valid canvas opened in a read-only tab stayed unchanged after Delete,
  F2 and leaving the sheet.
- **Exit with Esc (#348)**. Tested the General switch in the settings window,
  persistence, the default close message, Esc in Find, and Q with Esc exit
  off. The switch affects the final close action in reading view.
- **File names only (#349)**. The search_results_panel test opens
  fixtures/search-panel/current.md and another tab outside its directory.
  The panel found Needle guide.md by name, 410 generated siblings and a
  .markdown file larger than 1 MiB. It excluded body-only hits, showed no
  snippets, opened an existing tab by mouse and Enter, and restored the 50
  in-document text matches when the panel closed. Inspected panel frames at
  650 and 1050 px. The option applies to the selected scopes, other open tabs
  and the current folder's other .md and .markdown files.
- **List numbers (#350)**. The mixed reading-options.md fixture starts at
  seven, repeats 1 in the source, and includes nested items, an unchecked
  task and a literal numbered code block. Checked the displayed numbers
  7, 8, 9 and nested 1, 2 in plain text, whole and partial selections, and
  a single native ordered list marker in rich text. The rich_copy test
  checks mixed tasks, links and formatting. Also ran its --clipboard-test
  with the built-in snapshot and restore guard. No clipboard contents were logged.
- **Single newlines (#351)**. Laid out fixtures/reading-options.md at 1000
  and 360 px in Paper and Midnight in both modes. Inspected the light wide
  and dark narrow reading frames, including a quote, link, list, table,
  explicit hard break and code. Verified HTML and the line breaks inside
  word/document.xml in all four Word files. Inspected both one-page A4
  outputs from --printpages. Strict Markdown remains the default. Neither
  mode changes the Markdown file.
- **Character references (#352)**. The unchanged a3e7814 build passed
  char_refs and html_tables before the new changes. The new suite includes
  both tests again. This is post-merge verification of #354.

Settings layout checks cover all eight interface languages and two themes.
I inspected the General and Appearance frames in English. The first run
found an outdated adjacency assertion in code_wrap. The test now checks all
four adjacent reading controls, including Strict line breaks.

## Regression checks with changes removed

Recompiled modified copies of individual translation units under build/
and relinked them with the native input test objects. Each of these variants
failed its relevant check. The worktree sources were left in place.

| Change removed | Failure observed |
| --- | --- |
| Read-only menu restrictions | A command that changes a document was available |
| Opening-mode override | The saved source mode applied |
| Review-note guard | A note could be started |
| Task hit and write guards together | A click changed the private fixture on disk |
| HTML export target check | Export replaced the private input |
| Esc preference check | Esc posted a close message with exit off |
| Filename filtering in the worker | Large and later files were missing |
| Skip in-document text search | Content matches appeared with the name filter |
| Enter on a filename | The matching tab did not open |
| Ordered markers in plain copy | The nested and non-1 numbers disappeared |
| Partial selection exception | The first word acquired a prefix |
| Reader, HTML and Word line breaks, one at a time | Each output lost its single newline |
| Loading the Esc preference | Settings failed to round-trip |

## Local suite

The three exclusions protect the clipboard. All generated frames and
exports are in the ignored build directory.

~~~powershell
cmake -S . -B build -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release -j1 -E '^(notification_setting|copy_file_path|code_block_layout)$' --output-on-failure --timeout 180
~~~

A later run failed once while checking the Mermaid clipboard text in
sheet_canvas. The first run had passed it. The sheet check now uses the
same retrying clipboard open as the rich-copy test and checks that it has
a snapshot before it changes the clipboard. The standalone launch check
runs with **python tests/validate_read_only.py** after closing Tinta.

The final serial run passed all 94 selected tests in 142.11 seconds,
including code_wrap, sheet_canvas and reading_options. The separate
real-window launch check passed as well.

## Size and first visible frame

The x64 Release executable was 5,374,976 bytes on a3e7814 and is
5,384,704 bytes with these changes, an increase of 9,728 bytes.

The startup tools built instrumented copies of a3e7814 and the worktree.
Two shuffled series of 11 and 21 launches per case per build used private
settings, a 1000 px window and the same inputs on a Ryzen 9 9950X.
Each value is the median of 32 fresh processes, from process creation
through the first visible render. Layout hashes and text-run counts matched.

| Case | a3e7814 (ms) | Updated (ms) | Difference (ms) |
| --- | ---: | ---: | ---: |
| Start page | 62.41 | 62.29 | −0.12 |
| Small Markdown file | 62.19 | 64.24 | +2.04 |
| README without images | 71.67 | 74.50 | +2.83 |
| 10,000 paragraphs | 92.21 | 91.68 | −0.53 |

These are local timings. The small document and README had higher medians
in both series, with overlapping middle halves of the samples. No claim
about a speedup or a specific cause follows from these runs.

## Limits

Local Windows checks only. The native print rasterizer was exercised without
sending a job to a printer. I did not run Pandoc, open the DOCX files in
Word, test a physical printer or exercise every sheet gesture by hand.
Read-only is a Tinta window mode. File permissions and other applications
are unaffected.

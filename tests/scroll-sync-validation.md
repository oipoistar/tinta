# Edit-mode preview follows the editor through long documents (#267)

Validated on Windows with the Release build on 2026-10-21, with the
reporter's redacted document and settings (1,049 lines, 23 images, kept in
the ignored `out/issue-267/`) and a fixture shaped like it.

## Problem

In edit mode the preview stopped following the editor at about line 275 of
the reporter's document and only moved again once the editor scrolled back
up past it.

The preview follows through scroll anchors: each laid-out block records its
source offset and rendered height, and an anchor is kept only when its
offset is larger than the last one's. Line 274 of the document opens a YAML
code block whose first line is indented. md4c reports that indentation from
its own static string of spaces, and the parser took the block's offset
from the first text it was handed: the distance between that string and
the document, 138,064,145,913,312 bytes. Every later anchor was smaller and
dropped, so from that block on the editor's position mapped to its own
y, a few pixels on.

md4c reports the line breaks inside code blocks and paragraphs the same
way, so any element whose first text came from one was exposed too.

## Change

- `textCallback` (`src/markdown.cpp`) takes an element's offset only from
  text that lies inside the source; the next piece of text, from the
  document, sets it.
- The preview sync moved unchanged from `main_d2d.cpp` into
  `syncPreviewToEditor` (`src/editor.cpp`) so tests can run it.

## Automated checks

`edit_preview_scroll_sync` (new, `tests/scroll_sync_tests.cpp`) runs on
`tests/fixtures/scroll-sync-267/docs/scroll-sync.md`: 20 sections with
headings, emoji callouts, tables, C#, JSON and PowerShell blocks, images in
`../assets`, a contents list of links, and YAML blocks indented past their
fence in sections 8 and 17. At the reporter's 1979×1251 and at 1050×900,
with word wrap off and on, it checks that:

- every element's source offset lies inside the document, in order;
- the anchors climb and reach the last tenth of the document;
- with the editor scrolled so each heading is its top line, the preview
  shows that heading at its top, within 80 px;
- wheeling the source down from the top, and on past its end, never moves
  the preview up and takes it to its end;
- the other direction, reported on the issue later: with the reading view
  scrolled to each heading, E opens the editor on that heading's line. It
  maps the reading position through the same anchors, and past the bad one
  opened the editor at the last line (365 lines away for the heading after
  the fixture's first YAML block).

The same suite run on the reporter's document passes. With the old offset
code both fail: headings after the YAML block are off by up to 10,019 px in
the fixture and 21,430 px in the reporter's document.

## CRLF files (follow-up, 2026-10-22)

The contributor of PR #275 found the E check failing on a Windows checkout,
where git turns the fixture's LF into CRLF. That is a product bug: the
viewer reads documents in text mode, so its anchors count a CRLF as one
byte, while `enterEditMode` read the file raw and counted newlines up to the
anchor's offset. Every line above the reading position moved the target up
by one byte, so the editor opened too far up: 22 lines at the end of the
fixture. `toggleTaskOnDisk` already maps these offsets by skipping CRs; the
E mapping now walks the raw content the same way.

The suite now runs every check on an LF copy and a CRLF copy of the document
(each with its `../assets`), whatever the checkout produced. With the old
mapping only the CRLF copy fails, at 22 lines; with the change both pass,
and the reporter's document passes too.

## Limits

- The reporter's document is not committed; the fixture reproduces the
  same block.

## Desktop check

Computer use was not available in this session, so the window was not
operated by hand. The checks above drive the real input handlers, layout
and painting in a hidden window instead. The full suite passed 39 of 40 on
the Release build; the one failure is the known first-run crash of
`editor_context_selection`, which passed on three reruns.

## Long wrapped paragraphs (#389, 2027-01-02)

Written on `237307f`. The full suite passes with it on GitHub's servers, on x64
and on Arm. It has not been tried by hand in the app.

### Problem

A new note with one long paragraph pasted into it: the caret was at the end
of the source and the page showed the start. Turning the wheel over the
source left the page where it was until the source reached its end, then the
page moved, and the first notch back up threw it to the top again.

The page followed the source's top *line*. A paragraph is one line however
many rows it wraps to, so the place in the source stayed at its start. At the
source's end the page may run on (#85), which hid the gap until the wheel
turned back. The page's own scrollbar had the same gap the other way round:
it led the source to the paragraph's start, which took the page there too.

### Change

- `syncPreviewToEditor` starts from the place in the source at the editor's
  top, not from the line: in a line that wraps, as far in as the share of its
  rows above the top (`editorTopByteOffset`).
- `editorFollowPreview` goes the same way back, into the row.
- After the last block the remaining page is spread over the source up to its
  end (`editorSourceBytes`), not up to where its last line starts. With one
  line that was no distance at all.
- Lines of a single row, and the source without word wrap, map as before.
- A page at its top takes the source to its top, as the other way round. See
  the first full run below.

Opening the editor with `E` in the middle of a long paragraph still goes to
the paragraph's start. That is a separate mapping and was not changed.

### Automated checks

`edit_preview_scroll_sync` gains `fixtures/scroll-sync-267/docs/long-paragraph-389.md`:
two long paragraphs, in English and in Chinese, among headings, a list, a
table, a quote and code. At 1400x760 and 1050x600, with word wrap on:

- with the row of a word in the middle of a paragraph at the source's top,
  the page shows that word within 150 px of its own top;
- the wheel takes the page to its end and back to its top without a step the
  wrong way, and the first notch up moves it by less than a window;
- the page stays where its scrollbar puts it, and the source goes along;
- both paragraphs as one line in a new note, the caret at its end: the page is
  by its end, at most one notch on the way down does not move it, and its
  scrollbar holds it within 4 px.

### Results

The runs had the pull requests 380, 381, 382, 385, 386 and 387 merged in.

- [First full run](https://github.com/oipoistar/tinta/actions/runs/53303679802):
  two tests failed, on x64 and on Arm.
  - `split_scrollbars`, "dragged back up, both panes are at their top (650,
    wrap)", twice. A fault of this change: the first block starts after its
    marker, and in a heading that wraps those characters came to a few pixels
    of its rows, so the source stopped just short of its top. Fixed in
    `editorFollowPreview`.
  - `edit_preview_scroll_sync`, "one line of source, more than two windows
    long in both panes (1400x760)". A fault of the test: with the server's
    fonts the pasted paragraph was too short. It is pasted twice now.
- [Second full run](https://github.com/oipoistar/tinta/actions/runs/53305569148):
  99 of 99 tests pass on Windows Server 2022 (x64, SSE2) and on Windows 11 on
  Arm.
- [With the fix taken out](https://github.com/oipoistar/tinta/actions/runs/53307248631)
  31 checks of `edit_preview_scroll_sync` fail. In the pasted paragraph the
  page is at 0 px with the caret at the end, 36 notches (1400x760) and 58
  (1050x600) do not move it, and the first notch up moves it by 2590 and 4110
  px. The check that failed in the first full run passes here.
- The functions of both versions, lifted into a console program with made-up
  rows and heights (no window, no text measured):

| One pasted paragraph, window 760 | Before | After |
| --- | ---: | ---: |
| Page with the caret at the end, of 1572 px | 0 | 1476 |
| Notches down that did not move the page | 22 of 49 | 0 of 24 |
| First notch up moves the page by | 1572 px | 131 px |
| Page scrollbar, off by at most | 1493 px | 0.4 px |

  A document of 150 one-row paragraphs gave the same numbers before and after.

### Not checked

- By hand in the app, at 100% and 150% scaling.

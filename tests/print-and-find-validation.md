# Print controls and Esc in the editor (#355, #356)

Windows x64, MSVC 19.44 Release, 2026-12-12. Baseline 8152c02.
All app launches used portable settings and copies of the documents.

## Reproduction and checks

- [Print preview](fixtures/print-preview-unsaved.md) — the preview
  replaces the entire window contents. Windows still sent label clicks
  to the title bar and Tinta could pass a client click to a hidden tab.
  With Tinta closed, run `python -B tests/validate_print_header.py` from
  the checkout after building Release. It opens Print / PDF from the
  keyboard menu, checks the top, center and bottom of the six buttons
  with WM_NCHITTEST, then posts Esc. All 18 points returned HTCLIENT,
  the upper resize edge remained HTTOP and the original caption targets
  returned on Esc. The baseline returned HTCAPTION at several labels.
- `print_preview_unsaved` draws the header over a document with a tab
  hit rectangle behind the buttons. It checks the hand cursor, each
  paper size, both orientations, the overlap with the menu icon and a
  middle press. It still checks unsaved text, drafts and closing.
- [Find and table focus](fixtures/find-table-focus.md) — `search_input_focus`
  opens Ctrl+F and Ctrl+H separately, searches for “lantern”, clicks
  inside the first match and types. Esc clears the matches, keeps the
  query for F3 and leaves the caret after the edit. More typing goes to
  the document. The next Esc asks about unsaved changes. The test edits
  a private copy because a keystroke after a premature prompt can answer
  it. `tab_find_keys` checks a clean source with a pending first Esc,
  F3 resuming on the next match and Esc in Live after Find lost focus.

## Removing each change

With the tests in place and the original code all three CTest cases
failed. Removing each part separately from the fixed build also failed.

| Part removed | Failure |
| --- | --- |
| Preview hit test in the window | The real window gave parts of the header to the caption again. |
| Preview hover before tabs | A hidden tab took the hover. |
| Preview press before the menu and tabs | Paper and orientation clicks failed to change the preview. |
| Middle-button guard | A middle press reached the hidden tab strip. |
| Esc routing after focus returns to the editor | The bar stayed open and the exit prompt took the next character. |
| Reset of the editor’s first Esc | A clean source kept its pending exit after closing Find. |

## Other checks

- Repeated the editor sequence in the actual app in Source and Live,
  opening Find with F3, typing a query, clicking back into text, typing
  X, Esc, K, Esc and Y. The baseline saved only x. The fixed build
  saved xk at the click in each temporary file. The native harness above
  covers Ctrl+F and Ctrl+H directly. Real window keys were posted.
- In Paper and Midnight, both fixtures produced byte-identical HTML,
  Word document XML and print-page PNGs compared with 8152c02. The
  print fixture produced one page and the search fixture two per theme.
- All 94 local tests passed with `notification_setting`, `copy_file_path`
  and `code_block_layout` excluded to preserve the clipboard.
- Both executables were 5,394,432 bytes. The first 11 shuffled launches
  per case varied by up to 3.4 ms. In a longer repeat of 31 launches per
  case per build the median first frame was 62.88 → 63.16 ms on the
  start page, 62.35 → 62.02 ms for a short note and 71.93 → 71.32 ms
  for the README. The startup tools measured through the first visible
  draw. Layout hashes and run counts matched.

No physical printer, PDF driver, touch device, manual double-click or
multi-monitor DPI change was tested. The real window check covers the
Windows message that decides whether a click reaches the caption.

# Undo after a visit to another tab (#388)

Written on 2027-01-02 on `237307f`. The full suite passes with it on GitHub's
servers, on x64 and on Arm. It has not been tried by hand in the app.

## Problem

Type in a tab, go to another and come back: the unsaved text and the caret
are there, and `Ctrl+Z` does nothing. The same in Live, and after a new tab
or a new note in between.

`parkActiveEditBuffer` (`src/tabs.cpp`) moved the text into the tab and
cleared the undo and redo steps. `restoreEditBuffer` clears them again on the
way back.

## Change

- A tab keeps its undo and redo steps with its parked text (`App::DocTab`),
  and `tabActivate` puts them back. The steps are moved, not copied.
- A step holds positions in the text it was made in, so the steps come back
  only when the restored text is the parked text, character for character.
- A Zotero citation can arrive while the document that asked for it is behind
  another tab. It was put into the parked text without a step, which did not
  matter while the history was thrown away. It is a step of its own now.
  Without it the next `Ctrl+Z` would have cut the wrong characters.
- Discarding a tab's edits, or turning it into the start page, drops its steps.

A closed tab opened again with `Ctrl+Shift+T` still starts with no history,
as before.

## Automated checks

- `tab_find_keys` gains `undoAcrossTabs` on `fixtures/tab-undo-388.md`, a mixed
  document with a table, lists, a task, a quote, code and text in Chinese. In
  Source and in Live, with another tab, a new tab and a new note in between: a
  word at each end, one step back, away and back, `Ctrl+Y` to the second word,
  `Ctrl+Z` to the text as opened and no further. Then two tabs edited at once,
  each undoing its own edit only. Keys go through `tests/keystroke.h`.
- `citation_completion` types a word below the citation's place, lets the
  citation arrive behind another tab, and checks that `Ctrl+Z` takes out the
  citation, then the word, and that `Ctrl+Y` brings both back.

## Results

Both runs had the pull requests 380, 381, 382, 385, 386 and 387 merged in, as
on master afterwards.

- [Full run](https://github.com/oipoistar/tinta/actions/runs/53305569148), all
  99 tests, clipboard tests included: 99 pass on Windows Server 2022 (x64,
  SSE2) and 99 on Windows 11 on Arm.
- [With the fix taken out](https://github.com/oipoistar/tinta/actions/runs/53307248631)
  `tab_find_keys` fails 28 of 153 checks: after every kind of visit, in Source
  and in Live, `Ctrl+Y` and `Ctrl+Z` do nothing. `citation_completion` fails 2
  of 168, the citation and the edit before it.

## Not checked

- By hand in the app.

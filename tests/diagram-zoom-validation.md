# Diagrams in the full-size view (#386)

Pull request 386 by @ziminghua, head `fce3a11` on `237307f`, with corrections
on top written on 2027-01-02. The app was built with them that day and tried
by hand, and the full suite passes on GitHub's servers, see below. The
contributor ran `i18n_tests` and `input_tests` on the original.

## What it does

A click on a rendered Mermaid or PlantUML diagram, or **Zoom** in its hover
row, opens it in the view pictures already had. A Mermaid diagram is drawn
again at three times its size for that. The wheel zooms about the pointer,
`+`, `-`, `0` and the arrow keys work, and a bar at the foot has the same.

## Corrections, from reading the code

- A click on a diagram's text opened the view, and the second click of a
  double click closed it: a word in a diagram could no longer be selected that
  way. Text in a diagram selects as before. Beside it a click opens the view.
- `+`, `-` and `0` went on as characters. With the editor open beside the
  preview they were typed into the document under the view. The Space or Enter
  that closes a picture did the same before this change. The view takes
  every key now.
- A diagram wider or taller than 16,000 px at its own size did not open, and
  one just below took up to 1 GB. It is drawn smaller where a bitmap could not
  hold it or would take more than 160 MB.
- The window was painted again on every move of the mouse over the view. Now
  only a drag, or a change of the button under the pointer, paints it.
- **Zoom** was drawn outside a narrow diagram, where it went away as the
  pointer reached for it. It is left out there. A click opens the diagram.

## Automated checks

`input_shortcuts` has the contributor's `diagramLightboxZoom` (rasterizing,
keys, the bar's buttons), and now checks the first three corrections as well.
`fixtures/diagram-zoom/uml_zoom.md` is a mixed document to try by hand.

Results, with the pull requests 380, 381, 382, 385 and 387 and the fixes for
#388 and #389 merged in:

- [Full run](https://github.com/oipoistar/tinta/actions/runs/53305569148): 99 of
  99 tests pass on Windows Server 2022 (x64, SSE2) and on Windows 11 on Arm.
- [With the corrections taken out](https://github.com/oipoistar/tinta/actions/runs/53307248631)
  five checks fail: a very wide diagram is drawn, a click on a label opens
  nothing, a double click selects the word, keys over the view type nothing,
  nor does the Space that closes it.
- The corrections for repainting and for a narrow diagram have no automated check.

## Tried in the app

A Release build of `237307f` with #381, #386, these corrections and the fixes
for #388 and #389: 0 errors, no warnings in Tinta's own files. Windows 11, 100%
scaling, a window of 1150x900, the fixture with a narrow flowchart added.
Mouse and keys were posted to the window.

- Paper and Midnight: a click beside the text opens the diagram, sharp at 100%,
  156% and 175%, in the colors of the theme.
- A double click on "Rasterize" in the sequence diagram selects the word and
  opens nothing.
- The wheel, `+`, the arrow keys, `0`, `Esc` and the bar's close button work. The
  bar lights the button under the pointer.
- A diagram of two boxes shows no **Zoom**, and a click opens it.
- In Russian the three labels break over two lines. **Image** and **Copy** have
  the same fixed widths on master.

## Not checked

- By hand: 150% scaling, a narrow window, PlantUML, a finger, and a picture
  with the editor open beside the preview.
- Printing and exports are not touched by this change.

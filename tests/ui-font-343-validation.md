# `uiFont=`: the interface in a face of the user's (#343)

Validated on Windows 11 Pro build 26300 with MSVC 19.51, x64 Release, on
2026-12-02.

## What was asked for

A `settings.ini` key for the interface's font, as `cjkFont=` is for a
document's Chinese: with a document face of one's own in a theme, the tabs,
menus and panels stayed in Segoe UI, and the window looked like two
programs.

## What changed

- **`uiFont=`** in `settings.ini` names an installed face for the
  interface's own text: the tab row, the menus, the contents and folder
  panels, Settings, the start page, the theme chooser, the notices, the
  sheets' and Live's own labels, and the picture of a dragged tab. Read at
  start, as `cjkFont=` and `mathFont=` are; a face that is not installed
  leaves Segoe UI, and the name is matched as Windows matches family names.
- The interface had one name for its face in one place
  (`paint::uiFace()`), and ten formats that said Segoe UI themselves
  (`d2d_init.cpp`, `overlays.cpp`, `startpage.cpp`, `tabs.cpp`). All take
  the face now. `applyUiFont` sets it once, before the first format.
- With no `uiFont=` nothing is looked up at start and nothing changes.
- **Chinese, Japanese and Korean interfaces**: letters the face has are
  drawn in it, and the ones it does not have go to the language's own face
  as before (#254). A face that has Chinese draws the interface's Chinese
  itself, which is what the request was after.
- Not in the face, as before: the page (the theme's), code, the find
  field's text (the page's face), and the editor rail's drawn letters (**B**
  in Segoe UI bold, *I* in Georgia italic), which are pictures of letters.
- README names the key beside `cjkFont=` and `mathFont=`.

## Fixture

`fixtures/ui-font-343.md`: the key, steps to try it, a table of what is and
is not in the face, the Chinese interface, a quote and a list.

## Automated checks

**`ui_font_language`** (`ui_font_tests.cpp`, 331 checks, of which the
ones under "settings.ini's uiFont=" are new):

- with no face the interface's face is Segoe UI and eight interface formats
  are in it and draw a label in it;
- with `Georgia` the same eight are in Georgia and draw the label in
  Georgia, the label has another width, and the document's format is not
  in Georgia;
- `georgia` finds the face too;
- under a Chinese interface the face stays; Chinese that Georgia has no
  letters for is drawn in Microsoft YaHei UI and Latin beside it in
  Georgia; with a face that has Chinese (SimSun here) that face draws the
  interface's Chinese;
- a face that is not installed, and no face, leave Segoe UI and the label
  its first width;
- `uiFont=` is read from `settings.ini` beside `cjkFont=`, written back as
  it was, and left out when there is none.

Pictures for looking at: `frames/ui-font-default.png` and
`frames/ui-font-georgia.png` in the test's folder, Settings in both faces.
Looked at: every label of the panel, its title, sections, descriptions and
buttons, is in Georgia in the second.

**Take-outs**: each of six parts taken out in turn fails the test (list at
the end).

## Checked in the built program

- First frame, master against this branch, 11 launches a case: unchanged
  (see `text-layout-memory-340-validation.md`); with no `uiFont=` start
  looks nothing up.
- Not seen in a real window: the desktop session was not being displayed.
  The test draws Settings through the window's own drawing code into a
  picture, and reads which face each format draws with.

## What remains

- **No setting in Settings**: the key is in the file only, as `cjkFont=`
  and `mathFont=` are, and takes a restart.
- **Row heights are Segoe UI's.** A face with taller letters is centred in
  the same rows; a much larger face may touch a row's edges. Not measured
  beyond Georgia.
- **A face that a CSS theme brings with `@font-face`** is not found: the
  name is looked up among installed families.
- The editor rail's letters are not the interface's formats and keep
  their faces.

## Take-outs

With the part taken out, the test fails; with all of them back it passes
(`out/audit/mutate_issues.py`).

- The face named is the interface's
- A face that is not installed leaves Segoe UI
- The tab row and the panels take the face
- The contents panel takes the face
- uiFont= is read
- uiFont= is written back

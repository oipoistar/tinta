# Tinta manual

[Install Tinta](README.md#install) · [Command line](README.md#usage) · [File associations](README.md#file-association) · [Themes](THEMES.md)

| I want to… | Go to |
| --- | --- |
| Find a heading, follow a link or search a folder | [Read and navigate](#read-and-navigate) |
| Write a note, recover a draft or leave feedback | [Edit and review](#edit-and-review) |
| Work with tables, diagrams, citations or a canvas | [Work with documents](#work-with-documents) |
| Send a document to someone else | [Print and export](#print-and-export) |
| Look up a key or change a binding | [Keyboard shortcuts](#keyboard-shortcuts) · [Shortcut profiles](#shortcut-profiles) |
| Change how files open, pick fonts or move settings | [Customization](#customization) |

## Start here

1. **Open a document.** Drop a file onto Tinta or press `Ctrl+O`. The start page also lists recent files and built-in guides.
2. **Jump to a section.** Press `Tab`, type part of a heading and press `Enter`. Use `Ctrl+F` to find a phrase.
3. **Make a change.** Press `E` to edit. Use `Ctrl+/` to switch between Live and Source, then `Ctrl+S` to save.
4. **Read the result.** Press `Esc` twice quickly after saving. For a full-width preview while you work, press `Ctrl+Shift+E` and return with `Esc`.

These keys use the Windows profile. Press `F1` or `?` in the reader to see your current bindings.

## Read and navigate

### Headings and links

Open **Contents** with `Tab`. The active heading follows your reading position.
Type to filter the list, then click a heading or press `Enter` for the first match.
Pin the panel to keep it beside the document. With Contents pinned, shortcuts act on the page.

In Contents, click the arrow beside a heading to hide or show its subheadings.
Use **Collapse all** for a short outline or **Expand all** for the full list.
Each tab remembers its own groups. Filtering looks inside closed groups.
Clear the filter to return to the same outline.

On the page, use the arrow beside a heading to fold its section. Right-click the page to
**Fold all sections**. Folded headings stay in Contents. A link, search result
or jump into a folded section opens it for you.

Hover over a local Markdown link or wiki link to preview it. Plain paths such
as `docs/plan.md` also work. A faded path points to a missing file. Click it
to create the file.

A link you have opened turns a muted shade of the link color, closer to
the text color, so you can see which ones you have already followed. This
covers web pages, files, folders and other notes, wherever a link leads to
the same one. Jumps within the page and links that open nothing stay as they
are. The marks last until you
close Tinta and stay out of printouts and exports.

After following a link in reading view, press the mouse **Back** button or
`Alt+←` to return to the exact place you were reading. This works for a
heading in the same file and for links between files. Use **Forward** or
`Alt+→` to revisit the destination.

Turn on **Settings → Appearance → Source line numbers** to see the
Markdown line where each block, list item and line of code begins. A
paragraph or a line of code that wraps keeps one number. Press `Ctrl+G`
to jump to a source line. The numbers stay out of printouts and exports.

### Folders and tabs

Press `B` to browse files. Click the path at the top to paste a folder path,
then press `Enter`. Use `Ctrl+click` on a file to open it in a new tab.

Press `Ctrl+B` in reading view to see nearby documents. Click a file to
preview it, including any unsaved edits in another tab. Double-click or
`Ctrl+click` to open it. For canvases, or when either document exceeds
128 KiB, open the file directly.

Turn on **Settings → General → Vertical tabs** for a left sidebar in
reading view. Switch between **Tabs** and **Files** at the top. Drag the
divider to resize the sidebar. A solid dot marks unsaved edits and a ring
marks a pinned tab. Editing uses the horizontal strip.

- **Switch tabs.** Roll the wheel anywhere along the tab strip, including the empty space. Drag the empty space to move the window.
- **Organize tabs.** Drag a tab to reorder it. Pull it out for a new window or drop it on another Tinta window. Right-click to pin it or close a group of tabs.
- **Find a file on disk.** Right-click a tab or the document and choose **Copy file path** or **Reveal in Explorer**. The tab menu acts on the tab you clicked. Save an untitled note first.
- **Recover a tab.** Press `Ctrl+Shift+T` to bring back the last closed tab with its position and unsaved text. Repeat to go further back. The tab menu lists recent closures.
- **Keep a reference visible.** The title-bar pushpin keeps the window above other apps. Pinning a tab keeps that file at the start of the tab strip and restores it on launch.

### Search across files

Press `Ctrl+F` and type a phrase. Marks on the scrollbar show where it occurs.
Press `F3` to continue the last search, even after closing the bar.

Select text before pressing `Ctrl+F` or `Ctrl+H` to limit Find and Replace
to that range. Replace keeps the range highlighted. To work on another
passage, select it in the editor while Replace stays open.
Clear **Selection** in the bar to include the whole document.
Replace All changes every match in the chosen range, including spaces in
Markdown headings. If Tinta cannot match a reading selection to a unique
passage in the Markdown, select it in the editor and press `Ctrl+H` again.

For a list of results, press `Ctrl+Shift+F` or click the list button in Find.
The panel groups matches in this document by heading, then shows matches
in other tabs and the current folder. Click a result to open the file at
that line. Choose **File names only** to find a file without searching its
contents. Close the panel to search just the current document again.

### Regular expressions

In Find or Replace, click `.*` or press `Ctrl+R` while typing in either field.
A highlighted button means regex is on. A fresh Find starts in literal mode.
`F3` recalls the last pattern and its mode.

| Find | Replace with | Result |
| --- | --- | --- |
| `ticket-(\d+)` | `issue-$1` | Change `Ticket-17` to `issue-17` |
| `^` | `> ` | Quote each line |
| `[ \t]+$` | Leave empty | Remove trailing spaces and tabs |
| `(\w+), (\w+)` | `$2 $1` | Change `Doe, Jane` to `Jane Doe` |

Search ignores case by default. Start a pattern with `(?-i)` to match case.
`^` and `$` mark line boundaries within the search range. Use `\n` for a
line break or `(?s)` to let a dot span lines. Tinta uses
[RE2 syntax](https://github.com/google/re2/wiki/Syntax). Lookaround,
backreferences in the pattern and the byte matcher `\C` are unsupported.

In a replacement, `$0` inserts the whole match and `$1` through `$9` insert
captured groups. Use `$$` for a dollar sign, `\\` for a backslash, `\n` for
a line break and `\t` for a tab. An invalid pattern or replacement leaves
the text unchanged. One `Ctrl+Z` undoes a regex Replace All.

The reader searches displayed text. Replace works on the current document’s
Markdown source. The results panel can also search other files or their names,
but Replace never writes to those files.

### Mouse and touch

Click the mouse wheel to start scrolling and move the pointer away from
the mark to go faster. Move sideways on wide pages. A key, click or wheel
turn stops scrolling. You can also hold the wheel down and drag.

On a touchscreen, flick to scroll and touch the page to stop it. Pinch to
zoom a document, an open image or a [sheet](docs/sheets.md). In Source,
swipe sideways to read long lines with word wrap off.

Double-tap a word to select it, or hold and slide to select whole words.
Drag either round handle to adjust the selection one character at a time.
Hold a handle near the edge to keep scrolling. Lift after a hold or a
handle drag to see the selection actions. Where available, **…** opens
the full menu.

Tap a text field in Source, Live, Find or Replace to request the Windows
touch keyboard. Use **Exit editing** in the application menu to return
to the reader without a keyboard.

## Edit and review

### Live or Source

Both modes edit the same Markdown and share undo history, which each tab
keeps while you visit another. Choose a mode at the top of the editor
toolbar or press `Ctrl+/`. Tinta remembers your choice.

| Mode | Where you type | What `Ctrl+E` does |
| --- | --- | --- |
| Reading | Press `E` to start editing | Opens the editor |
| Live | On the page, with Markdown visible where you type | Shows the reading view. Press again to resume editing |
| Source | In the Markdown text, beside a synchronized preview | Shows or hides the preview pane |

In Live, `Enter` continues lists and quotes. In a table, `Tab` moves between
cells. In Source, the toolbar can format several selected lines at once,
insert a table or start a diagram. The word count beside **Read** follows
the selection. See [Live editing](docs/live-editor.md) and
[Source highlighting](docs/syntax-highlighting.md#markdown-in-the-source-editor).

### Quick notes and drafts

Press `Ctrl+N` for a new note in this window or `Ctrl+Shift+N` for a separate
window. Start typing, then press `Ctrl+S` to name the file. While the note
is empty, **Open a file** lets you choose an existing document.

Tinta saves drafts of unsaved quick notes and offers to recover them on
the next launch. **Settings → Editor → Close without asking** keeps unsaved
edits as drafts when you close Tinta.

### Feedback and external changes

Select text in the reader and press `A` to attach a note. Tinta saves the
note as an HTML comment **in the Markdown file**. Hover over the marker
beside the scrollbar to preview a note or click to edit it. Use the copy
button above the markers to turn all notes into a task list for a coding agent.

When another program saves the file, the reader updates automatically.
In a clean editor, Tinta keeps your caret in place and lets you undo the
reload with `Ctrl+Z`. If you have unsaved edits, choose **Reload** to take
the file on disk or **Keep mine** to continue editing your version.

To prevent edits while reviewing a file, launch
`tinta.exe --read-only "meeting notes.md"`. Every tab in that window allows
search, copy, print and export. Editing, saving, task changes and annotations
are disabled. This overrides `--edit` and your usual opening mode without
changing file permissions.

## Work with documents

### Emphasis in Chinese, Japanese and Korean

Tinta recognizes asterisks next to Chinese, Japanese and Korean text and
punctuation without extra spaces. For example, `これは**「重要」**です` makes
`「重要」` bold, and `*说明：*正文` italicizes `说明：`.

This works in every interface language. Only the characters beside the
asterisks matter. In the same paragraph, `**Note:**text` and `*[0-9]*report.csv`
keep their literal stars. Underscores follow the usual Markdown rules.

### Tables and diagrams

Hover over a wide table or diagram and choose **Fit** to bring it inside
the reading column. Use the same button to return to its natural size.

| Content | How to use it |
| --- | --- |
| Tables | Write a Markdown table or use HTML for merged cells. Hover and choose **Copy** to paste tab-separated cells into a spreadsheet. |
| Images | Click to open the full-size view. Scroll or press `+` and `-` to zoom, drag or use the arrow keys to pan, press `0` to start over and `Esc` to close. Paste a screenshot into a saved note to store a PNG beside it and insert the link. |
| Code | Add a language name after the opening fence for [syntax highlighting](docs/syntax-highlighting.md). |
| Diagrams | Click beside its text, or hover and choose **Zoom**, to open a diagram full size as you would an image. Use **Image** to copy it as a 2× PNG. HTML exports keep vector diagrams and Word embeds images. |

**Mermaid** works directly in `.mmd` files and fenced `mermaid` blocks.
For example, paste this block into a Markdown file in Source.

````markdown
```mermaid
flowchart LR
    Draft --> Review
    Review -->|Approved| Publish
    Review -->|Changes| Draft
```
````

A flowchart's link can point both ways or end in another mark, and `&`
joins several nodes at once, as in `A & B --> C`.

| Link | Solid | Thick | Dotted |
| --- | --- | --- | --- |
| Arrow | `A --> B` | `A ==> B` | `A -.-> B` |
| Both ways | `A <--> B` | `A <==> B` | `A <-.-> B` |
| Circle, cross | `A --o B`, `A --x B` | `A ==o B`, `A ==x B` | `A -.-o B`, `A -.-x B` |
| No mark | `A --- B` | `A === B` | `A -.- B` |

`A ~~~ B` draws no line and only places B after A.

Tinta draws 22 Mermaid diagram families, including sequence and class
diagrams, flowcharts, Gantt charts and mind maps. If Tinta cannot draw a
diagram, it shows the source.

For **PlantUML**, choose a local `plantuml.exe` or `plantuml.jar` under
**Settings → PlantUML diagrams**. A JAR also needs `java` on your `PATH`.
Open a `.puml` or `.plantuml` file, or put an `@startuml` diagram in a
`plantuml`, `puml` or `pu` fence. If you see source, check the
[PlantUML setup guide](docs/plantuml-support.md).

### Papers and references

- [Math](docs/math-support.md) covers inline `$x^2$` and display `$$x^2$$` equations, matrices and custom macros.
- [Citations, figures and tables](docs/citations.md) explains how to connect a BibTeX or CSL-JSON library. Type `[@` to find a reference and `@fig:` to find a figure.
- [Footnotes](docs/footnotes.md) covers named, repeated and multiline notes.
- [Frontmatter](docs/frontmatter.md) explains how to display properties and maintain created and updated dates.

### Sheets

On the start page choose **New sheet** or press `S`. Save `Roadmap.smd`
to create a `Roadmap` folder beside it. Double-click the canvas to add a
note, drag a side dot to connect two notes, or press `Tab` on a card to
add a child. Each note is a Markdown file you can open on its own.

Try **Sheet tour** on the start page. The [Sheets guide](docs/sheets.md)
covers grouping, lanes, presenting, compiling a document, pasting Mermaid
flowcharts and opening Obsidian `.canvas` files.

## Print and export

Press `Ctrl+P` to preview the printed page or save a PDF. Choose the paper,
orientation, margins and column count. You can also add page numbers and
running heads. The preview offers 12.7, 19.05 and 25.4 mm margins.
For another value, set `printMarginMm` between 5 and 50 in [settings.ini](#settings-files).

Right-click the document and choose **Export as** for a self-contained HTML
page or a Word document. With Pandoc installed, the editor also offers EPUB,
OpenDocument, PowerPoint, RTF and LaTeX. Set the Pandoc path in Settings
if Tinta cannot find it.

### PDF properties

Windows writes the PDF, so the properties a PDF reader lists don't follow the
print settings or the note's YAML. The title is the file's name, without the
folder it is in. Microsoft Print to PDF adds the full name of your Windows
account as the author and the time of the export. It has no setting to leave
them out.

To remove them before you share a PDF, clear them with
[ExifTool](https://exiftool.org/TagNames/PDF.html), then rewrite the file with
[qpdf](https://qpdf.org). After ExifTool alone, the old values can still be
recovered from the file.

```powershell
exiftool -all= report.pdf
qpdf --linearize report.pdf report-clean.pdf
```

## Keyboard shortcuts

[Reading](#reading-and-navigation) · [Search](#find-and-replace) · [Files and tabs](#files-and-tabs) · [Editing](#editing)

The tables use the default **Windows** profile. Single letters act as
commands in the reader and type text in the editor. See
[Shortcut profiles](#shortcut-profiles) to change them.

### Reading and navigation

| Key | Action |
| --- | --- |
| `F1` or `?` | Show help and current shortcuts |
| `B` | Toggle the folder browser |
| `Ctrl+B` | Toggle the current folder's documents in reading mode. Click to preview, double-click or Ctrl-click to open in a tab. An open file switches to its existing tab. |
| `Tab` | Toggle Contents. Type to filter and press `Enter` to jump |
| `↓` / `↑` or `J` / `K` | Scroll down or up |
| `←` / `→` | Scroll sideways when content is wider than the window |
| `Space` or `Page Down` | Move down one page |
| `Page Up` | Move up one page |
| `Home` / `End` | Go to the start or end |
| `Alt+←` / `Alt+→` or mouse back / forward | Return to a previous link position or go forward |
| `Ctrl+G` | Go to a line in the reader or editor |
| `Ctrl+Scroll` | Zoom in or out with the mouse wheel |
| Middle-click or hold the wheel and drag | Start [autoscrolling](#mouse-and-touch) |
| `Ctrl+A` | Select all |
| `Ctrl+C` | Copy the selection, or the whole rendered page if nothing is selected. Numbered lists keep their numbers |
| `A` | Annotate selected text |
| `T` | Choose a theme |
| `S` | Show statistics in the reader. On the start page, create a Sheet |
| `F11` | Toggle full-screen reading |
| `Ctrl+,` | Open Settings from the reader |
| `Esc` | Dismiss a panel or leave full screen. With nothing open, quit if **Exit with Esc** is on |
| `Q` | Quit the reader |

### Find and replace

| Key | Action |
| --- | --- |
| `F` in the reader or `Ctrl+F` | Open Find |
| `Enter` / `Shift+Enter` in Find | Next / previous match |
| `Ctrl+R` in Find or Replace | Toggle regular expressions |
| `F3` / `Shift+F3` | Next / previous match, including when Find is closed |
| `Ctrl+Shift+F` | Search across tabs and the document’s folder |
| `Ctrl+H` in the editor | Open Replace. `Tab` switches fields, `Enter` replaces one match and `Ctrl+Enter` replaces all |
| `Esc` | Close Find or Replace, even after clicking back into the text |

### Files and tabs

| Key | Action |
| --- | --- |
| `Ctrl+O` | Open a file, including from the start page or an empty quick note |
| `N` | Start a new file in the folder browser, or a new note on the start page |
| `Ctrl+N` / `Ctrl+Shift+N` | Create a quick note in this window / a new window |
| `Ctrl+S` | Save edits and name a new note |
| `Ctrl+Shift+S` | Save As and continue under the new name. In the reader this saves a copy |
| `Ctrl+P` | Print or save a PDF |
| `Ctrl+T` | Open the start page in a new tab |
| `Ctrl+Tab` or `Ctrl+PgDn` | Next tab |
| `Ctrl+Shift+Tab` or `Ctrl+PgUp` | Previous tab |
| `Ctrl+F4` or middle-click a tab | Close a tab, including while editing |
| `Ctrl+W` in the reader | Close the current tab |
| `Ctrl+Shift+T` | Reopen the most recently closed tab or group |

### Editing

| Key | Action |
| --- | --- |
| `E`, `:` or `Ctrl+E` | Enter the editor from the reader |
| `Ctrl+/` | Switch between Live and Source |
| `Ctrl+E` | In Source, toggle the preview pane. In Live, switch between editing and reading |
| `Ctrl+Shift+E` | Read unsaved edits at full width. `Esc` returns to the editor |
| `Ctrl+W` | Toggle word wrap in the editor |
| `Ctrl+B` / `Ctrl+I` | Toggle bold / italic |
| `Ctrl+Backspace` / `Ctrl+Delete` | Delete the previous / next word at each caret |
| `Alt+↑` / `Alt+↓` | Move the current line or selected lines |
| Drag / `Ctrl+drag` | Move / copy selected text. Press `Esc` to cancel |
| `Ctrl+Alt+↑` / `Ctrl+Alt+↓` or `Alt+click` | Add a caret above, below or at the click |
| `Ctrl+D` | Select the current word, then add its next occurrence |
| `F5` | Insert the [date and time](#date-and-time) at each caret, also in a table cell or a sheet's card |
| `Esc` | Return to one caret, dismiss an open panel or leave the reading preview |
| `Esc` twice quickly | Return to reading after saving. With unsaved changes, one `Esc` opens the save prompt |

## Customization

Press `Ctrl+,` in the reader to open Settings. You can also edit
[settings.ini](#settings-files) directly. The examples below show individual
settings to change in your existing file.

### Everyday preferences

| To change… | In Settings | In `[Settings]` |
| --- | --- | --- |
| Where Markdown files open | Editor → Open Markdown files in | `openMode=reading`, `live` or `source` |
| Whether files from Explorer share a window | General → Open files in tabs | `openInTabs=1` |
| Whether tabs return on launch | General → Reopen tabs from last time | `reopenTabs=0` keeps only pinned tabs |
| What happens when you close unsaved work | Editor → Close without asking | `closeKeepsDrafts=1` keeps drafts |
| Whether an extra `Esc` quits | General → Exit with Esc | `escapeToExit=0` keeps the reader open |
| Automatic update checks outside the Microsoft Store | General → Check for updates | `checkUpdates=0` turns them off |
| Routine messages | Appearance → Show notifications | `showNotifications=0` mutes confirmations. Update alerts still appear when checks are on |
| YAML above the document | Frontmatter → Hidden, Strip or Table | `frontmatterShown=1` with `frontmatterTable=1` shows all fields in a table |
| How single newlines appear in prose | Appearance → Strict line breaks | `strictLineBreaks=0` shows each newline, including in HTML and Word |
| Whether long code lines wrap | Appearance → Wrap long lines in code blocks | `wrapCode=0` keeps one row per line |
| Whether sections start folded | Appearance → Fold sections | `foldSections=1` and `foldOnOpen=1` |
| What `F5` inserts while editing | Editor → Date and time format | `timestampFormat=yyyy-MM-dd HH:mm`, or [one of your own](#date-and-time) |

Use `browserFocusPath=1` to select the path box as soon as the folder
browser opens. Then `B`, paste and `Enter` take you straight to a folder.
Set `middleClickScroll=0` to disable wheel-button scrolling.

### Date and time

Press `F5` while editing to insert the date and time, as in Notepad.
**Settings → Editor → Date and time format** shows five formats as they
would be written now. For another, set `timestampFormat` under `[Settings]`
in [settings.ini](#settings-files). This one writes
`Wednesday, 30 December 2026 at 15:24`.

```ini
timestampFormat=dddd, d MMMM yyyy 'at' HH:mm
```

| Letters | What they write |
| --- | --- |
| `yyyy`, `yy` | The year, `2026` or `26` |
| `MMMM`, `MMM`, `MM`, `M` | The month, `March`, `Mar`, `03` or `3` |
| `dddd`, `ddd`, `dd`, `d` | The day, `Friday`, `Fri`, `06` or `6` |
| `HH`, `H` or `hh`, `h` | The hour of 24 or of 12. One letter leaves out the leading zero |
| `mm`, `ss`, `tt` | Minutes, seconds, and AM or PM |
| `'text'` | Text of your own |
| `short` or `long` on its own | The short date and time or the long date, as Windows writes them |

Names of days and months follow your region in Windows.

### Shortcut profiles

In **Settings → General → Keyboard shortcuts**, choose **Windows**, **Vim**
or **Custom**. Click the pencil, select an action and press its new key. Help
and the context menu show the active shortcuts.

| Action | Windows | Vim |
| --- | --- | --- |
| Search | `F` | `/` |
| Edit | `E` | `:` |
| Help | `F1` | `?` |

The reader also accepts `:` to edit and `?` for help across profiles.
Shortcuts with `Ctrl` are fixed. The date and time's key works while
editing, so it is a function key. `F10` opens the menu, and `F1` is
Help's until you give Help another key.

To set bindings by hand, close Tinta and set `keyProfile=custom` under
`[Settings]`. Edit the existing `[Keys]` section. This example moves search
to `/` and keeps the remaining Windows bindings.

```ini
[Keys]
search=/
browse=B
toc=Tab
theme=T
stats=S
quit=Q
newfile=N
zen=F11
scrollup=K
scrolldown=J
edit=E
help=F1
annotate=A
timestamp=F5
```

Use one letter, digit or printable ASCII symbol, or use `Tab`, `Space`
or `F1` through `F12`. Restart Tinta to load your changes.

### Appearance and fonts

Press `T` to choose a theme. To make your own, start with the
[theme guide](THEMES.md). See [CSS themes](docs/css-themes.md) for styling
a folder with `tinta.css` and [theme colours](docs/theme-colours.md) for
individual heading and highlight colours.

In `themes.ini`, a theme can give inline code a different colour from
plain fenced code. Add these values to its `[theme]` section.

```ini
code=334455
inlinecode=B00020
```

Without `inlinecode`, inline code inherits `code`. Syntax highlighting
keeps its own colours.

For fonts, use installed family names under `[Settings]` in `settings.ini`.
Tinta reads them at startup and skips any missing faces.

| Setting | What it changes |
| --- | --- |
| `uiFont=Segoe UI` | Tabs, menus, panels, Settings and the start page |
| `cjkFont=Source Han Sans` | Preferred font for Chinese, Japanese and Korean text in documents |
| `mathFont=Latin Modern Math` | Equations |

**Settings → General** lets you choose the interface language or follow
Windows. The choice also applies to notifications and error dialogs.
Additional translations live in `languages.ini`.

### Update notices

The standalone app checks GitHub for a new release at most once a day.
Turn off **Settings → General → Check for updates** to stop automatic checks
and clear the current update notice. Other notifications keep their own
setting. To skip just one release, close its notice with **×**.

Microsoft Store installations leave updates to the Store and omit this switch.

### Settings files

| Setup | Where Tinta keeps settings, themes, languages and drafts |
| --- | --- |
| Default | `%APPDATA%\Tinta\` |
| Portable | Beside `tinta.exe` when that folder contains `settings.ini` |

Use **Settings → General** to locate `settings.ini`, `themes.ini` and
`languages.ini`.

To start with a portable configuration, put `tinta.exe` in a writable
folder and create an empty `settings.ini` beside it before opening Tinta.
To keep existing preferences, copy your settings and supporting files
there with Tinta closed. Tinta writes settings on exit, so close all
windows before editing the file by hand.

[Back to the manual](#tinta-manual) · [Back to the README](README.md)

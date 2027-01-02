# Changelog

## [Unreleased]

### Added

- Preview themes from the title bar and switch between light and dark favorites. By @herbertyeung (#377)
- Press Ctrl+B in reading view to preview nearby files and open them in tabs. Previews include unsaved edits from open tabs. By @herbertyeung (#377)
- Choose vertical tabs in reading view and switch between open tabs and nearby files in one resizable sidebar. Suggested by @m2acgi (#376)
- Click a Mermaid or PlantUML diagram, or press **Zoom** above it, to open it full size. Zoom with the wheel, `+` and `-`, and pan by dragging or with the arrow keys. Pictures have the same controls. By @ziminghua (#386)
- Show Markdown source line numbers beside rendered blocks, list items and lines of code under Settings → Appearance. Suggested by @Nuqear (#374)
- Press `F5` while editing to insert the date and time in Source, Live, a table cell or a sheet's card. Pick the format in Settings → Editor, or write your own in `settings.ini`. Change the key under Settings → General → Keyboard shortcuts. Suggested by @kaze-gif (#378)
- Releases include `tinta_arm64.exe`, a native portable build for Windows on Arm. By @kim-fung (#387)
- Mermaid flowcharts draw links that point both ways (`<-->`, `<==>`, `<-.->`), end in a circle or a cross (`--o`, `--x`) or stay invisible (`~~~`), and join several nodes with `&`. Databases have their cylinder shape. Reported by @vimbackground (#375)
- Links you have opened turn a muted shade of the link color until Tinta closes, so you can see which ones you have already followed. By @sebvannistel (#381)

### Fixed

- In Print / PDF, a code block, a callout or a table row cut by a page break closes at the foot of the page with its border, corners and padding, and opens the next page the same way, where it used to stop open at the cut and start open on the next page. A cut leaves at least two of its rows on either page, so a short block moves to the next page whole. See [the checks](tests/code-block-page-close-validation.md). (#379)
- A single document title now has the contrast of an active tab. Reported by @go4399 (#370)
- Keep the selected range visible in Replace and select another passage without closing the bar. Reported by @a86022 (#373)
- Dragging a scrollbar over a wide table scrolls instead of opening one of its cells. Reported by @moleculemove (#372)
- With the editor open beside the preview, keys pressed over a full-size picture no longer type into the document. (#386)
- Text on Mermaid links stays on its own line, or right beside it in a crowded chart, and no longer covers a node or other text. (#375)
- Printouts and PDFs no longer lose lines or cut them in two where a diagram, table or code block is shrunk to fit the paper, and no blank page follows it. (#375)
- Changing one shortcut in the Windows profile leaves the others alone. Edit moved from `E` to `:` and Help from `F1` to `?`. (#378)
- A PDF's title and the print queue show the file's name without the folder it is in. The manual explains what else Windows writes into a PDF and how to remove it. Reported by @Tom-Furrer (#384)
- Undo and redo still reach edits made before you went to another tab and came back. Reported by @WxyWxy255 (#388)
- The preview follows the source row by row inside a long wrapped paragraph, and no longer jumps back to the paragraph's start. Reported by @a86022 (#389)

## [v4.3.0] - 2026-12-17

Find patterns across your notes and replace text in a selection or the whole document.

### Added
- Click `.*` or press `Ctrl+R` in Find or Replace to use regular expressions. Search the current document, other tabs, a folder or file names. In Replace, use `$1` through `$9` to reuse captured text. One undo restores every change from a regex Replace All.
- Select text before opening Find or Replace to work within that selection. Clear **Selection** to search the whole document. Suggested by @a86022 (#366)

### Changed
- Ordinary searches are faster on long documents. Find still starts in literal mode, and F3 recalls the last search and its mode.
- Building from source now requires Visual Studio 2022 and CMake 3.22 or later. RE2 and Abseil are included in the portable executable.

### Fixed
- Scroll the preview in both directions when the Markdown source fits on screen. Reported by @moleculemove (#369)
- Open files again on older x64 processors without AVX. Reported by @2mrowman (#367)
- Clicking a link no longer starts a text selection when the pointer moves. Reported by @kierenj (#368)

## [v4.2.2] - 2026-12-15

Adjust selections by touch, navigate long documents and read YAML properties in a table.

### Added
- Drag either end of a text selection with a finger, pinch to zoom documents, images and sheets, and move, resize or connect cards by touch. By @SHM-white (#359)
- In reading view, use the mouse Back and Forward buttons or Alt+Left and Alt+Right after following a link within the same document. Suggested by @suhail-enosis ([discussion #338](https://github.com/oipoistar/tinta/discussions/338))
- Turn off **Check for updates** in Settings → General to stop GitHub checks and clear the update notice. Microsoft Store installations keep using Store updates. Suggested by @triplem-adamknight ([discussion #353](https://github.com/oipoistar/tinta/discussions/353)) and @megayu (#364)
- Bold and italic now work next to Chinese, Japanese and Korean text and punctuation without extra spaces, as in `これは**「重要」**です` and `**说明（重要）**正文`. Suggested by @megayu (#360)
- Choose **Table** in Settings → Frontmatter to see all YAML properties with bold keys, wrapping values and multiline text. Suggested by @megayu (#362)
- Collapse heading groups in Contents or expand and collapse the whole outline without folding the page. Suggested by @megayu (#363)

### Fixed
- The mouse wheel switches tabs over empty space in the tab strip. You can still drag the window there. Reported by @megayu (#361)
- The portable executable now appears as **Tinta** in Task Manager. Reported by @megayu (#365)

## [v4.2.1] - 2026-12-13

Large tables open faster, long documents use less memory, and Contents lands on the heading you chose.

### Added
- The [Tinta manual](MANUAL.md) brings together keyboard shortcuts, settings and step-by-step guides to reading, editing and exporting.

### Changed
- Large tables open sooner, and scrolling past repeated text takes less work. On one Windows PC the first frame of a 4,000-row table took 116 ms, down from 160 ms in v4.2.0 (median of 21 launches per build). Large tables and code blocks also use less peak memory while loading. See [measurements and checks](tests/reader-performance-validation.md).
- Opening long logs, lists and quotes uses less memory. In a separate test on the same PC, peak memory for a 9,500-line log fell from 331 to 135 MiB after the reader memory changes (median of three launches per build). Switching to a small note also releases unused space from the previous document. See [reader memory checks](tests/reader-memory-validation.md).

### Fixed
- In Print / PDF, the paper size and orientation buttons now respond across the whole button, including the label. Reported by @Ishmaeel (#355)
- After you click a search match and edit it, Esc closes Find or Replace and leaves you at the edit. Requested by @a86022 (#356)
- Choosing a heading in Contents now lands on that heading after the panel closes and the text rewraps. Reported by @a86022 (#357)
- Nested Mermaid flowcharts keep neighbouring groups apart and leave room for connector labels and group titles. Fit keeps the diagram visible in narrow windows. Dashed links also print correctly on the first print. Reported by @ttttr885 (#358)

## [v4.2.0] - 2026-12-12

Read without accidental edits, find files by name and keep list numbers when you copy.

### Added
- Open a file with `tinta --read-only notes.md` in its own reading window. You can search, copy and print without changing the document, even if files normally open in the editor. Requested by @milnak (#346)
- Turn off **Exit with Esc** in Settings → General to keep reading after an extra Esc. Esc still dismisses panels, and Q still quits. Requested by @sungnix (#348)
- Choose **File names only** in the Ctrl+Shift+F panel to filter open tabs and nearby Markdown files without searching their contents. Requested by @ldfheros (#349)
- Turn off **Strict line breaks** in Settings → Appearance to keep single newlines in the reading view and in HTML and Word exports. Requested by @willtse (#351)

### Fixed
- Copying a numbered list as plain text keeps the numbers shown on the page, even when every item was written with the same number. Reported by @a86022 (#350)
- An HTML character reference is the character it stands for. Only `&lt;` `&gt;` `&amp;` `&quot;` and `&nbsp;` were read: `&emsp;`, `&copy;`, `&mdash;`, `&rarr;` and every number (`&#8195;`, `&#x2003;`) stood in the page as written. All of HTML's names are now read, in Markdown text and in raw HTML alike, so a table of contents can be indented with `&emsp;`. A name HTML does not have, inline code and a fenced block stay as written, and a `~`, `=` or `^` written as a number marks nothing. Reported and fixed by @tferi99 (#352, #354)

### Changed
- The start page and a document that is only text are on screen 8 to 16 ms sooner: the start page in 52 ms where it took 68, the README in 54 where it took 66. Their first frame is drawn without Direct2D, by DirectWrite into a bitmap that is copied to the window, and Direct2D takes over once the graphics driver is ready or at the first key or click. A document with a picture, a diagram or an emoji starts on Direct2D as before and opens as it did, a picture's about 3 ms later. (#345)

## [v4.1.4] - 2026-12-02

Tinta is now even faster.

### Added
- `uiFont=` in `settings.ini` names an installed face for the interface's own text: tabs, menus, the contents and folder panels, Settings and the start page, which are in Segoe UI otherwise. With a document font of your own in a theme, the window can be set in the same face, and a face that has Chinese, Japanese or Korean draws the interface's too. It is read at start, and a face that is not installed is passed over. Suggested by @Maybe12333 (#343)

### Changed
- Tinta is now even faster. From the start of the process to the first frame drawn, median of 11 launches on one machine:

  | Document | v4.1.3 | v4.1.4 | Faster |
  | --- | ---: | ---: | ---: |
  | Start page | 92 ms | 62 ms | 1.5x |
  | Small Markdown file | 96 ms | 59 ms | 1.6x |
  | Tinta's README | 94 ms | 62 ms | 1.5x |
  | 10,000 paragraphs | 253 ms | 104 ms | 2.4x |
  | A table of 4,000 rows | 545 ms | 175 ms | 3.1x |
  | A code block of 10,000 lines | 447 ms | 65 ms | 6.9x |

  Seven system libraries load before the window is up where fourteen did; the others, COM and the image decoder wait until after the first frame or until they are needed. The parser notes what a document holds, so the passes over things it does not have are skipped. A long table or code block is laid out from the part the window shows, and the rest after the first frame. The Release build is compiled with whole-program optimisation, and its rarely run modules for size. Special thanks to Gemini Neon for the amazing optimization work. (#344)
- A long document takes far less memory. The reading view kept every run of text shaped for as long as the document was open, about 19 KB a run: a file of 12,000 short sections held 2 GB. Past some 4,000 runs, the ones far from the window now let that go and take it up again when they are scrolled to or printed: the same file holds 265 MB, and one a tenth its size 90 MB where it held 230. Short documents are as they were, and so is the first frame. Reported by @ZhiShan-zh (#340)
- The + button at the end of the tab strip opens the start page in a new tab, as Ctrl+T does, instead of an empty note in the editor. A recent file can be picked from a new tab, and New document (N) on the start page still starts an untitled note; Ctrl+N starts one too. By @suhailmahmood (#336, #339)

### Fixed
- The HTML export colours code as the page does. A code block was written as plain text under every theme, built-in or your own, though a CSS theme's sheet with its `.token` rules was in the page. Each token is now in a span of its class (`token keyword`, `string`, `comment`, `number`, `function`, `class-name`, `control`) and the page carries the colours Tinta draws them in. A block's text is unchanged. Reported by @fuba82 (#341)

## [v4.1.3] - 2026-11-21

### Added
- Middle-click autoscroll: a click of the mouse wheel on the page or on the editor's text leaves a mark, and the view scrolls towards the pointer, faster the further the pointer is from the mark and not at all while it rests on it. A page wider than its window goes sideways the same way. Any click, any key or the wheel ends it; with the wheel kept down and dragged, it ends where the button is let go. It works in the reading view, on the page beside the editor, in Live and on the source's text; a tab still closes with a middle click and a sheet still pans. `middleClickScroll=0` in `settings.ini` turns it off. Suggested by @fengctm (#331)
- F3 and Shift+F3 go to the next and the previous search match, from the find bar or from the text beside it. With the bar closed, F3 opens it again on the word searched last, at the match after the one it was closed on. A command bound to F3 in a Custom shortcut profile keeps the key. Requested by @stmuecke (#335)
- Ctrl+PgDn and Ctrl+PgUp go to the next and the previous tab, as Ctrl+Tab and Ctrl+Shift+Tab do, from the reading view and from the editor. Requested by @stmuecke (#334)

### Changed
- The theme editor's font list names each family in the interface's language where the font has such a name, as Windows' own font lists do: 微软雅黑 for Microsoft YaHei in a Chinese interface, and likewise in Japanese and Korean. The list is sorted as that language sorts. A theme still keeps the family's English name, and one written by hand may use either. Reported by @evitca (#332)
- Tinta starts faster: the first frame of a small file is drawn in 54 ms where it took 64, and a file with a 10,000-line code block in 224 ms where it took 455. The software renderer is set up beside the window, four system libraries load when they are first needed, and equal pieces of a code block share one layout. (#329)

### Fixed
- In Source, Ctrl+Backspace deleted nothing and typed an invisible character into the text and, with the next save, into the file: the count of characters went up with every press. Ctrl+Backspace and Ctrl+Delete now delete the word before and after the caret, at every caret, and no further than the caret's line. A note on the page had the same fault. Files the key was used in before may still hold those characters. Reported by @Fallgrim (#330)

## [v4.1.2] - 2026-11-19

### Added
- Tables written in HTML are drawn as tables: `<table>`, `<thead>`, `<tbody>`, `<tfoot>`, `<tr>`, `<th>`, `<td>` and `<caption>`, with `rowspan` and `colspan`, rows left without a `</tr>` and `<br>` in a cell. Their tags were dropped, so the cells' text ran together and lay over the paragraph after it. The HTML export keeps the joined cells and Word gets them as merged cells. A cell holds inline content, as a pipe table's does, and such a table is not edited in place. Reported by @suhail-enosis (#325)
- Long lines in code blocks wrap at the block's edge, at a space or inside a word that has none, and keep their colours over the rows. Selecting, copying and searching see one line. A block grew as wide as its longest line and the page scrolled sideways with it. Print and PDF wrap too, where a block with a long line was shrunk whole to fit the paper, and the HTML export's `pre` wraps. Settings > Appearance > Wrap long lines in code blocks turns it off; `settings.ini` keeps it as `wrapCode=`. Reported by @TiegenFang (#324)
- Settings > General > Reopen tabs from last time. Off, a file opened from Explorer opens alone and a launch with no file shows the start page; pinned tabs still come back, and files opened afterwards join the window as tabs as before. `settings.ini` keeps it as `reopenTabs=`, and on is how it was. Requested by @aweib888 (#323)

### Changed
- Typing in Source with word wrap on is about twenty times faster in a long document: 30,000 wrapped lines took 142 ms a key and take 6. Only the lines a key changes are measured again. (#328)
- A document with many centred or right-aligned table cells is laid out faster, 10,000 small tables in 0.8 s where they took 2.3 s. (#328)

### Fixed
- A flowchart subgraph is laid out along its own `direction`: in a `flowchart LR` the steps of a group with `direction TB` ran left to right. As in Mermaid, a subgraph with a node linked to the outside takes its parent's direction. The boxes of neighbouring groups no longer run into each other. Reported by @JiangHe12 (#326)
- In `bash`, `sh`, `zsh` and `python` code blocks `//` and `/*` do not start a comment: a URL, a path, a glob or a floor division coloured the rest of its line as one, and `ls /opt/*` the lines after it. By @sudowardo (#327)
- A code block over a page break printed the row at the break twice, at the foot of its page and again over the top margin of the next. Print, the PDF export and the preview all showed it.
- A printed page is clipped to its text: a code block's card, a table's bands, a quote's bar and a diagram cut by a page break ran on through the margins to the paper's edge. A break no longer leaves a box's top edge or a table band alone on a page.
- In an HTML block, runs of spaces and line breaks read as one space, so a `<div>` or `<p>` written over several lines is one paragraph, and `&lt;`, `&gt;`, `&amp;`, `&quot;`, `&apos;`, `&nbsp;` and numbered references are the characters they name.

## [v4.1.1] - 2026-11-14

### Added
- Settings > Editor > Open Markdown files in: Reading, Live or Source. With Live or Source a Markdown file comes up in the editor however it is opened (Explorer, Ctrl+O, a drop, the folder browser, a link, a session's tabs), at the place it was left at. A tab stays in the view it was left in and `Esc` still returns to the reading view; a find result is read, with its match on the page. Diagrams, text files and sheets open as before. `settings.ini` keeps the choice as `openMode=reading`, `live` or `source`. Requested by @Scawer132 (#322)

### Fixed
- Ctrl+Insert, Shift+Insert and Shift+Delete copy, paste and cut wherever Ctrl+C, Ctrl+V and Ctrl+X do: the source editor, Live, the find and replace fields, table cells, sheets, review notes, the folder browser's path field and the reading view. Shift+Insert pasted nothing outside Live, and Shift+Delete deleted the selection without keeping it. With nothing selected Shift+Delete does nothing now, as Ctrl+X does. Reported by @tferi99 (#320)
- A word typed into the find bar stands on the bar's line whatever font draws it. Chinese in a face set with `cjkFont=`, and Thai, Hindi, Burmese and Javanese, stood low with their feet cut off. Reported by @TiegenFang (#319)
- With the find bar open, a drag on the page selects text in Source, in Live and in the reading view, and the editor keeps its own pointer beside the bar; the drag selected nothing. A click on Live's page gives the keyboard back to the page. Reported by @TiegenFang (#319)
- In Live the find bar stands over the middle of the page; it was a sliver beside the tool rail since 4.0.0.

## [v4.1.0] - 2026-11-11

### Added
- Citations. Name a BibTeX, BibLaTeX, CSL-JSON or CSL YAML library in the front matter, or write the references there, and cite in pandoc's syntax (`[@doe2024, p. 4]`, `@doe2024 says`). Citations and the list of references are set in APA, Chicago, IEEE, Nature or GB/T 7714, or any `.csl` style, note styles as footnotes; a citation shows its reference on hover and goes to it on a click, and a key that is not in the library shows in the warning colour. Figures, tables, equations and sections number themselves and `@fig:id`, `@tbl:id`, `@eq:id` and `@sec:id` refer to them, as pandoc-crossref does. HTML, Word and PDF keep all of it, and pandoc exports get `--citeproc`. See [Citations, figures and tables](docs/citations.md)
- Citing as you write. In the editor, `[@` lists the library's keys by author, year and title, `@fig:` the document's figures, and the tool rail's Cite button opens Zotero's picker through Better BibTeX. A library saved by another program is read again.
- Papers. A front matter in pandoc's variables (`title`, `author`, `abstract`, `keywords`, `classoption: twocolumn`, `papersize`, `fontsize`) prints as a journal sets a manuscript: a title block, two columns, page numbers and running heads, chosen in the print preview too. Word gets Title, Author and Abstract styles and captions numbered with fields it updates.
- CSS themes. A `.css` file in the `themes` folder is a theme: real selectors and cascade, variables, `oklch()`, `color-mix()`, and `light-dark()` for one sheet that follows Windows. Every element takes its own rules, from margins, borders, round corners and justified text to list markers, counters, generated content and fonts loaded with `@font-face`, on screen, on paper and in Word. `--ui-*` variables colour the window and `--mermaid-*` the diagrams, a `tinta.css` styles one folder's documents, and `cssclasses` in the front matter names classes for a page. Saving a sheet restyles the window, its mistakes are reported with their lines, and Ctrl+Alt+click on the page shows which rules style what. Settings > Appearance > Import takes a Typora or Obsidian theme. [THEMES.md](THEMES.md) is the short guide and [CSS themes](docs/css-themes.md) the reference
- Ctrl+Shift+T reopens the tab closed last, with its place, its scroll and any unsaved text, and again for the one before; tabs closed in one sweep come back together. A tab's menu lists the last five closed tabs by name.

### Changed
- The ten built-in themes are one design in ten palettes: headings in Segoe UI Variable Display with a hairline under the first two levels, code blocks with round corners and an edge, inline code on a chip, callouts on a tint, tables with lines across only, quotes in softer ink, and links, code and syntax colours that read at 4.5 to 1 or more. Each is a CSS file inside Tinta, and a sheet of your own can start from one with `@import "Paper"`.
- A theme made in the colour editor from a built-in theme keeps that theme's new design. Themes already in `themes.ini` keep the look they had. Each `themes.ini` theme is also written as a CSS file in the `themes` folder, which follows it until it is edited by hand, and the theme in use is remembered by its name.
- Settings is grouped: each page has two or three groups under small labels, a setting's description is smaller and softer than its name, and Follow Windows theme stands with Themes. A page taller than the window scrolls with the wheel, where its last settings could not be reached (Appearance did not fit a 1080p screen at 150%). In a narrow window the sections go across the top.
- The theme chooser's cards have one size and its columns scroll. With many themes the cards shrank until each name lay over its sample. It opens with the theme in use in sight.
- The menus of the reading view, the tabs and the two editors look alike: one row height, padding, corner and type. The shortcut list (F1) stands in two columns where the window is wide enough. Contents, the folder browser and the search results have slightly taller rows, and no label, footer or badge in the interface is smaller than 11.
- The window has an edge: a hairline in the theme's own colour around it, where a dark window on a dark desktop had none. The same line parts the tab row from the page, the chosen tab has an edge in place of its shadow, a thin line stands between tabs at rest, and tab names, the + and the window's buttons stand on one line; a name used to drop by 2 when its tab was left.
- Letters are smoothed for the monitor the window is on, with that monitor's ClearType settings, and follow the window to another monitor. Tinta used the primary monitor's for every screen.
- A line through struck text runs through the middle of the letters.
- Settings > Appearance > Heading separators also takes away a CSS theme's own line under level 1 and 2 headings.

### Fixed
- After the interface language is changed to Chinese, Japanese or Korean, the editors' menus and the other text made before the change take that language's fonts at once; they kept the old ones until Tinta was started again.

## [v4.0.3] - 2026-11-10

### Added
- Sections fold. In the reading view an arrow beside a heading folds everything under it up to the next heading of its level or above; a right click on it folds or unfolds all. Contents, links and Find open the folds around what they go to. Settings > Appearance > Fold sections turns it off, or opens every document folded. Requested by @Ra0EL (#316)

### Changed
- A click on a link asks before it opens a program, a script, a shortcut, a file on another server than the document's, or another app's own address such as `ms-settings:` or `obsidian://`, and shows the target in full. Web addresses, mail and documents open at once, as before. A name alone is a file beside the document, never a program found along PATH. The same holds in Live and for a sheet's link and file cards. Relative links to PDFs and other documents, and links with letters outside the system's code page, now open.

### Fixed
- The tool rail stays in place while tabs open, close and switch in the editor; it used to slide out and back in, and the tab strip and the page jumped beside it. Reported by @Fallgrim (#317)
- A double- or triple-click above a table with styled or wrapping cells selects the word or line clicked; it took one from another line, or from the table's header. Reported by @shinfd (#318)
- `themes.ini` reads `bold=`, `italic=`, `bolditalic=`, `selection=` and `hr=` with a note after the colour, with spaces around the `=` and in any case, and applies a saved change while Tinta runs. Reported by @Fallgrim (#310)
- Live answers at once in a table, a list or a code block of thousands of lines. Every key laid the whole block out again: a letter typed in a table of 5,000 rows took over four seconds, and takes three milliseconds.
- Scrolling stays smooth in a long document with Find open on a common letter, or with everything selected; every frame measured every match and every selected line of the document.
- Find, the Contents filter, the results panel, `[[wiki links]]` and Live's menus match letters in either case in every alphabet, so `über` finds `Über` and `привет` finds `Привет`; only A to Z did.
- Closing the window while the print preview shows over unsaved edits asks about them. It closed without a word, and took the recovery draft with it. A change on disk, a closed tab and a file opened from outside are asked about under the preview too.
- "Create this file?" from a missing file's link opens a file that is there after all instead of emptying it: one saved since the page was drawn, or one on another server.
- Deleting or changing a review note after an edit was saved changes that note and nothing else; it wrote over whatever stood where the note's comment had been. A note written into a file with Windows line endings keeps them; every line of the file was rewritten with Unix ones.
- In the Source editor, Find's marks and Replace follow the text when it changes with the bar open. A button of the tool rail or a change on disk left them behind, and Replace then changed the wrong words or ended Tinta.
- An equation with accents or brackets nested deep opens at once; thirty `\bar` in a row, or 25 pairs of `\left(` and `\right)`, stopped the window.
- A file with thousands of tags written as closing themselves (`<b/>`) opens; it ended Tinta.
- Sheets: a `.smd` cut short inside its canvas opens read-only instead of being saved over as an empty sheet; Tidy and Compile no longer hang on two groups with the same box; a pasted flowchart's link from a card to itself leaves the other arrows their heads; and a sheet larger than its window no longer redraws itself sixty times a second while it stands still.
- A page with more or larger pictures than the image cache holds keeps them: they were decoded again at every step of a window resize, and pictures from the web were fetched again without end.
- In Live, a paragraph that begins with a code span written with three backticks is a paragraph; everything under it turned into one code block that showed twice and could not be clicked into.

## [v4.0.2] - 2026-11-03

### Added
- Pinned tabs. Pin tab in a tab's menu moves it to the start of the row, after the other pinned tabs, and shrinks it to its name's first letter with no close button. Pinned tabs stay in view while the others scroll, Close all but this, left and right leave them open, and the session keeps them. The title bar's pin is now remembered, so a window left on top opens on top. Requested by @Fallgrim (#312)
- Equation numbers: `\tag` sets an equation's number at the right of its line, or under it when the line is full, and `\eqref` and `\ref` give the number of the equation whose `\label` they name, in the reader and the HTML and Word exports. `\notag` and `\nonumber` are accepted. Requested by @TiegenFang (#314)
- With wrapping off, a scrollbar runs along the foot of the source editor while lines run past it. It can be dragged and its track clicked, and the horizontal wheel pans the lines. Requested by @TiegenFang (#314)
- `mathFont=` in `settings.ini` names an installed face for equations, such as Latin Modern Math, and `cjkFont=` one that comes first for a document's Chinese, Japanese and Korean letters, as when Microsoft YaHei UI's bold looks too heavy. Both are read at start. Requested by @TiegenFang (#314)

### Changed
- Source and Live follow a file another program changes, as the reader does. With nothing unsaved they take the new text, keeping the caret, in one step Ctrl+Z takes back; with unsaved edits, Changed on disk asks to Reload or Keep mine, as Notepad++ does. Save and exit used to write over the other program's text. Requested by @QuamerX (#311)
- Each level of a bullet list has its own bullet, a disc, a circle, then a square, set closer to its text, on the page, in print and in Live. In Live, Tab takes an item one level in, under the item before it, and Shift+Tab undoes it; after a nested list Tab used to take it several levels in. Live's highlight covers the line being typed in instead of the whole list. Requested by @Fallgrim (#315)

### Fixed
- A double-click in Source takes whole words in every script, Turkish, Greek and Cyrillic included, and so do Ctrl+Left/Right, Ctrl+Backspace/Delete and Ctrl+D; only ASCII letters and digits counted as word characters. A drag after a double- or triple-click grows the selection by words or lines, as it does in Live. Reported by @Fallgrim (#313)
- A selection over bold, italic, links and code is one even band: the reader left a dark seam beside each, and Live a brighter strip at each hidden mark. In Live, the lines a growing selection reaches stay as the page shows them instead of showing their Markdown and reflowing under the pointer. Reported by @Fallgrim (#313)
- Two `$$` equations in a row are two equations; the second ran on as source. A `$$` equation inside a paragraph stands on its own line, and Word exports include `$$` equations, which they used to leave out. Reported by @TiegenFang (#314)
- An inline `$` equation closes before a letter, as in pandoc, so `$R=50\,\mu$m，$\gamma$` is two equations; it used to run on to the next `$`. A `$` after a space or before a digit still closes nothing, so prices stay text. Reported by @TiegenFang (#314)
- Equations set signs, brackets and accents as TeX does: a sign after an opening bracket, a relation or a comma is unary, brackets and superscripts keep clear of slanted letters, and accents such as the tilde sit on their letter instead of floating above it. Reported by @TiegenFang (#314)

## [v4.0.1] - 2026-11-02

### Added
- Themes can colour bold and italic text, the selection and horizontal rules. `bold=`, `italic=` and `bolditalic=` in `themes.ini` colour emphasised text on the page, in Live and Source and in the HTML and Word exports, while links and inline code keep their own colours. `selection=` tints the selection in the reading view, Source and Live, and `hr=` colours rules, the footnotes' rule included. Each key is optional, and a theme without them looks as before. See [Theme colours](docs/theme-colours.md). Requested by @Fallgrim (#310)

### Changed
- In Live, Ctrl+E shows the page as the reader draws it, edits not yet saved included, and Ctrl+E there goes back to the caret. In the reader, Ctrl+E opens the editor, as E does. Source keeps Ctrl+E for its preview pane, Ctrl+Shift+E still reads from either editor, and the Read pill and Help list the keys. Requested by @Fallgrim (#308)

### Fixed
- Live's scrollbar lights up under the pointer and can be dragged; pressing it used to move the caret and select text. After switching to Source and back, the wheel and Down no longer pull Live's page back to where it was. Reported by @go4399 (#307)
- Live sometimes missed the switch to a document opened after leaving the editor, and showed that document's text from the caret on as Markdown being typed
- The Microsoft Store logos are drawn from the full-size icon at each display scale. They had been enlarged from a small icon, which left them soft with a white halo, and on displays above 100% Windows enlarged them again. Reported by @Fallgrim (#309)
- Strikethrough and highlight wrap bold, italic, links, code and images, as GitHub's strikethrough does; `~~**bold**~~`, `==*italic*==`, ``~~`code`~~`` and `==[a link](x)==` used to show their `~~` and `==` as text. As on GitHub, a `~~` or `==` with a space just inside it stays text, so `x ~~ y ~~ z` and `a == b == c` are no longer struck or marked, and an escaped `\~`, `\=` or `\^` stays a plain sign. A code chip inside a strikethrough is struck through like the text around it

## [v4.0.0] - 2026-11-01

Two new ways to work, both experimental: Live, a WYSIWYG editor that writes on the page as it reads, and Sheets, an infinite canvas of Markdown notes. Suggestions for improving them are very welcome.

### Added
- Live, a WYSIWYG editor (experimental): the page as the reading view lays it out, with the Markdown showing only in the blocks being typed in. It edits the same text as Source, byte for byte and with the same undo; the pill on the edit rail or Ctrl+/ switches between them, and the choice is remembered. Typing continues lists, tasks, quotes and tables, a slash menu makes every block Tinta draws, a format bar sits over selected words, a right-click menu offers what is under the pointer, and a held finger selects words. See [Live](docs/live-editor.md)
- Sheets, an infinite canvas of notes (experimental): a `.smd` file whose cards are Markdown notes in the sheet's folder, joined by arrows and gathered in groups. Semantic zoom, keyboard mind mapping, a folder watched for new, renamed and missing notes, ghost lines for the links in the notes, lanes that write front matter, compiling into one document, presenting and tidying along the arrows, Mermaid flowcharts in and out, find and spotlight. Cards are typed in with Live's engine, and Obsidian `.canvas` files open as sheets. New sheet is on the start page (S) and on a new tab's empty page, and the start page's Learn has a Sheet tour. See [Sheets](docs/sheets.md)
- Markdown in colour in the source editor: the marks go faint, headings take the heading colour, the marks that start a block the accent, links, code and maths their own colours, and fenced code and the properties their language's colours. Settings, Editor turns it off. Requested by @derek-price (#268)
- A numbered list button on the edit rail, under the bullets: the numbers count on across a selection or several carets, at each level of a nested list, and a second press takes them off. Requested by @nokia5118 (#304)
- **Exit editing** in the application menu while editing, through the same exit as Esc, in all eight languages. Contributed by @SHM-white (#300)
- Touch: a finger held in the split preview selects the rendered text and opens Copy and Select all where it lifts, and Help scrolls and flings under a finger, a tap beside it closing it. Contributed by @SHM-white (#301, #302)

### Changed
- The start page's Learn column starts level with the top of the page

### Fixed
- The edit rail's bullet, task and quote buttons act on every line a selection takes in, adding the mark where it is missing or taking it off them all, in one Ctrl+Z; they marked only the line holding the caret. A list mark now gives way to another: the bullet button on a task left `[ ] task`, and the task button on a bullet made `- [ ] - item`. Reported by @nokia5118 (#306)
- Lines pasted on a list item become items of that list as Enter makes them, numbers counting on and task boxes empty, and lines pasted in a quote are quoted; only the first line took the mark. Ctrl+Shift+V still pastes the text as it is. Reported by @nokia5118 (#305)
- Touch: a finger held in the source editor selects the word and grows the selection by whole words, keeping the editor's menu on the selection. Touches on the editor's menu over the preview, the stacked Replace buttons and a panel's resize edge reach them instead of panning. A finger that catches a flicked page only stops it, and a pan, a second finger, losing focus or a change of tab, file or mode starts touch over. Contributed by @SHM-white (#295, #296, #297, #298)
- A link to a heading in the split preview moves the source pane too, so the next frame no longer pulls the preview back. Contributed by @SHM-white (#299)
- A table's Fit and Copy TSV buttons take a press before the cell under them, and draw above a cell being edited. Contributed by @SHM-white (#303)
- Ctrl+K makes a link in Source, as the edit rail's tooltip says

## [v3.9.6] - 2026-10-31

### Security
- Images, wiki links and file references on another computer's share (`\\server\share\...`, however the path is written) open only in a document from that same server, since opening the share signs in to it with your Windows credentials. Anywhere else an image shows the note "network path not opened" in the viewer, in print and in the HTML and Word exports. Files on this computer and on a share mapped to a drive letter open as before

### Fixed
- Tables, code blocks, quotes and other blocks inside list items render where they are written, with their own layout; a table in a list showed its cells as run-together text, and the item's text came out of order. A heading that starts a list item lines up with its number, bullet or checkbox and stays with it at a page break, and raw HTML list items without a closing `</li>` stay separate items. Contributed by @shinfd (#292)
- Local images whose path holds percent escapes, such as `folder%20with%20space/image.png`, show in the viewer and in the HTML and Word exports instead of a placeholder. Reported and contributed by @tferi99 (#293, #294)
- Documents in different folders that show an image of the same name, such as `shot.png`, each show their own; the second showed the first one's image while it stayed cached
- Lists, quotes and emphasis nested a thousand or more levels deep no longer crash Tinta when it shows, prints, exports or copies them. Lists now nest up to 50 levels and quotes up to 100, and anything deeper goes on at the deepest level with all its text
- A file that starts with a UTF-8 byte order mark, which Windows PowerShell 5.1 and Visual Studio write, reads its first line properly: a heading there showed as the literal `# Title`, a table, list or code fence there was misread, and front matter left an empty line under the properties. Editing and saving keep the mark
- Text written directly inside a raw HTML `<blockquote>`, without a `<p>` around it, shows in the quote; it was missing from the page, print and copies. The Word export keeps it as one quote paragraph with its bold, links and line breaks, and an `<a id>` right inside such a quote works as a link target

## [v3.9.5] - 2026-10-29

### Added
- Selected text in the editor can be dragged to another place to move it, or with Ctrl held as you let go, to leave a copy there. A caret shows where it will land, the editor scrolls when you drag past its top or bottom edge, one Ctrl+Z undoes it, and the text stays selected. A plain click on a selection still places the caret, and Esc cancels a drag. Requested by @nokia5118 (#289)
- Copying from the viewer pastes lists as lists in Outlook and Word: bullet and numbered lists keep their nesting and start numbers, task items paste with their checkboxes, and each list keeps one empty line above and below it. Contributed by @sebvannistel (#290)

### Fixed
- A theme font that isn't installed gives way to one that is: Midnight and Arctic use Cascadia Code, which Windows 10 doesn't have. The editor and code blocks fell back to a font that isn't monospaced and that shows √ as Ã, ∞ as ° and ≠ not at all; code now takes Cascadia Mono or Consolas, and maths signs never come from the emoji font. Reported by @a86022 (#264)
- The editor's scrollbar stays below the tab bar instead of sliding under it, and beside the editor the preview no longer jumps ahead while the editor's top lines are front matter or a first heading; it moves down from the top of the page. Reported by @go4399 (#291)

## [v3.9.4] - 2026-10-28

### Added
- Touch: drag a finger to scroll the document, the editor and the side panels, and flick to keep it moving. A tap clicks, and pressing and holding selects a word, sliding to extend the selection; lifting the finger opens the context menu. Requested by @SHM-white (#286)
- Copying from the viewer keeps bold, italics and web links for rich paste targets such as Outlook, Word and web mail, and each line pastes as its own paragraph. In Outlook and Word the text takes Outlook's compose font. Contributed by @sebvannistel (#285)
- Front-matter dates, relative times and counts read in the interface language: a calendar date in the language's own short form (3. Jan 2026, 3 janv. 2026, 2026年1月3日), in your regional format when that is in the same language, and "3 days ago" or "5 items" with the plural the number takes. The start page's dates for recent files follow the language too

### Fixed
- Dragging the document's scrollbar follows the pointer along the whole track instead of being offset by the title bar, and the scrollbars of the Contents panel, the file browser and the search results can be dragged. Reported by @SHM-white (#287)
- Opening the theme editor shows the theme's font in the font list instead of the top of the list. Reported by @go4399 (#284)
- "Keep deleted files in memory" and its hint read in every language. Contributed by @go4399 (#283)
- Every interface string has its Chinese, Japanese, Korean, German, French and Italian text. In Korean the search counter shows the current match before the total, and the French "Non" in the frontmatter settings is no longer cut off
- Copy and Cut wait a moment when another program, such as Remote Desktop or clipboard history, holds the clipboard. If it stays busy, Tinta says "Clipboard busy — nothing copied" instead of "Copied!", and Cut keeps the text
- Nested Obsidian and Typora spans render, as in `~~struck x^2^~~`, `==marked H~2~O==` and `x^a~i~^`; their inner `^`, `~` and `==` showed as text before
- A highlight that holds a superscript, a subscript, struck words, a link or an equation is one even band, without darker strips or pale gaps where its pieces meet

## [v3.9.3] - 2026-10-26

### Fixed
- Ctrl+G's go-to-line prompt takes the line number again: in 3.9.2 nothing could be typed into it, and clicking it closed it. Reported by @derek-price (#282)
- Mermaid state diagrams draw composite states, `state Name { … }`, nested and with concurrent regions split by `--`; such a diagram showed its source before
- In Mermaid state, class and ER diagrams, edges no longer run through other boxes, and edge labels and notes no longer cover them, in every direction
- Mermaid C4 relationship labels sit clear of the boxes and of each other instead of covering the boxes' text
- Mermaid flowcharts draw the asymmetric `id>text]` shape and read longer links such as `--->`, `===>` and `-..->`; both drew wrong nodes before

## [v3.9.2] - 2026-10-26

### Added
- Ctrl+G goes to a line: type its number in the prompt at the top of the editor or the reading view and press Enter. The editor puts the caret at the start of the line; the reading view scrolls to where it is drawn. Requested by @derek-price (#276)
- The interface is available in Russian, chosen automatically on Russian Windows or in Settings → General → Language. Contributed by @NorthMause (#274)
- Keep deleted files in memory (Settings → General, off by default) keeps a deleted file's last content readable and editable in its tab until the tab or Tinta closes; saving it asks for a place with Save As. Contributed by @NorthMause (#275)
- Settings → Appearance → Show notifications turns off the messages that go away on their own: copy confirmations, "Saved", status messages and the edit-mode hints. Warnings, errors and messages that need an answer still show. Requested by @megayu (#273)
- The mouse wheel over the tab strip switches to the previous or next tab, wrapping at both ends; Ctrl+wheel still zooms. Requested by @megayu (#272)
- `inlinecodebackground=` in `themes.ini` sets the box behind inline code: `none` drops it, a colour gives it its own. Code blocks keep `codebackground`, and the HTML and Word exports and printing follow it. Requested by @Knewhenry (#278)

### Fixed
- Mermaid flowchart labels in double quotes can run over several lines; such a diagram showed its source before. Quotes around edge text no longer show in the label, and a long one-word edge label stays on one line. Reported by @derek-price (#281)
- Beside the preview, the editor's scrollbar shows the arrow pointer, and the preview's scrollbar can be dragged, moving both panes. Reported by @a86022 (#280)
- A document left for a new note, the start page or an untitled tab, or reopened after its last tab closed, comes back where it was read instead of at an older place. Reported by @aweib888 (#279)
- A single `~` between digits or Chinese, Japanese or Korean characters, as in `50~100mm`, reads as a range instead of starting a subscript. Reported by @aweib888 (#277)
- In files with Windows (CRLF) line endings, E opens the editor at the reading position instead of above it. Reported by @derek-price (#267)
- Opening Help no longer centres the text of the contents panel, the search results and the tab card. Reported by @megayu (#270)
- The first and last tabs show the active tab's halo on both sides. Reported by @megayu (#271)

## [v3.9.0] - 2026-10-21

### Fixed
- Mermaid diagrams that open with YAML front matter (`title`, `config`) render instead of showing their source, for every diagram type, including the first example of Mermaid's ER documentation. Reported by @tigerhawkvok (#261)
- In edit mode the preview keeps following the editor to the end of long documents; a code block whose first line was indented stopped it partway down. Reported by @derek-price (#267)
- With word wrap on, zooming the editor with Ctrl+wheel no longer draws long lines over the lines below them. Reported by @a86022 (#266)
- Fonts saved in the theme editor apply to the open document at once, including a change to the heading font alone. Reported by @go4399 (#265)
- A code block's copy button no longer adds a line break after the last line. Reported by @dmacasek (#269)

## [v3.8.1] - 2026-10-16

### Added
- PlantUML diagrams: `plantuml` fences (also `puml` and `pu`) and standalone `.puml` and `.plantuml` files render through a PlantUML you already have, a `plantuml.exe` or a `plantuml.jar` run with Java, chosen in Settings → Editor. Diagrams follow the theme in the preview, print and the HTML and Word exports. PlantUML always runs in its sandbox, so a diagram cannot read files or reach the network. Contributed by @ArcSalazar (#248)
- HTML `<sub>`, `<sup>` and `<ins>`, plus `<u>`, `<del>`, `<s>` and `<mark>`, render in paragraphs, headings, lists, tables, quotes and HTML blocks, and stay in the HTML and Word exports; `~~` and `==` pair across them. Suggested by @Ragos81 (#263)
- The theme editor chooses the text, heading and code fonts with a Text / Headings / Code switch above its font list, and `themes.ini` always lists `headingfont=`. Requested by @go4399 (#256)

### Fixed
- Inline code sits on the baseline of the text beside it with any body and code font, including Chinese text, tables and headings. Reported by @go4399 and @tigerhawkvok (#259, #262)
- Bold and italic words in a heading keep the heading's size, and superscripts and subscripts in a heading scale with it (#259, #263)
- With word wrap on, stepping through the editor's search matches keeps the current match on screen. Reported by @derek-price (#260)
- Word export sets Chinese text in the theme's font in Chinese Word too, instead of DengXian. Reported by @go4399 (#256)
- HTML blocks keep the space beside inline tags such as `<b>` and `<a>` instead of joining the words (#263)

## [v3.8.0] - 2026-10-10

### Added
- A search results panel: Ctrl+Shift+F, or the new list button at the end of the search bar, lists every match beside the page with a snippet, grouped under its heading, followed by the matches in the other open tabs and in the document's folder, by line. A click jumps to a match, or opens another file in its own tab at that match; two checkboxes choose the tabs and the folder. Suggested by @Lex987 (#246)
- Resting the pointer on a tab shows its full name, its folder and what its dot means, so two README.md tabs can be told apart. Suggested by @Lex987 (#246)
- The print preview chooses the page margins, 12.7, 19.05 or 25.4 mm (in inches where Windows measures in inches), and remembers the choice (#257)

### Changed
- The edit-mode preview is docked beside the editor like the side panels, below a tab strip that spans the window, instead of floating over it. The Esc hint and the Read button's introduction show in the first three edit sessions only and fade in place. Reported by @whiskyrye (#245)
- Sibling files matching a search appear in the results panel rather than in a box over the page, and open in their own tab instead of replacing the open document (#246)
- The search bar centers over the page between side panels (#246)

### Fixed
- Interface text uses the interface language's font, so a Chinese, Japanese or Korean interface no longer mixes fonts from other languages. Reported by @go4399 (#254)
- Links to raw HTML anchors such as `<a id="a1"></a>` jump to them, and the tags no longer show as text. Reported by @derek-price (#255)
- Word export names the font the screen uses for Chinese text, also for code and the theme's heading font. Reported by @go4399 (#256)
- Printing and PDF use the full width between the page margins whatever the reading width, and every code block lines up with the text. Reported by @go4399 (#257)
- Printing and PDF keep a custom theme's fonts on the white page. Reported by @go4399 (#258)
- Double-clicking a word in a table cell selects only that word, and a copied row pastes into a spreadsheet as separate columns. Spotted by @Lex987 (#246)
- An open search follows tab switches and file reloads instead of keeping the previous document's matches (#246)

## [v3.7.5] - 2026-10-08

### Added
- The editor moves the current or selected lines with Alt+↑/↓, and a quote, bracket or `* ~ ^ = :` typed over a selection wraps it. Several carets (Alt+Click, Ctrl+Alt+↑/↓, Ctrl+D) type, delete and move together, for example to line up a table; each step is one undo. Suggested by @Ra0EL (#251)
- A word and character count beside the editor's Read button, for the document or the selection. It counts the visible text, without Markdown syntax, link addresses, front matter, code blocks or math, and each Chinese or Japanese character is one word. Requested by @a86022 (#240)
- Settings → Editor → Close without asking: closing Tinta keeps unsaved edits as drafts for the next launch instead of showing the save dialog, and a restored draft takes over its file's session tab. Suggested by @Ra0EL (#252)

### Fixed
- A click beside a zoomed image closes it for good instead of re-opening the inline image underneath. Reported by @hoinzzz (#249)
- The editor keeps the line being typed, and the end of a long note, above the Read · Ctrl+Shift+E button; the reading view does the same for Edit · Esc when zoomed out. Reported by @a86022 and @Ra0EL (#250)
- A running Tinta no longer locks the folder it was opened from, so it can be deleted or renamed; file dialogs no longer leave it in the folder they picked. Reported by @a86022 (#253)
- Q and Esc in the reader close through the regular close path, so unsaved tabs ask first and the session is saved (#252)
- Ctrl+B and Ctrl+I undo in one step (#251)

## [v3.7.4] - 2026-09-22

### Fixed
- Esc leaves edit mode again as it did before 3.7.3: press it twice when there are no unsaved changes, and unsaved changes open the save dialog. Reported by @Fromville (#242, #243)
- The Read button and Ctrl+Shift+E still preview unsaved edits at full width, and Esc there returns to the editor. The Read button now names its Ctrl+Shift+E shortcut (#242, #243)
- The full-width preview keeps the tab strip, the normal window buttons, a draggable title bar and a page that starts below the strip; tabs no longer lose part of their click area to the app icon (#242, #243)

## [v3.7.3] - 2026-09-20

### Added
- The Read button and Ctrl+Shift+E preview unsaved edits at full width; returning to the editor preserves text, cursor position and undo history. Requested by @a86022 (#236)
- Local PDF links open in the registered PDF viewer, including relative paths and Unicode filenames, with feedback for missing files or failed launches. Reported and contributed by @msaitov (#237)

### Fixed
- AltGr and Ctrl+Alt text input no longer trigger Ctrl shortcuts; unintended Ctrl+Shift combinations are ignored while explicit shortcuts keep working. Reported by @Fromville (#235)
- Rendered table cells support accurate mouse caret placement, selection, copy, cut and paste, including empty cells, with cell undo and Unicode-aware deletion. Wrapped text and escaped pipes retain correct editing positions. Reported by @a86022 (#236)
- Table regression fixtures handle Windows line endings consistently (#236)
- Long inline code wraps inside table cells without overlapping neighboring columns, including wide tables with CJK content; cell heights grow with their contents. Reported by @haydenren (#239)
- Clicking the top-left icon opens its menu on release, while dragging it moves the window. Crowded tab bars reserve space for window dragging and keep the active tab visible through the overflow control. Suggested by @ILCNa (#238)
- Single-tab context-menu targets remain accessible in narrow windows at high DPI (#238)

## [v3.7.2] - 2026-09-15

### Added
- Links such as `file.md#heading` open the target Markdown document and jump to its heading, including when the document is already open in a tab. Suggested by @vkstudio2015 (#225, #229)

### Fixed
- Find and Replace fields support cursor movement, text selection and clipboard shortcuts, with the blinking caret in the active field. Reported by @a86022 (#223, #227)
- Clicking the source editor after editing a table transfers keyboard focus, so subsequent typing goes where clicked. Reported by @a86022 (#223, #227)
- Cursor movement and Shift+Arrow selection continue through wrapped lines without getting stuck at wrap boundaries. Reported by @a86022 (#224, #228)
- Right-clicking selected text preserves the selection and keeps Copy and Cut available, including after double-click selection and across wrapped lines. Reported by @a86022 (#230, #231)

### Changed
- Remove a shadowed local variable from the context-menu regression tests (#230)
- Refresh the documented portable executable size to about 2.5 MB

## [v3.7.1] - 2026-09-12

### Fixed
- Large images no longer crash the viewer when cache eviction releases another image used by the document, a table, or the lightbox. Reported by @glance02 (#220, #221)
- Local and downloaded raster images share bounded decoding, respect device size limits, and use alt-text placeholders for invalid or excessive inputs. Display size and aspect ratio are preserved; HTML and DOCX exports retain original image bytes (#220, #221)
- Image cache memory accounting uses allocated pixels, including for high-DPI images (#220, #221)

### Changed
- Remove unused variables and parameters, rename shadowed locals, and make narrowing conversions explicit without suppressing compiler warnings (#221)
- Refresh the documented portable executable size to about 2.4 MB (#219)

## [v3.7.0] - 2026-09-11

### Added
- Configurable frontmatter properties with ordering, visibility, left/right placement, labels, type-specific formats, list limits and a live preview. Showing `created` or `updated` enables date maintenance on explicit editor saves; missing fields are added only to existing frontmatter. Suggested by @Ra0EL (#208, #217)
- Native Markdown footnotes with repeated references, rich bodies and text return links; HTML navigation and real DOCX footnotes. Suggested by @Ra0EL (#208, #216)
- Optional H1-H6 heading colors and independent highlight background/text colors in custom themes and exports. Suggested by @Ra0EL (#208, #215)
- Native syntax highlighting for SQL, PowerShell, Java, PHP, HTML, XML, CSS, YAML and Markdown, including common aliases and multiline syntax. Suggested by @hochun836 (#207, #214)
- Contents includes H1-H6; Contents and the file browser have independently resizable, remembered widths. Reported by @125Q (#210, #213)

### Changed
- Side panels use a quieter divider and active-heading marker; slim document scrollbars fade smoothly (#210, #213)
- Settings closes on an outside click and has a top-right close button (#209)
- Transferred tabs insert at the drop position; dragging about 50 logical pixels away from the tab bar can detach a tab into its own window (#211)
- Built-in Learn examples open as editable, unsaved copies with shortcuts matching the selected keymap. Reported by @Ra0EL (#206, #212)

### Fixed
- Superscripts and subscripts keep the correct small font and baseline across startup, theme, zoom and DPI changes. Reported by @Ra0EL (#206, #212)
- Captured scrollbar drags continue when the pointer moves across side panels or window edges (#210, #213)
- Closing Save As from a Learn example cannot insert the triggering shortcut character (#206, #212)
- Mixed DOCX exports use schema-valid run-property ordering and table grids (#208, #217)

## [v3.6.7] - 2026-09-09

### Added
- Click the top-left icon to open New, Open, Save, Save As, Print, Export, Theme, Settings and Help in reading or editing mode; F10 opens the same keyboard-accessible menu. Suggested by @ILCNa (#194, #198)
- Copy file path beside Reveal in Explorer in the document context menu, using the full path with spaces and Unicode characters. Suggested by @Orcomp (#203, #204)
- Custom themes can set `inlinecode` independently from fenced code text, with fallback to `code` for existing themes; the setting works in previews and HTML/DOCX exports. Suggested by @hochun836 (#197, #201)

### Changed
- Refresh the documented executable size to about 2.3 MB (#193)

### Fixed
- E and F1 route through key handling so Edit and Help work across keyboard layouts without inserting the triggering character into the editor. Reported by @Fromville (#195, #199)
- Fenced code blocks no longer reserve a phantom trailing row; intentional blank lines remain visible. Reported by @hochun836 (#196, #200)
- Blockquote bars end at the content instead of extending through its trailing paragraph margin, while preserving spacing before following content (#202)
- Right-clicking a single document's filename opens the tab menu while left-dragging still moves the window; active tabs copy their current path after Save As, inactive tabs copy their own path, and long paths are not truncated (#203, #204)

## [v3.5.6] - 2026-09-08

### Added
- Native math matrices (`matrix`, `pmatrix`, `bmatrix`, `Bmatrix`, `vmatrix`, `Vmatrix`, `smallmatrix`), cases, aligned equations, gathered equations and arrays; nested cells, column alignment, array rules and long arrows (#190, #191)
- Indexed roots, binomial coefficients, continued fractions, stacked annotations, labelled arrows, more accents and symbols, mathematical alphabets, explicit delimiter sizes and spacing, and equation-local macros (#190, #191)
- A [math compatibility guide](docs/math-support.md) and regression coverage for parsing, native drawing, SVG output and malformed input (#190, #191)

### Fixed
- Math text retains spaces; display/text fraction sizes, operator limits, negative spacing and grouped mathematical alphabets now have their intended behavior (#190, #191)
- Tall delimiters grow with their contents, and paragraphs containing tall inline equations reserve enough vertical space to avoid overlapping adjacent lines (#190, #191)
- Math uses installed Cambria Math when available, falling back to the theme font. SVG exports retain the chosen font family; no font data is bundled (#190, #191)
- Inline math preserves highlight and strikethrough spans, link colors and clickable link areas, including in mixed Markdown documents and HTML exports (#190, #191)

## [v3.5.5] - 2026-08-29

The follow-up release: everything reported in the first day of 3.5.0, fixed - and Excel ranges paste as tables.

### Added
- Paste a range copied from Excel (or any tab-separated text with two or more rows) in edit mode and it becomes a markdown table with the first row as the header; Ctrl+Shift+V pastes the raw text (#181, #183)
- Ctrl+F4 closes the current tab in both viewer and edit mode, where Ctrl+W keeps its word-wrap meaning (#181, #184)

### Fixed
- Long wrapped paragraphs in the editor no longer leave a blank band before the next line: wrapped rows sit on the same grid the editor scrolls by, which also makes clicks and arrow keys inside them exact (#181, #182)
- Entering edit mode, opening help, and annotating work through pinned side panels (#185, #186)
- The right-click menu opens beside an open side panel: a pinned panel stays, an unpinned one is dismissed first (#185, #188)
- Presentational `<font style="...">` wrappers exported by office and AI tools are ignored while their content remains visible, so such tables render with clean text and correct column widths - contributed by @wxh-777 (#187)
- Table layout measurements no longer leave a ghost image at the document origin, and images in centered or right-aligned cells size and move with the cell content - contributed by @wxh-777 (#187)

## [v3.5.0] - 2026-08-28

The table editor release: edit tables by clicking them in the rendered view, pin the side panels, floating outline and browser cards, and one calm chip system for every notification.

### Added
- In-place table editing: in edit mode, click any table cell in the rendered page to type into it - Tab and Shift+Tab move between cells, Enter commits, Esc cancels, Tab past the last cell starts a new row, and + buttons under and beside the table add rows and columns; every change lands in the Markdown source as a single undo step (#148, #178)
- Pinned side panels: pin the table of contents or the file browser and it stays open beside the document while keys and clicks pass through to the page; pinned panels come back on the next launch, and both can be open at once with the document reflowing between them (#156, #171, #173, #175)
- One signal system: every notification is a uniform chip in the bottom right - passive ones drain away, actionable ones wait to be answered, hovering holds them, and missed ones collect in a bell tray; save results, update offers, draft recovery, and the exit/create prompts all share the same anatomy (#165, #167, #177)
- The table of contents is a floating card with type-scaled entries and a scroll thread tracking your position; the file browser card gains a clickable breadcrumb path, cleaner icons, and folder/file counts (#168, #169)
- Custom themes can set a heading font separately from the body font via headingfont= in themes.ini; themes derived in the theme editor keep their base theme's heading face (#155, #170)
- File references to any known text format get the full link treatment (.xml added), and non-Markdown targets open in their registered application (#162, #163)

### Fixed
- Store installs: the Settings buttons that open the configuration .ini files now resolve the virtualized AppData path so the editor finds the real file - contributed by @brianhassel-gh (#166)
- Pressing A to create an annotation no longer leaks the keystroke into the note box (#161, #164)
- Plain-text link peeks render frameless instead of as a code block, and cancelling the create-reference dialog no longer leaves a stuck selection (#163)
- Heading jumps from the table of contents land clear of the tab strip (#176)
- Clicking a TOC section no longer latches the scrollbar to the mouse (#172)
- The clicked heading stays highlighted in the TOC even when the whole document fits on screen (#174)

## [v3.4.0] - 2026-08-28

The feedback release: every change came from a user report - one document per window fixed, portable mode, two table measurement fixes, locale-correct kanji, and a heading separator toggle.

### Added
- Portable mode: a settings.ini beside tinta.exe (even an empty one) makes that folder the config home - settings, custom themes, UI languages, and drafts all travel with the exe; without it configuration stays in %APPDATA%\Tinta (#147, #151)
- Settings > Appearance toggle for the separator lines under level 1 and 2 headings; applies live and is remembered (#154, #157)

### Fixed
- With "Open files in tabs" off, every file opens in its own window again: new windows no longer inherit the previous session's tabs (#147, #149)
- The tabs toggle takes effect immediately for the next opened file, no need to close every window first (#147, #150)
- Table columns are measured with the renderer's own font shaping, so CJK tables no longer wrap their last line over the bottom border (#148, #152)
- Inline code in table cells is measured as the padded mono chip it renders as, so long code spans stay inside the table (#148, #153)
- Kanji follow the Windows UI language: Japanese systems prefer Yu Gothic and Meiryo instead of Simplified-Chinese glyph variants, Korean systems prefer Malgun Gothic (#155, #158)

## [v3.3.0] - 2026-08-25

The redesign release: a new start page, one unified editor with the rendered page floating beside the source, Pandoc export, and retuned themes.

### Added
- Start page: bare launches land on a launcher with recent files, quick actions showing your actual key bindings, and two built-in guides. It is the universal empty state - closing the last tab returns there, Ctrl+T opens it as a new tab (#142)
- Unified editor: one raw Markdown buffer with the rendered page floating beside it as a sheet on the editor's desk, rising past the tab strip with the window controls riding it as an island. A slim in-editor line-number gutter, an accent wash on the caret's line and its rendered block, and a tool rail with formatting controls plus table-size and diagram-template pickers (#142)
- Pandoc bridge: when a pandoc executable is found (or set in settings), the rail offers EPUB, OpenDocument, PowerPoint, RTF and LaTeX export; rich formats convert from Tinta's own HTML export so diagrams and math survive as vector graphics (#143)
- Local SVG images render natively, and the help overlay shows the app version (#137)
- Portable builds check GitHub once a day for a new release and offer it as a quiet dismissible chip; Store installs keep updating through the Store (#138)
- Emoji shortcodes like `:rocket:`, a Fit button on wide tables and diagrams, and per-document zoom memory (#139)
- Draft recovery for unsaved quick notes, and create-on-click for missing file references (#140)
- Editor Markdown assists (list continuation, Tab indent, Ctrl+B/I) and plain-text file references: .txt, .json, .yaml and friends link like Markdown files and open as highlighted documents (#141)

### Changed
- All ten theme palettes tuned as a set - accents on shared luminance rows, per-theme syntax colors, temperature-tinted comments, contrast fixes; Dracula stays canonical. The theme chooser is rebuilt with live palette-proof cards, hover preview that repaints the app behind the dialog, and sun/moon pins on the follow-system defaults (#144)
- The separate WYSIWYG editing mode is gone in favor of the single unified editor (#142)

### Fixed
- Caption buttons could stop responding after clicks in the document area (stuck mouse capture) (#142)
- Theme changes persist immediately, so windows spawned afterwards match (#142)
- The last strip-height of a document could never scroll into view in the editor (#142)

## [v3.2.0] - 2026-08-24

The review release: annotations stored in the file itself with an agent-ready copy button, plain-path file references with live/missing states and link peek, and a dozen quality-of-life touches - pin on top, image lightbox, TOC scroll-spy and filtering, search ticks on the scrollbar, table TSV and diagram PNG copy buttons, and screenshot paste in the editor (#126, #127, #131-#134)

## [v3.1.0] - 2026-08-22

The export release: export as HTML, DOCX, or PDF from the context menu, and nine more natively rendered Mermaid families for 22 in total (#124, #125)

## [v3.0.0] - 2026-08-20

The tabs release: Tinta becomes a tabbed markdown workspace while staying a single small native executable.

### Added
- Win11 Notepad-style tabs in the title bar: files opened from Explorer join the existing window as tabs (turn off with the "Open files in tabs" setting), Ctrl+Tab cycles, Ctrl+W or middle-click closes, Ctrl+T opens the file browser into a new tab, Ctrl+1–9 jumps, and an overflow switcher appears when the strip gets crowded (#115)
- Tab dragging: reorder within the strip, pull a tab out as a floating card and drop it on open space for a new window or onto another Tinta window to move it there, and drop a single-file window onto a tab strip to merge it back (#115)
- Right-click tab menu with close operations — Close, Close all but this, Close all to the left/right — plus Copy file path and Reveal in Explorer (#115)
- Session restore: the tab set and active tab come back on the next launch; tabs show an orange dot for unsaved changes and a muted red dot when the file vanished from disk, and edits parked in background tabs survive switching (#115)
- A fresh untitled note (Ctrl+N or the + button) offers a centered "Open a file" button (Ctrl+O) in the preview pane until you start typing (#115)
- Crashes now write a diagnostic dump to `%LOCALAPPDATA%\Tinta\crash.dmp` to make bug reports actionable (#115)

### Changed
- The title bar is Tinta's own: a themed caption whose strip doubles as the tab row, with matching window controls and DWM frame colors (#115)
- The settings dialog adopts a Fluent-style design: one lifted card per setting, a cleaner section rail, a real Left/Right segmented control for the TOC side, and the three configuration-file rows merged into a single card (#116)

### Fixed
- Clicking a folder-browser row right after a fast mouse move opened the previously highlighted row instead of the one under the cursor (#114)

## [v2.9.0] - 2026-08-19

The diagram release: Tinta grows from one natively rendered Mermaid family to thirteen.

### Added
- Native Mermaid rendering for twelve new diagram families: sequence diagrams, class diagrams, state diagrams, ER diagrams, pie charts, git graphs, gantt charts, mindmaps, timelines, user journeys, quadrant charts, and xy charts — all drawn with Direct2D like the existing flowcharts, themed, printable, with selectable and searchable text. Anything still unsupported falls back to readable source (#108, thanks @iYting for the report and test case)
- Folder browser preview mode: clicking a file with B open keeps the panel up, so the list works as a file picker — flip through files, the open one is highlighted, and the browser closes only on a document click, B, or Esc (#107)
- Japanese and Korean interface languages, completing the community translation scaffold, plus localized strings for the copy button, statistics, print preview, file-association dialogs, and startup errors in every shipped language (#110, thanks @wxh-777)
- Context-aware mouse cursors across the UI: links, buttons, TOC entries, theme cards, folder items, checkboxes, text fields, sliders, and pane separators now signal what they do (#110)

### Changed
- Leaving edit mode with unsaved changes now opens a proper dialog (Save and exit / Discard / Keep editing) with a short grace window, so smashing Esc can never silently discard work (#106)
- Text selection in tables highlights exactly the selected characters in each cell instead of painting a bar across cell padding and gaps (#110)
- Long TOC headings trim with an ellipsis instead of overlapping the next entry (#110)
- Refined the language selector with theme-aware colors, hover and selected states, adaptive popup sizing, and automatic placement inside the Settings panel (#110)
- Theme chooser chrome now follows the active document theme while preserving each theme card's own preview palette (#110)

### Fixed
- Wrapped table cells outside the first column could not be selected (#110)
- The scrollbar no longer flickers while long documents stream in (#110)
- Decoded images are now capped at 64 MiB with least-recently-used eviction, and the editor's line-layout cache is bounded, keeping memory flat over long sessions (#110)

## [v2.8.0] - 2026-08-18

The math release. See the [GitHub release](https://github.com/oipoistar/tinta/releases/tag/v2.8.0) for details: native LaTeX math rendering (#80), the glyph-precise selection rework (#83), split-view content shifting for the folder browser and TOC, and shortcut profiles (Windows / Vim / Custom) with a visual shortcut editor.

## [v2.7.0] - 2026-08-17

The settings release. See the [GitHub release](https://github.com/oipoistar/tinta/releases/tag/v2.7.0) for details: the Ctrl+, settings dialog, custom themes with a theme editor, reading-width sliders, multilingual UI (en/zh/de/fr/it), quick notes (Ctrl+N), and a batch of community-reported fixes.

## [v2.6.0] - 2026-08-09

The vacation release: print and PDF export plus a round of community-requested polish, shipped before the maintainer disappears for a few weeks.

### Added
- Print and PDF export: Ctrl+P (or right-click → Print / PDF) opens a print preview — flip through the paginated pages, pick A4/Letter/Legal/A3 and portrait/landscape, then print to any installed printer; choosing "Microsoft Print to PDF" produces the PDF. Output is vector text with fonts embedded by the print pipeline, including CJK, always in a clean light palette on a white page. No PDF library, zero binary growth (#74)
- Mermaid diagrams and tables wider than the printable area are scaled down to fit inside the margins instead of being cut off at the edge
- Creating a new document no longer replaces the one you are reading: it opens in its own window, slightly offset, straight into edit mode; N is the new-file shortcut (#74)
- Reading position memory: documents reopen where you left off (last 50 files, kept in settings.ini), and entering edit mode resumes at the reading position instead of the top (#77)
- Editor horizontal scroll: with word wrap off, the view follows the caret into long lines and Shift+wheel pans sideways — long lines used to vanish under the pane separator with no way to reach them (#77)
- Remappable shortcuts: settings.ini gains a self-documenting `[Keys]` section covering every single-key action — change a value and restart; the help overlay and context menu relabel themselves to your bindings (#77)

### Changed
- Print takes Ctrl+P everywhere (the universal Windows convention); the edit-mode preview pane toggle moved to Ctrl+E, the same key Obsidian uses
- The settings file at `%APPDATA%\Tinta\settings.ini` is now documented in the README

### Fixed
- Editor/preview scroll sync no longer gets lost: scrolling the preview pane was overwritten every frame by the one-way sync, and sync was dead until the first edit after entering edit mode — the wheel now drives both panes from either side (#77)
- Entering edit mode with `:` is instant on large documents: the transition no longer blocks on a full synchronous layout; the preview streams in viewport-first like the viewer (#77)
- The help overlay showed a truncated shortcut list: hardcoded per-section row counts had silently dropped Ctrl+W and ESC ESC from the EDITING section

## [v2.5.1] - 2026-08-09

The notes release — honestly a 2.6's worth of features, but they landed right after v2.5.0 and needed real-world testing before earning a version of their own.

### Added
- Right-click context menu: Copy / Select All, Edit, Search, Table of Contents, Browse Files, Reveal in Explorer, Theme, and Help — theme-drawn, with every entry showing its keyboard shortcut (#62)
- Follow Windows theme: an opt-in toggle in the theme chooser switches between a preferred light and preferred dark theme when Windows changes mode
- Zen mode: F11 for borderless fullscreen with a centered ~80-character reading column; Esc restores the window exactly
- Clickable task lists: `- [ ]` / `- [x]` render as real checkboxes, and clicking one updates the file on disk
- Obsidian wiki links: `[[Note]]` and `[[Note|alias]]` navigate to sibling notes, resolved case-insensitively
- Frontmatter properties: the YAML block is hidden (it used to render as a giant heading, #61) and its title/tags show as a subtle chip strip instead
- Folder-wide search: while searching, sibling markdown files are scanned in the background and matches appear in a side panel with highlighted snippets — click one to open that file at the match; a folder button on the search bar disables the feature
- The title bar and window border follow the theme instead of the stock white chrome (Windows 11; dark caption fallback on Windows 10)

### Fixed
- YAML frontmatter no longer renders as a setext heading (#61)
- Select All now works when text is already selected (also fixed for Ctrl+A)
- Finishing a text selection on top of a code block no longer loses the selection
- Menu actions opening the TOC or theme chooser are no longer closed by their own click

## [v2.5.0] - 2026-08-06

The performance release: Tinta now opens in about 130 ms — 2.6× faster than v2.4.5.

### Performance
- Instant first paint: the first frame renders on a software target (~20 ms) while the GPU driver initializes in the background (~200 ms, previously paid before anything appeared); the render target is upgraded to hardware invisibly once the driver is warm. Measured startup: 348.8 ms → 133.4 ms
- Documents lay out ~28% faster: inline elements that fit on one line no longer shape their text twice, and plain table cells that fit their column skip the trial height measurement
- Several images finishing their downloads close together now trigger one reflow instead of one per image
- Cursor blink in edit mode no longer re-shapes every visible line — editor idle CPU dropped to zero
- Mermaid diagrams stopped recreating stroke styles and node outline geometries on every frame
- Window resizing keeps all rendered resources instead of rebuilding them per size change

### Fixed
- Images no longer turn into their alt-text placeholders after resizing the window (long-standing) or shortly after opening a document (introduced with the startup work, never released)

## [v2.4.5] - 2026-08-05

### Added
- Folder browser: click the path at the top to turn it into an edit box with everything selected — paste a path and press Enter to jump anywhere; a folder path browses there, a file path opens the file. Explorer's quoted "Copy as path" output and environment variables like `%USERPROFILE%` are handled (#52)
- Folder browser: new +folder and +file buttons create items in the browsed directory; a new file (`.md` added automatically when no extension is given) opens straight into edit mode for immediate note-taking (#52)

### Fixed
- Nested inline spans render completely: `` `code` `` inside **bold** or a link, *italic* inside bold, and strikethrough/highlight inside emphasis previously vanished from the page; each combination now renders with its merged style, including bold/italic monospace faces (#51)
- Chinese text renders with Microsoft YaHei UI instead of Japanese font variants: the font fallback is now split by Unicode range (kana → Japanese fonts, Hangul → Malgun Gothic, shared ideographs → Chinese-first), fixing wrong glyph shapes and visually heavier strokes (#48)

### Changed
- Inline code spans no longer add a stray space after the pill — a comma following `` `code` `` now sits next to it (#51)

## [v2.4.2] - 2026-07-30

### Fixed
- Remote images no longer freeze the app while they download: documents render immediately with a placeholder, images pop in when ready, and unreachable URLs settle as their alt text instead of blocking layout for the full connection timeout (#44)
- Inline `<br>` tags render as line breaks instead of literal text — `<br>`, `<br/>`, and `<br />` are all recognized, case-insensitively (#45)

## [v2.4.0] - 2026-07-29

### Added
- GitHub alerts: `> [!NOTE]`, `[!TIP]`, `[!IMPORTANT]`, `[!WARNING]`, and `[!CAUTION]` blockquotes render as styled callouts with GitHub's alert colors, adapted to light and dark themes (#41)
- Microsoft Store releases: Tinta is on the Store as [Tinta Markdown Viewer](https://apps.microsoft.com/detail/9MZ5MZ3L9RKF); MSIX packaging lives in `packaging/msix/` and CI can publish new versions automatically

### Fixed
- Folder browser: long file and folder names no longer wrap over the entries below — they trim with an ellipsis, and the path header keeps the end of the path visible (correctly measured for CJK names too) (#39)

### Changed
- The C runtime is statically linked: the exe runs on clean Windows installs without the VC++ Redistributable (573 KB → 821 KB, still a single dependency-free file under 1 MB)
- Packaged (Store) installs skip the file-association prompt — associations are declared in the app manifest instead

## [v2.3.0] - 2026-07-16

### Added
- Document-internal anchor links: `[text](#section-title)` scrolls to the matching heading, with GitHub-style slugs (including CJK headings — `[跳转到顶部](#一基础文本)` works). Contributed by @learn-more (#32), CJK slugs and edge-case polish in #33

## [v2.2.0] - 2026-07-15

### Added
- Obsidian/Typora inline extensions: `==highlight==`, `^superscript^`, `~subscript~` (#24)
- `~~strikethrough~~` now actually renders with a line through the text — previously the markers were consumed but no styling was applied

### Fixed
- Chinese/Japanese/Korean text now wraps correctly everywhere — line breaking uses the Unicode line breaking algorithm (via DirectWrite) instead of only breaking at spaces, so CJK paragraphs fill the line and break between ideographs with proper punctuation rules, long URLs break at slashes, and table cells wrap their content within the column instead of overflowing into neighbors (#24)
- A single unbreakable run wider than the whole line now splits at glyph-cluster boundaries instead of being clipped at the window or cell edge (#24)
- Table columns distribute like a browser's auto layout: narrow columns keep their natural width and only wide columns shrink — a three-character CJK header no longer collapses into a vertical strip while one huge cell hogs the row (#24)
- Tables whose minimum column widths exceed the window width now participate in horizontal scrolling

## [v2.1.5] - 2026-07-14

### Fixed
- Window no longer restores onto a disconnected monitor — the saved position is validated against the monitors present at startup and clamped into the nearest one (#25)
- Deeply indented list continuations (common in AI-chat markdown exports) render as regular text instead of code blocks with literal `**` markers; fenced ``` blocks are unaffected (#24)

### Changed
- The executable now embeds proper version metadata (company, product, description, version) — files without it disproportionately trip antivirus ML heuristics
- md4c dependency pinned by commit hash instead of tag

## [v2.1.0] - 2026-07-10

### Added
- Native Mermaid `flowchart`/`graph` rendering for `.mmd` files and fenced `mermaid` blocks
- `.mmd` support in the folder browser, drag-and-drop, live edit preview, file watching, and Windows file association registration
- Shift+mouse wheel scrolls horizontally (same as tilt wheels)
- Edit mode: Ctrl+P shows/hides the preview pane; the editor takes the full window while it's hidden (#17)
- Edit mode: Ctrl+W toggles soft word wrap in the editor (off by default); caret, clicks, selection, and search highlights follow wrapped rows (#17)
- Both editor view options persist across sessions

### Fixed
- Mermaid: edges that skip over intermediate ranks now route around the diagram through an exterior lane instead of cutting straight through nodes — their labels no longer land on unrelated edges
- Mermaid: edge labels render as bordered chips on the edge instead of erasing the line beneath them
- Mermaid: unsupported v11 `@{ }` attribute syntax now falls back to a readable code block instead of rendering raw attributes as a diamond
- Mermaid: edge label chips slide along their edge to avoid stacking on top of each other when several labeled edges share the same corridor
- Mermaid: a literal `\n` in node and edge labels renders as a line break, matching mermaid.js
- Long code block lines now extend the block background and participate in horizontal scrolling instead of being clipped with no way to reach them

## [v2.0.1] - 2026-07-08

### Fixed
- Edit mode: caret, mouse clicks, and selection highlights were misaligned on lines containing CJK or other full-width characters — column math assumed a fixed character width; all caret/click/selection positioning now goes through DirectWrite hit testing (#12)
- Edit mode: clicking past the end of a line with full-width characters could not place the cursor at the line end (#12)
- Edit mode: double-click now selects a contiguous CJK run instead of nothing (#12)
- Edit mode: Backspace/Delete and Left/Right no longer split surrogate pairs (emoji and supplementary-plane characters)
- Edit mode: IME composition window (Chinese/Japanese/Korean input) now appears at the caret instead of the window corner
- Edit mode: reparse debounce raised to 300 ms to reduce stutter while typing with an IME

## [v2.0.0] - 2026-06-12

### Added
- Layout time metric in the stats overlay (press S)
- "Save failed" notification when the file can't be written (locked or read-only)

### Performance
- Viewport-first layout: documents present the first screenful immediately; the rest lays out in background slices that yield to input
- Merged text layouts: one DirectWrite layout per line segment instead of per word, and one per color run instead of per syntax token
- Editor reparse debounced (150 ms) instead of re-parsing the document on every keystroke
- Cursor blink and notification fades are timer-driven — idle CPU usage is now zero
- Theme chooser preview formats created lazily instead of at startup; switching between same-font themes no longer recreates text formats
- Ctrl+scroll zoom coalesces rapid wheel ticks instead of rebuilding formats per tick

### Fixed
- CJK full-width punctuation (（）：！etc.) rendered as missing-glyph boxes; other scripts now fall back through the system font chain (#9)
- Unsaved-changes exit prompt is now persistent and sized to its text instead of fading out after 3 seconds while still armed
- Modifier keys (e.g. the Ctrl of Ctrl+S) no longer silently dismiss the exit prompt; only Y / N / ESC respond
- Ctrl+S saves from the exit prompt and while the search bar is open in edit mode
- Failed saves no longer leave the document permanently dirty and edit mode impossible to exit

## [v1.9.0] - 2026-03-02

### Added
- Code block copy button: hover any code block to reveal a "Copy" button in the top-right corner
- In-app unsaved changes prompt (Y/N/ESC) replaces modal dialog when exiting edit mode

### Fixed
- Text selection in edit mode preview pane: coordinates now account for the preview pane offset
- Ctrl+C in edit mode now copies preview pane selection instead of being swallowed by the editor handler
- Double-click word select and triple-click line select work correctly in edit mode preview
- Link clicking in edit mode preview pane works at the correct position
- Double-ESC exit from edit mode with unsaved changes no longer gets blocked by ESC key-repeat auto-dismissing the save dialog

## [v1.8.0] - 2026-02-06

### Added
- Edit mode with live preview (press `:` to enter, double-ESC to exit)
  - Split view: editor on left, rendered preview on right
  - Draggable separator between panes
  - Syntax-aware monospace editor with line numbers
  - Undo/redo, clipboard, word/line selection
  - Scroll sync between editor and preview
  - Save with Ctrl+S, auto-reparse on edits
- Editor search (Ctrl+F in edit mode)
  - Search operates on raw editor text with highlights in the editor pane
  - Search bar centered over editor pane
  - Yellow highlights for all matches, orange for current match
  - Enter to cycle through matches, ESC to close
- Performance optimizations (cached cursors, regex patterns, vector pre-allocation)
- Extracted input/overlays/file_utils into separate modules

## [v1.7.0] - 2026-02-05

### Added
- Rich inline formatting in table cells (bold, italic, code, links)
  - Links render as clickable with underline and link color
  - Bold, italic, and inline code render with proper styling
  - Cell alignment (center, right) works with inline-formatted content

### Fixed
- Table cells no longer render links, bold, italic, and code as plain text
- Table cell content no longer overflows cell boundaries

## [v1.6.5] - 2026-02-05

### Added
- Table of contents side panel (press Tab to toggle)
  - Slides in from the right side
  - Shows H1, H2, H3 headings with indentation
  - Click a heading to jump to that section
  - Scrollable list with mouse wheel
  - Theme-aware colors (light/dark)
  - "No headings" message for files without headings

## [v1.6.0] - 2026-02-05

### Added
- Folder browser panel (press B to toggle)
  - Slides in from the left side
  - Navigate directories with single-click
  - Open .md/.markdown files directly
  - Scrollable file list with mouse wheel
  - Theme-aware colors (light/dark)

## [v1.5.1] - 2026-02-04

### Fixed
- Fix ruby/furigana rendering in standalone HTML blocks
- Fix `<rp>` parser to avoid dangling pointer on element stack

## [v1.5.0] - 2026-02-04

### Added
- Color emoji rendering via DirectWrite font fallback and D2D device context
- CJK font fallback (Yu Gothic UI, Meiryo, Microsoft YaHei UI, Malgun Gothic)
- Ruby annotation support (`<ruby>`, `<rt>`, `<rp>` HTML tags) with furigana rendering
- Multi-resolution icon (256x256, 48x48, 32x32, 16x16)

### Fixed
- Unicode file path support for drag & drop and command line (e.g. Japanese folder names)
- Search bar "No matches" text positioning using dynamic measurement

## [v1.4.0] - 2026-02-03

### Changed
- Refactored main_d2d.cpp into logical modules

### Improved
- Cached layout pipeline and rendering performance

## [v1.3.0] - 2026-02-03

### Added
- Syntax highlighting for code blocks
- Rendering quality improvements (ClearType, OpenType typography)

## [v1.2.0] - 2026-02-02

### Fixed
- Improved text selection and Vietnamese rendering

## [v1.1.0] - 2026-02-02

### Added
- Search feature (F/Ctrl+F) with real-time highlighting and match cycling
- Updated icon with improved quality
- Hero section with download badge in README

## [v1.0.1] - 2025-12-06

### Fixed
- Improved text selection and file association handling

## [v1.0.0] - 2025-12-05

### Added
- Initial release of Tinta markdown reader
- Direct2D hardware-accelerated rendering
- Icon and file association for .md/.markdown files
- GitHub Actions CI/CD with automatic releases

# Cold start (PR #344): what it gains and what was put right before merging

Validated on Windows 11 Pro build 26300 with MSVC 19.51 (toolset 14.51),
x64 Release, on 2026-12-01. `tests/startup-validation.md` is the record of
the first round of this work (PR #329); this one is for the second.

## What the pull request does

It does less before the first frame: seven system libraries load when they
are first used instead of at start, COM and the image factory wait for the
first image, export or print, the user's themes, the session's other tabs
and the formats of panels that are not open wait until the frame is drawn,
passes over the parsed document are skipped when the document has nothing
for them, and a long code block or table is laid out in steps, the part the
window shows first. The Release build is compiled with whole-program
optimisation, and the modules that are rarely run for size.

## What it gains

Process creation to the end of the first visible frame, median of 11 fresh
processes per case and build, 198 shuffled launches, measured with
`tools/benchmark_startup.py` on profiling copies of three trees: v4.1.3
(`d6dfc7b`), the pull request as posted (`5053db2`) and as merged.

| Document | v4.1.3 | As posted | As merged | Gain |
| --- | ---: | ---: | ---: | ---: |
| Start page | 92.3 ms | 62.2 | 62.6 | 1.5x |
| Small mixed Markdown | 96.0 | 57.0 | 57.9 | 1.7x |
| Repository README, remote images removed | 94.5 | 60.9 | 62.9 | 1.5x |
| 10,000 paragraphs, about 920 KB | 252.5 | 101.1 | 103.6 | 2.4x |
| One aligned table with 4,000 rows | 545.1 | 78.1 | 171.7 | 3.2x |
| One highlighted C++ block with 10,000 lines | 447.1 | 64.3 | 64.5 | 6.9x |

- These are warm-filesystem times on one machine, in a desktop session that
  was not being displayed; they stop after Direct2D's EndDraw. The same
  measurement earlier the same day had v4.1.3 at 143 ms for the first three
  cases and the pull request at 66 to 69: `ShowWindow` alone took 75 ms
  there for v4.1.3 and 18 for the pull request. The ratios hold better than
  the milliseconds.
- For the table and the code block the gain is in the first frame. The rest
  of the block is laid out after it; the time to a complete layout was not
  measured.
- The table is slower as merged than as posted because every cell is
  measured again before the first row is placed (see below): about 97 ms of
  the 172 for 12,000 cells. It is still three times faster than v4.1.3,
  which measured them too and then laid out every row.
- The executable is 5,104,640 bytes, where v4.1.3 built here is 5,350,912.
  It imports 7 libraries at start where v4.1.3 imports 14; the other 11 are
  in the delay-load table (`dumpbin /imports`).

## What was put right

Found by reading the change against v4.1.3 and then shown in the built
programs, except where it says otherwise.

- **The number of an inline equation.** `$E = mc^2 \tag{3} \label{eq:e}$`
  in a document with no `$$` equation and no HTML block: `\eqref{eq:e}`
  read "(??)" and `@eq:e` read "@eq:e?", on the page and in the HTML and
  Word exports. The two passes that read an equation's label were skipped
  unless the document had a display equation. An inline equation is on
  record now (`DocFlagMathInline`) and both passes run for it.
- **A long table's columns.** A table of more than 120 rows sized its
  columns from the first 96 rows and a guess at the widest cells of the
  rest, by counting bytes. A wide cell further down was missed and wrapped
  or ran out of its column: "Blocked upstream" in a column of "⚠️ Partial",
  an English cell among Chinese ones (a Chinese glyph counted six, a Latin
  letter one), a formula (counted nothing). The same table had other
  columns when it was laid out in one go, as after a search, in print and
  in the exports. Every cell is measured now, as the one-go layout measures
  it; a plain cell that repeats is measured once.
- **Processors without SSE4.** The Release build asked for `/arch:SSE4.2`
  by default, and the executable had 72 `roundss` and 160 `pextrq`
  instructions in its own code. The Store package is for Windows 10 1809
  and later, which runs on processors without them (a Phenom II, an
  Athlon II); there the program would have ended at start with an illegal
  instruction. The default is plain x64 again; `-DTINTA_ARCH=SSE4.2` asks
  for more. No time was lost by it in the table above. Not run on such a
  processor: the instruction counts of the merged executable are those of
  v4.1.3, which are the C runtime's and behind its own processor check.
- **A theme of the user's with a built-in theme's name.** With
  `themes\Midnight.css` chosen (`themeIndex=10`, `themeName=Midnight`) the
  window came up in the built-in Midnight and wrote `themeIndex=5` as it
  closed: the name was looked up before the user's themes were loaded. An
  index past the built-in themes has the themes loaded first now
  (`themeChoiceIsBuiltin`).
- **A long block under a sheet's margins.** `pre { margin-left: 40px }` or
  `table { max-width: 420px }` in a folder's `tinta.css` or a theme of the
  user's was not applied to a code block or table laid out in steps, and
  was applied to a short one and in print. The built-in themes set neither.
- **The command line.** The program's own splitting of its command line
  differed from Windows' for a line that starts with a blank (the file was
  taken for the program's name and the start page came up), for a file
  right after the program's closing quote, and for doubled quotes. It is in
  `src/command_line.cpp` now and held to `CommandLineToArgvW`.
- **A file that is gone.** `tinta gone.md`, where `gone.md` was last read at
  150%: the start page came up at 150% and `zoomFactor=1.5` was written as
  the zoom of every document. The zoom goes back when the file does not
  load.
- **A saved place inside one long block.** A log or text file is one block.
  Opened with a reading position far down, its first frames showed the top
  with a growing scrollbar and then jumped. The first layout goes on to the
  saved place when it is inside a block laid out in steps.
- **Ctrl+Z in a text file.** A file given at start was read to its end,
  past a Ctrl+Z byte, where every other way of opening it stops at one (a
  text-mode stream does). Exported from the command line, v4.1.3 leaves the
  text after it out, the pull request as posted had it, and the merged
  build's export is v4.1.3's byte for byte.
- **Smaller ones**, from the reading only:
  - a window whose render target was lost (a driver reset, a remote session
    coming back) gets one again at the next resize, as before;
  - an empty `font=` or `codefont=` in `themes.ini` gets Segoe UI or a
    monospace face again;
  - `openInTabs=` twice in `settings.ini`: the last one stands for a second
    launch, as it does for the first;
  - `C:\syntax.md`, not `C:\\syntax.md`, for a bare launch in a drive's root;
  - an empty argument (`""`) names no file;
  - the contents panel, when pinned, has its text in the first frame;
  - COM is there after the first frame for links and folders handed to the
    shell, and the crash handler's library is loaded then, not inside the
    handler;
  - a numbered character reference in an HTML block (`&#58;rocket&#58;`,
    `H&#126;2&#126;O`), an escaped bracket (`[\[Page]]`) and a callout
    inside an HTML block's paragraph read as they did.

## Fixtures

`fixtures/cold-start-344/`:

- `inline-tag.md`: inline equations with `\tag` and `\label`, referred to
  with `\eqref` and `@eq:` from a paragraph, a list, a quote and a table,
  and no `$$` anywhere.
- `long-table.md`: a table of 300 rows with centred and right-aligned
  columns, whose widest cells are at rows 150, 180, 210, 240, 270 and 285
  (a plain phrase among emoji, English among Chinese, a formula, inline
  code, a link, a long number), then a quote, a list and a short table.
- `long-code.md`: a C++ block of 320 lines with a comment over three
  lines, a very long line, tabs and Chinese and Japanese in a string, then
  a paragraph, a table and a short Python block.
- `html-signs.md`: an emoji, a subscript, a wiki link and a file reference
  written with numbered character references inside HTML blocks, a wiki
  link with an escaped bracket, and a callout inside a `<p>`.

## Automated checks

**`cold_start`** (`cold_start_tests.cpp`, 153 checks):

- 27 command lines and 40,000 made-up ones of blanks, tabs, quotes and
  backslashes are split as `CommandLineToArgvW` splits them.
- `inline-tag.md`: the flag, both labels and their numbers, `@eq:` resolved
  with nothing reported by Scholar, there and in a document of two
  paragraphs.
- `html-signs.md`: each block parses the same alone and beside a paragraph
  that has every sign as a character; the emoji, both wiki links and the
  callout are there.
- `long-table.md` and `long-code.md` (wrapped and not), in Paper and
  Midnight, 1000 and 440 wide, and under a `tinta.css` with margins and a
  max-width: the layout finished at once and the layout finished in steps
  of 1.5 ms are the one-go layout, compared item by item (text, runs and
  their colours, boxes, rules, tables with their text to copy, code blocks,
  block spans, scroll anchors, height, width) to 0.05 px and what a float
  loses far down a page. Rules are compared without their order.
- The six far-down cells are each on one line; the block and the table keep
  the sheet's margins when laid out in steps; a saved place at 60% of the
  code block is reached by the first layout without the whole document.
- The quick look at `openInTabs` agrees with `loadSettings()` in eight
  files; eight theme choices; four font names.

**Take-outs.** Each of the fixes above that the test covers was taken out
in turn (20 take-outs, `out/audit/mutate_344.py`); the test failed for each
of them. See the list at the end.

The whole suite: 92 of 92 pass (89, and `notification_setting`,
`copy_file_path` and `code_block_layout` run with the clipboard kept aside
and put back, because settings, tabs and code blocks all changed).

## Checked in the built program

- **HTML export of 212 documents** (every `.md` under `tests/fixtures`,
  `docs`, and the README, THEMES and CHANGELOG), by v4.1.3 and by the
  merged build, each from a portable folder: all 212 byte for byte the
  same.
- **The first frame** of six documents at 1000 and 440 wide, drawn by the
  program's own frame renderer in profiling copies of v4.1.3 and the merged
  tree: 11 of 12 pictures the same pixel for pixel. The twelfth
  (`html-signs.md`, 440 wide) differs in four pixels of the tab's shortened
  name ("h…"), whose ellipsis stands a fraction of a pixel further left;
  the page is the same. As posted, the first frame of `long-table.md`
  differed from v4.1.3's from the table down.
- **Real windows**, each in a portable folder with its own `settings.ini`,
  started and closed through the message queue, with v4.1.3, the pull
  request as posted and the merged build
  (`out/audit/realapp_344.py`):

  | Check | v4.1.3 | As posted | As merged |
  | --- | --- | --- | --- |
  | Bare launch | start page, exit 0 | same | same |
  | `long-table.md` with a saved place of 5650 | 5650 when closed | same | same |
  | `long-code.md` with a saved place of 6000 | 6000 when closed | same | same |
  | A file that is gone, last read at 150% | `zoomFactor=1` | `zoomFactor=1.5` | `zoomFactor=1` |
  | The user's `Midnight.css` chosen | `themeIndex=10` | `themeIndex=5` | `themeIndex=10` |
  | A second launch with a file | joins, exit 0 | same | same |
  | A launch whose line starts with a blank | joins | a window of its own | joins |

## Not checked, and what remains

- **No pictures of real windows.** The desktop session was not being
  displayed, and window copies came back blank. What a window showed is
  known from its title, its exit code and what it wrote; the pinned
  contents panel's first frame and the user's theme's colours were not
  seen.
- **The released executable is not the tested one.** Tests build without
  whole-program optimisation and the application with it, and the build
  server's compiler is newer than this one (it miscompiled one line of
  v4.1.3). The export and window checks above ran the optimised program
  built here.
- **A block being laid out is incomplete on screen until its last step**:
  a long code block's copy button and a long table's copy and fit buttons
  appear when the block is complete, a fraction of a second after the first
  frame, and the page's height grows until then.
- **Left as the pull request has them**: `--register` with a file and a
  window already open registers instead of handing the file over; the
  configuration folder follows the `APPDATA` environment variable when it
  is set; the system's font list is read once, so a font installed while
  Tinta runs is found after a restart; front matter labels and a few
  interface layouts take the document's fallback font for Chinese and
  emoji.
- **Time to a complete layout** of a long block, and memory, were not
  measured.

## Take-outs

With the part taken out, `cold_start` fails; with all of them back it
passes.

- An inline equation is on record
- Its labels are collected
- Scholar numbers it
- A numbered reference turns the passes on
- An escaped bracket is a wiki link hint
- A callout inside an HTML paragraph
- Every row of a long table is measured
- A measured width is for its own text
- A long code block keeps its margins
- A long table keeps its margin and max-width
- The first layout goes on to a saved place
- The program name ends at its closing quote
- A line that starts with a blank has an empty name
- Every third quote in a row is text
- Backslashes before a quote are halved
- An empty argument is an argument
- The last openInTabs line stands
- An index past the built-in themes is the user's
- A name no built-in theme has is not built in
- A theme with no font named gets one

# Link history and update checks

Tested on Windows x64 against a local Release build of v4.2.1 (d96bc68).
All settings, test documents, captures and profiles used for window checks
were in isolated folders under the worktree's ignored build directory.

## [Discussion 338](https://github.com/oipoistar/tinta/discussions/338)

Open [target notes.md](fixtures/file-fragments/target%20notes.md) in reading view
and click **Jump down**. Use both mouse side buttons, then Alt+Left and
Alt+Right. The link sits above a table, a quote, a list and a code block.
Click **Jump by filename** for an explicit link to the current file.

- In 4.2.1 the first jump worked, but Back stayed at the destination.
  The new build returned to the starting position with Back and to the
  destination with Forward. The two keyboard commands did the same.
- Posted the mouse and keyboard messages through real Windows message
  loops at 1050 wide in light and 650 in dark. Compared the document
  area of each frame. Back and Alt+Left matched the starting pixels.
  Forward and Alt+Right matched the destination pixels in both windows.
- The file_fragment_navigation test also starts at a nonzero offset,
  walks two jumps before repaint, visits an HTML anchor and the top of
  the page, and checks that broken or same-position links preserve Forward.
  A new jump clears Forward. A cross-file link with a fragment makes one
  entry. An editor preview jump leaves reader history and unsaved text alone.
- Positions are vertical offsets in the current layout. A resize, zoom
  or edit can change the text at that offset. Content without a file path
  still has no file history.

## [Discussion 353](https://github.com/oipoistar/tinta/discussions/353)

Open [the settings fixture](fixtures/settings-scale.md). On a standalone build,
turn off **Settings → General → Check for updates**. This switches off the
GitHub release check independently of **Show notifications**.

- In real portable windows, used the application menu to open Settings.
  At both widths above, clicking the switch wrote `checkUpdates=0`
  immediately and the file still held that value after exit. A current
  check date kept the network worker idle.
- The settings_layout test draws the page in eight languages, two widths
  and two themes. Checked normal and narrow captures. The Store layout
  was tested by setting the packaged flag in the harness. It omits the row.
- The test calls the timer and completion logic without sending a network
  request. Checked opt-in and opt-out, stale preferences in another window,
  queued timers, an outstanding request, a late reply, a failed check,
  a successful daily check and removal of just the update notice while a
  warning stays visible. Disabling checks ignores an outstanding result
  while off. It does not abort a request already sent.
- No live GitHub response, actual Store package or Store update was tested.
  The document renderer and export formats are unchanged.

## Regression checks

All 94 local tests passed. The three clipboard-writing tests were excluded
under the local test rules. No build server run was requested.

```powershell
ctest --test-dir build -C Release -j1 -E '^(notification_setting|copy_file_path|code_block_layout)$' --output-on-failure --timeout 180
```

Recompiled 13 isolated variants with one change removed in each. All
failed the intended test. The five navigation variants removed direct
anchor recording, explicit self-link recording, the no-movement check,
or use of the pending position on Back or on Forward. The eight update
variants removed the click action, persistence, the second-window check,
the in-flight guard, late-result filtering, the daily limit, removal of
the visible notice or Store-specific layout.

## Startup and size

The local x64 Release executable grew from 5,407,232 to 5,411,840 bytes
(+4,608 bytes). Both builds used MSVC 19.44, the same pinned md4c and
the default x64 Release options. The profiling copies came from
[the startup instrumentation tool](../tools/instrument_startup.py).
[The benchmark](../tools/benchmark_startup.py) shuffled fresh processes
in two batches of 31 and 50 launches per input per build. Both used
portable settings with checks off. The README case strips image tags.
First-frame layout hashes and run counts matched in both batches.

Median milliseconds across the 81 launches per cell on this PC, through
the first visible draw. The times omit desktop composition and scanout.

| Input | First frame 4.2.1 | First frame new | Layout 4.2.1 | Layout new | Render 4.2.1 | Render new |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Start page | 35.999 | 35.860 | 0.189 | 0.193 | 5.647 | 5.661 |
| Short note | 33.525 | 33.751 | 2.253 | 2.291 | 2.072 | 1.923 |
| README | 37.217 | 37.484 | 4.396 | 4.312 | 3.042 | 3.073 |

The three first-frame medians changed by less than 1% in either direction.
The README difference went from +0.717 ms in the first batch to −0.170 ms
in the second. These are local timings subject to machine variation.

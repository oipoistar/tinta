# Scrolling a split preview when the source fits (#369)

Tested on 2026-12-17 with MSVC 19.44.35221, Windows x64 Release,
starting from 70a413b. The [short source](fixtures/scroll-sync-267/docs/short-source-369.md)
uses four local images, a heading, emphasis, a link, a quote, a table,
a list and inline code. In Source with the preview open, wheel over
either pane to the bottom and back. The source fits at both tested sizes.

## Reproduction and fix

The old handler sent downward wheel events to the preview at the end of
the source. Upward events only moved the source, which had zero scroll
range. The next frame kept the preview at its previous position.
The first regression run failed 30 assertions across 1400 × 760 and
900 × 760 with word wrap on and off, including partial upward steps,
leaving the bottom, reaching the top, Shift+wheel and a hidden preview.

The editor wheel handler now handles horizontal scrolling first. When
the source fits and the preview is visible it scrolls the preview both
ways and clamps the current and target positions. With a longer source
the existing sync continues, including scrolling the preview past the
end of the source and scrolling the source back up.

## Checks

- The native scroll test sends wheel events over both panes, paints
  the editor and runs preview sync. It checks full and quarter notches,
  large deltas in both directions, a hidden preview and Shift+wheel with
  wrapping off. The long fixture also checks the first upward step after
  reaching the bottom with LF and CRLF files.
- All six focused tests and all 94 local tests passed. The full run was
  serial and excluded `notification_setting`, `copy_file_path` and
  `code_block_layout` to preserve the clipboard. The release CPU check passed.
- A final focused run also checked clamping before the next paint and
  simulated a stale source position after a resize. In isolated copies
  I removed support for upward scrolling when the source fits, the split
  view guard, the source position clamp and the preview clamp, one at a
  time. Each change failed its corresponding test.
- A portable build exported the fixture to HTML, DOCX and PDF. The HTML
  and Word files contained all four images and the table and final heading.
  I checked the DOCX archive, PDF signature and that the input was unchanged.
- These checks use the native handlers and layout engine. I did not use
  a physical mouse or touchpad, open Word or inspect printed pages.
  No document layout code changed.

## Size and startup

The local executable remained 5,449,216 bytes. [The startup benchmark](../tools/benchmark_startup.py)
shuffled 31 fresh launches per input per build on a warm filesystem.
Both profiling copies used isolated settings and the same compiler.
First-frame layout hashes and run counts matched for every input.
Times below are medians in milliseconds through the first visible draw.

| Input | 70a413b | With #369 |
| --- | ---: | ---: |
| Start page | 36.982 | 37.345 |
| Short note | 36.408 | 36.099 |
| README without remote images | 40.181 | 39.553 |

The first-frame medians differ by less than 0.7 ms in either direction.
The measurement covers startup on this PC, not scrolling latency.

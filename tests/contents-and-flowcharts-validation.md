# Contents jumps and nested flowcharts (#357, #358)

Windows x64, MSVC 19.44 Release, 2026-12-12. Baseline b9f4708.
The app checks used portable settings and copies of the input files.
Generated screenshots, exports and alternate builds stayed under `build/`.

## Heading location after Contents closes (#357)

[Field notes](fixtures/contents-reflow-357.md) has enough text above
**Crossing** for its location to change with the reading width and enough
below it to scroll to the heading. Press Tab, then click Crossing. Also
try typing `cross` into Contents and pressing Enter.

Both input paths used the heading's position in the narrower column.
Closing Contents then changed the width, leaving the reader at the old
vertical offset. The updated paths close an unpinned panel first and
resolve the heading at the width the next frame will use. A pinned
Contents panel stays open. Selecting a hidden heading still goes through the
existing section unfolding logic.

- `contents_and_panel_resize` exercises Tab, a click and filtered Enter
  with and without a pinned file browser. A separate click keeps Contents
  pinned. The test compares the final offset with an independent layout
  at the destination width, checks both scroll targets and the active
  row, and verifies that a saved position cannot override the jump.
- In the 940 × 480 harness the baseline landed at 1899.9 pixels, 353.6
  pixels past the target. With the browser on the left it landed at
  2906.3 pixels, well past the target at 1573.5. Both inputs now agree
  with the expected offset within 0.1 pixel, allowing the normal
  14-pixel gap below the tab strip.
- In the app, I posted Tab and clicked the third row at 940 pixels
  in Paper. Repeated with Tab, CROSS and Enter at 660 pixels in Midnight.
  In both cases the corrected window shows the heading, quotation, list
  and departure times together. The original click skipped all four.
  Previously, Enter jumped nearly to the end of the document.
- In both themes the HTML bytes, Word document XML and all four print
  page PNGs matched the baseline exactly.

## Linked groups in a flowchart (#358)

[The deployment diagram](fixtures/mermaid-nested-links-358.md) uses the
reporter's original Mermaid fence. On this PC the NAS occupied part of
the server box. The 18482 and 8080 labels obscured group titles, and
arrows crossed the title text. The development nodes themselves remained
inside their own box here. The exact stacking of two labels described
in the report did not occur with these fonts.

The layout keeps groups together over all the ranks they span. It
leaves room for label text between the group borders and bends links
through that space. A vertical link that would run through a title
approaches from the side. The diagram also reserves room for nested
titles above its top node and for a wide title on the left. The reader
and exports share the placement. Dashes used to depend on a previous
screen draw. Either the reader or print path can now request them first.

- `mermaid_parser` initially reported 21 failures across TB, BT, LR
  and RL. The tests check containment, sibling separation, title
  clearance, labels on their own connectors, two separate endpoints at
  Gitea, and a second case of two links entering a group with a title
  wider than its node. The direction tests for #326 still pass.
- `print_and_word_export` compares the first replay of the actual
  diagram with a solid-line replay. It also checks the preceding text
  above two nested groups and a long title in a 360-pixel window. The
  first full run caught a connector extending into the margin there.
  The clearance now includes the line and arrowhead.
- Inspected the real diagram in Paper at 1100 pixels and Midnight at
  620 pixels. The narrow window exposed a second bug. Clicking **Fit**
  could erase the diagram if the fourth attempt still exceeded the
  available width. Fit now scales the text with the diagram, restores
  the page width between attempts and retains the last drawing.
  The new checks failed at all three client widths (604, 420, 360)
  before the fix. Each width now fits all seven connections without
  leaving horizontal overflow. A 300-pixel case with ten links skipping
  a rank checks the fallback. In the 620-pixel window, clicking Fit
  now shows both routes to Gitea, all five labels and the following text.
- Exported both themes to HTML, DOCX and two print pages each.
  Checked all 19 SVG text elements, the five boxes, margins between
  groups, label clearance and the presence of dashed segments.
  Inspected the embedded Word diagram and first print page in Paper.
  Both showed the NAS outside the server, the development nodes inside
  their box and two separate dashed arrows.

## Removing changes individually

Recompiled each variant separately against the updated native tests.

| Removed | Failure caught by the tests |
| --- | --- |
| Mouse jump through the shared Contents handler | A click failed to preserve the selected row in pinned Contents. |
| Filtered Enter through that handler | Enter used the old position and left the panel state wrong. |
| Marking layout dirty when the width changes | The heading scrolled above the window. |
| Saving the final viewport width | The next paint could no longer reuse the layout. |
| Packing sibling groups across ranks | The NAS and server boxes intersected. |
| Reserving label height at group boundaries | 18482 obscured the server title. |
| Bending inside the reserved space | 18482 crossed the server title. |
| Routing around the group title | The links for 443 and 18482 ran through titles. |
| Measuring the detour to the far edge of a wide title | Two incoming arrowheads coincided. |
| Minimum group width for the title | The long service title wrapped. |
| Reserving the full height of nested titles | The outer box overlapped the preceding paragraph. |
| Allowing for the arrow beside a title | The leftmost connector crossed the reading margin. |
| Shifting groups right at the left margin | A wide group's left edge was out of reach. |
| Requesting the dash style during print | The first replay matched the forced solid lines. |
| Scaling flowchart type with Fit | The fitted diagram exceeded the reading width. |
| Restoring the previous document width on retry | A discarded pass left a horizontal scrollbar. |
| Keeping the last drawing when Fit reaches its limit | The outside links and shapes disappeared. |

## Whole build

94 tests passed in 135.06 seconds. The command below excludes the
three tests that overwrite the clipboard.

The Release executable went from 5,401,088 to 5,407,232 bytes (+6,144).
Both builds used the same compiler and options. For timing, instrumented
copies of b9f4708 and the updated tree ran in shuffled order, 31 fresh
launches per input and build. Paper at 1000 × 800, full reading width.
The startup harness recorded the first visible frame through EndDraw.
Times below are medians in milliseconds. First layout is part of the frame.

| Input | First frame before | After | First layout before | After |
| --- | ---: | ---: | ---: | ---: |
| Start page | 70.42 | 69.85 | 0.20 | 0.20 |
| Short note | 71.37 | 68.64 | 2.73 | 2.78 |
| README | 79.98 | 79.18 | 12.55 | 12.62 |
| Contents fixture | 73.75 | 71.58 | 4.67 | 4.75 |
| Flowchart fixture | 78.74 | 80.80 | 4.31 | 4.15 |

First-frame layout hashes and run counts matched on the four inputs
without a diagram. The flowchart changed geometry as expected.
The chart's first frame took 2.6% longer in this set. A repeat of 51
more launches per build on the chart alone went from 83.37 to 80.96 ms.
Pooling all 82 chart launches per build gives 80.58 → 80.91 ms (+0.4%),
with 4.20 → 4.15 ms for first layout and 6.04 → 6.05 ms for drawing.
Both builds produced 46 text runs on the chart. These timings include
normal machine variation.

### Repeat the tests

Close any Tinta windows first. In a separate x64 Release build with
BUILD_TESTING enabled, use the standard local command.

```powershell
ctest --test-dir build -C Release -j1 -E '^(notification_setting|copy_file_path|code_block_layout)$' --output-on-failure --timeout 180
```

### Limits

The three excluded tests write to the clipboard. No physical printer,
PDF driver, Microsoft Word UI, other Windows version, ARM64 or GitHub
Actions run was used. Timing is local to this machine. A section near
the end still stops at the last available scroll position. Very wide
diagrams can require Fit or horizontal scrolling. These cases do not
establish collision-free routing for every graph with cycles, long
back edges, many parallel links or unbounded titles.

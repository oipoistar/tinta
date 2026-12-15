# Reader options and Windows behavior for #360–365

Local Windows x64 Release checks against 757bc79. Outputs, temporary variant builds
and portable settings live under the ignored `build/` directory.

The checks below describe the original build. For the current behavior of
#360 see [automatic CJK emphasis](cjk-emphasis-360-validation.md).

## What to try

Open [the mixed fixture](fixtures/reader-options-360-365.md). It combines a
SKILL.md-style header with ASCII and Chinese punctuation, a list, an internal link,
a quote, skipped heading levels, a table and fenced code. The settings test also
opens [the scale fixture](fixtures/settings-scale.md).

| Issue | Exercise | Result |
| --- | --- | --- |
| [#360](https://github.com/oipoistar/tinta/issues/360) | Switch on Relaxed emphasis in Appearance, then turn it off | The open document reparses. All six examples, additional Unicode punctuation and a footnote work when enabled. The ordinary rules remain the default. Code, escaped markers, whitespace and underscores keep their behavior. |
| [#361](https://github.com/oipoistar/tinta/issues/361) | Wheel in empty space with two tabs open | A posted wheel event after mouse leave failed on the old executable. The new one switched both ways, and the same area still returned `HTCAPTION`. A stale hover above the page no longer steals the document wheel. |
| [#362](https://github.com/oipoistar/tinta/issues/362) | Choose Table in Frontmatter, then return to Strip | Six top-level fields, bold keys, regular values and all separators. Folded and literal text, an indented hash, a list, a nested mapping and an unbroken value fit. The preview scrolls at 460 × 550. The source bytes stay unchanged. |
| [#363](https://github.com/oipoistar/tinta/issues/363) | Click arrows, heading labels and both footer actions | A closed parent hides its descendants. Reopening retains closed children. Filtering finds a hidden child and clearing restores the outline. Two tabs with identical heading IDs keep independent groups. Document text, height and fold state stay unchanged. |
| [#364](https://github.com/oipoistar/tinta/issues/364) | Mute general notifications and supply a simulated newer version | Ordinary information stays quiet and one release alert appears. Disabling checks removes it. General → Check for updates is already in 757bc79. No second switch was added. |
| [#365](https://github.com/oipoistar/tinta/issues/365) | Read the built standalone executable's Windows version resource | `FileDescription` changed from “Tinta - fast, lightweight Markdown and Mermaid viewer” to “Tinta”. |

## Checks

- The final run passed all 94 standard checks in 130.86 seconds.
  A separate build of `notification_setting` passed with a
  clipboard snapshot around its copy operation. The unrelated `copy_file_path`
  and `code_block_layout` tests stayed excluded. All runs used private settings.
- `reading_options`, `tab_hover_card`, `settings_layout`, `frontmatter`,
  `contents_and_panel_resize`, `code_wrap` and `i18n` cover these changes. The
  settings tests check the eight built-in interface languages, the new row order,
  scrolling at 900 pixels and the taller page needed by stacked German controls.
- Run `python tests/validate_tab_wheel.py` with Tinta closed for the real-window check.
  It copies the Release executable and both Markdown files to a portable folder.
- Inspected Paper and Midnight reader frames at 1000 and 460 pixels, the outline,
  a scrolled table preview, Appearance and the first print page with and without the
  new options. Ran `--printpages`, `--exportpdf`, `--exporthtml` and `--exportdocx`
  on the fixture in both themes and with the original defaults. Each printed two
  pages. HTML and Word retain the body formatting and omit the frontmatter.
  Checked PDF creation and signature. The input file was unchanged.
- The initial standalone frontmatter harness crashed during incremental development.
  A clean rebuild passed. A transient compiler error in a Windows SDK header cleared
  on a lower-parallelism rebuild without any SDK edits. Updated the settings checks to
  account for the longer page. Two harness copies initially collided with relinking
  the test executable. Both passed on rerun.

## Regression sensitivity

All 15 temporary variants failed the intended assertions. In each case a temporary copy of one source file was compiled
with the Release test flags and linked with the other original objects.

| Removed or reverted | Check that failed |
| --- | --- |
| Parser flag, footnote propagation, immediate reparse, preference loading | Each removal broke its corresponding emphasis example or setting check |
| Wheel location from the message | The empty caption stopped switching after mouse leave |
| Table dispatch, wrapping, bold keys, block text, preference loading | Border count, cell bounds, font weight, multiline content and restored mode respectively |
| Descendant skipping, filtering, collapse all, expand all | The visible row mapping, filtered matches or restored outline differed |
| Allowing release actions through the mute filter | The simulated new-version alert disappeared |

The old Windows file description and the failed old-window wheel check were also
verified directly against the previous Release executable.

## Size and first frame

The standalone executable grew from 5,411,840 to 5,425,664 bytes (+13,824 bytes,
0.26%). These are production Release builds. The timing builds used
`tools/instrument_startup.py` and `tools/benchmark_startup.py` with 31 fresh
processes per case and build, shuffled, 1000 × 800, defaults, local files.
Medians run from process creation through the first visible frame's EndDraw.
This measures neither a flushed filesystem cache nor monitor presentation.

| Case | 757bc79 | This build |
| --- | ---: | ---: |
| Start page | 41.226 ms | 40.455 ms |
| Small Markdown file | 40.966 ms | 39.901 ms |
| README without images | 44.369 ms | 44.653 ms |

The two builds produced the same first-frame hashes and text-run counts for all three cases.

## Limits

Table mode uses Tinta's existing top-level YAML reader. It shows indented metadata
as text and does not resolve YAML aliases or implement the full YAML specification.
Existing strip date rules still control automatic dates. Outline state lasts for
the open tab. No physical drag, live GitHub release check, Store installation,
Task Manager UI inspection, physical print or external Office viewer was tested.

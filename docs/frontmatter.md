# Frontmatter properties

Choose how YAML appears above a Markdown document in **Settings → Frontmatter**.

- **Strip** is the default. Choose which properties to show and how to format them.
- **Table** shows all top-level fields in file order. Keys are bold. Long values
  wrap, literal blocks keep their lines and folded blocks read as paragraphs.
  You can scroll the preview for a long document. Your strip choices are saved.
- **Hidden** hides the properties and turns off automatic dates.

Table mode keeps the date rules you chose in Strip. Seeing a date in the table
does not by itself enable changes on save.

## Customize the strip

An ordered table lists keys Tinta has encountered. Drag a row's handle to change
its order, select its left/right group, and choose whether to show its label.
The preview uses the current document, or sample properties when none exist.
At narrow widths, the right group stacks below the left group.

- Text: plain or large text.
- Dates: calendar date, relative time, or the original value.
- Lists: chips, #hashtags, comma-separated values, or a count. A limit of zero
  shows all items. Otherwise remaining values appear behind a `+N` chip; hover
  over it in the document to read them.
- Booleans: their plain value. Nested objects are identified as structured
  values rather than flattened into misleading scalar fields.

Calendar dates, relative times and counts read in the interface language. A
calendar date is the language's own short form from Windows (Jan 3, 2026;
3. Jan 2026; 2026年1月3日), in your regional format when that is in the same
language, so English reads 3 Jan 2026 with a British region. The YAML values
themselves never change.

Newly encountered keys follow the **Any new key** rule. Rows already listed keep
their individual choices. Settings are global and saved in `settings.ini`; the
field names are encoded in the ordered `frontmatterRule` entries so arbitrary
keys cannot break the INI syntax. The defaults show title and tags; date rows
start unchecked.

## Dates and saving

Select **Show** for `created` or `updated` in Strip to enable automatic dates.
These choices apply in both Strip and Table. Choose Hidden to disable both.

- `updated` refreshes on every explicit editor save, including a clean buffer
  and editor Save As.
- `created` keeps its existing value. If absent, empty or null, it is initialized
  using the UTC time when Tinta first encountered this document's frontmatter
  during the current session. That time is recorded in memory until a successful
  save. It is not inferred from the file's creation time.
- Missing enabled fields are inserted into an existing frontmatter block.
  Documents without frontmatter are left alone.
- Opening, reading, changing display settings, exporting and crash-recovery
  autosaves do not modify these dates. Viewer Save As copies the file unchanged.
- A successful save updates both the file and editor. The automatic metadata
  change is one Undo/Redo action. A failed write leaves the buffer and its undo
  history unchanged.

Dates are written as quoted UTC RFC 3339 values, such as
`"2026-09-10T11:02:03Z"`. Surrounding comments, other fields, the UTF-8 BOM and the
file's line-ending style are retained. This is a targeted edit, not a YAML
reserialization. Duplicate keys, unclosed frontmatter, YAML merges and ambiguous
multiline values are not automatically rewritten. Existing non-scalar date
values are also left alone. Common top-level scalars and inline/block lists are
supported for display; this is not a complete YAML processor.

The strip and table appear in the reader and in print. HTML and DOCX export
the document body without frontmatter. Markdown headings remain independent
of a large title property. A PDF's own [properties](../MANUAL.md#pdf-properties),
such as its author, do not come from the frontmatter either.

## Samples

- [Table with multiline values and nested metadata](../tests/fixtures/reader-options-360-365.md)
- [Display controls and mixed Markdown](../tests/fixtures/frontmatter-settings.md)
- [Missing dates on first save](../tests/fixtures/frontmatter-first-save.md)
- [Dates and counts in each language](../tests/fixtures/frontmatter-dates-localized.md)
- [A document without frontmatter](../tests/fixtures/frontmatter-no-block.md)

# Date and time key

While editing, `F5` writes the date and time where the caret is, as it does in
Notepad (#378). It works in the source, in Live, in an open table cell and in
a sheet's card. Each press is one undo.

Settings → Editor picks the format. `timestampFormat` in `settings.ini` takes
any other, such as `dddd, d MMMM yyyy` or `yyyy-MM-dd'T'HH:mm:ss`.

## Log

Started: **now**, see [the hours](#hours).

- Called the printer: now
  - Nested, with *emphasis*: now
- [ ] Send the proofs: now

> Quoted: now

## Hours

| Job    | Start | End |
|--------|-------|-----|
| Layout | now   | ... |
| Proofs | ...   | now |

```text
log entry: now
```

Select a `now` with a double-click, press Ctrl+D for the others, then `F5`:
each one becomes the date and time, and one undo brings them all back.

Last line: now

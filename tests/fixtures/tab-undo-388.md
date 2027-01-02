# Undo after a visit to another tab (#388)

Open this file and any other Markdown file as tabs of one window.

1. Press `E`, type a word at the very top and another at the very end.
2. Go to the other tab with `Ctrl+PgDn` and come back with `Ctrl+PgUp`.
3. Press `Ctrl+Z` until nothing changes. Both words are gone and the text is
   the one you opened. `Ctrl+Y` brings them back, one at a time.
4. Do the same in Live (`Ctrl+/`), and with a new note (`Ctrl+N`) or a new tab
   (`Ctrl+T`) in between.

Each tab has a history of its own: undo here never touches the other file.

| Step | Key | What to see |
| :--- | :---: | --- |
| Undo | `Ctrl+Z` | The last word you typed goes |
| Redo | `Ctrl+Y` | It comes back |

- A list with *emphasis*, **strong text** and a [link](#undo-after-a-visit-to-another-tab-388)
- [ ] A task to leave alone
- 中文，日本語 and accents: déjà vu

> A quote to edit as well.

```python
def undo(history):
    return history.pop()
```

The last paragraph, where the second word goes.

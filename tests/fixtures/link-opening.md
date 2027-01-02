# Links a document may open

A click on a link opens it. A web address or a document opens at once. A
program, a script, a file on another server and any other program's own
address ask first, with the target in full.

| Link | A click |
|:-----|:--------|
| [The web](https://example.com/tinta) | opens in the browser |
| [A report](report.pdf) | opens in its own application |
| [The pictures](pics) | opens the folder |
| [A script beside this file](run.cmd) | asks: Open this link? |
| [A name alone](notepad.exe) | says the file is not found: it is looked for beside this file only |
| [A program](C:/Windows/System32/calc.exe) | asks |
| [Windows settings](ms-settings:display) | asks |
| [A file on a server](//tinta-test-server.invalid/share/tool.exe) | asks, and is not looked for before |

- Click **The web** and move the mouse while the browser opens. No text should be selected.
- In the list too: [the report again](report.pdf), and **bold** beside it.
- Esc or Cancel in the dialog opens nothing.

> A quote with [the web](https://example.com/tinta) in it.

```text
Links in code stay text: run.cmd
```

## Visited links

A link you have opened turns a muted shade of the link color, closer to the
text color, until Tinta closes. Click **The web** in the table: it changes
color there and in the quote above, and *nothing moves*. Then open
[the pictures](pics) and check it changes too. Links not opened yet keep the
link color. A jump within the page, such as
[back to the top](#links-a-document-may-open), never changes.

| Theme | The visited color |
|:------|:------------------|
| Light | darker than the link color |
| Dark | paler than the link color |

A link is known by the file it opens, not by its text:

- [[link-opening-note]] opens the note beside this file. Come back: it has
  changed color, and so has **[[LINK-OPENING-NOTE|the same note]]**.
- [[no-such-note]] opens nothing, so it never changes.
- [The other folder](link-opening-other/links.md) has a note of the same
  name. Its link there keeps the link color until *that* note is opened.

Check at a narrow width as well, and print the page: printouts and exports
show every link in the link color.

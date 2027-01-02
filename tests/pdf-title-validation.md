# The name a PDF and the print queue show (#384)

Built on Windows x64 with Visual Studio 2022, Release, SSE2 and link-time
optimization. The starting point is 2f1cbb0.

## The problem

Tinta called a print job "Tinta - " and the document's whole path. Microsoft
Print to PDF makes the job's name the PDF's title, so a PDF sent to somebody
told them the folder it came from. At a shared printer the queue showed it.

Windows keeps the first 63 characters of the title. For a document in a deep
folder the old title was only a path, cut before the file's name:

| Build | Title of `Quarterly plan.md` |
| --- | --- |
| 2f1cbb0 | 63 characters of `Tinta - C:\Users\<account>\...`, without the name |
| This change | `Quarterly plan.md` |

The job is now called what an HTML export has as its title, the file's name.
A new note without a file is "Untitled" in the language of the interface.
Printing and the PDF export take the name from one function.

## What Windows adds

The PDF of a document with `title:` and `author:` in its YAML has five
properties. Only the title comes from Tinta.

| Property | Value |
| --- | --- |
| Title | The name of the print job |
| Author | The full name of the Windows account, not its short user name |
| Producer | `Microsoft: Print To PDF` |
| Created, modified | The time of the export |

I asked the printer driver for everything a program can set (Windows 11,
build 26300). It lists paper, orientation, resolution, colour, copies and
passwords, and nothing for these properties. The manual says so.

The manual suggests ExifTool and then qpdf. ExifTool's page says that its
edits to a PDF can be undone and that qpdf removes the old values. I did not
run ExifTool. I added the same kind of edit to an exported PDF by hand and
rewrote it with qpdf 12.2:

| PDF | Properties a reader lists | Author still in the file |
| --- | --- | --- |
| As exported | 5 | yes |
| After the edit | none | yes |
| Rewritten by qpdf | none | no |

## Checks

- `print_and_word_export` checks the name for a Windows path, a path with
  forward slashes, a network path, a bare file name, a Chinese name and a new
  note. It then exports [pdf-title-384.md](fixtures/pdf-title-384.md) under a
  name with brackets from a folder of its own and reads the title in the PDF.
  Where Microsoft Print to PDF is not installed it says so and leaves that
  part out.
- Each part undone in a copy of the sources made it fail: the old name in the
  PDF export, the whole path, only backslashes ending a folder, and no name
  for a new note.
- pypdf reads a Chinese name with brackets from a PDF exported on Windows 11.
- The PDFs of 2f1cbb0 and of this change have the same pages, drawing
  commands and text.
- I searched the PDF, HTML and Word exports of one document with a picture, a
  missing picture and links to other files, unpacked where they are
  compressed. None has the document's folder or the account's short name.

The release build has no errors, passed the CPU checks and all 96 eligible
tests: 28 without a window in parallel (9.83 seconds) and 68 with one, one
after the other (117.22 seconds). notification_setting, copy_file_path and
code_block_layout are left out on this PC because they write to its clipboard.
The executable is 5,778,944 bytes, 512 more than 2f1cbb0. Starting and drawing
do not touch the change, so I did not time them.

## Windows Server 2022

The first run on a GitHub server (build 20348) failed. Its Microsoft Print to
PDF keeps the low byte of each character: the title of `季度计划 (draft).md`,
the name the test exported under at first, came out as `c¦¡ (draft).md`.
Windows 11 keeps the whole name, and Tinta passes it on as it is. The test now
exports under an English name and checks a Chinese one before the printer
driver gets it.

With that, all 99 tests passed there in 138 seconds, the three left out here
among them. #382 was in the same tree. With the old job name put back the test
fails on the title and on the folder in it. The changed test has run on the
server only. Its reading of a title also works on a PDF from Windows 11.

Not checked: a real printer and its queue. The Windows print dialog has to be
clicked for that.

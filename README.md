<div align="center">
  <img src="resources/tinta.ico" width="80" alt="">
  <h1>Tinta</h1>
  <p><em>Markdown, distilled.</em></p>
  <p>A native Markdown viewer and editor for Windows</p>

  <p>
    <a href="https://apps.microsoft.com/detail/9MZ5MZ3L9RKF">
      <img src="https://get.microsoft.com/images/en-us%20dark.svg" width="200" alt="Get Tinta from the Microsoft Store">
    </a>
  </p>

  <a href="https://github.com/oipoistar/tinta/releases/latest">
    <img src="https://img.shields.io/github/v/release/oipoistar/tinta?label=Portable&style=for-the-badge&color=1a1a2e" alt="Portable download">
  </a>
  <a href="https://tinta.cc">
    <img src="https://img.shields.io/badge/website-tinta.cc-8b4513?style=for-the-badge" alt="Website">
  </a>
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/license-MIT-blue?style=for-the-badge" alt="MIT License">
  </a>
</div>

Open a README, follow links across a project or edit a note with a live preview.
Tinta draws text and diagrams with DirectWrite and Direct2D. The portable app
is a single executable of about **5 MB**.

**[User manual](MANUAL.md)** · [Keyboard shortcuts](MANUAL.md#keyboard-shortcuts) · [Themes](THEMES.md) · [Changelog](CHANGELOG.md)

<p align="center">
  <img src="https://tinta.cc/img/screenshots/paper.png" width="49%" alt="Tinta in the light Paper theme">
  <img src="https://tinta.cc/img/screenshots/midnight.png" width="49%" alt="Tinta in the dark Midnight theme">
</p>

## Install

Get the signed, auto-updating build from the [Microsoft Store](https://apps.microsoft.com/detail/9MZ5MZ3L9RKF) or install it with WinGet.

```powershell
winget install "Tinta Markdown Viewer" -s msstore
```

For the **portable** version, download `tinta.exe` from the [latest release](https://github.com/oipoistar/tinta/releases/latest), or `tinta_arm64.exe` for Windows on Arm. Windows may show a SmartScreen prompt on first launch.

[Scoop](https://scoop.sh) users can install from Tinta’s bucket.

```powershell
scoop bucket add tinta https://github.com/oipoistar/scoop-bucket
scoop install tinta
```

## Features

- **Read** with a live table of contents, folding sections and search across tabs and folders.
- **Write** directly on the rendered page or edit Markdown beside a synchronized preview.
- **Review** passages with inline notes and copy the feedback for a coding agent.
- **Map ideas** with Mermaid diagrams or connect Markdown notes on a [Sheet](docs/sheets.md).
- **Export** equations, citations, tables and diagrams to PDF, HTML or Word.

## Performance

| | Tinta | Typora | Obsidian | VS Code |
| --- | --- | --- | --- | --- |
| Startup | **62.6 ms** | ~1.5 s | ~3 s | ~2 s |
| App size | **5.4 MB** | ~90 MB | ~250 MB | ~350 MB |
| Runtime | **Native Direct2D** | Electron | Electron | Electron |

Tinta’s [startup time](tests/reader-memory-validation.md#speed-checks) is the median
time to the first visible frame across 11 launches of a short note on Windows x64
(Ryzen 9 9950X). App size refers to Tinta’s portable executable. The other apps’ figures
are [earlier estimates](https://github.com/oipoistar/tinta/blob/b9f4708fc46b32461b9f760fd9ddd835d46d4ea2/README.md#why-tinta)
and were not measured in this test.

## Usage

Drop a file onto Tinta or run it from the folder containing `tinta.exe`.

```powershell
.\tinta.exe "meeting notes.md"
.\tinta.exe diagram.mmd
.\tinta.exe --new
.\tinta.exe --read-only "meeting notes.md"
.\tinta.exe -l document.md    # Light theme
.\tinta.exe -s document.md    # Show statistics
```

## File association

On first launch, Tinta offers to open **Windows Settings → Apps → Default apps**.
Choose Tinta for `.md`, `.markdown`, `.mmd`, `.puml` or `.plantuml`.
To register the portable executable later, run the following from its folder.

```powershell
.\tinta.exe /register
```

## Building

On Windows, install Visual Studio 2022 or later with the C++ desktop tools,
Git and CMake 3.22 or later. Run these commands from the repository root.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --target tinta
```

CMake fetches [MD4C](https://github.com/mity/md4c), [RE2](https://github.com/google/re2) and
[Abseil](https://github.com/abseil/abseil-cpp) during configuration.
The executable is `build\Release\tinta.exe`. On an Arm64 PC, use `-A ARM64`.

## License

[MIT](LICENSE)

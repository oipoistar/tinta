# The interface in a face of your own (#343)

Tinta's own text (tabs, menus, the contents and folder panels, Settings, the
start page, the find bar's labels) is set in Segoe UI. `settings.ini` can
name another installed face for it:

```ini
[Settings]
uiFont=Georgia
```

## Try it

1. Close every Tinta window.
2. Open `settings.ini` (Settings → General → Configuration files, or
   `%APPDATA%\Tinta\settings.ini`) and add the `uiFont=` line above.
3. Start Tinta with this file. The tab's name, the **+** beside it, the
   menu under the icon and Settings (`Ctrl+,`) are in Georgia.
4. Take the line out again, or name a face that is not installed
   (`uiFont=No Such Face`): the interface is back in Segoe UI.

| In the interface's face | Not in it |
|---|---|
| tab names and menus | this page: its face is the theme's |
| contents and folder panels | code, here and in the editor |
| Settings and its descriptions | the find field's text, in the page's face |
| the start page | the editor rail's **B**, *I* and `</>` buttons, which are drawn letters |

## With a Chinese interface

Under 简体中文, 繁體中文, 日本語 or 한국어 the interface's Chinese,
Japanese and Korean letters are drawn in that language's face (Microsoft
YaHei UI and the others, #254). With `uiFont=` naming a face that has those
letters itself, that face draws them: one face for the whole window.

> A face that has no letter for something (an arrow, a check mark, Chinese
> in a Latin face) leaves it to the fallback, as Segoe UI does.

- The page keeps its own fonts: `font=` in `themes.ini`, a CSS theme's
  `font-family`, and `cjkFont=` and `mathFont=` beside `uiFont=`.
- The setting is read when Tinta starts.

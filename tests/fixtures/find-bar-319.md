# 初始条件 and the find bar

Open this page, press `E` for the editor and `Ctrl+F`, and type 初始 into
the find bar. The word stands on the same line as the count at the bar's
right end, whatever face draws it, and no part of it is cut off. Then drag
over the words under the bar: with the bar open a drag still selects.

Set `cjkFont=` in `settings.ini` to a face of your own (SimSun, a face
with tall lines such as Microsoft JhengHei) and look again.

## 初始 in running text

轴对称无旋流时 $\partial_\theta=0,u_\theta=0$，但积分测度不是平面二维，
初始速度由实际面面积确定。The initial value 初始 appears in **bold 初始**,
in *italic 初始*, in a [link to 初始](#初始-in-running-text) and in `初始`.

$$dV=r\,dr\,d\theta\,dy,\qquad dA_{\rm rev}=2\pi r\,ds$$

> 当前网格是 $\Delta\theta=5^\circ$、周向一个单元的 wedge。初始网格不变。

| Script   | Word    | Meaning         |
|----------|---------|-----------------|
| Chinese  | 初始    | initial         |
| Japanese | かな    | kana            |
| Korean   | 한국어  | Korean          |
| Hindi    | नमस्ते  | hello           |
| Thai     | สวัสดี  | hello           |
| Burmese  | မြန်မာ  | Myanmar         |
| Javanese | ꦗꦮ      | Java            |
| Latin    | Initial | the plain case  |

### 保留与省略

1. A first item with 初始 and H~2~O
2. A second with x^2^ and ==marked 初始==
   - nested: かな, 한국어, नमस्ते
   - [x] done: สวัสดี
   - [ ] open: မြန်မာ and ꦗꦮ

```cpp
// 初始 in code
int initial = 0;  // Initial
```

A last paragraph of plain words to drag over: the quick brown fox jumps
over the lazy dog, and the initial 初始 value closes the page.

## Find in a selection (#366)

Leave this plum outside. Select the three words inside **plum pear plum**.
Press Ctrl+F and
search for plum. Only these two matches should be marked. Clear
Selection to include the next plum and the one in this paragraph.

## Regex search and replacement

Turn on regex in Find and search for `ticket-(\d+)`.
Replace with `issue-$1` in the selected list.

- **Ticket-17** in bold
- [ticket-205](https://example.com) in a link
- `ticket-9` in code

> Ticket-1000 is outside the list.

<a HREF = 'https://example.com' title="Example">Visit the example</a>

## Repeated replacements in a selection

Select the first pair and remove the newline with Ctrl+H and the regex `\n`.
Select the second pair with Replace still open. Only that pair should change.

First line
Second line

Third line
Fourth line

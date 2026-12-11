# Character references &mdash; &copy; Tinta (#352)

A table of contents indented with em spaces, as in the report:

| Chapter | Page |
| --- | ---: |
| [5. Development](#ch5) | 12 |
| &emsp;[5.1 Design](#ch5-1) | 13 |
| &emsp;&emsp;[5.1.1 *Notes*](#ch5-1-1) | 14 |
| &emsp;[5.2 Implementation](#ch5-2) | 17 |

## Spaces

A&emsp;B (em space)

A&ensp;B (en space)

A&nbsp;B (no-break space)

A&thinsp;B (thin space)

A&hairsp;B (hair space)

A&numsp;B (figure space)

A&#8195;B (decimal em space)

A&#x2003;B (hex em space)

## Signs

&copy; 2026, &reg; and &trade; &mdash; &hellip; &ndash; &laquo;quoted&raquo; &bull; 25&deg;C &euro;10 &pound;5 &sect;3 &para;

Arrows: &larr; &rarr; &harr; &uarr; &darr; &rArr;

Math: 3 &times; 4 &ne; 11, 8 &divide; 2 &le; 5, x &ge; 0, &plusmn;1, &infin;, &sum;, &radic;2

Greek: &alpha; &beta; &gamma; &delta; &pi; &Omega;

Two code points: &NotEqualTilde;

## In other places

- **Bold &copy;** and *italic &rarr;*
- [A link &mdash; with a dash](#ch5)
- A nested list:
  1. &emsp;indented item

> A quote &laquo;with guillemets&raquo; &mdash; and an em space:&emsp;here.

## Left as written

Unknown name: &foo; and &copyx; stay as typed. A bare & stays too.

Invalid numbers become U+FFFD: &#0; &#xD800; &#1114112;

A number is text, not a mark: &#61;&#61;not highlighted&#61;&#61; and &#126;&#126;not struck&#126;&#126;

Inline code is not decoded: `&copy; &emsp;`

```text
&copy; &emsp; &#8195; in a fenced block stay as typed
```

<table><tr><td>&emsp;raw HTML &copy; &rarr;</td></tr></table>

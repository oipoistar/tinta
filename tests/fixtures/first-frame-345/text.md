---
title: The first frame
author: A. Reader
tags: [text, tables, code]
---

# The first frame

A paragraph with **bold**, *emphasis*, ***both***, ~~struck~~, ==marked==, `inline code`, a [link](https://example.com), H<sub>2</sub>O, x<sup>2</sup>, <kbd>Ctrl</kbd>+<kbd>P</kbd> and a footnote[^1]. The first frame of a document like this one is painted before Direct2D is loaded. Everything on it has to stand where Direct2D will draw it a moment later: every letter, rule, box and bar.

> A quote over two lines,
> with a [link](https://example.com) and `code` in it.

- A bullet
- Another, with a nested list
  1. Nested one
  2. Nested two
- [x] A task that is done
- [ ] A task that is open

| Left | Centre | Right |
|:-----|:------:|------:|
| a    | b      | 1     |
| c    | d      | 22    |
| e    | f      | 333   |

---

```cpp
// A comment
int main(int argc, char** argv) {
    const char* text = "string";
    return argc > 1 ? 42 : 0;
}
```

Inline math $a^2 + b^2 = c^2$ and an equation of its own:

$$
\frac{-b \pm \sqrt{b^2 - 4ac}}{2a}
$$

Term
: Its definition, in a line of its own.

## A second heading

The first frame of a document like this one is painted before Direct2D is loaded. Everything on it has to stand where Direct2D will draw it a moment later: every letter, rule, box and bar.

### A third heading

1. First
2. Second
3. Third

The first frame of a document like this one is painted before Direct2D is loaded. Everything on it has to stand where Direct2D will draw it a moment later: every letter, rule, box and bar.

#### A fourth heading

The first frame of a document like this one is painted before Direct2D is loaded. Everything on it has to stand where Direct2D will draw it a moment later: every letter, rule, box and bar.

The first frame of a document like this one is painted before Direct2D is loaded. Everything on it has to stand where Direct2D will draw it a moment later: every letter, rule, box and bar.

## The end

The last paragraph, far enough down that the page scrolls.

[^1]: The footnote's text.

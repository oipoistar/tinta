# Code colours in the HTML export (#341)

Export this page as HTML (right-click, **Export as...**) and open the file
in a browser: every block below has the colours it has here, under a
built-in theme, a theme from `themes.ini` and a CSS theme of your own. The
export used to write a block's code as plain text, whatever the theme.

## YAML, as in the report

```yaml
# A comment
service:
  name: "tinta"        # a string and a comment after it
  replicas: 3
  enabled: true
  ports: [8080, 8443]
```

## C++, with a comment over three lines

```cpp
/* A comment that starts here,
   goes on over this line: int not_code = 1;
   and ends here */
#include <vector>
template <typename T>
int count(const std::vector<T>& items) {
    if (items.empty()) return 0;   // a comment with <angle> & ampersand
    return static_cast<int>(items.size()) + 0x1F;
}
```

## Python

```python
def greet(name: str) -> str:
    """A docstring."""
    for i in range(3):
        print(f"Hello, {name}! <{i}> & more")
    return "done"
```

## HTML, whose own signs must stay text

```html
<!-- a comment -->
<a href="https://example.com?a=1&amp;b=2" class="link">A &lt;link&gt;</a>
```

## C#, whose control flow has a colour of its own

```csharp
foreach (var item in items) { if (item == null) continue; total += item.Count; }
```

## A language Tinta has no colours for, and a block with none

```brainfuck
++[>++<-]>. plain text, as before
```

```
no language: plain text, as before <b>not bold</b> & co
```

## Around the blocks

A paragraph with `inline code`, **bold** and a [link](https://example.com),
which keep their own colours.

> A quote with a block inside:
>
> ```js
> const answer = 42; // in a quote
> ```

| Language | Block |
|---|---|
| `yaml` | first |
| `cpp` | second |

1. A list item with a block:

   ```rust
   fn main() { let x: u32 = 7; println!("{}", x); }
   ```

```mermaid
flowchart LR
    A[A diagram] --> B[is still a diagram]
```

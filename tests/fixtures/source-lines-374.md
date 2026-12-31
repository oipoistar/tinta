# Line 1: numbers for list items and lines of code (#374)

Line 3: turn on **Settings → Appearance → Source line numbers**. Everything that
has a number names the line it is on, so the number in the margin and the text
beside it must agree at every width and zoom.

Line 7: from the report, a list that starts here:

1. Line 9, the first item
2. Line 10, the second item, long enough to go over to another row in a narrow window. It keeps the one number, beside its first row, whatever the width of the window is.
3. Line 11, the third item

- Line 13, a bullet with **bold**, *italic* and `code`
  - Line 14, nested
    1. Line 15, nested deeper
    2. Line 16, its neighbour
  - Line 17, back one level
- Line 18, a loose item

  A second paragraph of the item has no number of its own.

- Line 22, after it

- [x] Line 24, a task that is done
- [ ] Line 25, a task that is open

- - Line 27, two lists that start on one line
- ### Line 28, a heading in an item
- 第一行 Line 29，中文的列表项目
- ```text
  Line 31, code in an item
    Line 32, indented

  Line 34, after a blank line
  ```
- Line 36, the item after the code

## Line 38: code

```cpp
// Line 41
int main() {  // Line 42

    return 0;  // Line 44, after a blank line
}  // Line 45
```

```

Line 50 comes after a blank first line, and is itself long enough to wrap in a narrow window, where the rows after its first have no number
	Line 51, after a tab

Line 53
```

~~~python
print("Line 57")
~~~

## Line 60: quotes, tables and diagrams

> Line 62, a quote
>
> - Line 64, a list in it
> - Line 65, its second item
>
> ```js
> const line = "Line 68";
>
> // Line 70
> ```

| Line 73 | A table has the one number |
| --- | --- |
| no number | here |

```mermaid
%% Line 78, one number for a diagram
graph LR
    A[Source] --> B[Page]
```

<ul title="Line 83, one number for the HTML">
<li>An item written in HTML</li>
<li>has no number of its own</li>
</ul>

Line 88, a paragraph with a note[^1], and another[^2].

[^1]: The note is shown at the end of the page, so it has no number here.

    - nor has a list in it

    ```text
    nor its code
    ```

Line 98, after the note.

- Line 100, the last list
-
- Line 102, after an empty item

[^2]: A second note, at the end.

    - without a number too

# Diagram Lightbox Zoom Fixture

This fixture mixes standard Markdown elements with Mermaid diagrams to verify
clicking a rendered diagram (or its hover **Zoom** button) opens the zoomable
lightbox without disturbing surrounding content.

- Click any diagram below to open it in the lightbox.
- Scroll the mouse wheel to zoom around the cursor (`20%` to `1000%`).
- Drag to pan, or use `+` / `-` / `0` / arrow keys and the bottom HUD controls.

| Shortcut / Control | Action |
| :--- | :--- |
| Mouse wheel / `+` / `-` | Zoom in or out |
| `0` / `100%` HUD button | Reset zoom and pan |
| Drag / Arrow keys | Pan diagram |
| `Esc` / `Space` / `×` | Close lightbox |

> Notes and quotes around diagrams should remain selectable as usual.

## Sequence Diagram

```mermaid
sequenceDiagram
    participant User
    participant Tinta
    participant Lightbox
    User->>Tinta: Click diagram or Zoom button
    Tinta->>Lightbox: Rasterize high-DPI bitmap
    User->>Lightbox: Wheel zoom and drag pan
    Lightbox-->>User: Crisp zoomed view
```

## Class Diagram

```mermaid
classDiagram
    class CodeBlockInfo {
        +D2D1_RECT_F bounds
        +wstring codeText
        +bool isDiagram
        +bool isPlantuml
    }
    class Lightbox {
        +ID2D1Bitmap* bitmap
        +float zoom
        +float panX
        +float panY
    }
    CodeBlockInfo ..> Lightbox : opens
```

## Flowchart

```mermaid
flowchart LR
    A[Markdown] --> B{Diagram}
    B -->|Mermaid| C[3x D2D Raster]
    B -->|PlantUML| D[Cached PNG]
    C --> E[Lightbox]
    D --> E
```

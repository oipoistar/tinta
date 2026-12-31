# Scrollbars over a wide table (#372)

Open this file and press **E**: the source sits on the left and the preview on
the right. The table below is wider *and* taller than the preview, so both of
the preview's scrollbars lie over its cells.

1. Scroll until the table fills the preview.
2. Drag the scrollbar along the bottom, then the one on the right. The page
   moves and no cell opens.
3. Click a cell, type a word, and drag a scrollbar. The word stays in the
   source.

> 表格比预览区更宽时，拖动底部的滚动条应该滚动页面，而不是进入单元格编辑。

## Stock list

| No. | Part | Code | Shelf | In stock | On order | Supplier | Supplier code | Last counted | Note |
| ---: | --- | --- | :---: | ---: | ---: | --- | --- | --- | --- |
| 1 | Hinge | `HIN-1007-STEEL` | B2 | 13 | 7 | Contoso | `SUPPLIER-20031` | 2026-02-02 | Reorder *soon* |
| 2 | Spacer | `SPA-1014-STEEL` | C3 | 26 | 14 | 北方五金 | `SUPPLIER-20062` | 2026-03-03 | See [notes](#notes) |
| 3 | Washer | `WAS-1021-STEEL` | D4 | 39 | 21 | Northwind | `SUPPLIER-20093` | 2026-04-04 |  |
| 4 | Clamp | `CLA-1028-STEEL` | A5 | 52 | 28 | Contoso | `SUPPLIER-20124` | 2026-05-05 | Reorder *soon* |
| 5 | **Bushing** | `BUS-1035-STEEL` | B6 | 65 | 35 | 北方五金 | `SUPPLIER-20155` | 2026-06-06 | See [notes](#notes) |
| 6 | Knob | `KNO-1042-STEEL` | C7 | 78 | 2 | Northwind | `SUPPLIER-20186` | 2026-07-07 |  |
| 7 | Latch | `LAT-1049-STEEL` | D8 | 1 | 9 | Contoso | `SUPPLIER-20217` | 2026-08-08 | Reorder *soon* |
| 8 | Bracket | `BRA-1056-STEEL` | A9 | 14 | 16 | 北方五金 | `SUPPLIER-20248` | 2026-09-09 | See [notes](#notes) |
| 9 | Hinge | `HIN-1063-STEEL` | B1 | 27 | 23 | Northwind | `SUPPLIER-20279` | 2026-10-10 |  |
| 10 | **Spacer** | `SPA-1070-STEEL` | C2 | 40 | 30 | Contoso | `SUPPLIER-20310` | 2026-11-11 | Reorder *soon* |
| 11 | Washer | `WAS-1077-STEEL` | D3 | 53 | 37 | 北方五金 | `SUPPLIER-20341` | 2026-12-12 | See [notes](#notes) |
| 12 | Clamp | `CLA-1084-STEEL` | A4 | 66 | 4 | Northwind | `SUPPLIER-20372` | 2026-01-13 |  |
| 13 | Bushing | `BUS-1091-STEEL` | B5 | 79 | 11 | Contoso | `SUPPLIER-20403` | 2026-02-14 | Reorder *soon* |
| 14 | Knob | `KNO-1098-STEEL` | C6 | 2 | 18 | 北方五金 | `SUPPLIER-20434` | 2026-03-15 | See [notes](#notes) |
| 15 | **Latch** | `LAT-1105-STEEL` | D7 | 15 | 25 | Northwind | `SUPPLIER-20465` | 2026-04-16 |  |
| 16 | Bracket | `BRA-1112-STEEL` | A8 | 28 | 32 | Contoso | `SUPPLIER-20496` | 2026-05-17 | Reorder *soon* |
| 17 | Hinge | `HIN-1119-STEEL` | B9 | 41 | 39 | 北方五金 | `SUPPLIER-20527` | 2026-06-18 | See [notes](#notes) |
| 18 | Spacer | `SPA-1126-STEEL` | C1 | 54 | 6 | Northwind | `SUPPLIER-20558` | 2026-07-19 |  |
| 19 | Washer | `WAS-1133-STEEL` | D2 | 67 | 13 | Contoso | `SUPPLIER-20589` | 2026-08-20 | Reorder *soon* |
| 20 | **Clamp** | `CLA-1140-STEEL` | A3 | 80 | 20 | 北方五金 | `SUPPLIER-20620` | 2026-09-21 | See [notes](#notes) |
| 21 | Bushing | `BUS-1147-STEEL` | B4 | 3 | 27 | Northwind | `SUPPLIER-20651` | 2026-10-22 |  |
| 22 | Knob | `KNO-1154-STEEL` | C5 | 16 | 34 | Contoso | `SUPPLIER-20682` | 2026-11-23 | Reorder *soon* |
| 23 | Latch | `LAT-1161-STEEL` | D6 | 29 | 1 | 北方五金 | `SUPPLIER-20713` | 2026-12-24 | See [notes](#notes) |
| 24 | Bracket | `BRA-1168-STEEL` | A7 | 42 | 8 | Northwind | `SUPPLIER-20744` | 2026-01-25 |  |
| 25 | **Hinge** | `HIN-1175-STEEL` | B8 | 55 | 15 | Contoso | `SUPPLIER-20775` | 2026-02-26 | Reorder *soon* |
| 26 | Spacer | `SPA-1182-STEEL` | C9 | 68 | 22 | 北方五金 | `SUPPLIER-20806` | 2026-03-27 | See [notes](#notes) |
| 27 | Washer | `WAS-1189-STEEL` | D1 | 81 | 29 | Northwind | `SUPPLIER-20837` | 2026-04-01 |  |
| 28 | Clamp | `CLA-1196-STEEL` | A2 | 4 | 36 | Contoso | `SUPPLIER-20868` | 2026-05-02 | Reorder *soon* |
| 29 | Bushing | `BUS-1203-STEEL` | B3 | 17 | 3 | 北方五金 | `SUPPLIER-20899` | 2026-06-03 | See [notes](#notes) |
| 30 | **Knob** | `KNO-1210-STEEL` | C4 | 30 | 10 | Northwind | `SUPPLIER-20930` | 2026-07-04 |  |
| 31 | Latch | `LAT-1217-STEEL` | D5 | 43 | 17 | Contoso | `SUPPLIER-20961` | 2026-08-05 | Reorder *soon* |
| 32 | Bracket | `BRA-1224-STEEL` | A6 | 56 | 24 | 北方五金 | `SUPPLIER-20992` | 2026-09-06 | See [notes](#notes) |
| 33 | Hinge | `HIN-1231-STEEL` | B7 | 69 | 31 | Northwind | `SUPPLIER-21023` | 2026-10-07 |  |
| 34 | Spacer | `SPA-1238-STEEL` | C8 | 82 | 38 | Contoso | `SUPPLIER-21054` | 2026-11-08 | Reorder *soon* |
| 35 | **Washer** | `WAS-1245-STEEL` | D9 | 5 | 5 | 北方五金 | `SUPPLIER-21085` | 2026-12-09 | See [notes](#notes) |
| 36 | Clamp | `CLA-1252-STEEL` | A1 | 18 | 12 | Northwind | `SUPPLIER-21116` | 2026-01-10 |  |
| 37 | Bushing | `BUS-1259-STEEL` | B2 | 31 | 19 | Contoso | `SUPPLIER-21147` | 2026-02-11 | Reorder *soon* |
| 38 | Knob | `KNO-1266-STEEL` | C3 | 44 | 26 | 北方五金 | `SUPPLIER-21178` | 2026-03-12 | See [notes](#notes) |
| 39 | Latch | `LAT-1273-STEEL` | D4 | 57 | 33 | Northwind | `SUPPLIER-21209` | 2026-04-13 |  |
| 40 | **Bracket** | `BRA-1280-STEEL` | A5 | 70 | 0 | Contoso | `SUPPLIER-21240` | 2026-05-14 | Reorder *soon* |

## Notes

- A list item with **bold**, *italic* and `inline code`.
- [ ] Count shelf `D` again.

```cpp
// Code blocks keep their own horizontal scrolling.
int counted = 40;
```

| Small | Table |
| --- | --- |
| fits | the preview |

Paragraph 1 keeps the page long enough to scroll once the table is out of view.

Paragraph 2 keeps the page long enough to scroll once the table is out of view.

Paragraph 3 keeps the page long enough to scroll once the table is out of view.

Paragraph 4 keeps the page long enough to scroll once the table is out of view.

Paragraph 5 keeps the page long enough to scroll once the table is out of view.

Paragraph 6 keeps the page long enough to scroll once the table is out of view.

Paragraph 7 keeps the page long enough to scroll once the table is out of view.

Paragraph 8 keeps the page long enough to scroll once the table is out of view.

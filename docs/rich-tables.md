---
title: Rich tables
nav_order: 4
---

# Rich tables

A cell of a rich table works like a small page. It can hold formatted text, lists, images, links, anchors, Latex formulas and attached files. A cell cannot hold another table, a code box or a table of contents.

![A rich table with a coloured header, bold and italic text, and a link](images/rich-table.png)

## Insert a rich table

1. Choose **Insert > Insert Table** (`Shift+Alt+H`).
2. Set the number of rows and columns.
3. Leave **Rich Table** ticked.
4. Press **OK**.

![The Insert Table window with Rich Table ticked](images/insert-rich-table.png)

If you select something before you insert the table, it goes into the first cell.

**Min Width** and **Min Height** are the smallest size of the cells. A cell grows when its content needs more space.

### Turn a normal table into a rich table

Right-click the table, choose **Edit Table Properties**, tick **Rich Table** and press **OK**.

### Import a CSV file

Tick **Import from CSV File** in the same window and press **OK**, then choose the file. The size of the table comes from the file.

## Edit the cells

Click a cell and type. The toolbar, the **Format** and **Insert** menus and the shortcuts work as they do on the page. Undo and redo work too.

Lists work inside cells. In a list, `Tab` indents an item and `Shift+Tab` moves it back.

![Bulleted, numbered and to-do lists inside table cells](images/table-lists.png)

## Rows and columns

Right-click a cell and use the **Row** and **Column** submenus to add, cut, copy, paste, delete or move them. The same actions are in the **Edit** menu.

![The menu that opens when you right-click a cell](images/table-menu.png)

| Action | Shortcut |
|:--|:--|
| Add a row | `Ctrl+,` |
| Delete the row | `Shift+Alt+Q` |
| Move the row up, down | `Ctrl+Shift+J`, `Ctrl+J` |
| Move the column left, right | `Ctrl+Shift+B`, `Ctrl+Shift+M` |

## Size, alignment, borders and colours

1. Click the cell you want to change. To change a row or a column, click any cell in it.
2. Right-click and choose **Edit Table Properties**.
3. In the section you need, set **Apply to** to **Cell**, **Row**, **Column** or **Table**.
4. Choose the values and press **OK**.

A section stays as it is while its **Apply to** is **None**, so you can change several sections at once.

![The Edit Table Properties window](images/table-properties.png)

| Section | What it changes | Applies to |
|:--|:--|:--|
| Column Width | The smallest width | Column, table |
| Row Height | The smallest height | Row, table |
| Text Alignment | Left, center or right; top, middle or bottom | Cell, row, column, table |
| Text Reflow | Whether long lines wrap | Cell, row, column, table |
| Border | Width and colour | Cell, row, column, table |
| Background | Cell colour | Cell, row, column, table |

For the horizontal alignment of one cell, the toolbar has three buttons:

![The three cell alignment buttons in the toolbar](images/cell-align-buttons.png)

## Export

[PDF and HTML export](export-and-interface.md#export-to-pdf-and-html) keep the formatting, sizes and alignment of rich tables. **Table Export**, in the menu of the table, saves it as a CSV file.

---
title: Export, menus and toolbars
nav_order: 10
---

# Export, menus and toolbars

## Export to PDF and HTML

Choose **File > Export**, then the format. You can export the selected text, the selected node, the node and its subnodes, or the whole tree.

PDF and HTML look like the page in the editor. They keep rich tables, drawing canvases, paragraph alignment and links between nodes.

- **PDF** is always made at 100% size, whatever the zoom. A table that is too wide for the page is made smaller, and the text around it keeps its size.
- **HTML** uses the page and code colours from your preferences. The page with the tree shows the node icons.

You can also export to plain text, or to another CherryTree document.

{: .note }
The content of locked [password-protected areas](password-protection.md) is left out. Unlock them first if you need it.

An export to a SQLite document (`.ctbx` or `.ctxx`) is different. An area that you export with its subnodes stays protected with the same password, also when it is locked. The page of an unlocked area on its own, or a node from inside the area, is exported **without encryption**. CherryTree asks you first.

When the export has content of an **unlocked** area, CherryTree asks you first, as the exported files are not encrypted. **No** exports nothing. Print and the CSV file of a table ask the same.

### Export from the command line

```sh
cherrytree-docmodel notes.ctbx --export_to_pdf_dir ~/export
cherrytree-docmodel notes.ctbx --export_to_html_dir ~/export
cherrytree-docmodel notes.ctbx --export_to_txt_dir ~/export
```

Add `--export_overwrite` to replace files that already exist. For all the options, run `cherrytree-docmodel --help`. Password-protected areas are always locked here, so their content is left out.

## Import

**File > Import** adds the nodes of other documents and files. `Ctrl+Z` takes back an import as one step.

Links between the nodes of another CherryTree document go to the imported nodes. A link to a node that was not imported is removed, and its text stays.

HTML and Markdown files can have pictures beside them: they are imported too. If files or pictures could not be read, a message at the end names them.

## Change the menus

Open the preferences (`Shift+Alt+P`) and go to the **Menu Bar** page. Choose a menu at the top. Then:

- press **+** to add an action, a separator or a submenu;
- press **-** to remove the selected line;
- drag a line to move it;
- use the arrows at the top to change the order of the menus;
- press the button at the bottom right to go back to the default menus.

![The Menu Bar page in Preferences](images/menu-bar-preferences.png)

**Context Menus** works the same way for the menus that open with a right-click. There is one for each kind of thing: node, text, link, image, table cell and others.

![The Context Menus page in Preferences](images/context-menus-preferences.png)

### Move nodes to a favourite place

You can add an item that moves the selected node to a place you use often, such as an "Archive" node:

1. In **Context Menus**, choose **Node** and press **+**.
2. Choose **Move to Parent**.
3. Select the node to move things to.

## Change the toolbar and shortcuts

**Toolbar** and **Keyboard Shortcuts**, in Preferences, let you choose the buttons and the keys.

## Status bar and header bar

The status bar shows the cursor position, node ID, node type, dates and zoom. The header bar, above the page, shows the node name and buttons for the last nodes you visited. It is hidden until you turn it on.

You can change both in **Preferences > Interface**:

| Setting | What it does |
|:--|:--|
| Enable Word Count, Node Size, Subnodes Count in Statusbar | Adds each of these to the status bar |
| Show Node Name Header | Shows or hides the header bar |
| Last Visited Nodes on Node Name Header | How many buttons to show |
| Auto-Size Last Visited Node Buttons to Fit Name | Makes each button as wide as the name |
| Last Visited Nodes as History | Shows the nodes in the order you visited them, with repeats |
| Header Bar Full Window Width | Makes the bar cover the tree as well as the page |

## Code boxes

The width and the height of a code box can fit its content, stay fixed, or follow the preferences. Right-click the code box and choose **Change CodeBox Properties** (`Shift+Alt+U`).

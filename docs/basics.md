---
title: Basics
nav_order: 2
---

# Basics

This page is a short introduction. For the features that come from the original application, see the [original CherryTree manual](https://www.giuspen.net/cherrytreemanual/). It describes an older version (0.38.9), so some menus and windows look different.

## Nodes

Each page is a **node** in the tree on the left. A node can have subnodes.

| To do this | Use |
|:--|:--|
| Add a node at the same level | **Tree > Add Node** (`Ctrl+N`) |
| Add a node inside the selected one | **Tree > Add Subnode** (`Ctrl+Shift+N`) |
| Change the name, icon, colour or type | **Tree > Change Node Properties** (`F2`) |
| Move the selected node | `Shift+Alt+arrow keys`, or drag it |
| Go back or forward between visited nodes | `Alt+Left`, `Alt+Right` |

A node has one of three types, which you choose when you add it:

- **Rich Text**: formatted text and objects such as images and tables. The features in this help need this type.
- **Plain Text**: text only.
- **Automatic Syntax Highlighting**: source code, coloured for the language you choose.

Long lines in a node wrap when **Wrap Lines** is ticked in its properties.

![A page with formatted text, a to-do list and a nested list](images/basics-page.png)

## Text formatting

Select the text, then use the toolbar, the **Format** menu or a shortcut.

| Format | Shortcut |
|:--|:--|
| Bold, italic, underline, strikethrough | `Ctrl+B`, `Ctrl+I`, `Ctrl+U`, `Ctrl+E` |
| Headings 1 to 6 | `Ctrl+1` to `Ctrl+6` |
| Monospace | `Ctrl+M` |
| Text colour, background colour | `Shift+Alt+F`, `Shift+Alt+B` |
| Bulleted, numbered, to-do list | `Shift+Alt+L`, `Shift+Alt+N`, `Shift+Alt+T` |
| Remove the formatting | `Ctrl+Shift+R` |

In a list, press `Tab` to indent an item and `Shift+Tab` to move it back.

## Objects

The **Insert** menu adds these objects at the cursor:

| Object | Shortcut |
|:--|:--|
| Image | `Shift+Alt+I`, or paste it |
| Table | `Shift+Alt+H` (see [Rich tables](rich-tables.md)) |
| CodeBox, a box of code or plain text | `Shift+Alt+D` |
| Latex formula | `Shift+Alt+G` |
| Attached file | `Shift+Alt+E` |
| Link to a website, file, folder or node | `Ctrl+L` |
| Drawing canvas | `Shift+Alt+Y` (see [Drawing canvases](drawing-canvases.md)) |

The menu also has a horizontal line, emoji, special characters, a timestamp and a table of contents.

Right-click an object to see its properties and actions. In **Image Properties** you can set the size in pixels or as a percentage, and keep the proportions with **Lock aspect ratio**.

## Search

| To search in | Use |
|:--|:--|
| The current node | `Ctrl+F` |
| Several nodes, or the whole tree | `Ctrl+Shift+F` |
| Node names and tags | `Ctrl+T` |
| The current node, and replace | `Ctrl+H` |

`F3` goes to the next match and `F4` to the previous one. `Ctrl+Shift+P` opens the command palette, where you can find any action by name.

## Zoom

Hold `Ctrl` and turn the mouse wheel, or press `Ctrl++` and `Ctrl+-`. Text, images, tables and code boxes change size together. `Ctrl+0` goes back to 100%. The current zoom is at the right end of the status bar.

## Preferences

Open the preferences with `Shift+Alt+P`, or with **File > Preferences > Preferences**. In this help, **Preferences > Timeline** means the Timeline page of that window.

## Saving

`Ctrl+S` saves the document. It is also saved automatically every 10 minutes when something has changed. You can change this, and the number of backup copies to keep, in **Preferences > Miscellaneous**.

When you log out or shut down the computer, CherryTree saves your changes without asking. A document that has no file yet, or that CherryTree does not save by itself, goes into a new file with `_rescued_` in its name, in the folder that **File > Preferences > Open Preferences Directory** shows. CherryTree opens that file at the next start, and a message shows its path. If the document has a file of its own, the message shows that path too, because the original file does not have your last changes. The message comes at each start until you use **Save As** to give the new file a name and a place.

If there was more than one such document, only one opens. The message also names the new files of the others, one time.

To choose the file format, see [Opening existing notes](existing-notes.md#file-formats).

# CherryTree DocModel

CherryTree DocModel is a fork of [CherryTree](https://github.com/giuspen/cherrytree), the hierarchical note-taking application by Giuseppe Penone and Evgenii Gurianov. It is currently based on CherryTree 1.7.4, and it installs next to the original as a separate application with a purple icon.

## Why this fork exists

I have used CherryTree since 2018, when I moved from Windows to Linux and could no longer use OneNote. CherryTree was the replacement I chose, but I missed being able to organise charts and screenshots inside tables.

When I tried to add that, undo and redo got in the way. CherryTree saved a full copy of the node for each undo step, which did not work well with tables whose cells hold formatted text and images. So I first updated the app architecture to use **command, observer, and document model/viewer patterns**:

- **Document model/viewer:** the document is kept in its own model, and the editor window is a view of it.
- **Command:** each edit is recorded as a small command that can be undone and redone.
- **Observer:** when undo or redo changes the model, the view is told and updates itself.

This is where the name "DocModel" comes from, and the features below are built on it. [ARCHITECTURE_CHANGES.md](ARCHITECTURE_CHANGES.md) explains the design and its trade-offs.

The fork is developed with Claude Code and has a large set of automated tests, including tests of the user interface.

## What it adds

- **Rich tables:** formatted text, images, links and formulas inside cells, with cell borders, colours and alignment
- **Undo and redo** for text, objects, tables, drawings and tree changes, with a list of steps to choose from
- **Drawing canvases:** shapes, arrows, curves and text drawn over the page
- **Text search in images (OCR)**, done on your computer
- **Password-protected areas** for parts of the tree
- **Timeline** of recent edits that can be replayed
- **AI agent access:** optional, for agents such as Claude Code; it asks before anything is deleted
- **Improved PDF and HTML export**, and configurable menus and toolbars

## Before you open your notes

CherryTree DocModel opens existing CherryTree documents. Use **Save As** first to make a copy in its own format (such as `.ctbx`), because a normal save writes to the original file. The original CherryTree does not support the new features.

## Download

Packages for Debian and Ubuntu (`.deb`), an AppImage for other Linux distributions, an installer for 64-bit Windows and an app for Macs with an Apple processor (macOS 15 or later) are on the [releases page](https://github.com/martinakos/cherrytree-docmodel/releases).

---

# Original CherryTree README

> Everything from here on comes from the README of the [original CherryTree project](https://github.com/giuspen/cherrytree), and "me" means its author, Giuseppe Penone. The features listed are also in this fork. For the fork, the command examples use its program name, `cherrytree-docmodel`, and the sections about the original project's downloads and Windows code signing are left out.

A hierarchical note taking application, featuring rich text and syntax highlighting, storing data in either a single file (xml or sqlite) or multiple files and directories.
The project home page is [giuspen.net/cherrytree](https://www.giuspen.net/cherrytree/).

Written by Giuseppe Penone (aka giuspen) and Evgenii Gurianov (aka txe).

![Cherrytree main window with text](docs/cherrytree-main_window_text.png)

## Features
- Rich text (foreground color, background color, bold, italic, underline, strikethrough, small, h1, h2, h3, h4, h5, h6, subscript, superscript, monospace)
- Syntax highlighting supporting several programming languages
- Images handling: insertion in the text, edit (resize/rotate), save as png file
- Latex math equations rendering
- Embedded files handling: insertion in the text, save to disk
- Multi-level lists handling (bulleted, numbered, to-do and switch between them, multiline with shift+enter)
- Simple tables handling (cells with plain text), cut/copy/paste row, import/export as csv file
- Codeboxes handling: boxes of plain text (optionally with syntax highlighting) into rich text, import/export as text file
- Execution of the code for code nodes and codeboxes; the terminal and the command per syntax highlighting is configurable in the preferences dialog; an embedded terminal is available on linux and mac os
- Alignment of text, images, tables and codeboxes (left/center/right/fill)
- Hyperlinks associated to text and images (links to webpages, links to nodes/nodes + anchors, links to files, links to folders)
- Spell check (using [gspell](https://gitlab.gnome.org/GNOME/gspell))
- Intra application copy/paste: supported single images, single codeboxes, single tables and a compound selection of rich text, images, codeboxes and tables
- Cross application copy/paste (tested with libreoffice and gmail): supported single images, single codeboxes, single tables and a compound selection of rich text, images, codeboxes and tables
- Copying a list of files from the file manager and pasting in cherrytree will create a list of links to files, images are recognized and inserted in the text
- Print & save as pdf file of a selection / node / node and subnodes / the whole tree
- Export to html of a selection / node / node and subnodes / the whole tree
- Export to plain text of a selection / node / node and subnodes / the whole tree
- Toc generation for a node / node and subnodes / the whole tree, based on headers h1, h2, h3, h4, h5, h6 and text sections between headers collapsible
- Find a node, find in selected node, find in selected node and subnodes, find in all nodes
- Replace in nodes names, replace in selected node, replace in selected node and subnodes, replace in all nodes
- Iteration of the latest find, iteration of the latest replace, iteration of the latest applied text formatting
- Import from html file, import from folder of html files
- Import from plain text file, import from folder of plain text files
- Import from basket, cherrytree, epim html, gnote, keepnote, keynote, knowit, mempad, notecase, rednotebook, tomboy, treepad lite, tuxcards, zim
- Export to cherrytree file of a selection / node / node and subnodes / the whole tree
- Password protection (using https://www.7-zip.org/) available only for storage as single file – NOTE: while a cherrytree password protected document is opened, an unprotected copy is extracted to a temporary -folder of the filesystem; this copy is removed when you close cherrytree
- Tree nodes drag and drop
- Automatic link to web page if writing the URL
- Automatic link to node if writing node name surrounded by [[node name]]

## How to build from source code
To build from the source code, please read [BUILDING.md](BUILDING.md).

## Command-line node operations

The existing `--node NAME` (or `-n`) selects a node by name. Use `--node-id ID` (or `-i`) to select a node by its numeric ID:

```sh
cherrytree-docmodel notes.ctb -i 123
```

To duplicate a node and optionally rename the copy:

```sh
cherrytree-docmodel notes.ctb -i 123 --duplicate --name "Copy"
```

Duplication currently requires an unencrypted document (`.ctb`, `.ctd`, or multifile directory) and rejects documents with unsaved changes. On success, stdout contains only the newly created node ID and the exit status is `0`; failures return a nonzero exit status and report the error on stderr. Duplication by node name is not supported.

## Localization
The following languages are supported (if you want to help translate to your language, please write me):

– Arabic (ar, Abdulrahman Karajeh)
– Armenian (hy, Seda Stamboltsyan)
– Bulgarian (bg, Iliya Nikolaev)
– Chinese Simplified (zh_CN, Wang Yu)
– Chinese Traditional (zh_TW, Emer Chen)
– Croatian (hr, Filip Bakula)
– Czech (cs, Pavel Fric)
– Dutch (nl)
– English (en, default)
– Finnish (fi)
– French (fr, Francis Gernet)
– German (de, Mr.Update)
– Greek (el, Asterios Siomos)
– Hindi India (hi_IN)
– Hungarian (hu, Stiener Norbert)
– Italian (it, Vincenzo Reale)
– Japanese (ja, Piyo)
– Kazakh (kk_KZ, Viktor Polyanskiy)
– Kazakh (kk_LA, Latin, Viktor Polyanskiy)
– Korean (ko, Sean Lee)
– Lithuanian (lt)
– Persian (fa, Majid Abri)
– Polish (pl, Mariusz Gasperaniec)
– Portuguese (pt, Rui Santos)
– Portuguese Brazil (pt_BR, Raysa Dutra)
– Romanian (ro, Tudor Sprinceana)
– Russian (ru, Viktor Polyanskiy)
– Slovak (sk, Michal Fusatý)
– Slovenian (sl, Erik Lovrič)
– Spanish (es, MP)
– Swedish (sv, Åke Engelbrektson)
– Tamil (ta, TamilNeram)
– Turkish (tr, Ferhat Aydin)
– Ukrainian (uk, Giuseppe Penone)

## Programming with GTKmm3
https://docs.huihoo.com/gtkmm/programming-with-gtkmm-3/3.17.50/en/

## Third party
- Outstanding third party Android project: https://github.com/FFDA/SourCherry
- Web companion and viewer/editor for CherryTree CTB databases: https://github.com/turkerozturk/SweetCherry
- Experimental fork with Document Model architecture, Rich Tables and more: https://github.com/martinakos/cherrytree
- Enhanced web interface post export to HTML: https://github.com/coregtree/cherrytree-notes-web-interface
- MCP server to search, read and edit CherryTree CTD documents from AI assistants: https://github.com/lucaszarzur/cherrytree-mcp

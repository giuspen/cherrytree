---
title: Password-protected areas
nav_order: 8
---

# Password-protected areas

You can protect one node and all its subnodes with a password. The rest of the document stays open as usual. A document can have several protected areas, each with its own password.

Protected areas need a SQLite document (`.ctbx`). To change the format, use [Save As](existing-notes.md#file-formats).

{: .warning }
If you lose the password, the content cannot be recovered.

## Protect a node

1. Select the node.
2. Choose **Tree > Password Protection > Password Protect Subtree**. This submenu is also in the menu that opens when you right-click the node.
3. Type the password twice and press **OK**.

![The Password Protection submenu](images/protection-menu.png)

![The window where you type the new password](images/protect-dialog.png)

The area stays unlocked after you protect it, until it is locked.

Before you protect a node, read [what is not protected](#what-is-not-protected). Backup copies made earlier still have the content without encryption.

## Lock and unlock

A protected area locks:

- when you close the document;
- when you choose **Lock Protected Areas** (`Ctrl+Shift+L`), which locks every area;
- after 1 minute without activity. Change this in **Preferences > Miscellaneous**, in **Lock Password Protected Areas After**.

When an area is locked, its subnodes disappear from the tree and its page is empty. Select the node and type the password to unlock it.

![A locked node, and the question for its password](images/locked-area.png)

Locking an area removes its steps from the undo list.

## Change or remove the password

Use **Change Subtree Password** or **Remove Password Protection** in the same submenu.

## While an area is locked

- **Search** skips it, and the results tell you so.
- **Export** leaves its content out. You are warned first and can cancel. In an [export to a SQLite document](export-and-interface.md#export-to-pdf-and-html) with the subnodes, the area is included and stays encrypted.
- **Delete** is refused until you unlock it.
- **AI agents** cannot read or change it.
- **Save As** to XML or multiple files is refused. When every area is unlocked it is allowed, after a warning, because the new document will hold the content without encryption.

An area cannot contain another protected area. If you move a node out of an area, you are asked to confirm, because the node is no longer encrypted.

When you add the nodes of another CherryTree document with **File > Import**, the content of its protected areas is left out. You are warned first and can cancel.

## Protected areas in the timeline

If the [timeline](undo-and-timeline.md#timeline) is on, it lists what you do in an area under the name of the protected node, as **Protected** for changes and **Visited** for pages you opened. It does not store the text or the names of the subnodes, and there is nothing to replay.

When you protect a node, the entries it already has in the timeline are replaced in the same way.

## What is not protected

- **The name of the protected node** stays visible in the tree.
- **Backup copies made before you protected the node** contain its content without encryption. They are hidden files next to the document, with names like `.notes.ctbx~`, or in the custom backup folder if you set one. Delete them if you need to.
- **Copies of the timeline file** (`.timeline`) you made before you protected the node, if the timeline was on.
- **Copies made for AI agents**, with names ending in `.agent-backup`, if they were made before you protected the node.

## How the content is encrypted

The content is encrypted with AES-256. The key is made from your password with PBKDF2 (600,000 rounds), and a check value (HMAC-SHA256) detects a wrong password or a changed file.

To encrypt a whole document with one password, use the [encrypted formats](existing-notes.md#file-formats).

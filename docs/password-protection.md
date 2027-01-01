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

Before you protect a node, read [what is not protected](#what-is-not-protected). The backups of the document still have the content without encryption.

## Lock and unlock

A protected area locks:

- when you close the document;
- when you choose **Lock Protected Areas** (`Ctrl+Shift+L`), which locks every area;
- after 5 minutes without activity. Change this in **Preferences > Miscellaneous**, in **Lock Password Protected Areas After**.

Typing, clicking, scrolling and drawing in CherryTree are activity. Moving the mouse alone is not. An area does not lock while a window or a menu of CherryTree is open, while you drag something, or while a search runs. The time counts again from the moment it ends.

When an area is locked, its subnodes disappear from the tree and its page is empty. Click the node and type the password to unlock it.

![A locked node, and the question for its password](images/locked-area.png)

Locking an area removes its steps from the undo list, and the steps that need them. If you deleted the area, or a node that contains it, undo still brings it back. It comes back locked, and CherryTree asks for the password when you click the node.

## Change or remove the password

Use **Change Subtree Password** or **Remove Password Protection** in the same submenu.

## While an area is locked

- **Search** skips it, and the results tell you so. Matches of an earlier search that are inside the area leave the list.
- **Export** leaves its content out. You are warned first and can cancel. In an [export to a SQLite document](export-and-interface.md#export-to-pdf-and-html) with the subnodes, the area is included and stays encrypted. When the area is unlocked, CherryTree asks before it writes the content in files without encryption.
- **Delete** is refused until you unlock it. You can delete a node that contains a locked area: the question names the area, because the nodes that are hidden in it are deleted too.
- **A change to an attached file** that you make in another program waits, and goes into the page after you unlock the area.
- **AI agents** cannot read or change it.
- **Save As** to XML or multiple files is refused. When every area is unlocked it is allowed, after a warning, because the new document will hold the content without encryption.

An area cannot contain another protected area. If you move or copy a node out of an area, you are asked to confirm, because outside the area it is not encrypted.

When you add the nodes of another CherryTree document with **File > Import**, the content of its protected areas is left out. You are warned first and can cancel.

## Protected areas in the timeline

If the [timeline](undo-and-timeline.md#timeline) is on, it lists what you do in an area under the name of the protected node, as **Protected** for changes and **Visited** for pages you opened. It does not store the text or the names of the subnodes, and there is nothing to replay.

When you protect a node, the entries it already has in the timeline are replaced in the same way. If the timeline file cannot be changed at that moment, or is damaged, CherryTree tells you that it can still have the old text, and where it is.

## What is not protected

- **The name of the protected node** stays visible in the tree.
- **The backups of the document** contain the content of the node without encryption if they were made before you protected it. CherryTree offers to delete them: see [below](#backups-from-before-the-protection). They are hidden files next to the document, with names like `.notes.ctbx~`, or in the custom backup folder if you set one.
- **Copies of the timeline file** (`.timeline`) you made before you protected the node, if the timeline was on.
- **Copies made for AI agents**, with names ending in `.agent-backup`, if they were made before you protected the node, or before the first save after that. CherryTree offers to delete them too.
- **Attached files that you open in another program.** CherryTree writes a copy without encryption to the temporary folder of the computer. When the area locks, the copy is deleted, unless another program may still have it open. Then it is deleted when you close the document. If CherryTree crashes, the copy stays there.

### Backups from before the protection

After you protect a node and save the document, CherryTree checks the saved file and looks for backups that still have the content without encryption. If there are any, it tells you how many and where, and asks whether to delete them. It asks once for each new protection. When the document was saved by itself, the question comes the next time you save or close it.

- **No** deletes nothing. You can delete the files yourself later.
- **Yes** deletes only these files. They also have the older versions of your other nodes, so after this there may be no backup until the next save.

CherryTree does not delete other files: copies that you made yourself, a document that you saved under another name, exports, and files named `_rescued_`. It does not find backups in a folder that you no longer use for them.

Deleting a file does not wipe the disk. Special programs can sometimes bring back a deleted file, and copies can also be in the backups of your computer or in a folder that is synchronized.

## How the content is encrypted

The content is encrypted with AES-256. The key is made from your password with PBKDF2 (600,000 rounds), and a check value (HMAC-SHA256) detects a wrong password or a changed file.

To encrypt a whole document with one password, use the [encrypted formats](existing-notes.md#file-formats).

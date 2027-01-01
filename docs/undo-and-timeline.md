---
title: Undo, redo and the timeline
nav_order: 6
---

# Undo, redo and the timeline

Undo reverses your last steps in this session. The timeline is a history of edits that is kept when you close the program, and it shows you changes without altering the document.

## Undo and redo

`Ctrl+Z` undoes the last step and `Ctrl+Y` redoes it.

Undo covers text, formatting, images, code boxes, tables, drawings and changes to the tree, such as adding, moving or deleting a node. There is one list for the whole document, so undo can take you back to another node.

When you type, each word is one step.

### Undo several steps

Press the small arrow beside the undo or redo button to see the list of steps. The newest is at the top. Click a step to undo it and all the steps above it.

![The list of undo steps](images/undo-list.png)

The number in brackets is the ID of the node that was changed. The status bar shows the ID of the current node.

The list keeps the last 100 steps, and it is empty when you open a document.

## Timeline

The timeline lists the edits you made, and can replay each of them. It helps you remember what you were working on.

### Open it

Choose **View > Show/Hide Timeline Panel** (`Shift+F9`).

To stop recording, open the preferences (`Shift+Alt+P`), go to the **Timeline** page and untick **Enable Timeline**.

![The timeline panel on the right side of the window](images/timeline-panel.png)

The newest entry is at the top. Edits made one after another on the same node are grouped, and you can click a group to open it. Undo and redo steps are listed too.

### Replay a change

Click an entry. The program opens the node and switches between the content before and after the change a few times, with the changed part highlighted. Then the node goes back to how it is now. The document is not changed.

![A replay of a box being added to a drawing](images/timeline-replay.gif)

You can scroll the page during a replay, or change its zoom with `Ctrl` and the mouse wheel. The replay stops as soon as you press a key, click somewhere else than on a scroll bar, or use a command, so you can go on working at once.

### Settings

![The Timeline page in Preferences](images/timeline-preferences.png)

| Setting | What it does |
|:--|:--|
| Retention | How many days to keep entries. Only days when you use the program count. 0 keeps them for ever |
| Replay cycles | How many times a replay switches between before and after |
| Highlight Color | The colour of the changed part in a replay |
| Show Node Icons | Shows the icons of the nodes in the list |
| Show Visited Nodes | Also lists the nodes you open, so you can go back to pages you only read |
| Clear Timeline | Deletes the whole history |

### Where it is stored

The timeline is a separate file next to the document, with `.timeline` added to its name. For a multiple-file document, it is `timeline.db` inside the folder. If you copy only the document, the copy has no history.

A problem with this file does not affect the document. If the file cannot be read or written, for example because another program is using it, CherryTree tells you once and tries again at each save. If it is damaged, CherryTree gives it a new name that ends in `.timeline.damaged_` and the date, tells you the name, and starts a new file.

{: .warning }
The timeline file is not encrypted, and it contains text you typed. It does not contain text from [password-protected areas](password-protection.md#protected-areas-in-the-timeline): changes there are listed only as **Protected**. Documents in the encrypted formats (`.ctxx` and `.ctzx`) have no timeline.

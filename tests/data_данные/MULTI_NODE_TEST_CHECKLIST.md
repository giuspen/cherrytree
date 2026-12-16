# Multi-node selection: manual regression checklist

Compare this branch with `master` before merging. Record failures with the
platform, GTK version, document format, exact steps, and whether the same
behavior occurs on `master`. GTK3 is the primary target; GTK4 is a
work-in-progress, so record existing GTK4 limitations separately from new
regressions. A checked box means the expected result was observed.

## Preparation

- [ ] Use a **copy** of a document, not production data. Back it up before
  deletion, format conversion, and storage tests.
- [ ] Run the core checklist on GTK3. Repeat relevant tests on GTK4 where the
  feature is available, and on each platform being released.
- [ ] Copy `MULTI_NODE_TEST_FIXTURE.ctd` and open the copy. It contains this
  sample tree with distinctive contents:

  ```text
  Parent
    A          rich text, image, table, code box; text "only A"
      A-child  text "only A-child"
    B          plain text or code; text "only B"
      B-child  text "only B-child"
    C          rich text; text "only C"
  Other-parent
    D          text "only D"
  ```

  `Other-parent` also contains a shared copy of A and a read-only node.
  `Paging - 30 nodes` provides the paging selection; `Long documents`
  contains two 800-line nodes for the large-layout check. `PDF link repro
  (Windows path)` and `PDF link repro (Unicode Windows path)` contain missing
  ASCII and Unicode Windows file links for PDF export testing. Use disposable
  copies of the fixture for tests that change or delete nodes. Expand the tree
  as needed.
- [ ] Save and reopen the sample once before testing. Note the tree cursor
  (the row used as the target of single-node tree actions) separately from the
  section whose editor currently has focus.

## Basic selection and editor

- [ ] Select one node: the normal single-node editor and existing shortcuts
  work as before.
- [ ] Ctrl-click A and C, then select a range with Shift: the selected rows
  and visible sections agree, and sections appear in **tree order**, regardless
  of click order. Test selecting nodes under different parents.
- [ ] Click an already selected row without modifiers: after release, only
  that row remains selected. Ctrl-click adds/removes a row. Right-click a
  selected row: the multi-selection remains available to the context menu.
- [ ] With tree focus, navigate and change selection using the keyboard;
  tree shortcuts still work. Repeat with the tree preferences **Move Focus to
  Text at Mouse Click** and **Expand Node at Mouse Click** enabled and disabled.
- [ ] Select A and its shared copy: their shared content appears only once.
  Add B to the selection: A's content and B each appear once.
- [ ] Focus A, type a unique marker; focus B and type a different marker.
  Each change appears only in its intended node. Switch between editors and
  tree repeatedly; the header/status and active cursor follow the editor.
- [ ] In each section, exercise typing, text selection, copy/cut/paste,
  formatting, undo/redo, and a search/replace operation. The operation targets
  the focused editor and does not change the other selected node.
- [ ] Edit the image, table, and code box in A while another section is
  selected. Check rendering, context actions, resizing, and keyboard focus;
  no operation affects the other section.
- [ ] Switch repeatedly between multi-selection and single selection,
  including leaving either the previously focused temporary section or the
  other section selected. Verify content, widgets, focus, and editing remain
  correct, with no crash or stale editor.
- [ ] Modify several nodes, save, close, and reopen. All edits, formatting,
  embedded objects, and node identities are preserved in the correct nodes.

## Presentation and large selections

- [ ] In Tree preferences, toggle **Show Node Titles in Multi-Node
  Selection** while multiple nodes are selected. Titles appear/disappear
  immediately; when enabled, check node-name versus hierarchical-path header
  preferences. Reopen preferences/application and check the setting persists.
- [ ] Toggle line numbers and **Scroll Beyond Last Line** with multiple
  sections open. Line numbers apply to all applicable sections; extra
  end-of-document space appears only after the final section. Return to one
  node and confirm its normal scrolling behavior.
- [ ] Check wrapping, font/theme, syntax highlighting, spell checking where
  available, and editable/read-only appearance across different sections.
  Insert and remove multiple lines and verify the layout updates.
- [ ] Select at least 26 distinct nodes. No more than 25 sections are shown on
  a page; Previous/Next navigate pages without losing the tree selection.
  Edit nodes on different pages, return to them, save and reopen: edits persist.
  Batch actions and exports still include selected nodes on other pages.
- [ ] Select several very long nodes, then a selection exceeding one page.
  Inner section scrollbars keep large sections bounded; outer scrolling and
  page controls remain usable. Navigate pages, change selection, and return
  to one node without a crash or obscured content.

## Tree actions and targeting

Unless stated otherwise, batch operations apply to selected **roots**: if a
selected node is inside another selected node's subtree, it is not processed
as a separate root. Start destructive tests from a fresh fixture.

- [ ] Select A and C, then focus the editor for the node that does not carry
  the tree cursor. Use node properties or add a child: the single-target
  operation uses the tree cursor, not the focused editor. Check import's
  current-node parent choice similarly; on GTK4 check the available fallback
  behavior.
- [ ] Select A and C and duplicate nodes. One independent copy of each root
  is created. Repeat with duplicate **including subnodes**: each subtree is
  copied once, including rich content and embedded widgets. Select A together
  with A-child and repeat: A-child is not duplicated as a second root.
- [ ] Copy A and C with their subnodes and paste at another destination,
  including into another open document. Check both subtrees and embedded
  content, ordering, and independence of the copies.
- [ ] Make shared copies of multiple selected roots. Editing one copy updates
  its shared counterpart. Selecting both members of a shared pair displays
  the content once. Delete a shared master while another copy remains:
  surviving shared content and objects remain available after reopening.
- [ ] Select writable nodes with mixed read-only states; toggle read-only.
  All selected data holders take the **opposite of the tree cursor node's
  previous state**. Repeat to reverse it; shared copies remain consistent.
- [ ] Select roots with different syntax types and invoke syntax inheritance:
  each root's descendants inherit that root's syntax, while read-only
  descendants retain their syntax. Verify content and editor behavior after
  switching selection and reopening.
- [ ] Create date nodes from multiple selected roots: each receives the
  expected date hierarchy without duplicates for an already selected
  descendant. Check the existing root-level date action separately.
- [ ] Add and remove bookmarks for multiple selected roots; verify entries
  and navigation. Copy node links for multiple roots, paste into rich text,
  and follow each link; paste into plain text and check all paths are present.
- [ ] Delete A and C: the confirmation identifies the selected roots and
  warns about children. Cancel first and verify nothing changed; then confirm
  and verify their subtrees disappear, while B and D remain. Select A and
  A-child and confirm the subtree is processed once. A selected read-only
  root prevents deletion and leaves the selection intact.
- [ ] Move multiple sibling roots up/down, including nonadjacent siblings and
  top/bottom boundaries: relative order is preserved and the group does not
  move past a boundary. Move right/left and verify hierarchy, selection, and
  content. Selecting roots with different parents should report the common
  parent requirement without changing the tree.
- [ ] Drag multiple selected nodes to a valid destination and verify order,
  subtrees, and selection. Check invalid drops do not corrupt the tree; test
  Shift-drag behavior on GTK3. Change parent for multiple roots; reject a
  selected root or its descendant as the new parent.
- [ ] Sort siblings ascending and descending with selections in different
  sibling groups. Each affected group is sorted; other groups and node
  contents are unchanged. Save and reopen after movement and sorting.

## Export and print

Select A and C, with A-child unselected, then test each available output:
CherryTree, PDF/print, HTML, and plain text. Open the actual output rather
than checking only that a file was created.

- [ ] Export both `PDF link repro` nodes to PDF. The D: targets need not exist.
  To test opening the Unicode C: link on Windows, create
  `C:\foo\bar (résumé).txt` and click the link in the exported PDF.
- [ ] With one row selected, the dialog uses singular **Selected Node Only**
  and **Selected Node and Subnodes**. With multiple rows, it uses plural
  **Selected Nodes Only** and **Selected Nodes and Subnodes**.
- [ ] **Selected Nodes Only** includes A and C in tree order, not A-child,
  B, B-child, or D. Check node names and embedded content where supported.
- [ ] **Selected Nodes and Subnodes** includes A, A-child, and C, but not B,
  B-child, or D. Also select A-child: it must appear only once, not as a
  duplicate subtree. Repeat with roots under different parents.
- [ ] **All the Tree** still includes unselected nodes and subnodes.
  **Selected Text Only** exports only the text selected in the focused
  editor, not selections or full contents from other nodes.
- [ ] Where offered, test include-node-name, new-page, index, single-file and
  multiple-file options. Check ordering, page breaks/index links, and
  generated files. For printing, inspect print preview or a test print.
- [ ] For CherryTree export, reopen the output and verify hierarchy, text,
  formatting, and embedded objects. Exercise SQLite, XML, and multifile
  storage formats where available; also check an encrypted export if used.
- [ ] Cancel each export dialog and verify no unwanted output or data changes.

## Save, lifecycle, and builds

- [ ] Repeat representative editing, batch actions, selection transitions,
  and exports on copies saved as SQLite, XML, and multifile documents. Close
  and reopen each; verify ordering, content, shared nodes, and embedded
  objects. Test encrypted documents if used.
- [ ] Open two documents/windows, switch between them with multi-selections
  active, change preferences, save and close each in both orders. Verify
  changes stay in their respective documents and no window crashes.
- [ ] On Windows, use an MSYS2 UCRT64 terminal at the repository root.
  Run `./build.sh`, then `./build.sh gtk4`, then repeat both: GTK3 uses
  `build/`, GTK4 uses `build-gtk4/`, and switching does not require cleaning
  or recompiling the other configuration. Check each resulting executable.
- [ ] Run all three project test executables for the relevant build as
  described in `AGENTS.md`, including the multi-node integration test.
  Record failures and skips; automated tests complement rather than replace
  the manual checks above.

/*
 * ct_command_bridge.h
 *
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 */

#pragma once

#include "ct_command.h"
#include "ct_document_model.h"
#include "ct_text_commands.h"
#include "ct_widget_commands.h"
#include "ct_node_content.h"
#include <gtkmm.h>
#include <memory>
#include <set>

// Forward declarations
class CtMainWin;
class CtTreeIter;
class CtAnchoredWidget;
class CtRichCell;

// High-level operation currently in progress.
// Replaces five individual boolean flags and makes illegal state combinations
// impossible at the type level.
enum class BridgeOp {
    None,            // idle, normal editing
    CapturingPaste,  // beginPaste..endPaste
    CapturingCut,    // beginCut..endCut
    CapturingFormat, // beginFormatChange..endFormatChange
    TrackingWidget,  // widget focus-in..focus-out
    ExecutingUndo,   // undo() scope
    ExecutingRedo,   // redo() scope
    ExecutingNodeOp, // pushNodeCommand() scope
    Replay,          // timeline replay animation
};

// Bridge class to integrate new command system with existing code
class CtCommandBridge {
public:
    CtCommandBridge(CtMainWin* pMainWin);
    ~CtCommandBridge();

    // Initialize the document model from existing tree
    void initializeFromExistingDocument();

    // Register a subtree (properties only) in the document model. Used when a
    // password protected area is unlocked and its nodes reappear in the tree.
    void registerSubtreeInModel(CtTreeIter ctTreeIter, gint64 parentId);
    // Registers every child of parentIter (root level when invalid) that the
    // model does not know yet. Used after imports, which create GTK rows only.
    void registerNewChildrenInModel(Gtk::TreeModel::iterator parentIter);
    // After an import has put nodes in the tree, behind the numBefore children that parentIter had: one step for the undo.
    // With newIds (the numbers of the nodes in the other document, and the new ones) the links follow the new numbers
    void recordNewNodes(Gtk::TreeModel::iterator parentIter, size_t numBefore, const std::string& description,
                        const std::map<gint64, gint64>* pNewIds = nullptr);

    // Synchronize model with current GTK tree state
    void syncModelFromTree();

    // Get the command manager
    CtCommandManager& getCommandManager() { return _commandManager; }

    // Helper: Execute a command and add to undo stack
    void executeCommand(std::unique_ptr<CtCommand> cmd);

    // Helper: Add command to undo stack without executing (for operations already done)
    void addCommandToStack(std::unique_ptr<CtCommand> cmd);

    // Undo/Redo operations
    // False when there was nothing to do, or when it could not be done. The user is told then
    bool undo();
    bool redo();
    bool canUndo() const;
    bool canRedo() const;

    // Multi-step undo/redo
    void undo(size_t count);
    void redo(size_t count);

    // Get command stack information
    std::vector<std::string> getUndoStackDescriptions() const;
    std::vector<std::string> getRedoStackDescriptions() const;

    // Text editing helpers
    void beginTextEditSession(gint64 nodeId);
    void endTextEditSession();
    void cancelTextEditSession();
    void onCursorMoved();
    // The user may be about to change the text of the page on the screen. From now on it is recorded
    void recordPage();

    // Format change helpers (captures before/after for undo)
    void beginFormatChange(gint64 nodeId, const std::string& formatType);
    void endFormatChange();

    // Apply formatting via model-first path
    void applyFormatV2(
        gint64 nodeId,
        int selStart,
        int selEnd,
        const std::string& attribute,
        const std::string& value,
        int oldCursorPos,
        int newCursorPos);

    // Paste helpers (captures before/after for undo).
    // useSnapshotPath=false: use session-based delta path (same as cut). Only
    //   safe for plain, widget-free text — the delta path captures run
    //   attributes before tags are applied, so formatted runs lose formatting.
    // useSnapshotPath=true (default): use structured snapshot path.
    void beginPaste(gint64 nodeId, bool useSnapshotPath = true);
    void endPaste();

    // Cut helpers (captures before/after for undo)
    void beginCut(gint64 nodeId);
    void endCut();

    // Check if we're in a special operation that should suppress normal text tracking
    bool isSuppressingTextEdits() const {
        return _currentOp == BridgeOp::CapturingPaste
            || _currentOp == BridgeOp::CapturingCut
            || _currentOp == BridgeOp::CapturingFormat
            || _currentOp == BridgeOp::Replay;
    }

    // Check if we're inside an undo or redo operation
    bool isInUndoRedo() const {
        return _currentOp == BridgeOp::ExecutingUndo
            || _currentOp == BridgeOp::ExecutingRedo
            || _currentOp == BridgeOp::ExecutingNodeOp
            || _currentOp == BridgeOp::Replay;
    }

    bool isUndoingOrRedoing() const { return _currentOp == BridgeOp::ExecutingUndo || _currentOp == BridgeOp::ExecutingRedo; }

    // Flash animation: set/clear the Replay bridge op to suppress signal handling
    void beginReplay() { _currentOp = BridgeOp::Replay; }
    void endReplay();
    // The page of the last rebuild is laid out: from now on it can be scrolled
    void endScrollFixup() { _scrollFixupConnection.disconnect(); }

    // What a timeline entry records: a command run, or a command undone or redone
    enum class TimelineStep { Run, Undo, Redo };
    // Create a timeline entry from a command and apply offset shifts to older entries;
    // nameBefore/pathBefore name the node when the command removed it, areaIdBefore is
    // the password protected area it was in before the command
    void createTimelineEntry(CtCommand* cmd, gint64 nodeId, TimelineStep step = TimelineStep::Run,
                             const std::string& nameBefore = "", const std::string& pathBefore = "",
                             gint64 areaIdBefore = 0);

    // The password protected area the node is in, or is the root of; 0 when none
    gint64 _protectedAreaId(gint64 nodeId) const;

    // Execute a node-structure command (add/delete/move/properties).
    // Flushes any active text/widget session first, then executes the command
    // under ExecutingNodeOp so buffer-signal handlers don't capture side-effects.
    void pushNodeCommand(std::unique_ptr<CtCommand> cmd);

    // Widget edit tracking.
    // widget: the specific widget gaining focus (nullptr = unknown, uses XML path).
    //         For CtCodebox: lightweight delta path (text only).
    //         For CtTableHeavy/CtTableLight with row/col: lightweight delta path (cell text).
    //         For unknown widgets or tables without row/col: XML snapshot fallback.
    void beginWidgetEdit(gint64 nodeId, CtAnchoredWidget* widget = nullptr, int row = -1, int col = -1);
    void endWidgetEdit();

    // The text read in an image, given as base64, wherever the image is in the node. It goes into
    // the model and into the cell under edit as it was before, so that it is no change to undo.
    void setImageOcr(gint64 nodeId, const std::string& encodedImage, const std::string& ocrText, const std::string& ocrBoxes);

    // RT-4: Rich cell format support.
    // Returns true when the tracked widget is a CtTableRich cell.
    bool isTrackingRichCell() const;
    // Returns true when the tracked widget has no text formatting: a CtCodebox or a
    // CtTableHeavy/CtTableLight cell.
    bool isTrackingPlainWidget() const;
    // Returns true when the tracked widget is a cell of any type of table.
    bool isTrackingTableCell() const;
    // Returns the GTK buffer of the active rich cell (empty RefPtr if none).
    Glib::RefPtr<Gtk::TextBuffer> getActiveRichCellBuffer();
    // Returns the active CtRichCell pointer, or nullptr if not in a rich cell.
    CtRichCell* getActiveRichCellPtr() const;
    // Call after applying a format tag to the active rich cell's GTK buffer.
    // Captures old→new cell content delta and pushes an EditRichCellCommand.
    void commitRichCellFormatChange(std::string description = "Format text");

    // Flush the rich cell edit session: end the current session, create an
    // EditRichCellCommand with a description built from captured sub-commands
    // (matching main-page undo granularity), and start a new session.
    void flushRichCellSession();

    // Cancel the active rich cell session without creating a command.
    // Use before bulk buffer modifications (e.g. paste) so individual insert
    // signals aren't captured as separate undo entries.
    void cancelRichCellSession();

    // Commit a widget structural modification: create ModifyWidgetDeltaCommand and sync model.
    // Call AFTER modifying the live GTK widget. oldDesc must have been captured BEFORE modification.
    void commitWidgetModification(
        gint64 nodeId,
        int charOffset,
        const CtWidgetDesc& oldDesc,
        const CtWidgetDesc& newDesc,
        const std::string& description);

    // Register a newly created node with the document model
    void registerNewNode(gint64 nodeId, gint64 parentId);

    // Reset all state for a new document (clears undo stacks, model, active session).
    // Must be called whenever a new file is opened so stale undo entries are discarded.
    void resetForNewDocument();

    // Check if bridge is active (model is initialized)
    bool isActive() const { return _active; }

    // Enable/disable the bridge
    void setActive(bool active) { _active = active; }

    // Access to document model (for testing)
    std::shared_ptr<CtDocumentModel> getDocumentModel() const { return _docModel; }

    void setPendingCursorPos(int pos) { _pendingCursorPos = pos; }
    void setPendingScrollPos(double pos) { _pendingScrollPos = pos; }
    // A node that is moved meanwhile is not shown: the change is not of the user
    void setStaysOnPage(bool stays) { _staysOnPage = stays; }
    // The row of the page that is shown is being moved, and the page stays as it is
    bool keepsShownPage() const { return _keepsShownPage; }

    // Apply a rich-cell content change to both the model and the live cell widget
    // in-place, bypassing the full buffer/widget rebuild path. Used by
    // EditRichCellCommand undo/redo to avoid the GTK assertion that triggers
    // when destroying the focused cell text view as part of a rebuild.
    void applyRichCellInPlace(gint64 nodeId,
                              int charOffset,
                              size_t row,
                              size_t col,
                              const CtCellContent& content);

    void setLiveWidgetTsLastSave(gint64 nodeId, int charOffset, gint64 ts);

private:
    // Shared implementation of undo() and redo()
    std::optional<std::pair<int, int>> _getTableCellY(int tableOffset, const std::pair<int, int>& tableCell) const;
    bool _scrollToTableCell(gint64 nodeId, int tableOffset, const std::pair<int, int>& tableCell, double scrollPos);
    bool _undoRedo(bool isUndo);
    bool _undoRedoAndTell(bool isUndo);
    // Whether the step may be undone or redone in the tree and with the protected areas of now.
    // The user is told or asked
    bool _isStepAllowed(const CtCommand& cmd, bool isUndo);

    // Helper to update buffer from XML
    void updateBufferFromXml(Glib::RefPtr<Gtk::TextBuffer> buffer, const Glib::ustring& xml, const std::string& syntax = "custom-colors", const CtTreeIter* treeIter = nullptr);

    // Re-apply cell borders on all rich tables in the given node.
    void _refreshRichTableBorders(gint64 nodeId);

    // Shared implementation for paste/cut begin: flush widget edit, guard against re-entry,
    // snapshot initial structured content.
    void beginXmlCapture(BridgeOp op, gint64 nodeId);

    // Shared implementation for paste/cut end: diff initial vs final, create command.
    void endXmlCapture(const std::string& description);

    // Observer implementation for model changes
    class BridgeObserver : public CtDocumentObserver {
    public:
        BridgeObserver(CtCommandBridge* bridge) : _bridge(bridge) {}

        void onNodeChanged(gint64 nodeId) override;
        void onNodeAdded(gint64 nodeId, gint64 parentId) override;
        void onNodeDeleted(gint64 nodeId) override;
        void onNodeMoved(gint64 nodeId, gint64 newParentId, int newPosition) override;
        void onTreeStructureChanged() override;
        void onNodePropertiesChanged(gint64 nodeId,
                                     const CtNodeProps& oldProps,
                                     const CtNodeProps& newProps) override;
        void onNodeDrawingChanged(gint64 nodeId) override;

    private:
        // Named helper replacing the inline lambda in onNodeChanged
        void buildBufferForNode(gint64 nodeId,
                                const CtNodeContent& content,
                                const Glib::RefPtr<Gtk::TextBuffer>& buf,
                                CtTreeIter& iter,
                                bool attachToView = true);

        CtCommandBridge* _bridge;

        // onNodeChanged state: nodes already rebuilt during the current
        // undo/redo (keyed by _bridge->_undoRedoGeneration) and a reentrancy
        // guard. Per observer, so several windows do not share them.
        std::set<gint64> _nodesUpdatedThisUndoRedo;
        int _lastUndoRedoGeneration{-1};
        bool _inOnNodeChanged{false};
    };

    CtMainWin* _pMainWin;
    std::shared_ptr<CtDocumentModel> _docModel;
    CtCommandManager _commandManager;
    std::unique_ptr<CtTextEditSession> _editSession;
    std::unique_ptr<CtTextEditSession> _richCellSession;  // per-word signal capture on rich cell buffer
    std::unique_ptr<BridgeObserver> _observer;
    bool _active;

    // Current high-level operation (replaces five individual booleans)
    BridgeOp _currentOp{BridgeOp::None};

    // True only while a command's execute/undo/redo runs (so the observer
    // can distinguish replay from the gap before session restart).
    bool _inCommandExecution{false};

    // Why the last undo or redo was not done. The user was told already when a protected area is the reason
    enum class StepRefusal { None, OtherText, OtherNodes, Told };
    StepRefusal _stepRefusal{StepRefusal::None};

    // Format change tracking
    gint64 _formatChangeNodeId{0};
    std::string _captureFormatType;
    int _formatChangeOldCursorPos{-1};
    int _formatChangeNewCursorPos{-1};

    // Widget edit tracking (focus-in / focus-out snapshot approach)
    // _widgetEditNodeId != 0 serves as the "tracking" guard (replaces _trackingWidgetEdit)
    gint64 _widgetEditNodeId{0};
    CtNodeContent _widgetEditInitialContent;
    int _widgetEditOldCursorPos{-1};
    double _widgetEditOldScrollPos{-1.0};
    // Widget delta path (active when _widgetEditCharOffset != -1)
    // _widgetEditRow >= 0 means table delta (vs codebox delta)
    int _widgetEditCharOffset{-1};
    int _widgetEditRow{-1};
    int _widgetEditCol{-1};
    std::string _widgetEditOldContent;       // codebox: UTF-8 text; plain table cell: UTF-8 raw bytes
    CtCellContent _widgetEditOldCellContent; // rich table cell: structured content snapshot
    bool _widgetEditIsRichCell{false};       // true when the tracked widget is a CtTableRich cell

    // Unified paste/cut capture fields (shared between CapturingPaste and CapturingCut)
    gint64 _captureNodeId{0};
    CtNodeContent _captureInitialContent;
    int _captureOldCursorPos{-1};
    int _captureNewCursorPos{-1};

    // Cursor and scroll position restoration after undo/redo (consumed by observer in onNodeChanged).
    // Restoring scroll synchronously in the observer prevents the view from flashing to
    // the top of the node between the buffer rebuild and the deferred idle callback.
    int _pendingCursorPos{-1};
    double _pendingScrollPos{-1.0};

    // Connection that keeps restoring scroll as widget layout changes vadjustment bounds.
    // Connected during buffer rebuild in onNodeChanged, disconnected by the idle callback.
    sigc::connection _scrollFixupConnection;

    // Deferred cursor/scroll restore scheduled by _undoRedo; disconnected in
    // the destructor because the callback dereferences this bridge.
    sigc::connection _scrollRestoreConnection;
    // Keeps a changed table cell on the screen while its table gets its height (see _scrollToTableCell)
    sigc::connection _scrollFollowConnection;

    // Scroll position captured at beginTextEditSession (before-edit state)
    double _sessionScrollPosOld{-1.0};

    // Generation counter to distinguish separate undo/redo operations
    int _undoRedoGeneration{0};

    // When true, the next beginTextEditSession skips the buffer→model re-sync.
    bool _skipNextModelSync{false};

    // When set to a node id, the next BridgeObserver::onNodeChanged for that
    // node skips the full buffer rebuild — used by applyRichCellInPlace which
    // updates the live cell widget directly.
    gint64 _skipNextRebuildNodeId{-1};

    // The last command, undo or redo has put nodes in the tree, that have no number among their siblings yet
    bool _areNodesAdded{false};
    void _numberAddedNodes();
    bool _staysOnPage{false};
    bool _keepsShownPage{false};

    // Node ID whose model was last kept in sync by a clean session end.
    // When beginTextEditSession is called for the same node, the expensive
    // re-sync is skipped because delta commands already maintained the model.
    // Reset to -1 whenever sync can't be guaranteed
    // (widget edits, paste/cut, format changes, node switches).
    gint64 _lastSyncedNodeId{-1};
};

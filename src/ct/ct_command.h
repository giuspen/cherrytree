/*
 * ct_command.h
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

#include <set>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <vector>
#include <string>
#include <glibmm/ustring.h>

class CtDocumentModel;

// Base class for all commands in the command pattern
class CtCommand {
public:
    virtual ~CtCommand() = default;

    // Execute the command (performs the action)
    virtual void execute() = 0;

    // Undo the command (reverses the action)
    virtual void undo() = 0;

    // Redo the command (default: same as execute)
    virtual void redo() { execute(); }

    // Get human-readable description for debugging/UI
    virtual std::string getDescription() const = 0;

    // Node and cursor accessors — default to "unknown"; override in concrete commands
    virtual gint64 getNodeId() const { return -1; }
    virtual int getOldCursorPos() const { return -1; }
    virtual int getNewCursorPos() const { return -1; }

    // Scroll position for undo/redo restoration (-1.0 = not captured)
    virtual double getOldScrollPos() const { return -1.0; }
    virtual double getNewScrollPos() const { return -1.0; }

    // Drawing canvas index (-1 = not a drawing command)
    virtual int getDrawingCanvasIdx() const { return -1; }

    // Row and column of the table cell the command changes (-1 = not a cell command)
    virtual std::pair<int, int> getTableCell() const { return {-1, -1}; }

    // Every node this command touches. The default covers the single node
    // commands; CompoundCommand adds the nodes of the commands it holds.
    virtual void collectNodeIds(std::set<gint64>& rNodeIds) const {
        const gint64 nodeId = getNodeId();
        if (nodeId > 0) rNodeIds.insert(nodeId);
    }
    // Also the parents and the subnodes: all the nodes that it puts back or removes, and where
    virtual void collectNeededNodeIds(std::set<gint64>& rNodeIds) const { collectNodeIds(rNodeIds); }
    // Timeline position accessors
    virtual std::string getActionType() const { return ""; }
    virtual int getRegionOffset() const { return -1; }
    virtual int getRegionLength() const { return 0; }
    virtual int getCanvasIndex() const { return -1; }

    // Serialize delta data for timeline replay
    virtual std::string serializeDelta() const { return ""; }

    // Offset shift extraction for timeline offset correction
    struct OffsetShift { int offset; int delta; };
    virtual void appendShifts(std::vector<OffsetShift>& /*log*/, bool /*isUndo*/) const {}
    // Where an offset ends up after the shifts; negative offsets (no position) are kept
    static int applyOffsetShifts(int offset, const std::vector<OffsetShift>& shifts);
};

// Compound command that groups multiple commands together
// Useful for operations that should undo/redo as a single unit
class CompoundCommand : public CtCommand {
public:
    explicit CompoundCommand(const std::string& description);

    void addCommand(std::unique_ptr<CtCommand> cmd);
    void execute() override;
    void undo() override;
    void redo() override;
    std::string getDescription() const override;

    bool isEmpty() const { return _commands.empty(); }

    // Node and cursor tracking for bridge integration (used by lightweight text commands)
    void setDescription(const std::string& desc) { _description = desc; }
    void setNodeId(int64_t nodeId) { _nodeId = nodeId; }
    void setOldCursorPos(int pos) { _oldCursorPos = pos; }
    void setNewCursorPos(int pos) { _newCursorPos = pos; }
    void setOldScrollPos(double pos) { _oldScrollPos = pos; }
    void setNewScrollPos(double pos) { _newScrollPos = pos; }
    void setDrawingCanvasIdx(int idx) { _drawingCanvasIdx = idx; }
    int64_t getNodeId() const override { return _nodeId; }
    int getOldCursorPos() const override { return _oldCursorPos; }
    int getNewCursorPos() const override { return _newCursorPos; }
    double getOldScrollPos() const override { return _oldScrollPos; }
    double getNewScrollPos() const override { return _newScrollPos; }
    int getDrawingCanvasIdx() const override { return _drawingCanvasIdx; }
    void collectNodeIds(std::set<gint64>& rNodeIds) const override;
    void collectNeededNodeIds(std::set<gint64>& rNodeIds) const override;

    // Document model for notification suppression during delta replay
    void setDocumentModel(std::shared_ptr<CtDocumentModel> model) { _docModel = model; }

    std::string getActionType() const override;
    int getRegionOffset() const override;
    int getRegionLength() const override;
    int getCanvasIndex() const override;
    std::string serializeDelta() const override;
    void appendShifts(std::vector<OffsetShift>& log, bool isUndo) const override;
    const std::vector<std::unique_ptr<CtCommand>>& getCommands() const { return _commands; }

private:
    std::vector<std::unique_ptr<CtCommand>> _commands;
    std::string _description;
    int64_t _nodeId{-1};
    int _oldCursorPos{-1};
    int _newCursorPos{-1};
    double _oldScrollPos{-1.0};
    double _newScrollPos{-1.0};
    int _drawingCanvasIdx{-1};
    std::shared_ptr<CtDocumentModel> _docModel;
};

// Manages undo/redo stacks and command execution
class CtCommandManager {
public:
    CtCommandManager();
    ~CtCommandManager();

    // Execute a command and add it to the undo stack
    // Returns false if it failed: the command is deleted then.
    bool executeCommand(std::unique_ptr<CtCommand> cmd);

    // Add a command to the undo stack without executing it
    // Used for commands that represent changes that already happened
    void addCommandToStack(std::unique_ptr<CtCommand> cmd);

    // Undo the last command. Returns true on success, false if undo failed.
    bool undo();

    // Redo the last undone command. Returns true on success, false if redo failed.
    bool redo();

    // Check if undo/redo is available
    bool canUndo() const;
    bool canRedo() const;
    size_t undoStackSize() const { return _undoStack.size(); }
    size_t redoStackSize() const { return _redoStack.size(); }

    // Get description of next undo/redo action
    std::string getUndoDescription() const;
    std::string getRedoDescription() const;

    // Peek at the next command to be undone/redone (returns nullptr if stack is empty)
    CtCommand* peekUndoCommand() const;
    CtCommand* peekRedoCommand() const;

    // Get descriptions of all commands in the undo/redo stacks
    std::vector<std::string> getUndoStackDescriptions() const;
    std::vector<std::string> getRedoStackDescriptions() const;

    // Undo/Redo multiple commands at once
    void undo(size_t count);
    void redo(size_t count);

    // Clear all history
    void clear();

    // The nodes of all the entries that touch one of these nodes, in both stacks
    std::set<gint64> nodesInCommandsOf(const std::set<gint64>& nodeIds) const;
    // Drop every entry that touches one of these nodes, from both stacks.
    // Used when a password protected area locks: undo must not be able to
    // resurrect the plaintext of nodes that are no longer in the tree.
    // f_isInTree tells whether a node is in the tree now: the entries of the nodes that a
    // dropped entry would have brought back are dropped too.
    // Returns how many entries were dropped.
    size_t purgeCommandsForNodes(std::set<gint64> nodeIds, const std::function<bool(gint64)>& f_isInTree);

    // Set maximum undo stack depth (0 = unlimited)
    void setMaxUndoDepth(size_t depth);
    size_t getMaxUndoDepth() const { return _maxUndoDepth; }

private:
    void trimUndoStack();

    // deque: trimUndoStack drops the oldest entry from the front
    std::deque<std::unique_ptr<CtCommand>> _undoStack;
    std::deque<std::unique_ptr<CtCommand>> _redoStack;
    size_t _maxUndoDepth;
};

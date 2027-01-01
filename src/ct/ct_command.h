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
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>
#include <string>
#include <glibmm/ustring.h>

class CtDocumentModel;
class CtNodeContent;

// A node that a command puts in another place of the tree
struct CtPlaceChange {
    static constexpr gint64 NOT_IN_TREE{-1};
    gint64 nodeId{0};
    gint64 oldParentId{NOT_IN_TREE}; // 0 is the root of the tree
    gint64 newParentId{NOT_IN_TREE};
};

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
    // The nodes that it adds, deletes or moves, in the order in which it is done
    virtual void collectPlaceChanges(std::vector<CtPlaceChange>& /*rChanges*/) const {}
    // Drops what it keeps of the nodes for which isInArea is true: the password protected area is locked.
    // False when it cannot be undone or redone without them. By default it can when it does not touch them
    virtual bool forgetArea(gint64 areaId, const std::function<bool(gint64)>& isInArea);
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

// A command cannot be undone or redone, because the text is not the one that it has left.
// It is thrown before anything is changed
struct CtTextChangedError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Throws a CtTextChangedError when the texts are different
void checkSameText(const Glib::ustring& expected, const Glib::ustring& found);

// The characters before and after the place of a change. They show whether the place is still
// the same one when the change is undone or redone
class CtTextAround {
public:
    void capture(const CtNodeContent& content, int start, int end);
    // Throws a CtTextChangedError when there are others around [start, end) now
    void check(const CtNodeContent& content, int start, int end) const;

private:
    static constexpr int MAX_CHARS{16};
    bool _captured{false};
    Glib::ustring _before, _after;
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
    // Keeps only the commands for which keep is true. They are asked in the order of a redo, or of an undo.
    // False when none is left
    bool keepCommands(const std::function<bool(CtCommand&)>& keep, bool isUndo);
    // The one to show when a part of the commands is gone, if the other one has the name of a node
    void setDescriptionOfAPart(const std::string& desc) { _descriptionOfAPart = desc; }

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
    void collectPlaceChanges(std::vector<CtPlaceChange>& rChanges) const override;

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
    std::string _descriptionOfAPart;
    gint64 _nodeId{-1};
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

    // Undo the last command. Returns true on success, false if undo failed. When the text is
    // not the one that the command has left, the command is dropped: it can never be undone
    bool undo();

    // Redo the last undone command. Returns true on success, false if redo failed. A command
    // of another text is dropped, as in undo()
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

    // A password protected area is about to be locked, or is locked while it is deleted. Drops from both
    // stacks what is about the nodes that are, or were then, in the area: undo and redo must not bring back
    // their text. What depends on a dropped command goes too, so that each command that stays finds the
    // nodes and the text that it has left. parentIds has the parent of each node of the tree, 0 is the root.
    void forgetArea(gint64 areaId, const std::map<gint64, gint64>& parentIds);

    // The nodes of the commands that touch one of these nodes
    std::set<gint64> nodesInCommandsOf(const std::set<gint64>& nodeIds) const;
    // The highest number of a node of the commands, 0 when there is none
    gint64 maxNodeId() const;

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

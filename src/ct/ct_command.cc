/*
 * ct_command.cc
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

#include "ct_command.h"
#include <algorithm>
#include "ct_document_model.h"
#include "ct_logging.h"
#include <fstream>
#include <glibmm.h>
#include <libxml++/libxml++.h>

void checkSameText(const Glib::ustring& expected, const Glib::ustring& found)
{
    if (expected != found) throw CtTextChangedError{"the text is different"};
}

void CtTextAround::capture(const CtNodeContent& content, const int start, const int end)
{
    _before = content.getText(std::max(0, start - MAX_CHARS), start);
    _after = content.getText(end, end + MAX_CHARS);
    _captured = true;
}

void CtTextAround::check(const CtNodeContent& content, const int start, const int end) const
{
    if (not _captured) return;
    checkSameText(_before, content.getText(std::max(0, start - MAX_CHARS), start));
    checkSameText(_after, content.getText(end, end + MAX_CHARS));
}

bool CtCommand::forgetArea(const gint64 /*areaId*/, const std::function<bool(gint64)>& isInArea)
{
    std::set<gint64> nodeIds;
    collectNodeIds(nodeIds);
    return std::none_of(nodeIds.begin(), nodeIds.end(), isInArea);
}

// CompoundCommand implementation

CompoundCommand::CompoundCommand(const std::string& description)
    : _description(description)
{
}

void CompoundCommand::addCommand(std::unique_ptr<CtCommand> cmd)
{
    _commands.push_back(std::move(cmd));
}

void CompoundCommand::execute()
{
    spdlog::debug("Executing CompoundCommand: {} steps, node {}", _commands.size(), _nodeId);
    size_t numExecuted = 0;
    try {
        for (auto& cmd : _commands) {
            cmd->execute();
            ++numExecuted;
        }
    }
    catch (...) {
        // Undo the steps that did run, in reverse, so a failure in the middle
        // does not leave the model with a partially applied group.
        spdlog::error("CompoundCommand of node {}: step {} of {} failed, rolling back",
                      _nodeId, numExecuted + 1, _commands.size());
        for (size_t i = numExecuted; i > 0; --i) {
            try {
                _commands[i - 1]->undo();
            }
            catch (const std::exception& e) {
                spdlog::error("CompoundCommand of node {}: rollback of step {} failed: {}", _nodeId, i, e.what());
            }
        }
        throw;
    }
}

void CompoundCommand::undo()
{
    spdlog::info("CompoundCommand::undo - node {}, {} sub-commands", _nodeId, _commands.size());

    // Suppress notifications during delta replay to avoid intermediate buffer rebuilds
    if (_docModel) _docModel->suppressNotifications(true);

    size_t numLeft = _commands.size();
    try {
        for (; numLeft > 0; --numLeft) _commands[numLeft - 1]->undo();
    }
    catch (...) {
        // Nothing is half undone: the steps that were undone are done again
        spdlog::error("CompoundCommand of node {}: undo of step {} of {} failed, rolling back", _nodeId, numLeft, _commands.size());
        for (size_t i = numLeft; i < _commands.size(); ++i) {
            try {
                _commands[i]->redo();
            }
            catch (const std::exception& e) {
                spdlog::error("CompoundCommand of node {}: rollback of step {} failed: {}", _nodeId, i + 1, e.what());
            }
        }
        // Re-enable notifications even if exception occurred
        if (_docModel) _docModel->suppressNotifications(false);
        throw;
    }

    // Re-enable notifications and fire pending changes
    if (_docModel) _docModel->suppressNotifications(false);
}

void CompoundCommand::redo()
{
    spdlog::info("CompoundCommand::redo - node {}, {} sub-commands", _nodeId, _commands.size());

    // Suppress notifications during delta replay to avoid intermediate buffer rebuilds
    if (_docModel) _docModel->suppressNotifications(true);

    size_t numDone = 0;
    try {
        for (; numDone < _commands.size(); ++numDone) _commands[numDone]->redo();
    }
    catch (...) {
        // Nothing is half done, as in execute()
        spdlog::error("CompoundCommand of node {}: redo of step {} of {} failed, rolling back", _nodeId, numDone + 1, _commands.size());
        for (size_t i = numDone; i > 0; --i) {
            try {
                _commands[i - 1]->undo();
            }
            catch (const std::exception& e) {
                spdlog::error("CompoundCommand of node {}: rollback of step {} failed: {}", _nodeId, i, e.what());
            }
        }
        // Re-enable notifications even if exception occurred
        if (_docModel) _docModel->suppressNotifications(false);
        throw;
    }

    // Re-enable notifications and fire pending changes
    if (_docModel) _docModel->suppressNotifications(false);
}

std::string CompoundCommand::getDescription() const
{
    if (_nodeId > 0 && (_description.empty() || _description[0] != '[')) {
        return "[" + std::to_string(_nodeId) + "] " + _description;
    }
    return _description;
}

std::string CompoundCommand::getActionType() const
{
    if (_commands.empty()) return "";
    return _commands.back()->getActionType();
}

int CompoundCommand::getRegionOffset() const
{
    if (_commands.empty()) return -1;
    return _commands.back()->getRegionOffset();
}

int CompoundCommand::getRegionLength() const
{
    if (_commands.empty()) return 0;
    return _commands.back()->getRegionLength();
}

int CompoundCommand::getCanvasIndex() const
{
    if (_commands.empty()) return -1;
    return _commands.back()->getCanvasIndex();
}

std::string CompoundCommand::serializeDelta() const
{
    std::string result;
    for (const auto& cmd : _commands) {
        std::string sub = cmd->serializeDelta();
        if (sub.empty()) continue;
        if (!result.empty()) result += '\n';
        result += sub;
    }
    return result;
}

/*static*/int CtCommand::applyOffsetShifts(int offset, const std::vector<OffsetShift>& shifts)
{
    if (offset < 0) return offset;
    for (const auto& shift : shifts) {
        if (shift.delta >= 0) {
            // text inserted at or before the offset pushes it on
            if (offset >= shift.offset) offset += shift.delta;
        }
        else {
            // text deleted: [shift.offset, shift.offset - shift.delta)
            const int deletedEnd = shift.offset - shift.delta;
            if (offset >= deletedEnd) offset += shift.delta;
            else if (offset > shift.offset) offset = shift.offset;
        }
    }
    return offset;
}

void CompoundCommand::appendShifts(std::vector<OffsetShift>& log, bool isUndo) const
{
    if (isUndo) {
        for (auto it = _commands.rbegin(); it != _commands.rend(); ++it) {
            (*it)->appendShifts(log, true);
        }
    } else {
        for (const auto& cmd : _commands) {
            cmd->appendShifts(log, false);
        }
    }
}

// CtCommandManager implementation

CtCommandManager::CtCommandManager()
    : _maxUndoDepth(100)  // Default: 100 commands
{
}

CtCommandManager::~CtCommandManager()
{
    clear();
}

bool CtCommandManager::executeCommand(std::unique_ptr<CtCommand> cmd)
{
    if (!cmd) {
        spdlog::warn("Attempted to execute null command");
        return false;
    }

    // Note: We don't log command description here to avoid expensive XML parsing on every keystroke

    try {
        cmd->execute();

        // Clear redo stack (new action invalidates redo history)
        _redoStack.clear();

        // Add to undo stack
        _undoStack.push_back(std::move(cmd));
        trimUndoStack();
        return true;
    }
    catch (const std::exception& e) {
        // CompoundCommand::execute rolls back the steps it had applied before
        // rethrowing, so the model is not left half way; the command is dropped.
        spdlog::error("Command execution failed: node {} - {}", cmd->getNodeId(), e.what());
        return false;
    }
}

void CtCommandManager::addCommandToStack(std::unique_ptr<CtCommand> cmd)
{
    if (!cmd) {
        spdlog::warn("Attempted to add null command to stack");
        return;
    }

    spdlog::debug("Adding command to stack without executing: node {}", cmd->getNodeId());

    // Clear redo stack (new action invalidates redo history)
    _redoStack.clear();

    // Add to undo stack without executing
    _undoStack.push_back(std::move(cmd));

    // Trim stack if needed
    trimUndoStack();
}

bool CtCommandManager::undo()
{
    if (!canUndo()) {
        spdlog::info("Cannot undo: undo stack is empty");
        return false;
    }

    auto cmd = std::move(_undoStack.back());
    _undoStack.pop_back();

    spdlog::info("CtCommandManager: Undoing command: node {}", cmd->getNodeId());

    try {
        cmd->undo();
        _redoStack.push_back(std::move(cmd));
        spdlog::info("CtCommandManager: Undo successful");
        return true;
    }
    catch (const CtTextChangedError& e) {
        spdlog::error("Command undo refused: node {} - {}", cmd->getNodeId(), e.what());
        return false;
    }
    catch (const std::exception& e) {
        spdlog::error("Command undo failed: node {} - {}", cmd->getNodeId(), e.what());
        // Push back onto undo stack so the command isn't lost.
        _undoStack.push_back(std::move(cmd));
        return false;
    }
}

bool CtCommandManager::redo()
{
    if (!canRedo()) {
        spdlog::debug("Cannot redo: redo stack is empty");
        return false;
    }

    auto cmd = std::move(_redoStack.back());
    _redoStack.pop_back();

    spdlog::debug("Redoing command: node {}", cmd->getNodeId());

    try {
        cmd->redo();
        _undoStack.push_back(std::move(cmd));
        trimUndoStack();
        return true;
    }
    catch (const CtTextChangedError& e) {
        spdlog::error("Command redo refused: node {} - {}", cmd->getNodeId(), e.what());
        return false;
    }
    catch (const std::exception& e) {
        spdlog::error("Command redo failed: node {} - {}", cmd->getNodeId(), e.what());
        // Push back onto redo stack so the command isn't lost.  Batch redo
        // stops on the first failure, so this won't cause an infinite loop.
        _redoStack.push_back(std::move(cmd));
        return false;
    }
}

bool CtCommandManager::canUndo() const
{
    return !_undoStack.empty();
}

bool CtCommandManager::canRedo() const
{
    return !_redoStack.empty();
}

std::string CtCommandManager::getUndoDescription() const
{
    if (!canUndo()) {
        return "";
    }
    return _undoStack.back()->getDescription();
}

std::string CtCommandManager::getRedoDescription() const
{
    if (!canRedo()) {
        return "";
    }
    return _redoStack.back()->getDescription();
}

CtCommand* CtCommandManager::peekUndoCommand() const
{
    if (!canUndo()) {
        return nullptr;
    }
    return _undoStack.back().get();
}

CtCommand* CtCommandManager::peekRedoCommand() const
{
    if (!canRedo()) {
        return nullptr;
    }
    return _redoStack.back().get();
}

std::vector<std::string> CtCommandManager::getUndoStackDescriptions() const
{
    std::vector<std::string> descriptions;
    descriptions.reserve(_undoStack.size());
    for (auto it = _undoStack.rbegin(); it != _undoStack.rend(); ++it) {
        std::string desc = (*it)->getDescription();
        gint64 nodeId = (*it)->getNodeId();
        if (nodeId > 0 && (desc.empty() || desc[0] != '[')) {
            desc = "[" + std::to_string(nodeId) + "] " + desc;
        }
        descriptions.push_back(std::move(desc));
    }
    return descriptions;
}

std::vector<std::string> CtCommandManager::getRedoStackDescriptions() const
{
    std::vector<std::string> descriptions;
    descriptions.reserve(_redoStack.size());
    for (auto it = _redoStack.rbegin(); it != _redoStack.rend(); ++it) {
        std::string desc = (*it)->getDescription();
        gint64 nodeId = (*it)->getNodeId();
        if (nodeId > 0 && (desc.empty() || desc[0] != '[')) {
            desc = "[" + std::to_string(nodeId) + "] " + desc;
        }
        descriptions.push_back(std::move(desc));
    }
    return descriptions;
}

void CtCommandManager::undo(size_t count)
{
    if (count == 0) {
        return;
    }

    // Limit count to available undo stack size
    size_t actualCount = std::min(count, _undoStack.size());

    spdlog::info("CtCommandManager: Undoing {} command(s)", actualCount);

    for (size_t i = 0; i < actualCount; ++i) {
        if (!undo()) break;  // Stop on first failure
    }
}

void CtCommandManager::redo(size_t count)
{
    if (count == 0) {
        return;
    }

    // Limit count to available redo stack size
    size_t actualCount = std::min(count, _redoStack.size());

    spdlog::debug("CtCommandManager: Redoing {} command(s)", actualCount);

    for (size_t i = 0; i < actualCount; ++i) {
        if (!redo()) break;  // Stop on first failure
    }
}

void CompoundCommand::collectNodeIds(std::set<gint64>& rNodeIds) const
{
    const gint64 nodeId = getNodeId();
    if (nodeId > 0) rNodeIds.insert(nodeId);
    for (const auto& pCommand : _commands) {
        if (pCommand) pCommand->collectNodeIds(rNodeIds);
    }
}

void CompoundCommand::collectNeededNodeIds(std::set<gint64>& rNodeIds) const
{
    const gint64 nodeId = getNodeId();
    if (nodeId > 0) rNodeIds.insert(nodeId);
    for (const auto& pCommand : _commands) {
        if (pCommand) pCommand->collectNeededNodeIds(rNodeIds);
    }
}

void CompoundCommand::collectPlaceChanges(std::vector<CtPlaceChange>& rChanges) const
{
    for (const auto& pCommand : _commands) pCommand->collectPlaceChanges(rChanges);
}

bool CompoundCommand::keepCommands(const std::function<bool(CtCommand&)>& keep, const bool isUndo)
{
    const size_t numBefore = _commands.size();
    for (size_t i = 0u; i < numBefore; ++i) {
        std::unique_ptr<CtCommand>& pCommand = _commands[isUndo ? numBefore - 1u - i : i];
        auto pCompound = dynamic_cast<CompoundCommand*>(pCommand.get());
        if (not (pCompound and not pCompound->isEmpty() ? pCompound->keepCommands(keep, isUndo) : keep(*pCommand))) pCommand.reset();
    }
    _commands.erase(std::remove(_commands.begin(), _commands.end(), nullptr), _commands.end());
    if (_commands.empty()) return false;
    if (_commands.size() == numBefore) return true;
    if (not _descriptionOfAPart.empty()) _description = _descriptionOfAPart;
    std::set<gint64> nodeIds;
    for (const auto& pCommand : _commands) pCommand->collectNodeIds(nodeIds);
    if (_nodeId > 0 and 0u == nodeIds.count(_nodeId)) {
        // The place was in the page that is gone
        _nodeId = _commands.front()->getNodeId();
        _oldCursorPos = _newCursorPos = -1;
        _oldScrollPos = _newScrollPos = -1.0;
    }
    return true;
}

std::set<gint64> CtCommandManager::nodesInCommandsOf(const std::set<gint64>& nodeIds) const
{
    std::set<gint64> ret;
    for (const std::deque<std::unique_ptr<CtCommand>>* pStack : {&_undoStack, &_redoStack}) {
        for (const std::unique_ptr<CtCommand>& pCommand : *pStack) {
            std::set<gint64> ofCommand;
            if (pCommand) pCommand->collectNeededNodeIds(ofCommand);
            if (std::any_of(ofCommand.begin(), ofCommand.end(), [&nodeIds](const gint64 nodeId){ return 0u != nodeIds.count(nodeId); })) {
                ret.insert(ofCommand.begin(), ofCommand.end());
            }
        }
    }
    return ret;
}

gint64 CtCommandManager::maxNodeId() const
{
    std::set<gint64> ids;
    for (const std::deque<std::unique_ptr<CtCommand>>* pStack : {&_undoStack, &_redoStack}) {
        for (const std::unique_ptr<CtCommand>& pCommand : *pStack) pCommand->collectNeededNodeIds(ids);
    }
    return ids.empty() ? 0 : *ids.rbegin();
}

namespace {

// Where the nodes are, while the commands are followed one by one without running them
class NodePlaces
{
public:
    explicit NodePlaces(const std::map<gint64, gint64>& parentIds)
    {
        for (const auto& [nodeId, parentId] : parentIds) _put(nodeId, parentId);
    }
    bool hasNode(const gint64 nodeId) const { return 0 == nodeId or 0u != _parentIds.count(nodeId); }
    bool isBelowOrSame(gint64 nodeId, const gint64 topId) const
    {
        for (size_t i = 0u; i <= _parentIds.size(); ++i) {
            if (nodeId == topId) return true;
            const auto it = _parentIds.find(nodeId);
            if (_parentIds.end() == it) return false;
            nodeId = it->second;
        }
        return false;
    }
    void follow(const std::vector<CtPlaceChange>& changes)
    {
        for (const CtPlaceChange& change : changes) _put(change.nodeId, change.newParentId);
    }
    // Nothing is changed when one of them is not possible
    bool followIfPossible(const std::vector<CtPlaceChange>& changes)
    {
        for (size_t i = 0u; i < changes.size(); ++i) {
            if (_isPossible(changes[i])) {
                _put(changes[i].nodeId, changes[i].newParentId);
                continue;
            }
            while (i-- > 0u) _put(changes[i].nodeId, changes[i].oldParentId);
            return false;
        }
        return true;
    }

private:
    bool _isPossible(const CtPlaceChange& change) const
    {
        const auto it = _parentIds.find(change.nodeId);
        if (change.oldParentId != (_parentIds.end() == it ? CtPlaceChange::NOT_IN_TREE : it->second)) return false;
        // The nodes below it would go too
        if (CtPlaceChange::NOT_IN_TREE == change.newParentId) return 0u == _numChildren.count(change.nodeId);
        return hasNode(change.newParentId) and not isBelowOrSame(change.newParentId, change.nodeId);
    }
    void _put(const gint64 nodeId, const gint64 parentId)
    {
        const auto it = _parentIds.find(nodeId);
        if (_parentIds.end() != it) {
            const auto itNum = _numChildren.find(it->second);
            if (0 == --itNum->second) _numChildren.erase(itNum);
            _parentIds.erase(it);
        }
        if (CtPlaceChange::NOT_IN_TREE == parentId) return;
        _parentIds[nodeId] = parentId;
        ++_numChildren[parentId];
    }
    std::map<gint64, gint64> _parentIds;
    std::map<gint64, int>     _numChildren;
};

std::vector<CtPlaceChange> place_changes(const CtCommand& command, const bool isUndo)
{
    std::vector<CtPlaceChange> changes;
    command.collectPlaceChanges(changes);
    if (isUndo) {
        std::reverse(changes.begin(), changes.end());
        for (CtPlaceChange& change : changes) std::swap(change.oldParentId, change.newParentId);
    }
    return changes;
}

} // anonymous namespace

void CtCommandManager::forgetArea(const gint64 areaId, const std::map<gint64, gint64>& parentIds)
{
    for (std::deque<std::unique_ptr<CtCommand>>* pStack : {&_undoStack, &_redoStack}) {
        const bool isUndo = pStack == &_undoStack;
        // The tree as it was at each step, and as it will be when only the commands that stay are run
        NodePlaces then{parentIds};
        std::map<gint64, gint64> locked = parentIds;
        for (auto it = locked.begin(); it != locked.end();) {
            if (it->first != areaId and then.isBelowOrSame(it->first, areaId)) it = locked.erase(it);
            else ++it;
        }
        NodePlaces now{locked};
        // The nodes with a change that cannot be undone or redone any more
        std::set<gint64> changedIds;

        const auto f_keep = [&](CtCommand& command) {
            std::set<gint64> ids, idsInArea;
            command.collectNeededNodeIds(ids);
            const auto f_note_area = [&]() {
                for (const gint64 nodeId : ids) if (then.isBelowOrSame(nodeId, areaId)) idsInArea.insert(nodeId);
            };
            f_note_area();
            then.follow(place_changes(command, isUndo));
            f_note_area();

            std::set<gint64> touchedBefore;
            command.collectNodeIds(touchedBefore);
            const auto f_is_possible = [&]() {
                std::set<gint64> touchedIds;
                command.collectNodeIds(touchedIds);
                const std::vector<CtPlaceChange> changes = place_changes(command, isUndo);
                // The undo of an added node takes its page away. The redo of a deletion takes the page as it is then
                const bool isAdded = isUndo and std::any_of(changes.begin(), changes.end(), [](const CtPlaceChange& change) {
                    return CtPlaceChange::NOT_IN_TREE == change.newParentId;
                });
                for (const gint64 nodeId : touchedIds) {
                    if ((changes.empty() or isAdded) and 0u != changedIds.count(nodeId)) return false;
                    if (changes.empty() and not now.hasNode(nodeId)) return false;
                }
                return now.followIfPossible(changes);
            };
            if (command.forgetArea(areaId, [&](const gint64 nodeId) { return 0u != idsInArea.count(nodeId); }) and f_is_possible()) return true;
            // A move does not change the text of the node
            if (place_changes(command, isUndo).empty()) changedIds.insert(touchedBefore.begin(), touchedBefore.end());
            return false;
        };
        for (auto it = pStack->rbegin(); it != pStack->rend(); ++it) {
            auto pCompound = dynamic_cast<CompoundCommand*>(it->get());
            const bool isKept = pCompound and not pCompound->isEmpty() ? pCompound->keepCommands(f_keep, isUndo) : f_keep(**it);
            if (not isKept) it->reset();
        }
        pStack->erase(std::remove(pStack->begin(), pStack->end(), nullptr), pStack->end());
    }
}

void CtCommandManager::clear()
{
    spdlog::debug("Clearing command history");
    _undoStack.clear();
    _redoStack.clear();
}

void CtCommandManager::setMaxUndoDepth(size_t depth)
{
    _maxUndoDepth = depth;
    trimUndoStack();
}

void CtCommandManager::trimUndoStack()
{
    if (_maxUndoDepth == 0) {
        return;  // Unlimited
    }

    while (_undoStack.size() > _maxUndoDepth) {
        spdlog::debug("Trimming undo stack (max depth: {})", _maxUndoDepth);
        _undoStack.pop_front();
    }
}

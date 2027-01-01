/*
 * ct_widget_commands.cc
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

#include "ct_widget_commands.h"
#include "ct_command_bridge.h"
#include "ct_logging.h"
#include <glibmm/base64.h>

// Throws a CtTextChangedError when there is no object of this kind at the offset
static void checkObject(const CtNodeContent& content, const int charOffset, const CtWidgetDesc& expected)
{
    if (content.getWidgetDescAt(charOffset).type != expected.type) throw CtTextChangedError{"the object is not there"};
}

// InsertWidgetDeltaCommand implementation

InsertWidgetDeltaCommand::InsertWidgetDeltaCommand(
    std::shared_ptr<CtDocumentModel> docModel,
    gint64 nodeId,
    int charOffset,
    const CtWidgetDesc& widgetDesc,
    const std::string& description,
    int oldCursorPos,
    int newCursorPos)
    : _docModel(std::move(docModel))
    , _nodeId(nodeId)
    , _charOffset(charOffset)
    , _widgetDesc(widgetDesc)
    , _description(description)
    , _oldCursorPos(oldCursorPos)
    , _newCursorPos(newCursorPos)
{
    if (const auto node = _docModel ? _docModel->getNodeById(_nodeId) : nullptr) _around.capture(node->getContent(), _charOffset, _charOffset);
}

void InsertWidgetDeltaCommand::execute()
{
    auto node = _docModel->getNodeById(_nodeId);
    if (!node) { spdlog::error("InsertWidgetDeltaCommand: node {} not found", _nodeId); return; }
    _around.capture(node->getContent(), _charOffset, _charOffset);
    node->getContent().insertWidget(_charOffset, _widgetDesc);
    _docModel->notifyNodeChanged(_nodeId);
}

void InsertWidgetDeltaCommand::undo()
{
    auto node = _docModel->getNodeById(_nodeId);
    if (!node) { spdlog::error("InsertWidgetDeltaCommand::undo: node {} not found", _nodeId); return; }
    checkObject(node->getContent(), _charOffset, _widgetDesc);
    _around.check(node->getContent(), _charOffset, _charOffset + 1);
    node->getContent().removeWidget(_charOffset);
    _docModel->notifyNodeChanged(_nodeId);
}

void InsertWidgetDeltaCommand::redo()
{
    if (const auto node = _docModel->getNodeById(_nodeId)) _around.check(node->getContent(), _charOffset, _charOffset);
    execute();
}

std::string InsertWidgetDeltaCommand::getDescription() const
{
    return "[" + std::to_string(_nodeId) + "] " + _description;
}

// ModifyWidgetDeltaCommand implementation

ModifyWidgetDeltaCommand::ModifyWidgetDeltaCommand(
    std::shared_ptr<CtDocumentModel> docModel,
    gint64 nodeId,
    int charOffset,
    const CtWidgetDesc& oldWidgetDesc,
    const CtWidgetDesc& newWidgetDesc,
    const std::string& description,
    int oldCursorPos,
    int newCursorPos)
    : _docModel(std::move(docModel))
    , _nodeId(nodeId)
    , _charOffset(charOffset)
    , _oldWidgetDesc(oldWidgetDesc)
    , _newWidgetDesc(newWidgetDesc)
    , _description(description)
    , _oldCursorPos(oldCursorPos)
    , _newCursorPos(newCursorPos)
{
    if (const auto node = _docModel ? _docModel->getNodeById(_nodeId) : nullptr) _around.capture(node->getContent(), _charOffset, _charOffset + 1);
}

void ModifyWidgetDeltaCommand::execute()
{
    auto node = _docModel->getNodeById(_nodeId);
    if (!node) { spdlog::error("ModifyWidgetDeltaCommand: node {} not found", _nodeId); return; }
    _around.capture(node->getContent(), _charOffset, _charOffset + 1);
    node->getContent().replaceWidget(_charOffset, _newWidgetDesc);
    _docModel->notifyNodeChanged(_nodeId);
}

void ModifyWidgetDeltaCommand::undo()
{
    auto node = _docModel->getNodeById(_nodeId);
    if (!node) { spdlog::error("ModifyWidgetDeltaCommand::undo: node {} not found", _nodeId); return; }
    checkObject(node->getContent(), _charOffset, _newWidgetDesc);
    _around.check(node->getContent(), _charOffset, _charOffset + 1);
    node->getContent().replaceWidget(_charOffset, _oldWidgetDesc);
    _docModel->notifyNodeChanged(_nodeId);
}

void ModifyWidgetDeltaCommand::redo()
{
    if (const auto node = _docModel->getNodeById(_nodeId)) {
        checkObject(node->getContent(), _charOffset, _oldWidgetDesc);
        _around.check(node->getContent(), _charOffset, _charOffset + 1);
    }
    execute();
}

std::string ModifyWidgetDeltaCommand::getDescription() const
{
    return "[" + std::to_string(_nodeId) + "] " + _description;
}

// EditTableCellCommand implementation

EditTableCellCommand::EditTableCellCommand(
    std::shared_ptr<CtDocumentModel> docModel,
    gint64 nodeId,
    int widgetCharOffset,
    size_t row,
    size_t col,
    const Glib::ustring& oldText,
    const Glib::ustring& newText,
    int oldCursorPos,
    int newCursorPos)
    : _docModel(std::move(docModel))
    , _nodeId(nodeId)
    , _widgetCharOffset(widgetCharOffset)
    , _row(row)
    , _col(col)
    , _oldText(oldText)
    , _newText(newText)
    , _oldCursorPos(oldCursorPos)
    , _newCursorPos(newCursorPos)
{
}

void EditTableCellCommand::_applyText(const Glib::ustring& text, gint64 ts)
{
    auto node = _docModel->getNodeById(_nodeId);
    if (!node) return;
    node->getContent().setWidgetTableCell(_widgetCharOffset, _row, _col, text);
    node->getContent().setWidgetTsLastSave(_widgetCharOffset, ts);
    _docModel->notifyNodeChanged(_nodeId);
}

void EditTableCellCommand::execute()
{
    auto node = _docModel->getNodeById(_nodeId);
    if (node) _oldTsLastSave = node->getContent().getWidgetDescAt(_widgetCharOffset).getTsLastSave();
    _applyText(_newText, _newTsLastSave);
}

void EditTableCellCommand::undo()
{
    _applyText(_oldText, _oldTsLastSave);
}

void EditTableCellCommand::redo()
{
    _applyText(_newText, _newTsLastSave);
}

std::string EditTableCellCommand::getDescription() const
{
    return "[" + std::to_string(_nodeId) + "] Edit table cell";
}

// EditRichCellCommand implementation

EditRichCellCommand::EditRichCellCommand(
    std::shared_ptr<CtDocumentModel> docModel,
    CtCommandBridge* bridge,
    gint64 nodeId,
    int widgetCharOffset,
    size_t row,
    size_t col,
    const CtCellContent& oldContent,
    const CtCellContent& newContent,
    int oldCursorPos,
    int newCursorPos,
    std::string description)
    : _docModel(std::move(docModel))
    , _bridge(bridge)
    , _nodeId(nodeId)
    , _widgetCharOffset(widgetCharOffset)
    , _row(row)
    , _col(col)
    , _oldContent(oldContent)
    , _newContent(newContent)
    , _oldCursorPos(oldCursorPos)
    , _newCursorPos(newCursorPos)
    , _description(std::move(description))
{
    if (const auto node = _docModel ? _docModel->getNodeById(_nodeId) : nullptr) _around.capture(node->getContent(), _widgetCharOffset, _widgetCharOffset + 1);
}

void EditRichCellCommand::_applyContent(const CtCellContent& content, gint64 ts)
{
    if (_bridge) {
        _bridge->applyRichCellInPlace(_nodeId, _widgetCharOffset, _row, _col, content);
        _bridge->setLiveWidgetTsLastSave(_nodeId, _widgetCharOffset, ts);
    }
    else {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        node->getContent().setWidgetRichTableCell(_widgetCharOffset, _row, _col, content);
        _docModel->notifyNodeChanged(_nodeId);
    }
    auto node = _docModel->getNodeById(_nodeId);
    if (node) node->getContent().setWidgetTsLastSave(_widgetCharOffset, ts);
}

void EditRichCellCommand::execute()
{
    auto node = _docModel->getNodeById(_nodeId);
    if (node) {
        _oldTsLastSave = node->getContent().getWidgetDescAt(_widgetCharOffset).getTsLastSave();
        _around.capture(node->getContent(), _widgetCharOffset, _widgetCharOffset + 1);
    }
    _applyContent(_newContent, _newTsLastSave);
}

void EditRichCellCommand::_checkCell(const CtCellContent& expected) const
{
    const auto node = _docModel->getNodeById(_nodeId);
    if (!node) return;
    const CtWidgetDesc table = node->getContent().getWidgetDescAt(_widgetCharOffset);
    if (_row >= table.richTableData.size() || _col >= table.richTableData[_row].size()) throw CtTextChangedError{"the cell is not there"};
    checkSameText(expected.getPlainText(), table.richTableData[_row][_col].getPlainText());
    _around.check(node->getContent(), _widgetCharOffset, _widgetCharOffset + 1);
}

void EditRichCellCommand::undo()    { _checkCell(_newContent); _applyContent(_oldContent, _oldTsLastSave); }
void EditRichCellCommand::redo()    { _checkCell(_oldContent); _applyContent(_newContent, _newTsLastSave); }

std::string EditRichCellCommand::getDescription() const
{
    if (!_description.empty()) {
        return "[" + std::to_string(_nodeId) + "] " + _description;
    }

    // Match the descriptions produced by TextEditCommand
    std::string description = "[" + std::to_string(_nodeId) + "] ";
    Glib::ustring oldText = _oldContent.getPlainText();
    Glib::ustring newText = _newContent.getPlainText();

    if (newText.length() > oldText.length()) {
        size_t addedLen = newText.length() - oldText.length();
        size_t diffPos = 0;
        while (diffPos < oldText.length() && diffPos < newText.length() &&
               oldText[diffPos] == newText[diffPos]) {
            diffPos++;
        }
        Glib::ustring addedText = newText.substr(diffPos, addedLen);
        if (addedText == "\n") {
            description += "Type newline";
        } else if (addedText.find('\n') != Glib::ustring::npos) {
            description += "Type text with newlines";
        } else {
            Glib::ustring displayText = addedText;
            if (displayText.length() > 1 && displayText[displayText.length() - 1] == ' ') {
                if (displayText.length() < 2 || displayText[displayText.length() - 2] != ' ') {
                    displayText = displayText.substr(0, displayText.length() - 1);
                }
            }
            if (displayText.length() > 30) {
                description += "Type \"" + displayText.substr(0, 30).raw() + "...\"";
            } else {
                description += "Type \"" + displayText.raw() + "\"";
            }
        }
    } else if (oldText.length() > newText.length()) {
        size_t deletedLen = oldText.length() - newText.length();
        description += "Delete " + std::to_string(deletedLen) + " chars";
    } else {
        description += "Edit text";
    }

    return description;
}

// EditCodeboxContentCommand implementation

EditCodeboxContentCommand::EditCodeboxContentCommand(
    std::shared_ptr<CtDocumentModel> docModel,
    gint64 nodeId,
    int widgetCharOffset,
    const std::string& oldContent,
    const std::string& newContent,
    int oldCursorPos,
    int newCursorPos)
    : _docModel(std::move(docModel))
    , _nodeId(nodeId)
    , _widgetCharOffset(widgetCharOffset)
    , _oldContent(oldContent)
    , _newContent(newContent)
    , _oldCursorPos(oldCursorPos)
    , _newCursorPos(newCursorPos)
{
}

void EditCodeboxContentCommand::_applyContent(const std::string& content, gint64 ts)
{
    auto node = _docModel->getNodeById(_nodeId);
    if (!node) return;
    node->getContent().setWidgetContentData(_widgetCharOffset, content);
    node->getContent().setWidgetTsLastSave(_widgetCharOffset, ts);
    _docModel->notifyNodeChanged(_nodeId);
}

void EditCodeboxContentCommand::execute()
{
    auto node = _docModel->getNodeById(_nodeId);
    if (node) _oldTsLastSave = node->getContent().getWidgetDescAt(_widgetCharOffset).getTsLastSave();
    _applyContent(_newContent, _newTsLastSave);
}

void EditCodeboxContentCommand::undo()
{
    _applyContent(_oldContent, _oldTsLastSave);
}

void EditCodeboxContentCommand::redo()
{
    _applyContent(_newContent, _newTsLastSave);
}

std::string EditCodeboxContentCommand::getDescription() const
{
    return "[" + std::to_string(_nodeId) + "] Edit codebox";
}

std::string EditTableCellCommand::serializeDelta() const
{
    std::string oldB64 = Glib::Base64::encode(_oldText);
    std::string newB64 = Glib::Base64::encode(_newText);
    return "TCel|" + std::to_string(_widgetCharOffset) + "|" + std::to_string(_row)
         + "|" + std::to_string(_col) + "|" + oldB64 + "|" + newB64;
}

std::string EditCodeboxContentCommand::serializeDelta() const
{
    std::string oldB64 = Glib::Base64::encode(_oldContent);
    std::string newB64 = Glib::Base64::encode(_newContent);
    return "CBed|" + std::to_string(_widgetCharOffset) + "|" + oldB64 + "|" + newB64;
}

std::string InsertWidgetDeltaCommand::serializeDelta() const
{
    std::string widgetXml = _widgetDesc.toXml(_charOffset).raw();
    return "WIns|" + std::to_string(_charOffset) + "|" + Glib::Base64::encode(widgetXml);
}

void InsertWidgetDeltaCommand::appendShifts(std::vector<OffsetShift>& log, bool isUndo) const
{
    log.push_back({_charOffset, isUndo ? -1 : 1}); // an object is one character
}

std::string ModifyWidgetDeltaCommand::serializeDelta() const
{
    std::string oldXml = _oldWidgetDesc.toXml(_charOffset).raw();
    std::string newXml = _newWidgetDesc.toXml(_charOffset).raw();
    return "WMod|" + std::to_string(_charOffset) + "|" + Glib::Base64::encode(oldXml) + "|" + Glib::Base64::encode(newXml);
}

std::string EditRichCellCommand::serializeDelta() const
{
    std::string oldXml = _oldContent.toXml().raw();
    std::string newXml = _newContent.toXml().raw();
    return "RCel|" + std::to_string(_widgetCharOffset) + "|" + std::to_string(_row)
         + "|" + std::to_string(_col) + "|" + Glib::Base64::encode(oldXml) + "|" + Glib::Base64::encode(newXml);
}


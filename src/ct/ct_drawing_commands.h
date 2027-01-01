/*
 * ct_drawing_commands.h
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
#include "ct_const.h"
#include "ct_drawing.h"
#include "ct_delta_engine.h"
#include "ct_document_model.h"
#include <glibmm/base64.h>
#include <memory>

class DrawStrokeCommand : public CtCommand {
public:
    DrawStrokeCommand(std::shared_ptr<CtDocumentModel> docModel,
                      gint64 nodeId, size_t canvasIdx,
                      CtDrawingStroke stroke)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _stroke(std::move(stroke))
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].strokes.push_back(_stroke);
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && !canvases[_canvasIdx].strokes.empty()) {
            canvases[_canvasIdx].strokes.pop_back();
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Draw stroke"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "DSt"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "DSt|" + std::to_string(_canvasIdx) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializeStroke(_stroke));
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    CtDrawingStroke _stroke;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

class EraseStrokeCommand : public CtCommand {
public:
    EraseStrokeCommand(std::shared_ptr<CtDocumentModel> docModel,
                       gint64 nodeId, size_t canvasIdx,
                       CtDrawingStroke stroke, size_t strokeIdx)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _stroke(std::move(stroke))
        , _strokeIdx(strokeIdx)
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && _strokeIdx < canvases[_canvasIdx].strokes.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].strokes.erase(canvases[_canvasIdx].strokes.begin() + _strokeIdx);
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            auto& strokes = canvases[_canvasIdx].strokes;
            if (_strokeIdx <= strokes.size()) {
                strokes.insert(strokes.begin() + _strokeIdx, _stroke);
            } else {
                strokes.push_back(_stroke);
            }
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Erase stroke"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "ESt"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "ESt|" + std::to_string(_canvasIdx) + "|" + std::to_string(_strokeIdx) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializeStroke(_stroke));
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    CtDrawingStroke _stroke;
    size_t _strokeIdx;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

class RotateStrokeCommand : public CtCommand {
public:
    RotateStrokeCommand(std::shared_ptr<CtDocumentModel> docModel,
                        gint64 nodeId, size_t canvasIdx, size_t strokeIdx,
                        double oldRotation, double newRotation)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _strokeIdx(strokeIdx)
        , _oldRotation(oldRotation)
        , _newRotation(newRotation)
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && _strokeIdx < canvases[_canvasIdx].strokes.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].strokes[_strokeIdx].rotation = _newRotation;
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && _strokeIdx < canvases[_canvasIdx].strokes.size()) {
            canvases[_canvasIdx].strokes[_strokeIdx].rotation = _oldRotation;
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Rotate stroke"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "RSt"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "RSt|" + std::to_string(_canvasIdx) + "|" + std::to_string(_strokeIdx) + "|"
             + ct_double_to_str(_oldRotation) + "|" + ct_double_to_str(_newRotation);
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    size_t _strokeIdx;
    double _oldRotation;
    double _newRotation;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

class MoveStrokeCommand : public CtCommand {
public:
    MoveStrokeCommand(std::shared_ptr<CtDocumentModel> docModel,
                      gint64 nodeId, size_t canvasIdx, size_t strokeIdx,
                      std::vector<CtDrawingPoint> oldPoints,
                      std::vector<CtDrawingPoint> newPoints)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _strokeIdx(strokeIdx)
        , _oldPoints(std::move(oldPoints))
        , _newPoints(std::move(newPoints))
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && _strokeIdx < canvases[_canvasIdx].strokes.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].strokes[_strokeIdx].points = _newPoints;
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && _strokeIdx < canvases[_canvasIdx].strokes.size()) {
            canvases[_canvasIdx].strokes[_strokeIdx].points = _oldPoints;
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Move stroke"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "MSt"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "MSt|" + std::to_string(_canvasIdx) + "|" + std::to_string(_strokeIdx) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializePoints(_oldPoints)) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializePoints(_newPoints));
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    size_t _strokeIdx;
    std::vector<CtDrawingPoint> _oldPoints;
    std::vector<CtDrawingPoint> _newPoints;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

class StrokePropertiesCommand : public CtCommand {
public:
    StrokePropertiesCommand(std::shared_ptr<CtDocumentModel> docModel,
                            gint64 nodeId, size_t canvasIdx, size_t strokeIdx,
                            CtDrawingStroke oldStroke, CtDrawingStroke newStroke)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _strokeIdx(strokeIdx)
        , _oldStroke(std::move(oldStroke))
        , _newStroke(std::move(newStroke))
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && _strokeIdx < canvases[_canvasIdx].strokes.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].strokes[_strokeIdx] = _newStroke;
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size() && _strokeIdx < canvases[_canvasIdx].strokes.size()) {
            canvases[_canvasIdx].strokes[_strokeIdx] = _oldStroke;
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Change stroke properties"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "SPr"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "SPr|" + std::to_string(_canvasIdx) + "|" + std::to_string(_strokeIdx) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializeStroke(_oldStroke)) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializeStroke(_newStroke));
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    size_t _strokeIdx;
    CtDrawingStroke _oldStroke;
    CtDrawingStroke _newStroke;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

class AddCanvasCommand : public CtCommand {
public:
    AddCanvasCommand(std::shared_ptr<CtDocumentModel> docModel,
                     gint64 nodeId, CtDrawingCanvas canvas)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvas(std::move(canvas))
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        canvases.push_back(_canvas);
        _canvasIdx = canvases.size() - 1;
        _docModel->notifyNodeDrawingChanged(_nodeId);
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            canvases.erase(canvases.begin() + _canvasIdx);
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Add drawing canvas"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "ACv"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    size_t getCanvasIdx() const { return _canvasIdx; }
    std::string serializeDelta() const override {
        return "ACv|" + std::to_string(_canvasIdx) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializeCanvas(_canvas));
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    CtDrawingCanvas _canvas;
    size_t _canvasIdx{0};
};

class DeleteCanvasCommand : public CtCommand {
public:
    DeleteCanvasCommand(std::shared_ptr<CtDocumentModel> docModel,
                        gint64 nodeId, CtDrawingCanvas canvas, size_t canvasIdx)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvas(std::move(canvas))
        , _canvasIdx(canvasIdx)
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            canvases.erase(canvases.begin() + _canvasIdx);
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx <= canvases.size()) {
            canvases.insert(canvases.begin() + _canvasIdx, _canvas);
        } else {
            canvases.push_back(_canvas);
        }
        _docModel->notifyNodeDrawingChanged(_nodeId);
    }

    std::string getDescription() const override { return "Delete drawing canvas"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "DCv"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "DCv|" + std::to_string(_canvasIdx) + "|"
             + Glib::Base64::encode(CtDeltaEngine::serializeCanvas(_canvas));
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    CtDrawingCanvas _canvas;
    size_t _canvasIdx;
};

class MoveCanvasCommand : public CtCommand {
public:
    MoveCanvasCommand(std::shared_ptr<CtDocumentModel> docModel,
                      gint64 nodeId, size_t canvasIdx,
                      double oldX, double oldY, double newX, double newY)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _oldX(oldX), _oldY(oldY)
        , _newX(newX), _newY(newY)
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].x = _newX;
            canvases[_canvasIdx].y = _newY;
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            canvases[_canvasIdx].x = _oldX;
            canvases[_canvasIdx].y = _oldY;
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Move drawing canvas"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "MCv"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "MCv|" + std::to_string(_canvasIdx) + "|"
             + ct_double_to_str(_oldX) + "|" + ct_double_to_str(_oldY) + "|"
             + ct_double_to_str(_newX) + "|" + ct_double_to_str(_newY);
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    double _oldX, _oldY, _newX, _newY;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

class ResizeCanvasCommand : public CtCommand {
public:
    ResizeCanvasCommand(std::shared_ptr<CtDocumentModel> docModel,
                        gint64 nodeId, size_t canvasIdx,
                        double oldX, double oldY, double oldW, double oldH,
                        double newX, double newY, double newW, double newH)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _oldX(oldX), _oldY(oldY), _oldW(oldW), _oldH(oldH)
        , _newX(newX), _newY(newY), _newW(newW), _newH(newH)
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].x = _newX;
            canvases[_canvasIdx].y = _newY;
            canvases[_canvasIdx].width = _newW;
            canvases[_canvasIdx].height = _newH;
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            canvases[_canvasIdx].x = _oldX;
            canvases[_canvasIdx].y = _oldY;
            canvases[_canvasIdx].width = _oldW;
            canvases[_canvasIdx].height = _oldH;
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Resize drawing canvas"; }
    gint64 getNodeId() const override { return _nodeId; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    std::string getActionType() const override { return "RCv"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "RCv|" + std::to_string(_canvasIdx) + "|"
             + ct_double_to_str(_oldX) + "|" + ct_double_to_str(_oldY) + "|"
             + ct_double_to_str(_oldW) + "|" + ct_double_to_str(_oldH) + "|"
             + ct_double_to_str(_newX) + "|" + ct_double_to_str(_newY) + "|"
             + ct_double_to_str(_newW) + "|" + ct_double_to_str(_newH);
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    double _oldX, _oldY, _oldW, _oldH;
    double _newX, _newY, _newW, _newH;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

class CanvasPropertiesCommand : public CtCommand {
public:
    CanvasPropertiesCommand(std::shared_ptr<CtDocumentModel> docModel,
                            gint64 nodeId, size_t canvasIdx,
                            std::string oldName, std::string newName,
                            std::string oldBgColor, std::string newBgColor,
                            double oldBgOpacity, double newBgOpacity,
                            double oldCornerRadius, double newCornerRadius,
                            bool oldShowBorder, bool newShowBorder)
        : _docModel(std::move(docModel))
        , _nodeId(nodeId)
        , _canvasIdx(canvasIdx)
        , _oldName(std::move(oldName)), _newName(std::move(newName))
        , _oldBgColor(std::move(oldBgColor)), _newBgColor(std::move(newBgColor))
        , _oldBgOpacity(oldBgOpacity), _newBgOpacity(newBgOpacity)
        , _oldCornerRadius(oldCornerRadius), _newCornerRadius(newCornerRadius)
        , _oldShowBorder(oldShowBorder), _newShowBorder(newShowBorder)
    {}

    void execute() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            _oldTsLastSave = canvases[_canvasIdx].tsLastSave;
            canvases[_canvasIdx].name = _newName;
            canvases[_canvasIdx].bgColor = _newBgColor;
            canvases[_canvasIdx].bgOpacity = _newBgOpacity;
            canvases[_canvasIdx].cornerRadius = _newCornerRadius;
            canvases[_canvasIdx].showBorderWhenInactive = _newShowBorder;
            canvases[_canvasIdx].tsLastSave = _newTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    void undo() override {
        auto node = _docModel->getNodeById(_nodeId);
        if (!node) return;
        auto& canvases = node->getDrawingCanvasesMut();
        if (_canvasIdx < canvases.size()) {
            canvases[_canvasIdx].name = _oldName;
            canvases[_canvasIdx].bgColor = _oldBgColor;
            canvases[_canvasIdx].bgOpacity = _oldBgOpacity;
            canvases[_canvasIdx].cornerRadius = _oldCornerRadius;
            canvases[_canvasIdx].showBorderWhenInactive = _oldShowBorder;
            canvases[_canvasIdx].tsLastSave = _oldTsLastSave;
            _docModel->notifyNodeDrawingChanged(_nodeId);
        }
    }

    std::string getDescription() const override { return "Canvas properties"; }
    int getDrawingCanvasIdx() const override { return static_cast<int>(_canvasIdx); }
    gint64 getNodeId() const override { return _nodeId; }
    std::string getActionType() const override { return "PCv"; }
    int getCanvasIndex() const override { return static_cast<int>(_canvasIdx); }
    std::string serializeDelta() const override {
        return "PCv|" + std::to_string(_canvasIdx) + "|"
             + Glib::Base64::encode(_oldName) + "|" + Glib::Base64::encode(_newName) + "|"
             + _oldBgColor + "|" + _newBgColor + "|"
             + ct_double_to_str(_oldBgOpacity) + "|" + ct_double_to_str(_newBgOpacity) + "|"
             + ct_double_to_str(_oldCornerRadius) + "|" + ct_double_to_str(_newCornerRadius) + "|"
             + (_oldShowBorder ? "1" : "0") + "|" + (_newShowBorder ? "1" : "0");
    }

private:
    std::shared_ptr<CtDocumentModel> _docModel;
    gint64 _nodeId;
    size_t _canvasIdx;
    std::string _oldName, _newName;
    std::string _oldBgColor, _newBgColor;
    double _oldBgOpacity, _newBgOpacity;
    double _oldCornerRadius, _newCornerRadius;
    bool _oldShowBorder, _newShowBorder;
    gint64 _oldTsLastSave{0};
    gint64 _newTsLastSave{std::time(nullptr)};
};

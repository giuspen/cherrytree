/*
 * ct_drawing.h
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

#include <vector>
#include <string>
#include <optional>
#include <set>
#include <map>
#include <functional>
#include <memory>
#include <gtkmm.h>

class CtMainWin;
class CtNodeModel;

enum class CtDrawingElementType {
    Freehand,
    Line,
    Rectangle,
    Ellipse,
    Text,
    Polyline,
    Triangle,
    Diamond,
    RoundedRectangle,
    BezierCurve,
    Arrow,
    DoubleArrow
};

enum class CtDrawingLineStyle {
    Solid,
    Dashed,
    Dotted,
    DashDot
};

enum class CtDrawingArrowHead { None, Start, End, Both };
enum class CtDrawingArrowStyle { Solid, Open };

enum class CtDrawingTool {
    Pencil,
    Line,
    Shape,
    Text,
    Rubber,
    Move,
    Rotate,
    Select,
    Scale
};

struct CtDrawingPoint {
    double x;
    double y;
    bool operator==(const CtDrawingPoint& o) const { return x == o.x && y == o.y; }
    bool operator!=(const CtDrawingPoint& o) const { return !(*this == o); }
};

struct CtFontTransform {
    double a{1.0}, b{0.0}, c{0.0}, d{1.0};
    bool isIdentity() const {
        return std::abs(a-1.0)<1e-6 && std::abs(b)<1e-6 && std::abs(c)<1e-6 && std::abs(d-1.0)<1e-6;
    }
    bool operator==(const CtFontTransform& o) const { return a==o.a && b==o.b && c==o.c && d==o.d; }
    bool operator!=(const CtFontTransform& o) const { return !(*this == o); }
};

struct CtDrawingStroke {
    std::vector<CtDrawingPoint> points;
    std::string color{"#000000"};
    std::string fillColor{"#ffffff"};
    double lineWidth{2.0};
    double opacity{1.0};
    CtDrawingElementType type{CtDrawingElementType::Freehand};
    CtDrawingLineStyle lineStyle{CtDrawingLineStyle::Solid};
    bool filled{false};
    std::string textContent;
    std::string fontFamily{"Sans"};
    double fontSize{14.0};
    CtFontTransform fontTransform;
    double rotation{0.0};
    CtDrawingArrowHead arrowHead{CtDrawingArrowHead::None};
    CtDrawingArrowStyle arrowStyle{CtDrawingArrowStyle::Solid};
};

struct CtDrawingCanvas {
    double x{0.0};
    double y{0.0};
    double width{300.0};
    double height{250.0};
    double cornerRadius{8.0};
    std::string name;
    std::string bgColor{"#ffffff"};
    double bgOpacity{0.15};
    bool showBorderWhenInactive{false};
    gint64 tsCreation{0};
    gint64 tsLastSave{0};
    std::vector<CtDrawingStroke> strokes;
};

enum class CtDrawingHitZone {
    None,
    Header,
    Interior,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    Left,
    Right,
    Top,
    Bottom
};

enum class CtDrawingDragType {
    None,
    Move,
    Draw,
    Resize,
    CreateCanvas,
    MoveStroke,
    RotateStroke,
    EditPoint,
    SelectBand,
    MoveSelection,
    ScaleSelection
};

class CtDrawingOverlay {
public:
    CtDrawingOverlay(CtMainWin* pMainWin);
    ~CtDrawingOverlay() = default;

    Gtk::Overlay& getOverlay() { return _overlay; }
    Gtk::DrawingArea& getDrawingArea() { return _drawingArea; }

    void addToolbarToOverlay();

    void setDrawingMode(bool on);
    bool isDrawingMode() const { return _drawingMode; }
    // Also of a line with several points that is not finished. False when there is nothing to cancel
    bool cancelDrag();
    // Something is being dragged or drawn, or a line with several points is not finished
    bool is_in_the_middle() const { return CtDrawingDragType::None != _dragType or _polylineActive or _bezierActive; }

    void setDeleteStrokeMode(bool on) { _deleteStrokeMode = on; }
    bool isDeleteStrokeMode() const { return _deleteStrokeMode; }

    void resetSelection();
    void refresh();
    void updateScrollableExtent();

    void showTargetSign(int bufferX, int bufferY);
    void cancelTargetSign();

    void beginCreateCanvas();
    bool isCreateCanvasMode() const { return _createCanvasMode; }

    static void setClipboard(const CtDrawingCanvas& c);
    static const CtDrawingCanvas& getClipboard() { return _clipboard.value(); }
    static bool hasClipboard() { return _clipboard.has_value(); }
    static void clearClipboard() { _clipboard.reset(); }
    static constexpr const char* CLIPBOARD_TARGET = "application/x-cherrytree-canvas";

    static void setStrokeClipboard(const std::vector<CtDrawingStroke>& s) { _strokeClipboard = s; }
    static const std::vector<CtDrawingStroke>& getStrokeClipboard() { return _strokeClipboard; }
    static bool hasStrokeClipboard() { return !_strokeClipboard.empty(); }
    static void clearStrokeClipboard() { _strokeClipboard.clear(); }

    double getCurrentLineWidth() const { return _currentLineWidth; }
    void setCurrentLineWidth(double w) { _currentLineWidth = w; }

    std::string getCurrentColor() const { return _currentColor; }
    void setCurrentColor(const std::string& c) { _currentColor = c; }

    double getCurrentOpacity() const { return _currentOpacity; }
    void setCurrentOpacity(double o) { _currentOpacity = o; }

    CtDrawingTool getCurrentTool() const { return _currentTool; }
    void setCurrentTool(CtDrawingTool tool);

    int getSelectedCanvasIdx() const { return _selectedCanvasIdx; }

    void setFlashCanvasIdx(int idx) { _flashCanvasIdx = idx; _drawingArea.queue_draw(); }
    int getFlashCanvasIdx() const { return _flashCanvasIdx; }
    void setFlashColor(const std::string& color) { _flashColor = color; }

    // Highlight of a timeline replay: rectangles in page coordinates (overlay
    // coordinates plus the scroll offsets), filled as one translucent area
    void setHighlightRegion(std::vector<Gdk::Rectangle> pageRects, const std::string& color);
    void clearHighlightRegion();
    const std::vector<Gdk::Rectangle>& getHighlightRegion() const { return _highlightRects; }
    // the outlines it is drawn along, corners in page coordinates
    const std::vector<std::vector<std::pair<double, double>>>& getHighlightOutlines() const { return _highlightOutlines; }

    // A picture of the overlay drawn over everything below it, so that changes made
    // meanwhile are not seen until it is cleared
    void showSnapshot(Cairo::RefPtr<Cairo::ImageSurface> snapshot);
    void clearSnapshot();
    bool hasSnapshot() const { return static_cast<bool>(_snapshot); }
    const std::string& getHighlightColor() const { return _highlightColor; }

private:
    bool _onDraw(const Cairo::RefPtr<Cairo::Context>& cr);
    bool _onButtonPress(GdkEventButton* event);
    bool _onButtonRelease(GdkEventButton* event);
    bool _onMotionNotify(GdkEventMotion* event);
    bool _onScroll(GdkEventScroll* event);

public:
    // Paint a canvas with no editing chrome: background then strokes. Shared
    // with the on-screen painter below so the exported picture cannot drift
    // away from what the editor shows.
    static void render_for_export(const Cairo::RefPtr<Cairo::Context>& cr,
                                  const CtDrawingCanvas& canvas,
                                  const double originX,
                                  const double originY,
                                  const double scale);
private:
    void _drawCanvas(const Cairo::RefPtr<Cairo::Context>& cr,
                     const CtDrawingCanvas& canvas,
                     int idx, double hScroll, double vScroll, double zoom);
    static void _drawRoundedRect(const Cairo::RefPtr<Cairo::Context>& cr,
                                 double x, double y, double w, double h, double r);

    CtDrawingHitZone _hitTest(double mx, double my, const CtDrawingCanvas& canvas,
                              double hScroll, double vScroll, double zoom);
    int _hitTestCanvas(double mx, double my, double hScroll, double vScroll, double zoom);
    int _hitTestStroke(double mx, double my, const CtDrawingCanvas& canvas,
                       double hScroll, double vScroll, double zoom);

    double _distPointToSegment(double px, double py,
                               double ax, double ay, double bx, double by);

    void _showContextMenu(GdkEventButton* event);
    void _showStrokeContextMenu(GdkEventButton* event);

    void _strokeBoundingBox(const CtDrawingStroke& stroke,
                            double& minX, double& minY, double& maxX, double& maxY,
                            bool ignoreRotation = false);
    void _drawSelectionHighlight(const Cairo::RefPtr<Cairo::Context>& cr,
                                 const CtDrawingStroke& stroke,
                                 double cx, double cy, double zoom);
    void _copySelectedStrokes();
    void _cutSelectedStrokes();
    void _pasteStrokes(double canvasX = -1.0, double canvasY = -1.0);
    void _deleteSelectedStrokes();
    void _clearStrokeSelection();
    void _chooseCanvas(int canvasIdx);
    void _cancelAndLeave();
    void _applyPropertyToSelection(std::function<void(CtDrawingStroke&)> mutate);
    void _recordCanvasEditPos(double widgetX, double widgetY);

    void _buildToolbar();
    void _showToolbar();
    void _hideToolbar();
    void _updateToolbarPosition();
    void _updateToolButtonStates();
    static gboolean _onGetChildPosition(GtkOverlay* overlay, GtkWidget* widget,
                                         GdkRectangle* alloc, gpointer data);
    void _showTextDialog(double canvasX, double canvasY, size_t canvasIdx,
                         const CtDrawingStroke* existingStroke = nullptr, int existingIdx = -1);

    static void _drawStroke(const Cairo::RefPtr<Cairo::Context>& cr,
                            const CtDrawingStroke& stroke,
                            double cx, double cy, double zoom);
    static void _drawArrowHead(const Cairo::RefPtr<Cairo::Context>& cr,
                        double tipX, double tipY,
                        double fromX, double fromY,
                        double lineWidth, double zoom,
                        CtDrawingArrowStyle style);

    static void _strokeCenter(const CtDrawingStroke& stroke, double& centerX, double& centerY);

    static std::optional<CtDrawingCanvas> _clipboard;
    static std::vector<CtDrawingStroke> _strokeClipboard;

    CtMainWin* _pMainWin;
    Gtk::Overlay _overlay;
    Gtk::DrawingArea _drawingArea;

    bool _drawingMode{false};
    std::optional<CtDrawingCanvas> _canvasBeforeDrag;
    std::weak_ptr<CtNodeModel> _dragNode; // the page of _canvasBeforeDrag
    int _selectedCanvasIdx{-1};
    bool _deleteStrokeMode{false};
    bool _createCanvasMode{false};

    CtDrawingTool _currentTool{CtDrawingTool::Pencil};
    CtDrawingElementType _currentShapeType{CtDrawingElementType::Rectangle};
    CtDrawingElementType _currentLineType{CtDrawingElementType::Line};
    CtDrawingLineStyle _currentLineStyle{CtDrawingLineStyle::Solid};
    CtDrawingArrowHead _currentArrowHead{CtDrawingArrowHead::None};
    CtDrawingArrowStyle _currentArrowStyle{CtDrawingArrowStyle::Solid};
    double _currentLineWidth{2.0};
    std::string _currentColor{"#000000"};
    std::string _currentFillColor{"#ffffff"};
    double _currentOpacity{1.0};
    bool _currentFilled{false};

    int _flashCanvasIdx{-1};
    std::string _flashColor{"#FFFF00"};
    std::vector<Gdk::Rectangle> _highlightRects;
    // outlines of the union of _highlightRects, in page coordinates
    std::vector<std::vector<std::pair<double, double>>> _highlightOutlines;
    Cairo::RefPtr<Cairo::ImageSurface> _snapshot;
    std::string _highlightColor;

    Gtk::Box* _pToolbarBox{nullptr};
    Gtk::EventBox* _pToolbarEventBox{nullptr};
    bool _toolbarVisible{false};
    int _toolbarPosX{0};
    int _toolbarPosY{0};
    std::vector<Gtk::ToggleButton*> _toolButtons;

    bool _previewActive{false};
    CtDrawingPoint _previewStart{0.0, 0.0};
    CtDrawingPoint _previewEnd{0.0, 0.0};

    bool _polylineActive{false};
    std::vector<CtDrawingPoint> _polylinePoints;

    bool _bezierActive{false};
    int _bezierPhase{0};
    std::vector<CtDrawingPoint> _bezierPoints;

    Gtk::Image* _pLineToolIcon{nullptr};
    Gtk::Image* _pShapeToolIcon{nullptr};
    Gtk::Image* _pRotateToolIcon{nullptr};

    CtDrawingDragType _dragType{CtDrawingDragType::None};
    CtDrawingHitZone _resizeZone{CtDrawingHitZone::None};
    double _dragStartX{0.0};
    double _dragStartY{0.0};
    double _dragCanvasOrigX{0.0};
    double _dragCanvasOrigY{0.0};
    double _dragCanvasOrigW{0.0};
    double _dragCanvasOrigH{0.0};

    int _moveStrokeIdx{-1};
    std::vector<CtDrawingPoint> _moveStrokeOrigPoints;

    int _rotateStrokeIdx{-1};
    double _rotateOrigRotation{0.0};
    double _rotateStartAngle{0.0};
    bool _rotatingGroup{false};
    double _rotateGroupCenterX{0.0}, _rotateGroupCenterY{0.0};
    double _rotateGroupDelta{0.0};
    double _rotateGroupBBoxMinX{0.0}, _rotateGroupBBoxMinY{0.0};
    double _rotateGroupBBoxMaxX{0.0}, _rotateGroupBBoxMaxY{0.0};
    std::map<int, std::vector<CtDrawingPoint>> _rotateSelOrigPoints;
    std::map<int, double> _rotateSelOrigRotations;
    std::map<int, std::pair<double,double>> _rotateSelOrigCenters;

    int _selectStrokeIdx{-1};
    int _selectDragPointIdx{-1};
    std::vector<CtDrawingPoint> _selectOrigPoints;

    std::set<int> _selectedStrokeIndices;
    std::map<int, std::vector<CtDrawingPoint>> _moveSelOrigPoints;
    double _selectBandStartX{0.0}, _selectBandStartY{0.0};
    double _selectBandEndX{0.0}, _selectBandEndY{0.0};
    double _lastClickCanvasX{0.0}, _lastClickCanvasY{0.0};

    int _scaleHandleIdx{-1};
    double _scaleAnchorX{0.0}, _scaleAnchorY{0.0};
    double _scaleBBoxMinX{0.0}, _scaleBBoxMinY{0.0};
    double _scaleBBoxMaxX{0.0}, _scaleBBoxMaxY{0.0};
    std::map<int, std::vector<CtDrawingPoint>> _scaleOrigPoints;
    std::map<int, CtFontTransform> _scaleOrigFontTransforms;
    std::map<int, std::pair<double,double>> _scaleOrigTextCenters;
    std::map<int, std::pair<int,int>> _scaleTextDims;
    std::map<int, std::vector<CtDrawingPoint>> _scalePreBakePoints;
    std::map<int, double> _scalePreBakeRotations;
    std::map<int, CtDrawingElementType> _scalePreBakeTypes;

    bool _updatingToolButtons{false};
    bool _updatingScrollExtent{false};

    bool _targetSignActive{false};
    bool _targetSignFlashOn{false};
    int _targetSignFlashCount{0};
    int _targetSignBufX{0};
    int _targetSignBufY{0};
    sigc::connection _targetSignTimeout;

    static constexpr double EDGE_HIT_THRESHOLD = 8.0;
    static constexpr double HEADER_HEIGHT = 28.0;
    static constexpr double MIN_CANVAS_WIDTH = 80.0;
    static constexpr double MIN_CANVAS_HEIGHT = 60.0;
    static constexpr double STROKE_HIT_THRESHOLD = 5.0;
    static constexpr double TOOLBAR_HEIGHT = 42.0;
    static constexpr double TOOLBAR_GAP = 6.0;
};

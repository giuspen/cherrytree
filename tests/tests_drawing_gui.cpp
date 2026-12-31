/*
 * tests_drawing_gui.cpp
 *
 * Tests that draw with the mouse on a page of the application.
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

#include "ct_actions.h"
#include "ct_app.h"
#include "ct_command_bridge.h"
#include "ct_drawing.h"
#include "ct_drawing_commands.h"
#include "ct_misc_utils.h"
#include "tests_common.h"

#include <cmath>
#include <functional>

namespace {

struct Point { double x, y; };

// The page "b" of the test document with a canvas from (100, 100) to (500, 400). In it, an
// ellipse with a quarter of a turn: its box in the window is (220, 180) to (260, 260)
class DrawingGuiTest : public ::testing::Test
{
protected:
    class App : public CtApp
    {
    public:
        App(DrawingGuiTest& rTest, std::function<void()> steps)
         : CtApp{"_test_drawing_gui", Gio::APPLICATION_NON_UNIQUE}
         , _rTest{rTest}
         , _steps{std::move(steps)}
        { _no_gui = true; }
    private:
        void on_activate() override
        {
            _on_startup();
            auto quitGuard = scope_guard([this](void*) { quit(); });
            _rTest.pWin = _create_window(true/*start_hidden*/);
            auto windowGuard = scope_guard([this](void*) {
                CtDrawingOverlay::clearClipboard();
                _rTest.pWin->force_exit() = true;
                remove_window(*_rTest.pWin);
            });
            _rTest.prepare();
            if (not ::testing::Test::HasFatalFailure()) _steps();
        }
        DrawingGuiTest& _rTest;
        std::function<void()> _steps;
    };

    void run(std::function<void()> steps)
    {
        App app{*this, std::move(steps)};
        app.run(0, nullptr);
    }

    void prepare()
    {
        pWin->resize(1000, 900);
        pWin->show_all();
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, "b"/*node*/, ""/*anchor*/));
        pump();
        ASSERT_EQ("b", pWin->curr_tree_iter().get_node_name());
        pBridge = pWin->get_command_bridge();
        pOverlay = pWin->get_drawing_overlay();
        ASSERT_TRUE(pOverlay);
        for (Gtk::Widget* pWidget : pOverlay->getOverlay().get_children()) {
            if (auto pArea = dynamic_cast<Gtk::DrawingArea*>(pWidget)) pDrawingArea = pArea;
        }
        ASSERT_TRUE(pDrawingArea and pDrawingArea->get_window());

        CtDrawingStroke ellipse;
        ellipse.type = CtDrawingElementType::Ellipse;
        ellipse.points = {{100, 100}, {180, 140}};
        ellipse.rotation = M_PI / 2;
        CtDrawingCanvas canvas;
        canvas.x = canvas.y = 100;
        canvas.width = 400;
        canvas.height = 300;
        canvas.strokes.push_back(ellipse);
        add_canvas(canvas);
        pOverlay->setDrawingMode(true);
        ASSERT_EQ(1.0, pWin->get_rt_zoom_scale_factor());
    }

    void add_canvas(const CtDrawingCanvas& canvas)
    {
        pBridge->executeCommand(std::make_unique<AddCanvasCommand>(pBridge->getDocumentModel(), pWin->curr_tree_iter().get_node_id(), canvas));
        pump();
    }
    void pump() { while (gtk_events_pending()) gtk_main_iteration_do(false); }
    void show(const char* name)
    {
        pWin->get_tree_view().set_cursor_safe(pWin->get_tree_store().get_node_from_node_name(name));
        pump();
    }
    void button(const GdkEventType type, const Point& at)
    {
        GdkEvent* pEvent = gdk_event_new(type);
        pEvent->button.window = GDK_WINDOW(g_object_ref(pDrawingArea->get_window()->gobj()));
        pEvent->button.x = at.x;
        pEvent->button.y = at.y;
        pEvent->button.button = 1;
        gdk_event_set_device(pEvent, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
        gtk_widget_event(GTK_WIDGET(pDrawingArea->gobj()), pEvent);
        gdk_event_free(pEvent);
        pump();
    }
    void press(const Point& at) { button(GDK_BUTTON_PRESS, at); }
    void release(const Point& at) { button(GDK_BUTTON_RELEASE, at); }
    void move(const Point& to)
    {
        GdkEvent* pEvent = gdk_event_new(GDK_MOTION_NOTIFY);
        pEvent->motion.window = GDK_WINDOW(g_object_ref(pDrawingArea->get_window()->gobj()));
        pEvent->motion.x = to.x;
        pEvent->motion.y = to.y;
        pEvent->motion.state = GDK_BUTTON1_MASK;
        gdk_event_set_device(pEvent, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
        gtk_widget_event(GTK_WIDGET(pDrawingArea->gobj()), pEvent);
        gdk_event_free(pEvent);
        pump();
    }
    void drag(const Point& from, const Point& to) { press(from); move(to); release(to); }
    void click(const Point& at) { press(at); release(at); }
    void undo() { pWin->get_ct_actions()->requested_step_back(); pump(); }
    void redo() { pWin->get_ct_actions()->requested_step_ahead(); pump(); }

    const std::vector<CtDrawingCanvas>& canvases()
    {
        return pBridge->getDocumentModel()->getNodeById(pWin->curr_tree_iter().get_node_id())->getDrawingCanvases();
    }
    const std::vector<CtDrawingStroke>& strokes() { return canvases().at(0).strokes; }

    CtMainWin* pWin{nullptr};
    CtCommandBridge* pBridge{nullptr};
    CtDrawingOverlay* pOverlay{nullptr};
    Gtk::DrawingArea* pDrawingArea{nullptr};
};

bool same_canvases(const std::vector<CtDrawingCanvas>& expected, const std::vector<CtDrawingCanvas>& canvases)
{
    if (expected.size() != canvases.size()) return false;
    for (size_t c = 0; c < expected.size(); ++c) {
        if (expected[c].x != canvases[c].x or expected[c].y != canvases[c].y or
            expected[c].width != canvases[c].width or expected[c].height != canvases[c].height or
            expected[c].strokes.size() != canvases[c].strokes.size()) return false;
        for (size_t s = 0; s < expected[c].strokes.size(); ++s) {
            if (expected[c].strokes[s].points != canvases[c].strokes[s].points or
                expected[c].strokes[s].type != canvases[c].strokes[s].type or
                expected[c].strokes[s].rotation != canvases[c].strokes[s].rotation) return false;
        }
    }
    return true;
}

// A drag of each kind that changes the canvas, with the ellipse selected
struct CanvasDrag { const char* name; CtDrawingTool tool; Point from, to; };
const CanvasDrag CANVAS_DRAGS[]{
    {"pencil", CtDrawingTool::Pencil, {300, 300}, {350, 330}},
    {"shape", CtDrawingTool::Shape, {300, 300}, {350, 330}},
    {"move the stroke", CtDrawingTool::Select, {240, 180}, {270, 200}},
    {"rotate the stroke", CtDrawingTool::Rotate, {240, 180}, {270, 200}},
    {"scale the stroke", CtDrawingTool::Scale, {260, 180}, {280, 160}},
    {"move the canvas", CtDrawingTool::Select, {300, 115}, {360, 175}},
    {"resize the canvas", CtDrawingTool::Select, {500, 400}, {560, 460}},
};

} // namespace

// The first one cancels what is half drawn, and the next ones change the finished steps
TEST_F(DrawingGuiTest, UndoAndRedoDuringADrag)
{
    run([this]() {
        pOverlay->setCurrentTool(CtDrawingTool::Pencil);
        drag({400, 200}, {450, 230});
        ASSERT_EQ(2u, strokes().size());
        undo(); // there is a step to redo
        const std::vector<CtDrawingCanvas> before = canvases();
        const std::vector<std::string> undoSteps = pBridge->getUndoStackDescriptions();
        const std::vector<std::string> redoSteps = pBridge->getRedoStackDescriptions();
        ASSERT_EQ(1u, redoSteps.size());
        for (const CanvasDrag& canvasDrag : CANVAS_DRAGS) {
            for (const bool isUndo : {true, false}) {
                SCOPED_TRACE(std::string{canvasDrag.name} + (isUndo ? ", undo" : ", redo"));
                pOverlay->setCurrentTool(CtDrawingTool::Scale);
                click({240, 180}); // selects the ellipse
                pOverlay->setCurrentTool(canvasDrag.tool);
                press(canvasDrag.from);
                move(canvasDrag.to);
                if (isUndo) undo(); else redo();
                EXPECT_TRUE(same_canvases(before, canvases()));
                // the button is still down
                move({canvasDrag.to.x + 10, canvasDrag.to.y + 10});
                release({canvasDrag.to.x + 10, canvasDrag.to.y + 10});
                EXPECT_TRUE(same_canvases(before, canvases()));
                EXPECT_TRUE(same_canvases(before, pWin->curr_tree_iter().get_drawing_canvases()));
                EXPECT_EQ(undoSteps, pBridge->getUndoStackDescriptions());
                EXPECT_EQ(redoSteps, pBridge->getRedoStackDescriptions());
                EXPECT_TRUE(pOverlay->isDrawingMode());
                if (HasFailure()) return;
            }
        }
        redo();
        EXPECT_EQ(2u, strokes().size());
    });
}

// Another page, or the end of the drawing mode
TEST_F(DrawingGuiTest, LeaveDuringADrag)
{
    run([this]() {
        // The other page has a canvas too, which stays as it is
        show("d");
        CtDrawingCanvas other;
        other.x = 20;
        other.width = 200;
        other.height = 150;
        add_canvas(other);
        show("b");
        const std::vector<CtDrawingCanvas> before = canvases();
        const std::vector<std::string> undoSteps = pBridge->getUndoStackDescriptions();
        for (const CanvasDrag& canvasDrag : CANVAS_DRAGS) {
            for (const bool otherPage : {true, false}) {
                SCOPED_TRACE(std::string{canvasDrag.name} + (otherPage ? ", other page" : ", end of the mode"));
                show("b");
                pOverlay->setDrawingMode(true);
                pOverlay->setCurrentTool(CtDrawingTool::Scale);
                click({240, 180}); // selects the ellipse
                pOverlay->setCurrentTool(canvasDrag.tool);
                pWin->update_window_save_not_needed();
                press(canvasDrag.from);
                move(canvasDrag.to);
                if (otherPage) {
                    show("d");
                    EXPECT_TRUE(same_canvases({other}, canvases()));
                }
                else {
                    pWin->get_ct_actions()->toggle_drawing_mode();
                }
                EXPECT_FALSE(pOverlay->isDrawingMode());
                release(canvasDrag.to);
                show("b");
                EXPECT_TRUE(same_canvases(before, canvases()));
                EXPECT_EQ(undoSteps, pBridge->getUndoStackDescriptions());
                EXPECT_FALSE(pWin->get_file_save_needed());
            }
        }
    });
}

// The drags of the tests above do change the canvas when they end
TEST_F(DrawingGuiTest, DragsChangeTheCanvas)
{
    run([this]() {
        const std::vector<CtDrawingCanvas> before = canvases();
        for (const CanvasDrag& canvasDrag : CANVAS_DRAGS) {
            SCOPED_TRACE(canvasDrag.name);
            pOverlay->setCurrentTool(CtDrawingTool::Scale);
            click({240, 180});
            pOverlay->setCurrentTool(canvasDrag.tool);
            drag(canvasDrag.from, canvasDrag.to);
            EXPECT_FALSE(same_canvases(before, canvases()));
            undo();
            EXPECT_TRUE(same_canvases(before, canvases()));
        }
    });
}

TEST_F(DrawingGuiTest, ClickOnAScaleHandleChangesNothing)
{
    run([this]() {
        pOverlay->setCurrentTool(CtDrawingTool::Scale);
        click({240, 180}); // selects the ellipse
        const std::vector<CtDrawingCanvas> before = canvases();
        const std::vector<std::string> undoSteps = pBridge->getUndoStackDescriptions();
        pWin->update_window_save_not_needed();
        click({260, 180});
        EXPECT_TRUE(same_canvases(before, canvases()));
        EXPECT_EQ(CtDrawingElementType::Ellipse, strokes()[0].type);
        EXPECT_EQ(undoSteps, pBridge->getUndoStackDescriptions());
        EXPECT_FALSE(pWin->get_file_save_needed());

        // It is still selected, and a drag scales it
        drag({260, 180}, {300, 140});
        EXPECT_EQ(undoSteps.size() + 1, pBridge->getUndoStackDescriptions().size());
        EXPECT_EQ(CtDrawingElementType::Freehand, strokes()[0].type);
        undo();
        EXPECT_TRUE(same_canvases(before, canvases()));
    });
}

// From a damaged document
TEST(DrawingColours, ColoursThatAreNotColoursAreBlack)
{
    CtDrawingStroke stroke;
    stroke.type = CtDrawingElementType::Rectangle;
    stroke.filled = true;
    stroke.points = {{50, 100}, {150, 200}};
    CtDrawingCanvas canvas;
    canvas.width = canvas.height = 300;
    canvas.bgOpacity = 1.0;
    const auto f_colours = [&](const char* background, const char* fill, const guint32 shownBackground, const guint32 shownFill) {
        SCOPED_TRACE(std::string{background} + " " + fill);
        canvas.bgColor = background;
        stroke.color = stroke.fillColor = fill;
        canvas.strokes = {stroke};
        auto rSurface = Cairo::ImageSurface::create(Cairo::FORMAT_RGB24, 300, 300);
        ASSERT_NO_THROW(CtDrawingOverlay::render_for_export(Cairo::Context::create(rSurface), canvas, 0.0, 0.0, 1.0));
        rSurface->flush();
        const auto f_pixel = [&](const int x, const int y) {
            return *reinterpret_cast<const guint32*>(rSurface->get_data() + y*rSurface->get_stride() + 4*x) & 0xffffffu;
        };
        EXPECT_EQ(shownBackground, f_pixel(250, 250));
        EXPECT_EQ(shownFill, f_pixel(100, 150));
    };
    f_colours("#ffffff", "#123456", 0xffffff, 0x123456);
    f_colours("#zzzzzz", "#ff0000", 0x000000, 0xff0000);
    f_colours("#ffffff", "#1234zz", 0xffffff, 0x000000);
    f_colours("#ffffff", "", 0xffffff, 0x000000);
}

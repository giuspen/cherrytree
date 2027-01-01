/*
 * ct_main_win_events.cc
 *
 * Copyright 2009-2026 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2026 Evgenii Gurianov <https://github.com/txe>
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 * Changed for CherryTree DocModel in 2026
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

#include "ct_main_win.h"
#include "ct_actions.h"
#include "ct_list.h"
#include "ct_command_bridge.h"
#include "ct_drawing.h"
#include "ct_drawing_commands.h"

// Asks for the password when treeIter is a locked protected area. Returns true
// when the node is accessible: either it was never locked, or it has just been
// unlocked. Shared by the tree selection handler and the restore on document
// open, so both behave the same.
bool CtMainWin::prompt_unlock_if_locked(CtTreeIter& treeIter)
{
    if (_no_gui or not treeIter) return true;
    if (not _uCtProtectedAreas->is_locked(treeIter.get_node_id())) return true;

    const Glib::ustring password = CtDialogs::ask_area_password_dialog(treeIter.get_node_name(), *this);
    if (password.empty()) return false; // cancelled
    Glib::ustring error;
    if (not _uCtProtectedAreas->unlock(treeIter.get_node_id(), password.raw(), error)) {
        CtDialogs::error_dialog(error, *this);
        return false;
    }
    _uCtTreestore->update_node_aux_icon(treeIter);
    return true;
}

bool CtMainWin::unlock_for_action(CtTreeIter treeIter)
{
    (void)prompt_unlock_if_locked(treeIter);
    return not treeIter or not _uCtProtectedAreas->is_locked(treeIter.get_node_id());
}

bool CtMainWin::confirm_move_out_of_area()
{
    return CtDialogs::question_dialog(Glib::ustring{"<b>"} + _("Move out of the Password Protected Area?") + "</b>\n\n" +
                                      _("This node and its subnodes will no longer be encrypted."), *this);
}

bool CtMainWin::confirm_copy_out_of_area()
{
    return CtDialogs::question_dialog(Glib::ustring{"<b>"} + _("Copy out of the Password Protected Area?") + "</b>\n\n" +
                                      _("The copy will not be encrypted."), *this);
}

bool CtMainWin::is_user_busy()
{
    return _is_user_busy(1, false/*hasOwnGrab*/);
}

bool CtMainWin::is_user_busy_for_agents()
{
#if GTKMM_MAJOR_VERSION < 4
    GtkWidget* const pGrabWidget = gtk_grab_get_current();
    if (pGrabWidget and 0 == g_strcmp0(CtDialogs::INFO_WITH_COPY, gtk_widget_get_name(pGrabWidget))) return _is_user_busy(2, true/*hasOwnGrab*/);
#endif
    return is_user_busy();
}

bool CtMainWin::_is_user_busy(const int numMainLoops, const bool hasOwnGrab)
{
    if (g_main_depth() > numMainLoops) return true; // a window is waiting for the user, or a search or an export is running
#if GTKMM_MAJOR_VERSION < 4
    if (not hasOwnGrab and gtk_grab_get_current()) return true;
    if (GdkWindow* const pGdkWindow = gtk_widget_get_window(GTK_WIDGET(gobj()))) {
        GdkModifierType state{static_cast<GdkModifierType>(0)};
        if (GdkSeat* const pSeat = gdk_display_get_default_seat(gdk_window_get_display(pGdkWindow))) {
            if (GdkDevice* const pPointer = gdk_seat_get_pointer(pSeat)) gdk_window_get_device_position(pGdkWindow, pPointer, nullptr, nullptr, &state);
        }
        if (state & (GDK_BUTTON1_MASK | GDK_BUTTON2_MASK | GDK_BUTTON3_MASK)) return true;
    }
#endif
    return _pDrawingOverlay and _pDrawingOverlay->is_in_the_middle();
}

#if GTKMM_MAJOR_VERSION < 4
// What the user does anywhere in the window, in its menus and in its dialogs
/*static*/gboolean CtMainWin::_on_any_widget_event(GSignalInvocationHint*, guint numParams, const GValue* pParams, gpointer pData)
{
    if (numParams < 2) return TRUE;
    const auto pEvent = static_cast<const GdkEvent*>(g_value_get_boxed(pParams + 1));
    if (not pEvent) return TRUE;
    switch (pEvent->type) {
        case GDK_KEY_PRESS: case GDK_BUTTON_PRESS: case GDK_BUTTON_RELEASE: case GDK_SCROLL:
        case GDK_TOUCH_BEGIN: case GDK_TOUCH_END: case GDK_DROP_START:
            break;
        default:
            return TRUE;
    }
    const auto pCtMainWin = static_cast<CtMainWin*>(pData);
    GtkWidget* const pTop = gtk_widget_get_toplevel(GTK_WIDGET(g_value_get_object(pParams)));
    if (pTop != GTK_WIDGET(pCtMainWin->gobj()) and dynamic_cast<CtMainWin*>(Glib::ObjectBase::_get_current_wrapper(G_OBJECT(pTop)))) {
        return TRUE; // another document
    }
    pCtMainWin->_uCtProtectedAreas->note_activity();
    return TRUE; // stay connected
}
#endif

void CtMainWin::_on_treeview_cursor_changed()
{
    if (_pCtCommandBridge->keepsShownPage()) return;
    _uCtProtectedAreas->note_activity();
    CtTreeIter treeIter = curr_tree_iter();
    if (not treeIter) {
        // just removed the last node on the tree?
        _prevTreeIter = treeIter;
        return;
    }
    const gint64 nodeId = treeIter.get_node_id();
    const gint64 nodeIdDataHolder = treeIter.get_node_id_data_holder();
    if (_prevTreeIter) {
        const gint64 prevNodeId = _prevTreeIter.get_node_id();
        if (prevNodeId == nodeId) {
            return;
        }
        const gint64 prevNodeIdDataHolder = _prevTreeIter.get_node_id_data_holder();
        _uCtTimelinePanel->on_node_leaving();
        // while its page is shown: the cell loses the keyboard only later
        if (not _pCtCommandBridge->isInUndoRedo()) _pCtCommandBridge->endWidgetEdit();
        Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = _prevTreeIter.get_node_text_buffer();
        if (pTextBuffer->get_modified()) {
            _fileSaveNeeded = true;
            pTextBuffer->set_modified(false);

            _pCtCommandBridge->endTextEditSession();
        }
        const int scr = round(_scrolledwindowText.get_vadjustment()->get_value());
        const int cur = pTextBuffer->property_cursor_position();
        _nodesVScrollPos[prevNodeIdDataHolder] = scr;
        _nodesCursorPos[prevNodeIdDataHolder] = cur;
        if (_nodesEditedSinceLastVisit.erase(prevNodeId) > 0) {
            _uCtTimelinePanel->updateCursorScroll(prevNodeId, cur, scr);
            _nodesLastCanvasEditPos.erase(prevNodeId);
        }
        //spdlog::debug("W[{}] scr={}, cur={}", prevNodeIdDataHolder, scr, cur);
    }

    // Landing on a locked protected area asks for its password. On cancel or on a
    // wrong password the selection bounces back, the same way a node whose
    // content cannot be loaded does just below.
    // Not in the middle of an undo or redo.
    if (user_active() and not _pCtCommandBridge->isUndoingOrRedoing() and not prompt_unlock_if_locked(treeIter)) {
        if (_prevTreeIter and _prevTreeIter.get_node_id() != treeIter.get_node_id()) {
            _uCtTreeview->set_cursor_safe(_prevTreeIter);
            return;
        }
    }

    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = treeIter.get_node_text_buffer();
    if (not pTextBuffer) {
        CtDialogs::error_dialog(str::format(_("Failed to retrieve the content of the node '%s'"), treeIter.get_node_name().raw()), *this);
        if (_prevTreeIter and _prevTreeIter.get_node_id() != nodeId and _prevTreeIter.get_node_buffer_already_loaded()) {
            _uCtTreeview->set_cursor_safe(_prevTreeIter);
        }
        return;
    }
    _uCtTreestore->text_view_apply_textbuffer(treeIter, &_ctTextview);
    _uCtTimelinePanel->on_node_switched();

    if (user_active() && !_pCtCommandBridge->isInUndoRedo()) {
        auto mapScrIter = _nodesVScrollPos.find(nodeIdDataHolder);
        auto mapCurIter = _nodesCursorPos.find(nodeIdDataHolder);
        if (mapScrIter != _nodesVScrollPos.end() and
            mapCurIter != _nodesCursorPos.end() and mapCurIter->second > 0)
        {
            const int scr = mapScrIter->second;
            const int cur = mapCurIter->second;
            text_view_apply_cursor_position(treeIter, cur, scr);
            //spdlog::debug("R[{}] scr={}, cur={}", nodeIdDataHolder, scr, cur);
        }
        else {
            text_view_apply_cursor_position(treeIter, 0, 0);
        }

        _uCtTimelinePanel->add_visit(treeIter);

        const bool is_bookmarked = _uCtTreestore->is_node_bookmarked(nodeId);
        menu_update_bookmark_menu_item(is_bookmarked);
        update_selected_node_statusbar_info();
        update_node_zoom_label();

        // Track visited nodes for navigation history
        // Skip when navigating via back/forward to preserve forward history
        if (not _navigatingHistory) {
            if (not _visitedNodes.empty() && _visitedNodesIdx < _visitedNodes.size()) {
                // If we're not at the end of history, truncate forward history
                size_t last_index = _visitedNodes.size() - 1;
                if (_visitedNodesIdx != last_index) {
                    _visitedNodes.erase(_visitedNodes.begin() + _visitedNodesIdx + 1, _visitedNodes.end());
                }
            }

            // Remove this node if it's already in history (avoid duplicates)
            if (!_pCtConfig->nodesOnNodeNameHeaderFIFO) {
                for (auto it = _visitedNodes.begin(); it != _visitedNodes.end(); ) {
                    if (*it == nodeId) {
                        it = _visitedNodes.erase(it);
                    } else {
                        ++it;
                    }
                }
            }

            // Add current node to history
            _visitedNodes.push_back(nodeId);
            _visitedNodesIdx = _visitedNodes.size() - 1;

            // Limit history size to 50 nodes
            while (_visitedNodes.size() > 50) {
                _visitedNodes.pop_front();
                if (_visitedNodesIdx > 0) _visitedNodesIdx--;
            }
        }

        window_header_update();
        window_header_update_lock_icon(treeIter.get_node_read_only());
        window_header_update_ghost_icon(treeIter.get_node_is_excluded_from_search() or treeIter.get_node_children_are_excluded_from_search());
        window_header_update_bookmark_icon(is_bookmarked);
    }

    // Deactivate drawing edit mode on node switch
    if (_pDrawingOverlay) {
        if (_pDrawingOverlay->isDrawingMode()) {
            _pDrawingOverlay->setDrawingMode(false);
        }
        _pDrawingOverlay->resetSelection();
        _pDrawingOverlay->updateScrollableExtent();
    }

    // Begin new edit session for command bridge AFTER cursor restoration,
    // so the session captures the correct initial cursor position.
    // Skip during undo/redo — those operations restart the session themselves.
    if (!_pCtCommandBridge->isInUndoRedo()) {
        _pCtCommandBridge->beginTextEditSession(nodeId);
    }

    _prevTreeIter = treeIter;
}

// GTK3 event handlers (not used in GTK4)
#if GTKMM_MAJOR_VERSION < 4
// The box of a to-do item is text, and its change is a step of its own
void CtMainWin::rotate_todo_status(const Glib::RefPtr<Gtk::TextBuffer>& buffer, const int offset)
{
    const bool is_page = buffer == curr_buffer(); // the cell of a table records its own text
    const auto f_record_from_here = [this, is_page]() {
        if (not is_page or not _pCtCommandBridge->isActive()) return;
        _pCtCommandBridge->endTextEditSession();
        _pCtCommandBridge->beginTextEditSession(curr_tree_iter().get_node_id());
    };
    f_record_from_here();
    CtList{_pCtConfig, buffer}.todo_list_rotate_status(buffer->get_iter_at_offset(offset));
    f_record_from_here();
}

bool CtMainWin::_on_treeview_button_press_event(GdkEventButton* event)
{
    // The node was selected before the click
    Gtk::TreePath path_at_click;
    const CtTreeIter currIter = curr_tree_iter();
    _isPressOnCurrNode = currIter and event->button == 1 and event->type == GDK_BUTTON_PRESS and
        _uCtTreeview->get_path_at_pos(static_cast<int>(event->x), static_cast<int>(event->y), path_at_click) and
        path_at_click == get_tree_store().get_path(currIter);
    return false;
}

bool CtMainWin::_on_treeview_button_release_event(GdkEventButton* event)
{
    if (event->button == 1 and _isPressOnCurrNode) {
        _isPressOnCurrNode = false;
        // A click on another node asks for the password when it is selected
        CtTreeIter currIter = curr_tree_iter();
        if (currIter and _uCtProtectedAreas->is_locked(currIter.get_node_id())) {
            Glib::signal_idle().connect_once([this, nodeId = currIter.get_node_id()]() {
                CtTreeIter treeIter = curr_tree_iter();
                if (treeIter and treeIter.get_node_id() == nodeId) (void)prompt_unlock_if_locked(treeIter);
            });
        }
        return false;
    }
    if (event->button == 3) {
        _uCtMenu->get_popup_menu(CtMenu::POPUP_MENU_TYPE::Node)->popup_at_pointer((GdkEvent*)event);
        return true;
    }
    return false;
}

#if GTKMM_MAJOR_VERSION >= 4
// GTK4: treeview button release handled by controllers; no legacy handler
#endif

bool CtMainWin::_on_window_key_press_event(GdkEventKey* event)
{
    _uCtProtectedAreas->note_activity();
    if (event->state & GDK_CONTROL_MASK) {
        if (GDK_KEY_Tab == event->keyval or GDK_KEY_ISO_Left_Tab == event->keyval) {
            _uCtActions->toggle_focus_tree_text();
            return true;
        }
        if ((GDK_KEY_v == event->keyval || GDK_KEY_V == event->keyval) &&
            CtDrawingOverlay::hasClipboard())
        {
            auto* bridge = get_command_bridge();
            auto treeIter = curr_tree_iter();
            if (bridge && bridge->isActive() && treeIter) {
                CtDrawingCanvas canvas = CtDrawingOverlay::getClipboard();
                auto hAdj = _scrolledwindowText.get_hadjustment();
                auto vAdj = _scrolledwindowText.get_vadjustment();
                double hScroll = hAdj ? hAdj->get_value() : 0.0;
                double vScroll = vAdj ? vAdj->get_value() : 0.0;
                double zoom = get_rt_zoom_scale_factor();
                double vpW = _scrolledwindowText.get_allocated_width();
                double vpH = _scrolledwindowText.get_allocated_height();
                canvas.x = (hScroll + vpW * 0.5 - canvas.width * zoom * 0.5) / zoom;
                canvas.y = (vScroll + vpH * 0.5 - canvas.height * zoom * 0.5) / zoom;
                auto cmd = std::make_unique<AddCanvasCommand>(
                    bridge->getDocumentModel(), treeIter.get_node_id(),
                    std::move(canvas));
                bridge->executeCommand(std::move(cmd));
                update_window_save_needed(CtSaveNeededUpdType::None, true);
                if (_pDrawingOverlay) _pDrawingOverlay->refresh();
                return true;
            }
        }
    }
    return false;
}

void CtMainWin::_on_treeview_event_after(GdkEvent* event)
{
    if (event->type == GDK_BUTTON_PRESS and event->button.button == 1) {
        if (_pCtConfig->treeClickFocusText) {
            _ctTextview.mm().grab_focus();
        }
        if (_pCtConfig->treeClickExpand) {
            _tree_just_auto_expanded = false;
            Gtk::TreePath path_at_click;
            if (get_tree_view().get_path_at_pos((int)event->button.x, (int)event->button.y, path_at_click)) {
                if (!get_tree_view().row_expanded(path_at_click)) {
                    get_tree_view().expand_row(path_at_click, false);
                    _tree_just_auto_expanded = true;
                }
            }
        }
    }
    if (event->type == GDK_BUTTON_PRESS && event->button.button == 2 /* wheel click */) {
        auto path = get_tree_store().get_path(curr_tree_iter());
        if (_uCtTreeview->row_expanded(path))
            _uCtTreeview->collapse_row(path);
        else
            _uCtTreeview->expand_row(path, true);
    }
    else if (event->type == GDK_2BUTTON_PRESS and event->button.button == 1) {
        // _on_treeview_row_activated works better for double-click
        // but it doesn't work with one click
        // in this case use real double click
        if (_pCtConfig->treeClickExpand) {
            Gtk::TreePath path_at_click;
            if (get_tree_view().get_path_at_pos((int)event->button.x, (int)event->button.y, path_at_click)) {
                if (path_at_click == get_tree_store().get_path(curr_tree_iter()))
                {
                    if (_uCtTreeview->row_expanded(path_at_click))
                        _uCtTreeview->collapse_row(path_at_click);
                    else
                        _uCtTreeview->expand_row(path_at_click, false);
                }
            }
        }
    }
}

#if GTKMM_MAJOR_VERSION >= 4
// GTK4: treeview event-after moved to controllers; no legacy handler
#endif

void CtMainWin::_on_treeview_row_activated(const Gtk::TreeModel::Path& path, Gtk::TreeViewColumn*)
{
    // _on_treeview_row_activated works better for double-click
    // but it doesn't work with one click
    // in this case use real double click
    if (_pCtConfig->treeClickExpand)
        return;
    if (_uCtTreeview->row_expanded(path))
        _uCtTreeview->collapse_row(path);
    else
        _uCtTreeview->expand_row(path, false);
}

void CtMainWin::_on_treeview_row_expanded(const Gtk::TreeModel::iterator& iter, const Gtk::TreeModel::Path&)
{
    if (not iter) {
        return;
    }
    const gint64 node_id = iter->get_value(_uCtTreestore->get_columns().colNodeUniqueId);
    _treeExpandedNodeIds.insert(node_id);
    if (_treeRestoreInProgress) {
        return;
    }
    _treeRestoreInProgress = true;
    _treeview_restore_expanded_descendants(iter);
    _treeRestoreInProgress = false;
}

void CtMainWin::_on_treeview_row_collapsed(const Gtk::TreeModel::iterator& iter, const Gtk::TreeModel::Path&)
{
    if (not iter) {
        return;
    }
    const gint64 node_id = iter->get_value(_uCtTreestore->get_columns().colNodeUniqueId);
    _treeExpandedNodeIds.erase(node_id);
}

void CtMainWin::_treeview_restore_expanded_descendants(const Gtk::TreeModel::iterator& iter)
{
    if (not iter) {
        return;
    }
    const CtTreeModelColumns& columns = _uCtTreestore->get_columns();
    const Gtk::TreeNodeChildren children = iter->children();
    for (auto child_iter = children.begin(); child_iter != children.end(); ++child_iter) {
        const gint64 node_id = child_iter->get_value(columns.colNodeUniqueId);
        if (_treeExpandedNodeIds.count(node_id) > 0) {
            Gtk::TreePath path = _uCtTreestore->get_path(child_iter);
            if (not _uCtTreeview->row_expanded(path)) {
                _uCtTreeview->expand_row(path, false);
            }
        }
        _treeview_restore_expanded_descendants(child_iter);
    }
}

bool CtMainWin::_on_treeview_test_collapse_row(const Gtk::TreeModel::iterator&,const Gtk::TreeModel::Path&)
{
    // to fix one click
    if (_pCtConfig->treeClickExpand) {
        if (_tree_just_auto_expanded) {
            _tree_just_auto_expanded = false;
            return true;
        }
    }
    return false;
}

bool CtMainWin::_on_treeview_key_press_event(GdkEventKey* event)
{
    if (not curr_tree_iter()) return false;
    if (event->state & GDK_MOD1_MASK) {
    }
    else if (event->state & GDK_CONTROL_MASK) {
        auto reduce = [](Gtk::TreeModel::iterator first, std::function<Gtk::TreeModel::iterator(Gtk::TreeModel::iterator)> operatr)->Gtk::TreeModel::iterator{
            Gtk::TreeModel::iterator result;
            for (auto next = operatr(first); next; next = operatr(next))
                result = next;
            return result;
        };
        if (GDK_KEY_Up == event->keyval) {
            auto fist_sibling = reduce(curr_tree_iter(), [](Gtk::TreeModel::iterator iter) { return --iter;});
            if (fist_sibling)
                get_tree_view().set_cursor_safe(fist_sibling);
            return true;
        }
        if (GDK_KEY_Down == event->keyval) {
            auto last_sibling = reduce(curr_tree_iter(), [](Gtk::TreeModel::iterator iter) { return ++iter;});
            if (last_sibling)
                get_tree_view().set_cursor_safe(last_sibling);
            return true;
        }
        if (GDK_KEY_Left == event->keyval) {
            auto fist_parent = reduce(curr_tree_iter(), [](Gtk::TreeModel::iterator iter) { return iter->parent();});
            if (fist_parent)
                get_tree_view().set_cursor_safe(fist_parent);
            return true;
        }
        if (GDK_KEY_Right == event->keyval) {
            auto last_child = reduce(curr_tree_iter(), [](Gtk::TreeModel::iterator iter) { return iter->children().begin();});
            if (last_child)
                get_tree_view().set_cursor_safe(last_child);
            return true;
        }
        if (GDK_KEY_plus == event->keyval or GDK_KEY_KP_Add == event->keyval or GDK_KEY_equal == event->keyval) {
            _zoom_tree(true);
            return true;
        }
        if (GDK_KEY_minus == event->keyval or GDK_KEY_KP_Subtract == event->keyval) {
            _zoom_tree(false);
            return true;
        }
        if (GDK_KEY_0 == event->keyval or GDK_KEY_KP_0 == event->keyval) {
            _zoom_tree(std::nullopt);
            return true;
        }
    }
    else {
        if (GDK_KEY_Left == event->keyval) {
            if (_uCtTreeview->row_expanded(_uCtTreestore->get_path(curr_tree_iter())))
                _uCtTreeview->collapse_row(_uCtTreestore->get_path(curr_tree_iter()));
            else if (curr_tree_iter().parent())
                get_tree_view().set_cursor_safe(curr_tree_iter().parent());
            return true;
        }
        if (GDK_KEY_Right == event->keyval) {
            get_tree_view().expand_row(get_tree_store().get_path(curr_tree_iter()), false);
            return true;
        }
        if (GDK_KEY_Return == event->keyval or GDK_KEY_KP_Enter == event->keyval) {
            auto p = get_tree_store().get_path(curr_tree_iter());
            if (_uCtTreeview->row_expanded(p))
                _uCtTreeview->collapse_row(p);
            else
                _uCtTreeview->expand_row(p, false);
            return true;
        }
        if (GDK_KEY_Menu == event->keyval) {
            auto* pMenu = _uCtMenu->get_popup_menu(CtMenu::POPUP_MENU_TYPE::Node);
            pMenu->popup_at_widget(_uCtTreeview.get(), Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, (GdkEvent*)event);
            return true;
        }
        if (GDK_KEY_Tab == event->keyval or GDK_KEY_ISO_Left_Tab == event->keyval) {
            _uCtActions->toggle_focus_tree_text();
            return true;
        }
        if (GDK_KEY_Delete == event->keyval) {
            _uCtActions->node_delete();
            return true;
        }
        {
            const gunichar unicode_char = gdk_keyval_to_unicode(event->keyval);
            if (unicode_char != 0 && g_unichar_isalnum(unicode_char)) {
                Glib::ustring entryStr{1, unicode_char};
                _uCtActions->command_selnode_str(entryStr);
                return true;
            }
        }
    }
    return false;
}

bool CtMainWin::_on_treeview_popup_menu()
{
    auto* pMenu = _uCtMenu->get_popup_menu(CtMenu::POPUP_MENU_TYPE::Node);
    g_autoptr(GdkEvent) pEvent = gtk_get_current_event();
    if (pEvent) {
        pMenu->popup_at_pointer(pEvent);
    }
    return true;
}

bool CtMainWin::_on_treeview_scroll_event(GdkEventScroll* event)
{
    if (!(event->state & GDK_CONTROL_MASK))
        return false;
    if (event->direction == GDK_SCROLL_UP || event->direction == GDK_SCROLL_DOWN)
        _zoom_tree(event->direction == GDK_SCROLL_DOWN);
    if (event->direction == GDK_SCROLL_SMOOTH && event->delta_y != 0)
        _zoom_tree(event->delta_y < 0);
    return true;
}
#endif /* GTKMM_MAJOR_VERSION < 4 */

// Place the cursor on the link under the mouse, unless the link is in the selected text
void CtMainWin::place_cursor_on_hovering_link(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer)
{
    const int linkOffset = hovering_link_iter_offset();
    Gtk::TextIter target_iter = pTextBuffer->get_iter_at_offset(linkOffset);
    if (not target_iter) return;
    Gtk::TextIter iter_sel_start, iter_sel_end;
    if (pTextBuffer->get_selection_bounds(iter_sel_start, iter_sel_end) and
        linkOffset >= iter_sel_start.get_offset() and
        linkOffset <= iter_sel_end.get_offset())
    {
        return;
    }
    pTextBuffer->place_cursor(target_iter);
}

// Extend the Default Right-Click Menu
#if GTKMM_MAJOR_VERSION < 4
void CtMainWin::_on_textview_populate_popup(Gtk::Menu* menu)
{
    if (curr_tree_iter().get_node_syntax_highlighting() == CtConst::RICH_TEXT_ID) {
        for (auto child: menu->get_children()) {
            if (auto menuItem = dynamic_cast<Gtk::MenuItem*>(child)) {
                if (menuItem->get_label() == "_Paste") {
                    menuItem->set_sensitive(true);
                    break;
                }
            }
        }

        if (hovering_link_iter_offset() >= 0) {
            place_cursor_on_hovering_link(curr_buffer());
            for (auto iter : menu->get_children()) menu->remove(*iter);
            get_ct_menu().build_popup_menu(menu, CtMenu::POPUP_MENU_TYPE::Link);
        }
        else {
            for (auto iter : menu->get_children()) menu->remove(*iter);
            get_ct_menu().build_popup_menu(menu, CtMenu::POPUP_MENU_TYPE::Text);
        }
    }
    else {
        for (auto iter : menu->get_children()) menu->remove(*iter);
        _uCtActions->getCtMainWin()->get_ct_menu().build_popup_menu(menu, CtMenu::POPUP_MENU_TYPE::Code);
    }
}
#endif

// Update the cursor image if the pointer moved
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtMainWin::_on_textview_motion_notify_event(GdkEventMotion* event)
{
    Gtk::TextView& textView = _ctTextview.mm();
    if (not textView.get_cursor_visible()) {
        textView.set_cursor_visible(true);
    }
    //textView.reset_cursor_blink();
    CtTreeIter ctTreeIter = curr_tree_iter();
    if (ctTreeIter.get_node_is_code()) {
        textView.get_window(Gtk::TEXT_WINDOW_TEXT)->set_cursor(Gdk::Cursor::create(textView.get_display(), Gdk::XTERM));
        return false;
    }
    auto textWindow = textView.get_window(Gtk::TEXT_WINDOW_TEXT);
    if (not textWindow or event->window != textWindow->gobj()) {
        // over an object of the page, for example the cell of a table, that handles its own links
        return false;
    }
    int x, y;
    textView.window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, (int)event->x, (int)event->y, x, y);
    _ctTextview.cursor_and_tooltips_handler(x, y);
    return false;
}
#endif

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
// Update the cursor image if the window becomes visible (e.g. when a window covering it got iconified)
bool CtMainWin::_on_textview_visibility_notify_event(GdkEventVisibility*)
{
    CtTreeIter ct_tree_iter = curr_tree_iter();
    if (not ct_tree_iter) {
        return false;
    }
    const auto syntax_highl = ct_tree_iter.get_node_syntax_highlighting();
    if (CtConst::RICH_TEXT_ID != syntax_highl and CtConst::PLAIN_TEXT_ID != syntax_highl) {
        _ctTextview.mm().get_window(Gtk::TEXT_WINDOW_TEXT)->set_cursor(Gdk::Cursor::create(_ctTextview.mm().get_display(), Gdk::XTERM));
        return false;
    }
    int x, y, bx, by;
    Gdk::ModifierType mask;
    _ctTextview.mm().get_window(Gtk::TEXT_WINDOW_TEXT)->get_pointer(x, y, mask);
    _ctTextview.mm().window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, x, y, bx, by);
    _ctTextview.cursor_and_tooltips_handler(bx, by);
    return false;
}
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

#if GTKMM_MAJOR_VERSION < 4
bool CtMainWin::_on_window_configure_event(GdkEventConfigure*/*configure_event*/)
{
    auto f_update_configs = [this](){
        _pCtConfig->winIsMaximised = is_maximized();
        if (not _pCtConfig->winIsMaximised) {
            get_position(_pCtConfig->winRect[0], _pCtConfig->winRect[1]);
            get_size(_pCtConfig->winRect[2], _pCtConfig->winRect[3]);
        }
    };
    const bool prevWinIsMaximised = _pCtConfig->winIsMaximised;
    f_update_configs();
    if (prevWinIsMaximised and _pCtConfig->winIsMaximised) {
        // when unmaximising, the maximised flag takes a moment to go down
        Glib::signal_idle().connect_once([f_update_configs](){
            f_update_configs();
        });
    }
    return false;
}
#endif

void CtMainWin::_on_textview_size_allocate(Gtk::Allocation& allocation)
{
    // When treeRightSide=true, pack1 is the text area (Gtk::EXPAND) and pack2 is the tree (Gtk::FILL).
    // property_position() is the pack1 (text) width, which grows as the window expands.
    // To avoid hpanedPos growing on each start, always store the tree width (stable FILL child).
    if (_pCtConfig->treeRightSide) {
        _pCtConfig->hpanedPos = _hPaned.get_allocation().get_width() - _hPaned.property_position();
    }
    else {
        _pCtConfig->hpanedPos = _hPaned.property_position();
    }
    _pCtConfig->vpanedPos = _vPaned.property_position();
    if (_uCtTimelinePanel->get_widget().get_visible()) {
        _pCtConfig->hpanedRightPos = _hPanedRight.get_allocation().get_width() - _hPanedRight.property_position();
    }
    if (allocation.get_width() <= 0) {
        return;
    }

    const bool first_allocation = (_prevTextviewWidth == 0);
    const bool width_changed = (_prevTextviewWidth != allocation.get_width());
    _prevTextviewWidth = allocation.get_width();
    if (not first_allocation and not width_changed) {
        return;
    }

    CtTreeIter ct_tree_iter = curr_tree_iter();
    if (ct_tree_iter) {
        std::list<CtAnchoredWidget*> widgets = ct_tree_iter.get_anchored_widgets_fast();
        for (CtAnchoredWidget* pWidget : widgets) {
            pWidget->apply_width_height(allocation.get_width());
#if GTKMM_MAJOR_VERSION >= 4
            pWidget->show();
            pWidget->queue_draw();
#endif
        }
#if GTKMM_MAJOR_VERSION >= 4
        _ctTextview.mm().queue_draw();
#endif
    }
}

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtMainWin::_on_textview_event(GdkEvent* event)
{
    if (event->type != GDK_KEY_PRESS)
        return false;

    // what is typed is recorded, also after something else has ended the recording
    if (not event->key.is_modifier and _ctTextview.mm().has_focus()) _pCtCommandBridge->recordPage();

    auto curr_buffer = _ctTextview.get_buffer();
    if (event->key.state & Gdk::SHIFT_MASK) {
        if (event->key.keyval == GDK_KEY_ISO_Left_Tab) {
            if (not curr_buffer->get_has_selection()) {
                auto iter_insert = curr_buffer->get_insert()->get_iter();
                CtListInfo list_info = CtList{_pCtConfig, curr_buffer}.get_paragraph_list_info(iter_insert);
                if (list_info and list_info.level) {
                    _ctTextview.list_change_level(iter_insert, list_info, false);
                    return true;
                }
            }
            else {
                Gtk::TextIter iter_sel_start, iter_sel_end;
                curr_buffer->get_selection_bounds(iter_sel_start, iter_sel_end);
                return CtList{_pCtConfig, curr_buffer}.selection_indent(iter_sel_start, iter_sel_end, false/*level_increase*/);
            }
        }
    }
    if (GDK_KEY_Return == event->key.keyval or GDK_KEY_KP_Enter == event->key.keyval) {
        auto iter_insert = curr_buffer->get_insert()->get_iter();
        if (iter_insert)
            cursor_key_press() = iter_insert.get_offset();
        else
            cursor_key_press() = -1;
        // End the current session BEFORE the newline is inserted
        // so "one" and the newline become separate undo entries
        if (_ctTextview.mm().has_focus() && _pCtCommandBridge && _pCtCommandBridge->isActive()) {
            _pCtCommandBridge->endTextEditSession();
            _pCtCommandBridge->beginTextEditSession(curr_tree_iter().get_node_id());
        }
    }
    else if (GDK_KEY_BackSpace == event->key.keyval or GDK_KEY_Delete == event->key.keyval) {
        // End the current session BEFORE deletion so typed text and deletion
        // become separate undo entries
        if (_ctTextview.mm().has_focus() && _pCtCommandBridge && _pCtCommandBridge->isActive()) {
            _pCtCommandBridge->endTextEditSession();
            _pCtCommandBridge->beginTextEditSession(curr_tree_iter().get_node_id());
        }
    }
    else if (GDK_KEY_Menu == event->key.keyval) {
        if (curr_tree_iter().get_node_syntax_highlighting() == CtConst::RICH_TEXT_ID) {
            if (not curr_buffer->get_has_selection()) return false;
            Gtk::TextIter iter_sel_start, iter_sel_end;
            curr_buffer->get_selection_bounds(iter_sel_start, iter_sel_end);
            int num_chars = iter_sel_end.get_offset() - iter_sel_start.get_offset();
            if (num_chars != 1) return false;
            auto widgets = curr_tree_iter().get_anchored_widgets(iter_sel_start.get_offset(), iter_sel_start.get_offset());
            if (widgets.empty()) return false;
            if (CtImageAnchor* anchor = dynamic_cast<CtImageAnchor*>(widgets.front())) {
                _uCtActions->curr_anchor_anchor = anchor;
                _uCtActions->object_set_selection(anchor);
                auto* pMenu = _uCtMenu->get_popup_menu(CtMenu::POPUP_MENU_TYPE::Anchor);
                pMenu->popup_at_widget(&_ctTextview.mm(), Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, (GdkEvent*)event);
            }
            else if (CtImagePng* image = dynamic_cast<CtImagePng*>(widgets.front())) {
                _uCtActions->curr_image_anchor = image;
                _uCtActions->object_set_selection(image);
                _uCtMenu->find_action("img_link_dismiss")->signal_set_visible->emit(not image->get_link().empty());
                auto* pMenu = _uCtMenu->get_popup_menu(CtMenu::POPUP_MENU_TYPE::Image);
                pMenu->popup_at_widget(&_ctTextview.mm(), Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, (GdkEvent*)event);
            }
            return true;
        }
    }
    else if (GDK_KEY_Tab == event->key.keyval or GDK_KEY_ISO_Left_Tab == event->key.keyval) {
        if (not curr_buffer->get_has_selection()) {
            auto iter_insert = curr_buffer->get_insert()->get_iter();
            CtListInfo list_info = CtList{_pCtConfig, curr_buffer}.get_paragraph_list_info(iter_insert);
            if (list_info) {
                _ctTextview.list_change_level(iter_insert, list_info, true);
                return true;
            }
        }
        else {
            Gtk::TextIter iter_sel_start, iter_sel_end;
            curr_buffer->get_selection_bounds(iter_sel_start, iter_sel_end);
            const int num_chars = iter_sel_end.get_offset() - iter_sel_start.get_offset();
            if (CtList{_pCtConfig, curr_buffer}.selection_indent(iter_sel_start, iter_sel_end, true/*level_increase*/)) {
                return true;
            }
            // No list items or non-list lines: fall back to widget/table navigation.
            if (curr_tree_iter().get_node_syntax_highlighting() == CtConst::RICH_TEXT_ID) {
                if (num_chars != 1) {
                    return false;
                }
                auto widgets = curr_tree_iter().get_anchored_widgets(iter_sel_start.get_offset(), iter_sel_start.get_offset());
                if (widgets.empty()) {
                    return false;
                }
                if (dynamic_cast<CtTableCommon*>(widgets.front())) {
                    curr_buffer->place_cursor(iter_sel_end);
                    _ctTextview.mm().grab_focus();
                    return true;
                }
                return false;
            }
        }
    }
    else if (event->key.state & Gdk::CONTROL_MASK) {
        if (not (event->key.state & Gdk::MOD1_MASK)) {
            if (GDK_KEY_space == event->key.keyval) {
                if (_try_move_focus_to_anchored_widget_if_on_it()) {
                    return true;
                }
                auto iter_insert = _ctTextview.get_buffer()->get_insert()->get_iter();
                CtListInfo list_info = CtList{_pCtConfig, curr_buffer}.get_paragraph_list_info(iter_insert);
                if (list_info and list_info.type == CtListType::Todo) {
                    if (_uCtActions->_is_curr_node_not_read_only_or_error()) {
                        rotate_todo_status(curr_buffer, list_info.startoffs + 3*list_info.level);
                        return true;
                    }
                }
            }
            if (GDK_KEY_plus == event->key.keyval or GDK_KEY_KP_Add == event->key.keyval or GDK_KEY_equal == event->key.keyval) {
                _ctTextview.zoom_text(true, curr_tree_iter().get_node_syntax_highlighting());
                return true;
            }
            if (GDK_KEY_minus == event->key.keyval or GDK_KEY_KP_Subtract == event->key.keyval) {
                _ctTextview.zoom_text(false, curr_tree_iter().get_node_syntax_highlighting());
                return true;
            }
            if (GDK_KEY_0 == event->key.keyval or GDK_KEY_KP_0 == event->key.keyval) {
                _ctTextview.zoom_text(std::nullopt, curr_tree_iter().get_node_syntax_highlighting());
                return true;
            }
        }
    }
    return false;
}
#endif

// Called after every event on the SourceView
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtMainWin::_on_textview_event_after(GdkEvent* event)
{
    _uCtProtectedAreas->note_activity();
    // Guard: GTK3 propagates event-after from embedded child anchor widgets (codeboxes,
    // rich cells) up to the parent text view, rewriting event->button.window to the
    // parent's own window in the process — so window-pointer comparison cannot distinguish
    // "own" from "propagated" events.  Instead, use keyboard focus: embedded widgets take
    // focus when clicked, so if the main text view no longer has focus the event came from
    // an embedded widget that has its own event_after handler.
    auto _isOwnButtonEvent = [&]() -> bool {
        return _ctTextview.mm().has_focus();
    };
    if (event->type == GDK_2BUTTON_PRESS and (1 == event->button.button or 2 == event->button.button)) {
        if (_isOwnButtonEvent()) _ctTextview.for_event_after_double_click_button12(event);
    }
    if (event->type == GDK_3BUTTON_PRESS and (1 == event->button.button or 2 == event->button.button)) {
        if (_isOwnButtonEvent()) _ctTextview.for_event_after_triple_click_button12(event);
    }
    else if (event->type == GDK_BUTTON_PRESS or event->type == GDK_KEY_PRESS) {
        if (event->type == GDK_BUTTON_PRESS) {
            if (_isOwnButtonEvent()) _ctTextview.for_event_after_button_press(event);
        }
        if (event->type == GDK_KEY_PRESS) {
            _ctTextview.for_event_after_key_press(event, curr_tree_iter().get_node_syntax_highlighting());
        }
    }
    else if (event->type == GDK_BUTTON_RELEASE) {
        if (_pCtConfig->wordCountOn) {
            update_selected_node_statusbar_info();
        }
    }
    else if (event->type == GDK_KEY_RELEASE) {
        if ((GDK_KEY_Return == event->key.keyval or GDK_KEY_KP_Enter == event->key.keyval) &&
            _ctTextview.mm().has_focus()) {
            if (_pCtCommandBridge && _pCtCommandBridge->isActive()) {
                spdlog::debug("Key release (enter): ending text edit session after newline");
                _pCtCommandBridge->endTextEditSession();
                _pCtCommandBridge->beginTextEditSession(curr_tree_iter().get_node_id());
            }
        }
        else if ((event->key.keyval == GDK_KEY_space || event->key.keyval == GDK_KEY_Tab) && _ctTextview.mm().has_focus()) {
            // End session after space/tab - the character is included in the session with the word
            if (_pCtCommandBridge && _pCtCommandBridge->isActive()) {
                spdlog::debug("Key release (space/tab): ending text edit session after word+space/tab");
                _pCtCommandBridge->endTextEditSession();
                _pCtCommandBridge->beginTextEditSession(curr_tree_iter().get_node_id());
            }
        }
        else if ((GDK_KEY_BackSpace == event->key.keyval or GDK_KEY_Delete == event->key.keyval) &&
            _ctTextview.mm().has_focus()) {
            // End session after delete to finalize it as its own command
            if (_pCtCommandBridge && _pCtCommandBridge->isActive()) {
                spdlog::debug("Key release (backspace/delete): ending text edit session after deletion");
                _pCtCommandBridge->endTextEditSession();
                _pCtCommandBridge->beginTextEditSession(curr_tree_iter().get_node_id());
            }
        }
        if (_pCtConfig->wordCountOn) {
            Gtk::TextIter iter_sel_start;
            Gtk::TextIter iter_sel_end;
            const bool has_selection = _ctTextview.get_buffer()->get_selection_bounds(iter_sel_start, iter_sel_end);
            if (has_selection or
                GDK_KEY_Return == event->key.keyval or
                GDK_KEY_KP_Enter == event->key.keyval or
                event->key.keyval == GDK_KEY_space)
            {
                update_selected_node_statusbar_info();
            }
        }
    }
}
#endif

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtMainWin::_on_textview_scroll_event(GdkEventScroll* event)
{
    if (!(event->state & GDK_CONTROL_MASK))
        return false;
    if (event->direction == GDK_SCROLL_UP || event->direction == GDK_SCROLL_DOWN)
        _ctTextview.zoom_text(event->direction == GDK_SCROLL_DOWN, curr_tree_iter().get_node_syntax_highlighting());
    if (event->direction == GDK_SCROLL_SMOOTH && event->delta_y != 0)
        _ctTextview.zoom_text(event->delta_y < 0, curr_tree_iter().get_node_syntax_highlighting());
    return true;
}
#endif

// GTK3 Drag & Drop for TreeView
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtMainWin::_on_treeview_drag_motion(const Glib::RefPtr<Gdk::DragContext>& /*context*/,
                                         int x,
                                         int y,
                                         guint /*time*/)
{
    // DND events don't have a 'state' field, so gtk_get_current_event_state fails.
    // Actively poll the pointer/keyboard state from the window instead.
    Gdk::ModifierType rawState = static_cast<Gdk::ModifierType>(0);
    if (auto window = _uCtTreeview->get_window()) {
        int px, py;
        window->get_pointer(px, py, rawState);
    }

    _drag_shift_held = (rawState & Gdk::SHIFT_MASK) != 0;
    //spdlog::debug("drag_motion: rawState=0x{:x} shift={}", (unsigned)rawState, _drag_shift_held);

    if (y < CtConst::TREE_DRAG_EDGE_PROX or y > (_uCtTreeview->get_allocation().get_height() - CtConst::TREE_DRAG_EDGE_PROX)) {
        const int delta = y < CtConst::TREE_DRAG_EDGE_PROX ? -CtConst::TREE_DRAG_EDGE_SCROLL : CtConst::TREE_DRAG_EDGE_SCROLL;
        Gtk::Scrollbar* vscroll_obj = _scrolledwindowTree.get_vscrollbar();
        vscroll_obj->set_value(vscroll_obj->get_value() + delta);
    }
    if (x < CtConst::TREE_DRAG_EDGE_PROX or x > (_uCtTreeview->get_allocation().get_width() - CtConst::TREE_DRAG_EDGE_PROX)) {
        const int delta = x < CtConst::TREE_DRAG_EDGE_PROX ? -CtConst::TREE_DRAG_EDGE_SCROLL : CtConst::TREE_DRAG_EDGE_SCROLL;
        Gtk::Scrollbar* hscroll_obj = _scrolledwindowTree.get_hscrollbar();
        hscroll_obj->set_value(hscroll_obj->get_value() + delta);
    }
    Gtk::TreePath treePath;
    Gtk::TreeViewDropPosition treeDropPos{Gtk::TREE_VIEW_DROP_BEFORE};
    if (_uCtTreeview->get_dest_row_at_pos(x, y, treePath, treeDropPos)) {
        _uCtTreeview->set_drag_dest_row(treePath, treeDropPos);
    }
    return true;
}

void CtMainWin::_on_treeview_drag_data_received(const Glib::RefPtr<Gdk::DragContext>& context,
                                                int x,
                                                int y,
                                                const Gtk::SelectionData& selection_data,
                                                guint /*info*/,
                                                guint time)
{
    auto on_scope_exit = scope_guard([&](void*) { context->drag_finish(false, false, time); });
    Gtk::TreePath treePathDest;
    Gtk::TreeViewDropPosition treeDropPos{Gtk::TREE_VIEW_DROP_BEFORE};
    if (not _uCtTreeview->get_dest_row_at_pos(x, y, treePathDest, treeDropPos)) {
        return;
    }
    const std::string treePathSrcStr = selection_data.get_data_as_string();
    if (treePathSrcStr.empty()) {
        return;
    }
    Gtk::TreePath treePathSrc{treePathSrcStr};
    if (treePathDest == treePathSrc) {
        return;
    }
    CtTreeIter drag_iter = _uCtTreestore->get_iter(treePathSrc);
    if (not drag_iter) {
        return;
    }
    CtTreeIter drop_iter = _uCtTreestore->get_iter(treePathDest);
    if (not drop_iter) {
        return;
    }
    CtTreeIter move_towards_top_iter = drop_iter.parent();
    while (move_towards_top_iter) {
        if (move_towards_top_iter == drag_iter) {
            CtDialogs::error_dialog(_("The new parent can't be one of his children!"), *this);
            return;
        }
        move_towards_top_iter = move_towards_top_iter.parent();
    }
    // Use the Shift state captured during the last drag_motion event
    const bool keep_focus = _drag_shift_held;
    spdlog::debug("drag_data_received: keep_focus={} _drag_shift_held={}", keep_focus, _drag_shift_held);
    if (treeDropPos == Gtk::TREE_VIEW_DROP_BEFORE) {
        auto prev_iter = drop_iter;
        --prev_iter;
        _uCtActions->node_move_after(drag_iter, drop_iter.parent(), prev_iter, true/*set_first*/, keep_focus);
    }
    else if (treeDropPos == Gtk::TREE_VIEW_DROP_AFTER) {
        _uCtActions->node_move_after(drag_iter, drop_iter.parent(), drop_iter, false/*set_first*/, keep_focus);
    }
    else {
        _uCtActions->node_move_after(drag_iter, drop_iter, Gtk::TreeModel::iterator{}, false/*set_first*/, keep_focus);
    }
}

void CtMainWin::_on_treeview_drag_data_get(const Glib::RefPtr<Gdk::DragContext>& /*context*/,
                                           Gtk::SelectionData& selection_data,
                                           guint /*info*/,
                                           guint /*time*/)
{
    Gtk::TreeModel::iterator sel_iter = _uCtTreeview->get_selection()->get_selected();
    if (sel_iter) {
        const Glib::ustring treePathStr = _uCtTreeview->get_model()->get_path(sel_iter).to_string();
        selection_data.set("UTF8_STRING", 8, (const guint8*)treePathStr.c_str(), (int)treePathStr.size());
    }
}
#else
// GTK4 TreeView Drag & Drop
void CtMainWin::_setup_treeview_drag_and_drop_gtk4()
{
    // DragSource for moving nodes within tree
    _treeDragSource4 = Gtk::DragSource::create();
    _treeDragSource4->set_actions(Gdk::DragAction::MOVE);
    _treeDragSource4->signal_drag_begin().connect(sigc::mem_fun(*this, &CtMainWin::_on_treeview_drag_source_prepare_gtk4));
    _uCtTreeview->add_controller(_treeDragSource4);

    // DropTarget for receiving node path strings
    _treeDropTarget4 = Gtk::DropTarget::create(G_VALUE_TYPE(Glib::Value<Glib::ustring>().gobj()), Gdk::DragAction::MOVE);
    _treeDropTarget4->signal_drop().connect(sigc::mem_fun(*this, &CtMainWin::_on_treeview_drop_target_drop_gtk4), false);
    _uCtTreeview->add_controller(_treeDropTarget4);
}

void CtMainWin::_on_treeview_drag_source_prepare_gtk4(const Glib::RefPtr<Gdk::Drag>& /*drag*/)
{
    // Placeholder: selection path will be provided via content provider in future implementation
}

bool CtMainWin::_on_treeview_drop_target_drop_gtk4(const Glib::ValueBase& /*value*/, double /*x*/, double /*y*/)
{
    // Placeholder: implement node move logic using path string extracted from value
    return false;
}
#endif

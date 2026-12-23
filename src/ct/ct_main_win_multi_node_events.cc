/*
 * ct_main_win_multi_node_events.cc
 *
 * Copyright 2009-2026
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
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
#include <algorithm>
#include <cmath>
#include <unordered_set>

CtSelectedHierarchy CtSelectedHierarchy::build(const std::vector<CtTreeIter>& nodes)
{
    CtSelectedHierarchy hierarchy;
    std::unordered_set<gint64> selected_ids;
    selected_ids.reserve(nodes.size());
    for (const CtTreeIter& iter : nodes) {
        if (iter) selected_ids.insert(iter.get_node_id());
    }
    for (const CtTreeIter& iter : nodes) {
        if (not iter) continue;
        gint64 parent_id{-1};
        for (CtTreeIter parent = iter.parent(); parent; parent = parent.parent()) {
            const gint64 candidate_id = parent.get_node_id();
            if (selected_ids.count(candidate_id) > 0) {
                parent_id = candidate_id;
                break;
            }
        }
        if (parent_id >= 0) {
            hierarchy.children_by_parent_id[parent_id].push_back(iter);
        }
        else {
            hierarchy.roots.push_back(iter);
        }
    }
    return hierarchy;
}

const std::vector<CtTreeIter>& CtSelectedHierarchy::children_of(gint64 parent_id) const
{
    static const std::vector<CtTreeIter> empty;
    const auto it = children_by_parent_id.find(parent_id);
    return it == children_by_parent_id.end() ? empty : it->second;
}

CtTreeIter CtMainWin::tree_cursor_iter()
{
    if (not _uCtTreeview or not _uCtTreestore) return CtTreeIter{};
    Gtk::TreeModel::Path path;
    Gtk::TreeViewColumn* pColumn{nullptr};
    _uCtTreeview->get_cursor(path, pColumn);
    if (path.empty()) return CtTreeIter{};
    if (auto iter = _uCtTreeview->get_model()->get_iter(path)) {
        return _uCtTreestore->to_ct_tree_iter(iter);
    }
    return CtTreeIter{};
}

std::vector<CtTreeIter> CtMainWin::selected_tree_iters(bool unique_data_holders)
{
    std::vector<CtTreeIter> selected;
    if (not _uCtTreeview or not _uCtTreestore) return selected;
    std::unordered_set<gint64> seen;
    for (auto path : _uCtTreeview->get_selection()->get_selected_rows()) {
        CtTreeIter iter = _uCtTreestore->get_iter(path);
        if (iter and (not unique_data_holders or seen.insert(iter.get_node_id_data_holder()).second)) {
            selected.push_back(iter);
        }
    }
    return selected;
}

std::vector<CtTreeIter> CtMainWin::selected_tree_iters_or_cursor(bool unique_data_holders)
{
    auto selected = selected_tree_iters(unique_data_holders);
    if (selected.empty()) {
        if (CtTreeIter cursor = tree_cursor_iter()) {
            selected.push_back(cursor);
        }
    }
    return selected;
}

std::vector<gint64> CtMainWin::selected_tree_node_ids()
{
    std::vector<gint64> ids;
    for (const CtTreeIter& iter : selected_tree_iters(false)) {
        ids.push_back(iter.get_node_id());
    }
    return ids;
}

void CtMainWin::restore_tree_selection(const std::vector<gint64>& node_ids, gint64 cursor_id)
{
    if (node_ids.empty()) return;
    if (std::find(node_ids.begin(), node_ids.end(), cursor_id) == node_ids.end()) {
        cursor_id = node_ids.front();
    }
    const bool was_rebuilding = _multiNodeEditorRebuilding;
    _multiNodeEditorRebuilding = true;
    {
        auto on_scope_exit = scope_guard([&](void*) {
            _multiNodeEditorRebuilding = was_rebuilding;
        });
        if (CtTreeIter cursor = _uCtTreestore->get_node_from_node_id(cursor_id)) {
            _uCtTreeview->expand_to_path(_uCtTreestore->get_path(cursor));
            _uCtTreeview->set_cursor(_uCtTreestore->get_path(cursor));
        }
        auto selection = _uCtTreeview->get_selection();
        selection->unselect_all();
        for (const gint64 id : node_ids) {
            if (CtTreeIter iter = _uCtTreestore->get_node_from_node_id(id)) {
                const auto path = _uCtTreestore->get_path(iter);
                _uCtTreeview->expand_to_path(path);
                selection->select(path);
            }
        }
    }
    if (not was_rebuilding) {
        _on_treeview_selection_changed();
    }
}

void CtMainWin::begin_multi_node_tree_update()
{
    _multiNodeEditorRebuilding = true;
    _clear_multi_node_editor();
    _activeTreeIter = CtTreeIter{};
    _prevTreeIter = CtTreeIter{};
}

void CtMainWin::end_multi_node_tree_update()
{
    _multiNodeEditorRebuilding = false;
    _on_treeview_selection_changed();
}

std::vector<CtTreeIter> CtMainWin::selected_tree_root_iters()
{
    auto selected = selected_tree_iters(false);

    std::unordered_set<gint64> selected_ids;
    for (const CtTreeIter& iter : selected) {
        selected_ids.insert(iter.get_node_id());
    }

    std::vector<CtTreeIter> roots;
    roots.reserve(selected.size());

    for (const CtTreeIter& iter : selected) {
        bool has_selected_ancestor = false;
        for (CtTreeIter parent = iter.parent(); parent; parent = parent.parent()) {
            if (selected_ids.count(parent.get_node_id()) > 0) {
                has_selected_ancestor = true;
                break;
            }
        }
        if (not has_selected_ancestor) {
            roots.push_back(iter);
        }
    }

    return roots;
}

std::vector<CtTreeIter> CtMainWin::selected_tree_root_iters_or_cursor()
{
    auto roots = selected_tree_root_iters();
    if (roots.empty()) {
        if (CtTreeIter cursor = tree_cursor_iter()) {
            roots.push_back(cursor);
        }
    }
    return roots;
}

void CtMainWin::_store_previous_editor_state(CtTreeIter next_tree_iter)
{
    if (not _prevTreeIter or (_prevTreeIter.get_node_id() == next_tree_iter.get_node_id())) return;

    const gint64 prev_node_id_data_holder = _prevTreeIter.get_node_id_data_holder();
    auto pTextBuffer = _prevTreeIter.get_node_text_buffer();
    if (pTextBuffer->get_modified()) {
        _fileSaveNeeded = true;
        pTextBuffer->set_modified(false);
        _ctStateMachine.update_state(_prevTreeIter);
    }
    _nodesCursorPos[prev_node_id_data_holder] = pTextBuffer->property_cursor_position();
    if (not _multiNodeMode) {
        _nodesVScrollPos[prev_node_id_data_holder] = round(_scrolledwindowText.get_vadjustment()->get_value());
    }
}

void CtMainWin::_set_active_editor(CtTreeIter tree_iter, CtTextView* pTextView, const bool update_history)
{
    if (_multiNodeEditorRebuilding or not tree_iter or not pTextView) return;
    _store_previous_editor_state(tree_iter);
    _activeTreeIter = tree_iter;
    _pActiveTextview = pTextView;
    _prevTreeIter = tree_iter;

    if (user_active()) {
        const bool is_bookmarked = _uCtTreestore->is_node_bookmarked(tree_iter.get_node_id());
        menu_update_bookmark_menu_item(is_bookmarked);
        window_header_update();
        window_header_update_lock_icon(tree_iter.get_node_read_only());
        window_header_update_ghost_icon(tree_iter.get_node_is_excluded_from_search() or tree_iter.get_node_children_are_excluded_from_search());
        window_header_update_bookmark_icon(is_bookmarked);
        update_selected_node_statusbar_info();
    }
    if (update_history) {
        _ctStateMachine.node_selected_changed(tree_iter.get_node_id_data_holder());
    }
}

#if GTKMM_MAJOR_VERSION < 4

void CtMainWin::_reselect_tree_nodes(const std::vector<gint64>& node_ids)
{
    const bool was_rebuilding = _multiNodeEditorRebuilding;
    _multiNodeEditorRebuilding = true;
    {
        auto on_scope_exit = scope_guard([&](void*) {
            _multiNodeEditorRebuilding = was_rebuilding;
        });
        auto selection = _uCtTreeview->get_selection();
        for (const gint64 node_id : node_ids) {
            CtTreeIter iter = _uCtTreestore->get_node_from_node_id(node_id);
            if (iter) selection->select(_uCtTreestore->get_path(iter));
        }
    }
    if (not was_rebuilding and not _treePreservingSelectionOnPress) {
        _on_treeview_selection_changed();
    }
}

bool CtMainWin::_multi_node_tree_button_press(GdkEventButton* event)
{
    _treeRightClickSelectionIds.clear();
    _treePreservingSelectionOnPress = false;
    if (event->button == 1) {
        _treeDragSelectionIds.clear();
        _treeDragSourceNodeId = -1;
        _treeDragStarted = false;
    }
    if (event->button != 1 and event->button != 3) return false;
    Gtk::TreeModel::Path path;
    if (not _uCtTreeview->get_path_at_pos(static_cast<int>(event->x), static_cast<int>(event->y), path)) return false;
    CtTreeIter clicked = _uCtTreestore->get_iter(path);
    if (not clicked) return false;
    const auto selection = _uCtTreeview->get_selection();
    if (event->button == 1) {
        _treeDragSourceNodeId = clicked.get_node_id();
        // Modified clicks change the selection; snapshot those at drag-data-get.
        if (selection->is_selected(path) and not (event->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK))) {
            _treeDragSelectionIds = selected_tree_node_ids();
        }
    }
    else if (selection->is_selected(path)) {
        _treeRightClickSelectionIds = selected_tree_node_ids();
    }
    _treePreservingSelectionOnPress = (_treeDragSelectionIds.size() > 1 or _treeRightClickSelectionIds.size() > 1);
    return false;
}

void CtMainWin::_multi_node_tree_button_release(GdkEventButton* event)
{
    _treePreservingSelectionOnPress = false;
    if (event->button == 1) {
        /*
         * A normal click on a member of a multi-selection temporarily
         * preserved the group on button press so that a possible drag
         * could start with the whole selection.
         *
         * If no drag actually started, restore normal GTK behaviour:
         * leave only the clicked row selected.
         */
        if (not _treeDragStarted and _treeDragSelectionIds.size() > 1) {
            Gtk::TreeModel::Path path;
            if (_uCtTreeview->get_path_at_pos(
                    static_cast<int>(event->x),
                    static_cast<int>(event->y),
                    path))
            {
                const bool was_rebuilding = _multiNodeEditorRebuilding;
                _multiNodeEditorRebuilding = true;
                {
                    auto on_scope_exit = scope_guard([&](void*) {
                        _multiNodeEditorRebuilding = was_rebuilding;
                    });
                    auto selection = _uCtTreeview->get_selection();
                    selection->unselect_all();
                    selection->select(path);
                }
                if (not was_rebuilding) {
                    _on_treeview_selection_changed();
                }
                if (_pCtConfig->treeClickFocusText and not (event->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK))) {
                    get_text_view().mm().grab_focus();
                }
            }
        }

        if (not _treeDragStarted) {
            _treeDragSelectionIds.clear();
            _treeDragSourceNodeId = -1;
        }
    }
}

void CtMainWin::_multi_node_tree_event_after(GdkEvent* event)
{
    if (event->type == GDK_BUTTON_PRESS &&
        event->button.button == 3 && not _treeRightClickSelectionIds.empty())
    {
        _reselect_tree_nodes(_treeRightClickSelectionIds);
        _treeRightClickSelectionIds.clear();
    }
    if (event->type == GDK_BUTTON_PRESS && event->button.button == 1) {
        /* Preserve the captured group while the press may become a drag. */
        if (_treeDragSelectionIds.size() > 1) {
            _reselect_tree_nodes(_treeDragSelectionIds);
        }
    }
    if (event->type == GDK_BUTTON_PRESS) {
        _treePreservingSelectionOnPress = false;
    }
}

#endif /* GTKMM_MAJOR_VERSION < 4 */

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)

void CtMainWin::_multi_node_drag_data_received(
    const Glib::RefPtr<Gdk::DragContext>& context,
    int x,
    int y,
    const Gtk::SelectionData& selection_data,
    guint time)
{
    bool move_performed = false;
    const bool keep_focus = _drag_shift_held;

    auto on_scope_exit = scope_guard([&](void*) {
        const auto selection_ids = _treeDragSelectionIds;
        const gint64 cursor_id = _treeDragSourceNodeId;

        _treeDragSelectionIds.clear();
        _treeDragSourceNodeId = -1;
        _treeDragStarted = false;

        context->drag_finish(move_performed, false, time);

        // GTK finishes the drag after this handler. Shift must also bypass
        // the deferred restoration, which would expand the destination.
        if (not (move_performed and keep_focus)) {
            Glib::signal_idle().connect_once(sigc::track_obj(
                [this, selection_ids, cursor_id]() {
                    restore_tree_selection(selection_ids, cursor_id);
                }, *this));
        }
    });

    Gtk::TreePath destination;
#if GTKMM_MAJOR_VERSION >= 4
    Gtk::TreeView::DropPosition position{Gtk::TreeView::DropPosition::BEFORE};
#else
    Gtk::TreeViewDropPosition position{Gtk::TREE_VIEW_DROP_BEFORE};
#endif
    if (not _uCtTreeview->get_dest_row_at_pos(x, y, destination, position)) return;
    const auto source = selection_data.get_data_as_string();
    if (source.empty()) return;
    move_performed = _move_tree_nodes_on_drop(source, x, y, keep_focus);
}

void CtMainWin::_multi_node_drag_data_get(Gtk::SelectionData& selection_data)
{
    CtTreeIter iter = _treeDragSourceNodeId >= 0
                   ? _uCtTreestore->get_node_from_node_id(_treeDragSourceNodeId) : tree_cursor_iter();
    if (not iter) return;
    _treeDragStarted = true;
    if (_treeDragSelectionIds.empty()) {
        _treeDragSelectionIds = selected_tree_node_ids();
        if (std::find(_treeDragSelectionIds.begin(), _treeDragSelectionIds.end(), iter.get_node_id()) == _treeDragSelectionIds.end()) {
            _treeDragSelectionIds = {iter.get_node_id()};
        }
    }
    if (_treeDragSelectionIds.size() > 1) {
        _reselect_tree_nodes(_treeDragSelectionIds);
    }

    const auto path = _uCtTreestore->get_path(iter).to_string();
    selection_data.set("UTF8_STRING", 8, reinterpret_cast<const guint8*>(path.c_str()), static_cast<int>(path.size()));
}

#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

bool CtMainWin::_move_tree_nodes_on_drop(const Glib::ustring& source_path_str, int x, int y, bool keep_focus)
{
    Gtk::TreePath destination;
#if GTKMM_MAJOR_VERSION >= 4
    using DropPos = Gtk::TreeView::DropPosition;
    constexpr DropPos kDropBefore = DropPos::BEFORE;
    constexpr DropPos kDropAfter = DropPos::AFTER;
#else
    using DropPos = Gtk::TreeViewDropPosition;
    constexpr DropPos kDropBefore = Gtk::TREE_VIEW_DROP_BEFORE;
    constexpr DropPos kDropAfter = Gtk::TREE_VIEW_DROP_AFTER;
#endif
    DropPos position{kDropBefore};
    if (not _uCtTreeview->get_dest_row_at_pos(x, y, destination, position)) return false;
    if (source_path_str.empty()) return false;
    Gtk::TreePath source_path{source_path_str};
    CtTreeIter drag = _uCtTreestore->get_iter(source_path);

    CtTreeIter drop = _uCtTreestore->get_iter(destination);
    if (not drag or not drop) return false;

    const gint64 drag_id = drag.get_node_id();
    if (std::find(_treeDragSelectionIds.begin(), _treeDragSelectionIds.end(), drag_id) == _treeDragSelectionIds.end()) {
        _treeDragSelectionIds = {drag_id};
    }
    std::unordered_set<gint64> selected(_treeDragSelectionIds.begin(), _treeDragSelectionIds.end());
    std::vector<gint64> node_ids;
    for (const gint64 id : _treeDragSelectionIds) {
        CtTreeIter iter = _uCtTreestore->get_node_from_node_id(id);
        if (not iter) return false;
        CtTreeIter ancestor = iter.parent();
        while (ancestor and not selected.count(ancestor.get_node_id())) ancestor = ancestor.parent();
        if (not ancestor) node_ids.push_back(id);
    }
    if (node_ids.empty()) return false;

    CtTreeIter parent = _uCtTreestore->get_node_from_node_id(node_ids.front()).parent();
    const gint64 parent_id = parent ? parent.get_node_id() : -1;
    for (const gint64 id : node_ids) {
        CtTreeIter iter_parent = _uCtTreestore->get_node_from_node_id(id).parent();
        if ((iter_parent ? iter_parent.get_node_id() : -1) != parent_id) {
            CtDialogs::error_dialog(_("Multiple selected nodes must have the same parent."), *this);
            return false;
        }
    }

    const std::unordered_set<gint64> moving(node_ids.begin(), node_ids.end());
    if (moving.count(drop.get_node_id())) return false;
    CtTreeIter new_parent = (position == kDropBefore or position == kDropAfter)
                         ? drop.parent() : drop;
    for (CtTreeIter ancestor = new_parent; ancestor; ancestor = ancestor.parent()) {
        if (moving.count(ancestor.get_node_id())) {
            CtDialogs::error_dialog(_("The new parent can't be one of his children!"), *this);
            return false;
        }
    }

    Gtk::TreeModel::iterator sibling;
    bool set_first = false;
    if (position == kDropBefore) {
        sibling = drop;
        while (--sibling) {
            if (not moving.count(_uCtTreestore->to_ct_tree_iter(sibling).get_node_id())) break;
        }
        set_first = not sibling;
    }
    else if (position == kDropAfter) sibling = drop;
    _uCtActions->nodes_move_after(node_ids, new_parent, sibling, set_first, keep_focus);
    return true;
}

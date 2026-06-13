/*
 * ct_main_win_events.cc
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
#include "ct_list.h"
#include <unordered_set>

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

std::vector<CtTreeIter> CtMainWin::selected_tree_iters()
{
    std::vector<CtTreeIter> ret;
    if (not _uCtTreeview or not _uCtTreestore) return ret;

    std::unordered_set<gint64> seen_data_holders;
    for (const auto& path : _uCtTreeview->get_selection()->get_selected_rows()) {
        auto iter = _uCtTreeview->get_model()->get_iter(path);
        if (not iter) continue;
        CtTreeIter tree_iter = _uCtTreestore->to_ct_tree_iter(iter);
        const gint64 data_holder_id = tree_iter.get_node_id_data_holder();
        if (seen_data_holders.insert(data_holder_id).second) {
            ret.push_back(tree_iter);
        }
    }
    return ret;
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

CtMainWin::CtMultiNodeSection* CtMainWin::_find_multi_node_section(const gint64 node_id, CtTextView* pTextView)
{
    for (const auto& section : _multiNodeSections) {
        if (section->textView == pTextView and section->treeIter.get_node_id() == node_id) {
            return section.get();
        }
    }
    return nullptr;
}

void CtMainWin::_update_multi_node_section_height(CtTextView& text_view)
{
    auto buffer = text_view.get_buffer();
    if (not buffer) return;
    const int line_count = std::max(1, buffer->get_line_count());
    text_view.mm().set_size_request(-1, std::max(80, line_count * 24 + 24));
}

void CtMainWin::_clear_multi_node_editor()
{
    if (not _multiNodeMode and _multiNodeSections.empty()) return;
    _multiNodeEditorRebuilding = true;
    ++_multiNodeEditorGeneration;

    // Event handlers can run synchronously while focused widgets are removed.
    // Stop exposing a temporary text view before disconnecting or destroying it.
    _pActiveTextview = &_ctTextview;
    _uCtTreestore->disconnect_text_view_connections();

    for (auto& section : _multiNodeSections) {
        section->focusConnection.disconnect();
        section->heightConnection.disconnect();
    }
    for (auto& section : _multiNodeSections) {
        if (section->usesScrolledWindow) {
#if GTKMM_MAJOR_VERSION >= 4
            section->scrolledWindow.set_child(nullptr);
#else
            section->scrolledWindow.remove();
#endif
            _multiNodeBox.remove(section->scrolledWindow);
        }
        else {
            _multiNodeBox.remove(section->textView->mm());
        }
        if (section->titleAdded) _multiNodeBox.remove(section->title);
        if (section->separatorAdded) _multiNodeBox.remove(section->separator);
    }
    if (_multiNodePageBarVisible) {
        _multiNodePageBar.hide();
        _multiNodePageBarVisible = false;
    }
    _multiNodeSections.clear();

#if GTKMM_MAJOR_VERSION >= 4
    _scrolledwindowText.set_child(_ctTextview.mm());
    _scrolledwindowText.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
#else
    _scrolledwindowText.remove();
    _scrolledwindowText.add(_ctTextview.mm());
    _scrolledwindowText.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    _ctTextview.mm().show();
#endif
    _scrolledwindowText.set_overlay_scrolling(static_cast<bool>(_pCtConfig->overlayScroll));
    _multiNodeMode = false;
    _ctTextview.set_scroll_beyond_last_line(_pCtConfig->scrollBeyondLastLine);
    _multiNodeEditorRebuilding = false;
}

void CtMainWin::_show_multi_node_editor(const std::vector<CtTreeIter>& tree_iters, size_t requested_page_start)
{
    if (tree_iters.size() < 2) return;
    const gint64 active_node_id = _activeTreeIter ? _activeTreeIter.get_node_id() : -1;
    const gint64 cursor_node_id = tree_cursor_iter() ? tree_cursor_iter().get_node_id() : -1;
    _clear_multi_node_editor();
    _multiNodeEditorRebuilding = true;
    const guint64 generation = ++_multiNodeEditorGeneration;
    _uCtTreestore->disconnect_text_view_connections();

#if GTKMM_MAJOR_VERSION >= 4
    _scrolledwindowText.set_child(_multiNodeBox);
#else
    _scrolledwindowText.remove();
    _scrolledwindowText.add(_multiNodeBox);
#endif
    _multiNodeMode = true;

    size_t page_start = requested_page_start;
    if (page_start == static_cast<size_t>(-1)) {
        auto cursor_iter = std::find_if(tree_iters.begin(), tree_iters.end(), [cursor_node_id](const CtTreeIter& iter){
            return iter.get_node_id() == cursor_node_id;
        });
        const size_t cursor_index = cursor_iter == tree_iters.end() ? 0 : std::distance(tree_iters.begin(), cursor_iter);
        page_start = (cursor_index / MULTI_NODE_PAGE_SIZE) * MULTI_NODE_PAGE_SIZE;
    }
    if (page_start >= tree_iters.size()) {
        page_start = ((tree_iters.size() - 1) / MULTI_NODE_PAGE_SIZE) * MULTI_NODE_PAGE_SIZE;
    }
    _multiNodePageStart = page_start;
    const size_t page_end = std::min(tree_iters.size(), page_start + MULTI_NODE_PAGE_SIZE);

    gint64 estimated_page_height{0};
    for (size_t i = page_start; i < page_end; ++i) {
        const auto buffer = tree_iters[i].get_node_text_buffer();
        const int line_count = buffer ? std::max(1, buffer->get_line_count()) : 1;
        estimated_page_height += std::min<gint64>(MULTI_NODE_SAFE_TOTAL_HEIGHT,
                                                 static_cast<gint64>(line_count) * 24 + 24);
    }
    const bool compact_sections = tree_iters.size() > MULTI_NODE_PAGE_SIZE or
                                  estimated_page_height > MULTI_NODE_SAFE_TOTAL_HEIGHT;

    if (compact_sections) {
        // The outer scroller navigates between sections. Reserve its scrollbar
        // space so it cannot cover the section-local scrollbars.
#if GTKMM_MAJOR_VERSION >= 4
        _scrolledwindowText.set_policy(Gtk::PolicyType::NEVER, Gtk::PolicyType::AUTOMATIC);
#else
        _scrolledwindowText.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
#endif
        _scrolledwindowText.set_overlay_scrolling(false);
    }

    if (tree_iters.size() > MULTI_NODE_PAGE_SIZE) {
        _multiNodePageLabel.set_text(str::format(_("Showing selected nodes %s-%s of %s"),
                                                std::to_string(page_start + 1),
                                                std::to_string(page_end),
                                                std::to_string(tree_iters.size())));
        _multiNodePrevButton.set_sensitive(page_start > 0);
        _multiNodeNextButton.set_sensitive(page_end < tree_iters.size());
#if GTKMM_MAJOR_VERSION >= 4
        _multiNodePageBar.show();
#else
        _multiNodePrevButton.show();
        _multiNodePageLabel.show();
        _multiNodeNextButton.show();
        _multiNodePageBar.show();
#endif
        _multiNodePageBarVisible = true;
    }

    gint64 main_view_node_id = active_node_id;
    if (std::none_of(tree_iters.begin() + page_start, tree_iters.begin() + page_end, [main_view_node_id](const CtTreeIter& iter){
        return iter.get_node_id() == main_view_node_id;
    })) {
        main_view_node_id = cursor_node_id;
    }
    if (std::none_of(tree_iters.begin() + page_start, tree_iters.begin() + page_end, [main_view_node_id](const CtTreeIter& iter){
        return iter.get_node_id() == main_view_node_id;
    })) {
        main_view_node_id = tree_iters[page_start].get_node_id();
    }

    CtMultiNodeSection* pActiveSection{nullptr};
    bool main_view_used{false};
    for (size_t i = page_start; i < page_end; ++i) {
        auto section = std::make_unique<CtMultiNodeSection>();
        section->treeIter = tree_iters[i];
        if (not main_view_used and tree_iters[i].get_node_id() == main_view_node_id) {
            section->textView = &_ctTextview;
            main_view_used = true;
        }
        else {
            section->ownedTextView = std::make_unique<CtTextView>(this);
            section->textView = section->ownedTextView.get();
            _connect_text_view_events(*section->textView);
        }

        if (i > page_start) {
#if GTKMM_MAJOR_VERSION >= 4
            _multiNodeBox.append(section->separator);
#else
            _multiNodeBox.pack_start(section->separator, false, false);
#endif
            section->separatorAdded = true;
        }
        if (_pCtConfig->multiNodeShowTitles) {
            const Glib::ustring title = _pCtConfig->nodeNameHeaderShowFullPath ?
                Glib::ustring{CtMiscUtil::get_node_hierarchical_name(tree_iters[i], " / ", false)} : tree_iters[i].get_node_name();
            section->title.set_markup("<b>" + str::xml_escape(title) + "</b>");
            section->title.set_xalign(0.0f);
            section->title.set_margin_start(8);
            section->title.set_margin_top(6);
            section->title.set_margin_bottom(4);
#if GTKMM_MAJOR_VERSION >= 4
            _multiNodeBox.append(section->title);
#else
            _multiNodeBox.pack_start(section->title, false, false);
#endif
            section->titleAdded = true;
        }

        CtTreeIter iter_for_binding = section->treeIter;
        _uCtTreestore->text_view_apply_textbuffer(iter_for_binding, section->textView, false, false);
        section->textView->set_scroll_beyond_last_line(_pCtConfig->scrollBeyondLastLine and i + 1 == page_end);
        if (compact_sections) {
            section->usesScrolledWindow = true;
#if GTKMM_MAJOR_VERSION >= 4
            section->scrolledWindow.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
#else
            section->scrolledWindow.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
#endif
            section->scrolledWindow.set_overlay_scrolling(false);
            section->scrolledWindow.set_size_request(-1, MULTI_NODE_SECTION_MAX_HEIGHT);
#if GTKMM_MAJOR_VERSION >= 4
            section->scrolledWindow.set_child(section->textView->mm());
            section->textView->mm().set_hexpand(true);
            _multiNodeBox.append(section->scrolledWindow);
#else
            section->scrolledWindow.add(section->textView->mm());
            _multiNodeBox.pack_start(section->scrolledWindow, false, false);
#endif
        }
        else {
#if GTKMM_MAJOR_VERSION >= 4
            _multiNodeBox.append(section->textView->mm());
            section->textView->mm().set_hexpand(true);
#else
            _multiNodeBox.pack_start(section->textView->mm(), false, false);
#endif
            _update_multi_node_section_height(*section->textView);
        }

        CtMultiNodeSection* pSection = section.get();
        const gint64 node_id = section->treeIter.get_node_id();
        CtTextView* pTextView = section->textView;
        section->focusConnection = section->textView->mm().property_has_focus().signal_changed().connect([this, generation, node_id, pTextView](){
            if (_multiNodeEditorRebuilding or generation != _multiNodeEditorGeneration) return;
            CtMultiNodeSection* section = _find_multi_node_section(node_id, pTextView);
            if (section and section->textView->mm().has_focus()) {
                _set_active_editor(section->treeIter, section->textView);
            }
        });
        section->heightConnection = section->textView->get_buffer()->signal_changed().connect([this, generation, node_id, pTextView, compact_sections](){
            if (_multiNodeEditorRebuilding or generation != _multiNodeEditorGeneration) return;
            if (not compact_sections) {
                CtMultiNodeSection* section = _find_multi_node_section(node_id, pTextView);
                if (not section) return;
                _update_multi_node_section_height(*section->textView);
            }
        });
        if (tree_iters[i].get_node_id() == main_view_node_id) pActiveSection = pSection;
        _multiNodeSections.push_back(std::move(section));
    }

#if GTKMM_MAJOR_VERSION >= 4
    _multiNodeBox.show();
#else
    _multiNodeBox.show_all();
#endif
    _multiNodeEditorRebuilding = false;
    if (pActiveSection) {
        _set_active_editor(pActiveSection->treeIter, pActiveSection->textView);
    }
}

void CtMainWin::refresh_multi_node_editor()
{
    if (_multiNodeEditorRebuilding) return;
    const auto selected = selected_tree_iters();
    if (selected.size() > 1) _show_multi_node_editor(selected);
}

void CtMainWin::set_show_line_numbers(const bool show)
{
    _ctTextview.set_show_line_numbers(show);
    for (const auto& section : _multiNodeSections) {
        if (section->textView != &_ctTextview) {
            section->textView->set_show_line_numbers(show);
        }
    }
}

void CtMainWin::set_scroll_beyond_last_line(const bool enabled)
{
    if (_multiNodeMode) {
        for (size_t i = 0; i < _multiNodeSections.size(); ++i) {
            _multiNodeSections[i]->textView->set_scroll_beyond_last_line(enabled and i + 1 == _multiNodeSections.size());
        }
    }
    else {
        _ctTextview.set_scroll_beyond_last_line(enabled);
    }
}

void CtMainWin::activate_editor_for_widget(CtAnchoredWidget* pWidget)
{
    if (_multiNodeEditorRebuilding or not _multiNodeMode or not pWidget) return;
    for (const auto& section : _multiNodeSections) {
        const auto widgets = section->treeIter.get_anchored_widgets_fast();
        if (std::find(widgets.begin(), widgets.end(), pWidget) != widgets.end()) {
            _set_active_editor(section->treeIter, section->textView);
            return;
        }
    }
}

void CtMainWin::_on_treeview_cursor_changed()
{
    if (_multiNodeEditorRebuilding) return;
    auto selected = selected_tree_iters();
    if (selected.size() > 1) {
        _show_multi_node_editor(selected);
        return;
    }

    _clear_multi_node_editor();
    CtTreeIter treeIter = selected.empty() ? tree_cursor_iter() : selected.front();
    if (not treeIter) {
        _activeTreeIter = CtTreeIter{};
        _prevTreeIter = CtTreeIter{};
        _pActiveTextview = &_ctTextview;
        _uCtTreestore->text_view_apply_textbuffer(treeIter, &_ctTextview);
        return;
    }
    const gint64 nodeId = treeIter.get_node_id();
    const gint64 nodeIdDataHolder = treeIter.get_node_id_data_holder();
    if (_prevTreeIter and _prevTreeIter.get_node_id() == nodeId and _activeTreeIter.get_node_id() == nodeId) return;
    _store_previous_editor_state(treeIter);

    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = treeIter.get_node_text_buffer();
    if (not pTextBuffer) {
        CtDialogs::error_dialog(str::format(_("Failed to retrieve the content of the node '%s'"), treeIter.get_node_name().raw()), *this);
        if (_prevTreeIter and _prevTreeIter.get_node_id() != nodeId and _prevTreeIter.get_node_buffer_already_loaded()) {
            _uCtTreeview->set_cursor_safe(_prevTreeIter);
        }
        return;
    }
    _uCtTreestore->text_view_apply_textbuffer(treeIter, &_ctTextview);
    _activeTreeIter = treeIter;
    _pActiveTextview = &_ctTextview;

    if (user_active()) {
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

        _set_active_editor(treeIter, &_ctTextview, false);
    }

    _ctStateMachine.node_selected_changed(nodeIdDataHolder);

    _prevTreeIter = treeIter;
}

// GTK3 event handlers (not used in GTK4)
#if GTKMM_MAJOR_VERSION < 4
bool CtMainWin::_on_treeview_button_release_event(GdkEventButton* event)
{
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
    if (event->state & GDK_CONTROL_MASK) {
        if (GDK_KEY_Tab == event->keyval or GDK_KEY_ISO_Left_Tab == event->keyval) {
            _uCtActions->toggle_focus_tree_text();
            return true;
        }
    }
    return false;
}

void CtMainWin::_on_treeview_event_after(GdkEvent* event)
{
    if (event->type == GDK_BUTTON_PRESS and event->button.button == 1) {
        if (_pCtConfig->treeClickFocusText) {
            get_text_view().mm().grab_focus();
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
            Gtk::TextIter target_iter = curr_buffer()->get_iter_at_offset(hovering_link_iter_offset());
            if (target_iter) {
                bool do_set_cursor = true;
                if (curr_buffer()->get_has_selection()) {
                    Gtk::TextIter iter_sel_start, iter_sel_end;
                    curr_buffer()->get_selection_bounds(iter_sel_start, iter_sel_end);
                    if (hovering_link_iter_offset() >= iter_sel_start.get_offset()
                        and hovering_link_iter_offset() <= iter_sel_end.get_offset())
                    {
                        do_set_cursor = false;
                    }
                }
                if (do_set_cursor) curr_buffer()->place_cursor(target_iter);
            }
            //for (auto iter : menu->get_children()) menu->remove(*iter);
            get_ct_menu().build_popup_menu(menu, CtMenu::POPUP_MENU_TYPE::Link);
        }
        else {
            //for (auto iter : menu->get_children()) menu->remove(*iter);
            get_ct_menu().build_popup_menu(menu, CtMenu::POPUP_MENU_TYPE::Text);
        }
    }
    else {
        //for (auto iter : menu->get_children()) menu->remove(*iter);
        _uCtActions->getCtMainWin()->get_ct_menu().build_popup_menu(menu, CtMenu::POPUP_MENU_TYPE::Code);
    }
}
#endif

// Update the cursor image if the pointer moved
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtMainWin::_on_textview_motion_notify_event(GdkEventMotion* event)
{
    Gtk::TextView& textView = get_text_view().mm();
    if (not textView.get_cursor_visible()) {
        textView.set_cursor_visible(true);
    }
    //textView.reset_cursor_blink();
    CtTreeIter ctTreeIter = curr_tree_iter();
    if (ctTreeIter.get_node_is_code()) {
        textView.get_window(Gtk::TEXT_WINDOW_TEXT)->set_cursor(Gdk::Cursor::create(textView.get_display(), Gdk::XTERM));
        return false;
    }
    int x, y;
    textView.window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, (int)event->x, (int)event->y, x, y);
    get_text_view().cursor_and_tooltips_handler(x, y);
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
        get_text_view().mm().get_window(Gtk::TEXT_WINDOW_TEXT)->set_cursor(Gdk::Cursor::create(get_text_view().mm().get_display(), Gdk::XTERM));
        return false;
    }
    int x, y, bx, by;
    Gdk::ModifierType mask;
    get_text_view().mm().get_window(Gtk::TEXT_WINDOW_TEXT)->get_pointer(x, y, mask);
    get_text_view().mm().window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, x, y, bx, by);
    get_text_view().cursor_and_tooltips_handler(bx, by);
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
        get_text_view().mm().queue_draw();
#endif
    }
}

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtMainWin::_on_textview_event(GdkEvent* event)
{
    if (event->type != GDK_KEY_PRESS)
        return false;

    auto curr_buffer = get_text_view().get_buffer();
    if (event->key.state & Gdk::SHIFT_MASK) {
        if (event->key.keyval == GDK_KEY_ISO_Left_Tab) {
            if (not curr_buffer->get_has_selection()) {
                auto iter_insert = curr_buffer->get_insert()->get_iter();
                CtListInfo list_info = CtList{_pCtConfig, curr_buffer}.get_paragraph_list_info(iter_insert);
                if (list_info and list_info.level) {
                    get_text_view().list_change_level(iter_insert, list_info, false);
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
        // print "self.cursor_key_press", self.cursor_key_press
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
                pMenu->popup_at_widget(&get_text_view().mm(), Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, (GdkEvent*)event);
            }
            else if (CtImagePng* image = dynamic_cast<CtImagePng*>(widgets.front())) {
                _uCtActions->curr_image_anchor = image;
                _uCtActions->object_set_selection(image);
                _uCtMenu->find_action("img_link_dismiss")->signal_set_visible->emit(not image->get_link().empty());
                auto* pMenu = _uCtMenu->get_popup_menu(CtMenu::POPUP_MENU_TYPE::Image);
                pMenu->popup_at_widget(&get_text_view().mm(), Gdk::GRAVITY_SOUTH_WEST, Gdk::GRAVITY_NORTH_WEST, (GdkEvent*)event);
            }
            return true;
        }
    }
    else if (GDK_KEY_Tab == event->key.keyval or GDK_KEY_ISO_Left_Tab == event->key.keyval) {
        if (not curr_buffer->get_has_selection()) {
            auto iter_insert = curr_buffer->get_insert()->get_iter();
            CtListInfo list_info = CtList{_pCtConfig, curr_buffer}.get_paragraph_list_info(iter_insert);
            if (list_info) {
                get_text_view().list_change_level(iter_insert, list_info, true);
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
                    get_text_view().mm().grab_focus();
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
                auto iter_insert = get_text_view().get_buffer()->get_insert()->get_iter();
                CtListInfo list_info = CtList{_pCtConfig, curr_buffer}.get_paragraph_list_info(iter_insert);
                if (list_info and list_info.type == CtListType::Todo) {
                    if (_uCtActions->_is_curr_node_not_read_only_or_error()) {
                        auto iter_start_list = curr_buffer->get_iter_at_offset(list_info.startoffs + 3*list_info.level);
                        CtList{_pCtConfig, curr_buffer}.todo_list_rotate_status(iter_start_list);
                        return true;
                    }
                }
            }
            if (GDK_KEY_plus == event->key.keyval or GDK_KEY_KP_Add == event->key.keyval or GDK_KEY_equal == event->key.keyval) {
                get_text_view().zoom_text(true, curr_tree_iter().get_node_syntax_highlighting());
                return true;
            }
            if (GDK_KEY_minus == event->key.keyval or GDK_KEY_KP_Subtract == event->key.keyval) {
                get_text_view().zoom_text(false, curr_tree_iter().get_node_syntax_highlighting());
                return true;
            }
            if (GDK_KEY_0 == event->key.keyval or GDK_KEY_KP_0 == event->key.keyval) {
                get_text_view().zoom_text(std::nullopt, curr_tree_iter().get_node_syntax_highlighting());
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
    if (event->type == GDK_2BUTTON_PRESS and (1 == event->button.button or 2 == event->button.button)) {
        get_text_view().for_event_after_double_click_button12(event);
    }
    if (event->type == GDK_3BUTTON_PRESS and (1 == event->button.button or 2 == event->button.button)) {
        get_text_view().for_event_after_triple_click_button12(event);
    }
    else if (event->type == GDK_BUTTON_PRESS or event->type == GDK_KEY_PRESS) {
        if (event->type == GDK_BUTTON_PRESS) {
            get_text_view().for_event_after_button_press(event);
        }
        if (event->type == GDK_KEY_PRESS) {
            get_text_view().for_event_after_key_press(event, curr_tree_iter().get_node_syntax_highlighting());
        }
    }
    else if (event->type == GDK_BUTTON_RELEASE) {
        if (_pCtConfig->wordCountOn) {
            update_selected_node_statusbar_info();
        }
    }
    else if (event->type == GDK_KEY_RELEASE) {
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
        get_text_view().zoom_text(event->direction == GDK_SCROLL_DOWN, curr_tree_iter().get_node_syntax_highlighting());
    if (event->direction == GDK_SCROLL_SMOOTH && event->delta_y != 0)
        get_text_view().zoom_text(event->delta_y < 0, curr_tree_iter().get_node_syntax_highlighting());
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
        // note: prev_iter could be None, use drop_iter to retrieve the parent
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
    CtTreeIter tree_iter = tree_cursor_iter();
    if (tree_iter) {
        const Glib::ustring treePathStr = _uCtTreeview->get_model()->get_path(tree_iter).to_string();
        selection_data.set("UTF8_STRING", 8, (const guint8*)treePathStr.c_str(), (int)treePathStr.size());
    }
}
#else
// GTK4 stubs for future TreeView Drag & Drop migration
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

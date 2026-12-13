/*
 * ct_actions_tree.cc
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

#include <sigc++/sigc++.h>
#include "ct_actions.h"
#include "ct_image.h"
#include "ct_dialogs.h"
#include "ct_clipboard.h"
#include "ct_treestore.h"
#include "ct_logging.h"
#include <ctime>
#include <gtkmm/dialog.h>
#include <algorithm>
#include <unordered_set>

bool CtActions::_is_there_selected_node_or_error()
{
    if (_pCtMainWin->curr_tree_iter()) return true;
    CtDialogs::warning_dialog(_("No Node is Selected"), *_pCtMainWin);
    return false;
}

std::vector<CtTreeIter> CtActions::_selected_tree_roots()
{
    return _pCtMainWin->selected_tree_root_iters_or_cursor();
}

bool CtActions::_is_tree_not_empty_or_error()
{
    if (not _pCtMainWin->get_tree_store().get_iter_first()) {
        CtDialogs::error_dialog(_("The Tree is Empty!"), *_pCtMainWin);
        return false;
    }
    return true;
}

bool CtActions::_is_curr_node_not_read_only_or_error()
{
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) {
        CtDialogs::error_dialog(_("The Selected Node is Read Only."), *_pCtMainWin);
        return false;
    }
    return true;
}

// Returns True if ok (no syntax highlighting) or False and prompts error dialog
bool CtActions::_is_curr_node_not_syntax_highlighting_or_error(bool plain_text_ok /*=false*/)
{
    if (_pCtMainWin->curr_tree_iter().get_node_syntax_highlighting() == CtConst::RICH_TEXT_ID
        or (plain_text_ok and _pCtMainWin->curr_tree_iter().get_node_syntax_highlighting() == CtConst::PLAIN_TEXT_ID))
        return true;
    if (not plain_text_ok)
        CtDialogs::warning_dialog(_("This Feature is Available Only in Rich Text Nodes."), *_pCtMainWin);
    else
        CtDialogs::warning_dialog(_("This Feature is Not Available in Automatic Syntax Highlighting Nodes."), *_pCtMainWin);
    return false;
}

// Returns True if ok (there's a selection) or False and prompts error dialog
bool CtActions::_is_there_text_selection_or_error()
{
    if (not _is_there_selected_node_or_error()) return false;
    if (not _curr_buffer()->get_has_selection()) {
        CtDialogs::error_dialog(_("No Text is Selected."), *_pCtMainWin);
        return false;
    }
    return true;
}

bool CtActions::_is_there_anch_widg_selection_or_error(const char anch_widg_id)
{
    if (not _is_there_selected_node_or_error()) return false;
    if (not _is_curr_node_not_syntax_highlighting_or_error()) return false;
    bool already_failed{false};
    Gtk::TextIter iter_insert;
    if (_curr_buffer()->get_has_selection()) {
        Gtk::TextIter iter_sel_end;
        _pCtMainWin->get_text_view().get_buffer()->get_selection_bounds(iter_insert, iter_sel_end);
        const int num_chars = iter_sel_end.get_offset() - iter_insert.get_offset();
        if (num_chars != 1) {
            already_failed = true;
        }
    }
    else {
        iter_insert = _pCtMainWin->get_text_view().get_buffer()->get_insert()->get_iter();
    }
    if (not already_failed) {
        auto widgets = _pCtMainWin->curr_tree_iter().get_anchored_widgets(iter_insert.get_offset(), iter_insert.get_offset());
        if (not widgets.empty()) {
            if ('t' == anch_widg_id) {
                auto pTableCommon = dynamic_cast<CtTableCommon*>(widgets.front());
                if (pTableCommon) {
                    curr_table_anchor = pTableCommon;
                    return true;
                }
            }
            else if ('c' == anch_widg_id) {
                auto pCodeBox = dynamic_cast<CtCodebox*>(widgets.front());
                if (pCodeBox) {
                    curr_codebox_anchor = pCodeBox;
                    return true;
                }
            }
        }
    }
    if ('t' == anch_widg_id) CtDialogs::error_dialog(_("No Table is Selected."), *_pCtMainWin);
    else if ('c' == anch_widg_id) CtDialogs::error_dialog(_("No CodeBox is Selected."), *_pCtMainWin);
    return false;
}

// Put Selection Upon the anchored widget
void CtActions::object_set_selection(CtAnchoredWidget* widget)
{
    _pCtMainWin->activate_editor_for_widget(widget);
    const bool isImage = dynamic_cast<CtImage*>(widget) != nullptr;
    Glib::RefPtr<Gtk::TextChildAnchor> anchor = widget->getTextChildAnchor();
    if (_pCtConfig->objectNoSelOnClick or not isImage) {
        // place_cursor avoids claiming X11 PRIMARY selection via XSetSelectionOwner.
        // On KDE 6 with Klipper, claiming PRIMARY immediately triggers a synchronous
        // SelectionRequest that deadlocks GTK3's event loop for ~7-19 seconds.
        // For non-image widgets with internal text editing (Codebox, Table), place_cursor
        // avoids stealing the PRIMARY selection from the embedded text view.
        Glib::signal_idle().connect_once([this, anchor, isImage](){
            Gtk::TextIter iter_object = _curr_buffer()->get_iter_at_child_anchor(anchor);
            _curr_buffer()->place_cursor(iter_object);
            _pCtMainWin->update_selected_node_statusbar_info();
            if (isImage) {
                auto& textView = _pCtMainWin->get_text_view().mm();
                if (not textView.has_focus()) {
                    textView.grab_focus();
                }
            }
        });
    }
    else {
        Glib::signal_idle().connect_once([this, anchor, isImage](){
            Gtk::TextIter iter_object = _curr_buffer()->get_iter_at_child_anchor(anchor);
            Gtk::TextIter iter_bound = iter_object;
            iter_bound.forward_char();
            _curr_buffer()->select_range(iter_object, iter_bound);
            _pCtMainWin->update_selected_node_statusbar_info();
            if (isImage) {
                auto& textView = _pCtMainWin->get_text_view().mm();
                if (not textView.has_focus()) {
                    textView.grab_focus();
                }
            }
        });
    }
}

// Returns True if there's not a node selected or is not rich text
bool CtActions::_node_sel_and_rich_text()
{
    if (not _is_there_selected_node_or_error()) return false;
    if (not _is_curr_node_not_syntax_highlighting_or_error()) return false;
    return true;
}

void CtActions::node_subnodes_copy()
{
    if (not _is_there_selected_node_or_error()) return;
    _pCtMainWin->emit_app_tree_node_copy();
}

void CtActions::node_subnodes_paste()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    _pCtMainWin->emit_app_tree_node_paste();
}

void CtActions::node_subnodes_paste2(const std::vector<gint64>& node_ids,
                                     CtMainWin* pWinToCopyFrom)
{
    if (node_ids.empty()) return;
    std::vector<CtTreeIter> source_iters;
    source_iters.reserve(node_ids.size());
    for (const gint64 node_id : node_ids) {
        CtTreeIter source_iter = pWinToCopyFrom->get_tree_store().get_node_from_node_id(node_id);
        if (not source_iter) {
            CtDialogs::warning_dialog(_("The Source Tree Node is No Longer Available."), *_pCtMainWin);
            return;
        }
        source_iters.push_back(source_iter);
    }
    for (CtTreeIter& source_iter : source_iters) {
        _node_subnodes_duplicate_one(source_iter, pWinToCopyFrom);
    }
}

void CtActions::_node_subnodes_duplicate_one(CtTreeIter& other_ct_tree_iter,
                                              CtMainWin* pWinToCopyFrom)
{
    // create duplicate of the top node
    _node_add(CtDuplicateShared::Duplicate, false/*add_as_child*/, &other_ct_tree_iter, pWinToCopyFrom);

    Gtk::TreeModel::iterator new_top_iter = _tree_cursor_iter();

    // function to duplicate a node
    auto duplicate_subnode = [&](CtTreeIter old_iter, Gtk::TreeModel::iterator new_parent) {
        CtNodeData node_data{};
        std::shared_ptr<CtNodeState> node_state;
        pWinToCopyFrom->get_tree_store().get_node_data(old_iter, node_data, true/*loadTextBuffer*/);
        if (node_data.syntax != CtConst::RICH_TEXT_ID) {
            node_data.pTextBuffer = _pCtMainWin->get_new_text_buffer(node_data.pTextBuffer->get_text());
            node_data.anchoredWidgets.clear();
        }
        else {
            CtStateMachine& state_machine_from = pWinToCopyFrom->get_state_machine();
            state_machine_from.update_state(old_iter);
            node_state = state_machine_from.requested_state_current(old_iter.get_node_id_data_holder());
            node_data.anchoredWidgets.clear();                          // node_state will be used instead
            node_data.pTextBuffer = _pCtMainWin->get_new_text_buffer(); // node_state will be used instead
        }
        node_data.tsCreation = std::time(nullptr);
        node_data.tsLastSave = node_data.tsCreation;
        node_data.nodeId = _pCtMainWin->get_tree_store().node_id_get();
        auto new_iter = _pCtMainWin->get_tree_store().append_node(&node_data, &new_parent/*as parent*/);
        if (node_state) {
           _pCtMainWin->load_buffer_from_state(node_state, _pCtMainWin->get_tree_store().to_ct_tree_iter(new_iter));
        }
        _pCtMainWin->get_tree_store().to_ct_tree_iter(new_iter).pending_new_db_node();
        return new_iter;
    };

    // function to duplicate all sub nodes
    std::function<void(Gtk::TreeModel::iterator, Gtk::TreeModel::iterator)> duplicate_subnodes;
    duplicate_subnodes = [&](Gtk::TreeModel::iterator old_parent, Gtk::TreeModel::iterator new_parent) {
        #if GTKMM_MAJOR_VERSION >= 4
        for (Gtk::TreeModel::iterator child = old_parent->children().begin(); child; ++child) {
            auto new_child = duplicate_subnode(pWinToCopyFrom->get_tree_store().to_ct_tree_iter(child), new_parent);
            duplicate_subnodes(child, new_child);
        }
        #else
        for (Gtk::TreeModel::iterator child : old_parent->children()) {
            auto new_child = duplicate_subnode(pWinToCopyFrom->get_tree_store().to_ct_tree_iter(child), new_parent);
            duplicate_subnodes(child, new_child);
        }
        #endif
    };
    duplicate_subnodes(other_ct_tree_iter, new_top_iter);

    _pCtMainWin->get_tree_store().nodes_sequences_fix(new_top_iter->parent(), true);
    pWinToCopyFrom->get_tree_view().set_cursor_safe(other_ct_tree_iter); // this line fixes glich with text_buffer with widgets caused by the next line
    _pCtMainWin->get_tree_view().set_cursor_safe(new_top_iter);
    _pCtMainWin->get_text_view().mm().grab_focus();
}

void CtActions::node_subnodes_duplicate()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    auto selected = _selected_tree_roots();
    for (CtTreeIter& source_iter : selected) {
        _pCtMainWin->get_tree_view().set_cursor_safe(source_iter);
        _node_subnodes_duplicate_one(source_iter, _pCtMainWin);
    }
}

void CtActions::node_duplicate()
{
    if (not _is_there_selected_node_or_error()) return;
    for (CtTreeIter& source_iter : _selected_tree_roots()) {
        _pCtMainWin->get_tree_view().set_cursor_safe(source_iter);
        _node_add(CtDuplicateShared::Duplicate, false/*add_as_child*/, &source_iter, _pCtMainWin);
    }
}

void CtActions::node_make_shared()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    auto selected = _selected_tree_roots();
    for (CtTreeIter& source_iter : selected) {
        _pCtMainWin->get_tree_view().set_cursor_safe(source_iter);
        _node_add(CtDuplicateShared::Shared, false/*add_as_child*/, &source_iter, _pCtMainWin);
    }
}

Gtk::TreeModel::iterator CtActions::_node_add(const CtDuplicateShared duplicate_shared,
                          const bool add_as_child,
                          const CtTreeIter* pCtTreeIterFrom/*=nullptr*/,
                          CtMainWin* pWinToCopyFrom/*=nullptr*/,
                          const Glib::ustring* pNewName/*=nullptr*/,
                          bool select_new/*=true*/)
{
    CtNodeData nodeData{};
    std::shared_ptr<CtNodeState> node_state;
    if (CtDuplicateShared::None == duplicate_shared) {
        std::string title = add_as_child ? _("New Child Node Properties") : _("New Node Properties");
        CtTreeIter currTreeIter = _tree_cursor_iter();
        nodeData.syntax = currTreeIter ? currTreeIter.get_node_syntax_highlighting() : CtConst::RICH_TEXT_ID;
        if (not CtDialogs::node_prop_dialog(title, _pCtMainWin, nodeData, _pCtMainWin->get_tree_store().get_used_tags())) {
            return Gtk::TreeModel::iterator{};
        }
    }
    else {
        pWinToCopyFrom->get_tree_store().get_node_data(*pCtTreeIterFrom, nodeData, true/*loadTextBuffer*/);
        if (CtDuplicateShared::Duplicate == duplicate_shared) {
            if (CtConst::RICH_TEXT_ID != nodeData.syntax) {
                nodeData.pTextBuffer = _pCtMainWin->get_new_text_buffer(nodeData.pTextBuffer->get_text());
                nodeData.anchoredWidgets.clear();
            }
            else {
                CtStateMachine& state_machine_from = pWinToCopyFrom->get_state_machine();
                state_machine_from.update_state(*pCtTreeIterFrom);
                node_state = state_machine_from.requested_state_current(pCtTreeIterFrom->get_node_id_data_holder());
                nodeData.anchoredWidgets.clear();                          // node_state will be used instead
                nodeData.pTextBuffer = _pCtMainWin->get_new_text_buffer(); // node_state will be used instead
            }
            nodeData.sharedNodesMasterId = 0;
        }
        else {
            // CtDuplicateShared::Shared
            if (nodeData.sharedNodesMasterId > 0) {
                // node from is also a shared node, we just point to the same master / leave it as is
            }
            else {
                // node from is not a shared node, let's set the shared node id to its node id (new node id will be assigned)
                nodeData.sharedNodesMasterId = nodeData.nodeId;
            }
        }
    }
    if (pNewName) nodeData.name = *pNewName;
    Gtk::TreeModel::iterator destination = _tree_cursor_iter();
    if (not select_new and pCtTreeIterFrom and pWinToCopyFrom == _pCtMainWin) {
        destination = *pCtTreeIterFrom;
    }
    return _node_add_with_data(destination, nodeData, add_as_child, node_state, select_new);
}

gint64 CtActions::node_duplicate_cli(const gint64 source_node_id, const Glib::ustring* pNewName)
{
    CtTreeStore& tree_store = _pCtMainWin->get_tree_store();
    CtTreeIter source = tree_store.get_node_from_node_id(source_node_id);
    if (not source) return 0;

    Gtk::TreeModel::iterator duplicate = _node_add(CtDuplicateShared::Duplicate,
                                                    false/*add_as_child*/,
                                                    &source, _pCtMainWin,
                                                    pNewName, false/*select_new*/);
    return duplicate ? tree_store.to_ct_tree_iter(duplicate).get_node_id() : 0;
}

Gtk::TreeModel::iterator CtActions::_node_add_with_data(Gtk::TreeModel::iterator curr_iter,
                                             CtNodeData& nodeData,
                                             const bool add_as_child,
                                             std::shared_ptr<CtNodeState> node_state,
                                             bool select_new)
{
    if (nodeData.sharedNodesMasterId <= 0) {
        // not a shared node
        if (not nodeData.pTextBuffer) {
            nodeData.pTextBuffer = _pCtMainWin->get_new_text_buffer();
        }
        nodeData.tsCreation = std::time(nullptr);
        nodeData.tsLastSave = nodeData.tsCreation;
    }
    CtTreeStore& ct_treestore = _pCtMainWin->get_tree_store();
    nodeData.nodeId = ct_treestore.node_id_get();

    _pCtConfig->syntaxHighlighting = nodeData.syntax;

    Gtk::TreeModel::iterator nodeIter;
    if (add_as_child) {
        nodeIter = ct_treestore.append_node(&nodeData, &curr_iter/*as parent*/);
    }
    else if (curr_iter) {
        nodeIter = ct_treestore.insert_node(&nodeData, curr_iter/*after*/);
    }
    else {
        nodeIter = ct_treestore.append_node(&nodeData);
    }
    CtTreeIter nodeCtIter = ct_treestore.to_ct_tree_iter(nodeIter);
    if (node_state) {
        _pCtMainWin->load_buffer_from_state(node_state, nodeCtIter, select_new);
    }
    nodeCtIter.pending_new_db_node();
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::None, false, &nodeCtIter);
    ct_treestore.nodes_sequences_fix(nodeIter->parent(), false);
    ct_treestore.update_node_aux_icon(nodeCtIter);
    if (select_new) {
        _pCtMainWin->get_tree_view().set_cursor_safe(nodeIter);
        _pCtMainWin->get_text_view().mm().grab_focus();
    }
    return nodeIter;
}

Gtk::TreeModel::iterator CtActions::node_child_exist_or_create(Gtk::TreeModel::iterator parentIter, const std::string& nodeName, const bool focusIfExisting)
{
    #if GTKMM_MAJOR_VERSION >= 4
    auto children = parentIter ? parentIter->children() : _pCtMainWin->get_tree_store().get_store()->children();
    Gtk::TreeModel::iterator childIter = children.begin();
    #else
    Gtk::TreeModel::iterator childIter = parentIter ? parentIter->children().begin() : _pCtMainWin->get_tree_store().get_iter_first();
    #endif
    for (; childIter; ++childIter) {
        if (_pCtMainWin->get_tree_store().to_ct_tree_iter(childIter).get_node_name() == Glib::ustring(nodeName)) {
            if (focusIfExisting) {
                _pCtMainWin->get_tree_view().set_cursor_safe(childIter);
            }
            return childIter;
        }
    }
    CtNodeData nodeData{};
    nodeData.name = nodeName;
    nodeData.syntax = CtConst::RICH_TEXT_ID;
    return _node_add_with_data(parentIter, nodeData, true/*add_as_child*/, nullptr/*node_state*/);
}

// Move a node to a parent and after a sibling
void CtActions::node_move_after(Gtk::TreeModel::iterator iter_to_move,
                                Gtk::TreeModel::iterator father_iter,
                                Gtk::TreeModel::iterator brother_iter/*= Gtk::TreeModel::iterator{}*/,
                                bool set_first/*= false*/,
                                bool keep_focus/*= false*/)
{
    _node_move_after(iter_to_move, father_iter, brother_iter, set_first, keep_focus, false/*skip_fix_and_cursor*/);
}

void CtActions::_node_move_after(Gtk::TreeModel::iterator iter_to_move,
                                 Gtk::TreeModel::iterator father_iter,
                                 Gtk::TreeModel::iterator brother_iter,
                                 bool set_first,
                                 bool keep_focus,
                                 bool skip_fix_and_cursor)
{
    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    Glib::RefPtr<Gtk::TreeStore> pTreeStore = ctTreeStore.get_store();
    Gtk::TreeModel::iterator new_node_iter;
    if (brother_iter)   new_node_iter = pTreeStore->insert_after(brother_iter);
    else {
        const auto children = father_iter ? father_iter->children() : pTreeStore->children();
        new_node_iter = set_first ? pTreeStore->prepend(children) : pTreeStore->append(children);
    }

    // we move also all the children
    std::function<void(Gtk::TreeModel::iterator&,Gtk::TreeModel::iterator&)> node_move_data_and_children;
    node_move_data_and_children = [&](Gtk::TreeModel::iterator& old_iter,Gtk::TreeModel::iterator& new_iter) {
        CtNodeData node_data{};
        ctTreeStore.get_node_data(old_iter, node_data, true/*loadTextBuffer*/);
        ctTreeStore.update_node_data(new_iter, node_data);
        #if GTKMM_MAJOR_VERSION >= 4
        for (Gtk::TreeModel::iterator child = old_iter->children().begin(); child; ++child) {
            Gtk::TreeModel::iterator new_child = pTreeStore->append(new_iter->children());
            node_move_data_and_children(child, new_child);
        }
        #else
        for (Gtk::TreeModel::iterator child : old_iter->children()) {
            Gtk::TreeModel::iterator new_child = pTreeStore->append(new_iter->children());
            node_move_data_and_children(child, new_child);
        }
        #endif
    };
    node_move_data_and_children(iter_to_move, new_node_iter);

    // now we can remove the old iter (and all children)
    _pCtMainWin->resetPrevTreeIter();
    pTreeStore->erase(iter_to_move);
    ctTreeStore.to_ct_tree_iter(new_node_iter).pending_edit_db_node_hier();

    if (not skip_fix_and_cursor) {
        ctTreeStore.nodes_sequences_fix(Gtk::TreeModel::iterator(), true);
    }
    CtTreeView& ctTreeView = _pCtMainWin->get_tree_view();
    Gtk::TreePath new_node_path = _pCtMainWin->get_tree_store().get_path(new_node_iter);
    if (keep_focus) {
        // Shift was held during drop: do not expand the destination parent
        // and do not move focus to the dragged node
        ctTreeView.collapse_row(new_node_path);
    }
    else {
        if (father_iter) {
            ctTreeView.expand_row(ctTreeStore.get_path(father_iter), false);
        }
        else {
            ctTreeView.expand_row(ctTreeStore.get_path(new_node_iter), false);
        }
        ctTreeView.collapse_row(new_node_path);
        if (not skip_fix_and_cursor) {
            ctTreeView.set_cursor(new_node_path);
        }
    }
    CtTreeIter moved_tree_iter = ctTreeStore.to_ct_tree_iter(new_node_iter);
    if (not skip_fix_and_cursor) {
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::None, false, &moved_tree_iter);
    }
}

bool CtActions::_need_node_swap(Gtk::TreeModel::iterator& leftIter, Gtk::TreeModel::iterator& rightIter, bool ascending)
{
    Glib::ustring left_node_name = _pCtMainWin->get_tree_store().to_ct_tree_iter(leftIter).get_node_name().lowercase();
    Glib::ustring right_node_name = _pCtMainWin->get_tree_store().to_ct_tree_iter(rightIter).get_node_name().lowercase();
    //int cmp = left_node_name.compare(right_node_name);
    int cmp = CtStrUtil::natural_compare(left_node_name, right_node_name);

    return ascending ? cmp > 0 : cmp < 0;
}

bool CtActions::_tree_sort_level_and_sublevels(const Gtk::TreeNodeChildren& children, bool ascending)
{
    #if GTKMM_MAJOR_VERSION >= 4
    // TODO: implement sibling sorting for GTK4; for now, recurse only.
    bool swap_excecuted = false;
    for (auto it = children.begin(); it != children.end(); ++it) {
        // gtkmm4: child->children() returns const-children; recurse by casting to match signature
        if (_tree_sort_level_and_sublevels(static_cast<const Gtk::TreeNodeChildren&>(it->children()), ascending))
            swap_excecuted = true;
    }
    return swap_excecuted;
    #else
    auto need_swap = [this,&ascending](Gtk::TreeModel::iterator& l, Gtk::TreeModel::iterator& r) { return _need_node_swap(l, r, ascending); };
    bool swap_excecuted = CtMiscUtil::node_siblings_sort(_pCtMainWin->get_tree_store().get_store(), children, need_swap);
    for (auto& child: children)
        if (_tree_sort_level_and_sublevels(child.children(), ascending))
            swap_excecuted = true;
    return swap_excecuted;
    #endif
}

void CtActions::node_edit()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    CtNodeData nodeData{};
    CtTreeIter ct_tree_iter = _tree_cursor_iter();
    CtTreeStore& ct_treestore = _pCtMainWin->get_tree_store();
    ct_treestore.get_node_data(ct_tree_iter, nodeData, true/*loadTextBuffer*/);
    CtNodeData newData = nodeData;
    if (not CtDialogs::node_prop_dialog(_("Node Properties"), _pCtMainWin, newData, ct_treestore.get_used_tags())) {
        return;
    }

    // leaving rich text ?
    if (nodeData.syntax != newData.syntax and
        CtConst::RICH_TEXT_ID == nodeData.syntax and
        not CtDialogs::question_dialog(_("Changing the node type to Automatic Syntax Highlighting removes all rich text formatting in this node. Do you want to Continue?"), *_pCtMainWin))
    {
        return;
    }

    _pCtConfig->syntaxHighlighting = newData.syntax;

    // update node info, because we might need to delete widgets later
    ct_treestore.update_node_data(ct_tree_iter, newData);

    if (ct_treestore.is_node_bookmarked(ct_tree_iter.get_node_id())) {
        _pCtMainWin->menu_set_bookmark_menu_items();
    }

    if (nodeData.syntax != newData.syntax) {
        // if from/to RICH , change buffer
        if (CtConst::RICH_TEXT_ID == nodeData.syntax or CtConst::RICH_TEXT_ID == newData.syntax) {
            _pCtMainWin->switch_buffer_text_source(ct_tree_iter.get_node_text_buffer(), ct_tree_iter, newData.syntax, nodeData.syntax);
        }
        else {
            // todo: improve code by only changing syntax of buffer and text_view
            _pCtMainWin->switch_buffer_text_source(ct_tree_iter.get_node_text_buffer(), ct_tree_iter, newData.syntax, nodeData.syntax);
        }

        // from RICH to text
        if (CtConst::RICH_TEXT_ID == nodeData.syntax) {
            _pCtMainWin->get_state_machine().delete_states(ct_tree_iter.get_node_id_data_holder());
            _pCtMainWin->get_state_machine().update_state(ct_tree_iter);
        }
    }

    ct_treestore.update_node_aux_icon(ct_tree_iter);
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::npro);

    // if this node belongs to a shared group, we need to update the other nodes of the group
    CtSharedNodesMap shared_nodes_map;
    if (ct_treestore.populate_shared_nodes_map(shared_nodes_map) > 0u) {
        for (auto& currPair : shared_nodes_map) {
            if (newData.nodeId == currPair.first or
                newData.sharedNodesMasterId == currPair.first)
            {
                // add the master id to the set of non master ids of the group
                currPair.second.insert(currPair.first);
                // loop all the ids of the group
                for (const gint64 nodeId : currPair.second) {
                    if (nodeId != newData.nodeId) {
                        // skip ourselves
                        CtTreeIter other_ct_tree_iter = ct_treestore.get_node_from_node_id(nodeId);
                        if (other_ct_tree_iter) {
                            newData.nodeId = nodeId;
                            newData.sharedNodesMasterId = other_ct_tree_iter.get_node_shared_master_id();
                            newData.sequence = other_ct_tree_iter.get_node_sequence();
                            ct_treestore.update_node_data(other_ct_tree_iter, newData);
                        }
                    }
                }
                break;
            }
        }
    }
    if (_pCtMainWin->curr_tree_iter().get_node_id() == ct_tree_iter.get_node_id()) {
        _pCtMainWin->get_text_view().mm().set_editable(not newData.isReadOnly);
        _pCtMainWin->update_selected_node_statusbar_info();
        _pCtMainWin->window_header_update();
        _pCtMainWin->window_header_update_lock_icon(newData.isReadOnly);
        _pCtMainWin->window_header_update_ghost_icon(newData.excludeMeFromSearch or newData.excludeChildrenFromSearch);
        _pCtMainWin->get_text_view().mm().grab_focus();
    }
    _pCtMainWin->refresh_multi_node_editor();
}

// Change the Selected Node's Children Syntax Highlighting to the Parent's Syntax Highlighting
void CtActions::node_inherit_syntax()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;

    const auto selected_roots = _selected_tree_roots();
    std::function<void(Gtk::TreeModel::iterator, const std::string&)> f_iterate_childs;
    f_iterate_childs = [&](Gtk::TreeModel::iterator parent, const std::string& new_syntax){
        #if GTKMM_MAJOR_VERSION >= 4
        for (Gtk::TreeModel::iterator child = parent->children().begin(); child; ++child) {
        #else
        for (Gtk::TreeModel::iterator child : parent->children()) {
        #endif
            CtTreeIter iter = _pCtMainWin->get_tree_store().to_ct_tree_iter(child);
            std::string node_syntax = iter.get_node_syntax_highlighting();
            if (not iter.get_node_read_only() and node_syntax != new_syntax) {
                // if from/to RICH , change buffer
                if (node_syntax == CtConst::RICH_TEXT_ID || new_syntax == CtConst::RICH_TEXT_ID)
                    _pCtMainWin->switch_buffer_text_source(iter.get_node_text_buffer(), iter, new_syntax, node_syntax);
                else {
                    // todo: improve code by only changing syntax of buffer and text_view
                    _pCtMainWin->switch_buffer_text_source(iter.get_node_text_buffer(), iter, new_syntax, node_syntax);
                }

                // from RICH to text
                if (node_syntax == CtConst::RICH_TEXT_ID) {
                    _pCtMainWin->get_state_machine().delete_states(iter.get_node_id_data_holder());
                    _pCtMainWin->get_state_machine().update_state(iter);
                }
                _pCtMainWin->get_tree_store().update_node_icon(iter);
                iter.pending_edit_db_node_prop();
            }
            f_iterate_childs(child, new_syntax);
        }
    };

    for (const CtTreeIter& root : selected_roots) {
        f_iterate_childs(root, root.get_node_syntax_highlighting());
    }

    _pCtMainWin->update_window_save_needed();
    const auto selected_ids = _pCtMainWin->selected_tree_node_ids();
    const CtTreeIter cursor = _tree_cursor_iter();
    if (not selected_ids.empty()) {
        _pCtMainWin->restore_tree_selection(selected_ids, cursor ? cursor.get_node_id() : selected_ids.front());
    }
    else {
        _pCtMainWin->resetPrevTreeIter();
        if (cursor) {
            _pCtMainWin->get_tree_view().set_cursor(_pCtMainWin->get_tree_store().get_path(cursor));
        }
    }
}

void CtActions::node_delete()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    const auto selected_roots = _selected_tree_roots();
    for (const CtTreeIter& root : selected_roots) {
        if (root.get_node_read_only()) {
            CtDialogs::error_dialog(_("The Selected Node is Read Only."), *_pCtMainWin);
            return;
        }
    }

    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    std::function<void(Gtk::TreeModel::iterator, int)> f_collect_ids_to_rm;
    std::list<gint64> nodeIdsToRemove;
    std::list<std::string> lstNodesWarn;
    f_collect_ids_to_rm = [this, &ctTreeStore, &nodeIdsToRemove, &lstNodesWarn, &f_collect_ids_to_rm](Gtk::TreeModel::iterator iter,
                                                                                                      const int level) {
        CtTreeIter ctTreeIter = ctTreeStore.to_ct_tree_iter(iter);
        nodeIdsToRemove.push_back(ctTreeIter.get_node_id());
        if (lstNodesWarn.size() > 15) {
            if (lstNodesWarn.size() == 16) {
                lstNodesWarn.push_back(CtConst::CHAR_NEWLINE + "...");
            }
        }
        else {
            lstNodesWarn.push_back(CtConst::CHAR_NEWLINE + str::repeat(CtConst::CHAR_SPACE, level*3) + _pCtConfig->charsListbul[0] + CtConst::CHAR_SPACE + ctTreeIter.get_node_name());
        }
        #if GTKMM_MAJOR_VERSION >= 4
        for (auto child_iter = iter->children().begin(); child_iter; ++child_iter) {
            f_collect_ids_to_rm(child_iter, level + 1);
        }
        #else
        for (Gtk::TreeModel::iterator child : iter->children()) {
            f_collect_ids_to_rm(child, level + 1);
        }
        #endif
    };
    for (const CtTreeIter& root : selected_roots) {
        f_collect_ids_to_rm(root, 0);
    }

    Glib::ustring warning_label;
    if (selected_roots.size() == 1u) {
        warning_label = str::format(_("Are you sure to <b>Delete the node '%s'?</b>"),
                                    str::xml_escape(selected_roots.front().get_node_name()));
    }
    else {
        warning_label = str::format(_("Are you sure to <b>Delete %s selected nodes?</b>"),
                                    std::to_string(selected_roots.size()));
    }
    if (nodeIdsToRemove.size() > selected_roots.size()) {
        warning_label += str::repeat(CtConst::CHAR_NEWLINE, 2);
        warning_label += selected_roots.size() == 1u
            ? _("The node <b>has Children, they will be Deleted too!</b>")
            : _("Selected nodes with children will be deleted too.");
    }
    if (selected_roots.size() > 1u or nodeIdsToRemove.size() > selected_roots.size()) {
        warning_label += str::repeat(CtConst::CHAR_NEWLINE, 2);
        warning_label += str::xml_escape(str::join(lstNodesWarn, ""));
    }
    if (not CtDialogs::question_dialog(warning_label, *_pCtMainWin)) {
        return;
    }

    // if we delete a shared node master and not all the other members of the group,
    // then we need to move the data to a remaining member of the group
    CtSharedNodesMap shared_nodes_map;
    if (ctTreeStore.populate_shared_nodes_map(shared_nodes_map) > 0u) {
        for (const auto& currPair : shared_nodes_map) {
            if (vec::exists(nodeIdsToRemove, currPair.first)) {
                // we are removing a master, look for a non master in the group not being deleted
                CtTreeIter oldMasterTreeIter = ctTreeStore.get_node_from_node_id(currPair.first);
                if (oldMasterTreeIter) {
                    for (const gint64 new_master_id : currPair.second) {
                        if (not vec::exists(nodeIdsToRemove, new_master_id)) {
                            // found a non master in the group that is not being deleted
                            CtTreeIter newMasterTreeIter = ctTreeStore.get_node_from_node_id(new_master_id);
                            if (newMasterTreeIter) {
                                // copy over the data from the old master
                                CtNodeData nodeData{};
                                ctTreeStore.get_node_data(oldMasterTreeIter, nodeData, true/*loadTextBuffer*/);
                                nodeData.nodeId = new_master_id;
                                nodeData.sequence = newMasterTreeIter.get_node_sequence();
                                ctTreeStore.update_node_data(newMasterTreeIter, nodeData);
                                newMasterTreeIter.pending_edit_db_node_prop();
                                newMasterTreeIter.pending_edit_db_node_buff();
                                newMasterTreeIter.pending_edit_db_node_hier(); // master id is in the hierarchy table
                                // update other non masters to point to the new master
                                for (const gint64 nonMasterId : currPair.second) {
                                    if (nonMasterId != new_master_id and not vec::exists(nodeIdsToRemove, nonMasterId)) {
                                        CtTreeIter nonMasterTreeIter = ctTreeStore.get_node_from_node_id(nonMasterId);
                                        if (nonMasterTreeIter) {
                                            nonMasterTreeIter.set_node_shared_master_id(new_master_id);
                                            nonMasterTreeIter.pending_edit_db_node_hier(); // master id is in the hierarchy table
                                        }
                                        else {
                                            spdlog::error("!! unexp nonMasterId {} not in tree", nonMasterId);
                                        }
                                    }
                                }
                                break;
                            }
                            spdlog::error("!! unexp new_master_id {} not in tree", new_master_id);
                        }
                    }
                }
                else {
                    spdlog::error("!! unexp old_master_id {} not in tree", currPair.first);
                }
            }
        }
    }

    const auto is_being_deleted = [&nodeIdsToRemove, &ctTreeStore](Gtk::TreeModel::iterator iter) {
        return iter and vec::exists(nodeIdsToRemove,
                                    ctTreeStore.to_ct_tree_iter(iter).get_node_id());
    };
    Gtk::TreeModel::iterator new_iter;
    for (const CtTreeIter& root : selected_roots) {
        Gtk::TreeModel::iterator previous = root;
        while (--previous) {
            if (not is_being_deleted(previous)) {
                new_iter = previous;
                break;
            }
        }
        if (new_iter) break;
        Gtk::TreeModel::iterator next = root;
        while (++next) {
            if (not is_being_deleted(next)) {
                new_iter = next;
                break;
            }
        }
        if (new_iter) break;
        Gtk::TreeModel::iterator parent = root->parent();
        if (parent and not is_being_deleted(parent)) {
            new_iter = parent;
            break;
        }
    }

    _pCtMainWin->resetPrevTreeIter();
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::ndel);

    const bool update_multi_node_editor =
        _pCtMainWin->selected_tree_node_ids().size() > 1u;
    if (update_multi_node_editor) {
        _pCtMainWin->begin_multi_node_tree_update();
    }

    if (new_iter) {
        _pCtMainWin->get_tree_view().set_cursor_safe(new_iter);
        _pCtMainWin->get_text_view().mm().grab_focus();
    }
    else {
        _curr_buffer()->set_text("");
        _pCtMainWin->window_header_update();
        _pCtMainWin->update_selected_node_statusbar_info();
        _pCtMainWin->get_text_view().mm().set_sensitive(false);
    }

    for (const CtTreeIter& root : selected_roots) {
        if (CtTreeIter iter = ctTreeStore.get_node_from_node_id(root.get_node_id())) {
            ctTreeStore.get_store()->erase(iter);
        }
    }

    bool anyRemovedBookmarked{false};
    for (gint64 nodeId : nodeIdsToRemove) {
        if (_pCtMainWin->get_tree_store().bookmarks_remove(nodeId)) {
            anyRemovedBookmarked = true;
        }
    }
    if (anyRemovedBookmarked) {
        _pCtMainWin->menu_set_bookmark_menu_items();
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::book);
    }
    if (update_multi_node_editor) {
        _pCtMainWin->end_multi_node_tree_update();
    }
}

void CtActions::node_toggle_read_only()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    CtTreeStore& ct_treestore = _pCtMainWin->get_tree_store();
    CtTreeIter cursor = _tree_cursor_iter();
    auto selected = _pCtMainWin->selected_tree_iters();
    if (selected.empty() and cursor) selected.push_back(cursor);
    if (selected.empty()) {
        CtDialogs::warning_dialog(_("No Node is Selected"), *_pCtMainWin);
        return;
    }
    const CtTreeIter state_source = cursor ? cursor : selected.front();
    const bool node_is_ro = not state_source.get_node_read_only();
    std::unordered_set<gint64> selected_data_holders;
    for (const CtTreeIter& iter : selected) {
        selected_data_holders.insert(iter.get_node_id_data_holder());
    }

    CtSharedNodesMap shared_nodes_map;
    ct_treestore.populate_shared_nodes_map(shared_nodes_map);
    for (CtTreeIter iter : selected) {
        iter.set_node_read_only(node_is_ro);
        ct_treestore.update_node_aux_icon(iter);
        const gint64 node_id = iter.get_node_id();
        const gint64 master_id = iter.get_node_shared_master_id();
        for (auto& pair : shared_nodes_map) {
            if (node_id == pair.first or master_id == pair.first) {
                pair.second.insert(pair.first);
                for (const gint64 shared_id : pair.second) {
                    if (CtTreeIter shared_iter = ct_treestore.get_node_from_node_id(shared_id)) {
                        shared_iter->set_value(ct_treestore.get_columns().colNodeIsReadOnly, node_is_ro);
                        ct_treestore.update_node_aux_icon(shared_iter);
                    }
                }
                break;
            }
        }
    }

    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::npro);
    const CtTreeIter active = _pCtMainWin->curr_tree_iter();
    if (selected_data_holders.count(active.get_node_id_data_holder()) > 0) {
        _pCtMainWin->get_text_view().mm().set_editable(not node_is_ro);
        _pCtMainWin->window_header_update_lock_icon(node_is_ro);
        _pCtMainWin->update_selected_node_statusbar_info();
    }
    _pCtMainWin->refresh_multi_node_editor();
}

void CtActions::_node_date(const bool from_sel_not_root, const int days_offset)
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    const time_t time = std::time(nullptr) + days_offset * 86400;
    const Glib::ustring year = str::time_format("%Y", time);
    const Glib::ustring month = str::time_format("%B", time);
    const Glib::ustring day = str::time_format("%d %a", time);

    std::vector<CtTreeIter> selected_roots;
    if (from_sel_not_root) {
        if (not _is_there_selected_node_or_error()) return;
        selected_roots = _selected_tree_roots();
    }
    else {
        selected_roots.push_back(CtTreeIter{});
    }

    CtStateMachine& state_machine = _pCtMainWin->get_state_machine();
    state_machine.set_go_bk_fw_active(true); // so nodes won't be in the list of visited
    auto on_scope_exit_state = scope_guard([&](void*) { state_machine.set_go_bk_fw_active(false); });
    for (Gtk::TreeModel::iterator node_parent : selected_roots) {
        Gtk::TreeModel::iterator tree_iter_year =
            node_child_exist_or_create(node_parent, year, false/*focusIfExisting*/);
        Gtk::TreeModel::iterator tree_iter_month =
            node_child_exist_or_create(tree_iter_year, month, false/*focusIfExisting*/);
        (void)node_child_exist_or_create(tree_iter_month, day, true/*focusIfExisting*/);
    }
}

void CtActions::node_up() { _nodes_move_vertical(true); }
void CtActions::node_down() { _nodes_move_vertical(false); }

void CtActions::node_right()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    const auto ids = _selected_sibling_node_ids();
    if (ids.empty()) return;
    Gtk::TreeModel::iterator previous = _pCtMainWin->get_tree_store().get_node_from_node_id(ids.front());
    if (--previous) nodes_move_after(ids, previous);
}

void CtActions::node_left()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    const auto ids = _selected_sibling_node_ids();
    if (ids.empty()) return;
    CtTreeIter parent = _pCtMainWin->get_tree_store().get_node_from_node_id(ids.front()).parent();
    if (parent) nodes_move_after(ids, parent.parent(), parent);
}

void CtActions::node_change_father()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    const auto selected_roots = _selected_tree_roots();
    CtTreeIter cursor = _tree_cursor_iter();
    CtTreeIter father_iter = _pCtMainWin->get_tree_store().to_ct_tree_iter(CtDialogs::choose_node_dialog(_pCtMainWin,
                                   _pCtMainWin->get_tree_view(), _("Select the New Parent"), &_pCtMainWin->get_tree_store(), cursor));
    if (not father_iter) return;
    const gint64 new_parent_id = father_iter.get_node_id();
    const bool all_already_under_parent = std::all_of(
        selected_roots.begin(), selected_roots.end(), [&new_parent_id](const CtTreeIter& root) {
            const CtTreeIter parent = root.parent();
            return (parent ? parent.get_node_id() : -1) == new_parent_id;
        });
    if (all_already_under_parent) {
        CtDialogs::info_dialog(_("The new chosen parent is still the old parent!"), *_pCtMainWin);
        return;
    }
    for (const CtTreeIter& root : selected_roots) {
        if (root.get_node_id() == new_parent_id) {
            CtDialogs::error_dialog(_("The new parent can't be one of the nodes to move."), *_pCtMainWin);
            return;
        }
        for (CtTreeIter ancestor = father_iter.parent(); ancestor; ancestor = ancestor.parent()) {
            if (ancestor.get_node_id() == root.get_node_id()) {
                CtDialogs::error_dialog(_("The new parent can't be a descendant of a node to move."), *_pCtMainWin);
                return;
            }
        }
    }

    std::vector<gint64> selected_ids;
    selected_ids.reserve(selected_roots.size());
    for (const CtTreeIter& root : selected_roots) {
        selected_ids.push_back(root.get_node_id());
    }
    nodes_move_after(selected_ids, father_iter);
}

bool CtActions::node_move(Gtk::TreeModel::Path src_path, Gtk::TreeModel::Path dest_path, bool only_test_dest)
{
    if (src_path == dest_path) {
        if (not only_test_dest)
            CtDialogs::error_dialog(_("The new parent can't be the very node to move!"), *_pCtMainWin);
        return false;
    }
    if (dest_path.is_descendant(src_path)) {
        if (not only_test_dest)
            CtDialogs::error_dialog(_("The new parent can't be one of his children!"), *_pCtMainWin);
        return false;
    }
    if (only_test_dest)
        return true;

    Gtk::TreeModel::Path father_path{dest_path};
    father_path.up();
    CtTreeIter father_dest_iter = _pCtMainWin->get_tree_store().get_iter(father_path);
    CtTreeIter src_iter = _pCtMainWin->get_tree_store().get_iter(src_path);

    // 3 cases:
    // 1 - dest iter exists - insert before it, or at very first position
    // 2 - dest iter doesn't exist and there're siblings - insert after siblings
    // 3 - dest iter doesn't exist and no siblings - insert as a first child of father

    // case 1
    if (_pCtMainWin->get_tree_store().get_iter(dest_path)) {
        if (dest_path.prev()) {
            CtTreeIter dest_iter = _pCtMainWin->get_tree_store().get_iter(dest_path); // move iter to insert `before` it
            node_move_after(src_iter, father_dest_iter, dest_iter, false);
        } else {
            node_move_after(src_iter, father_dest_iter, CtTreeIter(), true); // put it as first
        }
    } else { // case 2, 3
        if (dest_path.prev()) {
            CtTreeIter dest_iter = _pCtMainWin->get_tree_store().get_iter(dest_path); // put after siblings
            node_move_after(src_iter, father_dest_iter, dest_iter, false);
        } else {
            node_move_after(src_iter, father_dest_iter, CtTreeIter(), true); // put it as first child
        }
    }
    return true;
}

void CtActions::tree_sort_ascending()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (_tree_sort_level_and_sublevels(_pCtMainWin->get_tree_store().get_store()->children(), true)) {
        _pCtMainWin->get_tree_store().nodes_sequences_fix(Gtk::TreeModel::iterator(), true);
        _pCtMainWin->update_window_save_needed();
    }
}

void CtActions::tree_sort_descending()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (_tree_sort_level_and_sublevels(_pCtMainWin->get_tree_store().get_store()->children(), false)) {
        _pCtMainWin->get_tree_store().nodes_sequences_fix(Gtk::TreeModel::iterator(), true);
        _pCtMainWin->update_window_save_needed();
    }
}

void CtActions::_node_siblings_sort(const bool ascending)
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    const auto selected_ids = _pCtMainWin->selected_tree_node_ids();
    const CtTreeIter cursor = _tree_cursor_iter();
    auto selected = _pCtMainWin->selected_tree_iters(false);
    if (selected.empty()) {
        if (cursor) selected.push_back(cursor);
    }
    CtTreeStore& tree_store = _pCtMainWin->get_tree_store();
    std::unordered_set<gint64> processed_parents;
    bool changed = false;
    for (const CtTreeIter& iter : selected) {
        Gtk::TreeModel::iterator father_iter = iter->parent();
        const gint64 father_id = father_iter
            ? tree_store.to_ct_tree_iter(father_iter).get_node_id()
            : -1;
        if (not processed_parents.insert(father_id).second) continue;
        const Gtk::TreeNodeChildren& children = father_iter
            ? father_iter->children()
            : tree_store.get_store()->children();
        auto need_swap = [this, &ascending](Gtk::TreeModel::iterator& l, Gtk::TreeModel::iterator& r) {
            return _need_node_swap(l, r, ascending);
        };
        if (CtMiscUtil::node_siblings_sort(tree_store.get_store(), children, need_swap)) {
            tree_store.nodes_sequences_fix(father_iter, true);
            changed = true;
        }
    }
    if (changed) {
        _pCtMainWin->update_window_save_needed();
        if (selected_ids.size() > 1u) {
            _pCtMainWin->restore_tree_selection(
                selected_ids, cursor ? cursor.get_node_id() : selected_ids.front());
        }
    }
}

void CtActions::node_siblings_sort_ascending() { _node_siblings_sort(true); }
void CtActions::node_siblings_sort_descending() { _node_siblings_sort(false); }

// Go to the Previous Visited Node
void CtActions::node_go_back()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    CtStateMachine& ct_state_machine = _pCtMainWin->get_state_machine();
    ct_state_machine.set_go_bk_fw_active(true);
    auto on_scope_exit = scope_guard([&](void*) {
        ct_state_machine.set_go_bk_fw_active(false);
        _in_action = false;
    });

    gint64 new_node_id = ct_state_machine.requested_visited_previous();
    while (new_node_id > 0) {
        auto node_iter = _pCtMainWin->get_tree_store().get_node_from_node_id(new_node_id);
        if (node_iter) {
            _pCtMainWin->get_tree_view().set_cursor_safe(node_iter);
            break;
        }
        new_node_id = ct_state_machine.requested_visited_previous();
    }
}

// Go to the Next Visited Node
void CtActions::node_go_forward()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    CtStateMachine& ct_state_machine = _pCtMainWin->get_state_machine();
    ct_state_machine.set_go_bk_fw_active(true);
    auto on_scope_exit = scope_guard([&](void*) {
        ct_state_machine.set_go_bk_fw_active(false);
        _in_action = false;
    });

    gint64 new_node_id = ct_state_machine.requested_visited_next();
    while (new_node_id > 0) {
        auto node_iter = _pCtMainWin->get_tree_store().get_node_from_node_id(new_node_id);
        if (node_iter) {
            _pCtMainWin->get_tree_view().set_cursor_safe(node_iter);
            break;
        }
        new_node_id = ct_state_machine.requested_visited_next();
    }
}

void CtActions::bookmark_curr_node()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    auto selected = _selected_tree_roots();
    CtTreeStore& tree_store = _pCtMainWin->get_tree_store();
    bool changed = false;
    for (const CtTreeIter& iter : selected) {
        if (tree_store.bookmarks_add(iter.get_node_id())) {
            tree_store.update_node_aux_icon(iter);
            changed = true;
        }
    }
    if (changed) {
        _pCtMainWin->menu_set_bookmark_menu_items();
        const CtTreeIter active = _pCtMainWin->curr_tree_iter();
        if (std::any_of(selected.begin(), selected.end(), [&active](const CtTreeIter& iter) {
                return iter.get_node_id() == active.get_node_id();
            })) {
            _pCtMainWin->window_header_update_bookmark_icon(true);
            _pCtMainWin->menu_update_bookmark_menu_item(true);
        }
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::book);
    }
}

void CtActions::bookmark_curr_node_remove()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_there_selected_node_or_error()) return;
    auto selected = _selected_tree_roots();
    CtTreeStore& tree_store = _pCtMainWin->get_tree_store();
    bool changed = false;
    for (const CtTreeIter& iter : selected) {
        if (tree_store.bookmarks_remove(iter.get_node_id())) {
            tree_store.update_node_aux_icon(iter);
            changed = true;
        }
    }
    if (changed) {
        _pCtMainWin->menu_set_bookmark_menu_items();
        const CtTreeIter active = _pCtMainWin->curr_tree_iter();
        if (std::any_of(selected.begin(), selected.end(), [&active](const CtTreeIter& iter) {
                return iter.get_node_id() == active.get_node_id();
            })) {
            _pCtMainWin->window_header_update_bookmark_icon(false);
            _pCtMainWin->menu_update_bookmark_menu_item(false);
        }
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::book);
    }
}

void CtActions::bookmarks_handle()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    CtDialogs::bookmarks_handle_dialog(_pCtMainWin);
}

void CtActions::tree_info()
{
    if (not _is_tree_not_empty_or_error()) return;
    CtSummaryInfo summaryInfo{};
    if (_pCtMainWin->get_tree_store().populate_summary_info(summaryInfo)) {
        CtDialogs::summary_info_dialog(_pCtMainWin, summaryInfo);
    }
}

void CtActions::tree_clear_property_exclude_from_search()
{
    if (_in_action) { spdlog::debug("?? 2*{}", __FUNCTION__); return; }
    _in_action = true;
    auto on_scope_exit = scope_guard([this](void*) { _in_action = false; });

    if (not _is_tree_not_empty_or_error()) return;
    const unsigned nodes_properties_changed = _pCtMainWin->get_tree_store().tree_clear_property_exclude_from_search();
    if (nodes_properties_changed > 0u) {
        _pCtMainWin->window_header_update_ghost_icon(false);
    }
    CtDialogs::info_dialog(str::format(_("%s Nodes Properties Changed"), std::to_string(nodes_properties_changed)), *_pCtMainWin);
}

void CtActions::node_link_to_clipboard()
{
    if (not _is_there_selected_node_or_error()) return;
    CtClipboard(_pCtMainWin).node_links_to_clipboard(_selected_tree_roots());
}

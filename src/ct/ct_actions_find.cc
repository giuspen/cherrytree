/*
 * ct_actions_find.cc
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

#include "ct_actions.h"
#include <gtkmm/dialog.h>
#include <glibmm/regex.h>
#include <regex>
#include "ct_image.h"
#include "ct_dialogs.h"
#include "ct_logging.h"
#include "ct_command_bridge.h"

void CtActions::find_matches_store_reset()
{
    _s_state.match_store = CtMatchDialogStore::create(_pCtConfig->maxMatchesInPage);
    if (_s_state.pMatchStoreDialog) {
        delete _s_state.pMatchStoreDialog;
        _s_state.pMatchStoreDialog = nullptr;
    }
}

void CtActions::_find_init()
{
    _s_state.pMatchStoreDialog = nullptr;
    find_matches_store_reset();
    std::time_t curr_time = std::time(nullptr);
    std::time_t yesterday_time = curr_time - 86400; //24*60*60
    _s_options.ts_cre_after  = {yesterday_time, false};
    _s_options.ts_mod_after  = {yesterday_time, false};
    _s_options.ts_cre_before = {curr_time, false};
    _s_options.ts_mod_before = {curr_time, false};
}

void CtActions::find_in_selected_node()
{
    _s_state.replace_active = false;
    find_replace_in_selected_node();
}

void CtActions::find_replace_in_selected_node()
{
    if (not _is_there_selected_node_or_error()) return;

    if (not _s_state.from_find_iterated) {
        _s_state.latest_node_offset_match_start = -1;
        _s_state.latest_node_offset_match_end = -1;
        _s_state.latest_node_offset_node_id = -1;
        _s_state.find_iter_anchlist_size = 0u;
        text_view_n_buffer_codebox_proof proof = _get_text_view_n_buffer_codebox_proof();
        Glib::ustring entry_predefined_text = CtTextIterUtil::get_selected_text(proof.text_view->get_buffer());
        if (entry_predefined_text.length()) {
            _s_options.str_find = entry_predefined_text;
        }
        Glib::ustring title = _s_state.replace_active ? _("Replace in Current Node") : _("Search in Current Node");
        CtDialogs::dialog_search(_pCtMainWin, title, _s_options, _s_state, false/*multiple_nodes*/);
    }
    else {
        find_in_selected_node_ok_clicked();
    }
}

void CtActions::find_in_selected_node_ok_clicked()
{
    Glib::RefPtr<Glib::Regex> re_pattern = _create_re_pattern(_s_state.curr_find_pattern);
    if (not re_pattern) return;

    bool forward = _s_options.direction_fw;
    if (_s_state.from_find_back) {
        forward = not forward;
        _s_state.from_find_back = false;
    }
    const bool first_fromsel = 1 == _s_options.all_firstsel_firstall or _s_state.from_find_iterated;
    const bool all_matches = 0 == _s_options.all_firstsel_firstall;
    _s_state.matches_num = 0;

    // searching start
    auto on_scope_exit = scope_guard([&](void*) { _pCtMainWin->user_active() = true; });
    _pCtMainWin->user_active() = false;

    if (all_matches) {
        _s_state.match_store->deep_clear();
        _s_state.all_matches_first_in_node = true;
    }
    CtTreeIter::clear_hit_exclusion_from_search();

    Glib::RefPtr<Gtk::TextBuffer> curr_buffer = _pCtMainWin->get_text_view().get_buffer();

    while (_parse_node_content_iter(_pCtMainWin->curr_tree_iter(),
                                    curr_buffer,
                                    re_pattern,
                                    forward,
                                    first_fromsel,
                                    all_matches,
                                    true/*first_node*/))
    {
        ++_s_state.matches_num;
        if (not all_matches) break;
    }
    if (0 == _s_state.matches_num) {
        CtDialogs::no_matches_dialog(_pCtMainWin,
                                     "'" + _s_options.str_find + "'  -  0 " + _("Matches"),
                                     str::format(_("<b>The pattern '%s' was not found</b>"), str::xml_escape(_s_state.curr_find_pattern)));
    }
    else if (all_matches) {
        CtDialogs::match_dialog(_s_options.str_find, _pCtMainWin, _s_state);
    }
    else if (_s_options.iterative_dialog) {
        CtDialogs::iterated_find_dialog(_pCtMainWin, _s_state);
    }
}

static int _count_nodes(const Gtk::TreeNodeChildren& children);

#if GTKMM_MAJOR_VERSION >= 4
// gtkmm4: TreeNodeConstChildren exists and is returned from const node's children()
static int _count_nodes_const(const Gtk::TreeNodeConstChildren& children)
{
    int count{1};
    for (auto& child : children) { count += _count_nodes_const(child.children()); }
    return count;
}
#endif

static int _count_nodes(const Gtk::TreeNodeChildren& children)
{
    int count{1};
    for (const auto& child : children) {
        #if GTKMM_MAJOR_VERSION >= 4
        count += _count_nodes(static_cast<const Gtk::TreeNodeChildren&>(child.children()));
        #else
        count += _count_nodes(child.children());
        #endif
    }
    return count;
}

void CtActions::find_in_multiple_nodes()
{
    _s_state.replace_active = false;
    find_replace_in_multiple_nodes();
}

void CtActions::find_replace_in_multiple_nodes()
{
    if (not _is_there_selected_node_or_error()) return;

    if (not _s_state.from_find_iterated) {
        _s_state.latest_node_offset_match_start = -1;
        _s_state.latest_node_offset_match_end = -1;
        _s_state.latest_node_offset_node_id = -1;
        _s_state.find_iter_anchlist_size = 0u;
        if (_s_state.find_iterated_last_name_n_tags_id > 0) {
            _s_state.find_iterated_last_name_n_tags_id = 0;
            spdlog::debug("{} find_iterated_last_name_n_tags_id 0", __FUNCTION__);
        }
        if (_s_state.find_iterated_last_drawing_canvases_id > 0) {
            _s_state.find_iterated_last_drawing_canvases_id = 0;
        }
        if (_s_state.find_iterated_last_text_in_images_id > 0) {
            _s_state.find_iterated_last_text_in_images_id = 0;
        }
        text_view_n_buffer_codebox_proof proof = _get_text_view_n_buffer_codebox_proof();
        Glib::ustring entry_predefined_text = CtTextIterUtil::get_selected_text(proof.text_view->get_buffer());
        if (not entry_predefined_text.empty()) {
            _s_options.str_find = entry_predefined_text;
        }
        Glib::ustring title = _s_state.replace_active ? _("Replace in Multiple Nodes") : _("Search in Multiple Nodes");
        CtDialogs::dialog_search(_pCtMainWin, title, _s_options, _s_state, true/*multiple_nodes*/);
    }
    else {
        find_in_multiple_nodes_ok_clicked();
    }
}

void CtActions::find_in_multiple_nodes_ok_clicked()
{
    Glib::RefPtr<Glib::Regex> re_pattern = _create_re_pattern(_s_state.curr_find_pattern);
    if (not re_pattern) return;

    CtStatusBar& ctStatusBar = _pCtMainWin->get_status_bar();
    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();

    Gtk::TreeModel::iterator node_iter;
    bool forward = _s_options.direction_fw;
    if (_s_state.from_find_back) {
        forward = not forward;
        _s_state.from_find_back = false;
    }
    const bool first_fromsel = 1 == _s_options.all_firstsel_firstall or _s_state.from_find_iterated;
    const bool all_matches = 0 == _s_options.all_firstsel_firstall;
    if (first_fromsel or _s_options.only_sel_n_subnodes) {
        _s_state.first_useful_node = false; // no one node content was parsed yet
        node_iter = _pCtMainWin->curr_tree_iter();
    }
    else {
        _s_state.first_useful_node = true; // all range will be parsed so no matter
        node_iter = forward ? ctTreeStore.get_iter_first() : ctTreeStore.get_tree_iter_last_sibling(ctTreeStore.get_store()->children());
    }
    _s_state.matches_num = 0;
    if (all_matches) {
        _s_state.match_store->deep_clear();
    }
    CtTreeIter::clear_hit_exclusion_from_search();
    CtProtectedAreas::clear_hit_locked_area();

    // searching start
    bool user_active_restore = _pCtMainWin->user_active();
    _pCtMainWin->user_active() = false;
    _s_state.processed_nodes = 0;
    _s_state.latest_matches = 0;
    _s_state.counted_nodes = _s_options.only_sel_n_subnodes ? _count_nodes(_pCtMainWin->curr_tree_iter()->children()) : (_count_nodes(ctTreeStore.get_store()->children()) - 1);
    if (all_matches) {
        ctStatusBar.progressBar.set_text("0");
        ctStatusBar.progressBar.show();
        ctStatusBar.stopButton.show();
        ctStatusBar.set_progress_stop(false);
#if GTKMM_MAJOR_VERSION < 4
        #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        while (gtk_events_pending()) gtk_main_iteration();
        #else
        while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
        #endif
#else
        // GTK4 event loop processing
        auto app_context = Glib::MainContext::get_default();
        while (app_context->pending()) app_context->iteration(false);
#endif
    }
    std::time_t search_start_time = std::time(nullptr);
    while (node_iter) {
        _s_state.all_matches_first_in_node = true;
        CtTreeIter ct_node_iter = ctTreeStore.to_ct_tree_iter(node_iter);
        if (_s_options.node_content) {
            Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ct_node_iter.get_node_text_buffer();
            if (not pTextBuffer) {
                CtDialogs::error_dialog(str::format(_("Failed to retrieve the content of the node '%s'"), ct_node_iter.get_node_name().raw()), *_pCtMainWin);
                break;
            }
        }
        CtMatchType matchType{CtMatchType::None};
        auto f_matchTypeNotNone = [&](){
            matchType = _parse_given_node_content(ct_node_iter, re_pattern, forward, first_fromsel, all_matches, matchType);
            return CtMatchType::None != matchType;
        };
        while (f_matchTypeNotNone()) {
            ++_s_state.matches_num;
            if (not all_matches or ctStatusBar.is_progress_stop()) break;
        }
        ++_s_state.processed_nodes;
        if (_s_state.matches_num > 0 and not all_matches) break;
        if (_s_options.only_sel_n_subnodes and not _s_state.from_find_iterated) break;
        Gtk::TreeModel::iterator last_top_node_iter = node_iter; // we need this if we start from a node that is not in top level
        if (forward) { ++node_iter; }
        else         { --node_iter; }
        if (not node_iter and _s_options.only_sel_n_subnodes) break;
        // code that, in case we start from a node that is not top level, climbs towards the top
        while (not node_iter) {
            node_iter = last_top_node_iter->parent();
            if (node_iter) {
                last_top_node_iter = node_iter;
                // we do not check the parent on purpose, only the uncles in the proper direction
                if (forward) { ++node_iter; }
                else         { --node_iter; }
            }
            else break;
        }
        if (ctStatusBar.is_progress_stop()) break;
        if (all_matches) {
            _update_all_matches_progress();
        }
    }
    std::time_t search_end_time = std::time(nullptr);
    spdlog::debug("Search took {} sec", search_end_time - search_start_time);

    _pCtMainWin->user_active() = user_active_restore;
    if (0 == _s_state.matches_num) {
        CtDialogs::no_matches_dialog(_pCtMainWin,
                                     "'" + _s_options.str_find + "'  -  0 " + _("Matches"),
                                     str::format(_("<b>The pattern '%s' was not found</b>"), str::xml_escape(_s_state.curr_find_pattern)));
    }
    else {
        if (all_matches) {
            CtDialogs::match_dialog(_s_options.str_find, _pCtMainWin, _s_state);
        }
        else {
            if (_s_options.iterative_dialog) {
                CtDialogs::iterated_find_dialog(_pCtMainWin, _s_state);
            }
        }
    }
    if (all_matches) {
        ctStatusBar.progressBar.hide();
        ctStatusBar.stopButton.hide();
        ctStatusBar.set_progress_stop(false);
    }
}

// Continue the previous search (a_node/in_selected_node/in_all_nodes)
void CtActions::find_again_iter(const bool fromIterativeDialog)
{
    const bool restore_iterative_dialog = _s_options.iterative_dialog;
    _s_options.iterative_dialog = fromIterativeDialog;
    _s_state.from_find_iterated = true;
    if (0u != _s_state.find_iter_anchlist_size) {
        if (_s_state.from_find_back == _s_options.direction_fw) {
            if (_s_state.find_iter_anchlist_idx >= 1u) {
                --_s_state.find_iter_anchlist_idx;
                spdlog::debug("{}-- {}/{}", __FUNCTION__, _s_state.find_iter_anchlist_idx, _s_state.find_iter_anchlist_size);
            }
            else {
                spdlog::debug("{} LOLIM {}/{}", __FUNCTION__, _s_state.find_iter_anchlist_idx, _s_state.find_iter_anchlist_size);
                _s_state.find_iter_anchlist_size = 0u;
                Glib::RefPtr<Gtk::TextBuffer> text_buffer = _pCtMainWin->get_text_view().get_buffer();
                Gtk::TextIter min_iter = text_buffer->get_iter_at_offset(_s_state.latest_match_offsets.first);
                if (not min_iter.backward_char()) {
                    spdlog::debug("?? {} obj at offs 0", __FUNCTION__);
                    _s_state.find_back_exclude_obj_offs_zero = true;
                }
                else {
                    text_buffer->place_cursor(min_iter);
                }
            }
        }
        else {
            if (_s_state.find_iter_anchlist_idx < (_s_state.find_iter_anchlist_size - 1u)) {
                ++_s_state.find_iter_anchlist_idx;
                spdlog::debug("{}++ {}/{}", __FUNCTION__, _s_state.find_iter_anchlist_idx, _s_state.find_iter_anchlist_size);
            }
            else {
                spdlog::debug("{} HILIM {}/{}", __FUNCTION__, _s_state.find_iter_anchlist_idx, _s_state.find_iter_anchlist_size);
                _s_state.find_iter_anchlist_size = 0u;
                Glib::RefPtr<Gtk::TextBuffer> text_buffer = _pCtMainWin->get_text_view().get_buffer();
                Gtk::TextIter max_iter = text_buffer->get_iter_at_offset(_s_state.latest_match_offsets.second);
                text_buffer->place_cursor(max_iter);
            }
        }
    }
    switch (_s_state.curr_find_type) {
        case CtCurrFindType::SingleNode: {
            find_replace_in_selected_node();
        } break;
        case CtCurrFindType::MultipleNodes: {
            find_replace_in_multiple_nodes();
        } break;
        default:
            CtDialogs::warning_dialog(_("No Previous Search Was Performed During This Session."), *_pCtMainWin);
    }
    _s_state.from_find_iterated = false;
    _s_options.iterative_dialog = restore_iterative_dialog;
}

// Continue the previous search (a_node/in_selected_node/in_all_nodes) but in Opposite Direction
void CtActions::find_back_iter(const bool fromIterativeDialog)
{
    _s_state.from_find_back = true;
    _s_state.replace_active = false;
    find_again_iter(fromIterativeDialog);
}

// Replace a pattern in the selected Node
void CtActions::replace_in_selected_node()
{
    _s_state.replace_active = true;
    _s_state.replace_subsequent = false;
    find_replace_in_selected_node();
}

// Replace the pattern in all the Tree Nodes
void CtActions::replace_in_multiple_nodes()
{
    _s_state.replace_active = true;
    _s_state.replace_subsequent = false;
    find_replace_in_multiple_nodes();
}

// Continue the previous replace (a_node/in_selected_node/in_all_nodes)
void CtActions::replace_again()
{
    _s_state.replace_active = true;
    _s_state.replace_subsequent = true;
    find_again_iter(false/*fromIterativeDialog*/);
    _s_state.replace_active = false;
    _s_state.replace_subsequent = false;
}

// Restore AllMatchesDialog
void CtActions::find_forget_locked()
{
    const bool was_in_loading = _s_state.in_loading;
    _s_state.in_loading = true; // the list is changed here and not by the user
    const bool isChanged = _s_state.match_store->remove_rows([this](const gint64 node_id) {
        return 0 != _pCtMainWin->get_protected_areas().locked_area_of(node_id);
    });
    if (isChanged and _s_state.pMatchStoreDialog) _s_state.match_store->load_current_page();
    _s_state.in_loading = was_in_loading;
}

void CtActions::find_allmatchesdialog_restore()
{
    CtDialogs::match_dialog(_s_options.str_find, _pCtMainWin, _s_state);
}

// Returns True if pattern was found, False otherwise
CtMatchType CtActions::_parse_given_node_content(CtTreeIter node_iter,
                                                 Glib::RefPtr<Glib::Regex> re_pattern,
                                                 bool forward,
                                                 bool first_fromsel,
                                                 bool all_matches,
                                                 CtMatchType thisNodeLastMatchType)
{
    const gint64 argNodeId = node_iter.get_node_id();
    std::optional<bool> optFirstNode;
    if (not _s_state.first_useful_node) {
        // first_fromsel plus first_node not already parsed
        CtTreeIter selTreeIter = _pCtMainWin->curr_tree_iter();
        if (not selTreeIter or argNodeId == selTreeIter.get_node_id()) {
            _s_state.first_useful_node = true; // a first_node was parsed
            optFirstNode = true;
        }
    }
    else {
        // not first_fromsel or first_fromsel with first_node already parsed
        optFirstNode = false;
    }
    // A locked protected area has no descendants in the tree, so nothing of it
    // can be reached from here; count it so the user can be told it was skipped.
    if (_pCtMainWin->get_protected_areas().is_locked(node_iter.get_node_id())) {
        CtProtectedAreas::note_hit_locked_area();
        return CtMatchType::None;
    }
    if (optFirstNode.has_value() and (not node_iter.get_node_is_excluded_from_search() or _s_options.override_exclusions)) {
        if (_s_options.node_content) {
            if (_parse_node_content_iter(node_iter,
                                         node_iter.get_node_text_buffer(),
                                         re_pattern,
                                         forward,
                                         first_fromsel,
                                         all_matches,
                                         optFirstNode.value()))
            {
                return CtMatchType::Content;
            }
        }
        if (_s_options.node_name_n_tags and
            (not all_matches or CtMatchType::NameNTags != thisNodeLastMatchType))
        {
            if (_parse_node_name_n_tags_iter(node_iter, re_pattern, all_matches)) {
                if (_s_state.find_iterated_last_name_n_tags_id <= 0 or
                    _s_state.find_iterated_last_name_n_tags_id != argNodeId)
                {
                    _s_state.find_iterated_last_name_n_tags_id = argNodeId;
                    //spdlog::debug("{} find_iterated_last_name_n_tags_id {}", __FUNCTION__, _s_state.find_iterated_last_name_n_tags_id);
                    return CtMatchType::NameNTags;
                }
                spdlog::debug("skipped name_n_tags {}", argNodeId);
            }
        }
        if (_s_state.find_iterated_last_name_n_tags_id > 0) {
            _s_state.find_iterated_last_name_n_tags_id = 0;
            //spdlog::debug("{} find_iterated_last_name_n_tags_id 0", __FUNCTION__);
        }
        if (_s_options.drawing_canvases and
            (not all_matches or CtMatchType::DrawingCanvases != thisNodeLastMatchType))
        {
            if (_parse_node_drawing_canvases_iter(node_iter, re_pattern, all_matches)) {
                if (_s_state.find_iterated_last_drawing_canvases_id <= 0 or
                    _s_state.find_iterated_last_drawing_canvases_id != argNodeId)
                {
                    _s_state.find_iterated_last_drawing_canvases_id = argNodeId;
                    return CtMatchType::DrawingCanvases;
                }
            }
        }
        if (_s_state.find_iterated_last_drawing_canvases_id > 0) {
            _s_state.find_iterated_last_drawing_canvases_id = 0;
        }
        if (_s_options.text_in_images and
            (not all_matches or CtMatchType::TextInImages != thisNodeLastMatchType))
        {
            if (_parse_node_image_ocr_text_iter(node_iter, re_pattern, all_matches)) {
                if (_s_state.find_iterated_last_text_in_images_id <= 0 or
                    _s_state.find_iterated_last_text_in_images_id != argNodeId)
                {
                    _s_state.find_iterated_last_text_in_images_id = argNodeId;
                    return CtMatchType::TextInImages;
                }
            }
        }
        if (_s_state.find_iterated_last_text_in_images_id > 0) {
            _s_state.find_iterated_last_text_in_images_id = 0;
        }
    }

    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    if (not node_iter.get_node_children_are_excluded_from_search() or _s_options.override_exclusions) {
        // check for children
        if (not node_iter->children().empty()) {
            Gtk::TreeModel::iterator child_iter = forward ? node_iter->children().begin() : --node_iter->children().end();
            while (child_iter and not _pCtMainWin->get_status_bar().is_progress_stop()) {
                _s_state.all_matches_first_in_node = true;
                CtTreeIter ct_node_iter = ctTreeStore.to_ct_tree_iter(child_iter);
                if (_s_options.node_content) {
                    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ct_node_iter.get_node_text_buffer();
                    if (not pTextBuffer) {
                        CtDialogs::error_dialog(str::format(_("Failed to retrieve the content of the node '%s'"), ct_node_iter.get_node_name().raw()), *_pCtMainWin);
                        break;
                    }
                }
                CtMatchType matchType{CtMatchType::None};
                auto f_matchTypeNotNone = [&](){
                    matchType = _parse_given_node_content(ct_node_iter, re_pattern, forward, first_fromsel, all_matches, matchType);
                    return CtMatchType::None != matchType;
                };
                while (f_matchTypeNotNone()) {
                    ++_s_state.matches_num;
                    if (not all_matches or _pCtMainWin->get_status_bar().is_progress_stop()) break;
                }
                if (_s_state.matches_num > 0 and not all_matches) break;
                if (forward) child_iter = ++child_iter;
                else         child_iter = --child_iter;
                _s_state.processed_nodes += 1;
                if (all_matches) {
                    _update_all_matches_progress();
                }
            }
        }
    }
    return CtMatchType::None;
}

// Returns True if pattern was found, False otherwise
bool CtActions::_parse_node_name_n_tags_iter(CtTreeIter& node_iter,
                                             Glib::RefPtr<Glib::Regex> re_pattern,
                                             const bool all_matches)
{
    if (not _is_node_within_time_filter(node_iter)) {
        return false;
    }

    Glib::ustring node_name = node_iter.get_node_name();
    if (_s_options.accent_insensitive) {
        node_name = str::diacritical_to_ascii(node_name);
    }
    Glib::ustring text_tags = node_iter.get_node_tags();
    Glib::MatchInfo match_info;
    if (text_tags.empty()) {
        (void)re_pattern->match(node_name, match_info);
    }
    else {
        if (_s_options.accent_insensitive) {
            text_tags = str::diacritical_to_ascii(text_tags);
        }
        (void)re_pattern->match(node_name + CtConst::CHAR_SPACE + text_tags, match_info);
    }

    if (match_info.matches()) {
        if (all_matches) {
            gint64 node_id = node_iter.get_node_id();
            Glib::ustring node_hier_name = CtMiscUtil::get_node_hierarchical_name(node_iter, "  /  ", false/*for_filename*/, true/*root_to_leaf*/);
            const Glib::ustring line_content = CtTextIterUtil::get_first_line_content(node_iter.get_node_text_buffer());
            _s_state.match_store->add_row(node_id,
                                          text_tags.empty() ? node_name : node_name + "\n [" +  _("Tags") + _(": ") + text_tags + "]",
                                          str::xml_escape(node_hier_name),
                                          0, 0, 0/*line_num*/, line_content, CtAnchWidgType::None, 0, 0, 0);
        }
        if (_s_state.replace_active and not node_iter.get_node_read_only()) {
            Glib::ustring replacer_text = _s_options.str_replace;
            node_name = re_pattern->replace(node_name.c_str(), -1, 0, replacer_text, static_cast<Glib::RegexMatchFlags>(0));
            node_iter.set_node_name(node_name);
            node_iter.pending_edit_db_node_prop();
        }
        if (not all_matches) {
            _pCtMainWin->get_tree_view().set_cursor_safe(node_iter);
            _pCtMainWin->get_text_view().mm().grab_focus();
        }
        return true;
    }
    return false;
}

bool CtActions::_parse_node_drawing_canvases_iter(CtTreeIter& node_iter,
                                                  Glib::RefPtr<Glib::Regex> re_pattern,
                                                  const bool all_matches)
{
    if (not _is_node_within_time_filter(node_iter)) {
        return false;
    }

    const auto& canvases = node_iter.get_drawing_canvases();
    if (canvases.empty()) {
        return false;
    }

    bool found = false;
    for (const auto& canvas : canvases) {
        Glib::ustring canvas_name{canvas.name};
        if (_s_options.accent_insensitive) {
            canvas_name = str::diacritical_to_ascii(canvas_name);
        }
        Glib::MatchInfo match_info;
        bool name_matches = not canvas_name.empty() and re_pattern->match(canvas_name, match_info);

        std::vector<Glib::ustring> matching_texts;
        for (const auto& stroke : canvas.strokes) {
            if (stroke.type != CtDrawingElementType::Text or stroke.textContent.empty()) {
                continue;
            }
            Glib::ustring text{stroke.textContent};
            if (_s_options.accent_insensitive) {
                text = str::diacritical_to_ascii(text);
            }
            Glib::MatchInfo text_match;
            if (re_pattern->match(text, text_match)) {
                matching_texts.emplace_back(stroke.textContent);
            }
        }

        if (not name_matches and matching_texts.empty()) {
            continue;
        }
        found = true;

        if (all_matches) {
            gint64 node_id = node_iter.get_node_id();
            Glib::ustring node_hier_name = CtMiscUtil::get_node_hierarchical_name(node_iter, "  /  ", false, true);
            Glib::ustring display_name = Glib::ustring("[") + _("Canvas") + ": " + canvas.name.c_str() + "]";
            if (not matching_texts.empty()) {
                for (const auto& txt : matching_texts) {
                    _s_state.match_store->add_row(node_id,
                                                  display_name,
                                                  str::xml_escape(node_hier_name),
                                                  0, 0, 0, txt, CtAnchWidgType::None, 0, 0, 0);
                }
            }
            if (name_matches) {
                _s_state.match_store->add_row(node_id,
                                              display_name,
                                              str::xml_escape(node_hier_name),
                                              0, 0, 0, canvas_name, CtAnchWidgType::None, 0, 0, 0);
            }
        }
    }

    if (found and not all_matches) {
        _pCtMainWin->get_tree_view().set_cursor_safe(node_iter);
        _pCtMainWin->get_text_view().mm().grab_focus();
    }
    return found;
}

// Where the image is in the buffer of the page or, when in a table, of the cell
static int s_get_image_offset(const CtNodeImage& image, const Glib::RefPtr<Gtk::TextBuffer>& pPageBuffer)
{
    auto pBuffer = image.pTable ? image.pTable->getRichCell(image.cellIdx / image.pTable->get_num_columns(),
                                                            image.cellIdx % image.pTable->get_num_columns())->get_buffer() : pPageBuffer;
    return pBuffer->get_iter_at_child_anchor(image.pImagePng->getTextChildAnchor()).get_offset();
}

static sigc::connection s_followMatchConnection;

// A match in a table gets its place in some steps after its node was selected, as the rows of the
// table get their heights: bring it to the middle of the page, until it stays in its place.
// f_place: where it is in the table, none when not laid out yet. evenIfVisible: also when it is on the screen already
static void s_follow_match_in_table(CtMainWin* pCtMainWin,
                                    const gint64 nodeId,
                                    const int tableOffset,
                                    std::function<std::optional<int>(const CtTreeIter&, CtTableCommon*)> f_place,
                                    const bool evenIfVisible)
{
    s_followMatchConnection.disconnect();
    s_followMatchConnection = Glib::signal_timeout().connect(sigc::track_obj([=, last = std::make_pair(-1, -1.0), stepsSame = 0, stepsLeft = 50]() mutable {
        const CtTreeIter currIter = pCtMainWin->curr_tree_iter();
        if (not currIter or currIter.get_node_id() != nodeId) return false;
        Gtk::TextView& pageView = pCtMainWin->get_text_view().mm();
        auto vadj = pageView.get_vadjustment();
        for (CtAnchoredWidget* pWidget : currIter.get_anchored_widgets_fast()) {
            auto pTable = dynamic_cast<CtTableCommon*>(pWidget);
            if (not pTable or pTable->getOffset() != tableOffset) continue;
            Gdk::Rectangle tableRect;
            pageView.get_iter_location(pageView.get_buffer()->get_iter_at_child_anchor(pTable->getTextChildAnchor()), tableRect);
            const std::optional<int> placeInTable = f_place(currIter, pTable);
            if (not placeInTable or *placeInTable < 0 or *placeInTable > tableRect.get_height()) break;
            const auto curr = std::make_pair(tableRect.get_y() + *placeInTable, vadj->get_upper());
            if (curr != last) {
                last = curr;
                stepsSame = 0;
                const double viewH = vadj->get_page_size();
                const double margin = std::min(20.0, viewH / 4.0);
                if (evenIfVisible or curr.first < vadj->get_value() + margin or curr.first > vadj->get_value() + viewH - margin) {
                    vadj->set_value(std::max(0.0, curr.first - viewH / 2.0));
                }
            }
            else if (++stepsSame >= 10) {
                return false;
            }
            break;
        }
        return --stepsLeft > 0;
    }, *pCtMainWin), 20);
}

// Bring the highlighted text of an image of the page to the middle of it
static void s_scroll_to_image_match(CtMainWin* pCtMainWin, CtImagePng* pImagePng)
{
    s_followMatchConnection.disconnect();
    Gtk::TextView& pageView = pCtMainWin->get_text_view().mm();
    const int highlightY = pImagePng->get_highlight_display_y();
    Gdk::Rectangle iterRect;
    pageView.get_iter_location(pageView.get_buffer()->get_iter_at_child_anchor(pImagePng->getTextChildAnchor()), iterRect);
    const int targetBufY = iterRect.get_y() + (highlightY >= 0 ? highlightY : iterRect.get_height() / 2);
    if (auto vadj = pageView.get_vadjustment()) {
        const double viewH = vadj->get_page_size();
        vadj->set_value(std::max(0.0, targetBufY - viewH / 2.0));
    }
}

bool CtActions::_parse_node_image_ocr_text_iter(CtTreeIter& node_iter,
                                                 Glib::RefPtr<Glib::Regex> re_pattern,
                                                 const bool all_matches)
{
    if (not _is_node_within_time_filter(node_iter)) {
        return false;
    }

    bool found = false;
    std::optional<CtNodeImage> matchedImage;
    std::vector<std::tuple<CtImagePng*, int, int>> highlights;
    for (const CtNodeImage& image : node_iter.get_images_png()) {
        CtImagePng* pImagePng = image.pImagePng;
        Glib::ustring ocrText = pImagePng->get_ocr_text();
        if (ocrText.empty()) continue;
        if (_s_options.accent_insensitive) {
            ocrText = str::diacritical_to_ascii(ocrText);
        }
        Glib::MatchInfo match_info;
        if (not re_pattern->match(ocrText, match_info)) continue;
        found = true;
        if (all_matches) {
            gint64 node_id = node_iter.get_node_id();
            Glib::ustring node_hier_name = CtMiscUtil::get_node_hierarchical_name(node_iter, "  /  ", false, true);
            Glib::ustring node_name = node_iter.get_node_name();
            const Glib::ustring& fullOcrText = pImagePng->get_ocr_text();
            do {
                int match_start_byte{0}, match_end_byte{0};
                match_info.fetch_pos(0, match_start_byte, match_end_byte);
                int match_start = str::byte_pos_to_symb_pos(ocrText, match_start_byte);
                int match_end = str::byte_pos_to_symb_pos(ocrText, match_end_byte);
                const int ctx = 20;
                int snipStart = std::max(0, match_start - ctx);
                int snipEnd = std::min(static_cast<int>(fullOcrText.size()), match_end + ctx);
                Glib::ustring snippet;
                if (snipStart > 0) snippet += "...";
                snippet += fullOcrText.substr(snipStart, snipEnd - snipStart);
                if (snipEnd < static_cast<int>(fullOcrText.size())) snippet += "...";
                const CtAnchoredWidget* pOnPage = image.pTable ? static_cast<CtAnchoredWidget*>(image.pTable) : pImagePng;
                _s_state.match_store->add_row(node_id,
                                              node_name,
                                              str::xml_escape(node_hier_name),
                                              pOnPage->getOffset(), pOnPage->getOffset() + 1, 0,
                                              Glib::ustring{"[Image OCR] "} + snippet,
                                              CtAnchWidgType::ImagePng, image.cellIdx, match_start, match_end,
                                              image.pTable ? s_get_image_offset(image, node_iter.get_node_text_buffer()) : -1);
            } while (match_info.next());
        }
        else {
            int match_start_byte{0}, match_end_byte{0};
            match_info.fetch_pos(0, match_start_byte, match_end_byte);
            int match_start = str::byte_pos_to_symb_pos(ocrText, match_start_byte);
            int match_end = str::byte_pos_to_symb_pos(ocrText, match_end_byte);
            pImagePng->highlight_ocr_match(match_start, match_end);
            highlights.emplace_back(pImagePng, match_start, match_end);
            matchedImage = image;
        }
    }
    if (found and not all_matches) {
        _pCtMainWin->get_tree_view().set_cursor_safe(node_iter);
        _pCtMainWin->get_text_view().mm().grab_focus();
        if (matchedImage) {
            if (matchedImage->pTable) {
                find_match_in_obj_focus(matchedImage->pTable->getOffset(),
                                        _pCtMainWin->get_text_view().get_buffer(),
                                        _pCtMainWin,
                                        node_iter,
                                        CtAnchWidgType::ImagePng,
                                        matchedImage->cellIdx,
                                        std::get<1>(highlights.back()),
                                        std::get<2>(highlights.back()),
                                        s_get_image_offset(*matchedImage, _pCtMainWin->get_text_view().get_buffer()));
                // the other images with the text stay highlighted too
                for (const auto& [pImagePng, match_start, match_end] : highlights) {
                    pImagePng->highlight_ocr_match(match_start, match_end);
                }
            }
            else {
                s_scroll_to_image_match(_pCtMainWin, matchedImage->pImagePng);
            }
        }
    }
    return found;
}

// Returns True if pattern was found, False otherwise
bool CtActions::_parse_node_content_iter(const CtTreeIter& tree_iter,
                                         Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                         Glib::RefPtr<Glib::Regex> re_pattern,
                                         bool forward,
                                         bool first_fromsel,
                                         bool all_matches,
                                         bool first_node)
{
    if (not _is_node_within_time_filter(tree_iter)) {
        return false;
    }

    Gtk::TextIter start_iter;
    if ((first_fromsel and first_node) or (all_matches and not _s_state.all_matches_first_in_node)) {
        start_iter = _get_inner_start_iter(text_buffer, forward, all_matches);
    }
    else {
        start_iter = forward ? text_buffer->begin() : text_buffer->end();
        if (all_matches) _s_state.all_matches_first_in_node = false;
    }
    bool pattern_found = _find_pattern(tree_iter, text_buffer, re_pattern, start_iter, forward, all_matches);

    if (_s_state.replace_active and pattern_found)
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/, &tree_iter);
    return pattern_found;
}

// Get start_iter when not at beginning or end
Gtk::TextIter CtActions::_get_inner_start_iter(Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                               const bool forward,
                                               const bool all_matches)
{
    Gtk::TextIter min_iter, max_iter;
    if (all_matches and _s_state.latest_match_offsets.first >= 0 and _s_state.latest_match_offsets.second >= 0) {
        min_iter = text_buffer->get_iter_at_offset(_s_state.latest_match_offsets.first);
        max_iter = text_buffer->get_iter_at_offset(_s_state.latest_match_offsets.second);
    }
    else if (text_buffer->get_has_selection()) {
        text_buffer->get_selection_bounds(min_iter, max_iter);
    }
    else {
        min_iter = text_buffer->get_iter_at_mark(text_buffer->get_insert());
        max_iter = min_iter;
    }
    Gtk::TextIter start_iter;
    if (not _s_state.replace_active or _s_state.replace_subsequent) {
        // it's a find or subsequent replace, so we want, given a selected word, to find for the subsequent one
        if (forward)    start_iter = max_iter;
        else            start_iter = min_iter;
    }
    else {
        // it's a first replace, so we want, given a selected word, to replace starting from this one
        if (forward)    start_iter = min_iter;
        else            start_iter = max_iter;
    }
    //spdlog::debug("fw={} m={} M={} -> s={}", forward, min_iter.get_offset(), max_iter.get_offset(), start_iter.get_offset());
    return start_iter;
}

//"""Returns True if the given node_iter is within the Time Filter"""
bool CtActions::_is_node_within_time_filter(const CtTreeIter& node_iter)
{
    gint64 ts_cre = node_iter.get_node_creating_time();
    if (_s_options.ts_cre_after.on and ts_cre < _s_options.ts_cre_after.time)
        return false;
    if (_s_options.ts_cre_before.on and ts_cre > _s_options.ts_cre_before.time)
        return false;
    gint64 ts_mod = node_iter.get_node_modification_time();
    if (_s_options.ts_mod_after.on and ts_mod < _s_options.ts_mod_after.time)
        return false;
    if (_s_options.ts_mod_before.on and ts_mod > _s_options.ts_mod_before.time)
        return false;
    return true;
}

Glib::RefPtr<Glib::Regex> CtActions::_create_re_pattern(Glib::ustring pattern)
{
    if (_s_options.accent_insensitive) {
        pattern = str::diacritical_to_ascii(pattern);
    }
    bool temp_reg_exp{false};
    if (not _s_options.reg_exp and 0 != *_s_options.pMultipleWordsSearchType) {
        const std::vector<Glib::ustring> splitted = str::split(pattern, " ", true/*compress*/);
        if (splitted.size() > 1u) {
            temp_reg_exp = true;
            pattern.clear();
            if (1 == *_s_options.pMultipleWordsSearchType) {
                // 1 = disregard order = AND -> (?=.*Word1)(?=.*Word2).*
                for (const Glib::ustring& element : splitted) {
                    pattern += "(?=.*" + Glib::Regex::escape_string(element) + ")";
                }
                pattern += ".*";
            }
            else {
                // 2 = match any = OR -> .*(Word1|Word2).*
                pattern += ".*(";
                bool first_loop{true};
                for (const Glib::ustring& element : splitted) {
                    if (first_loop) { first_loop = false; }
                    else { pattern += "|"; }
                    pattern += Glib::Regex::escape_string(element);
                }
                pattern += ").*";
            }
            spdlog::debug("auto reg_exp {}", pattern.c_str());
        }
    }
    if (not _s_options.reg_exp and not temp_reg_exp) { // NOT REGULAR EXPRESSION
        pattern = Glib::Regex::escape_string(pattern);     // backslashes all non alphanum chars => to not spoil re
        if (_s_options.whole_word)      // WHOLE WORD
            pattern = "\\b" + pattern + "\\b";
        else if (_s_options.start_word) // START WORD
            pattern = "\\b" + pattern;
    }
    try {
#if GTKMM_MAJOR_VERSION < 4
        if (_s_options.match_case)
            return Glib::Regex::create(Glib::ustring{"(?m)"} + pattern);
        else
            return Glib::Regex::create(Glib::ustring{"(?mi)"} + pattern);
#else
        if (_s_options.match_case)
            return Glib::Regex::create(pattern, Glib::Regex::CompileFlags::MULTILINE);
        else
            return Glib::Regex::create(pattern, Glib::Regex::CompileFlags::MULTILINE | Glib::Regex::CompileFlags::CASELESS);
#endif
    }
    catch (Glib::RegexError& e) {
        CtDialogs::error_dialog(str::xml_escape(e.what()), *_pCtMainWin);
        return Glib::RefPtr<Glib::Regex>();
    }
}

bool CtActions::_find_pattern(CtTreeIter tree_iter,
                              Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                              Glib::RefPtr<Glib::Regex> re_pattern,
                              Gtk::TextIter start_iter,
                              bool forward,
                              bool all_matches)
{
    // Gtk::TextBuffer uses symbols positions
    // Glib::Regex uses byte positions
    Glib::ustring text = text_buffer->get_text();
    if (_s_options.accent_insensitive) {
        text = str::diacritical_to_ascii(text);
    }

    const gint64 node_id = tree_iter.get_node_id();
    const int start_offset = start_iter.get_offset();
    const int num_objs_before_start = _get_num_objs_before_offset(text_buffer, start_offset);
    const int position_fw_start_or_bw_end = str::symb_pos_to_byte_pos(text, std::max(0, start_offset - num_objs_before_start));
    std::pair<int, int> match_offsets{-1, -1};
    if (forward) {
        Glib::MatchInfo match_info;
        (void)re_pattern->match(text, position_fw_start_or_bw_end, match_info);
        while (match_info.matches()) {
            std::pair<int,int> curr_pair;
            match_info.fetch_pos(0, curr_pair.first, curr_pair.second);
            if (curr_pair.first >= _s_state.latest_node_offset_match_end or
                node_id != _s_state.latest_node_offset_node_id)
            {
                match_offsets = curr_pair;
                _s_state.latest_node_offset_match_start = match_offsets.first;
                _s_state.latest_node_offset_match_end = match_offsets.second;
                break;
            }
            match_info.next();
        }
    }
    else {
        Glib::MatchInfo match_info;
        (void)re_pattern->match(text, position_fw_start_or_bw_end, 0/*start_position*/, match_info);
        std::deque<std::pair<int,int>> match_deque;
        while (match_info.matches()) {
            std::pair<int,int> curr_pair;
            match_info.fetch_pos(0, curr_pair.first, curr_pair.second);
            match_deque.push_front(curr_pair);
            match_info.next();
        }
        for (const auto& curr_pair : match_deque) {
            if (curr_pair.second <= _s_state.latest_node_offset_match_start or
                node_id != _s_state.latest_node_offset_node_id)
            {
                match_offsets = curr_pair;
                _s_state.latest_node_offset_match_start = match_offsets.first;
                _s_state.latest_node_offset_match_end = match_offsets.second;
                break;
            }
        }
    }
    _s_state.latest_node_offset_node_id = node_id;
    if (match_offsets.first != -1) {
        match_offsets.first = str::byte_pos_to_symb_pos(text, match_offsets.first);
        match_offsets.second = str::byte_pos_to_symb_pos(text, match_offsets.second);
    }
    CtAnchMatchList anchMatchList;
    int obj_search_start_offs = start_iter.get_offset();
    int obj_search_end_offs = match_offsets.first != -1 ? match_offsets.first : (forward ? text_buffer->end().get_offset() : 0);
    if (not forward) {
        std::swap(obj_search_start_offs, obj_search_end_offs);
    }
    if (tree_iter.get_node_is_rich_text() and
        _check_pattern_in_object_between(tree_iter,
                                         re_pattern,
                                         obj_search_start_offs,
                                         obj_search_end_offs,
                                         forward,
                                         all_matches,
                                         anchMatchList))
    {
        // find_iter_anchlist_idx is always 0 for all_matches, changes only in iterative find
        if (not all_matches) {
            if (0u == _s_state.find_iter_anchlist_size) {
                // first iteration in anch match list
                _s_state.find_iter_anchlist_idx = forward ? 0u : anchMatchList.size() - 1u;
            }
            else if (anchMatchList.size() != _s_state.find_iter_anchlist_size) {
                spdlog::debug("?? find_iter_anchlist_size {}->{}", _s_state.find_iter_anchlist_size, anchMatchList.size());
                _s_state.find_iter_anchlist_idx = forward ? 0u : anchMatchList.size() - 1u;
            }
            else if (_s_state.find_iter_anchlist_idx >= anchMatchList.size()) {
                spdlog::debug("?? after anchMatchList of {}", anchMatchList.size());
                _s_state.find_iter_anchlist_idx = forward ? 0u : anchMatchList.size() - 1u;
            }
            if (not forward and _s_state.find_back_exclude_obj_offs_zero) {
                anchMatchList.clear();
                _s_state.find_iter_anchlist_size = 0u;
                _s_state.find_back_exclude_obj_offs_zero = false;
                spdlog::debug("find_back_exclude_obj_offs_zero");
                return false;
            }
            _s_state.find_iter_anchlist_size = anchMatchList.size();
            spdlog::debug("anchMatchList {}->{} {}/{}",
                obj_search_start_offs, obj_search_end_offs,
                _s_state.find_iter_anchlist_idx, _s_state.find_iter_anchlist_size);
        }
        match_offsets.first = anchMatchList[0]->start_offset;
        match_offsets.second = match_offsets.first + 1;
    }
    else {
        if (not all_matches) {
            if (0u != _s_state.find_iter_anchlist_size) {
                _s_state.find_iter_anchlist_size = 0u;
            }
        }
    }
    if (match_offsets.first == -1) return false;

    // match found!
    const int num_objs = _get_num_objs_before_offset(text_buffer, match_offsets.first);
    if (0u == anchMatchList.size()) {
        _s_state.latest_match_offsets.first = match_offsets.first + num_objs;
        _s_state.latest_match_offsets.second = match_offsets.second + num_objs;
    }
    else {
        // the match offset comes from the anchored widget
        _s_state.latest_match_offsets.first = match_offsets.first;
        _s_state.latest_match_offsets.second = match_offsets.second;
        _s_state.latest_node_offset_match_start = match_offsets.first - num_objs;
        _s_state.latest_node_offset_match_end = match_offsets.second - num_objs;
    }
    auto f_match_replace_link = [this, &tree_iter, &re_pattern](Glib::RefPtr<Gtk::TextBuffer> pTextBuffer,
                                                                const int textIterOffset,
                                                                const int startOffset,
                                                                int& endOffset)->bool{
        if (tree_iter.get_node_read_only()) return false;
        Gtk::TextIter textIter = pTextBuffer->get_iter_at_offset(textIterOffset);
        if (not textIter) {
            spdlog::warn("!! f_match_replace_link unexp no TextIter offset {}", textIterOffset);
            return false;
        }
        Glib::ustring tag_property = CtMiscUtil::link_check_around_cursor(pTextBuffer, textIter);
        if (tag_property.empty()) {
            spdlog::warn("!! f_match_replace_link unexp no link_check_around_cursor offset {}", textIterOffset);
            return false;
        }
        CtLinkEntry link_entry = CtMiscUtil::get_link_entry_from_property(tag_property);
        if (CtLinkType::None == link_entry.type) {
            spdlog::warn("!! f_match_replace_link unexp CtLinkType::None tag_property '{}'", tag_property.c_str());
            return false;
        }
        Glib::ustring text_searchable = link_entry.get_target_searchable();
        const Glib::ustring pre_text = text_searchable.substr(0, startOffset);
        const Glib::ustring origin_text = text_searchable.substr(startOffset, endOffset - startOffset);
        const Glib::ustring post_text = text_searchable.substr(endOffset);
        Glib::ustring replacer_text = _s_options.str_replace; /* use Glib::ustring to count symbols */
        // use re_pattern->replace for the cases with \n, maybe it even helps with groups
        if (_s_options.reg_exp) {
            replacer_text = re_pattern->replace(origin_text, 0, replacer_text, static_cast<Glib::RegexMatchFlags>(0));
        }
        const Glib::ustring out_text_searchable = pre_text + replacer_text + post_text;
        link_entry.set_target_searchable(out_text_searchable);
        const Glib::ustring property_value = CtMiscUtil::get_link_property_from_entry(link_entry);
        Gtk::TextIter link_start, link_end; // selected by link_check_around_cursor
        pTextBuffer->get_selection_bounds(link_start, link_end);
        _pCtMainWin->get_ct_actions()->apply_tag(CtConst::TAG_LINK, property_value, link_start, link_end, pTextBuffer);
        endOffset = startOffset + replacer_text.size();
        _s_state.replace_subsequent = true;
        tree_iter.pending_edit_db_node_buff();
        return true;
    };
    auto f_match_replace_image_png = [this, &tree_iter, &re_pattern](CtImagePng* pImagePng,
                                                                     const int startOffset,
                                                                     int& endOffset)->bool{
        if (tree_iter.get_node_read_only()) return false;
        CtLinkEntry link_entry = CtMiscUtil::get_link_entry_from_property(pImagePng->get_link());
        Glib::ustring text_searchable = link_entry.get_target_searchable();
        const Glib::ustring pre_text = text_searchable.substr(0, startOffset);
        const Glib::ustring origin_text = text_searchable.substr(startOffset, endOffset - startOffset);
        const Glib::ustring post_text = text_searchable.substr(endOffset);
        Glib::ustring replacer_text = _s_options.str_replace; /* use Glib::ustring to count symbols */
        // use re_pattern->replace for the cases with \n, maybe it even helps with groups
        if (_s_options.reg_exp) {
            replacer_text = re_pattern->replace(origin_text, 0, replacer_text, static_cast<Glib::RegexMatchFlags>(0));
        }
        const Glib::ustring out_text_searchable = pre_text + replacer_text + post_text;
        link_entry.set_target_searchable(out_text_searchable);
        pImagePng->set_link(CtMiscUtil::get_link_property_from_entry(link_entry));
        endOffset = startOffset + replacer_text.size();
        _s_state.replace_subsequent = true;
        tree_iter.pending_edit_db_node_buff();
        return true;
    };
    auto f_match_replace_light_table = [this, &tree_iter, &re_pattern](CtTableLight* pTableLight,
                                                                       const int cellIdx,
                                                                       const int startOffset,
                                                                       int& endOffset)->bool{
        if (tree_iter.get_node_read_only()) return false;
        const std::pair<size_t, size_t> rowIdxColIdx = pTableLight->get_row_idx_col_idx(cellIdx);
        const Glib::ustring in_cell_text = pTableLight->get_cell_text(rowIdxColIdx.first, rowIdxColIdx.second);
        const Glib::ustring pre_text = in_cell_text.substr(0, startOffset);
        const Glib::ustring origin_text = in_cell_text.substr(startOffset, endOffset - startOffset);
        const Glib::ustring post_text = in_cell_text.substr(endOffset);
        Glib::ustring replacer_text = _s_options.str_replace; /* use Glib::ustring to count symbols */
        // use re_pattern->replace for the cases with \n, maybe it even helps with groups
        if (_s_options.reg_exp) {
            replacer_text = re_pattern->replace(origin_text, 0, replacer_text, static_cast<Glib::RegexMatchFlags>(0));
        }
        const Glib::ustring out_cell_text = pre_text + replacer_text + post_text;
        pTableLight->set_cell_text(rowIdxColIdx.first, rowIdxColIdx.second, out_cell_text);
        endOffset = startOffset + replacer_text.size();
        _s_state.replace_subsequent = true;
        tree_iter.pending_edit_db_node_buff();
        return true;
    };
    auto f_match_replace_text_buffer = [this, &tree_iter, &re_pattern](Glib::RefPtr<Gtk::TextBuffer> pTextBuffer,
                                                                       const int startOffset,
                                                                       int& endOffset)->bool{
        if (tree_iter.get_node_read_only()) return false;
        Gtk::TextIter sel_start = pTextBuffer->get_iter_at_offset(startOffset);
        Gtk::TextIter sel_end = pTextBuffer->get_iter_at_offset(endOffset);
        Glib::ustring origin_text = sel_start.get_text(sel_end);
        Glib::ustring replacer_text = _s_options.str_replace; /* use Glib::ustring to count symbols */
        // use re_pattern->replace for the cases with \n, maybe it even helps with groups
        if (_s_options.reg_exp) {
            replacer_text = re_pattern->replace(origin_text, 0, replacer_text, static_cast<Glib::RegexMatchFlags>(0));
        }
        // Collect unique CherryTree formatting tags from the matched range before erasing
        auto f_is_ct_tag = [](const Glib::ustring& name)->bool{
            return str::startswith(name, CtConst::TAG_WEIGHT_PREFIX)
                or str::startswith(name, CtConst::TAG_FOREGROUND_PREFIX)
                or str::startswith(name, CtConst::TAG_BACKGROUND_PREFIX)
                or str::startswith(name, CtConst::TAG_STYLE_PREFIX)
                or str::startswith(name, CtConst::TAG_UNDERLINE_PREFIX)
                or str::startswith(name, CtConst::TAG_STRIKETHROUGH_PREFIX)
                or str::startswith(name, CtConst::TAG_INDENT_PREFIX)
                or str::startswith(name, CtConst::TAG_SCALE_PREFIX)
                or str::startswith(name, CtConst::TAG_INVISIBLE_PREFIX)
                or str::startswith(name, CtConst::TAG_JUSTIFICATION_PREFIX)
                or str::startswith(name, CtConst::TAG_LINK_PREFIX)
                or str::startswith(name, CtConst::TAG_FAMILY_PREFIX);
        };
        std::vector<Glib::RefPtr<Gtk::TextTag>> range_tags;
        {
            Gtk::TextIter it = pTextBuffer->get_iter_at_offset(startOffset);
            const Gtk::TextIter end_it = pTextBuffer->get_iter_at_offset(endOffset);
            while (it.compare(end_it) < 0) {
                for (const auto& tag : it.get_tags()) {
                    if (not f_is_ct_tag(tag->property_name())) continue;
                    bool already_present{false};
                    for (const auto& existing : range_tags) {
                        if (existing.get() == tag.get()) { already_present = true; break; }
                    }
                    if (not already_present) range_tags.push_back(tag);
                }
                if (not it.forward_char()) break;
            }
        }
        pTextBuffer->erase(sel_start, sel_end);
        pTextBuffer->insert(pTextBuffer->get_iter_at_offset(startOffset), replacer_text);
        // Re-apply preserved tags to the replacement text
        if (not range_tags.empty() and replacer_text.size() > 0u) {
            Gtk::TextIter new_start = pTextBuffer->get_iter_at_offset(startOffset);
            Gtk::TextIter new_end = pTextBuffer->get_iter_at_offset(startOffset + (int)replacer_text.size());
            for (const auto& tag : range_tags) {
                pTextBuffer->apply_tag(tag, new_start, new_end);
            }
        }
        endOffset = startOffset + replacer_text.size();
        _s_state.replace_subsequent = true;
        tree_iter.pending_edit_db_node_buff();
        return true;
    };
    auto f_match_replace_rich_table = [this, &tree_iter, &f_match_replace_link, &f_match_replace_text_buffer](CtTableRich* pTable,
                                                                                                              CtAnchMatch& anchMatch)->bool{
        const std::pair<size_t, size_t> rowIdxColIdx = pTable->get_row_idx_col_idx(anchMatch.anch_cell_idx);
        Glib::RefPtr<Gtk::TextBuffer> pCellBuffer = pTable->get_buffer(rowIdxColIdx.first, rowIdxColIdx.second);
        _rich_cell_replace_begin(tree_iter, pTable, rowIdxColIdx.first, rowIdxColIdx.second);
        if (anchMatch.link_offs_start >= 0) {
            return f_match_replace_link(pCellBuffer, anchMatch.anch_offs_start, anchMatch.link_offs_start, anchMatch.link_offs_end);
        }
        return f_match_replace_text_buffer(pCellBuffer, anchMatch.anch_offs_start, anchMatch.anch_offs_end);
    };
    if (all_matches) {
        const gint64 node_id = tree_iter.get_node_id();
        const Glib::ustring node_name = tree_iter.get_node_name();
        const std::string node_hier_name = CtMiscUtil::get_node_hierarchical_name(tree_iter, "  /  ", false/*for_filename*/, true/*root_to_leaf*/);
        const Glib::ustring esc_node_hier_name = str::xml_escape(node_hier_name);
        const Glib::ustring text_tags = tree_iter.get_node_tags();
        const Glib::ustring node_name_w_tags = text_tags.empty() ? node_name : node_name + "\n [" +  _("Tags") + _(": ") + text_tags + "]";
        if (0u == anchMatchList.size()) {
            const int line_num = text_buffer->get_iter_at_offset(_s_state.latest_match_offsets.first).get_line()/*0-based indexing*/ + 1;
            const Glib::ustring line_content = CtTextIterUtil::get_line_content(text_buffer, _s_state.latest_match_offsets.second);
            if (_s_state.replace_active) {
                if (not f_match_replace_text_buffer(text_buffer,
                                                    _s_state.latest_match_offsets.first,
                                                    _s_state.latest_match_offsets.second))
                {
                    return false;
                }
            }
            (void)_s_state.match_store->add_row(node_id,
                                                node_name_w_tags,
                                                esc_node_hier_name,
                                                _s_state.latest_match_offsets.first,
                                                _s_state.latest_match_offsets.second,
                                                line_num,
                                                line_content,
                                                CtAnchWidgType::None, 0, 0, 0);
        }
        else {
            int last_obj_offs{0};
            size_t last_cell_idx{0u};
            int accumulated_delta_offs{0};
            int last_link_offs{-1};
            int accumulated_delta_link{0};
            for (std::shared_ptr<CtAnchMatch>& pAnchMatch : anchMatchList) {
                _s_state.latest_match_offsets.first = pAnchMatch->start_offset;
                _s_state.latest_match_offsets.second = _s_state.latest_match_offsets.first + 1;
                const int line_num = text_buffer->get_iter_at_offset(_s_state.latest_match_offsets.first).get_line()/*0-based indexing*/ + 1;
                if ( _s_state.replace_active and
                     ( CtAnchWidgType::CodeBox == pAnchMatch->anch_type or
                       CtAnchWidgType::TableHeavy == pAnchMatch->anch_type or
                       CtAnchWidgType::TableLight == pAnchMatch->anch_type or
                       CtAnchWidgType::TableRich == pAnchMatch->anch_type or
                       CtAnchWidgType::ImagePng == pAnchMatch->anch_type or
                       CtAnchWidgType::Link == pAnchMatch->anch_type ) )
                {
                    if ( last_obj_offs == pAnchMatch->start_offset and
                         last_cell_idx == pAnchMatch->anch_cell_idx )
                    {
                        // we have a subsequent replace in the same cell, we need to apply the accumulated delta
                        pAnchMatch->anch_offs_start += accumulated_delta_offs;
                        pAnchMatch->anch_offs_end += accumulated_delta_offs;
                    }
                    else {
                        last_obj_offs = pAnchMatch->start_offset;
                        last_cell_idx = pAnchMatch->anch_cell_idx;
                        accumulated_delta_offs = 0;
                        last_link_offs = -1;
                    }
                    if (CtAnchWidgType::CodeBox == pAnchMatch->anch_type) {
                        if (auto pCodebox = dynamic_cast<CtCodebox*>(pAnchMatch->pAnchWidg)) {
                            const int prev_anch_offs_end = pAnchMatch->anch_offs_end;
                            if (not f_match_replace_text_buffer(pCodebox->get_text_view().get_buffer(),
                                                                pAnchMatch->anch_offs_start,
                                                                pAnchMatch->anch_offs_end))
                            {
                                return false;
                            }
                            accumulated_delta_offs += (pAnchMatch->anch_offs_end - prev_anch_offs_end);
                        }
                        else {
                            spdlog::warn("!! {} unexp no CtCodebox", __FUNCTION__);
                        }
                    }
                    else if (CtAnchWidgType::TableHeavy == pAnchMatch->anch_type) {
                        if (auto pTable = dynamic_cast<CtTableHeavy*>(pAnchMatch->pAnchWidg)) {
                            const std::pair<size_t, size_t> rowIdxColIdx = pTable->get_row_idx_col_idx(pAnchMatch->anch_cell_idx);
                            const int prev_anch_offs_end = pAnchMatch->anch_offs_end;
                            if (not f_match_replace_text_buffer(pTable->get_buffer(rowIdxColIdx.first, rowIdxColIdx.second),
                                                                pAnchMatch->anch_offs_start,
                                                                pAnchMatch->anch_offs_end))
                            {
                                return false;
                            }
                            accumulated_delta_offs += (pAnchMatch->anch_offs_end - prev_anch_offs_end);
                        }
                        else {
                            spdlog::warn("!! {} unexp no CtTableHeavy", __FUNCTION__);
                        }
                    }
                    else if (CtAnchWidgType::TableLight == pAnchMatch->anch_type) {
                        if (auto pTable = dynamic_cast<CtTableLight*>(pAnchMatch->pAnchWidg)) {
                            const int prev_anch_offs_end = pAnchMatch->anch_offs_end;
                            if (not f_match_replace_light_table(pTable,
                                                                pAnchMatch->anch_cell_idx,
                                                                pAnchMatch->anch_offs_start,
                                                                pAnchMatch->anch_offs_end))
                            {
                                return false;
                            }
                            accumulated_delta_offs += (pAnchMatch->anch_offs_end - prev_anch_offs_end);
                        }
                        else {
                            spdlog::warn("!! {} unexp no CtTableLight", __FUNCTION__);
                        }
                    }
                    else if (CtAnchWidgType::TableRich == pAnchMatch->anch_type) {
                        if (auto pTable = dynamic_cast<CtTableRich*>(pAnchMatch->pAnchWidg)) {
                            if (pAnchMatch->link_offs_start >= 0) {
                                if (last_link_offs != pAnchMatch->anch_offs_start) {
                                    last_link_offs = pAnchMatch->anch_offs_start;
                                    accumulated_delta_link = 0;
                                }
                                pAnchMatch->link_offs_start += accumulated_delta_link;
                                pAnchMatch->link_offs_end += accumulated_delta_link;
                            }
                            const int prev_link_offs_end = pAnchMatch->link_offs_end;
                            const int prev_anch_offs_end = pAnchMatch->anch_offs_end;
                            if (not f_match_replace_rich_table(pTable, *pAnchMatch)) {
                                return false;
                            }
                            accumulated_delta_link += (pAnchMatch->link_offs_end - prev_link_offs_end);
                            accumulated_delta_offs += (pAnchMatch->anch_offs_end - prev_anch_offs_end);
                        }
                        else {
                            spdlog::warn("!! {} unexp no CtTableRich", __FUNCTION__);
                        }
                    }
                    else if (CtAnchWidgType::ImagePng == pAnchMatch->anch_type) {
                        if (auto pImagePng = dynamic_cast<CtImagePng*>(pAnchMatch->pAnchWidg)) {
                            const int prev_anch_offs_end = pAnchMatch->anch_offs_end;
                            if (not f_match_replace_image_png(pImagePng,
                                                              pAnchMatch->anch_offs_start,
                                                              pAnchMatch->anch_offs_end))
                            {
                                return false;
                            }
                            accumulated_delta_offs += (pAnchMatch->anch_offs_end - prev_anch_offs_end);
                        }
                        else {
                            spdlog::warn("!! {} unexp no CtImagePng", __FUNCTION__);
                        }
                    }
                    else if (CtAnchWidgType::Link == pAnchMatch->anch_type) {
                        // we cannot rely on pAnchMatch->pAnchWidg as that is immediately freed
                        const int prev_anch_offs_end = pAnchMatch->anch_offs_end;
                        if (not f_match_replace_link(text_buffer,
                                                     pAnchMatch->start_offset,
                                                     pAnchMatch->anch_offs_start,
                                                     pAnchMatch->anch_offs_end))
                        {
                            return false;
                        }
                        accumulated_delta_offs += (pAnchMatch->anch_offs_end - prev_anch_offs_end);
                    }
                }
                const Glib::ustring line_content = pAnchMatch->line_content.size() <= CtTextIterUtil::LINE_CONTENT_LIMIT ?
                    pAnchMatch->line_content : pAnchMatch->line_content.substr(0u, CtTextIterUtil::LINE_CONTENT_LIMIT) + "...";
                (void)_s_state.match_store->add_row(node_id,
                                                    node_name_w_tags,
                                                    esc_node_hier_name,
                                                    _s_state.latest_match_offsets.first,
                                                    _s_state.latest_match_offsets.second,
                                                    line_num,
                                                    line_content,
                                                    pAnchMatch->anch_type,
                                                    pAnchMatch->anch_cell_idx,
                                                    pAnchMatch->anch_offs_start,
                                                    pAnchMatch->anch_offs_end);
            }
            if (_s_state.replace_active) _rich_cell_replace_end(tree_iter);
        }
    }
    else {
        CtTreeIter curr_tree_iter = _pCtMainWin->curr_tree_iter();
        if (not curr_tree_iter or curr_tree_iter.get_node_id() != tree_iter.get_node_id()) {
            _pCtMainWin->get_tree_view().set_cursor_safe(tree_iter);
        }
        CtTextView& ct_text_view = _pCtMainWin->get_text_view();
        ct_text_view.set_selection_at_offset_n_delta(_s_state.latest_match_offsets.first, match_offsets.second - match_offsets.first);
        if (anchMatchList.size() > 0u) {
            auto& pAnchMatch = anchMatchList[_s_state.find_iter_anchlist_idx];
            if (pAnchMatch->anch_type != CtAnchWidgType::ImagePng) {
                ct_text_view.mm().scroll_to(text_buffer->get_insert(), CtTextView::TEXT_SCROLL_MARGIN);
            }
        }
        else {
            ct_text_view.mm().scroll_to(text_buffer->get_insert(), CtTextView::TEXT_SCROLL_MARGIN);
        }
        if (anchMatchList.size() > 0u) {
            auto& pAnchMatch = anchMatchList[_s_state.find_iter_anchlist_idx];
            if (_s_state.replace_active) {
                if (CtAnchWidgType::CodeBox == pAnchMatch->anch_type) {
                    if (CtCodebox* pCodebox = dynamic_cast<CtCodebox*>(pAnchMatch->pAnchWidg)) {
                        if (not f_match_replace_text_buffer(pCodebox->get_text_view().get_buffer(),
                                                            pAnchMatch->anch_offs_start,
                                                            pAnchMatch->anch_offs_end))
                        {
                            return false;
                        }
                    }
                    else {
                        spdlog::warn("!! {} unexp no CtCodebox", __FUNCTION__);
                    }
                }
                else if (CtAnchWidgType::TableHeavy == pAnchMatch->anch_type) {
                    if (auto pTable = dynamic_cast<CtTableHeavy*>(pAnchMatch->pAnchWidg)) {
                        const std::pair<size_t, size_t> rowIdxColIdx = pTable->get_row_idx_col_idx(pAnchMatch->anch_cell_idx);
                        if (not f_match_replace_text_buffer(pTable->get_buffer(rowIdxColIdx.first, rowIdxColIdx.second),
                                                            pAnchMatch->anch_offs_start,
                                                            pAnchMatch->anch_offs_end))
                        {
                            return false;
                        }
                    }
                    else {
                        spdlog::warn("!! {} unexp no CtTableHeavy", __FUNCTION__);
                    }
                }
                else if (CtAnchWidgType::TableLight == pAnchMatch->anch_type) {
                    if (auto pTable = dynamic_cast<CtTableLight*>(pAnchMatch->pAnchWidg)) {
                        if (not f_match_replace_light_table(pTable,
                                                            pAnchMatch->anch_cell_idx,
                                                            pAnchMatch->anch_offs_start,
                                                            pAnchMatch->anch_offs_end))
                        {
                            return false;
                        }
                    }
                    else {
                        spdlog::warn("!! {} unexp no CtTableLight", __FUNCTION__);
                    }
                }
                else if (CtAnchWidgType::TableRich == pAnchMatch->anch_type) {
                    if (auto pTable = dynamic_cast<CtTableRich*>(pAnchMatch->pAnchWidg)) {
                        if (not f_match_replace_rich_table(pTable, *pAnchMatch)) {
                            return false;
                        }
                        _rich_cell_replace_end(tree_iter);
                    }
                    else {
                        spdlog::warn("!! {} unexp no CtTableRich", __FUNCTION__);
                    }
                }
                else if (CtAnchWidgType::ImagePng == pAnchMatch->anch_type) {
                    if (auto pImagePng = dynamic_cast<CtImagePng*>(pAnchMatch->pAnchWidg)) {
                        if (not f_match_replace_image_png(pImagePng,
                                                          pAnchMatch->anch_offs_start,
                                                          pAnchMatch->anch_offs_end))
                        {
                            return false;
                        }
                    }
                    else {
                        spdlog::warn("!! {} unexp no CtImagePng", __FUNCTION__);
                    }
                }
                else if (CtAnchWidgType::Link == pAnchMatch->anch_type) {
                    // we cannot rely on pAnchMatch->pAnchWidg as that is immediately freed
                    if (not f_match_replace_link(text_buffer,
                                                 pAnchMatch->start_offset,
                                                 pAnchMatch->anch_offs_start,
                                                 pAnchMatch->anch_offs_end))
                    {
                        return false;
                    }
                }
            }
            CtActions::find_match_in_obj_focus(_s_state.latest_match_offsets.first,
                                               text_buffer,
                                               _pCtMainWin,
                                               tree_iter,
                                               pAnchMatch->anch_type,
                                               pAnchMatch->anch_cell_idx,
                                               pAnchMatch->anch_offs_start,
                                               pAnchMatch->anch_offs_end);
        }
        else if (_s_state.replace_active) {
            if (not f_match_replace_text_buffer(text_buffer,
                                                _s_state.latest_match_offsets.first,
                                                _s_state.latest_match_offsets.second))
            {
                return false;
            }
            ct_text_view.set_selection_at_offset_n_delta(_s_state.latest_match_offsets.first,
                _s_state.latest_match_offsets.second - _s_state.latest_match_offsets.first);
        }
    }
    return true;
}

/*static*/void CtActions::find_match_in_obj_focus(const int obj_offset,
                                                  Glib::RefPtr<Gtk::TextBuffer> pTextBuffer,
                                                  CtMainWin* pCtMainWin,
                                                  const CtTreeIter& tree_iter,
                                                  const CtAnchWidgType anch_type,
                                                  const size_t anch_cell_idx,
                                                  const int anch_offs_start,
                                                  const int anch_offs_end,
                                                  const int anch_cell_img_offs/*= -1*/)
{
    //spdlog::debug("{} obj={} cell={} {}->{}", __FUNCTION__, obj_offset, anch_cell_idx, anch_offs_start, anch_offs_end);
    s_followMatchConnection.disconnect();
    for (const CtNodeImage& image : tree_iter.get_images_png()) {
        image.pImagePng->clear_ocr_highlight();
    }
    Gtk::TextIter anchor_iter = pTextBuffer->get_iter_at_offset(obj_offset);
    if (CtAnchWidgType::Link == anch_type) {
        std::optional<Glib::ustring> tag_name = CtTextIterUtil::iter_get_tag_startingwith(anchor_iter, CtConst::TAG_LINK_PREFIX);
        if (tag_name.has_value()) {
            Glib::RefPtr<Gtk::TextTag> pTextTag = pCtMainWin->get_text_tag_table()->lookup(tag_name.value());
            Gtk::TextIter textIterEndTmp{anchor_iter};
            (void)textIterEndTmp.forward_to_tag_toggle(pTextTag);
            Gtk::TextIter textIterStartTmp{anchor_iter};
            (void)textIterStartTmp.backward_to_tag_toggle(pTextTag);
            const int start_offset = textIterStartTmp.get_offset();
            const int end_offset = textIterEndTmp.get_offset();
            pCtMainWin->get_text_view().set_selection_at_offset_n_delta(start_offset, end_offset - start_offset, pTextBuffer);
        }
        else {
            spdlog::debug("? {} !tag_name", __FUNCTION__);
        }
        return;
    }
    Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor = anchor_iter.get_child_anchor();
    if (pChildAnchor) {
        CtAnchoredWidget* pCtAnchoredWidget = tree_iter.get_anchored_widget(pChildAnchor);
        if (pCtAnchoredWidget) {
            switch (anch_type) {
                case CtAnchWidgType::CodeBox: {
                    if (auto pCodebox = dynamic_cast<CtCodebox*>(pCtAnchoredWidget)) {
                        pCodebox->get_text_view().set_selection_at_offset_n_delta(anch_offs_start,
                            anch_offs_end - anch_offs_start);
                    }
                    else {
                        spdlog::debug("? {} !pCodebox", __FUNCTION__);
                    }
                } break;
                case CtAnchWidgType::TableHeavy: [[fallthrough]];
                case CtAnchWidgType::TableLight: [[fallthrough]];
                case CtAnchWidgType::TableRich: {
                    if (auto pTable = dynamic_cast<CtTableCommon*>(pCtAnchoredWidget)) {
                        const size_t num_columns = pTable->get_num_columns();
                        const size_t rowIdx = anch_cell_idx / num_columns;
                        const size_t colIdx = anch_cell_idx % num_columns;
                        pTable->set_current_row_column(rowIdx, colIdx);
                        pTable->grab_focus();
                        pTable->set_selection_at_offset_n_delta(anch_offs_start,
                            anch_offs_end - anch_offs_start);
                        s_follow_match_in_table(pCtMainWin, tree_iter.get_node_id(), obj_offset,
                            [rowIdx, colIdx, anch_offs_start](const CtTreeIter&, CtTableCommon* pCurrTable) {
                                return pCurrTable->get_cell_text_y(rowIdx, colIdx, anch_offs_start);
                            }, false/*evenIfVisible*/);
                    }
                    else {
                        spdlog::debug("? {} !pTable", __FUNCTION__);
                    }
                } break;
                case CtAnchWidgType::ImagePng: {
                    if (auto pImagePng = dynamic_cast<CtImagePng*>(pCtAnchoredWidget)) {
                        pImagePng->highlight_ocr_match(anch_offs_start, anch_offs_end);
                        s_scroll_to_image_match(pCtMainWin, pImagePng);
                    }
                    else if (auto pTable = dynamic_cast<CtTableRich*>(pCtAnchoredWidget)) {
                        for (const CtNodeImage& image : tree_iter.get_images_png()) {
                            if (image.pTable != pTable or image.cellIdx != anch_cell_idx or
                                s_get_image_offset(image, pTextBuffer) != anch_cell_img_offs) continue;
                            pTable->set_current_row_column(anch_cell_idx / pTable->get_num_columns(), anch_cell_idx % pTable->get_num_columns());
                            pTable->grab_focus();
                            pTable->set_selection_at_offset_n_delta(anch_cell_img_offs, 0);
                            image.pImagePng->highlight_ocr_match(anch_offs_start, anch_offs_end);
                            s_follow_match_in_table(pCtMainWin, tree_iter.get_node_id(), obj_offset,
                                [anch_cell_idx, anch_cell_img_offs](const CtTreeIter& currIter, CtTableCommon* pCurrTable)->std::optional<int> {
                                    for (const CtNodeImage& shown : currIter.get_images_png()) {
                                        if (shown.pTable != pCurrTable or shown.cellIdx != anch_cell_idx or
                                            s_get_image_offset(shown, Glib::RefPtr<Gtk::TextBuffer>{}) != anch_cell_img_offs) continue;
                                        const int highlightY = shown.pImagePng->get_highlight_display_y();
                                        int x{0}, y{0};
                                        if (highlightY < 0 or not shown.pImagePng->translate_coordinates(*pCurrTable, 0, highlightY, x, y)) return std::nullopt;
                                        return y;
                                    }
                                    return std::nullopt;
                                }, true/*evenIfVisible*/);
                            break;
                        }
                    }
                } break;
                default: break;
            }
        }
        else {
            spdlog::debug("? {} !pCtAnchoredWidget", __FUNCTION__);
        }
    }
    else {
        spdlog::debug("? {} !pChildAnchor", __FUNCTION__);
    }
}

bool CtActions::_check_pattern_in_object(Glib::RefPtr<Glib::Regex> re_pattern,
                                         CtAnchoredWidget* pAnchWidg,
                                         CtAnchMatchList& anchMatchList)
{
    bool retVal{false};
    const CtAnchWidgType anchWidgType = pAnchWidg->get_type();
    switch (anchWidgType) {
        case CtAnchWidgType::ImageEmbFile: {
            if (CtImageEmbFile* pImageEmbFile = dynamic_cast<CtImageEmbFile*>(pAnchWidg)) {
                Glib::ustring text = pImageEmbFile->get_file_name().string();
                if (_s_options.accent_insensitive) {
                    text = str::diacritical_to_ascii(text);
                }
                if (re_pattern->match(text)) {
                    auto pAnchMatch = std::make_shared<CtAnchMatch>();
                    pAnchMatch->start_offset = pAnchWidg->getOffset();
                    pAnchMatch->line_content = text;
                    pAnchMatch->anch_type = anchWidgType;
                    pAnchMatch->pAnchWidg = pAnchWidg;
                    anchMatchList.push_back(pAnchMatch);
                    retVal = true;
                }
            }
            else {
                spdlog::warn("!! unexp no CtImageEmbFile");
            }
        } break;
        case CtAnchWidgType::ImageAnchor: {
            if (CtImageAnchor* pImageAnchor = dynamic_cast<CtImageAnchor*>(pAnchWidg)) {
                Glib::ustring text = pImageAnchor->get_anchor_name();
                if (_s_options.accent_insensitive) {
                    text = str::diacritical_to_ascii(text);
                }
                if (re_pattern->match(text)) {
                    auto pAnchMatch = std::make_shared<CtAnchMatch>();
                    pAnchMatch->start_offset = pAnchWidg->getOffset();
                    pAnchMatch->line_content = text;
                    pAnchMatch->anch_type = anchWidgType;
                    pAnchMatch->pAnchWidg = pAnchWidg;
                    anchMatchList.push_back(pAnchMatch);
                    retVal = true;
                }
            }
            else {
                spdlog::warn("!! unexp no CtImageAnchor");
            }
        } break;
        case CtAnchWidgType::ImagePng: {
            if (_s_state.replace_active and not _s_options.replace_in_link_targets) break;
            if (CtImagePng* pCtImagePng = dynamic_cast<CtImagePng*>(pAnchWidg)) {
                CtLinkEntry link_entry = CtMiscUtil::get_link_entry_from_property(pCtImagePng->get_link());
                if (CtLinkType::None != link_entry.type) {
                    Glib::ustring text = link_entry.get_target_searchable();
                    if (_s_options.accent_insensitive) {
                        text = str::diacritical_to_ascii(text);
                    }
                    Glib::MatchInfo match_info;
                    if (re_pattern->match(text, match_info)) {
                        CtAnchMatchList localAnchMatchList;
                        while (match_info.matches()) {
                            int match_start_offset, match_end_offset;
                            match_info.fetch_pos(0, match_start_offset, match_end_offset);
                            match_start_offset = str::byte_pos_to_symb_pos(text, match_start_offset);
                            match_end_offset = str::byte_pos_to_symb_pos(text, match_end_offset);
                            auto pAnchMatch = std::make_shared<CtAnchMatch>();
                            pAnchMatch->start_offset = pAnchWidg->getOffset();
                            pAnchMatch->line_content = text;
                            pAnchMatch->anch_type = anchWidgType;
                            pAnchMatch->anch_offs_start = match_start_offset;
                            pAnchMatch->anch_offs_end = match_end_offset;
                            pAnchMatch->pAnchWidg = pAnchWidg;
                            localAnchMatchList.push_back(pAnchMatch);
                            match_info.next();
                        }
                        for (auto& pAnchMatch : localAnchMatchList) {
                            anchMatchList.push_back(pAnchMatch);
                        }
                        retVal = true;
                    }
                }
            }
            else {
                spdlog::warn("!! unexp no CtImagePng");
            }
        } break;
        case CtAnchWidgType::Link: {
            if (_s_state.replace_active and not _s_options.replace_in_link_targets) break;
            if (CtAnchWidgLink* pAnchWidgLink = dynamic_cast<CtAnchWidgLink*>(pAnchWidg)) {
                Glib::ustring text = pAnchWidgLink->get_target_searchable();
                if (_s_options.accent_insensitive) {
                    text = str::diacritical_to_ascii(text);
                }
                Glib::MatchInfo match_info;
                if (re_pattern->match(text, match_info)) {
                    CtAnchMatchList localAnchMatchList;
                    while (match_info.matches()) {
                        int match_start_offset, match_end_offset;
                        match_info.fetch_pos(0, match_start_offset, match_end_offset);
                        match_start_offset = str::byte_pos_to_symb_pos(text, match_start_offset);
                        match_end_offset = str::byte_pos_to_symb_pos(text, match_end_offset);
                        auto pAnchMatch = std::make_shared<CtAnchMatch>();
                        pAnchMatch->start_offset = pAnchWidg->getOffset();
                        pAnchMatch->line_content = text;
                        pAnchMatch->anch_type = anchWidgType;
                        pAnchMatch->anch_offs_start = match_start_offset;
                        pAnchMatch->anch_offs_end = match_end_offset;
                        //pAnchMatch->pAnchWidg = pAnchWidg; THIS TEMPORARY ANCHOR-LIKE WIDGET WILL BE FREED IMMEDIATELY!
                        localAnchMatchList.push_back(pAnchMatch);
                        match_info.next();
                    }
                    for (auto& pAnchMatch : localAnchMatchList) {
                        anchMatchList.push_back(pAnchMatch);
                    }
                    retVal = true;
                }
            }
            else {
                spdlog::warn("!! unexp no CtAnchWidgLink");
            }
        } break;
        case CtAnchWidgType::CodeBox: {
            if (CtCodebox* pCodebox = dynamic_cast<CtCodebox*>(pAnchWidg)) {
                Glib::ustring text = pCodebox->get_text_content();
                if (_s_options.accent_insensitive) {
                    text = str::diacritical_to_ascii(text);
                }
                Glib::MatchInfo match_info;
                if (re_pattern->match(text, match_info)) {
                    CtAnchMatchList localAnchMatchList;
                    while (match_info.matches()) {
                        int match_start_offset, match_end_offset;
                        match_info.fetch_pos(0, match_start_offset, match_end_offset);
                        match_start_offset = str::byte_pos_to_symb_pos(text, match_start_offset);
                        match_end_offset = str::byte_pos_to_symb_pos(text, match_end_offset);
                        auto pAnchMatch = std::make_shared<CtAnchMatch>();
                        pAnchMatch->start_offset = pAnchWidg->getOffset();
                        pAnchMatch->line_content = CtTextIterUtil::get_line_content(pCodebox->get_buffer(), match_end_offset);
                        pAnchMatch->anch_type = anchWidgType;
                        pAnchMatch->anch_offs_start = match_start_offset;
                        pAnchMatch->anch_offs_end = match_end_offset;
                        pAnchMatch->pAnchWidg = pAnchWidg;
                        localAnchMatchList.push_back(pAnchMatch);
                        match_info.next();
                    }
                    for (auto& pAnchMatch : localAnchMatchList) {
                        anchMatchList.push_back(pAnchMatch);
                    }
                    retVal = true;
                }
            }
            else {
                spdlog::warn("!! {} unexp no CtCodebox", __FUNCTION__);
            }
        } break;
        case CtAnchWidgType::TableHeavy:
        case CtAnchWidgType::TableLight:
        case CtAnchWidgType::TableRich: {
            if (auto pTable = dynamic_cast<CtTableCommon*>(pAnchWidg)) {
                std::vector<std::vector<Glib::ustring>> rows;
                pTable->write_strings_matrix(rows);
                auto pTableRich = dynamic_cast<CtTableRich*>(pAnchWidg);
                CtAnchMatchList localAnchMatchList;
                size_t rowIdx{0u};
                for (auto& row : rows) {
                    size_t colIdx{0u};
                    for (Glib::ustring& text : row) {
                        if (pTableRich and (not _s_state.replace_active or _s_options.replace_in_link_targets)) {
                            // the links before the text: replacing in a link does not move the text
                            _check_pattern_in_cell_links(re_pattern, pTableRich, rowIdx, colIdx, localAnchMatchList);
                        }
                        if (_s_options.accent_insensitive) {
                            text = str::diacritical_to_ascii(text);
                        }
                        Glib::MatchInfo match_info;
                        if (re_pattern->match(text, match_info)) {
                            while (match_info.matches()) {
                                int match_start_offset, match_end_offset;
                                match_info.fetch_pos(0, match_start_offset, match_end_offset);
                                match_start_offset = str::byte_pos_to_symb_pos(text, match_start_offset);
                                match_end_offset = str::byte_pos_to_symb_pos(text, match_end_offset);
                                auto pAnchMatch = std::make_shared<CtAnchMatch>();
                                pAnchMatch->start_offset = pAnchWidg->getOffset();
                                pAnchMatch->line_content = pTable->get_line_content(rowIdx, colIdx, match_end_offset);
                                pAnchMatch->anch_type = anchWidgType;
                                pAnchMatch->anch_offs_start = match_start_offset;
                                pAnchMatch->anch_offs_end = match_end_offset;
                                pAnchMatch->anch_cell_idx = pTable->get_num_columns()*rowIdx + colIdx;
                                pAnchMatch->pAnchWidg = pAnchWidg;
                                localAnchMatchList.push_back(pAnchMatch);
                                match_info.next();
                            }
                        }
                        ++colIdx;
                    }
                    ++rowIdx;
                }
                if (localAnchMatchList.size() > 0u) {
                    for (auto& pAnchMatch : localAnchMatchList) {
                        anchMatchList.push_back(pAnchMatch);
                    }
                    retVal = true;
                }
            }
            else {
                spdlog::warn("!! {} unexp no CtTableCommon", __FUNCTION__);
            }
        } break;
        default: break;
    }
    return retVal;
}

// Before a replace in a cell of a rich table. In the open node it is tracked as an edit of that cell, to have
// an undo step; the other nodes are read again when they are opened
void CtActions::_rich_cell_replace_begin(const CtTreeIter& tree_iter, CtTableRich* pTable, const size_t rowIdx, const size_t colIdx)
{
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (not pBridge or not pBridge->isActive() or tree_iter.get_node_read_only()) return;
    const CtTreeIter curr_tree_iter = _pCtMainWin->curr_tree_iter();
    if (not curr_tree_iter or curr_tree_iter.get_node_id() != tree_iter.get_node_id()) return;
    if (pBridge->isTrackingRichCell() and pBridge->getActiveRichCellPtr() != pTable->getRichCell(rowIdx, colIdx)) {
        pBridge->commitRichCellFormatChange("Replace");
    }
    pBridge->beginWidgetEdit(tree_iter.get_node_id(), pTable, (int)rowIdx, (int)colIdx);
}

// After the last replace in the cells of rich tables
void CtActions::_rich_cell_replace_end(const CtTreeIter& tree_iter)
{
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (not pBridge or not pBridge->isActive() or not pBridge->isTrackingRichCell()) return;
    pBridge->commitRichCellFormatChange("Replace");
    // go on with the cell where the cursor is, if any
    const Gtk::Widget* pFocus = _pCtMainWin->get_focus();
    for (CtAnchoredWidget* pWidget : tree_iter.get_anchored_widgets_fast()) {
        auto pTable = dynamic_cast<CtTableRich*>(pWidget);
        if (pTable and pFocus == &pTable->curr_cell_text_view().mm()) {
            pBridge->beginWidgetEdit(tree_iter.get_node_id(), pTable, (int)pTable->current_row(), (int)pTable->current_column());
            return;
        }
    }
    pBridge->endWidgetEdit();
}

// The targets of the links in a cell of a rich table
void CtActions::_check_pattern_in_cell_links(Glib::RefPtr<Glib::Regex> re_pattern,
                                             CtTableRich* pTable,
                                             const size_t rowIdx,
                                             const size_t colIdx,
                                             CtAnchMatchList& anchMatchList)
{
    Gtk::TextIter link_start = pTable->get_buffer(rowIdx, colIdx)->begin();
    while (not link_start.is_end()) {
        const std::optional<Glib::ustring> tag_name = CtTextIterUtil::iter_get_tag_startingwith(link_start, CtConst::TAG_LINK_PREFIX);
        if (not tag_name.has_value()) {
            if (not link_start.forward_char()) break;
            continue;
        }
        Gtk::TextIter link_end = link_start;
        (void)link_end.forward_to_tag_toggle(_pCtMainWin->get_text_tag_table()->lookup(tag_name.value()));
        const CtLinkEntry link_entry = CtMiscUtil::get_link_entry_from_property(tag_name.value().substr(CtConst::TAG_LINK_PREFIX.size()));
        if (CtLinkType::None != link_entry.type) {
            Glib::ustring text = link_entry.get_target_searchable();
            if (_s_options.accent_insensitive) {
                text = str::diacritical_to_ascii(text);
            }
            Glib::MatchInfo match_info;
            (void)re_pattern->match(text, match_info);
            while (match_info.matches()) {
                int match_start_offset, match_end_offset;
                match_info.fetch_pos(0, match_start_offset, match_end_offset);
                auto pAnchMatch = std::make_shared<CtAnchMatch>();
                pAnchMatch->start_offset = pTable->getOffset();
                pAnchMatch->line_content = text;
                pAnchMatch->anch_type = CtAnchWidgType::TableRich;
                pAnchMatch->anch_cell_idx = pTable->get_num_columns()*rowIdx + colIdx;
                pAnchMatch->anch_offs_start = link_start.get_offset();
                pAnchMatch->anch_offs_end = link_end.get_offset();
                pAnchMatch->pAnchWidg = pTable;
                pAnchMatch->link_offs_start = str::byte_pos_to_symb_pos(text, match_start_offset);
                pAnchMatch->link_offs_end = str::byte_pos_to_symb_pos(text, match_end_offset);
                anchMatchList.push_back(pAnchMatch);
                match_info.next();
            }
        }
        link_start = link_end;
    }
}

bool CtActions::_check_pattern_in_object_between(CtTreeIter tree_iter,
                                                 Glib::RefPtr<Glib::Regex> re_pattern,
                                                 int start_offset,
                                                 int end_offset,
                                                 const bool forward,
                                                 const bool all_matches,
                                                 CtAnchMatchList& anchMatchList)
{
    bool retVal{false};
    std::list<CtAnchoredWidget*> obj_vec = tree_iter.get_anchored_widgets(start_offset, end_offset, true/*also_links*/);
    if (not forward) {
        // get_anchored_widgets detects link spans by their START position (checked against end_offset),
        // but assigns the LAST char of the span as the CtAnchWidgLink offset.
        // For backward search this causes links whose span straddles end_offset to be included
        // with an offset > end_offset, making the backward iterator re-find the same link endlessly.
        // Remove and free those out-of-range link objects before reversing.
        for (auto it = obj_vec.begin(); it != obj_vec.end(); ) {
            if ((*it)->getOffset() > end_offset) {
                if (CtAnchWidgType::Link == (*it)->get_type()) {
                    delete *it;
                }
                it = obj_vec.erase(it);
            }
            else {
                ++it;
            }
        }
        std::reverse(obj_vec.begin(), obj_vec.end());
    }
    for (CtAnchoredWidget* pAnchWidg : obj_vec) {
        if (_check_pattern_in_object(re_pattern, pAnchWidg, anchMatchList)) {
            if (not retVal) {
                retVal = true;
            }
            if (not all_matches) {
                break;
            }
        }
    }
    // cleanup for get_anchored_widgets with also_links!
    for (CtAnchoredWidget* pAnchWidg : obj_vec) {
        if (CtAnchWidgType::Link == pAnchWidg->get_type()) {
            delete pAnchWidg;
        }
    }
    return retVal;
}

int CtActions::_get_num_objs_before_offset(Glib::RefPtr<Gtk::TextBuffer> text_buffer, int max_offset)
{
    int num_objs = 0;
    int local_limit_offset = max_offset;
    Gtk::TextIter curr_iter = text_buffer->get_iter_at_offset(0);
    int curr_offset = curr_iter.get_offset();
    while (curr_offset <= local_limit_offset) {
        auto anchor = curr_iter.get_child_anchor();
        if (anchor) {
            num_objs += 1;
            local_limit_offset += 1;
        }
        if (not curr_iter.forward_char())
            break;
        int next_offset = curr_iter.get_offset();
        if (next_offset == curr_offset)
            break;
        curr_offset = next_offset;
    }
    return num_objs;
}

void CtActions::_update_all_matches_progress()
{
    double frac = double(_s_state.processed_nodes)/double(_s_state.counted_nodes);
    _pCtMainWin->get_status_bar().progressBar.set_fraction(frac);
    if (_s_state.matches_num != _s_state.latest_matches) {
        _s_state.latest_matches = _s_state.matches_num;
        _pCtMainWin->get_status_bar().progressBar.set_text(std::to_string(_s_state.matches_num));
    }
#if GTKMM_MAJOR_VERSION < 4
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    while (gtk_events_pending()) gtk_main_iteration();
    #else
    while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
    #endif
#else
    // GTK4 event loop processing
    auto app_context = Glib::MainContext::get_default();
    while (app_context->pending()) app_context->iteration(false);
#endif
}

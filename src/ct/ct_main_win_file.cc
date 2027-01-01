/*
 * ct_main_win_file.cc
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
#include "ct_storage_control.h"
#include "ct_command_bridge.h"
#include "ct_storage_sqlite.h"
#include "ct_timeline_storage.h"
#include <glib/gstdio.h>
#include <set>
#include <tuple>

void CtMainWin::window_title_update(std::optional<bool> saveNeeded)
{
    Glib::ustring title;
    title.reserve(100);
    if (not saveNeeded.has_value()) {
        // Keep UI in sync with the real dirty state, do not infer it from title text.
        saveNeeded = get_file_save_needed();
    }
    if (saveNeeded.value()) {
        title += "*";
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    if (_pSaveToolButton) _pSaveToolButton->set_sensitive(true);
#endif
#if GTKMM_MAJOR_VERSION >= 4
    if (_pSaveMenuAction && _pSaveMenuAction->signal_set_sensitive) _pSaveMenuAction->signal_set_sensitive(true);
#else
    if (_pSaveMenuAction && _pSaveMenuAction->signal_set_sensitive) _pSaveMenuAction->signal_set_sensitive->emit(true);
#endif
    }
    else {
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    if (_pSaveToolButton) _pSaveToolButton->set_sensitive(false);
#endif
#if GTKMM_MAJOR_VERSION >= 4
    if (_pSaveMenuAction && _pSaveMenuAction->signal_set_sensitive) _pSaveMenuAction->signal_set_sensitive(false);
#else
    if (_pSaveMenuAction && _pSaveMenuAction->signal_set_sensitive) _pSaveMenuAction->signal_set_sensitive->emit(false);
#endif
    }
    if (not _uCtStorage->get_file_path().empty()) {
        title += _uCtStorage->get_file_name().string() + " - ";
        if (_pCtConfig->winTitleShowDocDir) {
            title += _uCtStorage->get_file_dir().string() + " - ";
        }
    }
    title += "CherryTree ";
    title += CtConst::CT_VERSION;
    if (not _pCtConfig->menubarVisible) {
        CtMenuAction* pAction = _uCtMenu->find_action("toggle_show_menubar");
        title += Glib::ustring{" - "} + _("Show Menubar:") + " " + (pAction ? pAction->get_shortcut(_pCtConfig) : std::string{"?"});
    }
#if GTKMM_MAJOR_VERSION < 4
    if (_pHeaderBar) {
        _pHeaderBar->set_title(title); // so it is shown on the taskbar button
        auto pCustomTitle = dynamic_cast<Gtk::Label*>(_pHeaderBar->get_custom_title());
        if (not pCustomTitle) {
            pCustomTitle = Gtk::manage(new Gtk::Label{});
            _pHeaderBar->set_custom_title(*pCustomTitle);
            pCustomTitle->property_ellipsize() = Pango::ELLIPSIZE_END;
            pCustomTitle->show();
        }
        pCustomTitle->set_markup(Glib::ustring{"<b><small>"}+title+"</small></b>");
        pCustomTitle->set_tooltip_text(title);
    }
    else {
        set_title(title);
    }
#else
    // GTK4: use window title and HeaderBar title widget
    set_title(title);
    if (_pHeaderBar) {
        Gtk::Widget* titleWidget = _pHeaderBar->get_title_widget();
        auto pTitleLabel = dynamic_cast<Gtk::Label*>(titleWidget);
        if (not pTitleLabel) {
            pTitleLabel = Gtk::make_managed<Gtk::Label>();
            _pHeaderBar->set_title_widget(*pTitleLabel);
            pTitleLabel->property_ellipsize() = Pango::EllipsizeMode::END;
        }
        pTitleLabel->set_markup(Glib::ustring{"<b><small>"}+title+"</small></b>");
        pTitleLabel->set_tooltip_text(title);
        pTitleLabel->show();
    }
#endif
}

void CtMainWin::update_window_save_not_needed()
{
    _forget_rescued();
    window_title_update(false/*save_needed*/);
    _fileSaveNeeded = false;
    // Also the pages that were changed while another one was shown
    _uCtTreestore->get_store()->foreach_iter([this](const Gtk::TreeModel::iterator& iter) {
        const CtTreeIter treeIter = _uCtTreestore->to_ct_tree_iter(iter);
        if (treeIter.get_node_buffer_already_loaded()) {
            treeIter.get_node_text_buffer()->set_modified(false);
            for (CtAnchoredWidget* pAnchoredWidget : treeIter.get_anchored_widgets_fast()) {
                pAnchoredWidget->set_modified_false();
            }
        }
        return false; /* continue */
    });
}

void CtMainWin::update_window_save_needed(const CtSaveNeededUpdType update_type,
                                          const bool new_machine_state,
                                          const CtTreeIter* give_tree_iter)
{
    CtTreeIter treeIter = (nullptr != give_tree_iter ? *give_tree_iter : curr_tree_iter());
    if (treeIter) {
        _nodesEditedSinceLastVisit.insert(treeIter.get_node_id());
    }
    if (treeIter.get_node_is_rich_text()) {
        const Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = treeIter.get_node_text_buffer();
        if (pTextBuffer) pTextBuffer->set_modified(true); // support possible change inside anchored widget which doesn't toggle modified flag
    }
    if (false == _fileSaveNeeded) {
        window_title_update(true/*save_needed*/);
        _fileSaveNeeded = true;
    }
    switch (update_type) {
        case CtSaveNeededUpdType::None:
            break;
        case CtSaveNeededUpdType::nbuf: {
            treeIter.pending_edit_db_node_buff();
            g_autoptr(GDateTime) pGDateTime = g_date_time_new_now_local();
            const gint64 curr_time = g_date_time_to_unix(pGDateTime);
            treeIter.set_node_modification_time(curr_time);
            const gint64 node_id_data_holder = treeIter.get_node_id_data_holder();
            if ( (0 == _latestStatusbarUpdateTime.count(node_id_data_holder)) or
                 (curr_time - _latestStatusbarUpdateTime.at(node_id_data_holder) > 60) )
            {
                _latestStatusbarUpdateTime[node_id_data_holder] = curr_time;
                update_selected_node_statusbar_info();
            }
        } break;
        case CtSaveNeededUpdType::npro: {
            treeIter.pending_edit_db_node_prop();
        } break;
        case CtSaveNeededUpdType::ndel: {
            const gint64 top_node_id = treeIter.get_node_id();
            std::vector<gint64> rm_node_ids = treeIter.get_children_node_ids();
            rm_node_ids.push_back(top_node_id);
            _uCtTreestore->pending_rm_db_nodes(rm_node_ids);
        } break;
        case CtSaveNeededUpdType::book: {
            _uCtTreestore->pending_edit_db_bookmarks();
        } break;
    }
    // Command pattern handles state tracking automatically
    (void)new_machine_state;
    (void)treeIter;
}

bool CtMainWin::get_file_save_needed()
{
    if (_fileSaveNeeded) return true;
    const CtTreeIter treeIter = curr_tree_iter();
    return treeIter and treeIter.get_node_buffer_already_loaded() and treeIter.get_node_text_buffer()->get_modified();
}

// An empty tree is a document, unless it is what a document that could not be opened has left
bool CtMainWin::has_document()
{
    return not _hasOpenFailed or _uCtTreestore->get_iter_first() or get_file_save_needed();
}

bool CtMainWin::file_open(const fs::path& filepath_given,
                          const std::string& node_to_focus,
                          const std::string& anchor_to_focus,
                          const Glib::ustring password/*= ""*/,
                          const bool is_reload/*= false*/)
{
    // the document is the real file, so that a save or a backup does not replace a link to it
    const fs::path filepath = fs::canonical(filepath_given);
    if (not fs::exists(filepath)) {
        g_autofree gchar* title = g_strdup_printf(_("The Path %s does Not Exist"), str::xml_escape(filepath.string()).c_str());
        CtDialogs::error_dialog(Glib::ustring{title}, *this);
        return false;
    }
    const CtDocType doc_type = fs::is_directory(filepath) ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(filepath);
    if (CtDocType::None == doc_type) {
        // not a cherrytree file but can try and insert plain text content into a new node
        if (file_insert_plain_text(filepath)) {
            return true;
        }
        CtDialogs::error_dialog(str::format(_("\"%s\" is Not a CherryTree File"), str::xml_escape(filepath.string())), *this);
        return false;
    }
    // check if there is a previous open file with unsaved changes; before a reload the user was asked already
    if (not file_save_ask_user(is_reload/*isDiscard*/)) {
        return false;
    }

    _ensure_curr_doc_in_recent_docs();
    const gint64 sameDocumentId = is_reload or filepath == _uCtStorage->get_file_path() ? _documentId : 0;
    reset(); // cannot reset after load_from because load_from fill tree store
    _hasOpenFailed = true; // until it is loaded

    Glib::ustring error_or_warning;
    fs::path filepath_parked;
    CtStorageControl* new_storage = CtStorageControl::load_from(this, filepath, doc_type, error_or_warning, password);
    if (not new_storage) {
        if (error_or_warning.raw() == CtStorageSqlite::in_use_text(filepath)) {
            // it is not damaged
            CtDialogs::error_dialog(str::xml_escape(error_or_warning), *this);
            return false;
        }
        if (not error_or_warning.empty()) {
            CtDialogs::error_dialog(str::format(_("Error Parsing the CherryTree Path:\n\"%s\""), str::xml_escape(error_or_warning)), *this);
        }
        // an empty error_or_warning means that the user pressed cancel on the request for password dialog
        if (not error_or_warning.empty() and CtDocType::MultiFile != doc_type) {
            // NOTE: MultiFile storage has a different recover mechanism from the backups
            if (CtDialogs::question_dialog(_("Do you want to Open the Last Backup?"), *this)) {
                filepath_parked = CtStorageControl::get_temporary_path(filepath);
                if (not CtStorageControl::move_document(filepath, filepath_parked)) {
                    // the damaged file stays, without the copy that may have been made of it
                    if (fs::is_regular_file(filepath)) (void)fs::remove(filepath_parked);
                    CtDialogs::error_dialog(str::format(_("You Have No Write Access to %s"), str::xml_escape(filepath.parent_path().string())), *this);
                    return false;
                }
                spdlog::debug("parked {} -> {}", filepath.string(), filepath_parked.string());
                std::string first_backup_file;
                CtStorageControl::get_first_backup_file_or_dir(first_backup_file, filepath.string(), _pCtConfig);
                int missing_backup{0};
                for (int b = 0; b < 100; ++b) {
                    const fs::path curr_backup_file = first_backup_file + str::repeat(CtConst::CHAR_TILDE, b).raw();
                    if (fs::is_regular_file(curr_backup_file)) {
                        missing_backup = 0;
                        error_or_warning.clear();
                        fs::move_file(curr_backup_file, filepath);
                        spdlog::debug("trying {} -> {}", curr_backup_file.string(), filepath.string());
                        new_storage = CtStorageControl::load_from(this, filepath, doc_type, error_or_warning, password);
                        if (new_storage) {
                            spdlog::debug("OK recover from {}", curr_backup_file.string());
                            break;
                        }
                        fs::move_file(filepath, curr_backup_file);
                        spdlog::debug("moved back {} -> {}", filepath.string(), curr_backup_file.string());
                    }
                    else {
                        spdlog::debug("?? backed up data, {} missing", curr_backup_file.string());
                        if (++missing_backup > 3) break;
                    }
                }
                if (not new_storage) {
                    CtDialogs::error_dialog(_("Failed to Load from Backup Data"), *this);
                    (void)CtStorageControl::move_document(filepath_parked, filepath);
                    spdlog::debug("unparked {} -> {}", filepath_parked.string(), filepath.string());
                }
            }
        }
        if (not new_storage) {
            return false; // show the given document is not loaded
        }
    }

    _uCtStorage.reset(new_storage);
    _hasOpenFailed = false;
    if (sameDocumentId > 0) _documentId = sameDocumentId;

    // The nodes are known to the document model, each one below its parent, before one of them is shown
    // (props only — no buffer content): node commands such as MoveNodeCommand look up the parents by ID.
    _pCtCommandBridge->initializeFromExistingDocument();

    window_title_update(false/*saveNeeded*/);
    menu_set_bookmark_menu_items();
#if GTKMM_MAJOR_VERSION >= 4
    if (auto a = _uCtMenu->find_action("ct_vacuum")) { if (a->signal_set_visible) a->signal_set_visible(CtDocType::SQLite == doc_type); }
#else
    if (auto a = _uCtMenu->find_action("ct_vacuum")) { if (a->signal_set_visible) a->signal_set_visible->emit(CtDocType::SQLite == doc_type); }
#endif
    menu_update_doc_path_menu_item();

    const auto iterDocsRestore{_pCtConfig->recentDocsRestore.find(filepath.string())};
    switch (_pCtConfig->restoreExpColl) {
        case CtRestoreExpColl::ALL_EXP: {
            _uCtTreeview->expand_all();
        } break;
        case CtRestoreExpColl::ALL_COLL: {
            _treeRestoreInProgress = true;
            _uCtTreeview->expand_all();
            _uCtTreestore->treeview_set_tree_expanded_collapsed_string("", *_uCtTreeview, _pCtConfig->nodesBookmExp and not is_reload);
            _treeExpandedNodeIds.clear();
            _treeRestoreInProgress = false;
        } break;
        default: {
            if (iterDocsRestore != _pCtConfig->recentDocsRestore.end()) {
                _uCtTreestore->treeview_set_tree_expanded_collapsed_string(iterDocsRestore->second.exp_coll_str,
                                                                           *_uCtTreeview,
                                                                           _pCtConfig->nodesBookmExp and not is_reload);
            }
        } break;
    }

    bool node_is_set = false;
    if (not node_to_focus.empty()) {
        CtTreeIter node = get_tree_store().get_node_from_node_name(node_to_focus);
        if (node) {
            _uCtTreeview->set_cursor_safe(node);
            _ctTextview.mm().grab_focus();
            node_is_set = true;
            if (not anchor_to_focus.empty()) {
                _uCtActions->current_node_scroll_to_anchor(anchor_to_focus);
            }
        }
        else {
            CtDialogs::warning_dialog(str::format(_("No node named '%s' found."), str::xml_escape(node_to_focus)), *this);
        }
    }

    if ( not _no_gui and
         not node_is_set )
    {
        if (iterDocsRestore != _pCtConfig->recentDocsRestore.end()) {
            _uCtTreestore->treeview_set_tree_path_n_text_cursor(_uCtTreeview.get(),
                                                                iterDocsRestore->second.node_path,
                                                                iterDocsRestore->second.cursor_pos,
                                                                iterDocsRestore->second.v_adj_val);
        }
        else {
            _uCtTreestore->treeview_set_tree_path_n_text_cursor(_uCtTreeview.get(), "0", 0, 0);
        }
        _ctTextview.mm().grab_focus();
    }

    // The tree selection is restored with user_active() still false, so the
    // handler's own gate does not run; ask here instead, otherwise the document
    // would open parked on a locked area with no explanation.
    if (not _no_gui) {
        CtTreeIter selectedIter = curr_tree_iter();
        if (selectedIter) {
            (void)prompt_unlock_if_locked(selectedIter);
        }
    }

    if (iterDocsRestore != _pCtConfig->recentDocsRestore.end()) {
        window_header_update();
    }

    _pCtConfig->recentDocsFilepaths.move_or_push_front(fs::canonical(filepath));
    menu_set_items_recent_documents();

    if (not error_or_warning.empty()) {
        CtDialogs::warning_dialog(str::xml_escape(error_or_warning), *this);
    }
    if (not filepath_parked.empty()) {
        CtDialogs::info_dialog(str::format(_("The file as it was before is now in %s"), str::xml_escape(filepath_parked.string())), *this);
    }
    _show_timeline_message(_uCtStorage->take_timeline_message());
    if (const size_t numRecovered = _uCtStorage->get_num_recovered_nodes(); numRecovered > 0u and not _no_gui) {
        CtDialogs::warning_dialog(str::format(_("The document was damaged. Nodes that had no place in the tree: %s. They are now in the node \"%s\" at its end, and stay there when you save."),
                                              numRecovered, _("Recovered Nodes")), *this);
    }

    if (not _no_gui and not is_reload and not fs::is_directory(filepath)) {
        const std::string file_ext = filepath.extension();
        if (file_ext == CtConst::CTDOC_SQLITE_NOENC_LEGACY or
            file_ext == CtConst::CTDOC_SQLITE_ENC_LEGACY or
            file_ext == CtConst::CTDOC_XML_NOENC_LEGACY or
            file_ext == CtConst::CTDOC_XML_ENC_LEGACY)
        {
            const std::string new_ext =
                file_ext == CtConst::CTDOC_SQLITE_NOENC_LEGACY ? CtConst::CTDOC_SQLITE_NOENC :
                file_ext == CtConst::CTDOC_SQLITE_ENC_LEGACY   ? CtConst::CTDOC_SQLITE_ENC :
                file_ext == CtConst::CTDOC_XML_NOENC_LEGACY    ? CtConst::CTDOC_XML_NOENC :
                                                                  CtConst::CTDOC_XML_ENC;
            CtDialogs::warning_dialog(
                str::format(_("You are loading a legacy document format (%s).\nUse \"Save As\" to save it as a %s file to correctly support all features of this version."),
                            file_ext, new_ext),
                *this);
        }
    }

    if (_pDrawingOverlay) {
        _pDrawingOverlay->refresh();
    }

#ifdef HAVE_NCNN
    if (_ocrAvailable) {
        // not a lambda: this one is not called when the window was closed meanwhile
        Glib::signal_timeout().connect_once(sigc::mem_fun(*this, &CtMainWin::_ocr_start_scan), 3000);
    }
#endif

    return true;
}

bool CtMainWin::file_save_ask_user(const bool isDiscard/*= false*/)
{
    if (_uCtActions->get_were_embfiles_opened()) {
        const Glib::ustring message = Glib::ustring{"<b>"} +
            _("Temporary Files were Created and Opened with External Applications.") +
            "</b>\n\n<b>" + _("Quit the External Applications Before Quit CherryTree.") +
            "</b>\n\n<b>" + _("Did you Quit the External Applications?") + "</b>";
        if (not CtDialogs::question_dialog(message, *this)) {
            return false;
        }
        if (not _uCtActions->embfiles_take_changes_or_ask()) return false;
    }

    if (not isDiscard and get_file_save_needed()) {
        const CtYesNoCancel yesNoCancel = [this]() {
            if (_pCtConfig->autosaveOnQuit && !_uCtStorage->get_file_path().empty())
                return CtYesNoCancel::Yes;
            set_visible(true);   // window could be hidden
            return CtDialogs::exit_save_dialog(*this);
        }();

        if (CtYesNoCancel::Cancel == yesNoCancel) {
            return false;
        }
        if (CtYesNoCancel::Yes == yesNoCancel) {
            _uCtActions->file_save();
            if (get_file_save_needed()) {
                // something went wrong in the save
                return false;
            }
            offer_to_delete_backups();
        }
    }
    return true;
}

bool CtMainWin::file_save(const bool need_vacuum)
{
    resetAutoSaveCounter();
    if (_uCtStorage->get_file_path().empty()) {
        return false;
    }
    if (not get_file_save_needed() and not need_vacuum) {
        return false;
    }
    if (not has_document()) {
        return false;
    }
    const fs::path filePath = _uCtStorage->get_file_path();
    if (fs::exists(filePath) and g_access(filePath.c_str(), W_OK) != 0) {
        CtDialogs::error_dialog(str::format(_("Cannot Save: \"%s\" is Read-Only"), str::xml_escape(filePath.string())), *this);
        return false;
    }
    if (_uCtStorage->is_changed_outside()) {
        // no other question for this change by itself
        _fileStateAsked = fs::file_state(filePath);
        if (_no_gui) return false;
        switch (CtDialogs::changed_outside_dialog(*this)) {
            case CtYesNoCancel::Yes: return _file_save_over_itself();
            case CtYesNoCancel::No: (void)_file_reload(); return false;
            case CtYesNoCancel::Cancel: return false;
        }
    }
    Glib::ustring error;
    if (_uCtStorage->save(need_vacuum, error)) {
        update_window_save_not_needed();
        // Command pattern handles state tracking automatically
        if (not error.empty()) CtDialogs::warning_dialog(str::xml_escape(error), *this);
        _show_timeline_message(_uCtStorage->take_timeline_message());
        return true;
    }
    CtDialogs::error_dialog(str::xml_escape(error), *this);
    return false;
}

// The whole document, in the place of what another program has written
bool CtMainWin::_file_save_over_itself()
{
    const fs::path file_path = _uCtStorage->get_file_path();
    return file_save_as(file_path.string(), fs::is_directory(file_path) ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(file_path), _uCtStorage->get_password());
}

bool CtMainWin::file_save_as(const std::string& new_filepath_given,
                             const CtDocType doc_type,
                             const Glib::ustring& password)
{
    const std::string new_filepath = fs::canonical(new_filepath_given).string();
    const bool is_over_itself = fs::is_same_file(new_filepath, _uCtStorage->get_file_path());
    const fs::path old_filepath = _uCtStorage->get_file_path();
    resetAutoSaveCounter();
    Glib::ustring error;
    std::unique_ptr<CtStorageControl> new_storage{
        CtStorageControl::save_as(this,
                                  new_filepath,
                                  doc_type,
                                  password,
                                  error,
                                  CtExporting::NONESAVEAS)};
    if (not new_storage) {
        CtDialogs::error_dialog(str::xml_escape(error), *this);
        return false;
    }
    const Glib::ustring timeline_message = new_storage->take_timeline_message();

    // remember expanded nodes for new file
    CtRecentDocRestore doc_state_restore;
    doc_state_restore.exp_coll_str = _uCtTreestore->treeview_get_tree_expanded_collapsed_string(*_uCtTreeview);
    if (const CtTreeIter curr_iter = curr_tree_iter(); curr_iter and curr_iter.get_node_buffer_already_loaded()) {
        doc_state_restore.node_path = _uCtTreestore->get_path(curr_iter).to_string();
        doc_state_restore.cursor_pos = curr_iter.get_node_text_buffer()->property_cursor_position();
        doc_state_restore.v_adj_val = round(_scrolledwindowText.get_vadjustment()->get_value());
    }
    _pCtConfig->recentDocsFilepaths.move_or_push_front(fs::canonical(new_filepath));
    _pCtConfig->recentDocsRestore[new_filepath] = doc_state_restore;

    // it' a hack to recover expanded nodes for new file
    auto old_restore = _pCtConfig->restoreExpColl;
    auto on_scope_exit = scope_guard([&](void*) { _pCtConfig->restoreExpColl = old_restore; });
    _pCtConfig->restoreExpColl = CtRestoreExpColl::FROM_STR;

    // instead of setting all inner states, it's easier just to re-open file
    new_storage.reset();               // we don't need it
    const gint64 documentId = _documentId;
    update_window_save_not_needed();   // remove asking to save when we close the old file
    const bool is_open = file_open(new_filepath, ""/*node*/, ""/*anchor*/, password, is_over_itself/*is_reload*/);
    if (is_open) {
        _documentId = documentId;
        _uCtActions->embfiles_saved_as(old_filepath, _uCtStorage->get_file_path());
    }
    _show_timeline_message(timeline_message);
    return is_open;
}

void CtMainWin::_show_timeline_message(const Glib::ustring& message)
{
    if (not message.empty()) CtDialogs::warning_dialog(str::xml_escape(message), *this);
}

void CtMainWin::offer_to_delete_backups()
{
    if (_no_gui) return;
    const std::map<gint64, gint64> nodes = _uCtProtectedAreas->get_new_saved_areas().nodes;
    if (nodes.empty()) return;
    if (not _uCtStorage->are_new_areas_in_file()) return; // the backups can be the only files with the content
    // the ones to delete, and the ones that nobody can tell about
    const auto f_find = [&]() {
        std::pair<std::vector<fs::path>, std::vector<fs::path>> ret;
        for (const fs::path& filepath : _uCtStorage->get_backup_files()) {
            const std::optional<bool> hasPlain = CtStorageSqlite::has_plain_nodes(filepath, nodes);
            if (not hasPlain) ret.second.push_back(filepath);
            else if (*hasPlain) ret.first.push_back(filepath);
        }
        return ret;
    };
    auto [plain, unknown] = f_find();
    _uCtProtectedAreas->forget_new_saved_areas(); // asked once
    if (not plain.empty()) {
        Glib::ustring message = Glib::ustring{_("The document is saved, and its protected area was checked.")} + "\n\n" +
                           _("However, the backups of the document still have the content of the area without encryption. Anyone who can open the files can read the text that you have just protected, without the password.") + "\n\n" +
                           str::format(_("Number of Backup Files: %s"), plain.size()) + "\n";
        std::set<std::string> folders;
        for (const fs::path& filepath : plain) folders.insert(filepath.parent_path().string());
        for (const std::string& folder : folders) message += Glib::ustring{str::format(_("Folder: %s"), folder)} + "\n";
        message += Glib::ustring{"\n"} + _("The backups also have older versions of the other nodes.") + "\n\n\n" +
                   _("Delete the Backups without Encryption?") + "\n\n" +
                   _("Deleted files cannot be brought back.");
        if (not CtDialogs::question_dialog(str::xml_escape(message), *this, true/*isNoDefault*/)) return;
        // an autosave meanwhile has given the files other names
        std::tie(plain, unknown) = f_find();
        for (const fs::path& filepath : plain) {
            if (not fs::remove(filepath) or fs::exists(filepath)) unknown.push_back(filepath);
        }
    }
    if (unknown.empty()) return;
    Glib::ustring message = Glib::ustring{_("These backups could not be read or deleted. They can have the content of the protected area without encryption:")} + "\n\n";
    for (const fs::path& filepath : unknown) message += Glib::ustring{filepath.string()} + "\n";
    CtDialogs::warning_dialog(str::xml_escape(message), *this);
}
// The program goes on with the document: the copy is not needed
void CtMainWin::_forget_rescued()
{
    if (_rescuedAs.empty()) return;
    _pCtConfig->rescuedUntold.erase(_rescuedAs.string());
    _rescuedAs.clear();
}

void CtMainWin::file_save_without_questions()
{
    if (_no_gui or not _rescuedAs.empty()) return;
    (void)_uCtTimelinePanel->stop_replay();
    if (_uCtTimelinePanel->isReplaying()) return; // the page shows past content
    _uCtActions->embfiles_take_changes_before_lock();
    if (_pDrawingOverlay) (void)_pDrawingOverlay->cancelDrag();
    if (not has_document() or not get_file_save_needed()) return;
    const fs::path filePath = _uCtStorage->get_file_path();
    Glib::ustring error;
    _pCtCommandBridge->endWidgetEdit();
    _pCtCommandBridge->endTextEditSession();
    try {
        // as the autosave does
        const bool in_place = _pCtConfig->autosaveOn and fs::exists(filePath) and not _uCtStorage->is_changed_outside() and
                              0 == g_access(filePath.c_str(), W_OK);
        if (in_place and _uCtStorage->save(false/*need_vacuum*/, error)) {
            _uCtStorage->wait_backups_done(); // the archive of a document with a password
            update_window_save_not_needed();
        }
        else {
            if (in_place) spdlog::error("{}: {}", __FUNCTION__, CtMiscUtil::error_for_log(error.raw()));
            const Glib::ustring password = _uCtStorage->get_password();
            const fs::path rescued = fs::get_cherrytree_configdir() /
                ((filePath.empty() ? std::string{"document"} : filePath.stem()) + "_rescued_" +
                 Glib::DateTime::create_now_local().format("%Y-%m-%d_%H-%M-%S").raw() +
                 (password.empty() ? CtConst::CTDOC_SQLITE_NOENC : CtConst::CTDOC_SQLITE_ENC));
            const std::unique_ptr<CtStorageControl> uStorage{
                CtStorageControl::save_as(this, rescued, CtDocType::SQLite, password, error, CtExporting::NONESAVEAS)};
            if (uStorage) {
                // the document may be in a folder that only the user can open
                for (const fs::path& file : {rescued, CtTimelineStorage::get_timeline_file_path(rescued, CtDocType::SQLite)}) {
                    if (fs::is_regular_file(file)) (void)g_chmod(file.c_str(), 0600);
                }
                _rescuedAs = rescued;
                _pCtConfig->rescuedDocs[rescued.string()] = _pCtConfig->get_original_of_rescued(filePath).value_or(filePath.string());
                _pCtConfig->rescuedUntold.insert(rescued.string());
            }
            else spdlog::error("{}: {}", __FUNCTION__, CtMiscUtil::error_for_log(error.raw()));
        }
    }
    catch (const std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
    if (const CtTreeIter treeIter = curr_tree_iter()) _pCtCommandBridge->beginTextEditSession(treeIter.get_node_id());
}

void CtMainWin::file_autosave_restart()
{
    resetAutoSaveCounter();
    const bool was_connected = not _autosave_timout_connection.empty();
    _autosave_timout_connection.disconnect();
    _autosave_after_replay_connection.disconnect();
    if (not _pCtConfig->autosaveOn) {
        if (was_connected) spdlog::debug("autosave off");
        return;
    }
    if (_pCtConfig->autosaveMinutes < 1) {
        CtDialogs::error_dialog("Wrong timeout for autosave", *this);
        return;
    }

    spdlog::debug("autosave on {} min", _pCtConfig->autosaveMinutes);
    _autosave_timout_connection = Glib::signal_timeout().connect_seconds([this]() {
        if (++_autoSaveCounter >= _pCtConfig->autosaveMinutes) {
            resetAutoSaveCounter();
            file_autosave_due();
        }
        else spdlog::debug("autosave {}/{}", _autoSaveCounter, _pCtConfig->autosaveMinutes);
        return true;
    }, 60/*1 min iter*/);
}

void CtMainWin::file_autosave_due()
{
    auto f_autosave = [this]() {
        if (get_file_save_needed() and not _uCtStorage->get_file_path().empty()) {
            spdlog::debug("autosave needed");
            // the user decides when another program has changed the file
            if (not _uCtStorage->is_changed_outside()) (void)file_save(false/*need_vacuum*/);
        }
        else {
            spdlog::debug("autosave no need");
        }
    };
    if (_uCtTimelinePanel->isReplaying()) {
        // a timeline replay shows past content in the node; saving now would store it
        spdlog::debug("autosave waiting for timeline replay to finish");
        _autosave_after_replay_connection.disconnect();
        _autosave_after_replay_connection = Glib::signal_timeout().connect([this, f_autosave]() {
            if (_uCtTimelinePanel->isReplaying()) return true;
            f_autosave();
            return false;
        }, 500);
    }
    else {
        f_autosave();
    }
}

void CtMainWin::mod_time_sentinel_restart()
{
    const bool was_connected = not _mod_time_sentinel_timout_connection.empty();
    _mod_time_sentinel_timout_connection.disconnect();
    if (not _pCtConfig->modTimeSentinel) {
        if (was_connected) spdlog::debug("mod time sentinel was stopped");
        return;
    }

    spdlog::debug("mod time sentinel is started");
    _mod_time_sentinel_timout_connection = Glib::signal_timeout().connect_seconds([this]() {
        mod_time_check();
        return true;
    }, 5/*sec*/);
}

void CtMainWin::mod_time_check()
{
    // What the user is in the middle of works with the pages that are there now: the next check is soon
    if (not user_active() or is_user_busy() or not _uCtStorage->is_changed_outside()) return;
    const fs::path file_path = _uCtStorage->get_file_path();
    const fs::FileState state = fs::file_state(file_path);
    // the question comes once for each time that another program writes the file
    if (state == _fileStateAsked) return;
    // It may be in the middle of its writing: the next check looks again
    const gint64 age = fs::file_age(state);
    if (age >= 0 and age < 1000) return;
    if (CtDocType::SQLite == fs::get_doc_type_from_file_ext(file_path) and CtStorageSqlite::is_in_use(file_path)) return;
    _fileStateAsked = state;
    if (get_file_save_needed()) {
        switch (CtDialogs::changed_outside_dialog(*this)) {
            case CtYesNoCancel::Yes: (void)_file_save_over_itself(); return;
            case CtYesNoCancel::No: break;
            case CtYesNoCancel::Cancel: return;
        }
    }
    (void)_file_reload();
}

bool CtMainWin::_file_reload()
{
    const fs::path file_path = _uCtStorage->get_file_path();
    if (not file_open(file_path, ""/*node*/, ""/*anchor*/, _uCtStorage->get_password(), true/*is_reload*/)) return false;
    _ctStatusBar.update_status(_("The Document was Reloaded After External Update to CT* File."));
    return true;
}

bool CtMainWin::file_insert_plain_text(const fs::path& filepath)
{
    spdlog::debug("trying to insert text file as node: {}", filepath.string());
    try {
        Glib::ustring utf8_text;
        if (CtStrUtil::file_any_encoding_to_utf8(filepath.string(), utf8_text)) {
            const std::string name = filepath.filename().string();
            _uCtActions->node_child_exist_or_create(Gtk::TreeModel::iterator{}, name);
            _ctTextview.get_buffer()->insert(_ctTextview.get_buffer()->end(), utf8_text);
            return true;
        }
    }
    catch (std::exception& ex) {
        spdlog::error("{}, what: {}, file: {}", __FUNCTION__, ex.what(), filepath.string());
    }
    return false;
}

void CtMainWin::_ensure_curr_doc_in_recent_docs()
{
    fs::path currDocFilePath = _uCtStorage->get_file_path();
    if (not currDocFilePath.empty()) {
        _pCtConfig->recentDocsFilepaths.move_or_push_front(fs::canonical(currDocFilePath));
        CtRecentDocRestore prevDocRestore;
        prevDocRestore.exp_coll_str = _uCtTreestore->treeview_get_tree_expanded_collapsed_string(*_uCtTreeview);
        const CtTreeIter prevTreeIter = curr_tree_iter();
        if (prevTreeIter) {
            prevDocRestore.node_path = _uCtTreestore->get_path(prevTreeIter).to_string();
            const Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = prevTreeIter.get_node_text_buffer();
            prevDocRestore.cursor_pos = pTextBuffer->property_cursor_position();
            prevDocRestore.v_adj_val = round(_scrolledwindowText.get_vadjustment()->get_value());
        }
        _pCtConfig->recentDocsRestore[currDocFilePath.string()] = prevDocRestore;
    }
}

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
#include <glib/gstdio.h>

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
    window_title_update(false/*save_needed*/);
    _fileSaveNeeded = false;
    CtTreeIter treeIter = curr_tree_iter();
    if (treeIter) {
        Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = treeIter.get_node_text_buffer();
        pTextBuffer->set_modified(false);
        std::list<CtAnchoredWidget*> anchoredWidgets = treeIter.get_anchored_widgets_fast();
        for (CtAnchoredWidget* pAnchoredWidget : anchoredWidgets) {
            pAnchoredWidget->set_modified_false();
        }
    }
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
        treeIter.get_node_text_buffer()->set_modified(true); // support possible change inside anchored widget which doesn't toggle modified flag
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
    return _fileSaveNeeded or (curr_tree_iter() and curr_tree_iter().get_node_text_buffer()->get_modified());
}

bool CtMainWin::file_open(const fs::path& filepath,
                          const std::string& node_to_focus,
                          const std::string& anchor_to_focus,
                          const Glib::ustring password/*= ""*/,
                          const bool is_reload/*= false*/)
{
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
    reset(); // cannot reset after load_from because load_from fill tree store

    Glib::ustring error_or_warning;
    CtStorageControl* new_storage = CtStorageControl::load_from(this, filepath, doc_type, error_or_warning, password);
    if (not new_storage) {
        if (not error_or_warning.empty()) {
            CtDialogs::error_dialog(str::format(_("Error Parsing the CherryTree Path:\n\"%s\""), str::xml_escape(error_or_warning)), *this);
        }
        // an empty error_or_warning means that the user pressed cancel on the request for password dialog
        if (not error_or_warning.empty() and CtDocType::MultiFile != doc_type) {
            // NOTE: MultiFile storage has a different recover mechanism from the backups
            if (CtDialogs::question_dialog(_("Do you want to Open the Last Backup?"), *this)) {
                const fs::path filepath_parked = CtStorageControl::get_temporary_path(filepath);
                if (not fs::move_file(filepath, filepath_parked)) {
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
                    fs::move_file(filepath_parked, filepath);
                    spdlog::debug("unparked {} -> {}", filepath_parked.string(), filepath.string());
                }
            }
        }
        if (not new_storage) {
            return false; // show the given document is not loaded
        }
    }

    _uCtStorage.reset(new_storage);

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

    // Populate the command bridge's document model with the loaded tree hierarchy
    // (props only — no buffer content).  This must happen after the GTK tree is
    // fully populated so that all node IDs are available for undo/redo commands
    // (e.g. MoveNodeCommand needs to look up parent nodes by ID).
    _pCtCommandBridge->initializeFromExistingDocument();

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
    if (not get_tree_store().get_iter_first()) {
        return false;
    }
    const fs::path& filePath = _uCtStorage->get_file_path();
    if (fs::exists(filePath) and g_access(filePath.c_str(), W_OK) != 0) {
        CtDialogs::error_dialog(str::format(_("Cannot Save: \"%s\" is Read-Only"), str::xml_escape(filePath.string())), *this);
        return false;
    }
    Glib::ustring error;
    if (_uCtStorage->save(need_vacuum, error)) {
        update_window_save_not_needed();
        // Command pattern handles state tracking automatically
        if (not error.empty()) CtDialogs::warning_dialog(str::xml_escape(error), *this);
        return true;
    }
    CtDialogs::error_dialog(str::xml_escape(error), *this);
    return false;
}

void CtMainWin::file_save_as(const std::string& new_filepath,
                             const CtDocType doc_type,
                             const Glib::ustring& password)
{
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
        return;
    }

    // remember expanded nodes for new file
    CtRecentDocRestore doc_state_restore;
    doc_state_restore.exp_coll_str = _uCtTreestore->treeview_get_tree_expanded_collapsed_string(*_uCtTreeview);
    if (const CtTreeIter curr_iter = curr_tree_iter()) {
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
    update_window_save_not_needed();   // remove asking to save when we close the old file
    file_open(new_filepath, ""/*node*/, ""/*anchor*/, password);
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
        if (get_file_save_needed()) {
            spdlog::debug("autosave needed");
            _uCtActions->file_save();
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
    if (not user_active() or _uCtStorage->get_mod_time() <= 0) return;
    const fs::path file_path = _uCtStorage->get_file_path();
    const time_t currModTime = fs::getmtime(file_path);
    if (currModTime <= _uCtStorage->get_mod_time()) return;
    // the question comes once for each time that another program writes the file
    if (currModTime == _modTimeAsked) return;
    _modTimeAsked = currModTime;
    spdlog::debug("mod time was {} now {}", _uCtStorage->get_mod_time(), currModTime);
    if (get_file_save_needed()) {
        switch (CtDialogs::changed_outside_dialog(*this)) {
            case CtYesNoCancel::Yes: (void)file_save(false/*need_vacuum*/); return;
            case CtYesNoCancel::No: break;
            case CtYesNoCancel::Cancel: return;
        }
    }
    if (file_open(file_path, ""/*node*/, ""/*anchor*/, ""/*password*/, true/*is_reload*/)) {
        _ctStatusBar.update_status(_("The Document was Reloaded After External Update to CT* File."));
    }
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

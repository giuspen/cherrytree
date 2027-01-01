/*
 * ct_actions_others.cc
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

#include <sigc++/sigc++.h>
#include "ct_actions.h"
#if GTKMM_MAJOR_VERSION >= 4
#include <sigc++/signal.h>
#endif
#include "ct_export2html.h"
#include "ct_pref_dlg.h"
#include "ct_clipboard.h"
#include "ct_storage_control.h"
#include <gtkmm/dialog.h>
#include <cstdlib>
#include "ct_logging.h"
#include "ct_list.h"
#include "ct_command_bridge.h"
#include "ct_widget_commands.h"
#ifndef _WIN32
#include <sys/wait.h> // WEXITSTATUS __FreeBSD__ (#1550)
#endif // !_WIN32
#if defined(HAVE_VTE)
#include <vte/vte.h>
#endif // HAVE_VTE

// The text with the link of the right-click menu: the rich table cell in use, or the page
CtTextView& CtActions::_link_text_view()
{
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge and pBridge->isActive() and pBridge->isTrackingRichCell()) {
        if (CtRichCell* pRichCell = pBridge->getActiveRichCellPtr()) {
            return pRichCell->get_text_view();
        }
    }
    return _pCtMainWin->get_text_view();
}

void CtActions::_link_right_click_pre_action()
{
    auto pTextBuffer = _link_text_view().get_buffer();
    if (pTextBuffer->get_has_selection() and _pCtMainWin->hovering_link_iter_offset() >= 0) {
        Gtk::TextIter target_iter = pTextBuffer->get_iter_at_offset(_pCtMainWin->hovering_link_iter_offset());
        if (target_iter) pTextBuffer->place_cursor(target_iter);
    }
}

void CtActions::link_cut()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    _link_right_click_pre_action();
    CtTextView& textView = _link_text_view();
    if (not CtMiscUtil::link_check_around_cursor(textView.get_buffer()).empty()) {
        g_signal_emit_by_name(G_OBJECT(textView.gobj()), "cut-clipboard");
    }
}

void CtActions::link_copy()
{
    _link_right_click_pre_action();
    CtTextView& textView = _link_text_view();
    if (not CtMiscUtil::link_check_around_cursor(textView.get_buffer()).empty()) {
        g_signal_emit_by_name(G_OBJECT(textView.gobj()), "copy-clipboard");
    }
}

void CtActions::link_dismiss()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    _link_right_click_pre_action();
    if (not CtMiscUtil::link_check_around_cursor(_link_text_view().get_buffer()).empty()) {
        _remove_text_formatting(true/*dismiss_link*/);
    }
}

void CtActions::link_delete()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    _link_right_click_pre_action();
    CtTextView& textView = _link_text_view();
    if (CtMiscUtil::link_check_around_cursor(textView.get_buffer()).empty()) return;
    auto f_delete = [&textView](){ textView.get_buffer()->erase_selection(true, textView.mm().get_editable()); };
    if (&textView != &_pCtMainWin->get_text_view()) {
        _change_in_rich_cell("Delete link", f_delete);
    }
    else {
        f_delete();
    }
    textView.mm().grab_focus();
}

// The cell of a rich table where the object is, made the cell in use; nullptr when the object is in the page
CtRichCell* CtActions::_use_rich_cell_of_object(CtAnchoredWidget* pObject)
{
    for (Gtk::Widget* pParent = pObject->get_parent(); pParent; pParent = pParent->get_parent()) {
        auto pTable = dynamic_cast<CtTableRich*>(pParent);
        if (not pTable) continue;
        for (size_t r = 0; r < pTable->get_num_rows(); ++r) {
            for (size_t c = 0; c < pTable->get_num_columns(); ++c) {
                CtRichCell* pRichCell = pTable->getRichCell(r, c);
                const auto& objects = pRichCell->getEmbeddedWidgets();
                if (std::find(objects.begin(), objects.end(), pObject) == objects.end()) continue;
                pRichCell->get_text_view().mm().grab_focus();
                auto pBridge = _pCtMainWin->get_command_bridge();
                if (pBridge and pBridge->isActive()) {
                    pBridge->beginWidgetEdit(_pCtMainWin->curr_tree_iter().get_node_id(), pTable, (int)r, (int)c);
                }
                return pRichCell;
            }
        }
    }
    return nullptr;
}

// Change an object in a cell of a rich table, as one undo step
void CtActions::_change_in_rich_cell(const char* description, const std::function<void()>& f_change)
{
    auto pBridge = _pCtMainWin->get_command_bridge();
    const bool isTracking = pBridge and pBridge->isActive() and pBridge->isTrackingRichCell();
    if (isTracking) {
        pBridge->flushRichCellSession(); // text typed before is its own undo step
        pBridge->cancelRichCellSession();
    }
    f_change();
    if (isTracking) pBridge->commitRichCellFormatChange(description);
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::_object_cut_or_copy(CtAnchoredWidget* pObject, const bool isCut)
{
    CtRichCell* pRichCell = _use_rich_cell_of_object(pObject);
    CtTextView& textView = pRichCell ? pRichCell->get_text_view() : _pCtMainWin->get_text_view();
    auto pTextBuffer = textView.get_buffer();
    Gtk::TextIter iter = pTextBuffer->get_iter_at_child_anchor(pObject->getTextChildAnchor());
    Gtk::TextIter iter_b = iter;
    iter_b.forward_char();
    pTextBuffer->select_range(iter, iter_b);
    g_signal_emit_by_name(G_OBJECT(textView.gobj()), isCut ? "cut-clipboard" : "copy-clipboard");
    if (pRichCell and not isCut) {
        // a paste after the copy goes where the cursor is
        auto pBridge = _pCtMainWin->get_command_bridge();
        if (pBridge and pBridge->isActive()) pBridge->endWidgetEdit();
    }
}

void CtActions::_object_delete(CtAnchoredWidget* pObject, const char* description)
{
    if (CtRichCell* pRichCell = _use_rich_cell_of_object(pObject)) {
        if (not _is_curr_node_not_read_only_or_error()) return;
        _change_in_rich_cell(description, [&](){
            auto pCellBuffer = pRichCell->get_buffer();
            Gtk::TextIter iter = pCellBuffer->get_iter_at_child_anchor(pObject->getTextChildAnchor());
            Gtk::TextIter iter_b = iter;
            iter_b.forward_char();
            pCellBuffer->erase(iter, iter_b);
            pRichCell->removeEmbeddedWidget(pObject);
            delete pObject;
        });
        return;
    }
    Gtk::TextIter iter = _curr_buffer()->get_iter_at_child_anchor(pObject->getTextChildAnchor());
    Gtk::TextIter iter_b = iter;
    iter_b.forward_char();
    _curr_buffer()->select_range(iter, iter_b);
    _curr_buffer()->erase_selection(true, _pCtMainWin->get_text_view().mm().get_editable());
    _pCtMainWin->get_text_view().mm().grab_focus();
}

void CtActions::anchor_cut()
{
    _object_cut_or_copy(curr_anchor_anchor, true/*isCut*/);
}

void CtActions::anchor_copy()
{
    _object_cut_or_copy(curr_anchor_anchor, false/*isCut*/);
}

void CtActions::anchor_delete()
{
    _object_delete(curr_anchor_anchor, "Delete anchor");
    curr_anchor_anchor = nullptr;
}

void CtActions::anchor_edit()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    CtRichCell* pRichCell = _use_rich_cell_of_object(curr_anchor_anchor);
    auto pTextBuffer = pRichCell ? pRichCell->get_buffer() : _curr_buffer();
    Gtk::TextIter iter_insert = pTextBuffer->get_iter_at_child_anchor(curr_anchor_anchor->getTextChildAnchor());
    Gtk::TextIter iter_bound = iter_insert;
    iter_bound.forward_char();
    _anchor_edit_dialog(curr_anchor_anchor, iter_insert, &iter_bound, pRichCell);
}

void CtActions::anchor_link_to_clipboard()
{
    CtClipboard{_pCtMainWin}.anchor_link_to_clipboard(_pCtMainWin->curr_tree_iter(), curr_anchor_anchor->get_anchor_name());
}

void CtActions::embfile_cut()
{
    _object_cut_or_copy(curr_file_anchor, true/*isCut*/);
}

void CtActions::embfile_copy()
{
    _object_cut_or_copy(curr_file_anchor, false/*isCut*/);
}

void CtActions::embfile_delete()
{
    _object_delete(curr_file_anchor, "Delete embedded file");
    curr_file_anchor = nullptr;
}

void CtActions::embfile_save()
{
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder = _pCtConfig->pickDirFile;
    args.curr_file_name = curr_file_anchor->get_file_name();

    std::string filepath = CtDialogs::file_save_as_dialog(_pCtMainWin, args);
    if (filepath.empty()) return;

    _pCtConfig->pickDirFile = Glib::path_get_dirname(filepath);

    if (curr_file_anchor->get_raw_blob().empty()) {
        const fs::path& embfilePathLast = curr_file_anchor->get_pathLastMultiFile();
        if (not embfilePathLast.empty()) {
            const fs::path& multifileDocumentRoot = _pCtMainWin->get_ct_storage()->get_file_path();
            if (fs::is_directory(multifileDocumentRoot) and
                CtImageEmbFile::is_safe_multifile_file(embfilePathLast, multifileDocumentRoot))
            {
                if (fs::copy_file(embfilePathLast, filepath.c_str())) {
                    return;
                }
            }
            else {
                spdlog::warn("{} refusing to copy missing or unsafe {}", __FUNCTION__, embfilePathLast.c_str());
            }
        }
    }

    g_file_set_contents(filepath.c_str(), curr_file_anchor->get_raw_blob().c_str(), (gssize)curr_file_anchor->get_raw_blob().size(), nullptr);
}

void CtActions::embfile_open()
{
    if (curr_file_anchor->get_raw_blob().empty()) {
        const fs::path& embfilePathLast = curr_file_anchor->get_pathLastMultiFile();
        if (not embfilePathLast.empty()) {
            const fs::path& multifileDocumentRoot = _pCtMainWin->get_ct_storage()->get_file_path();
            if (fs::is_directory(multifileDocumentRoot) and
                CtImageEmbFile::is_safe_multifile_file(embfilePathLast, multifileDocumentRoot))
            {
                fs::open_filepath(embfilePathLast, false/*open_folder_if_file_not_exists*/, _pCtConfig);
                return;
            }
            spdlog::warn("{} refusing to open missing or unsafe {}", __FUNCTION__, embfilePathLast.c_str());
        }
    }

    if (0 == curr_file_anchor->getTsCreation()) curr_file_anchor->setTsCreation(std::time(nullptr));
    const gint64 node_id = _pCtMainWin->curr_tree_iter().get_node_id_data_holder();
    const std::string blob = curr_file_anchor->get_raw_blob();
    const std::string file_name = curr_file_anchor->get_file_name().string();
    const gint64 ts_creation = curr_file_anchor->getTsCreation();
    CtEmbFileOpened* pOpened{nullptr};
    for (CtEmbFileOpened& opened : _embfiles_open) {
        if (_embfile_is_here(opened) and node_id == opened.node_id and file_name == opened.file_name and
            ts_creation == opened.ts_creation and blob == opened.last_content) pOpened = &opened;
    }
    if (not pOpened) {
        // each opened file has a name of its own, also when two embedded files have the same one
        const std::string tmp_name = std::to_string(node_id) + CtConst::CHAR_MINUS + std::to_string(++_embfiles_opened) +
                                     CtConst::CHAR_MINUS + std::to_string(getpid()) +
                                     CtConst::CHAR_MINUS + fs::allowed_filename(file_name);
        _embfiles_open.push_back(CtEmbFileOpened{_pCtMainWin->get_ct_storage()->get_file_path(),
                                                 _pCtMainWin->get_ct_tmp()->getHiddenFilePath(tmp_name), {}, node_id,
                                                 file_name, ts_creation, blob, {std::hash<std::string>{}(blob)}});
        pOpened = &_embfiles_open.back();
    }
    // a change of another program that is not in the page yet stays
    if (not fs::is_regular_file(pOpened->tmp_filepath) or fs::file_state(pOpened->tmp_filepath) == pOpened->state) {
        if (not g_file_set_contents(pOpened->tmp_filepath.c_str(), blob.c_str(), static_cast<gssize>(blob.size()), nullptr)) {
            CtDialogs::error_dialog(str::format(_("Write to %s Failed"), str::xml_escape(pOpened->tmp_filepath.string())), *_pCtMainWin);
            return;
        }
        pOpened->state = fs::file_state(pOpened->tmp_filepath);
    }
    if (not _embfiles_timeout_connection) {
        _embfiles_timeout_connection = Glib::signal_timeout().connect(sigc::mem_fun(*this, &CtActions::_on_embfiles_sentinel_timeout), 500);
    }
    if (not _pCtMainWin->no_gui()) fs::open_filepath(pOpened->tmp_filepath, false, _pCtConfig);
}

bool CtActions::_embfile_is_here(const CtEmbFileOpened& opened) const
{
    return opened.document == _pCtMainWin->get_ct_storage()->get_file_path();
}

bool CtActions::get_were_embfiles_opened()
{
    return std::any_of(_embfiles_open.begin(), _embfiles_open.end(), [this](const CtEmbFileOpened& opened) {
        return _embfile_is_here(opened) and fs::is_regular_file(opened.tmp_filepath);
    });
}

void CtActions::embfiles_saved_as(const fs::path& from, const fs::path& to)
{
    for (CtEmbFileOpened& opened : _embfiles_open) {
        if (opened.document == from) opened.document = to;
    }
}

int CtActions::_embfile_rank(const CtEmbFileOpened& opened, CtImageEmbFile* pFile, const bool isInItsPage) const
{
    const bool isName = pFile->get_file_name().string() == opened.file_name;
    const bool isTime = pFile->getTsCreation() == opened.ts_creation;
    if (not isTime and not (isName and isInItsPage)) return 0; // in another page it can be another file with the same content
    const std::string& content = pFile->get_raw_blob();
    const bool isContent = content == opened.last_content;
    // or another one with the same name. Undo can bring back an older content
    if (not isInItsPage and not isContent and 0u == opened.past_contents.count(std::hash<std::string>{}(content))) return 0;
    if (isName and isContent) return isTime ? 4 : 3;
    if (isName) return isTime ? 2 : 0;
    return isContent ? 1 : 0; // the undo of a rename
}

CtImageEmbFile* CtActions::_embfile_find(const CtEmbFileOpened& opened, const CtTreeIter& treeIter, const bool isInItsPage, int& rBest) const
{
    CtImageEmbFile* pFound{nullptr};
    const auto f_look = [&](CtAnchoredWidget* pWidget) {
        auto pFile = dynamic_cast<CtImageEmbFile*>(pWidget);
        const int rank = pFile ? _embfile_rank(opened, pFile, isInItsPage) : 0;
        if (rank <= rBest) return;
        rBest = rank;
        pFound = pFile;
    };
    for (CtAnchoredWidget* pWidget : treeIter.get_anchored_widgets_fast()) {
        f_look(pWidget);
        auto pTable = dynamic_cast<CtTableRich*>(pWidget);
        if (not pTable) continue;
        for (size_t r = 0; r < pTable->get_num_rows(); ++r) {
            for (size_t c = 0; c < pTable->get_num_columns(); ++c) {
                for (CtAnchoredWidget* pInCell : pTable->getRichCell(r, c)->getEmbeddedWidgets()) f_look(pInCell);
            }
        }
    }
    return pFound;
}

bool CtActions::_embfile_follow(CtEmbFileOpened& opened)
{
    CtTreeStore& treeStore = _pCtMainWin->get_tree_store();
    int best{0};
    if (const CtTreeIter treeIter = treeStore.get_node_from_node_id(opened.node_id)) {
        if (treeIter.get_node_text_buffer() and _embfile_find(opened, treeIter, true/*isInItsPage*/, best)) return true;
    }
    // a page where it was pasted is in memory
    treeStore.get_store()->foreach_iter([&](const Gtk::TreeModel::iterator& iter) {
        const CtTreeIter treeIter = treeStore.to_ct_tree_iter(iter);
        if (treeIter.get_node_buffer_already_loaded() and _embfile_find(opened, treeIter, false/*isInItsPage*/, best)) {
            opened.node_id = treeIter.get_node_id_data_holder();
        }
        return false; /* continue */
    });
    return best > 0;
}

/*static*/Glib::ustring CtActions::_embfile_without_place(const CtEmbFileOpened& opened)
{
    return Glib::ustring{str::format(_("The attached file '%s' was changed in another program, but it is not in the document any more."),
                                     str::xml_escape(opened.file_name))} + "\n\n" +
           str::format(_("The changed file is %s. Copy it to another folder if you need it: CherryTree deletes it when it closes."),
                       str::xml_escape(opened.tmp_filepath.string()));
}

// Without the name of the file, that is protected too
static Glib::ustring changed_in_locked_area(CtMainWin* pCtMainWin, const gint64 areaId)
{
    return Glib::ustring{str::format(_("An attached file was changed in another program, but its password protected area '%s' is locked."),
                                     str::xml_escape(pCtMainWin->get_tree_store().get_node_name_from_node_id(areaId)))} + "\n\n";
}

void CtActions::embfiles_take_changes_before_lock()
{
    // the page where it is now may be the one that is locked
    for (CtEmbFileOpened& opened : _embfiles_open) {
        if (_embfile_is_here(opened) and 0 == _pCtMainWin->get_protected_areas().locked_area_of(opened.node_id)) (void)_embfile_follow(opened);
    }
    _embfiles_wait();
    while (_embfiles_check(true/*isQuiet*/, true/*isLast*/)) {}
}

bool CtActions::embfiles_take_changes_or_ask()
{
    gint64 areaId{0};
    for (CtEmbFileOpened& opened : _embfiles_open) {
        if (not _embfile_is_here(opened) or not fs::is_regular_file(opened.tmp_filepath) or fs::file_state(opened.tmp_filepath) == opened.state) continue;
        if (const gint64 lockedId = _pCtMainWin->get_protected_areas().locked_area_of(opened.node_id)) {
            areaId = lockedId;
            opened.is_user_told = true;
        }
        else if (not _embfile_follow(opened)) {
            opened.is_user_told = true;
            if (not CtDialogs::question_dialog(_embfile_without_place(opened) + "\n\n" + _("Continue anyway?"), *_pCtMainWin)) return false;
        }
    }
    if (0 != areaId and not CtDialogs::question_dialog(changed_in_locked_area(_pCtMainWin, areaId) + _("The change will be lost.") + " " +
                                                       _("Continue anyway?"), *_pCtMainWin)) {
        return false;
    }
    _embfiles_wait();
    while (_embfiles_check(false/*isQuiet*/, true/*isLast*/)) {}
    return true;
}

// The copies are not encrypted. One with a change that is not in the page stays, and so does one that is open:
// programs like LibreOffice have a file of their own beside it then, and cannot save when it was deleted
void CtActions::_embfiles_delete_locked()
{
    for (const CtEmbFileOpened& opened : _embfiles_open) {
        if (not fs::is_regular_file(opened.tmp_filepath) or 0 == _pCtMainWin->get_protected_areas().locked_area_of(opened.node_id)) continue;
        try {
            if (fs::get_dir_entries(opened.tmp_filepath.parent_path()).size() > 1u) continue;
            if (Glib::file_get_contents(opened.tmp_filepath.string()) == opened.last_content) (void)fs::remove(opened.tmp_filepath);
        }
        catch (const Glib::Error&) {} // another program has it: the next round tries it again
    }
}

void CtActions::area_was_locked()
{
    _embfiles_delete_locked();
    find_forget_locked();
}

// The other program may write the file in several parts: it is complete when nothing was written for a moment
static bool is_being_written(const fs::FileState& state)
{
    const gint64 age = fs::file_age(state);
    return age >= 0 and age < 500;
}

// Waits shortly for the files that are being written: afterwards they are not looked at any more
void CtActions::_embfiles_wait()
{
    for (int i = 0; i < 40; ++i) {
        if (std::none_of(_embfiles_open.begin(), _embfiles_open.end(), [](const CtEmbFileOpened& opened) {
            const fs::FileState state = fs::file_state(opened.tmp_filepath);
            return state != opened.state and is_being_written(state);
        })) return;
        g_usleep(50000);
    }
}

// The embedded files that were changed by another program go back to the page
bool CtActions::_embfiles_check(const bool isQuiet, const bool isLast/*= false*/)
{
    for (size_t i = 0; i < _embfiles_open.size(); ++i) {
        CtEmbFileOpened& opened = _embfiles_open[i];
        if (not _embfile_is_here(opened)) continue;
        if (not fs::is_regular_file(opened.tmp_filepath)) continue; // some programs delete it and write it again
        const fs::FileState state = fs::file_state(opened.tmp_filepath);
        if (state == opened.state or (not isLast and is_being_written(state))) continue;
        // the change waits for the password
        if (const gint64 areaId = _pCtMainWin->get_protected_areas().locked_area_of(opened.node_id)) {
            if (isQuiet or std::exchange(opened.is_user_told, true)) continue;
            CtDialogs::warning_dialog(changed_in_locked_area(_pCtMainWin, areaId) + _("Unlock the area, and the change goes into its page."), *_pCtMainWin);
            return false;
        }
        if (opened.is_user_told and not _embfile_follow(opened)) continue; // undo can bring it back
        std::string content;
        try { content = Glib::file_get_contents(opened.tmp_filepath.string()); }
        catch (const Glib::Error&) { continue; } // the other program is still writing it
        if (not isLast and fs::file_state(opened.tmp_filepath) != state) continue;
        if (content == opened.last_content) {
            opened.state = state;
            continue;
        }
        // it shows past content in the page
        if (not _pCtMainWin->get_timeline_panel()->stop_replay()) return false;
        if (not _embfile_follow(opened)) {
            if (isQuiet) continue;
            opened.is_user_told = true;
            CtDialogs::warning_dialog(_embfile_without_place(opened), *_pCtMainWin);
            return false;
        }
        const CtTreeIter treeIter = _pCtMainWin->get_tree_store().get_node_from_node_id(opened.node_id);
        if (isQuiet and treeIter.get_node_read_only()) continue;
        opened.state = state;
        opened.is_user_told = false;
        if (treeIter.get_node_read_only()) {
            CtDialogs::warning_dialog(_("Cannot Edit Embedded File in Read Only Node."), *_pCtMainWin);
            return false;
        }
        _pCtMainWin->get_tree_view().set_cursor_safe(treeIter);
        if (_pCtMainWin->curr_tree_iter().get_node_id() != opened.node_id) continue;
        int best{0};
        CtImageEmbFile* const pFile = _embfile_find(opened, _pCtMainWin->curr_tree_iter(), true/*isInItsPage*/, best);
        if (not pFile) continue;
        opened.last_content = content;
        opened.past_contents.insert(std::hash<std::string>{}(content));
        opened.file_name = pFile->get_file_name().string(); // the undo of a rename
        const auto f_update = [&]() {
            pFile->set_raw_blob(content);
            pFile->set_time(std::time(nullptr));
            pFile->update_tooltip();
        };
        if (_use_rich_cell_of_object(pFile)) {
            _change_in_rich_cell("Update embedded file", f_update);
        }
        else {
            _change_object("Update embedded file", pFile, f_update);
        }
        _pCtMainWin->get_status_bar().update_status(_("Embedded File Automatically Updated:") + CtConst::CHAR_SPACE + opened.file_name);
        return true; // the next one, in the next round
    }
    return false;
}

// Changes an object of the page on the screen, as one step that can be undone
void CtActions::_change_object(const char* description, CtAnchoredWidget* pObject, const std::function<void()>& change)
{
    auto pBridge = _pCtMainWin->get_command_bridge();
    const bool isActive = pBridge and pBridge->isActive();
    const gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
    const int widgetOffset = pObject->getOffset();
    CtWidgetDesc oldDesc;
    if (isActive) {
        pBridge->endWidgetEdit();
        pBridge->endTextEditSession();
        oldDesc = extractWidgetDesc(pObject, widgetOffset);
    }
    change();
    if (isActive) {
        const CtWidgetDesc newDesc = extractWidgetDesc(pObject, widgetOffset);
        if (not (oldDesc == newDesc)) pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, description);
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::embfile_rename()
{
    if (not _is_curr_node_not_read_only_or_error()) return;

    Glib::ustring name = curr_file_anchor->get_file_name().string();
    Glib::ustring ret_name = CtDialogs::img_n_entry_dialog(*_pCtMainWin, _("Rename"), name, "",
        _pCtConfig->timestampFormat, curr_file_anchor->getTsCreation(), curr_file_anchor->getTsLastSave());
    if (ret_name.empty()) return;

    for (CtEmbFileOpened& opened : _embfiles_open) {
        if (opened.file_name == curr_file_anchor->get_file_name().string() and opened.ts_creation == curr_file_anchor->getTsCreation()) {
            opened.file_name = CtImageEmbFile::sanitize_filename(ret_name.raw()).string();
        }
    }
    if (_use_rich_cell_of_object(curr_file_anchor)) {
        _change_in_rich_cell("Rename embedded file", [&](){
            curr_file_anchor->set_file_name(ret_name.c_str());
            curr_file_anchor->update_label_widget();
            curr_file_anchor->setTsLastSave(std::time(nullptr));
        });
        return;
    }

    _change_object("Rename embedded file", curr_file_anchor, [&](){
        curr_file_anchor->set_file_name(ret_name.c_str());
        curr_file_anchor->update_label_widget();
        curr_file_anchor->setTsLastSave(std::time(nullptr));
    });
}

void CtActions::latex_save()
{
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder = _pCtConfig->pickDirImg;
    args.curr_file_name = "";
    args.filter_name = _("PNG Image");
    args.filter_pattern = {"*.png"};

    std::string filename = CtDialogs::file_save_as_dialog(_pCtMainWin, args);
    if (filename.empty()) return;

    _pCtConfig->pickDirImg = Glib::path_get_dirname(filename);
    if (not str::endswith(filename, ".png")) filename += ".png";
    try {
       curr_latex_anchor->save(filename, "png");
    }
    catch (...) {
        CtDialogs::error_dialog(str::format(_("Write to %s Failed"), str::xml_escape(filename)), *_pCtMainWin);
    }
}

void CtActions::latex_edit()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    CtRichCell* pRichCell = _use_rich_cell_of_object(curr_latex_anchor);
    auto pTextBuffer = pRichCell ? pRichCell->get_buffer() : _curr_buffer();
    Gtk::TextIter iter_insert = pTextBuffer->get_iter_at_child_anchor(curr_latex_anchor->getTextChildAnchor());
    Gtk::TextIter iter_bound = iter_insert;
    iter_bound.forward_char();
    _latex_edit_dialog(curr_latex_anchor->get_latex_text(), iter_insert, &iter_bound, pRichCell);
}

void CtActions::latex_cut()
{
    _object_cut_or_copy(curr_latex_anchor, true/*isCut*/);
}

void CtActions::latex_copy()
{
    _object_cut_or_copy(curr_latex_anchor, false/*isCut*/);
}

void CtActions::latex_delete()
{
    _object_delete(curr_latex_anchor, "Delete LaTeX");
    curr_latex_anchor = nullptr;
}

void CtActions::image_save()
{
    // as it is now: the page can be built again while the window is open
    const Glib::RefPtr<Gdk::Pixbuf> pixbuf = curr_image_anchor->get_pixbuf();
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder = _pCtConfig->pickDirImg;
    args.curr_file_name = "";
    args.filter_name = _("PNG Image");
    args.filter_pattern = {"*.png"};

    std::string filename = CtDialogs::file_save_as_dialog(_pCtMainWin, args);
    if (filename.empty()) return;

    _pCtConfig->pickDirImg = Glib::path_get_dirname(filename);
    if (not str::endswith(filename, ".png")) filename += ".png";
    try {
        pixbuf->save(filename, "png");
    }
    catch (...) {
        CtDialogs::error_dialog(str::format(_("Write to %s Failed"), str::xml_escape(filename)), *_pCtMainWin);
    }
}

void CtActions::image_edit()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    CtRichCell* pRichCell = _use_rich_cell_of_object(curr_image_anchor);
    auto pTextBuffer = pRichCell ? pRichCell->get_buffer() : _curr_buffer();
    Gtk::TextIter iter_insert = pTextBuffer->get_iter_at_child_anchor(curr_image_anchor->getTextChildAnchor());
    Gtk::TextIter iter_bound = iter_insert;
    iter_bound.forward_char();
    _image_edit_dialog(curr_image_anchor->get_zoom_base_pixbuf(), iter_insert, &iter_bound, pRichCell, curr_image_anchor->get_orig_pixbuf());
}

void CtActions::image_cut()
{
    _object_cut_or_copy(curr_image_anchor, true/*isCut*/);
}

void CtActions::image_copy()
{
    _object_cut_or_copy(curr_image_anchor, false/*isCut*/);
}

void CtActions::image_delete()
{
    if (_use_rich_cell_of_object(curr_image_anchor)) {
        _object_delete(curr_image_anchor, "Delete image");
        curr_image_anchor = nullptr;
        return;
    }
    // Erase the anchor's range synchronously here. We must NOT route this
    // through object_set_selection(): that defers the selection to an idle
    // callback which captures the anchor and calls get_iter_at_child_anchor()
    // on it — by the time the idle fires the anchor is already erased, which
    // trips gtk's '!gtk_text_child_anchor_get_deleted' assertion and crashes.
    Gtk::TextIter iter_obj = _curr_buffer()->get_iter_at_child_anchor(
        curr_image_anchor->getTextChildAnchor());
    Gtk::TextIter iter_bound = iter_obj;
    iter_bound.forward_char();
    _curr_buffer()->erase(iter_obj, iter_bound);
    curr_image_anchor = nullptr;
    _pCtMainWin->get_text_view().mm().grab_focus();
}

void CtActions::image_link_edit()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    _link_entry = CtLinkEntry();
    if (curr_image_anchor->get_link().empty()) {
        _link_entry.type = CtLinkType::Webs; // default value
    }
    else if (not _links_entries_pre_dialog(curr_image_anchor->get_link(), _link_entry)) {
        return;
    }
    CtTreeIter sel_tree_iter = _pCtMainWin->get_tree_store().get_node_from_node_id(_link_entry.node_id);
    if (not CtDialogs::link_handle_dialog(*_pCtMainWin, _("Insert/Edit Link"), sel_tree_iter, _link_entry)) {
        return;
    }
    Glib::ustring property_value = CtMiscUtil::get_link_property_from_entry(_link_entry);
    if (not property_value.empty()) {
        _image_link_set(property_value, "Edit image link");
    }
}

void CtActions::_image_link_set(const Glib::ustring& link, const char* description)
{
    auto f_set = [&](){
        curr_image_anchor->set_link(link);
        curr_image_anchor->update_label_widget();
    };
    if (_use_rich_cell_of_object(curr_image_anchor)) {
        _change_in_rich_cell(description, f_set);
        return;
    }
    f_set();
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::image_link_dismiss()
{
    if (not _is_curr_node_not_read_only_or_error()) return;
    _image_link_set("", "Dismiss image link");
}

#ifdef HAVE_NCNN
void CtActions::image_ocr()
{
    if (not curr_image_anchor) return;
    auto* pOcr = _pCtMainWin->get_ocr_manager_or_tell();
    if (not pOcr) return;
    pOcr->enqueue(curr_image_anchor->get_raw_blob(),
                  _pCtMainWin->curr_tree_iter().get_node_id(),
                  curr_image_anchor,
                  true/*priority*/);
    const size_t total = pOcr->total_enqueued();
    _pCtMainWin->get_status_bar().ocrLabel.set_markup(
        Glib::ustring::compose(" <small>OCR: %1/%2</small> ",
                               total - pOcr->pending_count(), total));
    _pCtMainWin->get_status_bar().ocrLabel.show();
}

void CtActions::ocr_all_images()
{
    auto* pOcr = _pCtMainWin->get_ocr_manager_or_tell();
    if (not pOcr) return;
    pOcr->enqueue_all_missing(_pCtMainWin->get_tree_store());
    const size_t total = pOcr->total_enqueued();
    if (pOcr->pending_count() > 0) {
        _pCtMainWin->get_status_bar().ocrLabel.set_markup(
            Glib::ustring::compose(" <small>OCR: %1/%2</small> ",
                                   total - pOcr->pending_count(), total));
        _pCtMainWin->get_status_bar().ocrLabel.show();
    }
}

void CtActions::reocr_all_images()
{
    auto* pOcr = _pCtMainWin->get_ocr_manager_or_tell();
    if (not pOcr) return;
    pOcr->enqueue_all(_pCtMainWin->get_tree_store());
    const size_t total = pOcr->total_enqueued();
    if (pOcr->pending_count() > 0) {
        _pCtMainWin->get_status_bar().ocrLabel.set_markup(
            Glib::ustring::compose(" <small>OCR: %1/%2</small> ",
                                   total - pOcr->pending_count(), total));
        _pCtMainWin->get_status_bar().ocrLabel.show();
    }
}
#endif

void CtActions::toggle_show_hide_main_window()
{
#if GTKMM_MAJOR_VERSION >= 4
    _pCtMainWin->emit_app_show_hide_main_win();
#else
    _pCtMainWin->signal_app_show_hide_main_win();
#endif
}

void CtActions::link_clicked(const Glib::ustring& tag_property_value, bool from_wheel)
{
    spdlog::debug("link_clicked: tag='{}' from_wheel={}", tag_property_value.raw(), from_wheel);
    CtLinkEntry link_entry = CtMiscUtil::get_link_entry_from_property(tag_property_value);
    if (CtLinkType::Webs == link_entry.type) { // link to webpage
        Glib::ustring clean_weblink = str::replace(link_entry.webs, "amp;", "");
        if (_pCtConfig->weblinkCustomOn) {
            fs::open_custom_action(_pCtConfig->weblinkCustomAct, clean_weblink.raw());
        }
        else {
            fs::open_weblink(clean_weblink);
        }
    }
    else if (CtLinkType::File == link_entry.type) { // link to file
        fs::path filepath = fs::path{link_entry.file}.string_native();
        if (filepath.is_relative()) filepath = fs::canonical(filepath, _pCtMainWin->get_ct_storage()->get_file_path().parent_path());
        if (from_wheel) {
            filepath = filepath.parent_path();
            if (not fs::is_directory(filepath)) {
                CtDialogs::error_dialog(str::format(_("The Folder Link '%s' is Not Valid."), str::xml_escape(filepath.string())), *_pCtMainWin);
                return;
            }
            fs::open_folderpath(filepath, _pCtConfig);
        }
        else {
            if (not Glib::file_test(filepath.string(), Glib::FILE_TEST_IS_REGULAR)) {
                CtDialogs::error_dialog(str::format(_("The File Link '%s' is Not Valid."), str::xml_escape(filepath.string())), *_pCtMainWin);
                return;
            }
            fs::open_filepath(filepath, true, _pCtConfig);
        }
    }
    else if (CtLinkType::Fold == link_entry.type) { // link to folder
        fs::path folderpath = fs::path{link_entry.fold}.string_native();
        if (folderpath.is_relative()) folderpath = fs::canonical(folderpath, _pCtMainWin->get_ct_storage()->get_file_path().parent_path());
        if (from_wheel) {
            folderpath = Glib::path_get_dirname(folderpath.string());
        }
        if (not fs::is_directory(folderpath)) {
            CtDialogs::error_dialog(str::format(_("The Folder Link '%s' is Not Valid"), str::xml_escape(folderpath.string())), *_pCtMainWin);
            return;
        }
        fs::open_folderpath(folderpath, _pCtConfig);
    }
    else if (CtLinkType::Node == link_entry.type) { // link to a tree node
        CtTreeIter tree_iter = _pCtMainWin->get_tree_store().get_node_from_node_id(link_entry.node_id);
        if (not tree_iter) {
            CtDialogs::error_dialog(str::format(_("The Link Refers to a Node that Does Not Exist Anymore (Id = %s)"), std::to_string(link_entry.node_id)), *_pCtMainWin);
            return;
        }
        _pCtMainWin->get_tree_view().set_cursor_safe(tree_iter);
        auto& textView = _pCtMainWin->get_text_view().mm();
        textView.grab_focus();
        #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        textView.get_window(Gtk::TEXT_WINDOW_TEXT)->set_cursor(Gdk::Cursor::create(textView.get_display(), Gdk::XTERM));
        #endif
        textView.set_tooltip_text("");
        if (not link_entry.anch.empty()) {
            current_node_scroll_to_anchor(link_entry.anch);
        }
    }
    else {
        CtDialogs::error_dialog(str::format("Tag Name Not Recognized! (%s)", str::xml_escape(tag_property_value)), *_pCtMainWin);
    }
}

void CtActions::current_node_scroll_to_anchor(Glib::ustring anchor_name)
{
    spdlog::debug("current_node_scroll_to_anchor: name='{}'", anchor_name.raw());
    if (not _is_there_selected_node_or_error()) return;

    CtImageAnchor* imageAnchor = nullptr;
    CtTableRich* ownerTable = nullptr;  // non-null when anchor is inside a rich table cell
    size_t anchorRow = 0, anchorCol = 0;
    int anchorCellOffset = 0;
    for (auto& widget : _pCtMainWin->curr_tree_iter().get_anchored_widgets_fast()) {
        if (auto anchor = dynamic_cast<CtImageAnchor*>(widget)) {
            if (anchor->get_anchor_name() == anchor_name) {
                imageAnchor = anchor;
            }
        }
        // Also search inside rich table cells
        if (not imageAnchor and CtAnchWidgType::TableRich == widget->get_type()) {
            auto* pTable = dynamic_cast<CtTableRich*>(widget);
            for (size_t r = 0; r < pTable->get_num_rows() and not imageAnchor; ++r) {
                for (size_t c = 0; c < pTable->get_num_columns() and not imageAnchor; ++c) {
                    for (auto* emb : pTable->getRichCell(r, c)->getEmbeddedWidgets()) {
                        if (auto anchor = dynamic_cast<CtImageAnchor*>(emb)) {
                            if (anchor->get_anchor_name() == anchor_name) {
                                imageAnchor = anchor;
                                ownerTable = pTable;
                                anchorRow = r;
                                anchorCol = c;
                                anchorCellOffset = anchor->getOffset();
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    if (not imageAnchor) {
        spdlog::debug("  anchor '{}' NOT found", anchor_name.raw());
        if (anchor_name.size() > (size_t)CtConst::MAX_TOOLTIP_LINK_CHARS) {
            anchor_name = anchor_name.substr(0, (size_t)CtConst::MAX_TOOLTIP_LINK_CHARS) + "...";
        }
        CtDialogs::warning_dialog(str::format(_("No anchor named '%s' found"), str::xml_escape(anchor_name)), *_pCtMainWin);
    }
    else if (ownerTable) {
        // Anchor is inside a rich table cell — scroll main view to table, then focus the cell
        Gtk::TextIter iter_table = _curr_buffer()->get_iter_at_child_anchor(ownerTable->getTextChildAnchor());
        spdlog::debug("  anchor found in table row={} col={} cellOffset={}, table at main offset={}",
                      anchorRow, anchorCol, anchorCellOffset, iter_table.get_offset());
        _pCtMainWin->get_text_view().set_selection_at_offset_n_delta(iter_table.get_offset(), 1);
        // Focus the cell containing the anchor and place cursor at anchor position
        CtRichCell* pCell = ownerTable->getRichCell(anchorRow, anchorCol);
        auto cellBuf = pCell->get_buffer();
        auto anchorChildRef = imageAnchor->getTextChildAnchor();
        if (anchorChildRef and not anchorChildRef->get_deleted()) {
            Gtk::TextIter iterAnchorInCell = cellBuf->get_iter_at_child_anchor(anchorChildRef);
            cellBuf->place_cursor(iterAnchorInCell);
        }
        pCell->get_text_view().mm().grab_focus();
    }
    else {
        // Anchor is in the main node buffer — scroll to it directly
        Gtk::TextIter iter_anchor = _curr_buffer()->get_iter_at_child_anchor(imageAnchor->getTextChildAnchor());
        spdlog::debug("  anchor found at node level, offset={}", iter_anchor.get_offset());
        _pCtMainWin->get_text_view().set_selection_at_offset_n_delta(iter_anchor.get_offset(), 1);
    }
}

// Leave a table or codebox of the page before it is removed, and place the cursor of the page on it.
// With the focus still inside, removing it would make its focus-out read the page in the middle of the change.
Gtk::TextIter CtActions::_leave_object(CtAnchoredWidget* pObject)
{
    _pCtMainWin->get_text_view().mm().grab_focus();
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge and pBridge->isActive()) pBridge->endWidgetEdit();
    _curr_buffer()->place_cursor(_curr_buffer()->get_iter_at_child_anchor(pObject->getTextChildAnchor()));
    return _curr_buffer()->get_iter_at_child_anchor(pObject->getTextChildAnchor());
}

void CtActions::_leave_and_erase_object(CtAnchoredWidget* pObject)
{
    Gtk::TextIter iter = _leave_object(pObject);
    Gtk::TextIter iter_b = iter;
    iter_b.forward_char();
    _curr_buffer()->erase_interactive(iter, iter_b, _pCtMainWin->get_text_view().mm().get_editable());
}

void CtActions::codebox_cut()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    Gtk::TextIter iter = _curr_buffer()->get_iter_at_child_anchor(curr_codebox_anchor->getTextChildAnchor());
    Gtk::TextIter iter_b = iter;
    iter_b.forward_char();
    _curr_buffer()->select_range(iter, iter_b);
    g_signal_emit_by_name(G_OBJECT(_pCtMainWin->get_text_view().gobj()), "cut-clipboard");
}

void CtActions::codebox_copy()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    Gtk::TextIter iter = _curr_buffer()->get_iter_at_child_anchor(curr_codebox_anchor->getTextChildAnchor());
    Gtk::TextIter iter_b = iter;
    iter_b.forward_char();
    _curr_buffer()->select_range(iter, iter_b);
    g_signal_emit_by_name(G_OBJECT(_pCtMainWin->get_text_view().gobj()), "copy-clipboard");
}

void CtActions::codebox_copy_content()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    Glib::RefPtr<Gtk::TextBuffer> pBuffer = curr_codebox_anchor->get_buffer();
    pBuffer->select_range(pBuffer->begin(), pBuffer->end());
    g_signal_emit_by_name(G_OBJECT(curr_codebox_anchor->get_text_view().gobj()), "copy-clipboard");
}

void CtActions::codebox_delete()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;

    // one undo step
    auto pBridge = _pCtMainWin->get_command_bridge();
    gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
    if (pBridge && pBridge->isActive()) {
        pBridge->beginCut(nodeId);
    }

    _leave_and_erase_object(curr_codebox_anchor);
    curr_codebox_anchor = nullptr;

    if (pBridge && pBridge->isActive()) {
        pBridge->endCut();
    }
}

void CtActions::codebox_delete_keeping_text()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    Glib::ustring content = curr_codebox_anchor->get_text_content();

    // one undo step
    auto pBridge = _pCtMainWin->get_command_bridge();
    gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
    if (pBridge && pBridge->isActive()) {
        pBridge->beginCut(nodeId);
    }

    _leave_and_erase_object(curr_codebox_anchor);
    curr_codebox_anchor = nullptr;
    _curr_buffer()->insert_at_cursor(content);

    if (pBridge && pBridge->isActive()) {
        pBridge->endCut();
    }
}

void CtActions::codebox_change_properties()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    _pCtConfig->codeboxWidth = curr_codebox_anchor->get_frame_width();
    _pCtConfig->codeboxWidthPixels = curr_codebox_anchor->get_width_in_pixels();
    _pCtConfig->codeboxHeight = curr_codebox_anchor->get_frame_height();
    _pCtConfig->codeboxLineNum = curr_codebox_anchor->get_show_line_numbers();
    _pCtConfig->codeboxMatchBra = curr_codebox_anchor->get_highlight_brackets();
    _pCtConfig->codeboxSynHighl = curr_codebox_anchor->get_syntax_highlighting();
    _pCtConfig->codeboxDlgAutoResizeH = CtCodebox::auto_resize_to_int(curr_codebox_anchor->get_auto_resize_h_opt());
    _pCtConfig->codeboxDlgAutoResizeW = CtCodebox::auto_resize_to_int(curr_codebox_anchor->get_auto_resize_w_opt());

    if (not CtDialogs::codeboxhandle_dialog(_pCtMainWin, _("Edit CodeBox"),
            curr_codebox_anchor->getTsCreation(), curr_codebox_anchor->getTsLastSave())) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    const int widgetOffset = curr_codebox_anchor->getOffset();
    CtWidgetDesc oldDesc;
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);
    }

    curr_codebox_anchor->set_syntax_highlighting(_pCtConfig->codeboxSynHighl,
                                                 _pCtMainWin->get_language_manager());
    curr_codebox_anchor->update_toolbar_buttons();
    curr_codebox_anchor->set_width_in_pixels(_pCtConfig->codeboxWidthPixels);
    curr_codebox_anchor->set_width_height((int)_pCtConfig->codeboxWidth, (int)_pCtConfig->codeboxHeight);
    curr_codebox_anchor->set_show_line_numbers(_pCtConfig->codeboxLineNum);
    curr_codebox_anchor->set_highlight_brackets(_pCtConfig->codeboxMatchBra);
    curr_codebox_anchor->set_auto_resize(CtCodebox::auto_resize_from_int(_pCtConfig->codeboxDlgAutoResizeH),
                                         CtCodebox::auto_resize_from_int(_pCtConfig->codeboxDlgAutoResizeW));
    curr_codebox_anchor->setTsLastSave(std::time(nullptr));

    if (pBridge && pBridge->isActive()) {
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        auto newDesc = extractWidgetDesc(curr_codebox_anchor, widgetOffset);
        if (!(oldDesc == newDesc)) {
            pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Edit codebox properties");
        }
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::_exec_code(const bool is_all)
{
    if (not _is_there_selected_node_or_error()) return;

    std::string code_type;
    Glib::ustring code_val;
    auto proof = _get_text_view_n_buffer_codebox_proof();
    auto text_buffer = proof.text_view->get_buffer();
    if (CtConst::PLAIN_TEXT_ID == proof.syntax_highl ||
        CtConst::RICH_TEXT_ID == proof.syntax_highl ||
        CtConst::TABLE_CELL_TEXT_ID == proof.syntax_highl)
    {
        code_type = "sh";
    }
    else {
        code_type = proof.syntax_highl;
    }
    if (is_all) {
        code_val = text_buffer->begin().get_text(text_buffer->end());
    }
    else {
        if (text_buffer->get_has_selection()) {
            Gtk::TextIter iter_start, iter_end;
            text_buffer->get_selection_bounds(iter_start, iter_end);
            code_val = text_buffer->get_text(iter_start, iter_end);
        }
        else {
            CtTextRange range = CtList{_pCtConfig, text_buffer}.get_paragraph_iters();
            code_val = text_buffer->get_text(range.iter_start, range.iter_end);
        }
    }
    std::string binary_cmd = CtPrefDlg::get_code_exec_type_cmd(_pCtMainWin, code_type);
    if (binary_cmd.empty()) {
        CtDialogs::warning_dialog(str::format(_("You must associate a command to '%s'.\nDo so in the Preferences Dialog."), str::xml_escape(code_type)), *_pCtMainWin);
        return;
    }
    std::string code_type_ext = CtPrefDlg::get_code_exec_ext(_pCtMainWin, code_type);
    Glib::ustring code_exec_term = CtPrefDlg::get_code_exec_term_run(_pCtMainWin);

    fs::path filepath_src_tmp = _pCtMainWin->get_ct_tmp()->getHiddenFilePath("exec_code." + code_type_ext);
    fs::path filepath_bin_tmp = _pCtMainWin->get_ct_tmp()->getHiddenFilePath("exec_code.exe");
    const bool using_tmp_src{std::string::npos != binary_cmd.find(CtConst::CODE_EXEC_TMP_SRC)};
    if (using_tmp_src) {
        binary_cmd = str::replace(binary_cmd, CtConst::CODE_EXEC_TMP_SRC, filepath_src_tmp.string());
    }
    else {
        binary_cmd = str::replace(binary_cmd, CtConst::CODE_EXEC_CODE_TXT, code_val.raw());
    }
    binary_cmd = str::replace(binary_cmd, CtConst::CODE_EXEC_TMP_BIN, filepath_bin_tmp.string());

    if (_pCtConfig->codeExecConfirm and not CtDialogs::exec_code_confirm_dialog(*_pCtMainWin, code_type, code_val)) {
        return;
    }

#if !defined(HAVE_VTE)
    if (_pCtConfig->codeExecVte) {
        _pCtConfig->codeExecVte = false;
    }
#endif // !HAVE_VTE

    Glib::ustring terminal_cmd;
    if (not _pCtConfig->codeExecVte) {
        terminal_cmd = str::replace(code_exec_term, CtConst::CODE_EXEC_COMMAND, binary_cmd);
    }

#if !defined(_WIN32)
    if (not _pCtConfig->codeExecVte) {
        static bool xterm_verified{false};
        if (not xterm_verified and str::startswith(terminal_cmd, "xterm ")) {
            const int status = std::system("xterm -version");
            if (WEXITSTATUS(status) != 0) {
                CtDialogs::error_dialog(_("Install the package 'xterm' or configure a different terminal in the Preferences Dialog."), *_pCtMainWin);
                return;
            }
            xterm_verified = true;
        }
    }
#endif // !_WIN32

    if (using_tmp_src) {
        g_file_set_contents(filepath_src_tmp.c_str(), code_val.c_str(), (gssize)code_val.bytes(), nullptr);
    }

    if (_pCtConfig->codeExecVte) {
        binary_cmd += "\n";
        _pCtMainWin->exec_in_vte(binary_cmd);
    }
    else {
        const int retVal = std::system(terminal_cmd.c_str());
        if (retVal != 0) spdlog::error("system({}) returned {}", terminal_cmd.raw(), retVal);
    }
}

void CtActions::codebox_load_from_file()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder = _pCtConfig->pickDirCbox;

    std::string filepath = CtDialogs::file_select_dialog(_pCtMainWin, args);
    if (filepath.empty()) return;
    _pCtConfig->pickDirCbox = Glib::path_get_dirname(filepath);

    std::string buffer = Glib::file_get_contents(filepath);
    curr_codebox_anchor->get_buffer()->set_text(buffer);
}

void CtActions::codebox_save_to_file()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder=_pCtConfig->pickDirCbox;

    std::string filepath = CtDialogs::file_save_as_dialog(_pCtMainWin, args);
    if (filepath.empty()) return;
    _pCtConfig->pickDirCbox = Glib::path_get_dirname(filepath);

    Glib::ustring text = curr_codebox_anchor->get_text_content();
    CtMiscUtil::text_file_set_contents_add_cr_on_win(filepath, text);
}

void CtActions::codebox_increase_width()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) return;
    int prevFrameWidth = curr_codebox_anchor->get_frame_width();
    if (curr_codebox_anchor->get_width_in_pixels()) {
        if (_pCtConfig->codeboxAutoResizeW and prevFrameWidth < curr_codebox_anchor->get_text_view().mm().get_allocated_width() ) {
            prevFrameWidth = curr_codebox_anchor->get_text_view().mm().get_allocated_width();
        }
        curr_codebox_anchor->set_width_height(prevFrameWidth + CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX, 0);
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
    }
    else {
        if (prevFrameWidth + CtCodebox::CB_WIDTH_HEIGHT_STEP_PERC < 100) {
            curr_codebox_anchor->set_width_height(prevFrameWidth + CtCodebox::CB_WIDTH_HEIGHT_STEP_PERC, 0);
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
        }
    }
}

void CtActions::codebox_decrease_width()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) return;
    if (curr_codebox_anchor->get_width_in_pixels()) {
        if (curr_codebox_anchor->get_frame_width() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX >= CtCodebox::CB_WIDTH_LIMIT_MIN) {
            curr_codebox_anchor->set_width_height(curr_codebox_anchor->get_frame_width() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX, 0);
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
        }
    }
    else {
        if (curr_codebox_anchor->get_frame_width() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PERC >= CtCodebox::CB_WIDTH_HEIGHT_STEP_PERC) {
            curr_codebox_anchor->set_width_height(curr_codebox_anchor->get_frame_width() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PERC, 0);
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
        }
    }
}

void CtActions::codebox_increase_height()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) return;
    int prevFrameHeight = curr_codebox_anchor->get_frame_height();
    if (_pCtConfig->codeboxAutoResizeH and prevFrameHeight < curr_codebox_anchor->get_text_view().mm().get_allocated_height() ) {
        prevFrameHeight = curr_codebox_anchor->get_text_view().mm().get_allocated_height();
    }
    curr_codebox_anchor->set_width_height(0, prevFrameHeight + CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX);
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
}

void CtActions::codebox_decrease_height()
{
    if (not _is_there_anch_widg_selection_or_error('c')) return;
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) return;
    if (curr_codebox_anchor->get_frame_height() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX >= CtCodebox::CB_HEIGHT_LIMIT_MIN) {
        curr_codebox_anchor->set_width_height(0, curr_codebox_anchor->get_frame_height() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX);
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
    }
}

void CtActions::table_cut()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    Gtk::TextIter iter = _leave_object(curr_table_anchor);
    Gtk::TextIter iter_b = iter;
    iter_b.forward_char();
    _curr_buffer()->select_range(iter, iter_b);
    curr_table_anchor = nullptr;
    g_signal_emit_by_name(G_OBJECT(_pCtMainWin->get_text_view().gobj()), "cut-clipboard");
}

void CtActions::table_copy()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    Gtk::TextIter iter = _curr_buffer()->get_iter_at_child_anchor(curr_table_anchor->getTextChildAnchor());
    Gtk::TextIter iter_b = iter;
    iter_b.forward_char();
    _curr_buffer()->select_range(iter, iter_b);
    g_signal_emit_by_name(G_OBJECT(_pCtMainWin->get_text_view().gobj()), "copy-clipboard");
}

void CtActions::table_delete()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    _leave_object(curr_table_anchor); // the text typed in the cell is its own undo step
    auto pBridge = _pCtMainWin->get_command_bridge();
    const bool isTracking = pBridge and pBridge->isActive();
    const gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
    if (isTracking) {
        pBridge->endTextEditSession();
        pBridge->beginTextEditSession(nodeId);
    }
    _leave_and_erase_object(curr_table_anchor);
    curr_table_anchor = nullptr;
    if (isTracking) {
        pBridge->endTextEditSession();
        pBridge->beginTextEditSession(nodeId);
    }
}

void CtActions::table_column_add()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->column_add(curr_table_anchor->current_column());

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Add table column");
    }
    else {
        curr_table_anchor->column_add(curr_table_anchor->current_column());
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_column_cut()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    table_column_copy();
    table_column_delete();
}

void CtActions::table_column_copy()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;

    const size_t curr_col = curr_table_anchor->current_column();

    // Rich table: preserve formatting by building a CtTableRich for the clipboard.
    if (auto* pSrcRich = dynamic_cast<CtTableRich*>(curr_table_anchor)) {
        const size_t num_rows = pSrcRich->get_num_rows();
        std::vector<std::vector<CtCellContent>> richData;
        richData.reserve(num_rows);
        for (size_t r = 0; r < num_rows; ++r) {
            richData.push_back({pSrcRich->getRichCell(r, curr_col)->extractContent()});
        }
        CtTableColWidths col_widths{curr_table_anchor->get_col_width()};
        auto* pNewRich = new CtTableRich{
            _pCtMainWin, richData, curr_table_anchor->get_col_width_default(),
            0/*charOffset*/, CtConst::TAG_PROP_VAL_LEFT, col_widths};

        // Carry over per-cell style entries for the selected column,
        // re-indexed to column 0 in the temp table.
        const CtTableStyle& srcStyle = pSrcRich->getTableStyle();
        CtTableStyle dstStyle;
        dstStyle.borderWidth = srcStyle.borderWidth;
        dstStyle.borderColor = srcStyle.borderColor;
        dstStyle.tableBgColor = srcStyle.tableBgColor;
        dstStyle.borderSeqCounter = srcStyle.borderSeqCounter;
        auto copyColEntries = [&](const auto& srcMap, auto& dstMap) {
            for (const auto& [key, val] : srcMap) {
                if (key.second == curr_col) dstMap[{key.first, 0}] = val;
            }
        };
        copyColEntries(srcStyle.cellBgColors,      dstStyle.cellBgColors);
        copyColEntries(srcStyle.cellBorderWidths,  dstStyle.cellBorderWidths);
        copyColEntries(srcStyle.cellBorderColors,  dstStyle.cellBorderColors);
        copyColEntries(srcStyle.cellBorderSeq,     dstStyle.cellBorderSeq);
        copyColEntries(srcStyle.cellHAlign,        dstStyle.cellHAlign);
        copyColEntries(srcStyle.cellVAlign,        dstStyle.cellVAlign);
        copyColEntries(srcStyle.cellWrap,          dstStyle.cellWrap);
        pNewRich->setTableStyle(dstStyle);

        CtClipboard{_pCtMainWin}.table_column_to_clipboard(pNewRich);
        delete pNewRich;
        return;
    }

    // Heavy / Light: extract plain strings and build a heavy/light temp table.
    std::vector<std::vector<Glib::ustring>> string_rows;
    curr_table_anchor->write_strings_matrix(string_rows);

    const size_t num_rows = string_rows.size();

    // Build single-column matrix with current column
    std::vector<std::vector<Glib::ustring>> new_rows;
    for (size_t r = 0; r < num_rows; ++r) {
        new_rows.push_back(std::vector<Glib::ustring>{string_rows[r][curr_col]});
    }

    // Create CtTableMatrix from string matrix
    const bool is_light = curr_table_anchor->get_is_light();
    CtTableMatrix tbl_matrix;
    void* pCell{nullptr};
    for (const auto& row : new_rows) {
        CtTableRow tbl_row;
        for (const auto& cell : row) {
            if (is_light) {
                pCell = new Glib::ustring{cell};
            }
            else {
                pCell = new CtTextCell{_pCtMainWin, cell, CtConst::TABLE_CELL_TEXT_ID};
            }
            tbl_row.emplace_back(pCell);
        }
        tbl_matrix.emplace_back(tbl_row);
    }

    // Create temporary table and copy to clipboard
    CtTableColWidths col_widths{curr_table_anchor->get_col_width()};
    CtTableCommon* new_table = is_light ?
        static_cast<CtTableCommon*>(new CtTableLight{
            _pCtMainWin, tbl_matrix, curr_table_anchor->get_col_width_default(),
            0/*charOffset*/, CtConst::TAG_PROP_VAL_LEFT, col_widths}) :
        static_cast<CtTableCommon*>(new CtTableHeavy{
            _pCtMainWin, tbl_matrix, curr_table_anchor->get_col_width_default(),
            0/*charOffset*/, CtConst::TAG_PROP_VAL_LEFT, col_widths});

    CtClipboard{_pCtMainWin}.table_column_to_clipboard(new_table);
    delete new_table;
}

void CtActions::table_column_paste()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    curr_table_anchor->exit_cell_edit();
    CtClipboard{_pCtMainWin}.table_column_paste(curr_table_anchor);
    curr_table_anchor->grab_focus();
}

void CtActions::table_column_delete()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->column_delete(curr_table_anchor->current_column());

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Delete table column");
    }
    else {
        curr_table_anchor->column_delete(curr_table_anchor->current_column());
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_column_left()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->column_move_left(curr_table_anchor->current_column(), false/*from_move_right*/);

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Move table column left");
    }
    else {
        curr_table_anchor->column_move_left(curr_table_anchor->current_column(), false/*from_move_right*/);
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_column_right()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->column_move_right(curr_table_anchor->current_column());

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Move table column right");
    }
    else {
        curr_table_anchor->column_move_right(curr_table_anchor->current_column());
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_column_increase_width()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->set_col_width(curr_table_anchor->get_col_width() + CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX);

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Increase table column width");
    }
    else {
        curr_table_anchor->set_col_width(curr_table_anchor->get_col_width() + CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX);
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_column_decrease_width()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) return;
    if (curr_table_anchor->get_col_width() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX >= CtCodebox::CB_WIDTH_LIMIT_MIN) {
        auto pBridge = _pCtMainWin->get_command_bridge();
        if (pBridge && pBridge->isActive()) {
            pBridge->endTextEditSession();
            gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
            int widgetOffset = curr_table_anchor->getOffset();
            auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

            curr_table_anchor->set_col_width(curr_table_anchor->get_col_width() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX);

            curr_table_anchor->setTsLastSave(std::time(nullptr));
            auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
            pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Decrease table column width");
        }
        else {
            curr_table_anchor->set_col_width(curr_table_anchor->get_col_width() - CtCodebox::CB_WIDTH_HEIGHT_STEP_PIX);
        }
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
    }
}

void CtActions::table_row_add()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->row_add(curr_table_anchor->current_row());

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Add table row");
    }
    else {
        curr_table_anchor->row_add(curr_table_anchor->current_row());
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_row_cut()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    table_row_copy();
    table_row_delete();
}

void CtActions::table_row_copy()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;

    const size_t curr_row = curr_table_anchor->current_row();

    // Rich table: preserve formatting by building a CtTableRich for the clipboard.
    if (auto* pSrcRich = dynamic_cast<CtTableRich*>(curr_table_anchor)) {
        const size_t num_cols = pSrcRich->get_num_columns();
        // Single-row matrix containing only the selected row's content.
        // CtTableRich treats _tableMatrix[0] as the header row, so this row
        // becomes both header and only data row of the temp clipboard table.
        // This means: (a) Ctrl+V into the document body inserts a 1-row table
        // widget, and (b) Edit > Paste Row into a rich table pastes exactly
        // the selected row (the rich-rich paste path knows to read row 0).
        std::vector<std::vector<CtCellContent>> richData(1);
        richData[0].reserve(num_cols);
        for (size_t c = 0; c < num_cols; ++c) {
            richData[0].push_back(pSrcRich->getRichCell(curr_row, c)->extractContent());
        }
        CtTableColWidths col_widths = curr_table_anchor->get_col_widths();
        auto* pNewRich = new CtTableRich{
            _pCtMainWin, richData, curr_table_anchor->get_col_width_default(),
            0/*charOffset*/, CtConst::TAG_PROP_VAL_LEFT, col_widths};

        // Carry over per-cell style entries from the selected row, re-indexed
        // to row 0 of the temp clipboard table.
        const CtTableStyle& srcStyle = pSrcRich->getTableStyle();
        CtTableStyle dstStyle;
        dstStyle.borderWidth = srcStyle.borderWidth;
        dstStyle.borderColor = srcStyle.borderColor;
        dstStyle.tableBgColor = srcStyle.tableBgColor;
        dstStyle.borderSeqCounter = srcStyle.borderSeqCounter;
        auto copyRowEntries = [&](const auto& srcMap, auto& dstMap) {
            for (const auto& [key, val] : srcMap) {
                if (key.first == curr_row) {
                    dstMap[{0, key.second}] = val;
                }
            }
        };
        copyRowEntries(srcStyle.cellBgColors,      dstStyle.cellBgColors);
        copyRowEntries(srcStyle.cellBorderWidths,  dstStyle.cellBorderWidths);
        copyRowEntries(srcStyle.cellBorderColors,  dstStyle.cellBorderColors);
        copyRowEntries(srcStyle.cellBorderSeq,     dstStyle.cellBorderSeq);
        copyRowEntries(srcStyle.cellHAlign,        dstStyle.cellHAlign);
        copyRowEntries(srcStyle.cellVAlign,        dstStyle.cellVAlign);
        copyRowEntries(srcStyle.cellWrap,          dstStyle.cellWrap);
        pNewRich->setTableStyle(dstStyle);

        CtClipboard{_pCtMainWin}.table_row_to_clipboard(pNewRich);
        delete pNewRich;
        return;
    }

    // Heavy / Light: extract plain strings and build a heavy/light temp table.
    std::vector<std::vector<Glib::ustring>> string_rows;
    curr_table_anchor->write_strings_matrix(string_rows);

    // Build matrix with header row (row 0) and current row
    std::vector<std::vector<Glib::ustring>> new_rows;
    new_rows.push_back(string_rows[0]); // Header row
    new_rows.push_back(string_rows[curr_row]); // Current row

    // Create CtTableMatrix from string matrix
    const bool is_light = curr_table_anchor->get_is_light();
    CtTableMatrix tbl_matrix;
    void* pCell{nullptr};
    for (const auto& row : new_rows) {
        CtTableRow tbl_row;
        for (const auto& cell : row) {
            if (is_light) {
                pCell = new Glib::ustring{cell};
            }
            else {
                pCell = new CtTextCell{_pCtMainWin, cell, CtConst::TABLE_CELL_TEXT_ID};
            }
            tbl_row.emplace_back(pCell);
        }
        tbl_matrix.emplace_back(tbl_row);
    }

    // Create temporary table and copy to clipboard
    CtTableColWidths col_widths = curr_table_anchor->get_col_widths();
    CtTableCommon* new_table = is_light ?
        static_cast<CtTableCommon*>(new CtTableLight{
            _pCtMainWin, tbl_matrix, curr_table_anchor->get_col_width_default(),
            0/*charOffset*/, CtConst::TAG_PROP_VAL_LEFT, col_widths}) :
        static_cast<CtTableCommon*>(new CtTableHeavy{
            _pCtMainWin, tbl_matrix, curr_table_anchor->get_col_width_default(),
            0/*charOffset*/, CtConst::TAG_PROP_VAL_LEFT, col_widths});

    CtClipboard{_pCtMainWin}.table_row_to_clipboard(new_table);
    delete new_table;
}

void CtActions::table_row_paste()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    curr_table_anchor->exit_cell_edit();
    CtClipboard{_pCtMainWin}.table_row_paste(curr_table_anchor);
    curr_table_anchor->grab_focus();
}

void CtActions::table_row_delete()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->row_delete(curr_table_anchor->current_row());

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Delete table row");
    }
    else {
        curr_table_anchor->row_delete(curr_table_anchor->current_row());
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_row_up()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->row_move_up(curr_table_anchor->current_row(), false/*from_move_down*/);

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Move table row up");
    }
    else {
        curr_table_anchor->row_move_up(curr_table_anchor->current_row(), false/*from_move_down*/);
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_row_down()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        curr_table_anchor->row_move_down(curr_table_anchor->current_row());

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Move table row down");
    }
    else {
        curr_table_anchor->row_move_down(curr_table_anchor->current_row());
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_rows_sort_descending()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        if (curr_table_anchor->row_sort_desc()) {
            curr_table_anchor->setTsLastSave(std::time(nullptr));
            auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
            pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Sort table rows descending");
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
        }
    }
    else {
        if (curr_table_anchor->row_sort_desc()) {
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
        }
    }
}

void CtActions::table_rows_sort_ascending()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        if (curr_table_anchor->row_sort_asc()) {
            curr_table_anchor->setTsLastSave(std::time(nullptr));
            auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
            pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Sort table rows ascending");
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
        }
    }
    else {
        if (curr_table_anchor->row_sort_asc()) {
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
        }
    }
}

void CtActions::_table_cell_set_halign(const std::string& halign)
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) return;
    if (curr_table_anchor->get_type() != CtAnchWidgType::TableRich) return;

    const size_t row = curr_table_anchor->current_row();
    const size_t col = curr_table_anchor->current_column();

    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
        int widgetOffset = curr_table_anchor->getOffset();
        auto oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);

        CtTableStyle style = curr_table_anchor->getTableStyle();
        style.cellHAlign[{row, col}] = halign;
        curr_table_anchor->setTableStyle(style);

        curr_table_anchor->setTsLastSave(std::time(nullptr));
        auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
        pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Set cell align " + halign);
    }
    else {
        CtTableStyle style = curr_table_anchor->getTableStyle();
        style.cellHAlign[{row, col}] = halign;
        curr_table_anchor->setTableStyle(style);
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtActions::table_cell_align_left()   { _table_cell_set_halign("left"); }
void CtActions::table_cell_align_center() { _table_cell_set_halign("center"); }
void CtActions::table_cell_align_right()  { _table_cell_set_halign("right"); }

void CtActions::table_edit_properties()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _is_curr_node_not_read_only_or_error()) return;
    _pCtConfig->tableColWidthDefault = curr_table_anchor->get_col_width_default();
    const bool was_light = curr_table_anchor->get_is_light();
    const bool was_rich = (curr_table_anchor->get_type() == CtAnchWidgType::TableRich);
    bool is_light{was_light};
    bool is_rich{was_rich};
    CtTableStyle tableStyle = curr_table_anchor->getTableStyle();
    CtTableStyle* pTableStyle = was_rich ? &tableStyle : nullptr;
    const size_t currentRow = curr_table_anchor->current_row();
    const size_t currentCol = curr_table_anchor->current_column();
    const size_t numRows = curr_table_anchor->get_num_rows();
    const size_t numCols = curr_table_anchor->get_num_columns();
    if (CtDialogs::TableHandleResp::Cancel == CtDialogs::table_handle_dialog(
        _pCtMainWin, _("Edit Table Properties"), false/*is_insert*/, is_light, is_rich, pTableStyle,
        currentRow, currentCol, numRows, numCols,
        was_rich ? curr_table_anchor->get_col_width(currentCol) : 0,
        curr_table_anchor->getTsCreation(), curr_table_anchor->getTsLastSave()))
    {
        return;
    }
    const bool type_changed = (was_light != is_light) or (was_rich != is_rich);

    // Capture old state for undo before applying any changes
    auto pBridge = _pCtMainWin->get_command_bridge();
    const int widgetOffset = curr_table_anchor->getOffset();
    CtWidgetDesc oldDesc;
    if (pBridge && pBridge->isActive()) {
        pBridge->endWidgetEdit();
        pBridge->endTextEditSession();
        if (!type_changed) {
            gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
            oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(widgetOffset);
        }
    }

    // Apply pending column-width changes from the Column Width dialog frame.
    if (pTableStyle && tableStyle.pendingColWidthVal >= 0) {
        if (tableStyle.pendingColWidthTable) {
            _pCtConfig->tableColWidthDefault = tableStyle.pendingColWidthVal;
            curr_table_anchor->set_col_width_default(tableStyle.pendingColWidthVal, true/*clearOverrides*/);
        } else {
            curr_table_anchor->set_col_width(tableStyle.pendingColWidthVal, tableStyle.pendingColWidthIdx);
        }
        tableStyle.pendingColWidthVal = -1; // don't let setTableStyle see it
    }
    curr_table_anchor->set_col_width_default(_pCtConfig->tableColWidthDefault);
    if (pTableStyle) {
        curr_table_anchor->setTableStyle(tableStyle);
    }
    if (type_changed) {
        // Extract table data as plain strings for reconstruction
        std::vector<std::vector<Glib::ustring>> string_rows;
        curr_table_anchor->write_strings_matrix(string_rows);

        const CtTableColWidths col_widths = curr_table_anchor->get_col_widths();
        const int col_width_default = curr_table_anchor->get_col_width_default();
        const int char_offset = curr_table_anchor->getOffset();
        const std::string justification = curr_table_anchor->getJustification();
        const gint64 oldTsCr = curr_table_anchor->getTsCreation();

        _leave_and_erase_object(curr_table_anchor);
        curr_table_anchor = nullptr;

        CtTableCommon* pCtTable{nullptr};
        if (is_rich) {
            // Wrap plain strings as CtCellContent (rich text, but no formatting yet)
            std::vector<std::vector<CtCellContent>> richData;
            for (const auto& row : string_rows) {
                richData.push_back(std::vector<CtCellContent>{});
                for (const auto& cell : row) {
                    CtCellContent cc;
                    cc.textSpans.push_back(CtTextSpan{cell, {}});
                    richData.back().push_back(std::move(cc));
                }
            }
            pCtTable = new CtTableRich{
                _pCtMainWin, richData, col_width_default, char_offset, justification, col_widths};
        } else {
            CtTableMatrix tbl_matrix;
            for (const auto& row : string_rows) {
                CtTableRow tbl_row;
                for (const auto& cell : row) {
                    tbl_row.emplace_back(is_light ?
                        static_cast<void*>(new Glib::ustring{cell}) :
                        static_cast<void*>(new CtTextCell{_pCtMainWin, cell, CtConst::TABLE_CELL_TEXT_ID}));
                }
                tbl_matrix.emplace_back(tbl_row);
            }
            pCtTable = is_light ?
                static_cast<CtTableCommon*>(new CtTableLight{
                    _pCtMainWin, tbl_matrix, col_width_default, char_offset, justification, col_widths}) :
                static_cast<CtTableCommon*>(new CtTableHeavy{
                    _pCtMainWin, tbl_matrix, col_width_default, char_offset, justification, col_widths});
        }

        if (oldTsCr != 0) pCtTable->setTsCreation(oldTsCr);
        pCtTable->setTsLastSave(std::time(nullptr));
        pCtTable->insertInTextBuffer(_curr_buffer());
        _pCtMainWin->get_tree_store().addAnchoredWidgets(
            _pCtMainWin->curr_tree_iter(),
            {pCtTable},
            &_pCtMainWin->get_text_view().mm());
        if (const double sf = _pCtMainWin->get_rt_zoom_scale_factor(); sf != 1.0) {
            pCtTable->apply_zoom(sf);
        }
        curr_table_anchor = pCtTable;
    }
    else {
        curr_table_anchor->setTsLastSave(std::time(nullptr));
        if (pBridge && pBridge->isActive()) {
            gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
            auto newDesc = extractWidgetDesc(curr_table_anchor, widgetOffset);
            if (!(oldDesc == newDesc)) {
                pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc, "Edit table properties");
            }
        }
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
    }
}

void CtActions::table_export()
{
    if (not _is_there_anch_widg_selection_or_error('t')) return;
    if (not _protected_areas_ask_before_export(CtExporting::CURRENT_NODE)) return;
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder = _pCtConfig->pickDirCsv;
    args.curr_file_name = "";
    args.filter_name = _("CSV File");
    args.filter_pattern = {"*.csv"};

    Glib::ustring filename = CtDialogs::file_save_as_dialog(_pCtMainWin, args);
    if (filename.empty()) return;
    if (!str::endswith(filename, ".csv")) filename += ".csv";
    _pCtConfig->pickDirCsv = Glib::path_get_dirname(filename.raw());

    try {
        std::string result = curr_table_anchor->to_csv();
        Glib::file_set_contents(filename, result);
    }
    catch (std::exception& e) {
        spdlog::error("Exception caught while exporting table: {}", e.what());
        CtDialogs::error_dialog("Exception occured while exporting table, see log for details", *_pCtMainWin);
    }
    catch (const Glib::Error&) { // not a std::exception in GTK3
        CtDialogs::error_dialog(str::format(_("Write to %s Failed"), str::xml_escape(filename)), *_pCtMainWin);
    }
}

void CtActions::_anchor_edit_dialog(CtImageAnchor* anchor, Gtk::TextIter insert_iter, Gtk::TextIter* iter_bound, CtRichCell* pRichCell/*= nullptr*/)
{
    const Glib::ustring dialog_title = anchor == nullptr ? _("Insert Anchor") : _("Edit Anchor");
    CtAnchorExpCollState expCollState{CtAnchorExpCollState::None};
    Glib::ustring name;
    if (anchor) {
        name = anchor->get_anchor_name();
        expCollState = anchor->get_exp_coll_state();
    }
    const gint64 origTsCr = anchor ? anchor->getTsCreation() : 0;
    const gint64 origTsLs = anchor ? anchor->getTsLastSave() : 0;
    Glib::ustring ret_anchor_name = CtDialogs::img_n_entry_dialog(*_pCtMainWin, dialog_title, name, "ct_anchor",
        _pCtConfig->timestampFormat, origTsCr, origTsLs);
    if (ret_anchor_name.empty()) return;

    if (pRichCell) {
        _change_in_rich_cell("Edit anchor", [&](){
            auto pCellBuffer = pRichCell->get_buffer();
            const int anchorOffset = insert_iter.get_offset();
            auto pNewAnchor = new CtImageAnchor{_pCtMainWin, ret_anchor_name, expCollState, anchorOffset, anchor->getJustification()};
            pNewAnchor->setTsCreation(origTsCr);
            pNewAnchor->setTsLastSave(std::time(nullptr));
            pCellBuffer->erase(insert_iter, *iter_bound);
            pRichCell->removeEmbeddedWidget(anchor);
            delete anchor;
            pNewAnchor->insertInTextBuffer(pCellBuffer);
            pRichCell->addEmbeddedWidget(pNewAnchor);
            curr_anchor_anchor = pNewAnchor;
        });
        return;
    }

    Glib::ustring image_justification;
    if (iter_bound) { // only in case of modify
        image_justification = CtTextIterUtil::get_text_iter_alignment(insert_iter, _pCtMainWin);
        int image_offset = insert_iter.get_offset();
        _curr_buffer()->erase(insert_iter, *iter_bound);
        insert_iter = _curr_buffer()->get_iter_at_offset(image_offset);
    }
    image_insert_anchor(insert_iter, ret_anchor_name, expCollState, image_justification, origTsCr);
}

bool CtActions::_on_embfiles_sentinel_timeout()
{
    if (_pCtMainWin->is_user_busy()) return true;
    (void)_embfiles_check(false/*isQuiet*/);
    _embfiles_delete_locked();
    return true; // this way we keep the timer alive
}

void CtActions::terminal_copy()
{
#if defined(HAVE_VTE)
    Gtk::Widget* pVte = _pCtMainWin->get_vte();
    if (not pVte) {
        return;
    }
    GtkWidget* pTermWidget = pVte->gobj();
    if (not vte_terminal_get_has_selection(VTE_TERMINAL(pTermWidget))) {
        vte_terminal_select_all(VTE_TERMINAL(pTermWidget));
    }
    vte_terminal_copy_clipboard_format(VTE_TERMINAL(pTermWidget), VTE_FORMAT_TEXT);
#endif // HAVE_VTE
}

void CtActions::terminal_paste()
{
#if defined(HAVE_VTE)
    Gtk::Widget* pVte = _pCtMainWin->get_vte();
    if (not pVte) {
        return;
    }
    GtkWidget* pTermWidget = pVte->gobj();
    vte_terminal_paste_clipboard(VTE_TERMINAL(pTermWidget));
#endif // HAVE_VTE
}

void CtActions::terminal_reset()
{
    _pCtMainWin->restart_vte(nullptr/*first_cmd_passed*/);
}

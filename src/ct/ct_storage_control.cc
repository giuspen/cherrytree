/*
 * ct_storage_control.cc
 *
 * Copyright 2009-2025 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2025 Evgenii Gurianov <https://github.com/txe>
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

#include "ct_dialogs.h"
#include "ct_storage_control.h"
#include "ct_timeline_storage.h"
#include "ct_timeline_panel.h"
#include "ct_storage_xml.h"
#include "ct_storage_sqlite.h"
#include "ct_storage_multifile.h"
#include "ct_p7za_iface.h"
#include "ct_main_win.h"
#include "ct_command_bridge.h"
#include "ct_logging.h"
#include <algorithm>
#include <cstdlib>
#include <tuple>
#include <utility>
#include <glib/gstdio.h>

//#define DEBUG_BACKUP_ENCRYPT

static const std::string BAD_ARCHIVE{"_BAD_ARC_"};

static bool _copy_dir_recursive(const fs::path& dir_from, const fs::path& dir_to)
{
    if (not fs::is_directory(dir_from)) {
        spdlog::warn("{} source is not a directory: {}", __FUNCTION__, dir_from.string());
        return false;
    }
    if (g_mkdir_with_parents(dir_to.c_str(), 0755) < 0) {
        spdlog::warn("{} mkdir failed for {}", __FUNCTION__, dir_to.string());
        return false;
    }
    for (const fs::path& src_entry : fs::get_dir_entries(dir_from)) {
        const fs::path dst_entry = dir_to / src_entry.filename();
        if (fs::is_directory(src_entry)) {
            if (not _copy_dir_recursive(src_entry, dst_entry)) {
                return false;
            }
        }
        else {
            if (not fs::copy_file(src_entry, dst_entry)) {
                spdlog::warn("{} copy failed {} -> {}", __FUNCTION__, src_entry.string(), dst_entry.string());
                return false;
            }
        }
    }
    return true;
}

static bool _move_dir_with_fallback(const fs::path& dir_from, const fs::path& dir_to)
{
    if (fs::move_file(dir_from, dir_to)) {
        return true;
    }
    spdlog::warn("{} move failed, trying copy+remove fallback, from: {}, to: {}", __FUNCTION__, dir_from.string(), dir_to.string());
    if (fs::is_directory(dir_to)) {
        (void)fs::remove_all(dir_to);
    }
    if (not _copy_dir_recursive(dir_from, dir_to)) {
        spdlog::warn("{} fallback copy failed, from: {}, to: {}", __FUNCTION__, dir_from.string(), dir_to.string());
        return false;
    }
    (void)fs::remove_all(dir_from);
    const bool removed_src = not fs::exists(dir_from);
    if (not removed_src) {
        spdlog::warn("{} fallback remove source failed, from: {}", __FUNCTION__, dir_from.string());
        return false;
    }
    spdlog::debug("{} fallback succeeded, from: {}, to: {}", __FUNCTION__, dir_from.string(), dir_to.string());
    return true;
}

/*static*/fs::path CtStorageControl::get_temporary_path(const fs::path& file_path)
{
    const std::string path = file_path.string(), name = file_path.filename().string();
    const Glib::ustring name_utf8{name};
    return path.substr(0, path.size() - name.size()) + (name_utf8.validate() ? name_utf8.substr(0, 40).raw() : name.substr(0, 40)) +
           std::to_string(g_get_monotonic_time()) + file_path.extension();
}

// Puts a document back in the place of one that could not be written. When it cannot, the error says where the document is
static void restore_document(const fs::path& saved_path, const fs::path& file_path, Glib::ustring& error)
{
    if (CtDocType::SQLite == fs::get_doc_type_from_file_ext(file_path)) {
        // sqlite would put the content that this file is the journal of into the document
        fs::path journal = file_path;
        journal += "-journal";
        (void)fs::remove(journal);
    }
    if (not fs::move_file(saved_path, file_path)) {
        error += Glib::ustring{"\n\n"} + str::format(_("The file as it was before is now in %s"), saved_path.string());
    }
}

/*static*/bool CtStorageControl::move_document(const fs::path& from, const fs::path& to)
{
    if (not fs::move_file(from, to)) return false;
    const std::string journal = from.string() + "-journal";
    if (fs::is_regular_file(journal)) (void)fs::move_file(journal, to.string() + "-journal");
    return true;
}

/*static*/CtStorageControl::NotedFile CtStorageControl::_look_at(const fs::path& file_path, FILE** ppFile/*= nullptr*/)
{
    NotedFile ret;
    ret.state = fs::file_state(file_path);
    if (CtDocType::SQLite != fs::get_doc_type_from_file_ext(file_path) or CtDocEncrypt::True == fs::get_doc_encrypt_from_file_ext(file_path)) return ret;
    FILE* const pFile = g_fopen(file_path.c_str(), "rb");
    if (not pFile) return ret;
    char counter[4];
    if (0 == fseek(pFile, 24, SEEK_SET) and sizeof(counter) == fread(counter, 1, sizeof(counter), pFile)) ret.counter.assign(counter, sizeof(counter));
    if (ppFile) *ppFile = pFile;
    else fclose(pFile);
    return ret;
}

/*static*/std::set<std::string> CtStorageControl::_toldTimelineFiles, CtStorageControl::_toldTimelineTexts;

static Glib::ustring old_text_in_timeline_file()
{
    return _("This file can still have old text of your protected nodes, without encryption. You can delete the file when you do not need its history.");
}

static Glib::ustring changed_outside_text(const fs::path& file_path)
{
    return str::format(_("Another program has changed the file %s."), file_path.string());
}

/*static*/std::unique_ptr<CtStorageEntity> CtStorageControl::_get_entity_by_type(CtMainWin* pCtMainWin, CtDocType file_type)
{
    if (CtDocType::SQLite == file_type) {
        return std::make_unique<CtStorageSqlite>(pCtMainWin);
    }
    if (CtDocType::XML == file_type) {
        return std::make_unique<CtStorageXml>(pCtMainWin);
    }
    if (CtDocType::MultiFile == file_type) {
        return std::make_unique<CtStorageMultiFile>(pCtMainWin);
    }
    return nullptr;
}

/*static*/CtStorageControl* CtStorageControl::create_dummy_storage(CtMainWin* pCtMainWin)
{
    CtStorageControl* doc = new CtStorageControl{pCtMainWin};
    return doc;
}

/*static*/CtStorageControl* CtStorageControl::load_from(CtMainWin* pCtMainWin,
                                                        const fs::path& file_path,
                                                        const CtDocType doc_type,
                                                        Glib::ustring& error,
                                                        Glib::ustring password)
{
    fs::path extracted_file_path{file_path};

    try {
        if (CtDocType::MultiFile == doc_type) {
            if (not fs::is_directory(file_path)) throw std::runtime_error("no dir");
        }
        else {
            if (not fs::is_regular_file(file_path)) throw std::runtime_error("no file");

            // unpack file if need
            if (fs::get_doc_encrypt_from_file_ext(file_path) == CtDocEncrypt::True) {
                extracted_file_path = _extract_file(pCtMainWin, file_path, password);
                if (extracted_file_path.empty()) {
                    // user canceled operation
                    return nullptr;
                }
                if (extracted_file_path.string() == BAD_ARCHIVE) {
                    throw std::runtime_error(str::format(_("'%s' is Not a Valid Archive"), file_path.string()));
                }
            }
        }

        // detect storage type
        std::unique_ptr<CtStorageEntity> pStorage = CtStorageControl::_get_entity_by_type(pCtMainWin, doc_type);
        if (not pStorage) throw std::runtime_error("no storage");

        // load from file / folder
        if (not pStorage->populate_treestore(extracted_file_path, error)) throw std::runtime_error(error);

        // it's ready
        CtStorageControl* doc = new CtStorageControl{pCtMainWin};
        doc->_file_path = file_path;
        doc->note_file();
        doc->_password = password;
        doc->_extracted_file_path = extracted_file_path;
        doc->_storage.swap(pStorage);
        if (const auto pSqlite = dynamic_cast<CtStorageSqlite*>(doc->_storage.get())) {
            const CtStorageSqlite::RecoveredNodes& recovered = pSqlite->get_recovered_nodes();
            if (recovered.num > 0u) doc->pending_new_db_node(recovered.parent_id);
            for (const gint64 node_id : recovered.child_ids) doc->pending_edit_db_node_hier(node_id);
            doc->_numRecovered = recovered.num;
        }

        // when it is not possible now, the next save tries it again
        if (not doc->hide_protected_content_in_timeline_file()) {
            for (const gint64 area_id : pCtMainWin->get_protected_areas().area_ids()) doc->_syncPending.timeline_nodes_to_hide[area_id] = area_id;
        }

        // Open the separate timeline storage if enabled and not encrypted
        if (doc->_pCtConfig->timelineEnabled and doc->_password.empty()) (void)doc->_read_timeline();

        return doc;
    }
    catch (std::exception& e) {
        if (extracted_file_path != file_path and fs::is_regular_file(extracted_file_path)) {
            g_remove(extracted_file_path.c_str());
        }
        spdlog::error(e.what());
        error = e.what();
        return nullptr;
    }
}

/*static*/bool CtStorageControl::document_integrity_check_pass(CtMainWin* pCtMainWin, const fs::path& file_path, Glib::ustring& error)
{
    std::unique_ptr<CtStorageEntity> storage = CtStorageControl::_get_entity_by_type(pCtMainWin, fs::get_doc_type_from_file_ext(file_path));
    if (not storage) throw std::runtime_error("no storage");

    storage->set_is_dry_run();
    return storage->populate_treestore(file_path, error);
}

std::vector<fs::path> CtStorageControl::get_backup_files()
{
    // the last copy may still be on its way to its place
    wait_backups_done();

    const std::string file_path = _file_path.string();
    const std::string name = Glib::path_get_basename(file_path) + CtConst::CHAR_TILDE;
    std::string hash_dir = file_path;
    for (const char* separator : {"\\", "/", ":", "?"}) hash_dir = str::replace(hash_dir, separator, "_");
    std::vector<std::string> folders{Glib::path_get_dirname(file_path)};
    // also when it is switched off now
    if (not _pCtConfig->customBackupDir.empty()) folders.push_back(Glib::build_filename(_pCtConfig->customBackupDir, hash_dir));
    std::vector<fs::path> ret;
    for (const std::string& folder : folders) {
        for (const std::string& start : {std::string{CtConst::CHAR_DOT}, std::string{CtConst::CHAR_USCORE}/*snap*/}) {
            const std::string first = Glib::build_filename(folder, start + name);
            // the most that the preferences allow
            for (size_t i = 0; i < 100u; ++i) {
                const fs::path backup = first + std::string(i, '~');
                if (fs::is_regular_file(backup) and not Glib::file_test(backup.string(), Glib::FILE_TEST_IS_SYMLINK)) ret.push_back(backup);
            }
        }
    }
    return ret;
}

bool CtStorageControl::are_new_areas_in_file() const
{
    if (not _password.empty() or CtDocType::SQLite != fs::get_doc_type_from_file_ext(_file_path)) return false;
    CtStorageSqlite storage{_pCtMainWin};
    storage.set_is_dry_run();
    Glib::ustring error;
    try {
        if (not storage.populate_treestore(_file_path, error)) throw std::runtime_error(error);
        const CtProtectedAreas& areas = _pCtMainWin->get_protected_areas();
        return areas.are_new_areas_in(storage.read_protected_areas()) and false == CtStorageSqlite::has_plain_nodes(_file_path, areas.get_new_saved_areas().nodes);
    }
    catch (const std::exception& e) {
        spdlog::warn("{}: {}", __FUNCTION__, e.what());
        return false;
    }
}

/*static*/void CtStorageControl::get_first_backup_file_or_dir(std::string& out_first_backup_file_or_dir,
                                                              const std::string& file_or_dir_path,
                                                              const CtConfig* pCtConfig)
{
    // backups with tildas can either be in the same directory where the db is or in a custom backup dir
    // main_backup is always in the same directory of the main db
    auto get_custom_backup_dir = [&]()->std::string {
        // backup path in custom dir: /custom_dir/full_file_path/filename.ext~
        std::string hash_dir = file_or_dir_path;
        for (auto str : {"\\", "/", ":", "?"}) {
            hash_dir = str::replace(hash_dir, str, "_");
        }
        std::string first_backup_dir = Glib::build_filename(pCtConfig->customBackupDir, hash_dir);
        Glib::RefPtr<Gio::File> dir_file = Gio::File::create_for_path(first_backup_dir);
        try {
            if (not dir_file->query_exists() and not dir_file->make_directory_with_parents()) {
                spdlog::error("failed to create backup directory: {}", first_backup_dir);
                return "";
            }
            return first_backup_dir;
        }
        catch (Glib::Error& ex) {
            spdlog::error("failed to create backup directory: {}, \n{}", first_backup_dir, std::string(ex.what()));
            return "";
        }
    };
    std::string backup_dirname;
    if (pCtConfig->customBackupDirOn and not pCtConfig->customBackupDir.empty()) {
        backup_dirname = get_custom_backup_dir();
    }
    if (backup_dirname.empty()) {
        backup_dirname = Glib::path_get_dirname(file_or_dir_path);
    }
#if defined(_SNAP_BUILD)
    if (fs_canonicalize_filename(backup_dirname) == fs_canonicalize_filename(Glib::getenv("SNAP_REAL_HOME"))) {
        out_first_backup_file_or_dir =
            Glib::build_filename(backup_dirname, CtConst::CHAR_USCORE + Glib::path_get_basename(file_or_dir_path) + CtConst::CHAR_TILDE);
    }
    else
#endif /*_SNAP_BUILD*/
    {
        out_first_backup_file_or_dir =
            Glib::build_filename(backup_dirname, CtConst::CHAR_DOT + Glib::path_get_basename(file_or_dir_path) + CtConst::CHAR_TILDE);
    }
}

/*static*/CtStorageControl* CtStorageControl::save_as(CtMainWin* pCtMainWin,
                                                      const fs::path& file_path_given,
                                                      const CtDocType doc_type,
                                                      const Glib::ustring& password,
                                                      Glib::ustring& error,
                                                      const CtExporting export_type,
                                                      const int start_offset/*= 0*/,
                                                      const int end_offset/*= -1*/)
{
    auto on_scope_exit = scope_guard([&](void*) { pCtMainWin->get_status_bar().pop(); });
    pCtMainWin->get_status_bar().push(_("Writing to Disk..."));
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    while (gtk_events_pending()) gtk_main_iteration();
    #else
    while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
    #endif

    // a link stays a link
    const fs::path file_path = fs::canonical(file_path_given);
    CtStorageControl* const pCurrent = pCtMainWin->get_ct_storage();
    const bool is_over_itself = pCurrent and not pCurrent->get_file_path().empty() and fs::is_same_file(file_path, pCurrent->get_file_path());
    if (is_over_itself and CtExporting::NONESAVEAS != export_type) {
        error = _("The file/folder in use cannot be overwritten!\nPlease use a different name or location.");
        return nullptr;
    }
    const bool is_encrypted = CtDocType::MultiFile != doc_type and fs::get_doc_encrypt_from_file_ext(file_path) == CtDocEncrypt::True;
    if (CtDocType::SQLite == doc_type and not is_encrypted and fs::is_regular_file(file_path) and CtStorageSqlite::is_in_use(file_path)) {
        error = CtStorageSqlite::in_use_text(file_path);
        return nullptr;
    }

    // Written beside, and then put in its place: until then a file that is there stays, and this document can be read from it
    const fs::path new_path = get_temporary_path(file_path);
    // in a folder of its own, with the name that the file has in the archive
    const fs::path extracted_file_path = is_encrypted ?
        pCtMainWin->get_ct_tmp()->getHiddenDirPath(new_path) / pCtMainWin->get_ct_tmp()->getHiddenFilePath(file_path).filename() : new_path;
    auto f_cleanup = [&](){
        for (const fs::path& path : {new_path, extracted_file_path}) {
            if (fs::is_directory(path)) fs::remove_all(path);
            else if (fs::is_regular_file(path)) fs::remove(path);
        }
    };

    CtTreeStore& ctTreeStore = pCtMainWin->get_tree_store();
    std::map<gint64, gint64> expo_master_reassign;
    if (CtExporting::CURRENT_NODE_AND_SUBNODES == export_type) {
        // shared nodes groups may need to change in the exported data if we are
        // not exporting a master while exporting non masters of the same group
        CtSharedNodesMap shared_nodes_map;
        if (ctTreeStore.populate_shared_nodes_map(shared_nodes_map) > 0u) {
            std::function<void(Gtk::TreeModel::iterator)> f_collect_ids_to_export;
            std::list<gint64> nodeIdsToExport;
            f_collect_ids_to_export = [&ctTreeStore, &nodeIdsToExport, &f_collect_ids_to_export](Gtk::TreeModel::iterator iter) {
                CtTreeIter ctTreeIter = ctTreeStore.to_ct_tree_iter(iter);
                nodeIdsToExport.push_back(ctTreeIter.get_node_id());
                for (CtTreeIter child = ctTreeIter.first_child(); child; ++child) {
                    f_collect_ids_to_export(child);
                }
            };
            f_collect_ids_to_export(pCtMainWin->curr_tree_iter());
            for (const gint64 expo_node_id : nodeIdsToExport) {
                for (const auto& currPair : shared_nodes_map) {
                    if (vec::exists(currPair.second, expo_node_id)) {
                        // we are going to export a non master node
                        if (not vec::exists(nodeIdsToExport, currPair.first)) {
                            // we are not going to export its master
                            if (0u == expo_master_reassign.count(currPair.first)) {
                                // we have not already reassigned this master
                                expo_master_reassign[currPair.first] = expo_node_id;
                            }
                        }
                        break; // a node cannot belong to more than one shared group
                    }
                    if (expo_node_id == currPair.first) {
                        break; // a node cannot belong to more than one shared group
                    }
                }
            }
        }
    }

    fs::path replaced_path;
    bool is_current_closed{false};
    auto f_failed = [&](const std::string& message){
        f_cleanup();
        error = message;
        if (not replaced_path.empty() and fs::exists(replaced_path)) restore_document(replaced_path, file_path, error);
        if (is_current_closed) {
            try { pCurrent->_storage->reopen_connect(); }
            catch (const std::exception& e) { spdlog::error("{}", e.what()); }
        }
        spdlog::error("{}", CtMiscUtil::error_for_log(error.raw()));
    };

    try {
        std::unique_ptr<CtStorageEntity> storage = CtStorageControl::_get_entity_by_type(pCtMainWin, doc_type);
        if (not storage) throw std::runtime_error("no storage");

        // will save all data because it's the first time
        CtStorageSyncPending fakePending;
        if (not storage->save_treestore(extracted_file_path,
                                        fakePending,
                                        error,
                                        export_type,
                                        &expo_master_reassign,
                                        start_offset,
                                        end_offset))
        {
            if (str::startswith(error, "sqlite3_open")) error = str::format(_("You Have No Write Access to %s"), file_path.parent_path().string());
            throw std::runtime_error(error);
        }
        storage->close_connect(); // what is written has to be complete, and the file is moved
        // encrypt the file
        if (is_encrypted) {
            Glib::ustring package_error;
            if (not _package_file(extracted_file_path, new_path, password, package_error)) {
                throw std::runtime_error("couldn't encrypt the file" + package_error.raw());
            }
            (void)fs::remove(extracted_file_path);
        }

        if (fs::exists(file_path)) {
            if (fs::is_regular_file(file_path) and fs::is_regular_file(new_path)) fs::copy_permissions(file_path, new_path);
            if (is_over_itself and pCurrent->_storage) {
                pCurrent->wait_backups_done();
                pCurrent->_storage->close_connect();
                is_current_closed = true;
            }
            const fs::path aside = get_temporary_path(file_path);
            if (not move_document(file_path, aside)) {
                // the file stays, without the copy that may have been made of it
                if (fs::is_regular_file(file_path) and fs::is_regular_file(aside)) (void)fs::remove(aside);
                throw std::runtime_error(str::format(_("You Have No Write Access to %s"), file_path.parent_path().string()));
            }
            replaced_path = aside;
        }
        if (not fs::move_file(new_path, file_path)) {
            throw std::runtime_error(str::format(_("You Have No Write Access to %s"), file_path.parent_path().string()));
        }

        // it's ready
        std::unique_ptr<CtStorageControl> doc{new CtStorageControl(pCtMainWin)};
        doc->_file_path = file_path;
        doc->_password = password;
        doc->_extracted_file_path = file_path;
        doc->note_file();

        // Open the separate timeline storage if enabled and not encrypted
        if (doc->_pCtConfig->timelineEnabled and password.empty()) {
            // also when there are none: the file may be there, from a document overwritten
            doc->_isTimelineRead = doc->_write_timeline_entries(pCtMainWin->get_timeline_panel()->get_all_entries());
            if (not doc->_isTimelineRead) doc->_note_timeline_problem(TimelineProblem::File);
        }

        if (not replaced_path.empty()) {
            // what another program has written goes to the backups
            Glib::ustring problem;
            if (is_over_itself and fs::is_regular_file(replaced_path) and doc->_pCtConfig->backupCopy and doc->_pCtConfig->backupNum > 0 and
                (is_encrypted or document_integrity_check_pass(pCtMainWin, replaced_path, problem)))
            {
                auto pBackup = std::make_shared<CtBackupEncryptData>();
                pBackup->backupType = CtBackupType::SingleFile;
                pBackup->needEncrypt = false;
                pBackup->isChecked = true;
                pBackup->file_path = file_path.string();
                pBackup->main_backup = replaced_path.string();
                doc->backupEncryptDEQueue.push_back(pBackup);
                doc->wait_backups_done();
            }
            else (void)fs::remove_all(replaced_path);
        }
        return doc.release();
    }
    catch (std::exception& e) {
        f_failed(e.what());
    }
    catch (Glib::Error& e) { // not a std::exception in GTK3
        f_failed(e.what());
    }
    return nullptr;
}

/*static*/std::list<std::pair<CtTreeIter, CtStorageNodeState>> CtStorageControl::get_sorted_by_level_nodes_to_write(
    CtTreeStore* pCtTreeStore,
    const std::unordered_map<gint64, CtStorageNodeState>& nodes_to_write_dict)
{
    std::list<std::pair<CtTreeIter, CtStorageNodeState>> ret_list;
    for (const auto& curr_pair : nodes_to_write_dict) {
        CtTreeIter ctTreeIter = pCtTreeStore->get_node_from_node_id(curr_pair.first);
        if (ctTreeIter) {
            ret_list.push_back(std::make_pair(ctTreeIter, curr_pair.second));
        }
    }
    auto pStore = pCtTreeStore->get_store();
    auto f_customCompare = [pStore](const std::pair<CtTreeIter, CtStorageNodeState>& a, const std::pair<CtTreeIter, CtStorageNodeState>& b)->bool{
        // sort root to leaves
        return pStore->iter_depth(a.first) < pStore->iter_depth(b.first);
    };
    ret_list.sort(f_customCompare);
    return ret_list;
}

bool CtStorageControl::try_reopen(Glib::ustring& error)
{
    try {
        _storage->try_reopen();
        return true;
    }
    catch (std::exception& e) {
        spdlog::error(e.what());
        error = e.what();
        return false;
    }
}

bool CtStorageControl::save(bool need_vacuum, Glib::ustring& error)
{
    _pCtMainWin->get_status_bar().push(_("Writing to Disk..."));
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    while (gtk_events_pending()) gtk_main_iteration();
    #else
    while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
    #endif

    // backup system
    // before writing make a main backup as file.ext!
    // then write changes (and encrypt) into the original. If it's OK, then put the main backup to backup rotate
    // if it's not, copy file.ext! back;

    const fs::path main_backup = get_temporary_path(_file_path);
    const CtDocType doc_type = fs::is_directory(_file_path) ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(_file_path);
    // CtDocType::MultiFile backups are elsewhere, at node (folder) level rather than whole tree level (file)
    const bool need_main_backup = CtDocType::MultiFile != doc_type and _pCtConfig->backupCopy and _pCtConfig->backupNum > 0;
    const bool need_encrypt = _file_path != _extracted_file_path;
    const bool is_plain_sqlite = CtDocType::SQLite == doc_type and not need_encrypt;
    bool is_testing{false}, is_connected{false};
    bool is_writing{false}; // before it, nothing in the file is from here, and nothing has to be put back
    FILE* pLookedAt{nullptr}; // stays open until the end of the write

    auto on_scope_exit = scope_guard([this, &pLookedAt](void*) {
        if (pLookedAt) fclose(pLookedAt);
        _pCtMainWin->get_status_bar().pop();
    });

    try {
        if (_file_path.empty()) {
            throw std::runtime_error("storage not initialized");
        }
        // the archive of the previous save may still be on its way
        if (need_encrypt) wait_backups_done();
        if (is_changed_outside()) throw std::runtime_error(changed_outside_text(_file_path));

        // sqlite could lose connection
        is_testing = true;
        _storage->test_connection();
        if (is_plain_sqlite) note_file(); // the test writes
        is_connected = true;

        if (CtDocType::MultiFile == doc_type) {
            // the backups of the previous save move folders that this save writes in, with the attached files of the pages
            wait_backups_done();
        }
        if (need_main_backup) {
            if (CtDocType::SQLite == doc_type and not need_encrypt) {
                _storage->close_connect(); // temporary, because of sqlite keepig the file
                if (not fs::copy_file(_file_path, main_backup)) {
                    throw std::runtime_error(str::format(_("You Have No Write Access to %s"), _file_path.parent_path().string()));
                }
#if defined(DEBUG_BACKUP_ENCRYPT)
                spdlog::debug("{} ++ {}", _file_path.string(), main_backup.string());
#endif // DEBUG_BACKUP_ENCRYPT
                _storage->reopen_connect();
            }
            else {
                if (not fs::move_file(_file_path, main_backup)) {
                    throw std::runtime_error(str::format(_("You Have No Write Access to %s"), _file_path.parent_path().string()));
                }
#if defined(DEBUG_BACKUP_ENCRYPT)
                spdlog::debug("{} -> {}", _file_path.string(), main_backup.string());
#endif // DEBUG_BACKUP_ENCRYPT
            }
        }
        if (is_plain_sqlite) {
            const auto pSqlite = static_cast<CtStorageSqlite*>(_storage.get());
            pSqlite->begin_write();
            if (is_changed_outside(&pLookedAt)) {
                pSqlite->cancel_write();
                throw std::runtime_error(changed_outside_text(_file_path));
            }
        }
        is_writing = true;
        bool is_timeline_hidden = write_timeline();
        // the panel has only entries without the text of these nodes, but its entries are not always the ones of the file
        if (is_timeline_hidden and not (_timelineStorage and _isTimelineRead) and not _syncPending.timeline_nodes_to_hide.empty()) {
            is_timeline_hidden = hide_protected_content_in_timeline_file(_syncPending.timeline_nodes_to_hide);
        }
        if (not is_timeline_hidden and not _syncPending.timeline_nodes_to_hide.empty()) _note_timeline_problem(TimelineProblem::OldText);
        // save changes
        if (not _storage->save_treestore(_extracted_file_path,
                                         _syncPending,
                                         error,
                                         CtExporting::NONESAVE))
        {
            throw std::runtime_error(error);
        }
#if defined(DEBUG_BACKUP_ENCRYPT)
        spdlog::debug("saved {}", _extracted_file_path.string());
#endif // DEBUG_BACKUP_ENCRYPT
        // The document is in the file from here on: a vacuum that fails may not put the old one back
        Glib::ustring vacuum_error;
        if (need_vacuum) {
            try {
                _storage->vacuum();
            }
            catch (std::exception& e) {
                spdlog::error(e.what());
                vacuum_error = Glib::ustring{_("The document was saved, but the file could not be made smaller.")} + "\n\n" + e.what();
            }
        }
        if (not need_encrypt) note_file();
        if (need_main_backup or need_encrypt) {
            auto pBackupEncryptData = std::make_shared<CtBackupEncryptData>();
            pBackupEncryptData->backupType = need_main_backup ? CtBackupType::SingleFile : CtBackupType::None;
            pBackupEncryptData->needEncrypt = need_encrypt;
            pBackupEncryptData->file_path = _file_path.string();
            pBackupEncryptData->main_backup = main_backup.string();
            if (need_encrypt) {
                pBackupEncryptData->extracted_copy = get_temporary_path(_extracted_file_path).string();
                _storage->close_connect(); // temporary, because of sqlite keepig the file
                if (not fs::copy_file(_extracted_file_path, pBackupEncryptData->extracted_copy)) {
                    throw std::runtime_error(str::format(_("You Have No Write Access to %s"), _extracted_file_path.parent_path().string()));
                }
#if defined(DEBUG_BACKUP_ENCRYPT)
                spdlog::debug("{} ++ {}", _extracted_file_path.string(), pBackupEncryptData->extracted_copy);
#endif // DEBUG_BACKUP_ENCRYPT
                _storage->reopen_connect();
                pBackupEncryptData->password = _password;
            }
            pBackupEncryptData->pNote = [this]() { note_file(); };
            backupEncryptDEQueue.push_back(pBackupEncryptData);
        }
        _syncPending.fix_db_tables = false;
        _syncPending.bookmarks_to_write = false;
        // what could not go into the timeline file waits for the next time
        if (is_timeline_hidden) _syncPending.timeline_nodes_to_hide.clear();
        _syncPending.nodes_to_rm_set.clear();
        _syncPending.nodes_to_write_dict.clear();
        _pCtMainWin->get_protected_areas().note_saved();

        error = vacuum_error;
        return true;
    }
    catch (std::exception& e) {
        error = e.what();
        // recover from backup
        try {
            // without the file, the connection is the only way to the pages that are not in memory
            if (is_connected) {
                _storage->close_connect();
                if (pLookedAt) { // Windows does not replace an open file
                    fclose(pLookedAt);
                    pLookedAt = nullptr;
                }
                if (need_main_backup and fs::is_regular_file(main_backup)) {
                    // when it was only copied, the file is not touched yet
                    if (is_writing or not is_plain_sqlite) restore_document(main_backup, _file_path, error);
                    else (void)fs::remove(main_backup);
                }
                _storage->reopen_connect();
                if (is_writing) note_file();
            }
            else if (is_testing) {
                _finish_failed_write();
            }
        }
        catch (std::exception& e2) { spdlog::error(e2.what()); }

        spdlog::error("{}", CtMiscUtil::error_for_log(error.raw()));
        return false;
    }
}

Glib::RefPtr<Gtk::TextBuffer> CtStorageControl::get_delayed_text_buffer(const gint64 node_id,
                                                                        const std::string& syntax,
                                                                        std::list<CtAnchoredWidget*>& widgets) const
{
    if (not _storage) {
        spdlog::error("!! {} storage is not initialized", __FUNCTION__);
        return Glib::RefPtr<Gtk::TextBuffer>{};
    }
    // A page that cannot be read completely is not shown in part: a save would lose the rest
    try { return _storage->get_delayed_text_buffer(node_id, syntax, widgets); }
    catch (const std::exception& e) { spdlog::error("!! {} node {}: {}", __FUNCTION__, node_id, e.what()); }
    catch (const Glib::Error& e) { spdlog::error("!! {} node {}: {}", __FUNCTION__, node_id, std::string{e.what()}); }
    for (CtAnchoredWidget* pWidget : widgets) delete pWidget;
    widgets.clear();
    return Glib::RefPtr<Gtk::TextBuffer>{};
}

fs::path CtStorageControl::get_embedded_filepath(const CtTreeIter& ct_tree_iter, const std::string& filename) const
{
    if (not _storage) {
        spdlog::error("!! {} storage is not initialized", __FUNCTION__);
        return "";
    }
    return _storage->get_embedded_filepath(ct_tree_iter, filename);
}

/*static*/fs::path CtStorageControl::_extract_file(CtMainWin* pCtMainWin, const fs::path& file_path, Glib::ustring& password)
{
    fs::path temp_dir = pCtMainWin->get_ct_tmp()->getHiddenDirPath(file_path);
    fs::path temp_file_path = pCtMainWin->get_ct_tmp()->getHiddenFilePath(file_path);
    Glib::ustring title = str::format(_("Enter Password for %s"), file_path.filename().string());
    while (true) {
        if (password.empty()) {
            CtDialogTextEntry dialogTextEntry(title, true/*forPassword*/, pCtMainWin);
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
            auto on_scope_exit = scope_guard([pCtMainWin](void*) {
                pCtMainWin->set_systray_can_hide(true);
            });
            pCtMainWin->set_systray_can_hide(false);
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
            if (Gtk::RESPONSE_OK != dialogTextEntry.run()) {
#else
            int response = -1;
            auto loop = Glib::MainLoop::create(false);
            dialogTextEntry.signal_response().connect([&](int resp){
                response = resp;
                loop->quit();
            });
            dialogTextEntry.present();
            loop->run();
            if (1 != response) {
#endif
                // no password, user cancels operation, return empty path
                return fs::path{};
            }
            password = dialogTextEntry.get_entry_text();
        }
        // In an empty folder: the file comes out with the name of the archive, and with an extension that is not always
        // the one of a document. One from before, in the folder of the document, must not be taken for it
        const fs::path extract_dir = temp_dir / "extracted";
        (void)fs::remove_all(extract_dir);
        if (g_mkdir_with_parents(extract_dir.c_str(), 0700) < 0) return fs::path{BAD_ARCHIVE};
        const int retVal = CtP7zaIface::p7za_extract(file_path.c_str(), extract_dir.c_str(), password.c_str(), false);
        if (0 == retVal) {
            const std::list<fs::path> extracted = fs::get_dir_entries(extract_dir);
            const bool isMoved = 1u == extracted.size() and fs::move_file(extracted.front(), temp_file_path);
            (void)fs::remove_all(extract_dir);
            return isMoved ? temp_file_path : fs::path{BAD_ARCHIVE};
        }
        (void)fs::remove_all(extract_dir);
        spdlog::debug("!! CtP7zaIface::p7za_extract retVal={}", retVal);
        if (3 == retVal) {
            return fs::path{BAD_ARCHIVE};
        }
        password.clear();
    }
}

/*static*/bool CtStorageControl::_package_file(const fs::path& file_from, const fs::path& file_to, const Glib::ustring& password, Glib::ustring& error)
{
    fs::path tmp_prev_archive;
    if (fs::is_regular_file(file_to)) {
        tmp_prev_archive = get_temporary_path(file_to);
        if (not fs::move_file(file_to, tmp_prev_archive)) {
            spdlog::debug("!! {} {} -> {}", __FUNCTION__, file_to.c_str(), tmp_prev_archive.c_str());
            // the file stays, without the copy that may have been made of it
            if (fs::is_regular_file(file_to)) (void)fs::remove(tmp_prev_archive);
            error = Glib::ustring{"\n\n"} + str::format(_("You Have No Write Access to %s"), file_to.parent_path().string());
            return false;
        }
    }
    if (0 != CtP7zaIface::p7za_archive(file_from.c_str(), file_to.c_str(), password.c_str())) {
        spdlog::debug("!! p7za_archive {} -> {}", file_from.c_str(), file_to.c_str());
        (void)fs::remove(file_to); // what was written of it
        if (not tmp_prev_archive.empty()) restore_document(tmp_prev_archive, file_to, error);
        return false;
    }
    if (not fs::is_regular_file(file_to)) {
        spdlog::debug("!! is_regular_file {}", file_to.string());
        if (not tmp_prev_archive.empty()) restore_document(tmp_prev_archive, file_to, error);
        return false;
    }
    if (not tmp_prev_archive.empty()) {
        (void)fs::remove(tmp_prev_archive);
    }
    return true;
}

CtStorageControl::CtStorageControl(CtMainWin* pCtMainWin)
 : _pCtMainWin{pCtMainWin}
 , _pCtConfig{pCtMainWin->get_ct_config()}
{
    _pThreadBackupEncrypt = std::make_unique<std::thread>(std::bind(&CtStorageControl::_backupEncryptThread, this));
}

CtStorageControl::~CtStorageControl()
{
    if (_pThreadBackupEncrypt) {
        _backupEncryptKeepGoing = false;
        backupEncryptDEQueue.push_back(nullptr);
        _pThreadBackupEncrypt->join();
    }
}

void CtStorageControl::wait_backups_done()
{
    auto pBackupEncryptData = std::make_shared<CtBackupEncryptData>();
    pBackupEncryptData->pDone = std::make_shared<std::promise<void>>();
    std::future<void> done = pBackupEncryptData->pDone->get_future();
    while (not backupEncryptDEQueue.push_back(pBackupEncryptData)) g_usleep(1000); // the queue is full
    done.wait();
}

void CtStorageControl::_backupEncryptThread()
{
    while (_backupEncryptKeepGoing) {
        std::shared_ptr<CtBackupEncryptData> pBackupEncryptData = backupEncryptDEQueue.pop_front();
        if (not pBackupEncryptData) {
            // a nullptr is passed on purpose in order to exit the loop at app quit
            break;
        }
        if (pBackupEncryptData->pDone) {
            pBackupEncryptData->pDone->set_value();
            continue;
        }

        // encrypt the file
        if (pBackupEncryptData->needEncrypt) {
            Glib::ustring error;
            // The previous archive comes back in its place when there is no new one
            auto f_restore_main_backup = [&pBackupEncryptData](Glib::ustring message) {
                if (fs::is_regular_file(pBackupEncryptData->main_backup)) {
                    restore_document(pBackupEncryptData->main_backup, pBackupEncryptData->file_path, message);
                    if (pBackupEncryptData->pNote) pBackupEncryptData->pNote();
                }
                return message;
            };
            if (not CtStorageControl::document_integrity_check_pass(_pCtMainWin, pBackupEncryptData->extracted_copy, error)) {
                spdlog::error("{} {}", __FUNCTION__, error.raw());
                _pCtMainWin->errorsDEQueue.push_back(f_restore_main_backup(_("Failed integrity check of the saved document. Try File-->Save As")));
                _pCtMainWin->dispatcherErrorMsg.emit();
                continue;
            }
#if defined(DEBUG_BACKUP_ENCRYPT)
            spdlog::debug("{} integrity check ok", pBackupEncryptData->extracted_copy);
#endif // DEBUG_BACKUP_ENCRYPT
            Glib::ustring package_error;
            const bool retValEncrypt = _package_file(pBackupEncryptData->extracted_copy, pBackupEncryptData->file_path, pBackupEncryptData->password, package_error);
            if (not fs::remove(pBackupEncryptData->extracted_copy)) {
                spdlog::debug("!! rm {}", pBackupEncryptData->extracted_copy);
            }
            if (not retValEncrypt) {
                _pCtMainWin->errorsDEQueue.push_back(f_restore_main_backup(_("Failed to encrypt the file") + package_error));
                _pCtMainWin->dispatcherErrorMsg.emit();
                continue;
            }
            if (pBackupEncryptData->pNote) pBackupEncryptData->pNote();
#if defined(DEBUG_BACKUP_ENCRYPT)
            spdlog::debug("{} => {}", pBackupEncryptData->extracted_copy, pBackupEncryptData->file_path.string());
#endif // DEBUG_BACKUP_ENCRYPT
        }

        if (CtBackupType::None == pBackupEncryptData->backupType) {
            continue;
        }

        if (CtBackupType::SingleFile == pBackupEncryptData->backupType and not pBackupEncryptData->needEncrypt and not pBackupEncryptData->isChecked) {
            Glib::ustring error;
            if (not CtStorageControl::document_integrity_check_pass(_pCtMainWin, pBackupEncryptData->main_backup, error)) {
                spdlog::error("{} {}", __FUNCTION__, error.raw());
                _pCtMainWin->errorsDEQueue.push_back(_("Failed integrity check of the saved document. Try File-->Save As"));
                _pCtMainWin->dispatcherErrorMsg.emit();
                continue;
            }
#if defined(DEBUG_BACKUP_ENCRYPT)
            spdlog::debug("{} integrity check ok", pBackupEncryptData->main_backup);
#endif // DEBUG_BACKUP_ENCRYPT
        }

        std::string first_backup_file_or_dir;
        CtStorageControl::get_first_backup_file_or_dir(first_backup_file_or_dir, pBackupEncryptData->file_path, _pCtConfig);
#if defined(DEBUG_BACKUP_ENCRYPT)
        spdlog::debug("first_backup_file_or_dir = {}", first_backup_file_or_dir);
#endif // DEBUG_BACKUP_ENCRYPT

        if (CtBackupType::SingleFile == pBackupEncryptData->backupType) {
            // shift backups with tilda
            if (_pCtConfig->backupNum >= 2) {
                fs::path tilda_filepath = first_backup_file_or_dir + str::repeat(CtConst::CHAR_TILDE, _pCtConfig->backupNum - 2).raw();
                while (str::endswith(tilda_filepath.string(), CtConst::CHAR_TILDE)) {
                    if (fs::is_regular_file(tilda_filepath)) {
                        if (not fs::move_file(tilda_filepath, tilda_filepath.string() + CtConst::CHAR_TILDE)) {
                            _pCtMainWin->errorsDEQueue.push_back(str::format(_("You Have No Write Access to %s"), fs::path{first_backup_file_or_dir}.parent_path().string()));
                            _pCtMainWin->dispatcherErrorMsg.emit();
                            break;
                        }
#if defined(DEBUG_BACKUP_ENCRYPT)
                        spdlog::debug("{} -> {}", tilda_filepath, tilda_filepath.string() + CtConst::CHAR_TILDE);
#endif // DEBUG_BACKUP_ENCRYPT
                    }
                    tilda_filepath = tilda_filepath.string().substr(0, tilda_filepath.string().size()-1);
                }
            }

            if (not fs::move_file(pBackupEncryptData->main_backup, first_backup_file_or_dir)) {
                _pCtMainWin->errorsDEQueue.push_back(str::format(_("You Have No Write Access to %s"), fs::path{first_backup_file_or_dir}.parent_path().string()));
                _pCtMainWin->dispatcherErrorMsg.emit();
            }
#if defined(DEBUG_BACKUP_ENCRYPT)
            else {
                spdlog::debug("{} -> {}", pBackupEncryptData->main_backup, first_backup_file_or_dir);
            }
#endif // DEBUG_BACKUP_ENCRYPT
        }
        else if (CtBackupType::MultiFile == pBackupEncryptData->backupType) {
            const bool need_multi_backup = _pCtConfig->backupCopy and _pCtConfig->backupNum > 0;
            if (not need_multi_backup) {
                (void)fs::remove_all(pBackupEncryptData->main_backup);
#if defined(DEBUG_BACKUP_ENCRYPT)
                spdlog::debug("rm {}", pBackupEncryptData->main_backup);
#endif // DEBUG_BACKUP_ENCRYPT
            }
            else {
                const fs::path first_backup_dir{first_backup_file_or_dir};
                const std::string node_dirname = str::endswith(pBackupEncryptData->main_backup, CtStorageMultiFile::BEFORE_SAVE) ?
                    Glib::path_get_basename(Glib::path_get_dirname(pBackupEncryptData->main_backup)) : Glib::path_get_basename(pBackupEncryptData->main_backup);
                // shift backups with tilda
                if (_pCtConfig->backupNum >= 2) {
                    fs::path tilda_dirpath = first_backup_file_or_dir + str::repeat(CtConst::CHAR_TILDE, _pCtConfig->backupNum - 2).raw();
                    while (str::endswith(tilda_dirpath.string(), CtConst::CHAR_TILDE)) {
                        const fs::path tilda_node_dir_from = tilda_dirpath / node_dirname;
                        if (fs::is_directory(tilda_node_dir_from)) {
                            const fs::path tilda_dirpath_to{tilda_dirpath.string() + CtConst::CHAR_TILDE};
                            const fs::path tilda_node_dir_to = tilda_dirpath_to / node_dirname;
                            if (fs::is_directory(tilda_node_dir_to)) {
                                (void)fs::remove_all(tilda_node_dir_to);
                            }
                            if ( (not fs::is_directory(tilda_dirpath_to) and
                                  g_mkdir_with_parents(tilda_dirpath_to.c_str(), 0755) < 0) or
                                  not _move_dir_with_fallback(tilda_node_dir_from, tilda_node_dir_to) )
                            {
                                spdlog::warn("multifile backup rotation failed, src: {}, dst: {}, src_exists: {}, dst_parent_exists: {}",
                                    tilda_node_dir_from.string(),
                                    tilda_node_dir_to.string(),
                                    fs::exists(tilda_node_dir_from),
                                    fs::is_directory(tilda_dirpath_to));
                                _pCtMainWin->errorsDEQueue.push_back(str::format(_("You Have No Write Access to %s"), first_backup_dir.parent_path().string()));
                                _pCtMainWin->dispatcherErrorMsg.emit();
                                break;
                            }
#if defined(DEBUG_BACKUP_ENCRYPT)
                            spdlog::debug("{} -> {}", tilda_node_dir_from.string(), tilda_node_dir_to.string());
#endif // DEBUG_BACKUP_ENCRYPT
                        }
                        tilda_dirpath = tilda_dirpath.string().substr(0, tilda_dirpath.string().size()-1);
                    }
                }
                const fs::path tilda_node_dir_to = first_backup_dir / node_dirname;
                if (fs::is_directory(tilda_node_dir_to)) {
                    (void)fs::remove_all(tilda_node_dir_to);
                }
                if ( (not fs::is_directory(first_backup_dir) and
                      g_mkdir_with_parents(first_backup_dir.c_str(), 0755) < 0) or
                      not _move_dir_with_fallback(pBackupEncryptData->main_backup, tilda_node_dir_to) )
                {
                    spdlog::warn("multifile backup move failed, src: {}, dst: {}, src_exists: {}, dst_parent_exists: {}",
                        pBackupEncryptData->main_backup,
                        tilda_node_dir_to.string(),
                        fs::exists(pBackupEncryptData->main_backup),
                        fs::is_directory(first_backup_dir));
                    _pCtMainWin->errorsDEQueue.push_back(str::format(_("You Have No Write Access to %s"), fs::path{first_backup_file_or_dir}.parent_path().string()));
                    _pCtMainWin->dispatcherErrorMsg.emit();
                }
#if defined(DEBUG_BACKUP_ENCRYPT)
                else {
                    spdlog::debug("{} -> {}", pBackupEncryptData->main_backup, tilda_node_dir_to.string());
                }
#endif // DEBUG_BACKUP_ENCRYPT
            }
        }
    } // while (_backupEncryptKeepGoing)
#if defined(DEBUG_BACKUP_ENCRYPT)
    spdlog::debug("out _backupEncryptThread");
#endif // DEBUG_BACKUP_ENCRYPT
}

void CtStorageControl::pending_edit_db_node_prop(const gint64 node_id)
{
    if (0 != _syncPending.nodes_to_write_dict.count(node_id)) {
        _syncPending.nodes_to_write_dict[node_id].prop = true;
    }
    else {
        CtStorageNodeState node_state;
        node_state.is_update_of_existing = true;
        node_state.prop = true;
        _syncPending.nodes_to_write_dict[node_id] = node_state;
    }
}

void CtStorageControl::pending_edit_db_node_buff(const gint64 node_id)
{
    if (0 != _syncPending.nodes_to_write_dict.count(node_id)) {
        _syncPending.nodes_to_write_dict[node_id].buff = true;
    }
    else {
        CtStorageNodeState node_state;
        node_state.is_update_of_existing = true;
        node_state.buff = true;
        _syncPending.nodes_to_write_dict[node_id] = node_state;
    }
}

void CtStorageControl::pending_edit_db_node_hier(const gint64 node_id)
{
    if (0 != _syncPending.nodes_to_write_dict.count(node_id)) {
        _syncPending.nodes_to_write_dict[node_id].hier = true;
    }
    else {
        CtStorageNodeState node_state;
        node_state.is_update_of_existing = true;
        node_state.hier = true;
        _syncPending.nodes_to_write_dict[node_id] = node_state;
    }
}

void CtStorageControl::pending_new_db_node(const gint64 node_id)
{
    // If this node was previously scheduled for removal (e.g. undo of a delete,
    // or redo of an add), cancel that removal — the node is alive again.
    _syncPending.nodes_to_rm_set.erase(node_id);
    CtStorageNodeState node_state;
    node_state.is_update_of_existing = false;
    node_state.prop = true;
    node_state.buff = true;
    node_state.hier = true;
    _syncPending.nodes_to_write_dict[node_id] = node_state;
}

void CtStorageControl::pending_rm_db_nodes(const std::vector<gint64>& node_ids)
{
    for (const gint64 node_id : node_ids) {
        if (0 != _syncPending.nodes_to_write_dict.count(node_id)) {
            // no need to write changes to a node that got to be removed
            _syncPending.nodes_to_write_dict.erase(node_id);
        }
        _syncPending.nodes_to_rm_set.insert(node_id);
    }
}

void CtStorageControl::pending_edit_db_bookmarks()
{
    _syncPending.bookmarks_to_write = true;
}

void CtStorageControl::pending_edit_db_timeline()
{
    _syncPending.timeline_to_write = true;
}

void CtStorageControl::pending_hide_timeline_nodes(const std::vector<gint64>& node_ids, const gint64 area_id)
{
    for (const gint64 node_id : node_ids) _syncPending.timeline_nodes_to_hide[node_id] = area_id;
}

std::unique_ptr<CtTimelineStorage> CtStorageControl::_open_timeline() const
{
    return CtTimelineStorage::open(_extracted_file_path, fs::is_directory(_extracted_file_path) ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(_extracted_file_path));
}

fs::path CtStorageControl::_timeline_file() const
{
    return CtTimelineStorage::get_timeline_file_path(_extracted_file_path, fs::is_directory(_extracted_file_path) ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(_extracted_file_path));
}

bool CtStorageControl::_read_timeline()
{
    _timelineStorage = _open_timeline();
    std::vector<CtTimelineEntry> entries = _timelineStorage->readEntries(&_isTimelineRead);
    if (not _isTimelineRead and _timelineStorage->is_damaged() and _put_damaged_timeline_aside()) {
        _timelineStorage = _open_timeline();
        entries = _timelineStorage->readEntries(&_isTimelineRead);
    }
    if (not _isTimelineRead) return false;
    // Not in the panel either, when the file could not be changed
    if (_pCtMainWin->get_protected_areas().hide_timeline_content(entries, _syncPending.timeline_nodes_to_hide)) pending_edit_db_timeline();
    if (entries.empty()) return true;
    CtTimelinePanel* const pPanel = _pCtMainWin->get_timeline_panel();
    const std::vector<CtTimelineEntry> newer = pPanel->get_all_entries();
    // The panel has entries of the file already when another program has replaced it
    const auto f_key = [](const CtTimelineEntry& entry) { return std::make_tuple(entry.nodeId, entry.timestamp, entry.actionType, entry.actionDescription); };
    std::set<std::tuple<gint64, gint64, std::string, std::string>> known;
    for (const CtTimelineEntry& entry : newer) known.insert(f_key(entry));
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const CtTimelineEntry& entry) { return 0u != known.count(f_key(entry)); }), entries.end());
    entries.insert(entries.begin(), newer.begin(), newer.end());
    pPanel->load_entries(entries);
    return true;
}

bool CtStorageControl::hide_protected_content_in_timeline_file(const std::unordered_map<gint64, gint64>& area_by_node)
{
    const CtProtectedAreas& areas = _pCtMainWin->get_protected_areas();
    if (not _password.empty() or (not areas.has_any() and area_by_node.empty())) return true;

    std::unique_ptr<CtTimelineStorage> pOpenedHere;
    CtTimelineStorage* pTimelineStorage = _timelineStorage.get();
    if (not pTimelineStorage) {
        if (not fs::is_regular_file(_timeline_file())) return true;
        pOpenedHere = _open_timeline();
        pTimelineStorage = pOpenedHere.get();
    }
    bool is_read{false};
    std::vector<CtTimelineEntry> entries = pTimelineStorage->readEntries(&is_read);
    if (is_read) {
        if (not areas.hide_timeline_content(entries, area_by_node) or pTimelineStorage->writeEntries(entries)) return true;
        _note_timeline_problem(TimelineProblem::OldText);
    }
    if (not pTimelineStorage->is_damaged()) return false;
    pOpenedHere.reset();
    return _put_damaged_timeline_aside();
}

bool CtStorageControl::is_changed_outside(FILE** ppFile/*= nullptr*/) const
{
    if (0 == _noted.state.mtimeMs or not fs::exists(_file_path)) return false;
    if (_isWriteUnfinished) _finish_failed_write();
    if (_isWriteUnfinished) return false; // it is not in order yet, and another program would have put it in order first
    const NotedFile now = _look_at(_file_path, ppFile);
    if (now.counter.empty() or _noted.counter.empty()) return now.state != _noted.state;
    // some drives give the time in steps of 2 seconds, once the system reads it from them again
    return now.counter != _noted.counter or now.state.size != _noted.state.size or std::abs(now.state.mtimeMs - _noted.state.mtimeMs) > 2000;
}

void CtStorageControl::note_file()
{
    _noted = _look_at(_file_path);
    _isWriteUnfinished = false;
}

// A write of this program failed just after the file was compared. It has the old content, with another time
void CtStorageControl::_finish_failed_write() const
{
    if (const auto pSqlite = dynamic_cast<CtStorageSqlite*>(_storage.get())) pSqlite->finish_failed_write();
    const std::string journal = _file_path.string() + "-journal";
    _isWriteUnfinished = fs::is_regular_file(journal) and fs::file_size(journal) > 0;
    const NotedFile now = _look_at(_file_path);
    if (now.counter == _noted.counter and now.state.size == _noted.state.size) _noted = now;
}

bool CtStorageControl::write_timeline()
{
    if (not _password.empty()) return true;
    if (not _syncPending.timeline_to_write or not _storage or (not _timelineStorage and not _pCtConfig->timelineEnabled)) return true;
    // The panel does not have the entries of a file that could not be read, and they would be lost
    const auto f_write = [this]() { return _write_timeline_entries(_pCtMainWin->get_timeline_panel()->get_all_entries()); };
    bool is_written = (_isTimelineRead or _read_timeline()) and f_write();
    // the new file may have entries of another computer
    if (not is_written and _timelineStorage and _timelineStorage->is_replaced()) is_written = _read_timeline() and f_write();
    if (is_written) {
        _syncPending.timeline_to_write = false;
        _timelineProblem = TimelineProblem::None;
        return true;
    }
    _note_timeline_problem(TimelineProblem::File);
    return false;
}

bool CtStorageControl::_write_timeline_entries(const std::vector<CtTimelineEntry>& entries)
{
    if (_timelineStorage and _timelineStorage->writeEntries(entries)) return true;
    if (_timelineStorage and _timelineStorage->is_replaced()) return false;
    // It may have been opened when it could only be read
    if (not _timelineStorage or not _timelineStorage->is_damaged()) {
        _timelineStorage = _open_timeline();
        if (_timelineStorage->writeEntries(entries)) return true;
    }
    if (not _timelineStorage->is_damaged() or not _put_damaged_timeline_aside()) return false;
    _timelineStorage = _open_timeline();
    return _timelineStorage->writeEntries(entries);
}

bool CtStorageControl::_put_damaged_timeline_aside()
{
    if (_pCtMainWin->no_gui()) return false; // nobody would be told
    const fs::path timeline_file = _timeline_file();
    // Another program may be in the middle of writing it, e.g. one that keeps two folders the same. The next time is soon enough
    const gint64 age = fs::file_age(fs::file_state(timeline_file));
    if (age >= 0 and age < 5000) return false;
    const fs::path aside = timeline_file.string() + ".damaged_" + Glib::DateTime::create_now_local().format("%Y-%m-%d_%H-%M-%S").raw();
    _timelineStorage.reset(); // an open file cannot be moved on Windows
    if (not move_document(timeline_file, aside)) {
        spdlog::error("{} -> {}", timeline_file.string(), aside.string());
        return false;
    }
    if (_isTimelineRead) pending_edit_db_timeline(); // all of it goes in the new file
    _timelineProblem = TimelineProblem::None;
    _timelineMessage = str::format(_("The timeline file of this document is damaged. It is now in %s, and the timeline goes on in a new file."), aside.string());
    if (_pCtMainWin->get_protected_areas().has_any() or not _syncPending.timeline_nodes_to_hide.empty()) {
        _timelineMessage += Glib::ustring{"\n\n"} + old_text_in_timeline_file();
    }
    return true;
}

void CtStorageControl::_note_timeline_problem(const TimelineProblem problem)
{
    // a document that is only read has no history to lose
    if (0 != g_access(_file_path.c_str(), W_OK)) return;
    _timelineProblem = std::max(_timelineProblem, problem);
}

Glib::ustring CtStorageControl::take_timeline_message()
{
    if (_pCtMainWin->no_gui()) return {}; // it waits for somebody who reads it
    Glib::ustring message = std::exchange(_timelineMessage, Glib::ustring{});
    const TimelineProblem problem = std::exchange(_timelineProblem, TimelineProblem::None);
    const bool is_old_text = TimelineProblem::OldText == problem;
    if (TimelineProblem::None == problem or not (is_old_text ? _toldTimelineTexts : _toldTimelineFiles).insert(_file_path.string()).second) return message;
    _toldTimelineFiles.insert(_file_path.string());
    if (not message.empty()) message += "\n\n";
    message += str::format(_("The timeline file %s could not be read or written. The document itself is not affected. CherryTree tries it again at each save, and until then the new entries of the timeline are not in the file."),
                           _timeline_file().string());
    if (is_old_text) message += Glib::ustring{"\n\n"} + old_text_in_timeline_file();
    return message;
}

void CtStorageControl::timeline_switched_on()
{
    if (_storage and _password.empty() and not _isTimelineRead) (void)_read_timeline();
}

void CtStorageControl::add_nodes_from_storage(const fs::path& file_path,
                                              Gtk::TreeModel::iterator parent_iter,
                                              const bool is_folder)
{
    if (is_folder) {
        if (not fs::is_directory(file_path)) {
            throw std::runtime_error(fmt::format("{} not a dir", file_path.string()));
        }
    }
    else {
        if (not fs::is_regular_file(file_path)) {
            throw std::runtime_error(fmt::format("{} not a file", file_path.string()));
        }
    }

    Glib::ustring password;
    fs::path extracted_file_path = file_path;
    if (not is_folder and CtDocEncrypt::True == fs::get_doc_encrypt_from_file_ext(file_path)) {
        extracted_file_path = _extract_file(_pCtMainWin, file_path, password);
        if (extracted_file_path.empty()) {
            // user canceled operation
            return;
        }
        if (extracted_file_path.string() == BAD_ARCHIVE) {
            throw std::runtime_error(str::format(_("'%s' is Not a Valid Archive"), file_path.string()));
        }
    }

    std::unique_ptr<CtStorageEntity> pStorage;
    if (is_folder) {
        pStorage = CtStorageControl::_get_entity_by_type(_pCtMainWin, CtDocType::MultiFile);
    }
    else {
        pStorage = CtStorageControl::_get_entity_by_type(_pCtMainWin, fs::get_doc_type_from_file_ext(extracted_file_path));
    }

    if (not pStorage) throw std::runtime_error("no storage");

    if (auto pSqlite = dynamic_cast<CtStorageSqlite*>(pStorage.get())) {
        const std::vector<Glib::ustring> names = pSqlite->read_protected_node_names(extracted_file_path);
        if (not names.empty() and not _pCtMainWin->no_gui()) {
            Glib::ustring message = Glib::ustring{_("The content of these password protected areas will be left out of the import:")} + "\n";
            for (const Glib::ustring& name : names) message += "\n\t\u2022 " + str::xml_escape(name);
            message += Glib::ustring{"\n\n"} + _("Continue anyway?");
            if (not CtDialogs::question_dialog(message, *_pCtMainWin)) return;
        }
    }

    CtTreeStore& ct_tree_store = _pCtMainWin->get_tree_store();
    const size_t num_before = (parent_iter ? parent_iter->children() : ct_tree_store.get_store()->children()).size();
    const auto nodes_to_write_before = _syncPending.nodes_to_write_dict;
    try {
        pStorage->import_nodes(extracted_file_path, parent_iter);
    }
    catch (...) {
        // the nodes that were read before the one that failed
        ct_tree_store.erase_appended_nodes(parent_iter, num_before);
        _syncPending.nodes_to_write_dict = nodes_to_write_before;
        throw;
    }

    ct_tree_store.nodes_sequences_fix(parent_iter, false);
    // import_nodes created GTK rows only: the document model must know them, and the undo
    if (auto* pBridge = _pCtMainWin->get_command_bridge()) {
        pBridge->recordNewNodes(parent_iter, num_before, "Import " + file_path.filename().string(), &pStorage->get_imported_ids());
    }
    _pCtMainWin->update_window_save_needed();
}

void CtStorageCache::generate_cache(CtMainWin* pCtMainWin, const CtStorageSyncPending* pending, bool for_xml)
{
    std::vector<CtImagePng*> image_list;
    auto& store = pCtMainWin->get_tree_store();
    if (not pending) {
        // all nodes
        std::string error;
        store.get_store()->foreach([&](const Gtk::TreePath&, const Gtk::TreeModel::iterator& iter)->bool{
            CtTreeIter ct_tree_iter = store.to_ct_tree_iter(iter);
            Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ct_tree_iter.get_node_text_buffer();
            if (not pTextBuffer) {
                error = str::format(_("Failed to retrieve the content of the node '%s'"), ct_tree_iter.get_node_name().raw());
                return true; /* true for stop */
            }
            for (auto widget : ct_tree_iter.get_anchored_widgets_fast())
                if (widget->get_type() == CtAnchWidgType::ImagePng) // important to check type
                    if (auto image = dynamic_cast<CtImagePng*>(widget))
                        image_list.emplace_back(image);
            return false; /* false for continue */
        });
        if (not error.empty()) throw std::runtime_error(error);
    }
    else {
        for (const auto& node_pair : pending->nodes_to_write_dict) {
            CtTreeIter ct_tree_iter = store.get_node_from_node_id(node_pair.first);
            if (!ct_tree_iter) continue;
            if (node_pair.second.buff && ct_tree_iter.get_node_is_rich_text()) {
                Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ct_tree_iter.get_node_text_buffer();
                if (not pTextBuffer) {
                    throw std::runtime_error(str::format(_("Failed to retrieve the content of the node '%s'"), ct_tree_iter.get_node_name().raw()));
                }
                for (auto widget : ct_tree_iter.get_anchored_widgets_fast())
                    if (widget->get_type() == CtAnchWidgType::ImagePng) // important to check type
                        if (auto image = dynamic_cast<CtImagePng*>(widget))
                            image_list.emplace_back(image);
            }
        }
    }
    _parallel_fetch_pixbufers(image_list, for_xml);
}

void CtStorageCache::_parallel_fetch_pixbufers(const std::vector<CtImagePng*>& image_widgets, bool for_xml)
{
    _cached_images.clear();

    // auto start = std::chrono::steady_clock::now();

    std::vector<std::pair<CtImagePng*, std::string>> image_pair(image_widgets.size());
    for (size_t i = 0; i < image_widgets.size(); ++i)
        image_pair[i].first = image_widgets[i];

    // replacement for tbb::parallel_for
    CtMiscUtil::parallel_for(0, image_pair.size(), [&](size_t index) {
        auto& pair = image_pair[index];
        pair.second = pair.first->get_raw_blob();
        if (for_xml) pair.second = Glib::Base64::encode(pair.second);
    });

    for (auto& pair : image_pair) {
        _cached_images.emplace(pair);
    }

    //auto end = std::chrono::steady_clock::now();
    //std::chrono::duration<double> elapsed_seconds = end-start;
    //spdlog::debug("{} amount: , {} sec.", __FUNCTION__, elapsed_seconds.count());
}

bool CtStorageCache::get_cached_image(CtImagePng* image, std::string& cached_image)
{
    auto it = _cached_images.find(image);
    if (it == _cached_images.end()) return false;
    cached_image = it->second;
    return true;
}

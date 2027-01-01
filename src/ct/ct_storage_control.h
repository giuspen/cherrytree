/*
 * ct_storage_control.h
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

#pragma once

#include "ct_types.h"
#include "ct_widgets.h"
#include "ct_timeline_storage.h"
#include <glibmm/miscutils.h>
#include <cstdio>
#include <set>
#include <string>
#include <thread>
#include <vector>

class CtMainWin;
class CtTreeStore;
class CtStorageControl
{
public:
    static CtStorageControl* create_dummy_storage(CtMainWin* pCtMainWin);
    static CtStorageControl* load_from(CtMainWin* pCtMainWin,
                                       const fs::path& file_path,
                                       const CtDocType doc_type,
                                       Glib::ustring& error,
                                       Glib::ustring password = "");
    static CtStorageControl* save_as(CtMainWin* pCtMainWin,
                                     const fs::path& file_path,
                                     const CtDocType doc_type,
                                     const Glib::ustring& password,
                                     Glib::ustring& error,
                                     const CtExporting export_type,
                                     const int start_offset = 0,
                                     const int end_offset = -1);
    static bool document_integrity_check_pass(CtMainWin* pCtMainWin,
                                              const fs::path& file_path,
                                              Glib::ustring& error);
    // Moves the file, with the journal of a program that did not end its writing
    static bool move_document(const fs::path& from, const fs::path& to);
    // The backups that this program has made of this document, in both folders of the preferences.
    // The one of the last save is there too
    std::vector<fs::path> get_backup_files();
    // The document as it is in its file can be opened, and has the new protected areas
    bool are_new_areas_in_file() const;
    static void get_first_backup_file_or_dir(std::string& out_first_backup_file_or_dir,
                                             const std::string& file_or_dir_path,
                                             const CtConfig* pCtConfig);
    // For a copy in the same folder. With only the start of the name, because a file system limits its length
    static fs::path get_temporary_path(const fs::path& file_path);

    static std::list<std::pair<CtTreeIter, CtStorageNodeState>> get_sorted_by_level_nodes_to_write(
        CtTreeStore* pCtTreeStore,
        const std::unordered_map<gint64, CtStorageNodeState>& nodes_to_write_dict);

    virtual ~CtStorageControl();

    ThreadSafeDEQueue<std::shared_ptr<CtBackupEncryptData>,1000> backupEncryptDEQueue;

    // Also true, with an error, when the document was saved and only the vacuum failed
    bool save(bool need_vacuum, Glib::ustring& error);
    // The backups, and the archive of a document with a password, are made in another thread
    void wait_backups_done();
    bool try_reopen(Glib::ustring& error);
    Glib::RefPtr<Gtk::TextBuffer> get_delayed_text_buffer(const gint64 node_id,
                                                          const std::string& syntax,
                                                          std::list<CtAnchoredWidget*>& widgets) const;
    fs::path get_embedded_filepath(const CtTreeIter& ct_tree_iter, const std::string& filename) const;
    const fs::path& get_file_path() { return _file_path; }
    // The file is there, and it is not the one that this program has read or written. In the middle of a write the file
    // has to stay open in ppFile: when a program closes a file, Linux and macOS take away all its locks of this file, also the ones of sqlite
    bool is_changed_outside(FILE** ppFile = nullptr) const;
    // The file as it is now is the one of this document
    void note_file();
    // False when entries wait for the next time, because the timeline file could not be read or written
    bool write_timeline();
    // The timeline was switched on in the preferences: its entries in the file go in the panel
    void timeline_switched_on();
    // What the user has to know about the timeline file, or empty. Once for each document and session
    Glib::ustring take_timeline_message();
    // Nodes of a damaged file that had no place in the tree
    size_t get_num_recovered_nodes() const { return _numRecovered; }
    const Glib::ustring& get_password() const { return _password; }
    fs::path get_file_name() { return _file_path.empty() ? "" : _file_path.filename(); }
    fs::path get_file_dir()  { return _file_path.empty() ? "" : _file_path.parent_path(); }

    const CtStorageSyncPending* get_storage_sync_pending() { return &_syncPending; }
    CtStorageEntity*            get_storage_entity() { return _storage.get(); }

    void pending_edit_db_node_prop(const gint64 node_id);
    void pending_edit_db_node_buff(const gint64 node_id);
    void pending_edit_db_node_hier(const gint64 node_id);
    void pending_new_db_node(const gint64 node_id);
    void pending_rm_db_nodes(const std::vector<gint64>& node_ids);
    void pending_edit_db_bookmarks();
    void pending_edit_db_timeline();
    void pending_hide_timeline_nodes(const std::vector<gint64>& node_ids, const gint64 area_id);
    // Replaces in the timeline file the entries on nodes inside password protected areas
    // and on the given nodes. Also with the timeline off, when the document has a file
    // from when it was on. False when the file could not be read or written.
    bool hide_protected_content_in_timeline_file(const std::unordered_map<gint64, gint64>& area_by_node = {});

    /**
     * @brief Add the nodes from an external CT file to the current tree
     * Operates on all CT files, uses the appropraite StorageEntity derivative and extracts
     * encrypted files. All the nodes are added or, when one cannot be read, none.
     * The content of password protected areas is not added, and the user is asked before
     * @param path: The path to the external CT file
     */
    void add_nodes_from_storage(const fs::path& fpath, Gtk::TreeModel::iterator parent_iter, const bool is_folder);

private:
    static std::unique_ptr<CtStorageEntity> _get_entity_by_type(CtMainWin* pCtMainWin, CtDocType file_type);
    static fs::path _extract_file(CtMainWin* pCtMainWin, const fs::path& file_path, Glib::ustring& password);
    // When it fails the previous file_to comes back, or the error says where it is
    static bool     _package_file(const fs::path& file_from, const fs::path& file_to, const Glib::ustring& password, Glib::ustring& error);

    CtStorageControl(CtMainWin* pCtMainWin);

    CtMainWin*                 const _pCtMainWin;
    CtConfig*                  const _pCtConfig;
    fs::path                         _file_path;
    // What the file was when this program read or wrote it
    struct NotedFile {
        fs::FileState state;
        std::string   counter; // sqlite changes it with each write
    };
    mutable NotedFile                _noted;
    mutable bool                     _isWriteUnfinished{false}; // one of this program failed, and sqlite still has to put the old content back
    void _finish_failed_write() const;
    static NotedFile _look_at(const fs::path& file_path, FILE** ppFile = nullptr);
    size_t                           _numRecovered{0u};
    Glib::ustring                    _password;
    fs::path                         _extracted_file_path;
    std::unique_ptr<CtStorageEntity>  _storage;
    std::unique_ptr<CtTimelineStorage> _timelineStorage;
    CtStorageSyncPending             _syncPending;
    bool                             _isTimelineRead{false};

    // Puts the entries of the timeline file in the panel, below the ones that are there
    bool _read_timeline();
    std::unique_ptr<CtTimelineStorage> _open_timeline() const;
    fs::path _timeline_file() const;
    // Replaces the entries of the timeline file, and starts a new file when it is damaged
    bool _write_timeline_entries(const std::vector<CtTimelineEntry>& entries);
    // Gives a damaged timeline file another name. False when it stays where it is
    bool _put_damaged_timeline_aside();
    enum class TimelineProblem {
        None,
        File,    // the entries are not in the file
        OldText  // the file still has text of nodes that are protected now
    };
    void _note_timeline_problem(const TimelineProblem problem);
    TimelineProblem _timelineProblem{TimelineProblem::None};
    Glib::ustring   _timelineMessage;
    // The files that the user knows about, and the ones with old text, in all windows
    static std::set<std::string> _toldTimelineFiles, _toldTimelineTexts;

    std::unique_ptr<std::thread> _pThreadBackupEncrypt;
    void _backupEncryptThread();
    bool _backupEncryptKeepGoing{true};
};

class CtImagePng;
class CtStorageCache
{
public:
    void generate_cache(CtMainWin* pCtMainWin, const CtStorageSyncPending* pending, bool for_xml);
    bool get_cached_image(CtImagePng* image, std::string& cached_image);

private:
    void _parallel_fetch_pixbufers(const std::vector<CtImagePng*>& image_widgets, bool for_xml);

    std::unordered_map<CtImagePng*, std::string> _cached_images;
};

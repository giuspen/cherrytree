/*
 * ct_storage_sqlite.h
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
#include "ct_filesystem.h"
#include "ct_protected_area.h"
#include "ct_drawing.h"
#include <sqlite3.h>
#include <glibmm/refptr.h>
#include <gtkmm/textbuffer.h>
#include <gtkmm/treeiter.h>
#include <unordered_set>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <vector>

class CtMainWin;
class CtAnchoredWidget;
class CtTreeIter;
class CtStorageCache;
struct CtNodeData;

class CtStorageSqlite : public CtStorageEntity
{
public:
    CtStorageSqlite(CtMainWin* pCtMainWin)
     : _pCtMainWin{pCtMainWin}
    {}
    ~CtStorageSqlite();

    // Nodes of a damaged file that had no place in the tree: they are below a new node now
    struct RecoveredNodes {
        size_t num{0u};
        gint64 parent_id{0};
        std::vector<gint64> child_ids;
    };
    const RecoveredNodes& get_recovered_nodes() const { return _recovered; }
    // The error for a file that another program has for itself
    static std::string in_use_text(const fs::path& file_path);
    static bool is_in_use(const fs::path& file_path);
    // Whether the file has one of these nodes (number and creation) without encryption. None when it cannot be read
    static std::optional<bool> has_plain_nodes(const fs::path& file_path, const std::map<gint64, gint64>& nodes);
    // From here on no other program writes, until save_treestore() or cancel_write(). Throws when one is writing
    void begin_write();
    void cancel_write();
    // After an error of the disk, sqlite puts the old content back the next time that it reads. This reads
    void finish_failed_write();

    void close_connect() override;
    void reopen_connect() override;
    void test_connection() override;
    void try_reopen() override;

    bool populate_treestore(const fs::path& file_path, Glib::ustring& error) override;
    // When it fails, a file that was there stays as it was
    bool save_treestore(const fs::path& file_path,
                        const CtStorageSyncPending& syncPending,
                        Glib::ustring& error,
                        const CtExporting export_type,
                        const std::map<gint64, gint64>* pExpoMasterReassign = nullptr,
                        const int start_offset = 0,
                        const int end_offset = -1) override;
    void vacuum() override;
    // The names of the nodes of a file that are protected with a password
    std::vector<Glib::ustring> read_protected_node_names(const fs::path& path);
    // The content of the protected areas is not imported
    void import_nodes(const fs::path& path, const Gtk::TreeModel::iterator& parent_iter) override;

    Glib::RefPtr<Gtk::TextBuffer> get_delayed_text_buffer(const gint64 node_id,
                                                          const std::string& syntax,
                                                          std::list<CtAnchoredWidget*>& widgets) const override;

    fs::path get_embedded_filepath(const CtTreeIter&/*ct_tree_iter*/, const std::string&/*filename*/) const override { return ""; }
    std::optional<std::vector<gint64>> get_nodes_with_images_missing_ocr() const override;

private:
    // Throws when the file is not there, unless it has to be created
    void _open_db(const fs::path& path, const bool create = false);
    void _close_db();
    std::string _database_problems() const;
    // The old connection stays when the file is not good. f_test can throw too
    void _renew_connection(const std::runtime_error& missing, const std::function<void()>& f_test);

    Gtk::TreeModel::iterator _node_from_db(const gint64 node_id,
                                const gint64 master_id,
                                const gint64 sequence,
                                Gtk::TreeModel::iterator parent_iter,
                                const gint64 new_id);

    /**
     * @brief Check that the database contains the required tables
     *
     * @param db
     */
    void                _fix_db_tables();
    /**
     * @brief Get a list of field names for a table
     * @warning Only hardcoded table names should be passed to this method
     * @param table_name
     * @return std::unordered_set<std::string>
     */
    std::unordered_set<std::string> _get_table_field_names(std::string_view table_name);

    void                _image_from_db(const gint64& nodeId, std::list<CtAnchoredWidget*>& anchoredWidgets) const;
    void                _codebox_from_db(const gint64& nodeId, std::list<CtAnchoredWidget*>& anchoredWidgets) const;
    void                _table_from_db(const gint64& nodeId, std::list<CtAnchoredWidget*>& anchoredWidgets) const;

    void                _create_all_tables_in_db();
    // The highest number of a node in the protected areas, 0 when the file does not have it
    gint64              _read_protected_max_id() const;
    void                _write_protected_max_id(const gint64 max_id);
    void                _write_bookmarks_to_db(const std::list<gint64>& bookmarks);
    void                _write_node_to_db(const CtTreeIter* ct_tree_iter,
                                          const gint64 sequence,
                                          const gint64 node_father_id,
                                          const CtStorageNodeState& write_dict,
                                          const int start_offset,
                                          const int end_offset,
                                          CtStorageCache* storage_cache,
                                          const CtExporting export_type,
                                          const std::map<gint64, gint64>* pExpoMasterReassign,
                                          const bool isProtectedRoot);

    struct ChildRow { gint64 node_id; gint64 master_id; gint64 sequence; };
    std::list<ChildRow> _get_children_from_db(const gint64 father_id);
    // The nodes of a damaged file that have no place in the tree, by their parent. The highest ones are below 0
    std::map<gint64, std::vector<ChildRow>> _get_lost_nodes(const std::unordered_set<gint64>& seen_ids) const;
    CtNodeData          _new_node_for_the_lost() const;
    RecoveredNodes      _recovered;
    void                _remove_db_node_with_children(const gint64 node_id);

    void                _exec_no_callback(const char* sqlCmd);
    void                _exec_bind_int64(const char* sqlCmd, const gint64 bind_int64);

    std::vector<CtDrawingCanvas> _drawing_canvases_from_db(gint64 nodeId) const;
    void                _write_drawing_canvases_to_db(gint64 nodeId, const std::vector<CtDrawingCanvas>& canvases);

public:
    // The encrypted blobs of the password protected areas. The table is created
    // on demand so that documents written by older versions gain it silently.
    // Records whose node is gone, or whose node no longer carries the protected
    // bit, are left over from a removed protection: they are skipped and their
    // ids reported through pStaleIdsOut so the caller can delete the rows.
    std::vector<CtProtectedAreaRecord> read_protected_areas(std::vector<gint64>* pStaleIdsOut = nullptr) const;
    void                write_protected_area(const CtProtectedAreaRecord& record);
    void                remove_protected_area(const gint64 nodeId);
private:

public:
    static const char TABLE_PROTECTED_MAX_ID_CREATE[];
    static const char TABLE_NODE_CREATE[];
    static const char TABLE_NODE_INSERT[];
    static const char TABLE_NODE_DELETE[];
    static const char TABLE_CODEBOX_CREATE[];
    static const char TABLE_CODEBOX_INSERT[];
    static const char TABLE_CODEBOX_DELETE[];
    static const char TABLE_TABLE_CREATE[];
    static const char TABLE_TABLE_INSERT[];
    static const char TABLE_TABLE_DELETE[];
    static const char TABLE_IMAGE_CREATE[];
    static const char TABLE_IMAGE_INSERT[];
    static const char TABLE_IMAGE_DELETE[];
    static const char TABLE_CHILDREN_CREATE[];
    static const char TABLE_CHILDREN_INSERT[];
    static const char TABLE_CHILDREN_DELETE[];
    static const char TABLE_BOOKMARK_CREATE[];
    static const char TABLE_BOOKMARK_INSERT[];
    static const char TABLE_BOOKMARK_DELETE[];
    static const char TABLE_DRAWING_CANVAS_CREATE[];
    static const char TABLE_DRAWING_CANVAS_DELETE[];
    static const char TABLE_DRAWING_STROKE_CREATE[];
    static const char TABLE_DRAWING_STROKE_DELETE[];
    static const char TABLE_PROTECTED_AREA_CREATE[];
    static const char TABLE_PROTECTED_AREA_INSERT[];
    static const char TABLE_PROTECTED_AREA_DELETE[];
    static const std::string ERR_SQLITE_PREPV2;
    static const std::string ERR_SQLITE_STEP;
    static const char* safe_sqlite3_column_text(sqlite3_stmt* stmt, int iCol);

private:
    CtMainWin*    _pCtMainWin;
    sqlite3*      _pDb{nullptr};
    fs::path      _file_path;
};

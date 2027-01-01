/*
 * ct_storage_sqlite.cc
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

#include "ct_storage_sqlite.h"
#include "ct_storage_xml.h"
#include "ct_storage_control.h"
#include "ct_main_win.h"
#include "ct_command_bridge.h"
#include "ct_image.h"
#include "ct_crypto.h"
#include "ct_delta_engine.h"
#include "ct_logging.h"
#include "ct_gtk_compat.h"
#include <unistd.h>
#include <optional>
#include <algorithm>
#include <ctime>
#include <utility>

// GtkSourceView 5 removed begin/end_not_undoable_action
#if GTK_SOURCE_MAJOR_VERSION >= 5
#define CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(buf) /* no-op */
#define CT_SOURCE_BUFFER_END_NOT_UNDOABLE(buf)   /* no-op */
#else
#define CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(buf) gtk_source_buffer_begin_not_undoable_action(buf)
#define CT_SOURCE_BUFFER_END_NOT_UNDOABLE(buf)   gtk_source_buffer_end_not_undoable_action(buf)
#endif

const char CtStorageSqlite::TABLE_NODE_CREATE[]{"CREATE TABLE node ("
"node_id INTEGER UNIQUE,"
"name TEXT,"
"txt TEXT,"
"syntax TEXT,"
"tags TEXT,"
"is_ro INTEGER,"        /* is_ro is bitfield [ custom_icon_id | is_readonly ] */
"is_richtxt INTEGER,"   /* is_richtxt is bitfield [ strike | underline | italic | foreground_rgb24 | foreground_set | is_bold | is_rich ] */
"has_codebox INTEGER,"
"has_table INTEGER,"
"has_image INTEGER,"
"level INTEGER,"        /* level is bitfield [ ... | line_wrap | exclude_child_from_search | exclude_me_from_search ] */
"ts_creation INTEGER,"
"ts_lastsave INTEGER"
")"
};
const char CtStorageSqlite::TABLE_NODE_INSERT[]{"INSERT INTO node VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)"};
const char CtStorageSqlite::TABLE_NODE_DELETE[]{"DELETE FROM node WHERE node_id=?"};

const char CtStorageSqlite::TABLE_CODEBOX_CREATE[]{"CREATE TABLE codebox ("
"node_id INTEGER,"
"offset INTEGER,"
"justification TEXT,"
"txt TEXT,"
"syntax TEXT,"
"width INTEGER,"
"height INTEGER,"
"is_width_pix INTEGER,"
"do_highl_bra INTEGER,"
"do_show_linenum INTEGER,"
"ts_creation INTEGER,"
"ts_lastsave INTEGER,"
"auto_resize_h INTEGER,"   /* -1 or NULL: follow the preferences */
"auto_resize_w INTEGER"
")"
};
const char CtStorageSqlite::TABLE_CODEBOX_INSERT[]{"INSERT INTO codebox VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)"};
const char CtStorageSqlite::TABLE_CODEBOX_DELETE[]{"DELETE FROM codebox WHERE node_id=?"};

const char CtStorageSqlite::TABLE_TABLE_CREATE[]{"CREATE TABLE grid ("
"node_id INTEGER,"
"offset INTEGER,"
"justification TEXT,"
"txt TEXT,"
"col_min INTEGER,"
"col_max INTEGER,"
"ts_creation INTEGER,"
"ts_lastsave INTEGER"
")"
};
const char CtStorageSqlite::TABLE_TABLE_INSERT[]{"INSERT INTO grid VALUES(?,?,?,?,?,?,?,?)"};
const char CtStorageSqlite::TABLE_TABLE_DELETE[]{"DELETE FROM grid WHERE node_id=?"};

const char CtStorageSqlite::TABLE_IMAGE_CREATE[]{"CREATE TABLE image ("
"node_id INTEGER,"
"offset INTEGER,"
"justification TEXT,"
"anchor TEXT,"
"png BLOB,"
"filename TEXT,"
"link TEXT,"
"time INTEGER,"
"display_width INTEGER,"
"display_height INTEGER,"
"ts_creation INTEGER,"
"ts_lastsave INTEGER,"
"ocr_text TEXT,"
"ocr_boxes TEXT"
")"
};
const char CtStorageSqlite::TABLE_IMAGE_INSERT[]{"INSERT INTO image VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)"};
const char CtStorageSqlite::TABLE_IMAGE_DELETE[]{"DELETE FROM image WHERE node_id=?"};

const char CtStorageSqlite::TABLE_CHILDREN_CREATE[]{"CREATE TABLE children ("
"node_id INTEGER UNIQUE,"
"father_id INTEGER,"
"sequence INTEGER,"
"master_id INTEGER"
")"
};
const char CtStorageSqlite::TABLE_CHILDREN_INSERT[]{"INSERT INTO children (node_id, father_id, sequence, master_id) VALUES(?,?,?,?)"};
const char CtStorageSqlite::TABLE_CHILDREN_DELETE[]{"DELETE FROM children WHERE node_id=?"};

const char CtStorageSqlite::TABLE_BOOKMARK_CREATE[]{"CREATE TABLE bookmark ("
"node_id INTEGER UNIQUE,"
"sequence INTEGER"
")"
};
const char CtStorageSqlite::TABLE_BOOKMARK_INSERT[]{"INSERT INTO bookmark VALUES(?,?)"};
const char CtStorageSqlite::TABLE_BOOKMARK_DELETE[]{"DELETE FROM bookmark"};

const char CtStorageSqlite::TABLE_DRAWING_CANVAS_CREATE[]{"CREATE TABLE IF NOT EXISTS drawing_canvas ("
"node_id INTEGER,"
"canvas_index INTEGER,"
"x REAL, y REAL, width REAL, height REAL,"
"corner_radius REAL DEFAULT 8.0,"
"name TEXT DEFAULT '',"
"bg_color TEXT DEFAULT '#ffffff',"
"bg_opacity REAL DEFAULT 0.15,"
"show_border_inactive INTEGER DEFAULT 0,"
"ts_creation INTEGER DEFAULT 0,"
"ts_lastsave INTEGER DEFAULT 0,"
"PRIMARY KEY (node_id, canvas_index)"
")"
};
const char CtStorageSqlite::TABLE_DRAWING_CANVAS_DELETE[]{"DELETE FROM drawing_canvas WHERE node_id=?"};

const char CtStorageSqlite::TABLE_PROTECTED_AREA_CREATE[]{"CREATE TABLE IF NOT EXISTS protected_area ("
"node_id INTEGER UNIQUE,"
"version INTEGER,"
"kdf_salt BLOB,"
"kdf_iters INTEGER,"
"iv BLOB,"
"mac BLOB,"
"payload BLOB,"
"ts_lastsave INTEGER"
")"
};

const char CtStorageSqlite::TABLE_PROTECTED_AREA_INSERT[]{"INSERT OR REPLACE INTO protected_area VALUES(?,?,?,?,?,?,?,?)"};

const char CtStorageSqlite::TABLE_PROTECTED_AREA_DELETE[]{"DELETE FROM protected_area WHERE node_id=?"};

// The highest number that a node in the protected areas has had. The numbers are encrypted with their nodes,
// and a new node must not get one of them. Not a column of protected_area, because the programs that
// do not know it write all the columns of that table
const char CtStorageSqlite::TABLE_PROTECTED_MAX_ID_CREATE[]{"CREATE TABLE IF NOT EXISTS protected_max_id (node_id INTEGER)"};

const char CtStorageSqlite::TABLE_DRAWING_STROKE_CREATE[]{"CREATE TABLE IF NOT EXISTS drawing_stroke ("
"node_id INTEGER,"
"canvas_index INTEGER,"
"stroke_index INTEGER,"
"color TEXT, width REAL, opacity REAL DEFAULT 1.0,"
"points TEXT,"
"element_type INTEGER DEFAULT 0,"
"filled INTEGER DEFAULT 0,"
"text_content TEXT DEFAULT '',"
"font_family TEXT DEFAULT 'Sans',"
"font_size REAL DEFAULT 14.0,"
"line_style INTEGER DEFAULT 0,"
"rotation REAL DEFAULT 0.0,"
"arrow_head INTEGER DEFAULT 0,"
"arrow_style INTEGER DEFAULT 0,"
"fill_color TEXT DEFAULT '#ffffff',"
"font_tf_a REAL DEFAULT 1.0,"
"font_tf_b REAL DEFAULT 0.0,"
"font_tf_c REAL DEFAULT 0.0,"
"font_tf_d REAL DEFAULT 1.0,"
"PRIMARY KEY (node_id, canvas_index, stroke_index)"
")"
};
const char CtStorageSqlite::TABLE_DRAWING_STROKE_DELETE[]{"DELETE FROM drawing_stroke WHERE node_id=?"};

/*static*/const std::string CtStorageSqlite::ERR_SQLITE_PREPV2{"!! sqlite3_prepare_v2: "};
/*static*/const std::string CtStorageSqlite::ERR_SQLITE_STEP{"!! sqlite3_step: "};

class Sqlite3StmtAuto
{
public:
    Sqlite3StmtAuto(sqlite3* pDb, const char* sql) { _prepare(pDb, sql); }
    ~Sqlite3StmtAuto() { sqlite3_finalize(_pStmt); }

    operator sqlite3_stmt*() { return _pStmt; }
    bool is_bad() { return not _pStmt; } // it could be operator bool(), but this way it's more explicit in conditions
    // The file has no such table or column, because of its version. Throws when the file cannot be read
    bool is_unknown(sqlite3* pDb) const {
        if (_pStmt) return false;
        if (SQLITE_ERROR == sqlite3_errcode(pDb)) return true;
        throw std::runtime_error(CtStorageSqlite::ERR_SQLITE_PREPV2 + sqlite3_errmsg(pDb));
    }
    // The next row, or false after the last one. Throws when it cannot be read: it must not look like a row that is not there
    bool row() {
        const int result = sqlite3_step(_pStmt);
        if (SQLITE_ROW == result) return true;
        if (SQLITE_DONE == result) return false;
        throw std::runtime_error(CtStorageSqlite::ERR_SQLITE_STEP + sqlite3_errmsg(sqlite3_db_handle(_pStmt)));
    }

private:
    bool _prepare(sqlite3* pDb, const char* sql) { return sqlite3_prepare_v2(pDb, sql, -1, &_pStmt, nullptr) == SQLITE_OK; }

    sqlite3_stmt* _pStmt{nullptr};
};

// Empty when there are none
std::string CtStorageSqlite::_database_problems() const
{
    Sqlite3StmtAuto stmt{_pDb, "PRAGMA quick_check"};
    std::string log_msg;
    int result{sqlite3_errcode(_pDb)};
    while (not stmt.is_bad() and SQLITE_ROW == (result = sqlite3_step(stmt))) {
        const std::string info = safe_sqlite3_column_text(stmt, 0);
        if (log_msg.empty() and info == "ok") return "";
        log_msg += fmt::format(": {}\n", info);
    }
    if (SQLITE_BUSY == result or SQLITE_LOCKED == result) return in_use_text(_file_path);
    // the disk, and not what is in the file
    for (const int code : {SQLITE_IOERR, SQLITE_FULL, SQLITE_CANTOPEN, SQLITE_READONLY}) {
        if (code == (result & 0xff)) return str::format(_("The file %s could not be read or written: %s"), _file_path.string(), sqlite3_errmsg(_pDb));
    }
    spdlog::error("\n=== Database problems report ===\n{}", log_msg);
    return str::format(_("The database file %s is corrupt, see log for more details."), _file_path.string());
}

/*static*/std::string CtStorageSqlite::in_use_text(const fs::path& file_path)
{
    return str::format(_("The file %s is in use by another program. Please try again."), file_path.string());
}

/*static*/bool CtStorageSqlite::is_in_use(const fs::path& file_path)
{
    sqlite3* pDb{nullptr};
    const bool ret = SQLITE_OK == sqlite3_open_v2(file_path.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr) and
                     SQLITE_BUSY == sqlite3_exec(pDb, "SELECT count(*) FROM sqlite_master", nullptr, nullptr, nullptr);
    sqlite3_close(pDb);
    return ret;
}

CtStorageSqlite::~CtStorageSqlite()
{
    _close_db();
}

void CtStorageSqlite::close_connect()
{
    _close_db();
}

void CtStorageSqlite::reopen_connect()
{
    _open_db(_file_path.c_str());
}

void CtStorageSqlite::test_connection()
{
    if (_file_path.empty()) return;

    const auto f_missing = [this]() {
        return std::runtime_error(str::format(_("%s write failed - file is missing. Reattach USB drive or shared resource."), _file_path.string()));
    };
    // The connection stays: with it the pages that are not in memory yet can still be read, to save them in another file
    if (not fs::exists(_file_path)) throw f_missing();

    auto test_readwrite = [&]() {
        try {
            // all of it or nothing, as in a save
            begin_write();
            _exec_no_callback("CREATE TABLE IF NOT EXISTS test_table (id)");
            _exec_no_callback("DROP TABLE IF EXISTS test_table");
            _exec_no_callback("COMMIT");
            return true;
        }
        catch (std::exception& e) {
            spdlog::debug("{} {}", __FUNCTION__, e.what());
            if (_pDb) cancel_write();
            return false;
        }
    };

    if (_pDb && test_readwrite())
        return;

    _renew_connection(f_missing(), [&]() {
        if (not test_readwrite()) {
            throw std::runtime_error(str::format(_("%s write failed - is file blocked by a sync program?"), _file_path.string()));
        }
    });
}

void CtStorageSqlite::try_reopen()
{
    const auto f_missing = [this]() {
        return std::runtime_error(str::format(_("%s reopen failed - file is missing. Reattach USB drive or shared resource."), _file_path.string()));
    };
    if (not fs::exists(_file_path)) throw f_missing(); // the connection stays, see test_connection
    _renew_connection(f_missing(), {});
}

// The old connection stays when the file is not good: the pages that are not in memory may be only there
void CtStorageSqlite::_renew_connection(const std::runtime_error& missing, const std::function<void()>& f_test)
{
    sqlite3* const pOld = std::exchange(_pDb, nullptr);
    g_usleep(500000); // wait 0.5 sec, file can be block by sync program like Dropbox
    try {
        try {
            _open_db(_file_path);
        }
        catch (std::exception& e) {
            spdlog::debug("{} {}", __FUNCTION__, e.what());
            throw missing;
        }
        const std::string problems = _database_problems();
        if (not problems.empty()) throw std::runtime_error(problems);
        if (f_test) f_test();
    }
    catch (...) {
        _close_db();
        _pDb = pOld;
        throw;
    }
    sqlite3_close(pOld);
}

void CtStorageSqlite::begin_write()
{
    _exec_no_callback("BEGIN IMMEDIATE");
}

void CtStorageSqlite::finish_failed_write()
{
    if (_pDb) (void)sqlite3_exec(_pDb, "SELECT count(*) FROM sqlite_master", nullptr, nullptr, nullptr);
}

void CtStorageSqlite::cancel_write()
{
    (void)sqlite3_exec(_pDb, "ROLLBACK", nullptr, nullptr, nullptr);
}

bool CtStorageSqlite::populate_treestore(const fs::path& file_path, Glib::ustring& error)
{
    _close_db();
    try {
        // open db
        _open_db(file_path);
        _file_path = file_path;

        const std::string problems = _database_problems();
        if (not problems.empty()) throw std::runtime_error(problems);
        _exec_no_callback("BEGIN"); // no other program writes while the tree is read

        // load bookmarks
        Sqlite3StmtAuto stmt{_pDb, "SELECT node_id FROM bookmark ORDER BY sequence ASC"};
        if (stmt.is_bad()) {
            throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        }
        while (stmt.row()) {
            const auto bkmrk = sqlite3_column_int64(stmt, 0);
            if (not _isDryRun) {
                _pCtMainWin->get_tree_store().bookmarks_add(bkmrk);
            }
        }

        // load node tree
        std::unordered_set<gint64> seen_ids;
        std::function<void(const ChildRow& child, Gtk::TreeModel::iterator parent_iter)> f_nodes_from_db;
        f_nodes_from_db = [this, &f_nodes_from_db, &seen_ids](const ChildRow& child, Gtk::TreeModel::iterator parent_iter) {
            if (not seen_ids.insert(child.node_id).second) throw std::runtime_error("node " + std::to_string(child.node_id) + " is twice in the tree");
            // The number of the file, also when there are gaps: only the nodes with another number are written
            Gtk::TreeModel::iterator new_iter = _node_from_db(child.node_id,
                                                   child.master_id,
                                                   child.sequence,
                                                   parent_iter,
                                                   -1/*new_id*/);
            for (const ChildRow& sub_child : _get_children_from_db(child.node_id)) {
                f_nodes_from_db(sub_child, new_iter);
            }
        };
        for (const ChildRow& top : _get_children_from_db(0)) {
            f_nodes_from_db(top, Gtk::TreeModel::iterator{});
        }
        if (seen_ids.empty()) {
            // An empty document has no pages either. With pages it has lost its tree, and a save would lose them
            Sqlite3StmtAuto stmtNum{_pDb, "SELECT count(*) FROM node"};
            if (stmtNum.is_bad()) throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
            if (not stmtNum.row() or sqlite3_column_int64(stmtNum, 0) > 0) {
                spdlog::error("{}: {} pages, and no tree", file_path.string(), sqlite3_column_int64(stmtNum, 0));
                throw std::runtime_error(str::format(_("The database file %s is corrupt, see log for more details."), file_path.string()));
            }
        }
        else if (not _isDryRun) {
            _recovered = RecoveredNodes{};
            const auto lost = _get_lost_nodes(seen_ids);
            if (not lost.empty()) {
                CtNodeData newNode = _new_node_for_the_lost();
                _recovered.parent_id = newNode.nodeId;
                std::function<void(gint64, Gtk::TreeModel::iterator)> f_add_lost;
                f_add_lost = [&](const gint64 father_id, Gtk::TreeModel::iterator parent_iter) {
                    const auto it = lost.find(father_id);
                    if (lost.end() == it) return;
                    gint64 lost_sequence{0};
                    for (const ChildRow& row : it->second) {
                        spdlog::warn("node {} has no place in the tree", row.node_id);
                        lost_sequence = 0 == father_id ? lost_sequence + 1 : row.sequence;
                        if (0 == father_id) _recovered.child_ids.push_back(row.node_id);
                        ++_recovered.num;
                        f_add_lost(row.node_id, _node_from_db(row.node_id, row.master_id, lost_sequence, parent_iter, -1/*new_id*/));
                    }
                };
                f_add_lost(0, _pCtMainWin->get_tree_store().append_node(&newNode));
            }
        }

        // the encrypted areas: every one of them starts locked. Not during a dry
        // run: the integrity check re-parses the saved file and must not touch
        // the live areas, which hold the derived keys of what is unlocked.
        if (not _isDryRun) {
            std::vector<gint64> staleAreaIds;
            auto areaRecords = read_protected_areas(&staleAreaIds);
            _pCtMainWin->get_protected_areas().load_records(std::move(areaRecords), staleAreaIds, _read_protected_max_id());
        }

        _exec_no_callback("COMMIT");
        // keep db open for lazy node buffer loading
        return true;
    }
    catch (std::exception& e) {
        _close_db();
        error = e.what();
        return false;
    }
}

bool CtStorageSqlite::save_treestore(const fs::path& file_path,
                                     const CtStorageSyncPending& syncPending,
                                     Glib::ustring& error,
                                     const CtExporting export_type,
                                     const std::map<gint64, gint64>* pExpoMasterReassign/*= nullptr*/,
                                     const int start_offset/*= 0*/,
                                     const int end_offset/*= -1*/)
{
    try {
        // the encrypted areas: an unlocked one is re-sealed from the tree, a locked one
        // already holds its bytes. Before anything is written, because it stops the save
        // when an area cannot be encrypted
        const bool withProtectedAreas = CtExporting::CURRENT_NODE != export_type and
                                        CtExporting::SELECTED_TEXT != export_type;
        std::vector<CtProtectedAreaRecord> areaRecords;
        if (CtExporting::CURRENT_NODE_AND_SUBNODES == export_type) {
            const CtTreeIter topIter = _pCtMainWin->curr_tree_iter();
            areaRecords = _pCtMainWin->get_protected_areas().records_for_save(&topIter);
        }
        else if (withProtectedAreas) areaRecords = _pCtMainWin->get_protected_areas().records_for_save();

        // it's the first time (or an export), a new file will be created
        const bool is_new_file = _pDb == nullptr;
        if (is_new_file) {
            _open_db(file_path, true/*create*/);
            _file_path = file_path;
        }
        // everything is written, or nothing
        if (sqlite3_get_autocommit(_pDb)) begin_write();
        if (is_new_file) {
            _create_all_tables_in_db();
            if ( CtExporting::NONESAVEAS == export_type or
                 CtExporting::ALL_TREE == export_type )
            {
                _write_bookmarks_to_db(_pCtMainWin->get_tree_store().bookmarks_get());
                // the timeline is written by CtTimelineStorage (separate file)
            }
            CtStorageNodeState node_state;
            node_state.is_update_of_existing = false; // no need to delete the prev data
            node_state.prop = true;
            node_state.buff = true;
            node_state.hier = true;

            CtStorageCache storage_cache;
            storage_cache.generate_cache(_pCtMainWin, nullptr/*all nodes*/, false/*for_xml*/);

            // What is exported without the root of its area, or without the subnodes of the root, is not encrypted
            std::set<gint64> encryptedRootIds;
            for (const CtProtectedAreaRecord& record : areaRecords) encryptedRootIds.insert(record.nodeId);

            // function to iterate through the tree
            std::function<void(CtTreeIter, const gint64, const gint64)> f_save_node;
            f_save_node = [&](CtTreeIter ct_tree_iter, const gint64 sequence, const gint64 father_id) {
                const bool is_encrypted = 0u != encryptedRootIds.count(ct_tree_iter.get_node_id());
                _write_node_to_db(&ct_tree_iter,
                                  sequence,
                                  father_id,
                                  node_state,
                                  start_offset,
                                  end_offset,
                                  &storage_cache,
                                  export_type,
                                  pExpoMasterReassign,
                                  is_encrypted);
                if (is_encrypted) return; // the descendants live in the blob, not in rows
                if ( CtExporting::CURRENT_NODE != export_type and
                     CtExporting::SELECTED_TEXT != export_type )
                {
                    gint64 child_sequence{0};
                    CtTreeIter ct_tree_iter_child = ct_tree_iter.first_child();
                    while (ct_tree_iter_child) {
                        ++child_sequence;
                        f_save_node(ct_tree_iter_child, child_sequence, ct_tree_iter.get_node_id());
                        ++ct_tree_iter_child;
                    }
                }
            };

            // saving nodes
            gint64 sequence{0};
            if ( CtExporting::NONESAVEAS == export_type or
                 CtExporting::ALL_TREE == export_type )
            {
                CtTreeIter ct_tree_iter = _pCtMainWin->get_tree_store().get_ct_iter_first();
                while (ct_tree_iter) {
                    ++sequence;
                    f_save_node(ct_tree_iter, sequence, 0);
                    ++ct_tree_iter;
                }
            }
            else {
                CtTreeIter ct_tree_iter = _pCtMainWin->curr_tree_iter();
                f_save_node(ct_tree_iter, sequence, 0);
            }
        }
        // or need just update some info
        else {
            CtStorageCache storage_cache;
            storage_cache.generate_cache(_pCtMainWin, &syncPending, false/*for_xml*/);

            // check db tables columns (for document created with old version)
            if (syncPending.fix_db_tables) {
                _fix_db_tables();
            }
            // update bookmarks
            if (syncPending.bookmarks_to_write) {
                _write_bookmarks_to_db(_pCtMainWin->get_tree_store().bookmarks_get());
            }
            // the timeline is written by CtTimelineStorage (separate file)
            // update changed nodes
            const std::list<std::pair<CtTreeIter, CtStorageNodeState>> nodes_to_write = CtStorageControl::get_sorted_by_level_nodes_to_write(
                &_pCtMainWin->get_tree_store(), syncPending.nodes_to_write_dict);
            // the descendants of a protected root live in the blob, not in rows
            const std::set<gint64> protectedNodeIds = _pCtMainWin->get_protected_areas().node_ids_owned_by_areas();
            std::vector<gint64> onlyInBlob;
            for (const auto& node_pair : nodes_to_write) {
                if (0u != protectedNodeIds.count(node_pair.first.get_node_id())) {
                    onlyInBlob.push_back(node_pair.first.get_node_id());
                    continue;
                }
                CtTreeIter ct_tree_iter_parent = node_pair.first.parent();
                _write_node_to_db(&node_pair.first,
                                  node_pair.first.get_node_sequence(),
                                  ct_tree_iter_parent ? ct_tree_iter_parent.get_node_id() : 0,
                                  node_pair.second,
                                  0,
                                  -1,
                                  &storage_cache,
                                  export_type,
                                  pExpoMasterReassign,
                                  _pCtMainWin->get_protected_areas().is_protected_root(node_pair.first.get_node_id()));
            }
            // remove nodes and their sub nodes
            for (const gint64 node_id : syncPending.nodes_to_rm_set) {
                _remove_db_node_with_children(node_id);
            }
            // they may have rows from before they were protected. After the writes, that take out the nodes that left the area
            for (const gint64 node_id : onlyInBlob) {
                _remove_db_node_with_children(node_id);
            }
            for (const gint64 removedNodeId : _pCtMainWin->get_protected_areas().area_ids_to_remove()) {
                remove_protected_area(removedNodeId);
            }
            // Pages that had no place in the tree: with them the empty document would look like one that has lost its tree
            if (not _pCtMainWin->get_tree_store().get_iter_first()) _exec_no_callback("DELETE FROM node");
        }
        // the encrypted areas, written whole on every save
        if (withProtectedAreas) {
            for (const CtProtectedAreaRecord& record : areaRecords) {
                write_protected_area(record);
            }
            _write_protected_max_id(areaRecords.empty() ? 0 : _pCtMainWin->get_protected_areas().max_node_id());
        }
        _exec_no_callback("COMMIT");
        return true;
    }
    catch (std::exception& e) {
        error = e.what();
    }
    catch (Glib::Error& e) { // not a std::exception in GTK3
        error = e.what();
    }
    if (_pDb) {
        cancel_write();
        finish_failed_write();
    }
    return false;
}

void CtStorageSqlite::vacuum()
{
    spdlog::debug("VACUUM");
    try {
        _exec_no_callback("VACUUM");
        _exec_no_callback("REINDEX");
    }
    catch (std::exception&) {
        // after an error of the disk, sqlite puts the content back the next time that it reads
        (void)sqlite3_exec(_pDb, "SELECT count(*) FROM sqlite_master", nullptr, nullptr, nullptr);
        throw;
    }
}

void CtStorageSqlite::_open_db(const fs::path& path, const bool create/*= false*/)
{
    if (_pDb) return;
    if (sqlite3_open_v2(path.c_str(), &_pDb, SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0), nullptr) != SQLITE_OK) {
        std::string error = sqlite3_errmsg(_pDb);
        sqlite3_close(_pDb); // even after error, _pDb is initialized
        _pDb = nullptr;
        throw std::runtime_error(std::string("sqlite3_open: ") + error);
    }
    // another program may have the file for a moment
    sqlite3_busy_timeout(_pDb, 1500);
    // overwrite what is deleted, so that the text of a node that gets protected does not
    // stay in the file; some sqlite builds have this on by default and others do not
    if (sqlite3_exec(_pDb, "PRAGMA secure_delete=ON", nullptr, nullptr, nullptr) != SQLITE_OK) {
        spdlog::warn("CtStorageSqlite: secure_delete not set: {}", sqlite3_errmsg(_pDb));
    }
}

void CtStorageSqlite::_close_db()
{
    if (not _pDb) return;
    sqlite3_close(_pDb);
    _pDb = nullptr;
    //_file_path = ""; we need file_path for reconnection
}

Gtk::TreeModel::iterator CtStorageSqlite::_node_from_db(const gint64 node_id,
                                             const gint64 master_id,
                                             const gint64 sequence,
                                             Gtk::TreeModel::iterator parent_iter,
                                             const gint64 new_id)
{
    auto uStmt = std::make_unique<Sqlite3StmtAuto>(_pDb, "SELECT name, syntax, tags, is_ro, is_richtxt, level, ts_creation, ts_lastsave FROM node WHERE node_id=?");
    if (uStmt->is_unknown(_pDb)) {
        // an older version of the SQLite db didn't have ts_creation, ts_lastsave
        uStmt.reset(new Sqlite3StmtAuto{_pDb, "SELECT name, syntax, tags, is_ro, is_richtxt, level FROM node WHERE node_id=?"});
        if (uStmt->is_bad()) {
            throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        }
    }

    if (master_id > 0) {
        sqlite3_bind_int64(*uStmt, 1, master_id);
    }
    else {
        sqlite3_bind_int64(*uStmt, 1, node_id);
    }
    if (not uStmt->row()) {
        throw std::runtime_error(std::string("CtDocSqliteStorage: missing node properties for id ") + std::to_string(master_id > 0 ? master_id : node_id));
    }

    CtNodeData nodeData{};
    nodeData.nodeId = new_id == -1 ? node_id : new_id;
    nodeData.sharedNodesMasterId = master_id;
    nodeData.sequence = sequence;

    nodeData.name = safe_sqlite3_column_text(*uStmt, 0);
    nodeData.syntax = safe_sqlite3_column_text(*uStmt, 1);
    nodeData.tags = safe_sqlite3_column_text(*uStmt, 2);
    const gint64 readonly_n_custom_icon_id = sqlite3_column_int64(*uStmt, 3);
    nodeData.isReadOnly = static_cast<bool>(readonly_n_custom_icon_id & 0x01);
    nodeData.customIconId = readonly_n_custom_icon_id >> 1;
    const gint64 richtxt_bold_foreground = sqlite3_column_int64(*uStmt, 4);
    nodeData.isBold = static_cast<bool>((richtxt_bold_foreground >> 1) & 0x01);
    nodeData.isItalic = static_cast<bool>((richtxt_bold_foreground >> 27) & 0x01);
    nodeData.isUnderline = static_cast<bool>((richtxt_bold_foreground >> 28) & 0x01);
    nodeData.isStrikethrough = static_cast<bool>((richtxt_bold_foreground >> 29) & 0x01);
    if (static_cast<bool>((richtxt_bold_foreground >> 2) & 0x01)) {
        char foregroundRgb24[8];
        CtRgbUtil::set_rgb24str_from_rgb24int((richtxt_bold_foreground >> 3) & 0xffffff, foregroundRgb24);
        nodeData.foregroundRgb24 = foregroundRgb24;
    }
    const gint64 exclude_from_search = sqlite3_column_int64(*uStmt, 5);
    nodeData.excludeMeFromSearch = exclude_from_search & 0x01;
    nodeData.excludeChildrenFromSearch = exclude_from_search & 0x02;
    nodeData.lineWrap = exclude_from_search & 0x04;
    nodeData.hideMeFromAgent = exclude_from_search & 0x10;
    nodeData.hideChildrenFromAgent = exclude_from_search & 0x20;
    nodeData.tsCreation = sqlite3_column_int64(*uStmt, 6);
    nodeData.tsLastSave = sqlite3_column_int64(*uStmt, 7);

    nodeData.drawingCanvases = _drawing_canvases_from_db(master_id > 0 ? master_id : node_id);

    if (_isDryRun) {
        return Gtk::TreeModel::iterator{};
    }

    // buffer for imported node should be loaded now because file will be closed
    if (new_id != -1 and master_id <= 0/*no need for shared non master*/) {
        nodeData.pTextBuffer = get_delayed_text_buffer(node_id, nodeData.syntax, nodeData.anchoredWidgets);
        if (not nodeData.pTextBuffer) throw std::runtime_error(str::format(_("Failed to retrieve the content of the node '%s'"), nodeData.name.raw()));
    }

    return _pCtMainWin->get_tree_store().append_node(&nodeData, &parent_iter);
}

Glib::RefPtr<Gtk::TextBuffer> CtStorageSqlite::get_delayed_text_buffer(const gint64 node_id,
                                                                       const std::string& syntax,
                                                                       std::list<CtAnchoredWidget*>& widgets) const
{
    Sqlite3StmtAuto stmt{_pDb, "SELECT txt, has_codebox, has_table, has_image FROM node WHERE node_id=?"};
    if (stmt.is_bad()) {
        spdlog::error("{}: {}", ERR_SQLITE_PREPV2, sqlite3_errmsg(_pDb));
        return Glib::RefPtr<Gtk::TextBuffer>{};
    }

    sqlite3_bind_int64(stmt, 1, node_id);
    if (not stmt.row()) {
        spdlog::error("!! missing node properties for id {}", node_id);
        return Glib::RefPtr<Gtk::TextBuffer>{};
    }

    Glib::RefPtr<Gtk::TextBuffer> rRetTextBuffer;
    const char* textContent = safe_sqlite3_column_text(stmt, 0);
    if (CtConst::RICH_TEXT_ID != syntax) {
        rRetTextBuffer = _pCtMainWin->get_new_text_buffer(textContent);
    }
    else {
        rRetTextBuffer = CtStorageXmlHelper{_pCtMainWin}.create_buffer_no_widgets(syntax, textContent);
        if (not rRetTextBuffer) {
            spdlog::error("!! xml read, node {}", node_id);
            return rRetTextBuffer;
        }
        // also the objects that the page does not announce
        const auto f_is_table = [this](const char* sql) { return not Sqlite3StmtAuto{_pDb, sql}.is_unknown(_pDb); };
        if (sqlite3_column_int64(stmt, 1) or f_is_table("SELECT node_id FROM codebox")) _codebox_from_db(node_id, widgets);
        if (sqlite3_column_int64(stmt, 2) or f_is_table("SELECT node_id FROM grid")) _table_from_db(node_id, widgets);
        if (sqlite3_column_int64(stmt, 3) or f_is_table("SELECT node_id FROM image")) _image_from_db(node_id, widgets);

        widgets.sort([](const CtAnchoredWidget* w1, const CtAnchoredWidget* w2) { return w1->getOffset() < w2->getOffset(); });
        #if GTK_SOURCE_MAJOR_VERSION < 5
        auto pGtkSourceBuffer = GTK_SOURCE_BUFFER(rRetTextBuffer->gobj());
        #endif
        CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(pGtkSourceBuffer);
        for (auto widget : widgets) {
            widget->insertInTextBuffer(rRetTextBuffer);
        }
        CT_SOURCE_BUFFER_END_NOT_UNDOABLE(pGtkSourceBuffer);
        rRetTextBuffer->set_modified(false);
    }
    return rRetTextBuffer;
}

void CtStorageSqlite::_image_from_db(const gint64& nodeId, std::list<CtAnchoredWidget*>& anchoredWidgets) const
{
    Sqlite3StmtAuto stmt{_pDb, "SELECT * FROM image WHERE node_id=? ORDER BY offset ASC"};
    if (stmt.is_bad()) {
        throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
    }
    sqlite3_bind_int64(stmt, 1, nodeId);

    while (stmt.row()) {
        int charOffset = sqlite3_column_int64(stmt, 1);
        Glib::ustring justification = safe_sqlite3_column_text(stmt, 2);
        if (justification.empty()) justification = CtConst::TAG_PROP_VAL_LEFT;

        const gint64 tsCreation = sqlite3_column_int64(stmt, 10);
        const gint64 tsLastSave = sqlite3_column_int64(stmt, 11);

        // image
        const Glib::ustring anchorName = safe_sqlite3_column_text(stmt, 3);
        if (not anchorName.empty()) {
            CtAnchorExpCollState expCollState{CtAnchorExpCollState::None};
            if (0 != CtStrUtil::is_header_anchor_name(anchorName)) {
                const Glib::ustring link = safe_sqlite3_column_text(stmt, 6); // link field used in anchors for else
                if (strstr(link.c_str(), "state:coll")) expCollState = CtAnchorExpCollState::Collapsed;
                else expCollState = CtAnchorExpCollState::Expanded;
            }
            anchoredWidgets.push_back(new CtImageAnchor{_pCtMainWin, anchorName, expCollState, charOffset, justification});
        }
        else {
            fs::path fileName = safe_sqlite3_column_text(stmt, 5);
            const void* pBlob = sqlite3_column_blob(stmt, 4);
            const int blobSize = sqlite3_column_bytes(stmt, 4);
            const std::string rawBlob(reinterpret_cast<const char*>(pBlob), static_cast<size_t>(blobSize));
            if (not fileName.empty()) {
                if (fileName == CtHorizLine::SpecialFilename) {
                    anchoredWidgets.push_back(new CtHorizLine{_pCtMainWin, charOffset, justification});
                }
                else if (fileName == CtImageLatex::LatexSpecialFilename) {
                    anchoredWidgets.push_back(new CtImageLatex{_pCtMainWin,
                                                               rawBlob,
                                                               charOffset,
                                                               justification,
                                                               CtImageEmbFile::get_next_unique_id()});
                }
                else {
                    fileName = CtImageEmbFile::sanitize_filename(fileName);
                    const time_t timeSeconds = sqlite3_column_int64(stmt, 7);
                    anchoredWidgets.push_back(new CtImageEmbFile{_pCtMainWin,
                                                                 fileName,
                                                                 rawBlob,
                                                                 timeSeconds,
                                                                 charOffset,
                                                                 justification,
                                                                 CtImageEmbFile::get_next_unique_id(),
                                                                 ""});
                }
            }
            else {
                const Glib::ustring link = safe_sqlite3_column_text(stmt, 6);
                auto* pImage = new CtImagePng{_pCtMainWin, rawBlob, link, charOffset, justification};
                const int displayWidth = static_cast<int>(std::clamp<sqlite3_int64>(sqlite3_column_int64(stmt, 8), 0, 100000));
                const int displayHeight = static_cast<int>(std::clamp<sqlite3_int64>(sqlite3_column_int64(stmt, 9), 0, 100000));
                if (displayWidth > 0 and displayHeight > 0) {
                    pImage->set_display_size(displayWidth, displayHeight);
                }
                const Glib::ustring ocrText = safe_sqlite3_column_text(stmt, 12);
                if (not ocrText.empty()) {
                    pImage->set_ocr_text(ocrText);
                }
                const std::string ocrBoxes = safe_sqlite3_column_text(stmt, 13);
                if (not ocrBoxes.empty()) {
                    pImage->set_ocr_boxes(ocrBoxes);
                }
                anchoredWidgets.push_back(pImage);
            }
        }
        anchoredWidgets.back()->setTsCreation(tsCreation);
        anchoredWidgets.back()->setTsLastSave(tsLastSave);
    }
}

void CtStorageSqlite::_codebox_from_db(const gint64& nodeId ,std::list<CtAnchoredWidget*>& anchoredWidgets) const
{
    Sqlite3StmtAuto stmt{_pDb, "SELECT * FROM codebox WHERE node_id=? ORDER BY offset ASC"};
    if (stmt.is_bad()) {
        throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
    }
    sqlite3_bind_int64(stmt, 1, nodeId);

    while (stmt.row()) {
        int charOffset = sqlite3_column_int64(stmt, 1);
        Glib::ustring justification = safe_sqlite3_column_text(stmt, 2);
        if (justification.empty()) justification = CtConst::TAG_PROP_VAL_LEFT;

        const Glib::ustring textContent = safe_sqlite3_column_text(stmt, 3);
        const Glib::ustring syntaxHighlighting = safe_sqlite3_column_text(stmt, 4);
        const int frameWidth = sqlite3_column_int64(stmt, 5);
        const int frameHeight = sqlite3_column_int64(stmt, 6);
        const bool widthInPixels = sqlite3_column_int64(stmt, 7);
        const bool highlightBrackets = sqlite3_column_int64(stmt, 8);
        const bool showLineNumbers = sqlite3_column_int64(stmt, 9);
        const gint64 tsCreation = sqlite3_column_int64(stmt, 10);
        const gint64 tsLastSave = sqlite3_column_int64(stmt, 11);
        // a .ctb file written before these columns has 12 of them
        auto f_autoResize = [&stmt](const int iCol)->std::optional<bool>{
            if (sqlite3_column_count(stmt) <= iCol or SQLITE_NULL == sqlite3_column_type(stmt, iCol)) return std::nullopt;
            const gint64 val = sqlite3_column_int64(stmt, iCol);
            if (val < 0) return std::nullopt;
            return val != 0;
        };
        const std::optional<bool> autoResizeH = f_autoResize(12);
        const std::optional<bool> autoResizeW = f_autoResize(13);

        auto* pCodebox = new CtCodebox(_pCtMainWin,
                                       textContent,
                                       syntaxHighlighting,
                                       frameWidth,
                                       frameHeight,
                                       charOffset,
                                       justification,
                                       widthInPixels,
                                       highlightBrackets,
                                       showLineNumbers);
        pCodebox->setTsCreation(tsCreation);
        pCodebox->setTsLastSave(tsLastSave);
        if (autoResizeH.has_value() or autoResizeW.has_value()) pCodebox->set_auto_resize(autoResizeH, autoResizeW);
        anchoredWidgets.push_back(pCodebox);
    }
}

void CtStorageSqlite::_table_from_db(const gint64& nodeId, std::list<CtAnchoredWidget*>& anchoredWidgets) const
{
    Sqlite3StmtAuto stmt{_pDb, "SELECT * FROM grid WHERE node_id=? ORDER BY offset ASC"};
    if (stmt.is_bad()) {
        throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
    }
    sqlite3_bind_int64(stmt, 1, nodeId);

    while (stmt.row()) {
        int charOffset = sqlite3_column_int64(stmt, 1);
        Glib::ustring justification = safe_sqlite3_column_text(stmt, 2);
        if (justification.empty()) justification = CtConst::TAG_PROP_VAL_LEFT;

        const char* textContent = safe_sqlite3_column_text(stmt, 3);
        const int colWidthDefault = sqlite3_column_int64(stmt, 5);
        const gint64 tsCreation = sqlite3_column_int64(stmt, 6);
        const gint64 tsLastSave = sqlite3_column_int64(stmt, 7);

        CtStorageXmlHelper xmlHelper{_pCtMainWin};

        // Try rich table first — needs full XML parsing to get formatting + embedded widgets
        xmlpp::DomParser richParser;
        if (CtXmlHelper::safe_parse_memory(richParser, textContent)) {
            auto* rootElem = richParser.get_document()->get_root_node();
            if (CtStrUtil::is_str_true(rootElem->get_attribute_value("is_rich"))) {
                CtTableColWidths tableColWidths;
                const Glib::ustring colWidthsStr = rootElem->get_attribute_value("col_widths");
                if (not colWidthsStr.empty()) {
                    tableColWidths = CtStrUtil::gstring_split_to_int(colWidthsStr.c_str(), ",");
                }
                auto* pTable = xmlHelper._create_rich_table_from_xml(rootElem, charOffset, justification,
                                                                      colWidthDefault, tableColWidths);
                if (pTable) {
                    pTable->setTsCreation(tsCreation);
                    pTable->setTsLastSave(tsLastSave);
                }
                anchoredWidgets.push_back(pTable);
                continue;
            }
        }

        CtTableMatrix tableMatrix;
        CtTableColWidths tableColWidths;
        bool is_light{false};
        if (xmlHelper.populate_table_matrix(tableMatrix, textContent, tableColWidths, is_light))
        {
            CtAnchoredWidget* pTable;
            if (is_light) {
                pTable = new CtTableLight{_pCtMainWin, tableMatrix, colWidthDefault, charOffset, justification, tableColWidths};
            }
            else {
                pTable = new CtTableHeavy{_pCtMainWin, tableMatrix, colWidthDefault, charOffset, justification, tableColWidths};
            }
            pTable->setTsCreation(tsCreation);
            pTable->setTsLastSave(tsLastSave);
            anchoredWidgets.push_back(pTable);
        }
        else {
            throw std::runtime_error("table xml read, node " + std::to_string(nodeId));
        }
    }
}

void CtStorageSqlite::_create_all_tables_in_db()
{
    _exec_no_callback(TABLE_NODE_CREATE);
    _exec_no_callback(TABLE_CODEBOX_CREATE);
    _exec_no_callback(TABLE_TABLE_CREATE);
    _exec_no_callback(TABLE_IMAGE_CREATE);
    _exec_no_callback(TABLE_CHILDREN_CREATE);
    _exec_no_callback(TABLE_BOOKMARK_CREATE);
    _exec_no_callback(TABLE_DRAWING_CANVAS_CREATE);
    _exec_no_callback(TABLE_DRAWING_STROKE_CREATE);
    _exec_no_callback(TABLE_PROTECTED_AREA_CREATE);
}

std::optional<std::vector<gint64>> CtStorageSqlite::get_nodes_with_images_missing_ocr() const
{
    // PNG images are the rows with neither a filename (latex, embedded file,
    // horizontal line) nor an anchor; scanned ones always have ocr_boxes
    Sqlite3StmtAuto stmt{_pDb, "SELECT DISTINCT node_id FROM image"
                               " WHERE IFNULL(filename,'')='' AND IFNULL(anchor,'')='' AND IFNULL(ocr_boxes,'')=''"};
    if (stmt.is_bad()) {
        return std::nullopt;
    }
    std::vector<gint64> nodeIds;
    while (stmt.row()) {
        nodeIds.push_back(sqlite3_column_int64(stmt, 0));
    }
    // the images in the cells of tables are in the XML of the table
    Sqlite3StmtAuto stmtGrid{_pDb, "SELECT node_id, txt FROM grid WHERE INSTR(txt,'<encoded_png')>0"};
    if (stmtGrid.is_bad()) {
        return std::nullopt;
    }
    while (stmtGrid.row()) {
        const std::string xml = safe_sqlite3_column_text(stmtGrid, 1);
        for (size_t pos = xml.find("<encoded_png"); pos != std::string::npos; pos = xml.find("<encoded_png", pos + 1u)) {
            const std::string tag = xml.substr(pos, xml.find('>', pos) - pos);
            auto f_has = [&tag](const char* attribute) { return tag.find(attribute) != std::string::npos; };
            if (f_has(" filename=") or f_has(" anchor=") or f_has(" ocr_boxes=")) continue;
            nodeIds.push_back(sqlite3_column_int64(stmtGrid, 0));
            break;
        }
    }
    std::sort(nodeIds.begin(), nodeIds.end());
    nodeIds.erase(std::unique(nodeIds.begin(), nodeIds.end()), nodeIds.end());
    return nodeIds;
}

std::vector<CtProtectedAreaRecord> CtStorageSqlite::read_protected_areas(std::vector<gint64>* pStaleIdsOut/*= nullptr*/) const
{
    std::vector<CtProtectedAreaRecord> records;
    Sqlite3StmtAuto checkStmt{_pDb, "SELECT name FROM sqlite_master WHERE type='table' AND name='protected_area'"};
    if (checkStmt.is_bad() or not checkStmt.row()) {
        return records; // documents written before this feature simply have no areas
    }
    // the left join lets a missing node row be told apart from a present one
    Sqlite3StmtAuto stmt{_pDb, "SELECT p.node_id, p.version, p.kdf_salt, p.kdf_iters, p.iv, p.mac, p.payload, p.ts_lastsave,"
                               " n.node_id IS NOT NULL, IFNULL(n.level,0)"
                               " FROM protected_area p LEFT JOIN node n ON n.node_id = p.node_id"};
    if (stmt.is_unknown(_pDb)) return records;

    auto f_blob_at = [&stmt](const int iCol)->std::string{
        const void* pBlob = sqlite3_column_blob(stmt, iCol);
        const int numBytes = sqlite3_column_bytes(stmt, iCol);
        if (not pBlob or numBytes <= 0) return std::string{};
        return std::string{static_cast<const char*>(pBlob), static_cast<size_t>(numBytes)};
    };
    while (stmt.row()) {
        CtProtectedAreaRecord record;
        record.nodeId = sqlite3_column_int64(stmt, 0);
        record.envelope.version = sqlite3_column_int(stmt, 1);
        record.envelope.kdfSalt = f_blob_at(2);
        // a damaged number would take hours
        const gint64 kdfIterations = sqlite3_column_int64(stmt, 3);
        record.envelope.kdfIterations = kdfIterations < 0 or kdfIterations > CtCrypto::MAX_KDF_ITERATIONS ? 0u : static_cast<unsigned>(kdfIterations);
        record.envelope.iv = f_blob_at(4);
        record.envelope.mac = f_blob_at(5);
        record.envelope.payload = f_blob_at(6);
        record.tsLastSave = sqlite3_column_int64(stmt, 7);

        const bool nodeExists = 0 != sqlite3_column_int(stmt, 8);
        const bool nodeIsMarked = 0 != (sqlite3_column_int64(stmt, 9) & 0x08);
        if (not nodeExists or not nodeIsMarked) {
            spdlog::warn("protected areas: dropping the stale blob of node {}", record.nodeId);
            if (pStaleIdsOut) pStaleIdsOut->push_back(record.nodeId);
            continue;
        }
        records.push_back(std::move(record));
    }
    return records;
}

/*static*/std::optional<bool> CtStorageSqlite::has_plain_nodes(const fs::path& file_path, const std::map<gint64, gint64>& nodes)
{
    sqlite3* pDb{nullptr};
    const auto on_scope_exit = scope_guard([&pDb](void*) { sqlite3_close(pDb); });
    if (SQLITE_OK != sqlite3_open_v2(file_path.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr)) return std::nullopt;
    sqlite3_busy_timeout(pDb, 1500);
    try {
        std::set<gint64> encrypted;
        {
            Sqlite3StmtAuto stmt{pDb, "SELECT p.node_id FROM protected_area p JOIN node n ON n.node_id = p.node_id WHERE n.level & 8"};
            while (not stmt.is_unknown(pDb) and stmt.row()) encrypted.insert(sqlite3_column_int64(stmt, 0));
        }
        const bool hasTime = not Sqlite3StmtAuto{pDb, "SELECT ts_creation FROM node"}.is_unknown(pDb);
        Sqlite3StmtAuto stmt{pDb, hasTime ? "SELECT node_id, ts_creation FROM node" : "SELECT node_id, 0 FROM node"};
        if (stmt.is_bad()) return std::nullopt;
        while (stmt.row()) {
            const auto it = nodes.find(sqlite3_column_int64(stmt, 0));
            if (nodes.end() == it or 0u != encrypted.count(it->first)) continue;
            // a deleted node can have had the same number
            if (0 == it->second or 0 == sqlite3_column_int64(stmt, 1) or sqlite3_column_int64(stmt, 1) == it->second) return true;
        }
        return false;
    }
    catch (const std::exception& e) {
        spdlog::warn("{} {}: {}", __FUNCTION__, file_path.string(), e.what());
        return std::nullopt;
    }
}

void CtStorageSqlite::write_protected_area(const CtProtectedAreaRecord& record)
{
    _exec_no_callback(TABLE_PROTECTED_AREA_CREATE);
    Sqlite3StmtAuto stmt{_pDb, TABLE_PROTECTED_AREA_INSERT};
    if (stmt.is_bad()) throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));

    sqlite3_bind_int64(stmt, 1, record.nodeId);
    sqlite3_bind_int(stmt, 2, record.envelope.version);
    sqlite3_bind_blob(stmt, 3, record.envelope.kdfSalt.data(), static_cast<int>(record.envelope.kdfSalt.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, static_cast<gint64>(record.envelope.kdfIterations));
    sqlite3_bind_blob(stmt, 5, record.envelope.iv.data(), static_cast<int>(record.envelope.iv.size()), SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt, 6, record.envelope.mac.data(), static_cast<int>(record.envelope.mac.size()), SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt, 7, record.envelope.payload.data(), static_cast<int>(record.envelope.payload.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 8, record.tsLastSave);
    if (sqlite3_step(stmt) != SQLITE_DONE) throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
}

void CtStorageSqlite::remove_protected_area(const gint64 nodeId)
{
    _exec_no_callback(TABLE_PROTECTED_AREA_CREATE);
    _exec_bind_int64(TABLE_PROTECTED_AREA_DELETE, nodeId);
}

gint64 CtStorageSqlite::_read_protected_max_id() const
{
    Sqlite3StmtAuto stmt{_pDb, "SELECT MAX(node_id) FROM protected_max_id"};
    // a file of an older version does not have the table
    return not stmt.is_unknown(_pDb) and stmt.row() ? sqlite3_column_int64(stmt, 0) : 0;
}

void CtStorageSqlite::_write_protected_max_id(const gint64 max_id)
{
    if (_read_protected_max_id() == max_id) return;
    if (0 == max_id) {
        _exec_no_callback("DROP TABLE IF EXISTS protected_max_id");
        return;
    }
    _exec_no_callback(TABLE_PROTECTED_MAX_ID_CREATE);
    _exec_no_callback("DELETE FROM protected_max_id");
    _exec_bind_int64("INSERT INTO protected_max_id VALUES(?)", max_id);
}

void CtStorageSqlite::_write_bookmarks_to_db(const std::list<gint64>& bookmarks)
{
    _exec_no_callback(TABLE_BOOKMARK_DELETE);

    Sqlite3StmtAuto stmt{_pDb, TABLE_BOOKMARK_INSERT};
    if (stmt.is_bad())
        throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));

    gint64 sequence{0};
    for (gint64 bookmark : bookmarks) {
        ++sequence;
        sqlite3_bind_int64(stmt, 1, bookmark);
        sqlite3_bind_int64(stmt, 2, sequence);
        if (sqlite3_step(stmt) != SQLITE_DONE)
            throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
        sqlite3_reset(stmt);
    }
}

void CtStorageSqlite::_write_node_to_db(const CtTreeIter* ct_tree_iter,
                                        const gint64 sequence,
                                        const gint64 node_father_id,
                                        const CtStorageNodeState& node_state,
                                        const int start_offset,
                                        const int end_offset,
                                        CtStorageCache* storage_cache,
                                        const CtExporting export_type,
                                        const std::map<gint64, gint64>* pExpoMasterReassign,
                                        const bool isProtectedRoot)
{
    const gint64 node_id = ct_tree_iter->get_node_id();
    gint64 master_id = ct_tree_iter->get_node_shared_master_id();
    if (CtExporting::SELECTED_TEXT == export_type or
        CtExporting::CURRENT_NODE == export_type)
    {
        // this is the only node that we are exporting, so we certainly drop the master
        if (0 != master_id) {
            master_id = 0;
        }
    }
    else if (CtExporting::CURRENT_NODE_AND_SUBNODES == export_type) {
        if (master_id > 0 and pExpoMasterReassign and 0u != pExpoMasterReassign->count(master_id)) {
            const gint64 reassigned_master_id = pExpoMasterReassign->at(master_id);
            if (reassigned_master_id != node_id) {
                master_id = reassigned_master_id;
            }
            else {
                // the reassigned master node is me
                master_id = 0;
            }
        }
    }

    // write hier
    if (node_state.hier) {
        // Always clear old hierarchy first — a node marked as "new" may already
        // have a DB row from a prior save (e.g. undo-of-delete then redo-of-add).
        _exec_bind_int64(TABLE_CHILDREN_DELETE, node_id);
        Sqlite3StmtAuto stmt{_pDb, TABLE_CHILDREN_INSERT};
        if (stmt.is_bad()) {
            throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        }
        sqlite3_bind_int64(stmt, 1, node_id);
        sqlite3_bind_int64(stmt, 2, node_father_id);
        sqlite3_bind_int64(stmt, 3, sequence);
        sqlite3_bind_int64(stmt, 4, master_id);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
        }
    }

    if (master_id > 0) {
        // shared non master nodes do not have a node row
        return;
    }

    /* is_ro is bitfield [ custom_icon_id | is_readonly ] */
    gint64 is_ro = ct_tree_iter->get_node_read_only();
    is_ro |= (ct_tree_iter->get_node_custom_icon_id() << 1);
    /* is_richtxt is bitfield [ strike | underline | italic | foreground_rgb24 | foreground_set | is_bold | is_rich ] */
    gint64 is_richtxt = ct_tree_iter->get_node_is_rich_text();
    if (ct_tree_iter->get_node_is_bold()) {
        is_richtxt |= 0x02;
    }
    if (ct_tree_iter->get_node_is_italic()) {
        is_richtxt |= (static_cast<gint64>(1) << 27);
    }
    if (ct_tree_iter->get_node_is_underline()) {
        is_richtxt |= (static_cast<gint64>(1) << 28);
    }
    if (ct_tree_iter->get_node_is_strikethrough()) {
        is_richtxt |= (static_cast<gint64>(1) << 29);
    }
    if (not ct_tree_iter->get_node_foreground().empty()) {
        is_richtxt |= 0x04;
        is_richtxt |= CtRgbUtil::get_rgb24int_from_str_any(ct_tree_iter->get_node_foreground().c_str()+1) << 3;
    }
    /* level is bitfield [ ... | hide_child_from_agent | hide_me_from_agent | is_protected_root | line_wrap | exclude_child_from_search | exclude_me_from_search ] */
    gint64 exclude_from_search = ct_tree_iter->get_node_is_excluded_from_search();
    if (ct_tree_iter->get_node_children_are_excluded_from_search()) {
        exclude_from_search |= 0x02;
    }
    if (ct_tree_iter->get_node_line_wrap()) {
        exclude_from_search |= 0x04;
    }
    // Bit 3 mirrors CtProtectedAreas, which is authoritative. It is written so
    // that a protected_area row can be recognised as stale on load, and it never
    // leaves this layer: nothing above the storage reads it.
    if (isProtectedRoot) {
        exclude_from_search |= 0x08;
    }
    if (ct_tree_iter->get_node_is_hidden_from_agent()) {
        exclude_from_search |= 0x10;
    }
    if (ct_tree_iter->get_node_children_are_hidden_from_agent()) {
        exclude_from_search |= 0x20;
    }

    // write widgets
    // The content of a protected root lives in its encrypted blob, never in the
    // node row. Its widgets get no rows either, and any left from before it was
    // protected are deleted here.
    bool has_codebox{false};
    bool has_table{false};
    bool has_image{false};
    if (node_state.buff) {
        if ((is_richtxt & 0x01) or node_state.prop or isProtectedRoot) {
            // Always clear old widgets — a "new" node may have stale DB rows.
            _exec_bind_int64(TABLE_CODEBOX_DELETE, node_id);
            _exec_bind_int64(TABLE_TABLE_DELETE, node_id);
            _exec_bind_int64(TABLE_IMAGE_DELETE, node_id);
        }
        if ((is_richtxt & 0x01) and not isProtectedRoot) {
            for (CtAnchoredWidget* pAnchoredWidget : ct_tree_iter->get_anchored_widgets(start_offset, end_offset)) {
                if (not pAnchoredWidget->to_sqlite(_pDb, node_id, start_offset >= 0 ? -start_offset : 0, storage_cache))
                    throw std::runtime_error("couldn't save widget");
                switch (pAnchoredWidget->get_type()) {
                    case CtAnchWidgType::CodeBox: has_codebox = true; break;
                    case CtAnchWidgType::TableLight: [[fallthrough]];
                    case CtAnchWidgType::TableHeavy: [[fallthrough]];
                    case CtAnchWidgType::TableRich: has_table = true; break;
                    default: has_image = true;
                }
            }
        }
    }

    // if only node prop to write / no buffer
    if (node_state.prop and not node_state.buff) {
        Sqlite3StmtAuto stmt{_pDb, "UPDATE node SET name=?, syntax=?, tags=?, is_ro=?, is_richtxt=?, level=? WHERE node_id=?"};
        if (stmt.is_bad()) {
            throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        }
        const std::string node_name = ct_tree_iter->get_node_name();
        const std::string node_syntax = ct_tree_iter->get_node_syntax_highlighting();
        const std::string node_tags = ct_tree_iter->get_node_tags();
        sqlite3_bind_text(stmt, 1, node_name.c_str(), node_name.size(), SQLITE_STATIC);
        sqlite3_bind_text(stmt, 2, node_syntax.c_str(), node_syntax.size(), SQLITE_STATIC);
        sqlite3_bind_text(stmt, 3, node_tags.c_str(), node_tags.size(), SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 4, is_ro);
        sqlite3_bind_int64(stmt, 5, is_richtxt);
        sqlite3_bind_int64(stmt, 6, exclude_from_search);
        sqlite3_bind_int64(stmt, 7, node_id);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
        }
    }
    // write node buffer (with or without node prop)
    else if (node_state.buff) {
        // get buffer content
        std::string node_txt;
        if (isProtectedRoot) {
            // The real content is in the protected_area blob. A rich text node
            // still needs a well formed empty document here: get_delayed_text_buffer
            // parses this column, and a literally empty string makes it throw.
            if (is_richtxt & 0x01) {
                xmlpp::Document xml_doc;
                xml_doc.create_root_node("node");
                node_txt = xml_doc.write_to_string();
            }
            // for plain text and code an empty string is exactly right
        }
        else if (is_richtxt & 0x01) {
            xmlpp::Document xml_doc;
            xml_doc.create_root_node("node");
            CtStorageXmlHelper{_pCtMainWin}.save_buffer_no_widgets_to_xml(xml_doc.get_root_node(),
                ct_tree_iter->get_node_text_buffer(), start_offset, end_offset, 'n');
            node_txt = xml_doc.write_to_string();
        }
        else {
            const auto text_buffer = ct_tree_iter->get_node_text_buffer();
            if (end_offset < 0) {
                node_txt = text_buffer->get_text();
            }
            else {
                node_txt = text_buffer->get_iter_at_offset(start_offset).get_text(text_buffer->get_iter_at_offset(end_offset));
            }
        }

        // full node rewrite (buf + prop)
        if (node_state.prop) {
            // Always delete first — see children table comment above.
            _exec_bind_int64(TABLE_NODE_DELETE, node_id);
            Sqlite3StmtAuto stmt{_pDb, TABLE_NODE_INSERT};
            if (stmt.is_bad()) {
                throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
            }
            const std::string node_name = ct_tree_iter->get_node_name();
            const std::string node_syntax = ct_tree_iter->get_node_syntax_highlighting();
            const std::string node_tags = ct_tree_iter->get_node_tags();
            sqlite3_bind_int64(stmt, 1, node_id);
            sqlite3_bind_text(stmt, 2, node_name.c_str(), node_name.size(), SQLITE_STATIC);
            sqlite3_bind_text(stmt, 3, node_txt.c_str(), node_txt.size(), SQLITE_STATIC);
            sqlite3_bind_text(stmt, 4, node_syntax.c_str(), node_syntax.size(), SQLITE_STATIC);
            sqlite3_bind_text(stmt, 5, node_tags.c_str(), node_tags.size(), SQLITE_STATIC);
            sqlite3_bind_int64(stmt, 6, is_ro);
            sqlite3_bind_int64(stmt, 7, is_richtxt);
            sqlite3_bind_int64(stmt, 8, has_codebox);
            sqlite3_bind_int64(stmt, 9, has_table);
            sqlite3_bind_int64(stmt, 10, has_image);
            sqlite3_bind_int64(stmt, 11, exclude_from_search);
            sqlite3_bind_int64(stmt, 12, ct_tree_iter->get_node_creating_time());
            sqlite3_bind_int64(stmt, 13, ct_tree_iter->get_node_modification_time());
            if (sqlite3_step(stmt) != SQLITE_DONE) {
                throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
            }
        }
        // only node buff rewrite
        else {
            Sqlite3StmtAuto stmt{_pDb, "UPDATE node SET txt=?, syntax=?, is_richtxt=?, has_codebox=?, has_table=?, has_image=?, ts_lastsave=? WHERE node_id=?"};
            if (stmt.is_bad()) {
                throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
            }
            const std::string node_syntax = ct_tree_iter->get_node_syntax_highlighting();
            sqlite3_bind_text(stmt, 1, node_txt.c_str(), node_txt.size(), SQLITE_STATIC);
            sqlite3_bind_text(stmt, 2, node_syntax.c_str(), node_syntax.size(), SQLITE_STATIC);
            sqlite3_bind_int64(stmt, 3, is_richtxt);
            sqlite3_bind_int64(stmt, 4, has_codebox);
            sqlite3_bind_int64(stmt, 5, has_table);
            sqlite3_bind_int64(stmt, 6, has_image);
            sqlite3_bind_int64(stmt, 7, ct_tree_iter->get_node_modification_time());
            sqlite3_bind_int64(stmt, 8, node_id);
            if (sqlite3_step(stmt) != SQLITE_DONE) {
                throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
            }
        }
    }

    // write drawing canvases from the document model; a protected root keeps
    // its canvases inside the encrypted blob only, so its rows are cleared
    if (node_state.buff) {
        if (isProtectedRoot) {
            _write_drawing_canvases_to_db(node_id, {});
        }
        else {
            auto* bridge = _pCtMainWin->get_command_bridge();
            if (bridge && bridge->isActive()) {
                auto nodeModel = bridge->getDocumentModel()->getNodeById(node_id);
                if (nodeModel) {
                    _write_drawing_canvases_to_db(node_id, nodeModel->getDrawingCanvases());
                }
            }
        }
    }
}

std::list<CtStorageSqlite::ChildRow> CtStorageSqlite::_get_children_from_db(const gint64 father_id)
{
    auto uStmt = std::make_unique<Sqlite3StmtAuto>(_pDb, "SELECT node_id, master_id, sequence FROM children WHERE father_id=? ORDER BY sequence ASC");
    if (uStmt->is_unknown(_pDb)) {
        // an older version of the SQLite db didn't have master_id
        uStmt.reset(new Sqlite3StmtAuto{_pDb, "SELECT node_id, 0, sequence FROM children WHERE father_id=? ORDER BY sequence ASC"});
        if (uStmt->is_bad()) {
            throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        }
    }
    std::list<ChildRow> node_children;
    sqlite3_bind_int64(*uStmt, 1, father_id);
    while (uStmt->row()) {
        node_children.push_back(ChildRow{sqlite3_column_int64(*uStmt, 0), sqlite3_column_int64(*uStmt, 1), sqlite3_column_int64(*uStmt, 2)});
    }
    return node_children;
}

std::map<gint64, std::vector<CtStorageSqlite::ChildRow>> CtStorageSqlite::_get_lost_nodes(const std::unordered_set<gint64>& seen_ids) const
{
    struct LostNode { gint64 father_id; ChildRow row; };
    std::map<gint64, LostNode> lostById;
    const auto f_read = [&](const char* sql) {
        Sqlite3StmtAuto stmt{_pDb, sql};
        if (stmt.is_bad()) throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        while (stmt.row()) {
            const gint64 node_id = sqlite3_column_int64(stmt, 0);
            if (0 != node_id and 0u == seen_ids.count(node_id)) lostById[node_id] = LostNode{sqlite3_column_int64(stmt, 1), ChildRow{node_id, sqlite3_column_int64(stmt, 2), sqlite3_column_int64(stmt, 3)}};
        }
    };
    // a file of an older version does not have master_id
    if (Sqlite3StmtAuto{_pDb, "SELECT master_id FROM children"}.is_unknown(_pDb)) {
        f_read("SELECT n.node_id, c.father_id, 0, c.sequence FROM node n LEFT JOIN children c ON c.node_id=n.node_id");
    }
    else {
        f_read("SELECT n.node_id, c.father_id, c.master_id, c.sequence FROM node n LEFT JOIN children c ON c.node_id=n.node_id");
        // the nodes that show the page of another one have no page of their own
        f_read("SELECT node_id, father_id, master_id, sequence FROM children WHERE master_id IN (SELECT node_id FROM node)");
    }
    std::map<gint64, std::vector<ChildRow>> childrenOf;
    for (const auto& [node_id, lost] : lostById) childrenOf[lost.father_id].push_back(lost.row);
    for (auto& [father_id, rows] : childrenOf) {
        std::stable_sort(rows.begin(), rows.end(), [](const ChildRow& a, const ChildRow& b) { return a.sequence < b.sequence; });
    }

    std::map<gint64, std::vector<ChildRow>> ret;
    std::unordered_set<gint64> placed;
    for (const auto& [node_id, lost] : lostById) {
        if (0u != placed.count(node_id)) continue;
        // up to the highest one, or once around when they are below each other
        gint64 top_id{node_id};
        std::unordered_set<gint64> passed{top_id};
        for (gint64 father_id = lost.father_id; 0u != lostById.count(father_id) and passed.insert(father_id).second; father_id = lostById.at(father_id).father_id) {
            top_id = father_id;
        }
        placed.insert(top_id);
        ret[0].push_back(lostById.at(top_id).row);
        std::vector<gint64> fathers{top_id};
        while (not fathers.empty()) {
            const gint64 father_id = fathers.back();
            fathers.pop_back();
            const auto it = childrenOf.find(father_id);
            if (childrenOf.end() == it) continue;
            for (const ChildRow& row : it->second) {
                if (not placed.insert(row.node_id).second) continue;
                ret[father_id].push_back(row);
                fathers.push_back(row.node_id);
            }
        }
    }
    return ret;
}

CtNodeData CtStorageSqlite::_new_node_for_the_lost() const
{
    gint64 max_id = _read_protected_max_id();
    for (const char* sql : {"SELECT MAX(node_id) FROM node", "SELECT MAX(node_id) FROM children"}) {
        Sqlite3StmtAuto stmt{_pDb, sql};
        if (stmt.is_bad()) throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        if (stmt.row()) max_id = std::max<gint64>(max_id, sqlite3_column_int64(stmt, 0));
    }
    Sqlite3StmtAuto stmt{_pDb, "SELECT MAX(sequence) FROM children WHERE father_id=0"};
        if (stmt.is_bad()) throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
    CtNodeData nodeData{};
    nodeData.nodeId = max_id + 1;
    nodeData.sequence = (stmt.row() ? sqlite3_column_int64(stmt, 0) : 0) + 1;
    nodeData.name = _("Recovered Nodes");
    nodeData.syntax = CtConst::RICH_TEXT_ID;
    nodeData.tsCreation = std::time(nullptr);
    nodeData.tsLastSave = nodeData.tsCreation;
    nodeData.pTextBuffer = _pCtMainWin->get_new_text_buffer();
    return nodeData;
}

void CtStorageSqlite::_remove_db_node_with_children(const gint64 node_id)
{
    _exec_bind_int64(TABLE_CODEBOX_DELETE, node_id);
    _exec_bind_int64(TABLE_TABLE_DELETE, node_id);
    _exec_bind_int64(TABLE_IMAGE_DELETE, node_id);
    _exec_bind_int64(TABLE_DRAWING_CANVAS_DELETE, node_id);
    _exec_bind_int64(TABLE_DRAWING_STROKE_DELETE, node_id);
    _exec_bind_int64(TABLE_NODE_DELETE, node_id);
    _exec_bind_int64(TABLE_CHILDREN_DELETE, node_id);
    // a protected root takes its encrypted blob with it
    remove_protected_area(node_id);

    for (const ChildRow& child : _get_children_from_db(node_id)) {
        _remove_db_node_with_children(child.node_id);
    }
}

void CtStorageSqlite::_exec_no_callback(const char* sqlCmd)
{
    char* p_err_msg{nullptr};
    if (SQLITE_OK != sqlite3_exec(_pDb, sqlCmd, nullptr, nullptr, &p_err_msg)) {
        std::string msg = std::string("!! sqlite3 '") + sqlCmd + "': " + p_err_msg;
        sqlite3_free(p_err_msg);
        throw std::runtime_error(msg);
    }
}

void CtStorageSqlite::_exec_bind_int64(const char* sqlCmd, const gint64 bind_int64)
{
    Sqlite3StmtAuto stmt{_pDb, sqlCmd};
    if (stmt.is_bad()) {
        throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
    }
    sqlite3_bind_int64(stmt, 1, bind_int64);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
    }
}

std::vector<Glib::ustring> CtStorageSqlite::read_protected_node_names(const fs::path& path)
{
    _open_db(path);
    std::vector<Glib::ustring> names;
    // a file without areas may not have the table
    Sqlite3StmtAuto stmt{_pDb, "SELECT n.name FROM protected_area p JOIN node n ON n.node_id = p.node_id WHERE n.level & 8 ORDER BY n.name"};
    while (not stmt.is_unknown(_pDb) and stmt.row()) names.push_back(safe_sqlite3_column_text(stmt, 0));
    return names;
}

void CtStorageSqlite::import_nodes(const fs::path& path, const Gtk::TreeModel::iterator& parent_iter)
{
    _open_db(path); // storage is temp so can just open db
    const std::string problems = _database_problems();
    if (not problems.empty()) throw std::runtime_error(problems);

    std::map<gint64,gint64>& imported_ids_remap = _importedIds;
    _exec_no_callback("BEGIN"); // no other program writes while it is read
    std::list<CtTreeIter> nodes_shared_non_master;
    CtTreeStore& ct_tree_store = _pCtMainWin->get_tree_store();
    std::function<void(const ChildRow& child, const gint64 sequence, Gtk::TreeModel::iterator parent_iter)> f_nodes_from_db;
    f_nodes_from_db = [&](const ChildRow& child, const gint64 sequence, Gtk::TreeModel::iterator parent_iter) {
        const gint64 new_id = ct_tree_store.node_id_get();
        Gtk::TreeModel::iterator new_iter = _node_from_db(child.node_id,
                                               child.master_id,
                                               sequence,
                                               parent_iter,
                                               new_id);
        imported_ids_remap[child.node_id] = new_id;
        CtTreeIter node_iter = ct_tree_store.to_ct_tree_iter(new_iter);
        node_iter.pending_new_db_node();
        if (child.master_id > 0) {
            nodes_shared_non_master.push_back(ct_tree_store.to_ct_tree_iter(new_iter));
        }
        gint64 child_sequence{0};
        for (const ChildRow& sub_child : _get_children_from_db(child.node_id)) {
            f_nodes_from_db(sub_child, ++child_sequence, node_iter);
        }
    };
    gint64 sequence{0};
    for (const ChildRow& top : _get_children_from_db(0)) {
        f_nodes_from_db(top, ++sequence, parent_iter);
    }
    std::unordered_set<gint64> seen_ids;
    for (const auto& [node_id, new_id] : imported_ids_remap) seen_ids.insert(node_id);
    const auto lost = _get_lost_nodes(seen_ids);
    if (not lost.empty()) {
        CtNodeData newNode = _new_node_for_the_lost();
        newNode.nodeId = ct_tree_store.node_id_get();
        newNode.sequence = ++sequence;
        const Gtk::TreeModel::iterator lost_iter = ct_tree_store.append_node(&newNode, &parent_iter);
        std::function<void(gint64, Gtk::TreeModel::iterator)> f_add_lost;
        f_add_lost = [&](const gint64 father_id, Gtk::TreeModel::iterator father_iter) {
            const auto it = lost.find(father_id);
            if (lost.end() == it) return;
            gint64 lost_sequence{0};
            for (const ChildRow& row : it->second) {
                const gint64 new_id = ct_tree_store.node_id_get();
                const Gtk::TreeModel::iterator new_iter = _node_from_db(row.node_id, row.master_id, ++lost_sequence, father_iter, new_id);
                imported_ids_remap[row.node_id] = new_id;
                if (row.master_id > 0) nodes_shared_non_master.push_back(ct_tree_store.to_ct_tree_iter(new_iter));
                f_add_lost(row.node_id, new_iter);
            }
        };
        f_add_lost(0, lost_iter);
    }
    _close_db();
    for (CtTreeIter& ctTreeIter : nodes_shared_non_master) {
        // the shared node master id is remapped after the import
        const gint64 origMasterId = ctTreeIter.get_node_shared_master_id();
        const auto it = imported_ids_remap.find(origMasterId);
        if (imported_ids_remap.end() == it) {
            spdlog::error("!! unexp missing master id {} from remap", origMasterId);
        }
        else {
            ctTreeIter.set_node_shared_master_id(it->second);
        }
    }
}

std::unordered_set<std::string> CtStorageSqlite::_get_table_field_names(std::string_view table_name)
{
    // Note, possible SQL injection - Table names passed to this should be hardcoded
    auto fields_info_pragma = fmt::format("PRAGMA table_info({})", table_name);
    Sqlite3StmtAuto stmt{_pDb, fields_info_pragma.c_str()};

    std::unordered_set<std::string> fields;
    while (stmt.row()) {
        // Name is the second column
        std::string name = safe_sqlite3_column_text(stmt, 1);
        fields.emplace(std::move(name));
    }
    return fields;
}

void CtStorageSqlite::_fix_db_tables()
{
    const static std::vector<std::vector<std::string>> tables = {
        {"node", "ts_creation", "INTEGER", "ts_lastsave", "INTEGER"},
        {"image", "filename", "TEXT", "link", "TEXT", "time", "TEXT", "display_width", "INTEGER", "display_height", "INTEGER", "ts_creation", "INTEGER", "ts_lastsave", "INTEGER", "ocr_text", "TEXT", "ocr_boxes", "TEXT"},
        {"codebox", "ts_creation", "INTEGER", "ts_lastsave", "INTEGER", "auto_resize_h", "INTEGER", "auto_resize_w", "INTEGER"},
        {"grid", "ts_creation", "INTEGER", "ts_lastsave", "INTEGER"},
        {"children", "master_id", "INTEGER"},
    };
    try {
        for (const auto& table : tables) {
            auto& table_name = table[0];
            auto node_fields = _get_table_field_names(table_name);
            for (auto field = table.begin() + 1; field != table.end(); field += 2) {
                if (node_fields.find(*field) == node_fields.end()) {
                    auto sql = fmt::format("ALTER TABLE {} ADD COLUMN {} {}", table_name, *field, *(field + 1));
                    _exec_no_callback(sql.c_str());
                }
                // Stop us going off the end
                if ((field + 1) == table.end()) break;
            }
        }
    }
    catch(std::runtime_error& e) {
        throw std::runtime_error(fmt::format("Error while adding mising column to table: {}", e.what()));
    }
}

const char* CtStorageSqlite::safe_sqlite3_column_text(sqlite3_stmt* stmt, int iCol)
{
    const char* pStr = reinterpret_cast<const char*>(sqlite3_column_text(stmt, iCol));
    return pStr ? pStr : "";
}

std::vector<CtDrawingCanvas> CtStorageSqlite::_drawing_canvases_from_db(gint64 nodeId) const
{
    std::vector<CtDrawingCanvas> canvases;

    // ensure tables exist (older DBs won't have them)
    Sqlite3StmtAuto checkStmt{_pDb, "SELECT name FROM sqlite_master WHERE type='table' AND name='drawing_canvas'"};
    if (checkStmt.is_bad() || not checkStmt.row()) {
        return canvases;
    }

    // migrate older schemas that lack the new columns
    sqlite3_exec(_pDb, "ALTER TABLE drawing_canvas ADD COLUMN name TEXT DEFAULT ''", nullptr, nullptr, nullptr);
    sqlite3_exec(_pDb, "ALTER TABLE drawing_canvas ADD COLUMN bg_color TEXT DEFAULT '#ffffff'", nullptr, nullptr, nullptr);
    sqlite3_exec(_pDb, "ALTER TABLE drawing_canvas ADD COLUMN bg_opacity REAL DEFAULT 0.15", nullptr, nullptr, nullptr);
    sqlite3_exec(_pDb, "ALTER TABLE drawing_canvas ADD COLUMN show_border_inactive INTEGER DEFAULT 0", nullptr, nullptr, nullptr);
    sqlite3_exec(_pDb, "ALTER TABLE drawing_canvas ADD COLUMN ts_creation INTEGER DEFAULT 0", nullptr, nullptr, nullptr);
    sqlite3_exec(_pDb, "ALTER TABLE drawing_canvas ADD COLUMN ts_lastsave INTEGER DEFAULT 0", nullptr, nullptr, nullptr);

    Sqlite3StmtAuto cStmt{_pDb, "SELECT canvas_index, x, y, width, height, corner_radius, name, bg_color, bg_opacity, show_border_inactive, ts_creation, ts_lastsave FROM drawing_canvas WHERE node_id=? ORDER BY canvas_index"};
    if (cStmt.is_unknown(_pDb)) return canvases;
    sqlite3_bind_int64(cStmt, 1, nodeId);

    while (cStmt.row()) {
        CtDrawingCanvas canvas;
        int canvasIdx = sqlite3_column_int(cStmt, 0);
        canvas.x = sqlite3_column_double(cStmt, 1);
        canvas.y = sqlite3_column_double(cStmt, 2);
        canvas.width = sqlite3_column_double(cStmt, 3);
        canvas.height = sqlite3_column_double(cStmt, 4);
        canvas.cornerRadius = sqlite3_column_double(cStmt, 5);
        canvas.name = safe_sqlite3_column_text(cStmt, 6);
        std::string bgCol = safe_sqlite3_column_text(cStmt, 7);
        if (!bgCol.empty()) canvas.bgColor = bgCol;
        double bgOp = sqlite3_column_double(cStmt, 8);
        if (sqlite3_column_type(cStmt, 8) != SQLITE_NULL) canvas.bgOpacity = bgOp;
        canvas.showBorderWhenInactive = sqlite3_column_int(cStmt, 9) != 0;
        canvas.tsCreation = sqlite3_column_int64(cStmt, 10);
        canvas.tsLastSave = sqlite3_column_int64(cStmt, 11);

        // migrate older schemas that lack new stroke columns
        // Order must match CREATE TABLE so positional INSERT works on migrated DBs
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN element_type INTEGER DEFAULT 0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN filled INTEGER DEFAULT 0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN text_content TEXT DEFAULT ''", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN font_family TEXT DEFAULT 'Sans'", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN font_size REAL DEFAULT 14.0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN line_style INTEGER DEFAULT 0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN rotation REAL DEFAULT 0.0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN arrow_head INTEGER DEFAULT 0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN arrow_style INTEGER DEFAULT 0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN fill_color TEXT DEFAULT '#ffffff'", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN font_tf_a REAL DEFAULT 1.0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN font_tf_b REAL DEFAULT 0.0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN font_tf_c REAL DEFAULT 0.0", nullptr, nullptr, nullptr);
        sqlite3_exec(_pDb, "ALTER TABLE drawing_stroke ADD COLUMN font_tf_d REAL DEFAULT 1.0", nullptr, nullptr, nullptr);

        // load strokes for this canvas
        Sqlite3StmtAuto sStmt{_pDb, "SELECT color, width, opacity, points, element_type, filled, text_content, font_family, font_size, line_style, rotation, arrow_head, arrow_style, fill_color, font_tf_a, font_tf_b, font_tf_c, font_tf_d FROM drawing_stroke WHERE node_id=? AND canvas_index=? ORDER BY stroke_index"};
        if (!sStmt.is_unknown(_pDb)) {
            sqlite3_bind_int64(sStmt, 1, nodeId);
            sqlite3_bind_int(sStmt, 2, canvasIdx);
            while (sStmt.row()) {
                CtDrawingStroke stroke;
                stroke.color = safe_sqlite3_column_text(sStmt, 0);
                stroke.lineWidth = sqlite3_column_double(sStmt, 1);
                stroke.opacity = sqlite3_column_double(sStmt, 2);
                std::string pointsStr = safe_sqlite3_column_text(sStmt, 3);
                stroke.type = static_cast<CtDrawingElementType>(sqlite3_column_int(sStmt, 4));
                stroke.filled = sqlite3_column_int(sStmt, 5) != 0;
                stroke.textContent = safe_sqlite3_column_text(sStmt, 6);
                std::string ff = safe_sqlite3_column_text(sStmt, 7);
                if (!ff.empty()) stroke.fontFamily = ff;
                if (sqlite3_column_type(sStmt, 8) != SQLITE_NULL) stroke.fontSize = sqlite3_column_double(sStmt, 8);
                stroke.lineStyle = static_cast<CtDrawingLineStyle>(sqlite3_column_int(sStmt, 9));
                if (sqlite3_column_type(sStmt, 10) != SQLITE_NULL) stroke.rotation = sqlite3_column_double(sStmt, 10);
                stroke.arrowHead = static_cast<CtDrawingArrowHead>(sqlite3_column_int(sStmt, 11));
                stroke.arrowStyle = static_cast<CtDrawingArrowStyle>(sqlite3_column_int(sStmt, 12));
                {
                    std::string fc = safe_sqlite3_column_text(sStmt, 13);
                    if (!fc.empty()) stroke.fillColor = fc;
                }
                if (sqlite3_column_type(sStmt, 14) != SQLITE_NULL) stroke.fontTransform.a = sqlite3_column_double(sStmt, 14);
                if (sqlite3_column_type(sStmt, 15) != SQLITE_NULL) stroke.fontTransform.b = sqlite3_column_double(sStmt, 15);
                if (sqlite3_column_type(sStmt, 16) != SQLITE_NULL) stroke.fontTransform.c = sqlite3_column_double(sStmt, 16);
                if (sqlite3_column_type(sStmt, 17) != SQLITE_NULL) stroke.fontTransform.d = sqlite3_column_double(sStmt, 17);
                stroke.points = CtDeltaEngine::deserializePoints(pointsStr);
                canvas.strokes.push_back(std::move(stroke));
            }
        }

        canvases.push_back(std::move(canvas));
    }

    return canvases;
}

void CtStorageSqlite::_write_drawing_canvases_to_db(gint64 nodeId, const std::vector<CtDrawingCanvas>& canvases)
{
    _exec_no_callback(TABLE_DRAWING_CANVAS_CREATE);
    _exec_no_callback(TABLE_DRAWING_STROKE_CREATE);
    _exec_bind_int64(TABLE_DRAWING_CANVAS_DELETE, nodeId);
    _exec_bind_int64(TABLE_DRAWING_STROKE_DELETE, nodeId);

    for (size_t ci = 0; ci < canvases.size(); ++ci) {
        const auto& canvas = canvases[ci];
        Sqlite3StmtAuto cIns{_pDb, "INSERT INTO drawing_canvas VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)"};
        if (cIns.is_bad()) throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
        sqlite3_bind_int64(cIns, 1, nodeId);
        sqlite3_bind_int(cIns, 2, static_cast<int>(ci));
        sqlite3_bind_double(cIns, 3, canvas.x);
        sqlite3_bind_double(cIns, 4, canvas.y);
        sqlite3_bind_double(cIns, 5, canvas.width);
        sqlite3_bind_double(cIns, 6, canvas.height);
        sqlite3_bind_double(cIns, 7, canvas.cornerRadius);
        sqlite3_bind_text(cIns, 8, canvas.name.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(cIns, 9, canvas.bgColor.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(cIns, 10, canvas.bgOpacity);
        sqlite3_bind_int(cIns, 11, canvas.showBorderWhenInactive ? 1 : 0);
        sqlite3_bind_int64(cIns, 12, canvas.tsCreation);
        sqlite3_bind_int64(cIns, 13, canvas.tsLastSave);
        if (sqlite3_step(cIns) != SQLITE_DONE) throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));

        for (size_t si = 0; si < canvas.strokes.size(); ++si) {
            const auto& stroke = canvas.strokes[si];
            Sqlite3StmtAuto sIns{_pDb, "INSERT INTO drawing_stroke(node_id,canvas_index,stroke_index,"
                "color,width,opacity,points,element_type,filled,text_content,font_family,font_size,"
                "line_style,rotation,arrow_head,arrow_style,fill_color,"
                "font_tf_a,font_tf_b,font_tf_c,font_tf_d) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"};
            if (sIns.is_bad()) throw std::runtime_error(ERR_SQLITE_PREPV2 + sqlite3_errmsg(_pDb));
            sqlite3_bind_int64(sIns, 1, nodeId);
            sqlite3_bind_int(sIns, 2, static_cast<int>(ci));
            sqlite3_bind_int(sIns, 3, static_cast<int>(si));
            sqlite3_bind_text(sIns, 4, stroke.color.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_double(sIns, 5, stroke.lineWidth);
            sqlite3_bind_double(sIns, 6, stroke.opacity);

            const std::string pointsStr = CtDeltaEngine::serializePoints(stroke.points);
            sqlite3_bind_text(sIns, 7, pointsStr.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(sIns, 8, static_cast<int>(stroke.type));
            sqlite3_bind_int(sIns, 9, stroke.filled ? 1 : 0);
            sqlite3_bind_text(sIns, 10, stroke.textContent.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(sIns, 11, stroke.fontFamily.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_double(sIns, 12, stroke.fontSize);
            sqlite3_bind_int(sIns, 13, static_cast<int>(stroke.lineStyle));
            sqlite3_bind_double(sIns, 14, stroke.rotation);
            sqlite3_bind_int(sIns, 15, static_cast<int>(stroke.arrowHead));
            sqlite3_bind_int(sIns, 16, static_cast<int>(stroke.arrowStyle));
            sqlite3_bind_text(sIns, 17, stroke.fillColor.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_double(sIns, 18, stroke.fontTransform.a);
            sqlite3_bind_double(sIns, 19, stroke.fontTransform.b);
            sqlite3_bind_double(sIns, 20, stroke.fontTransform.c);
            sqlite3_bind_double(sIns, 21, stroke.fontTransform.d);
            if (sqlite3_step(sIns) != SQLITE_DONE) throw std::runtime_error(ERR_SQLITE_STEP + sqlite3_errmsg(_pDb));
        }
    }
}

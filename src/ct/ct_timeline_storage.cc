/*
 * ct_timeline_storage.cc
 *
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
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

#include "ct_timeline_storage.h"
#include "ct_logging.h"
#include <set>

static const char TABLE_CREATE[]{
    "CREATE TABLE IF NOT EXISTS timeline ("
    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
    "node_id INTEGER NOT NULL,"
    "timestamp INTEGER NOT NULL,"
    "use_day INTEGER DEFAULT 0,"
    "cursor_pos INTEGER DEFAULT 0,"
    "scroll_pos INTEGER DEFAULT 0,"
    "action_description TEXT DEFAULT '',"
    "action_type TEXT DEFAULT '',"
    "region_offset INTEGER DEFAULT -1,"
    "region_length INTEGER DEFAULT 0,"
    "canvas_idx INTEGER DEFAULT -1,"
    "delta_data BLOB,"
    "node_name TEXT DEFAULT '',"
    "node_path TEXT DEFAULT ''"
    ")"
};

// columns added after the first version, for files written before them
static const std::vector<std::pair<const char*, const char*>> ADDED_COLUMNS{
    {"node_name", "ALTER TABLE timeline ADD COLUMN node_name TEXT DEFAULT ''"},
    {"node_path", "ALTER TABLE timeline ADD COLUMN node_path TEXT DEFAULT ''"},
};

// PRAGMA user_version of the files where everything was deleted with secure_delete on
static const int SECURE_DELETE_VERSION{1};

static const char TABLE_INSERT[]{
    "INSERT INTO timeline("
    "node_id,timestamp,use_day,cursor_pos,scroll_pos,"
    "action_description,action_type,region_offset,region_length,"
    "canvas_idx,delta_data,node_name,node_path) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)"
};

static const char TABLE_DELETE[]{"DELETE FROM timeline"};

static const char TABLE_SELECT[]{
    "SELECT node_id, timestamp, use_day, cursor_pos, scroll_pos,"
    " action_description, action_type, region_offset, region_length,"
    " canvas_idx, delta_data, node_name, node_path"
    " FROM timeline ORDER BY id ASC"
};

/*static*/fs::path CtTimelineStorage::get_timeline_file_path(const fs::path& docPath, CtDocType type)
{
    if (CtDocType::MultiFile == type) {
        return docPath / "timeline.db";
    }
    return fs::path{docPath.string() + ".timeline"};
}

/*static*/std::unique_ptr<CtTimelineStorage> CtTimelineStorage::open(const fs::path& docPath, CtDocType type)
{
    auto storage = std::unique_ptr<CtTimelineStorage>(new CtTimelineStorage());
    fs::path dbPath = get_timeline_file_path(docPath, type);
    if (storage->_open_db(dbPath) && storage->_create_table()) storage->_drop_old_deleted_data();
    return storage;
}

CtTimelineStorage::~CtTimelineStorage()
{
    close();
}

bool CtTimelineStorage::_open_db(const fs::path& dbPath)
{
    _dbPath = dbPath;
    int rc = sqlite3_open(dbPath.string().c_str(), &_pDb);
    if (rc != SQLITE_OK) {
        spdlog::error("CtTimelineStorage: cannot open {}: {}", dbPath.string(),
                      _pDb ? sqlite3_errmsg(_pDb) : "allocation failed");
        if (_pDb) { sqlite3_close(_pDb); _pDb = nullptr; }
        return false;
    }
    // another program may use it for a moment
    sqlite3_busy_timeout(_pDb, 200);
    // overwrite what is deleted, so that removed text does not stay in the file
    sqlite3_exec(_pDb, "PRAGMA secure_delete=ON", nullptr, nullptr, nullptr);
    return true;
}

void CtTimelineStorage::_drop_old_deleted_data()
{
    if (!_pDb) return;
    int version{0};
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(_pDb, "PRAGMA user_version", -1, &stmt, nullptr) == SQLITE_OK &&
        sqlite3_step(stmt) == SQLITE_ROW)
    {
        version = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    if (version >= SECURE_DELETE_VERSION) return;
    const std::string sql = "VACUUM; PRAGMA user_version=" + std::to_string(SECURE_DELETE_VERSION);
    if (sqlite3_exec(_pDb, sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) {
        spdlog::warn("CtTimelineStorage: vacuum failed: {}", sqlite3_errmsg(_pDb));
    }
}

void CtTimelineStorage::_failed(const char* what)
{
    _lastError = sqlite3_extended_errcode(_pDb);
    spdlog::error("CtTimelineStorage: {} failed: {}", what, sqlite3_errmsg(_pDb));
}

bool CtTimelineStorage::is_damaged() const
{
    return SQLITE_CORRUPT == (_lastError & 0xff) || SQLITE_NOTADB == (_lastError & 0xff);
}

bool CtTimelineStorage::is_replaced() const
{
    return SQLITE_READONLY_DBMOVED == _lastError;
}

bool CtTimelineStorage::_create_table()
{
    if (!_pDb) return false;
    if (sqlite3_exec(_pDb, TABLE_CREATE, nullptr, nullptr, nullptr) != SQLITE_OK) {
        _failed("create table");
        return false;
    }
    char* errMsg = nullptr;
    std::set<std::string> columns;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(_pDb, "PRAGMA table_info(timeline)", -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            if (auto pName = sqlite3_column_text(stmt, 1)) columns.insert(reinterpret_cast<const char*>(pName));
        }
    }
    sqlite3_finalize(stmt);
    for (const auto& column : ADDED_COLUMNS) {
        if (columns.count(column.first)) continue;
        if (sqlite3_exec(_pDb, column.second, nullptr, nullptr, &errMsg) != SQLITE_OK) {
            spdlog::error("CtTimelineStorage: add column {} failed: {}", column.first, errMsg ? errMsg : "unknown");
            if (errMsg) { sqlite3_free(errMsg); errMsg = nullptr; }
        }
    }
    return true;
}

bool CtTimelineStorage::writeEntries(const std::vector<CtTimelineEntry>& entries)
{
    if (!_pDb) return false;
    _lastError = SQLITE_OK;

    auto f_exec = [this](const char* sql) {
        if (sqlite3_exec(_pDb, sql, nullptr, nullptr, nullptr) == SQLITE_OK) return true;
        _failed(sql);
        return false;
    };
    if (!f_exec("BEGIN IMMEDIATE")) return false;
    bool written = f_exec(TABLE_DELETE);

    sqlite3_stmt* stmt = nullptr;
    if (written && sqlite3_prepare_v2(_pDb, TABLE_INSERT, -1, &stmt, nullptr) != SQLITE_OK) {
        _failed("prepare insert");
        written = false;
    }

    for (const auto& e : entries) {
        if (!written) break;
        sqlite3_bind_int64(stmt, 1, e.nodeId);
        sqlite3_bind_int64(stmt, 2, e.timestamp);
        sqlite3_bind_int(stmt, 3, e.useDay);
        sqlite3_bind_int(stmt, 4, e.cursorPos);
        sqlite3_bind_int(stmt, 5, e.scrollPos);
        sqlite3_bind_text(stmt, 6, e.actionDescription.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 7, e.actionType.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, 8, e.regionOffset);
        sqlite3_bind_int(stmt, 9, e.regionLength);
        sqlite3_bind_int(stmt, 10, e.canvasIdx);
        if (!e.deltaData.empty()) {
            sqlite3_bind_blob(stmt, 11, e.deltaData.data(), static_cast<int>(e.deltaData.size()), SQLITE_TRANSIENT);
        }
        else {
            sqlite3_bind_null(stmt, 11);
        }
        sqlite3_bind_text(stmt, 12, e.nodeName.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 13, e.nodePath.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) != SQLITE_DONE) {
            _failed("insert step");
            written = false;
        }
        sqlite3_reset(stmt);
    }
    sqlite3_finalize(stmt);

    written = written && f_exec("COMMIT");
    // the entries that were in the file stay
    if (!written) sqlite3_exec(_pDb, "ROLLBACK", nullptr, nullptr, nullptr);
    return written;
}

std::vector<CtTimelineEntry> CtTimelineStorage::readEntries(bool* pIsRead/*= nullptr*/)
{
    std::vector<CtTimelineEntry> entries;
    if (pIsRead) *pIsRead = false;
    if (!_pDb) return entries;
    _lastError = SQLITE_OK;

    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(_pDb, TABLE_SELECT, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        _failed("prepare select");
        return entries;
    }

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        CtTimelineEntry e;
        e.nodeId = sqlite3_column_int64(stmt, 0);
        e.timestamp = sqlite3_column_int64(stmt, 1);
        e.useDay = sqlite3_column_int(stmt, 2);
        e.cursorPos = sqlite3_column_int(stmt, 3);
        e.scrollPos = sqlite3_column_int(stmt, 4);
        auto col5 = sqlite3_column_text(stmt, 5);
        if (col5) e.actionDescription = reinterpret_cast<const char*>(col5);
        auto col6 = sqlite3_column_text(stmt, 6);
        if (col6) e.actionType = reinterpret_cast<const char*>(col6);
        e.regionOffset = sqlite3_column_int(stmt, 7);
        e.regionLength = sqlite3_column_int(stmt, 8);
        e.canvasIdx = sqlite3_column_int(stmt, 9);
        const void* blob = sqlite3_column_blob(stmt, 10);
        int blobSize = sqlite3_column_bytes(stmt, 10);
        if (blob && blobSize > 0) {
            e.deltaData.assign(static_cast<const char*>(blob), blobSize);
        }
        if (auto col11 = sqlite3_column_text(stmt, 11)) e.nodeName = reinterpret_cast<const char*>(col11);
        if (auto col12 = sqlite3_column_text(stmt, 12)) e.nodePath = reinterpret_cast<const char*>(col12);
        entries.push_back(std::move(e));
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) _failed("select");
    if (pIsRead) *pIsRead = rc == SQLITE_DONE;
    return entries;
}

void CtTimelineStorage::close()
{
    if (_pDb) {
        sqlite3_close(_pDb);
        _pDb = nullptr;
    }
}

/*
 * ct_timeline_storage.h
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

#pragma once

#include "ct_types.h"
#include "ct_filesystem.h"
#include <sqlite3.h>
#include <memory>

class CtTimelineStorage
{
public:
    static std::unique_ptr<CtTimelineStorage> open(const fs::path& docPath, CtDocType type);
    static fs::path get_timeline_file_path(const fs::path& docPath, CtDocType type);

    ~CtTimelineStorage();

    // Replaces the entries of the file. False when it fails, and the file stays as it was
    bool writeEntries(const std::vector<CtTimelineEntry>& entries);
    // pIsRead: whether all the entries could be read, to tell a file without entries from one that is locked
    std::vector<CtTimelineEntry> readEntries(bool* pIsRead = nullptr);
    void close();

private:
    CtTimelineStorage() = default;
    bool _open_db(const fs::path& dbPath);
    void _create_table();
    // Once per file: rebuilds a file written without secure_delete, which may still
    // hold the text of entries deleted from it
    void _drop_old_deleted_data();

    sqlite3* _pDb{nullptr};
    fs::path _dbPath;
};

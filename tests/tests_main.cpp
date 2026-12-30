/*
 * tests_main.cpp
 *
 * Copyright 2009-2024 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2024 Evgenii Gurianov <https://github.com/txe>
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 * Changed for CherryTree DocModel in 2026
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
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

#include "gtest/gtest.h"
#include "ct_filesystem.h"
#include <glib/gstdio.h>
#include <cstdlib>
#include <filesystem>

#ifdef _WIN32
static void _glib_log_handler(const gchar*, GLogLevelFlags, const gchar*, gpointer)
{
}
#endif // _WIN32

int main(int argc, char** argv)
{
#ifdef _WIN32
    g_log_set_default_handler(_glib_log_handler, NULL);
#endif // _WIN32
    // an empty settings folder: the settings of the user would change the results
    g_autoptr(GError) pError{nullptr};
    static gchar* pSettingsDir = g_dir_make_tmp("ct_tests_XXXXXX", &pError);
    if (not pSettingsDir) {
        g_printerr("%s\n", pError->message);
        return 1;
    }
    g_setenv("XDG_CONFIG_HOME", pSettingsDir, TRUE/*overwrite*/);
    std::atexit([](){ // also for a test that ends its own process
        std::error_code errorCode; // a file still open on Windows is left there
        std::filesystem::remove_all(std::filesystem::u8path(pSettingsDir), errorCode);
    });
    fs::register_exe_path_detect_if_portable(argv[0]);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

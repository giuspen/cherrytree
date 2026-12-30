/*
 * ct_actions_help.cc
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

#include "ct_actions.h"
#include <glib/gstdio.h>

static const char* const DOCMODEL_REPOSITORY{"https://github.com/martinakos/cherrytree-docmodel"};

void CtActions::online_help()
{
    fs::open_weblink("https://martinakos.github.io/cherrytree-docmodel/");
}

void CtActions::online_home()
{
    fs::open_weblink(DOCMODEL_REPOSITORY);
}

void CtActions::online_code()
{
    fs::open_weblink(DOCMODEL_REPOSITORY);
}

void CtActions::online_issues()
{
    fs::open_weblink(std::string{DOCMODEL_REPOSITORY} + "/issues");
}

void CtActions::online_donate()
{
    fs::open_weblink("https://www.giuspen.net/supporters/");
}

void CtActions::dialog_about()
{
#if GTKMM_MAJOR_VERSION >= 4
    auto paintable = _pCtMainWin->get_icon_theme()->lookup_icon(Glib::ustring{CtConst::APP_BIN_NAME}, 128, 1, Gtk::TextDirection::NONE, Gtk::IconLookupFlags{});
    CtDialogs::dialog_about(*_pCtMainWin, paintable);
#else
    CtDialogs::dialog_about(*_pCtMainWin, _pCtMainWin->get_icon_theme()->load_icon(CtConst::APP_BIN_NAME, 128));
#endif
}

void CtActions::folder_cfg_open()
{
    fs::open_folderpath(fs::get_cherrytree_configdir(), _pCtConfig);
}

void CtActions::check_for_newer_version()
{
    auto& statusbar = _pCtMainWin->get_status_bar();
    statusbar.update_status(_("Checking for Newer Version..."));
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    while (gtk_events_pending()) gtk_main_iteration();
    #else
    while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
    #endif

    // the latest release, as JSON; its tag is like "v1.7.4-docmodel.23"
    const std::string latest_release = fs::download_file("https://api.github.com/repos/martinakos/cherrytree-docmodel/releases/latest");
    const std::size_t tag_pos = latest_release.find("\"tag_name\"");
    const std::vector<gint64> latest_v = std::string::npos == tag_pos ?
        std::vector<gint64>{} : CtStrUtil::docmodel_version_split(latest_release.substr(tag_pos));
    if (latest_v.empty()) {
        statusbar.update_status(_("Failed to Retrieve Latest Version Information - Try Again Later."));
        return;
    }
    const std::vector<gint64> local_v = CtStrUtil::docmodel_version_split(PACKAGE_VERSION);
    if (local_v.empty()) {
        spdlog::error("unexpected version {}", PACKAGE_VERSION);
        return;
    }
    const std::string trail_latest_from_srv = fmt::format(" ({}.{}.{}+docmodel{})", latest_v[0], latest_v[1], latest_v[2], latest_v[3]);
    if (latest_v > local_v) {
        CtDialogs::info_dialog(Glib::ustring{_("A Newer Version Is Available!")} + trail_latest_from_srv, *_pCtMainWin);
        _pCtMainWin->update_selected_node_statusbar_info();
    }
    else if (latest_v == local_v) {
        statusbar.update_status(Glib::ustring{_("You Are Using the Latest Version Available.")} + trail_latest_from_srv);
    }
    else {
        statusbar.update_status(_("You Are Using a Development Version."));
        spdlog::debug("latest from server{}", trail_latest_from_srv);
    }
}

/*
 * ct_misc_utils.cc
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
#include "ct_misc_utils.h"
#include <pangomm.h>
#include <iostream>
#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <cstring>
#include <cmath>
#include "ct_const.h"
#include "ct_logging.h"
#include "ct_list.h"
#include <ctime>
#include <regex>
#include <glib/gstdio.h> // to get stats
#include <curl/curl.h>
#include <fribidi.h>

#ifndef __APPLE__
#include <uchardet/uchardet.h>
#else
#include <uchardet.h>
#endif // __APPLE__
#include <thread> // for parallel_for
#include <future> // parallel_for

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#define WEXITSTATUS(x) x
#else // !_WIN32
#include <sys/wait.h> // WEXITSTATUS __FreeBSD__ (#1550)
#endif // !_WIN32

// Rows end with a new line, also the one of Windows, and the last one may have none. In a cell with quotes a quote
// is written twice. The files that older versions wrote have \" for a quote and nothing else written in another way.
// Without a value when a quote is not where the format has it
static std::optional<CtCSV::CtStringTable> _csv_rows(const std::string& text, const bool backslashQuotes, const bool strict)
{
    CtCSV::CtStringTable rows;
    std::vector<std::string> row;
    std::string cell;
    enum class In { Start, Plain, Quotes, AfterQuotes } in{In::Start};
    const auto f_end_cell = [&]() {
        row.push_back(std::move(cell));
        cell.clear();
        in = In::Start;
    };
    for (size_t i = 0u; i < text.size(); ++i) {
        const char c = text[i];
        const char next = i + 1u < text.size() ? text[i + 1u] : '\0';
        if ('\r' == c and '\n' == next) continue;
        if (backslashQuotes and '\\' == c and '"' == next) {
            cell += next;
            ++i;
            if (In::Start == in) in = In::Plain;
        }
        else if (In::Quotes == in) {
            if ('"' != c) cell += c;
            else if ('"' == next and not backslashQuotes) { cell += c; ++i; }
            else in = In::AfterQuotes;
        }
        else if (',' == c) f_end_cell();
        else if ('\n' == c) {
            f_end_cell();
            rows.push_back(std::move(row));
            row.clear();
        }
        else if ('"' == c and In::Start == in) in = In::Quotes;
        else {
            if (strict and ('"' == c or In::AfterQuotes == in)) return std::nullopt;
            cell += c;
            if (In::Start == in) in = In::Plain;
        }
    }
    if (strict and In::Quotes == in) return std::nullopt;
    if (In::Start != in or not row.empty()) {
        f_end_cell();
        rows.push_back(std::move(row));
    }
    return rows;
}

CtCSV::CtStringTable CtCSV::table_from_csv(const std::string& filepath)
{
    std::string text = Glib::file_get_contents(filepath);
    if (str::startswith(text, "\xEF\xBB\xBF")) text.erase(0, 3); // the mark that some programs put for UTF-8
    if (const auto rows = _csv_rows(text, false/*backslashQuotes*/, true/*strict*/)) return *rows;
    const bool backslashQuotes = std::string::npos != text.find("\\\"");
    return _csv_rows(text, backslashQuotes, false/*strict*/).value_or(CtStringTable{});
}

std::string CtCSV::table_to_csv(const CtStringTable& table)
{
    std::string ret_str;
    for (const auto& row : table) {
        const size_t numCols = row.size();
        for (size_t i = 0u; i < numCols; ++i) {
            ret_str += fmt::format("\"{}\"", str::replace(row.at(i), std::string{"\""}, std::string{"\"\""}));

            if (i < (numCols - 1u)) ret_str += ",";
        }
        ret_str += "\n";
    }
    return ret_str;
}

std::string CtMiscUtil::error_for_log(const std::string& error)
{
    const std::string text = _("Failed to retrieve the content of the node '%s'");
    const size_t at = text.find("%s");
    if (std::string::npos == at) return error;
    const size_t start = error.find(text.substr(0, at));
    const bool hasName = std::string::npos != start and std::string::npos != error.find(text.substr(at + 2u), start + at);
    return hasName ? "a page cannot be read" : error;
}

std::string CtMiscUtil::get_ct_language()
{
    std::string retLang{CtConst::LANG_DEFAULT};
    const fs::path langcfgFilepath = fs::get_cherrytree_langcfg_filepath();
    if (fs::is_regular_file(langcfgFilepath)) {
        const std::string langTxt = str::trim(Glib::file_get_contents(langcfgFilepath.string()));
        if (vec::exists(CtConst::AVAILABLE_LANGS, langTxt)) {
            retLang = langTxt;
        }
        else {
            g_critical("Unexpected %s file content %s", langcfgFilepath.c_str(), langTxt.c_str());
        }
    }
    return retLang;
}

std::string CtMiscUtil::get_doc_extension(const CtDocType ctDocType, const CtDocEncrypt ctDocEncrypt)
{
    std::string ret_val;
    if (CtDocType::XML == ctDocType) {
        if (CtDocEncrypt::False == ctDocEncrypt) {
            ret_val = CtConst::CTDOC_XML_NOENC;
        }
        else if (CtDocEncrypt::True == ctDocEncrypt) {
            ret_val = CtConst::CTDOC_XML_ENC;
        }
    }
    else if (CtDocType::SQLite == ctDocType) {
        if (CtDocEncrypt::False == ctDocEncrypt) {
            ret_val = CtConst::CTDOC_SQLITE_NOENC;
        }
        else if (CtDocEncrypt::True == ctDocEncrypt) {
            ret_val = CtConst::CTDOC_SQLITE_ENC;
        }
    }
    return ret_val;
}

void CtMiscUtil::filepath_extension_fix(const CtDocType ctDocType, const CtDocEncrypt ctDocEncrypt, std::string& filepath)
{
    const std::string docExt{get_doc_extension(ctDocType, ctDocEncrypt)};
    if (docExt.empty() or not Glib::str_has_suffix(filepath, docExt)) {
        // Strip any existing cherrytree extension (new 5-char first, then legacy 4-char)
        for (const auto& ext : {CtConst::CTDOC_XML_NOENC, CtConst::CTDOC_XML_ENC,
                                 CtConst::CTDOC_SQLITE_NOENC, CtConst::CTDOC_SQLITE_ENC,
                                 CtConst::CTDOC_XML_NOENC_LEGACY, CtConst::CTDOC_XML_ENC_LEGACY,
                                 CtConst::CTDOC_SQLITE_NOENC_LEGACY, CtConst::CTDOC_SQLITE_ENC_LEGACY}) {
            if (Glib::str_has_suffix(filepath, ext)) {
                filepath = filepath.substr(0, filepath.length() - ext.length());
                break;
            }
        }
        if (not docExt.empty()) {
            filepath += docExt;
        }
    }
}

std::string CtMiscUtil::get_node_hierarchical_name(const CtTreeIter tree_iter, const char* separator/*="--"*/,
                                                   const bool for_filename/*=true*/, const bool root_to_leaf/*=true*/,
                                                   const bool trail_node_id/*=false*/, const char* trailer/*=""*/)
{
    std::string hierarchical_name = str::trim(tree_iter.get_node_name());
    CtTreeIter father_iter = tree_iter.parent();
    while (father_iter) {
        std::string father_name = str::trim(father_iter.get_node_name());
        if (root_to_leaf)
            hierarchical_name = father_name + separator + hierarchical_name;
        else
            hierarchical_name = hierarchical_name + separator + father_name;
        father_iter = father_iter.parent();
    }
    if (trail_node_id) {
        hierarchical_name += fmt::format("_{:d}", tree_iter.get_node_id());
    }
    if (trailer) {
        hierarchical_name += trailer;
    }
    if (for_filename) {
        hierarchical_name = clean_from_chars_not_for_filename(hierarchical_name);
        if (hierarchical_name.size() > (size_t)CtConst::MAX_FILE_NAME_LEN)
            hierarchical_name = hierarchical_name.substr(hierarchical_name.size() - (size_t)CtConst::MAX_FILE_NAME_LEN);
    }
    return hierarchical_name;
}

std::string CtMiscUtil::clean_from_chars_not_for_filename(std::string filename)
{
    filename = str::replace(filename, CtConst::CHAR_SLASH, CtConst::CHAR_MINUS);
    filename = str::replace(filename, CtConst::CHAR_BSLASH, CtConst::CHAR_MINUS);
    for (auto& str: {CtConst::CHAR_STAR, CtConst::CHAR_QUESTION, CtConst::CHAR_COLON, CtConst::CHAR_LESSER,
         CtConst::CHAR_GREATER, CtConst::CHAR_PIPE, CtConst::CHAR_DQUOTE, CtConst::CHAR_NEWLINE, CtConst::CHAR_CR}) {
        filename = str::replace(filename, str, "");
    }
    filename = str::trim(filename);
    filename = str::replace(filename, " ", CtConst::CHAR_USCORE);
    return filename;
}

Gtk::BuiltinIconSize CtMiscUtil::getIconSize(int size)
{
    switch (size) {
        case 1:  return Gtk::BuiltinIconSize::ICON_SIZE_MENU;
        case 2:  return Gtk::BuiltinIconSize::ICON_SIZE_SMALL_TOOLBAR;
        case 3:  return Gtk::BuiltinIconSize::ICON_SIZE_LARGE_TOOLBAR;
        case 4:  return Gtk::BuiltinIconSize::ICON_SIZE_DND;
        case 5:  return Gtk::BuiltinIconSize::ICON_SIZE_DIALOG;
        default: return Gtk::BuiltinIconSize::ICON_SIZE_MENU;
    }
}

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
double CtMiscUtil::get_icons_missing_scale()
{
#if defined(_WIN32)
    // GTK enlarges the icons only in whole steps (100%, 200%), below 200% the scale is only in the resolution of the text
    if (auto pScreen = Gdk::Screen::get_default()) {
        const double scale = pScreen->get_resolution() / 96.0;
        if (scale > 1.0) {
            return scale;
        }
    }
#endif /* _WIN32 */
    return 1.0;
}

Gtk::IconSize CtMiscUtil::getIconSizeScaled(int size, const double scale)
{
    const Gtk::IconSize iconSize{getIconSize(size)};
    int width{0};
    int height{0};
    if (scale <= 1.0 or not Gtk::IconSize::lookup(iconSize, width, height)) {
        return iconSize;
    }
    width = static_cast<int>(std::lround(width * scale));
    height = static_cast<int>(std::lround(height * scale));
    const Glib::ustring name = fmt::format("ct-icon-{}x{}", width, height);
    const Gtk::IconSize registered = Gtk::IconSize::from_name(name);
    return registered != Gtk::IconSize{Gtk::ICON_SIZE_INVALID} ? registered : Gtk::IconSize::register_new(name, width, height);
}
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

double CtMiscUtil::get_screen_capture_scale_gnome(GVariant* pState,
                                                  const double gtkScale,
                                                  const std::string& x11Monitor/*= ""*/,
                                                  const Gdk::Rectangle& x11Size/*= Gdk::Rectangle{}*/)
{
    g_autoptr(GVariant) pMonitors = g_variant_get_child_value(pState, 1);
    g_autoptr(GVariant) pLogicalMonitors = g_variant_get_child_value(pState, 2);
    g_autoptr(GVariant) pProperties = g_variant_get_child_value(pState, 3);

    // 2: the desktop is laid out in pixels of the hardware, and the scale of GTK is the real one
    guint32 layoutMode{0};
    if (g_variant_lookup(pProperties, "layout-mode", "u", &layoutMode) and 2u == layoutMode) {
        return gtkScale;
    }

    // Captures have the biggest scale of all monitors
    double captureScale{0.};
    double x11MonitorScale{0.};
    const gsize numLogicalMonitors = g_variant_n_children(pLogicalMonitors);
    for (gsize i = 0; i < numLogicalMonitors; ++i) {
        g_autoptr(GVariant) pLogicalMonitor = g_variant_get_child_value(pLogicalMonitors, i);
        double scale{0.};
        g_variant_get_child(pLogicalMonitor, 2, "d", &scale);
        captureScale = std::max(captureScale, scale);
        g_autoptr(GVariant) pNames = g_variant_get_child_value(pLogicalMonitor, 5);
        const gsize numNames = g_variant_n_children(pNames);
        for (gsize j = 0; j < numNames; ++j) {
            const char* pName{nullptr};
            g_variant_get_child(pNames, j, "(&s&s&s&s)", &pName, nullptr, nullptr, nullptr);
            if (x11Monitor == pName) x11MonitorScale = scale;
        }
    }
    if (captureScale <= 0.) {
        return gtkScale;
    }
    if (x11Monitor.empty()) {
        return captureScale;
    }

    // Through X11 a unit of GTK can differ from a unit of the desktop. Width and height are used
    // together, because they are the other way round when the monitor is turned
    const gsize numMonitors = g_variant_n_children(pMonitors);
    for (gsize i = 0; i < numMonitors; ++i) {
        g_autoptr(GVariant) pMonitor = g_variant_get_child_value(pMonitors, i);
        g_autoptr(GVariant) pNames = g_variant_get_child_value(pMonitor, 0);
        const char* pName{nullptr};
        g_variant_get_child(pNames, 0, "&s", &pName);
        if (x11Monitor != pName) continue;
        g_autoptr(GVariant) pModes = g_variant_get_child_value(pMonitor, 1);
        const gsize numModes = g_variant_n_children(pModes);
        for (gsize j = 0; j < numModes; ++j) {
            g_autoptr(GVariant) pMode = g_variant_get_child_value(pModes, j);
            g_autoptr(GVariant) pModeProperties = g_variant_get_child_value(pMode, 6);
            gboolean isCurrent{false};
            if (not g_variant_lookup(pModeProperties, "is-current", "b", &isCurrent) or not isCurrent) continue;
            gint32 width{0}, height{0};
            g_variant_get_child(pMode, 1, "i", &width);
            g_variant_get_child(pMode, 2, "i", &height);
            const double gtkUnits = x11Size.get_width() + x11Size.get_height();
            if (gtkUnits <= 0. or width + height <= 0 or x11MonitorScale <= 0.) return gtkScale;
            const double desktopUnits = (width + height) / x11MonitorScale;
            return captureScale * desktopUnits / gtkUnits;
        }
    }
    return gtkScale;
}

double CtMiscUtil::get_screen_capture_scale(Gtk::Widget& widget)
{
    const double gtkScale = widget.get_scale_factor();
    const char* pWaylandDisplay = g_getenv("WAYLAND_DISPLAY");
    if (not pWaylandDisplay or not *pWaylandDisplay) {
        return gtkScale;
    }
    Glib::RefPtr<Gdk::Display> rDisplay = widget.get_display();
    std::string x11Monitor;
    Gdk::Rectangle x11Size;
    if (0 != g_strcmp0(G_OBJECT_TYPE_NAME(rDisplay->gobj()), "GdkWaylandDisplay")) {
        Glib::RefPtr<Gdk::Window> rWindow = widget.get_window();
        GdkMonitor* pMonitor = rWindow ? gdk_display_get_monitor_at_window(rDisplay->gobj(), rWindow->gobj()) : nullptr;
        const char* pModel = pMonitor ? gdk_monitor_get_model(pMonitor) : nullptr;
        if (not pModel or not *pModel) {
            return gtkScale;
        }
        x11Monitor = pModel;
        gdk_monitor_get_geometry(pMonitor, x11Size.gobj());
    }
    g_autoptr(GDBusConnection) pConnection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (not pConnection) {
        return gtkScale;
    }
    // Without an answer the desktop is not GNOME
    g_autoptr(GVariant) pState = g_dbus_connection_call_sync(
        pConnection,
        "org.gnome.Mutter.DisplayConfig",
        "/org/gnome/Mutter/DisplayConfig",
        "org.gnome.Mutter.DisplayConfig",
        "GetCurrentState",
        nullptr,
        G_VARIANT_TYPE("(ua((ssss)a(siiddada{sv})a{sv})a(iiduba(ssss)a{sv})a{sv})"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START,
        1000/*ms*/,
        nullptr,
        nullptr);
    return pState ? get_screen_capture_scale_gnome(pState, gtkScale, x11Monitor, x11Size) : gtkScale;
}

void CtMiscUtil::set_widget_margins(Gtk::Widget& widget, int top, int bottom, int left, int right)
{
    if (top >= 0) widget.set_margin_top(top);
    if (bottom >= 0) widget.set_margin_bottom(bottom);
    if (left >= 0) widget.set_margin_start(left);
    if (right >= 0) widget.set_margin_end(right);
}

Gtk::Button* CtMiscUtil::dialog_add_button(Gtk::Dialog* pDialog, const char* text, Gtk::ResponseType responseType, const char* stockId, const bool isDefault/*= false*/)
{
    Gtk::Button* retButton = pDialog->add_button(text, responseType);
    retButton->set_image_from_icon_name(stockId);
#if GTKMM_MAJOR_VERSION < 4
    retButton->set_always_show_image(true);
#endif
    if (isDefault) {
#if GTKMM_MAJOR_VERSION < 4
        retButton->grab_default();
#endif
    }
    return retButton;
}

CtLinkEntry CtMiscUtil::get_link_entry_from_property(const Glib::ustring& link)
{
    CtLinkEntry link_entry{};
#if GTKMM_MAJOR_VERSION >= 4
    std::vector<std::string> link_vec = str::split(std::string(link), " ");
#else
    std::vector<Glib::ustring> link_vec = str::split(link, " ");
#endif
    if (link_vec.size() < 2) return link_entry; // a type without its target
    if (CtConst::LINK_TYPE_WEBS == link_vec[0]) {
        link_entry.type = CtLinkType::Webs;
        Glib::ustring webs_url = link_vec[1];
        // Strip control characters (e.g. newlines from &#10; in XML) that cause
        // Cairo PDF generation failures on stricter library versions (e.g. since Debian 13, was tolerated in Debian 12)
        Glib::ustring webs_url_clean;
        for (auto ch : webs_url) {
            if (ch >= 0x20) { // keep only printable chars; strip control chars (\n, \r, \t, etc.)
                webs_url_clean += ch;
            }
        }
        if (webs_url_clean != webs_url) {
            spdlog::warn("stripped control characters from a webs URL");
        }
        link_entry.webs = webs_url_clean;
    }
    else if (CtConst::LINK_TYPE_FILE == link_vec[0]) {
        link_entry.type = CtLinkType::File;
        link_entry.file = Glib::Base64::decode(link_vec[1]);
    }
    else if (CtConst::LINK_TYPE_FOLD == link_vec[0]) {
        link_entry.type = CtLinkType::Fold;
        link_entry.fold = Glib::Base64::decode(link_vec[1]);
    }
    else if (CtConst::LINK_TYPE_NODE == link_vec[0]) {
        link_entry.type = CtLinkType::Node;
        link_entry.node_id = CtStrUtil::stoll_or_default(link_vec[1], 0);
        if (link_vec.size() >= 3) {
            if (link_vec.size() == 3) link_entry.anch = link_vec[2];
            else link_entry.anch = link.substr(link_vec[0].size() + link_vec[1].size() + 2);
        }
    }
    return link_entry;
}

Glib::ustring CtMiscUtil::get_link_property_from_entry(const CtLinkEntry& link_entry)
{
    Glib::ustring property_value;
    if (CtLinkType::Webs == link_entry.type) {
        std::string link_url = link_entry.webs;
        if (not link_url.empty()) {
            if (not str::startswith_url(link_url.c_str())) {
                link_url = "http://" + link_url;
            }
            property_value = CtConst::LINK_TYPE_WEBS + CtConst::CHAR_SPACE + link_url;
        }
    }
    else if (CtLinkType::File == link_entry.type or CtLinkType::Fold == link_entry.type) {
        Glib::ustring link_uri = CtLinkType::File == link_entry.type ? link_entry.file : link_entry.fold;
        if (not link_uri.empty()) {
            link_uri = Glib::Base64::encode(link_uri);
            property_value = link_entry.get_type_str() + CtConst::CHAR_SPACE + link_uri;
        }
    }
    else if (CtLinkType::Node == link_entry.type) {
        gint64 node_id = link_entry.node_id;
        if (node_id != -1) {
            auto link_anchor = link_entry.anch;
            property_value = CtConst::LINK_TYPE_NODE + CtConst::CHAR_SPACE + std::to_string(node_id);
            if (not link_anchor.empty()) property_value += CtConst::CHAR_SPACE + link_anchor;
        }
    }
    return property_value;
}

// Check if the cursor is on a link, in this case select the link and return the tag_property_value
Glib::ustring CtMiscUtil::link_check_around_cursor(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer, std::optional<Gtk::TextIter> optTextIter/*= std::nullopt*/)
{
    auto link_check_around_cursor_iter = [](Gtk::TextIter text_iter)->Glib::ustring{
        auto tags = text_iter.get_tags();
        for (auto& tag : tags) {
            Glib::ustring tag_name = tag->property_name();
            if (str::startswith(tag_name, CtConst::TAG_LINK)) {
                return tag_name;
            }
        }
        return "";
    };
    Gtk::TextIter text_iter = optTextIter.has_value() ? optTextIter.value() : pTextBuffer->get_insert()->get_iter();
    Glib::ustring tag_name = link_check_around_cursor_iter(text_iter);
    if (tag_name.empty()) {
        if (text_iter.get_char() == ' ' and text_iter.backward_char()) {
            tag_name = link_check_around_cursor_iter(text_iter);
            if (tag_name.empty()) return "";
        }
        else {
            return "";
        }
    }
    auto iter_end = text_iter;
    while (iter_end.forward_char()) {
        Glib::ustring ret_tag_name = link_check_around_cursor_iter(iter_end);
        if (ret_tag_name != tag_name) {
            break;
        }
    }
    while (text_iter.backward_char()) {
        Glib::ustring ret_tag_name = link_check_around_cursor_iter(text_iter);
        if (ret_tag_name != tag_name) {
            text_iter.forward_char();
            break;
        }
    }
    if (text_iter == iter_end) return "";
    pTextBuffer->move_mark(pTextBuffer->get_insert(), iter_end);
    pTextBuffer->move_mark(pTextBuffer->get_selection_bound(), text_iter);
    return tag_name.substr(5);
}

bool CtMiscUtil::mime_type_contains(const std::string &filepath, const char* type)
{
    GFile* pGFile = g_file_new_for_path(filepath.c_str());
    g_autoptr(GError) pGError{nullptr};
    GFileInfo* pGFileInfo = g_file_query_info(pGFile,
                                              "standard::*",
                                              G_FILE_QUERY_INFO_NONE,
                                              NULL,
                                              &pGError);
    const char* content_type = g_file_info_get_content_type(pGFileInfo);
    g_autofree gchar* mime_type = g_content_type_get_mime_type(content_type);
    g_object_unref(pGFileInfo);
    g_object_unref(pGFile);

    return strstr(mime_type, type);
}

bool CtMiscUtil::text_file_set_contents_add_cr_on_win(const std::string& filepath, const std::string& text_content)
{
    const char* pTextContent = text_content.c_str();
#if defined(_WIN32)
    const std::string mod_text_content = str::replace(text_content, "\n", "\r\n");
    pTextContent = mod_text_content.c_str();
#endif // _WIN32
    return g_file_set_contents(filepath.c_str(), pTextContent, -1, NULL);
}

CtMiscUtil::URI_TYPE CtMiscUtil::get_uri_type(const std::string &uri)
{
    constexpr std::array<std::string_view, 2> http_ids = {"https://", "http://"};
    constexpr std::array<std::string_view, 2> fs_ids = {"/", "C:\\\\"};
    if (str::startswith_any(uri, http_ids)) return URI_TYPE::WEB_URL;
    else if (str::startswith_any(uri, fs_ids) || Glib::file_test(uri, Glib::FILE_TEST_EXISTS)) return URI_TYPE::LOCAL_FILEPATH;
    else return URI_TYPE::UNKNOWN;
}

bool CtMiscUtil::system_cmd(const char* shell_cmd, const char* cwd)
{
    bool success{false};
#ifdef _WIN32
    glong utf16text_len;
    g_autofree gunichar2* utf16_lpCommandLine = g_utf8_to_utf16(shell_cmd, (glong)Glib::ustring{shell_cmd}.bytes(), nullptr, &utf16text_len, nullptr);
    g_autofree gunichar2* utf16_lpCurrentDirectory = cwd[0] ? g_utf8_to_utf16(cwd, (glong)Glib::ustring{cwd}.bytes(), nullptr, &utf16text_len, nullptr) : NULL;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));
    success = CreateProcessW(NULL/*lpApplicationName*/,
                             (LPWSTR)utf16_lpCommandLine,
                             NULL/*lpProcessAttributes*/,
                             NULL/*lpThreadAttributes*/,
                             FALSE/*bInheritHandles*/,
                             CREATE_NO_WINDOW/*dwCreationFlags*/,
                             NULL/*lpEnvironment*/,
                             (LPCWSTR)utf16_lpCurrentDirectory,
                             &si, &pi);
    if (success) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exit_code;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        if (0 != exit_code) {
            spdlog::error("!! GetExitCodeProcess(cmd='{}' cwd='{}') returned {}", shell_cmd, cwd, exit_code);
            success = false;
        }
    }
    else {
        spdlog::error("!! CreateProcessW(cmd='{}' cwd='{}')", shell_cmd, cwd);
    }
#else /* !_WIN32 */
    (void)cwd;
    const int retVal = std::system(shell_cmd);
    if (WEXITSTATUS(retVal) != 0) {
        spdlog::error("!! system({}) returned {}", shell_cmd, retVal);
    }
    else {
        success = true;
    }
#endif /* !_WIN32 */
    return success;
}

// analog to tbb::parallel_for
void CtMiscUtil::parallel_for(size_t first, size_t last, std::function<void(size_t)> f)
{
    size_t concur_num = std::thread::hardware_concurrency();
    if (concur_num == 0) concur_num = 4;
    if (first == last) return;
    if (last < first) return;
    if (last - first < concur_num) // to make slice calc simpler
        concur_num = last - first;
    size_t slice_item_num = (last - first) / concur_num;
    size_t slice_leftover = (last - first) % concur_num;

    std::list<std::thread> td_tasks;
    size_t td_first = first;
    for  (size_t thread_index = 0; thread_index < concur_num; ++thread_index)
    {
        std::packaged_task<void(size_t, size_t)> task([f](size_t slice_start, size_t slice_end)
        {
            for (size_t index = slice_start; index < slice_end; ++index)
                f(index);
        });

        size_t td_slice = slice_item_num;
        if (slice_leftover != 0) {
            td_slice += 1;
            slice_leftover -= 1;
        }
        if (td_first + td_slice > last)
            td_slice = last - td_first;

        td_tasks.emplace_back(std::thread(std::move(task), td_first, td_first + td_slice));
        td_first += td_slice;
    }

    for (auto& task: td_tasks)
        task.join();
}

std::optional<Glib::ustring> CtTextIterUtil::iter_get_tag_startingwith(const Gtk::TextIter& iter, const Glib::ustring& tag_startwith)
{
    for (const auto& iter_tag : iter.get_tags()) {
        Glib::ustring tag_name;
        iter_tag->get_property("name", tag_name);
        //spdlog::debug("TAG: {}", tag_name);
        if (str::startswith(tag_name, tag_startwith)) {
            return tag_name;
        }
    }
    return std::nullopt;
}

Glib::ustring CtTextIterUtil::get_selected_text(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer)
{
    Gtk::TextIter iter_sel_start, iter_sel_end;
    if (pTextBuffer->get_selection_bounds(iter_sel_start, iter_sel_end)) {
        return pTextBuffer->get_text(iter_sel_start, iter_sel_end);
    }
    return Glib::ustring{};
}

bool CtTextIterUtil::get_is_camel_case(Gtk::TextIter text_iter, int num_chars)
{
    int curr_state{0};
    for (int i = 0; i < num_chars; ++i) {
        const gunichar curr_char = text_iter.get_char();
        if (not g_unichar_isalnum(curr_char)) {
            curr_state = -1;
            break;
        }
        if (curr_state == 0) {
            if (g_unichar_islower(curr_char))
                curr_state = 1;
        }
        else if (curr_state == 1) {
            if (g_unichar_isupper(curr_char))
                curr_state = 2;
        }
        else if (curr_state == 2) {
            if (g_unichar_islower(curr_char))
                curr_state = 3;
        }
        text_iter.forward_char();
    }
    return curr_state == 3;
}

bool CtTextIterUtil::startswith(Gtk::TextIter text_iter, const gchar* pChar)
{
    gunichar ch = g_utf8_get_char(pChar);
    while (true) {
        if (text_iter.get_char() != ch) {
            return false;
        }
        pChar = g_utf8_next_char(pChar);
        ch = g_utf8_get_char(pChar);
        if (0 == ch) {
            return true;
        }
        if (not text_iter.forward_char()) {
            return false;
        }
    }
}

bool str::startswith_url(const gchar* pChar)
{
    // look for mailto:anything or alpha://anything
    if (g_str_has_prefix(pChar, "mailto:")) {
        return true;
    }
    int curr_state{0};
    while (true) {
        gunichar curr_char = g_utf8_get_char(pChar);
        if (0 == curr_state) {
            if (not g_unichar_isalpha(curr_char)) {
                if (':' == curr_char) {
                    ++curr_state;
                }
                else return false;
            }
        }
        else if (1 == curr_state or 2 == curr_state) {
            if ('/' == curr_char) {
                ++curr_state;
            }
            else return false;
        }
        else if (3 == curr_state) {
            return true;
        }
        pChar = g_utf8_next_char(pChar);
        if (not pChar) {
            return false;
        }
    }
    return false;
}

bool CtTextIterUtil::startswith_url(Gtk::TextIter text_iter)
{
    // look for mailto:anything or alpha://anything
    if (CtTextIterUtil::startswith(text_iter, "mailto:")) {
        return true;
    }
    int curr_state{0};
    while (true) {
        const gunichar curr_char = text_iter.get_char();
        if (0 == curr_state) {
            if (not g_unichar_isalpha(curr_char)) {
                if (':' == curr_char) {
                    ++curr_state;
                }
                else return false;
            }
        }
        else if (1 == curr_state or 2 == curr_state) {
            if ('/' == curr_char) {
                ++curr_state;
            }
            else return false;
        }
        else if (3 == curr_state) {
            return true;
        }
        if (not text_iter.forward_char()) {
            return false;
        }
    }
    return false;
}

bool CtTextIterUtil::rich_text_attributes_update(const Gtk::TextIter& text_iter,
                                                 const CtCurrAttributesMap& curr_attributes,
                                                 CtCurrAttributesMap& delta_attributes)
{
    delta_attributes.clear();
#if GTKMM_MAJOR_VERSION >= 4
    auto toggled_off = text_iter.get_toggled_tags(false/*toggled_on*/);
#else
    std::vector<Glib::RefPtr<const Gtk::TextTag>> toggled_off = text_iter.get_toggled_tags(false/*toggled_on*/);
#endif
    for (const auto& r_curr_tag : toggled_off) {
        const Glib::ustring tag_name = r_curr_tag->property_name();
        if (tag_name.empty() or CtConst::GTKSPELLCHECK_TAG_NAME == tag_name) {
            continue;
        }
        if (str::startswith(tag_name, CtConst::TAG_WEIGHT_PREFIX)) delta_attributes[CtConst::TAG_WEIGHT].clear();
        else if (str::startswith(tag_name, CtConst::TAG_FOREGROUND_PREFIX)) delta_attributes[CtConst::TAG_FOREGROUND].clear();
        else if (str::startswith(tag_name, CtConst::TAG_BACKGROUND_PREFIX)) delta_attributes[CtConst::TAG_BACKGROUND].clear();
        else if (str::startswith(tag_name, CtConst::TAG_STYLE_PREFIX)) delta_attributes[CtConst::TAG_STYLE].clear();
        else if (str::startswith(tag_name, CtConst::TAG_UNDERLINE_PREFIX)) delta_attributes[CtConst::TAG_UNDERLINE].clear();
        else if (str::startswith(tag_name, CtConst::TAG_STRIKETHROUGH_PREFIX)) delta_attributes[CtConst::TAG_STRIKETHROUGH].clear();
        else if (str::startswith(tag_name, CtConst::TAG_INDENT_PREFIX)) delta_attributes[CtConst::TAG_INDENT].clear();
        else if (str::startswith(tag_name, CtConst::TAG_SCALE_PREFIX)) delta_attributes[CtConst::TAG_SCALE].clear();
        else if (str::startswith(tag_name, CtConst::TAG_INVISIBLE_PREFIX)) delta_attributes[CtConst::TAG_INVISIBLE].clear();
        else if (str::startswith(tag_name, CtConst::TAG_JUSTIFICATION_PREFIX)) delta_attributes[CtConst::TAG_JUSTIFICATION].clear();
        else if (str::startswith(tag_name, CtConst::TAG_LINK_PREFIX)) delta_attributes[CtConst::TAG_LINK].clear();
        else if (str::startswith(tag_name, CtConst::TAG_FAMILY_PREFIX)) delta_attributes[CtConst::TAG_FAMILY].clear();
    }
#if GTKMM_MAJOR_VERSION >= 4
    auto toggled_on = text_iter.get_toggled_tags(true/*toggled_on*/);
#else
    std::vector<Glib::RefPtr<const Gtk::TextTag>> toggled_on = text_iter.get_toggled_tags(true/*toggled_on*/);
#endif
    for (const auto& r_curr_tag : toggled_on) {
        const Glib::ustring tag_name = r_curr_tag->property_name();
        if (tag_name.empty() or CtConst::GTKSPELLCHECK_TAG_NAME == tag_name) {
            continue;
        }
        if (str::startswith(tag_name, CtConst::TAG_WEIGHT_PREFIX)) delta_attributes[CtConst::TAG_WEIGHT] = tag_name.substr(7);
        else if (str::startswith(tag_name, CtConst::TAG_FOREGROUND_PREFIX)) delta_attributes[CtConst::TAG_FOREGROUND] = tag_name.substr(11);
        else if (str::startswith(tag_name, CtConst::TAG_BACKGROUND_PREFIX)) delta_attributes[CtConst::TAG_BACKGROUND] = tag_name.substr(11);
        else if (str::startswith(tag_name, CtConst::TAG_SCALE_PREFIX)) delta_attributes[CtConst::TAG_SCALE] = tag_name.substr(6);
        else if (str::startswith(tag_name, CtConst::TAG_INVISIBLE_PREFIX)) delta_attributes[CtConst::TAG_INVISIBLE] = tag_name.substr(10);
        else if (str::startswith(tag_name, CtConst::TAG_JUSTIFICATION_PREFIX)) delta_attributes[CtConst::TAG_JUSTIFICATION] = tag_name.substr(14);
        else if (str::startswith(tag_name, CtConst::TAG_STYLE_PREFIX)) delta_attributes[CtConst::TAG_STYLE] = tag_name.substr(6);
        else if (str::startswith(tag_name, CtConst::TAG_UNDERLINE_PREFIX)) delta_attributes[CtConst::TAG_UNDERLINE] = tag_name.substr(10);
        else if (str::startswith(tag_name, CtConst::TAG_STRIKETHROUGH_PREFIX)) delta_attributes[CtConst::TAG_STRIKETHROUGH] = tag_name.substr(14);
        else if (str::startswith(tag_name, CtConst::TAG_INDENT_PREFIX)) delta_attributes[CtConst::TAG_INDENT] = tag_name.substr(7);
        else if (str::startswith(tag_name, CtConst::TAG_LINK_PREFIX)) delta_attributes[CtConst::TAG_LINK] = tag_name.substr(5);
        else if (str::startswith(tag_name, CtConst::TAG_FAMILY_PREFIX)) delta_attributes[CtConst::TAG_FAMILY] = tag_name.substr(7);
    }
    bool anyDelta{false};
    for (const auto& currDelta : delta_attributes) {
        auto keyFound = curr_attributes.find(currDelta.first);
        if (keyFound == curr_attributes.end() or keyFound->second != currDelta.second) {
            anyDelta = true;
            break;
        }
    }
    return anyDelta;
}

void CtTextIterUtil::generic_process_slot(const CtConfig* const pCtConfig,
                                          const int start_offset,
                                          const int end_offset,
                                          const Glib::RefPtr<Gtk::TextBuffer>& pTextBuffer,
                                          SerializeFunc f_serialize_func,
                                          const bool list_info/*= false*/)
{
    CtCurrAttributesMap curr_attributes;
    CtCurrAttributesMap delta_attributes;
    for (const auto& tag_property : CtConst::TAG_PROPERTIES) {
        curr_attributes[tag_property].clear();
    }
    Gtk::TextIter curr_start_iter = pTextBuffer->get_iter_at_offset(start_offset);
    Gtk::TextIter curr_end_iter = curr_start_iter;
    Gtk::TextIter real_end_iter = end_offset == -1 ? pTextBuffer->end() : pTextBuffer->get_iter_at_offset(end_offset);

    if (CtTextIterUtil::rich_text_attributes_update(curr_end_iter, curr_attributes, delta_attributes)) {
        for (auto& currDelta : delta_attributes) {
            curr_attributes[currDelta.first] = currDelta.second;
        }
    }

    CtListInfo curr_list_info;
    bool last_was_newline{false};
    if (not curr_end_iter.backward_char()) {
        last_was_newline = true;
    }
    else {
        last_was_newline = '\n' == curr_end_iter.get_char();
        curr_end_iter.forward_char();
    }

    while (curr_end_iter.forward_char()) {
        if (curr_end_iter.compare(real_end_iter) >= 0) {
            break;
        }

        if (list_info and last_was_newline) {
            curr_list_info = CtList{pCtConfig, pTextBuffer}.get_paragraph_list_info(curr_end_iter);
        }

        last_was_newline = '\n' == curr_end_iter.get_char();

        if (CtTextIterUtil::rich_text_attributes_update(curr_end_iter, curr_attributes, delta_attributes) or
            (list_info and last_was_newline))
        {
            f_serialize_func(curr_start_iter, curr_end_iter, curr_attributes, &curr_list_info);
            for (auto& currDelta : delta_attributes) curr_attributes[currDelta.first] = currDelta.second;
            curr_start_iter = curr_end_iter;
        }
    }

    if (curr_start_iter.compare(real_end_iter) < 0) {
        f_serialize_func(curr_start_iter, real_end_iter, curr_attributes, &curr_list_info);
    }
}

bool CtTextIterUtil::extend_selection_if_collapsed_text(Gtk::TextIter& iter_sel_end, const CtTreeIter& ctTreeIter, CtMainWin* pCtMainWin)
{
    if ('\n' == iter_sel_end.get_char()) {
        Gtk::TextIter iter_tmp = iter_sel_end;
        if (iter_tmp.backward_char()) {
            Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor = iter_tmp.get_child_anchor();
            if (pChildAnchor) {
                CtAnchoredWidget* pCtAnchoredWidget = ctTreeIter.get_anchored_widget(pChildAnchor);
                if (pCtAnchoredWidget) {
                    auto pCtImageAnchor = dynamic_cast<CtImageAnchor*>(pCtAnchoredWidget);
                    if (pCtImageAnchor and
                        0 != CtStrUtil::is_header_anchor_name(pCtImageAnchor->get_anchor_name()) and
                        CtAnchorExpCollState::Collapsed == pCtImageAnchor->get_exp_coll_state())
                    {
                        // we must include the hidden collapsed text in the copy
                        const std::string tagPropVal{"h" + std::to_string(CtStrUtil::is_header_anchor_name(pCtImageAnchor->get_anchor_name()))};
                        const std::string tagNameInvis = pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_INVISIBLE, tagPropVal);
                        Glib::RefPtr<Gtk::TextTag> pTextTagInvis = pCtMainWin->get_text_tag_table()->lookup(tagNameInvis);
                        if (iter_tmp.forward_to_tag_toggle(pTextTagInvis)) {
                            const auto toggled_on = iter_tmp.get_toggled_tags(true/*toggled_on*/);
                            for (const auto& pCurrTag : toggled_on) {
#if GTKMM_MAJOR_VERSION >= 4
                                if (
#if GTKMM_MAJOR_VERSION >= 4
                                    pCurrTag->property_name().get_value() == Glib::ustring(tagNameInvis)
#else
                                    pCurrTag->property_name() == tagNameInvis
#endif
                                ) {
#else
                                if (pCurrTag->property_name() == tagNameInvis) {
#endif
                                    // found the start as expected, now we need to move to the end
                                    (void)iter_tmp.forward_to_tag_toggle(pTextTagInvis);
                                    iter_sel_end = iter_tmp;
                                    spdlog::debug("forwarded selection end to include collapsed section");
                                    return true;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return false;
}

const gchar* CtTextIterUtil::get_text_iter_alignment(const Gtk::TextIter& textIter, CtMainWin* pCtMainWin)
{
    const char* retVal{CtConst::TAG_PROP_VAL_LEFT};
    for (const gchar* currAlignType : CtConst::TAG_ALIGNMENTS)
    {
        const std::string tagName = pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_JUSTIFICATION, currAlignType);
        if (textIter.has_tag(pCtMainWin->get_text_tag_table()->lookup(tagName)))
        {
            retVal = currAlignType;
            break;
        }
    }
    return retVal;
}

PangoDirection CtTextIterUtil::get_pango_direction(const Gtk::TextIter& textIter)
{
    {
        Gtk::TextIter backwards{textIter};
        while (backwards.backward_char()) {
            const gunichar wc = backwards.get_char();
            if ('\n' == wc) {
                break;
            }
            PangoDirection retDir = CtStrUtil::gtk_pango_unichar_direction(wc);
            if (PANGO_DIRECTION_NEUTRAL != retDir) {
                return retDir;
            }
        }
    }
    {
        Gtk::TextIter forwards{textIter};
        while (forwards.forward_char()) {
            const gunichar wc = forwards.get_char();
            if ('\n' == wc) {
                break;
            }
            PangoDirection retDir = CtStrUtil::gtk_pango_unichar_direction(wc);
            if (PANGO_DIRECTION_NEUTRAL != retDir) {
                return retDir;
            }
        }
    }
    return PANGO_DIRECTION_NEUTRAL;
}

int CtTextIterUtil::get_words_count(const Glib::RefPtr<Gtk::TextBuffer>& text_buffer)
{
    if (not text_buffer) {
        return 0;
    }
    return get_words_count(text_buffer->get_text(true));
}

int CtTextIterUtil::get_words_count(const Glib::ustring& text)
{
    if (text.empty()) {
        return 0;
    }

    int words = 0;
    const int text_size = static_cast<int>(text.size());
    std::vector<PangoLogAttr> attrs(text_size + 1);
    pango_get_log_attrs(text.c_str(),
                        -1,
                        0,
                        pango_language_get_default(),
                        attrs.data(),
                        text_size + 1);
    for (int i = 0; i < text_size; ++i) {
        if (attrs[i].is_word_start) {
            ++words;
        }
    }
    return words;
}

// Returns the Line Content Given the Text Iter
Glib::ustring CtTextIterUtil::get_line_content(Glib::RefPtr<Gtk::TextBuffer> text_buffer, const int match_end_offset)
{
    Gtk::TextIter line_start = text_buffer->get_iter_at_offset(match_end_offset);
    Gtk::TextIter line_end = line_start;
    if (not line_start.backward_char()) return "";
    while (line_start.get_char() != '\n')
        if (not line_start.backward_char())
            break;
    if (line_start.get_char() == '\n')
        line_start.forward_char();
    while (line_end.get_char() != '\n')
        if (not line_end.forward_char())
            break;
    Glib::ustring line_content = text_buffer->get_text(line_start, line_end);
    return line_content.size() <= LINE_CONTENT_LIMIT ?
        line_content : line_content.substr(0u, LINE_CONTENT_LIMIT) + "...";
}

Glib::ustring CtTextIterUtil::get_line_content(const Glib::ustring& text_multiline, const int match_end_offset)
{
    std::vector<Glib::ustring> splitted = str::split(text_multiline, "\n");
    int sum_rows_chars{0};
    for (const Glib::ustring& line_content : splitted) {
        sum_rows_chars += line_content.size();
        ++sum_rows_chars; // newline
        if (sum_rows_chars >= match_end_offset) {
            return line_content.size() <= LINE_CONTENT_LIMIT ?
                line_content : line_content.substr(0u, LINE_CONTENT_LIMIT) + "...";
        }
    }
    spdlog::warn("!! {} offs {}", __FUNCTION__, match_end_offset);
    return "!?";
}

// Returns the First Not Empty Line Content Given the Text Buffer
Glib::ustring CtTextIterUtil::get_first_line_content(Glib::RefPtr<Gtk::TextBuffer> text_buffer)
{
    Gtk::TextIter start_iter = text_buffer->get_iter_at_offset(0);
    while (start_iter.get_char() == '\n')
        if (not start_iter.forward_char())
            return "";
    Gtk::TextIter end_iter = start_iter;
    while (end_iter.get_char() != '\n')
        if (not end_iter.forward_char())
            break;
    Glib::ustring line_content = text_buffer->get_text(start_iter, end_iter);
    return line_content.size() <= LINE_CONTENT_LIMIT ?
        line_content : line_content.substr(0u, LINE_CONTENT_LIMIT) + "...";
}

// copied from https://gitlab.gnome.org/GNOME/gtk.git  origin/gtk-3-24  gtkpango.c  _gtk_pango_unichar_direction
PangoDirection CtStrUtil::gtk_pango_unichar_direction(gunichar ch)
{
  FriBidiCharType fribidi_ch_type;

  G_STATIC_ASSERT (sizeof (FriBidiChar) == sizeof (gunichar));

  fribidi_ch_type = fribidi_get_bidi_type (ch);

  if (!FRIBIDI_IS_STRONG (fribidi_ch_type))
    return PANGO_DIRECTION_NEUTRAL;
  else if (FRIBIDI_IS_RTL (fribidi_ch_type))
    return PANGO_DIRECTION_RTL;
  else
    return PANGO_DIRECTION_LTR;
}
// copied from https://gitlab.gnome.org/GNOME/gtk.git  origin/gtk-3-24  gtkpango.c  _gtk_pango_find_base_dir
PangoDirection CtStrUtil::gtk_pango_find_base_dir(const gchar *text, gint length)
{
  PangoDirection dir = PANGO_DIRECTION_NEUTRAL;
  const gchar *p;

  g_return_val_if_fail (text != NULL || length == 0, PANGO_DIRECTION_NEUTRAL);

  p = text;
  while ((length < 0 || p < text + length) && *p)
    {
      gunichar wc = g_utf8_get_char (p);

      dir = CtStrUtil::gtk_pango_unichar_direction (wc);

      if (dir != PANGO_DIRECTION_NEUTRAL)
        break;

      p = g_utf8_next_char (p);
    }

  return dir;
}

int CtStrUtil::gtk_pango_find_start_of_dir(const gchar* text, const PangoDirection dir)
{
    const gchar* p{text};
    while (*p) {
        gunichar wc = g_utf8_get_char(p);
        if (CtStrUtil::gtk_pango_unichar_direction(wc) == dir) {
            return p - text;
        }
        p = g_utf8_next_char(p);
    }
    return -1;
}

std::vector<bool> CtStrUtil::get_rtl_for_lines(const Glib::ustring& text)
{
    std::vector<bool> ret_vec;
    std::vector<Glib::ustring> lines = str::split(text, "\n");
    for (const auto& curr_line : lines) {
        ret_vec.push_back(PANGO_DIRECTION_RTL == CtStrUtil::gtk_pango_find_base_dir(curr_line.c_str(), -1));
    }
    return ret_vec;
}

bool CtStrUtil::is_str_true(const Glib::ustring& inStr)
{
    bool retVal{false};
    if (CtConst::TAG_PROP_VAL_TRUE == inStr.lowercase() or
        "1" == inStr)
    {
        retVal = true;
    }
    return retVal;
}

int CtStrUtil::is_header_anchor_name(const Glib::ustring& anchorName)
{
    static Glib::RefPtr<Glib::Regex> pRegExpAnchorNamePattern = Glib::Regex::create("h(\\d+)-\\d+");
    Glib::MatchInfo matchInfo;
    if (pRegExpAnchorNamePattern->match(anchorName, matchInfo)) {
        const int h_num = atoi(matchInfo.fetch(1).c_str());
        if (h_num >= 1 and h_num <= 6) {
            return h_num;
        }
    }
    return 0;
}

bool CtStrUtil::is_256sum(const Glib::ustring& in_string)
{
    if (64 == in_string.size()) {
        static Glib::RefPtr<Glib::Regex> pRegExp256sum = Glib::Regex::create("^[0-9a-f]+$");
        return pRegExp256sum->match(in_string);
    }
    return false;
}

gint64 CtStrUtil::gint64_from_gstring(const gchar* inGstring, bool hexPrefix)
{
    gint64 retVal;
    if (hexPrefix or g_strrstr(inGstring, "0x"))
    {
        retVal = g_ascii_strtoll(inGstring, nullptr, 16);
    }
    else
    {
        retVal = g_ascii_strtoll(inGstring, nullptr, 10);
    }
    return retVal;
}

std::string ct_double_to_str(const double value)
{
    gchar buffer[G_ASCII_DTOSTR_BUF_SIZE + 310]; // the largest number has 309 digits
    return g_ascii_formatd(buffer, sizeof(buffer), "%.6f", value);
}

double ct_double_from_str(const std::string& text)
{
    std::string with_point{text};
    std::replace(with_point.begin(), with_point.end(), ',', '.');
    char* pEnd{nullptr};
    errno = 0;
    const double ret = g_ascii_strtod(with_point.c_str(), &pEnd);
    if (pEnd == with_point.c_str() or '\0' != *pEnd or ERANGE == errno) throw std::invalid_argument{"not a number: " + text};
    return ret;
}

int CtStrUtil::stoi_or_default(const std::string& inStr, int defaultVal)
{
    const gint64 val = stoll_or_default(inStr, static_cast<gint64>(defaultVal));
    if (val < std::numeric_limits<int>::min() or val > std::numeric_limits<int>::max()) {
        return defaultVal;
    }
    return static_cast<int>(val);
}

int CtStrUtil::size_or_default(const std::string& inStr, int defaultVal/*= 0*/)
{
    return std::clamp(stoi_or_default(inStr, defaultVal), 0, 100000);
}

gint64 CtStrUtil::stoll_or_default(const std::string& inStr, gint64 defaultVal)
{
    if (inStr.empty()) {
        return defaultVal;
    }
    errno = 0;
    char* endptr = nullptr;
    const gint64 val = g_ascii_strtoll(inStr.c_str(), &endptr, 10);
    if (errno == ERANGE or endptr == inStr.c_str()) {
        return defaultVal;
    }
    return val;
}

guint32 CtStrUtil::guint32_from_hex_chars(const char* hexChars, guint8 numChars)
{
    char hexstring[9];
    if (numChars > 8)
    {
        numChars = 8;
    }
    strncpy(hexstring, hexChars, numChars);
    hexstring[numChars] = 0;
    return (guint32)strtoul(hexstring, nullptr, 16);
}

std::vector<int> CtStrUtil::gstring_split_to_int(const gchar* inStr, const gchar* delimiter, gint max_tokens)
{
    std::vector<int> retVec;
    gchar** arrayOfStrings = g_strsplit(inStr, delimiter, max_tokens);
    for (gchar** ptr = arrayOfStrings; *ptr; ptr++) {
        int curr_int = gint64_from_gstring(*ptr);
        retVec.push_back(curr_int);
    }
    g_strfreev(arrayOfStrings);
    return retVec;
}
std::vector<gint64> CtStrUtil::gstring_split_to_int64(const gchar* inStr, const gchar* delimiter, gint max_tokens)
{
    std::vector<gint64> retVec;
    gchar** arrayOfStrings = g_strsplit(inStr, delimiter, max_tokens);
    for (gchar** ptr = arrayOfStrings; *ptr; ptr++) {
        gint64 curr_int = gint64_from_gstring(*ptr);
        retVec.push_back(curr_int);
    }
    g_strfreev(arrayOfStrings);
    return retVec;
}

std::vector<gint64> CtStrUtil::docmodel_version_split(const std::string& text)
{
    static const auto re = Glib::Regex::create("(\\d+)\\.(\\d+)\\.(\\d+)[+-]docmodel\\.?(\\d+)");
    const Glib::ustring searched{text}; // match refers to it
    Glib::MatchInfo match;
    if (not re->match(searched, match)) return {};
    std::vector<gint64> version;
    for (int i = 1; i <= 4; ++i) version.push_back(CtStrUtil::gint64_from_gstring(match.fetch(i).c_str()));
    return version;
}

// returned pointer must be freed with g_strfreev()
gchar** CtStrUtil::vector_to_array(const std::vector<std::string>& inVec)
{
    gchar** array = g_new(gchar*, inVec.size()+1);
    for (size_t i = 0; i < inVec.size(); ++i) {
        array[i] = g_strdup(inVec[i].c_str());
    }
    array[inVec.size()] = nullptr;
    return array;
}

int CtStrUtil::natural_compare(const Glib::ustring& left, const Glib::ustring& right)
{
    enum mode_t { STRING, NUMBER } mode = STRING;
    auto l = left.begin();
    auto r = right.begin();
    while (l != left.end() && r != right.end())
    {
        if (mode == STRING)
        {
            while (l != left.end() && r != right.end())
            {
                auto l_char = *l, r_char = *r;
                const gint l_digit = g_unichar_digit_value(l_char), r_digit = g_unichar_digit_value(r_char);
                if (l_digit != -1 && r_digit != -1)
                {
                    mode = NUMBER;
                    break;
                }
                if (l_digit != -1) return -1;       // if only the left character is a digit, we have a result
                if(r_digit != -1) return +1;        // if only the right character is a digit, we have a result
                const int diff = Glib::ustring(1, l_char).compare(Glib::ustring(1, r_char)); // compute the difference of both characters
                if (diff != 0) return diff;         // if they differ we have a result
                // otherwise process the next characters
                ++l;
                ++r;
            }
        }
        else // mode = NUMBER
        {
            Glib::ustring l_number;
            for (; l != left.end() && g_unichar_digit_value(*l) != -1; ++l)
                l_number += *l;
            Glib::ustring r_number;
            for (; r != right.end() && g_unichar_digit_value(*r) != -1; ++r)
                r_number += *r;
            // converting number to integer can give INT overflow, so comparing them as strings
            int max_str_len = std::max(l_number.size(), r_number.size());
            l_number = str::repeat("0", max_str_len - l_number.size()) + l_number; // padding with '0' for easer comparing
            r_number = str::repeat("0", max_str_len - r_number.size()) + r_number; // padding with '0' for easer comparing
            const int diff = l_number.compare(r_number);
            if (diff != 0)
                return diff;
            // continue the next substring
            mode = STRING;
        }
    }
    if (l != left.end()) return +1;
    if (r != right.end()) return -1;
    return 0;
}

Glib::ustring CtStrUtil::highlight_words(const Glib::ustring& text,
                                         std::vector<Glib::ustring> words,
                                         const Glib::ustring& markup_tag/*= "b"*/)
{
    if (words.empty()) {
        return str::xml_escape(text);
    }

    for (auto& word : words) {
        word = str::re_escape(word);
    }

    // Build a regular expression of the form "(word1|word2|...)", matching any of the words.
    // The outer parentheses also define a capturing group, which is important (see below).
    Glib::ustring pattern = "(" + str::join(words, "|") + ")";
#if GTKMM_MAJOR_VERSION >= 4
    auto regex = Glib::Regex::create(pattern.c_str(), Glib::Regex::CompileFlags::CASELESS);
#else
    auto regex = Glib::Regex::create(pattern.c_str(), Glib::RegexCompileFlags::REGEX_CASELESS);
#endif

    Glib::ustring builder;
    // Regex.split also returns capturing group matches from the "delimiter",
    // and since the entire pattern is a capturing group, the result is all of the text,
    // split into matches and non-matches of words
    for (auto part : regex->split(text)) {
        auto part_markup = str::xml_escape(part);

        // Note that while Regex.match looks for matches anywhere within a string,
        // partial matches cannot occur here because the parts are already split
        // along pattern boundaries
        if (regex->match(part)) {
            builder.append("<").append(markup_tag).append(">");
            builder.append(part_markup);
            builder.append("</").append(markup_tag).append(">");
        } else {
            builder.append(part_markup);
        }
    }

    return builder;
}

Glib::ustring CtStrUtil::get_accelerator_label(const std::string& accelerator)
{
    guint key;
    GdkModifierType mod;
    gtk_accelerator_parse(accelerator.c_str(), &key, &mod);
    g_autofree gchar* label = gtk_accelerator_get_label(key, mod);
    return Glib::ustring(label);
}

std::string CtStrUtil::get_internal_link_from_http_url(std::string link_url)
{
    if (str::startswith_url(link_url.c_str()))      return "webs " + link_url;
    else if (str::startswith(link_url, "file://"))  return "file " + Glib::Base64::encode(link_url.substr(7));
    else                                            return "webs http://" + link_url;
}

// UTF-8 text with characters outside of ASCII. Text in other encodings almost never has such
// bytes in an order that is right for UTF-8. NUL, only in UTF-16 and UTF-32, is not valid here
static bool _is_utf8_beyond_ascii(const char* const pData, const size_t dataLen)
{
    return std::any_of(pData, pData + dataLen, [](const char c) { return static_cast<unsigned char>(c) >= 0x80u; }) and
           g_utf8_validate(pData, static_cast<gssize>(dataLen), nullptr);
}

std::string CtStrUtil::get_encoding(const char* const pData, const size_t dataLen)
{
    std::string charset;
    // look at the BOM first if present
    // https://en.wikipedia.org/wiki/Byte_order_mark
    if      (g_str_has_prefix(pData,             "\xEF\xBB\xBF"))        { charset = "UTF-8"; }
    else if (dataLen >= 4 and 0 == memcmp(pData, "\x00\x00\xFE\xFF", 4)) { charset = "UTF-32BE"; }
    else if (dataLen >= 4 and 0 == memcmp(pData, "\xFF\xFE\x00\x00", 4)) { charset = "UTF-32LE"; }
    else if (g_str_has_prefix(pData,             "\xFE\xFF"))            { charset = "UTF-16BE"; }
    else if (g_str_has_prefix(pData,             "\xFF\xFE"))            { charset = "UTF-16LE"; }
    else if (g_str_has_prefix(pData,             "\x2B\x2F\x76"))        { charset = "UTF-7"; }
    else if (g_str_has_prefix(pData,             "\xF7\x64\x4C"))        { charset = "UTF-1"; }
    else if (g_str_has_prefix(pData,             "\xDD\x73\x66\x73"))    { charset = "UTF-EBCDIC"; }
    else if (g_str_has_prefix(pData,             "\x0E\xFE\xFF"))        { charset = "SCSU"; }
    else if (g_str_has_prefix(pData,             "\xFB\xEE\x28"))        { charset = "BOCU-1"; }
    else if (g_str_has_prefix(pData,             "\x84\x31\x95\x33"))    { charset = "GB-18030"; }
    else if (_is_utf8_beyond_ascii(pData, dataLen))                      { charset = "UTF-8"; } // uchardet can take a short text for another one
    else {
        // no BOM, try with uchardet
        uchardet_t handle = uchardet_new();
        if (0 == uchardet_handle_data(handle, pData, dataLen)) {
            uchardet_data_end(handle);
            charset = uchardet_get_charset(handle);
        }
        uchardet_delete(handle);
    }
    spdlog::debug("{} -> charset: {}", dataLen, charset);
    return charset;
}

bool CtStrUtil::is_codeset_not_utf8(const std::string& codeset)
{
    return not codeset.empty() and codeset != "ASCII" and codeset != "UTF-8";
}

void CtStrUtil::convert_if_not_utf8(std::string& inOutText, const bool sanitise)
{
    const std::string codeset = CtStrUtil::get_encoding(inOutText.c_str(), inOutText.size());
    if (CtStrUtil::is_codeset_not_utf8(codeset)) {
        gsize bytes_read, bytes_written;
        g_autofree gchar* pConverted = g_convert_with_fallback(
            inOutText.c_str(), inOutText.size(), "UTF-8", codeset.c_str(), "?"/*fallback*/,
            &bytes_read, &bytes_written, NULL);
        if (pConverted) {
            // ok converted
            if (g_str_has_prefix(pConverted, "\xEF\xBB\xBF")) {
                // remove UTF-8 BOM
                inOutText = std::string{pConverted+3, bytes_written-3};
            }
            else {
                inOutText = std::string{pConverted, bytes_written};
            }
        }
        else {
            spdlog::debug("!! {} pConverted", __FUNCTION__);
            return;
        }
    }
    else if (Glib::str_has_prefix(inOutText, "\xEF\xBB\xBF")) {
        // remove UTF-8 BOM
        inOutText = inOutText.substr(3);
    }
    if (sanitise) {
        inOutText = str::sanitize_bad_symbols(inOutText);
    }
}

static bool _g_file_load_into_source_buffer(GFile* pGFile, GtkSourceBuffer* pGtkSourceBuffer)
{
    GtkSourceFile* pGtkSourceFile = gtk_source_file_new();
    gtk_source_file_set_location(pGtkSourceFile, pGFile);
    GtkSourceFileLoader* pGtkSourceFileLoader = gtk_source_file_loader_new(pGtkSourceBuffer, pGtkSourceFile);
    int operationStatus{0};
    auto f_GAsyncReadyCallback = [](GObject* pSourceObject, GAsyncResult* pRes, gpointer user_data){
        g_autoptr(GError) pError{nullptr};
        const bool retVal = gtk_source_file_loader_load_finish((GtkSourceFileLoader*)pSourceObject,
                                                               pRes,
                                                               &pError);
        if (not retVal and pError) {
            spdlog::warn("!! {} {}", __FUNCTION__, pError->message);
        }
        int* pOperationStatus = (int*)user_data;
        *pOperationStatus = retVal ? 1 : -1;
    };
    gtk_source_file_loader_load_async(pGtkSourceFileLoader,
                                      G_PRIORITY_HIGH,
                                      NULL/*cancellable*/,
                                      NULL/*progress_callback*/,
                                      NULL/*progress_callback_data*/,
                                      NULL/*progress_callback_notify*/,
                                      f_GAsyncReadyCallback,
                                      &operationStatus/*user_data*/);
    while (0 == operationStatus) {
        g_usleep(10000); // wait 10 msec
        #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        while (gtk_events_pending()) gtk_main_iteration();
        #else
        while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
        #endif
    }
    g_object_unref(pGtkSourceFileLoader);
    g_object_unref(pGtkSourceFile);
    return operationStatus > 0;
}

bool CtStrUtil::file_any_encoding_load_into_source_buffer(const std::string& filepath, GtkSourceBuffer* pGtkSourceBuffer)
{
    GFile* pGFile = g_file_new_for_path(filepath.c_str());
    const bool retVal = _g_file_load_into_source_buffer(pGFile, pGtkSourceBuffer);
    g_object_unref(pGFile);
    return retVal;
}

bool CtStrUtil::string_any_encoding_load_into_source_buffer(const char* pChar, GtkSourceBuffer* pGtkSourceBuffer)
{
    GFileIOStream* pGFileIOStream{NULL};
    GFile* pGFile = g_file_new_tmp(NULL/*tmpl*/, &pGFileIOStream, NULL/*GError***/);
    if (not pGFile or not pGFileIOStream or not g_output_stream_write_all(
            g_io_stream_get_output_stream(G_IO_STREAM(pGFileIOStream)),
            pChar,
            strlen(pChar),
            NULL/*bytes_written*/,
            NULL/*cancellable*/,
            NULL/*GError***/))
    {
        return false;
    }
    const bool retVal = _g_file_load_into_source_buffer(pGFile, pGtkSourceBuffer);
    g_object_unref(pGFileIOStream);
    g_object_unref(pGFile);
    return retVal;
}

bool CtStrUtil::string_any_encoding_to_utf8(const char* pChar, Glib::ustring& utf8_text)
{
    GtkSourceBuffer* pGtkSourceBuffer = gtk_source_buffer_new(NULL);
    if (CtStrUtil::string_any_encoding_load_into_source_buffer(pChar, pGtkSourceBuffer)) {
        auto pGtkTextBuffer = GTK_TEXT_BUFFER(pGtkSourceBuffer);
        GtkTextIter start, end;
        gtk_text_buffer_get_start_iter(pGtkTextBuffer, &start);
        gtk_text_buffer_get_end_iter(pGtkTextBuffer, &end);
        g_autofree gchar* pText = gtk_text_buffer_get_text(pGtkTextBuffer, &start, &end, false/*include_hidden_chars*/);
        if (pText) {
            utf8_text = pText;
            return true;
        }
    }
    return false;
}

static bool _decode(const std::string& text, const char* charset, Glib::ustring& utf8)
{
    if (not charset or not *charset) return false;
    gsize numWritten{0};
    g_autoptr(GError) pError{nullptr};
    g_autofree gchar* pConverted = g_convert_with_fallback(text.data(), static_cast<gssize>(text.size()), "UTF-8", charset, "\xEF\xBF\xBD",
                                                           nullptr, &numWritten, &pError);
    if (pConverted and g_utf8_validate(pConverted, static_cast<gssize>(numWritten), nullptr)) {
        utf8 = Glib::ustring{std::string{pConverted, numWritten}};
        return true;
    }
    return false;
}

// Also right for ISO-8859-1, that browsers read in the same way
static Glib::ustring _decode_windows_1252(const std::string& text)
{
    static constexpr std::array<gunichar, 32> from_80{
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
    std::string ret;
    ret.reserve(text.size());
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x80) {
            ret += ch;
            continue;
        }
        gchar buffer[6];
        ret.append(buffer, static_cast<size_t>(g_unichar_to_utf8(c < 0xA0 ? from_80[c - 0x80u] : c, buffer)));
    }
    return Glib::ustring{ret};
}

Glib::ustring CtStrUtil::markup_to_text(const std::string& bytes)
{
    const auto f_text = [&bytes]() -> Glib::ustring {
        Glib::ustring text;
        static const std::vector<std::pair<std::string, const char*>> boms{
            {"\xEF\xBB\xBF", "UTF-8"}, {std::string{"\xFF\xFE\0\0", 4}, "UTF-32LE"}, {std::string{"\0\0\xFE\xFF", 4}, "UTF-32BE"},
            {"\xFF\xFE", "UTF-16LE"}, {"\xFE\xFF", "UTF-16BE"}};
        for (const auto& [bom, charset] : boms) {
            if (str::startswith(bytes, bom) and _decode(bytes.substr(bom.size()), charset, text)) return text;
        }

        // UTF-8 when nearly all of it is right, also against what the page says. Text in other encodings almost never is
        g_autofree gchar* pValid = g_utf8_make_valid(bytes.data(), static_cast<gssize>(bytes.size()));
        const Glib::ustring utf8{pValid};
        size_t wrong{0u}, beyond_ascii{0u};
        for (const gunichar ch : utf8) {
            if (0xFFFD == ch) ++wrong;
            if (ch >= 0x80) ++beyond_ascii;
        }
        if (beyond_ascii > 0u and wrong * 5u < beyond_ascii) return utf8;

        static const std::regex re_charset{R"re(<(?:meta|\?xml)\b[^>]*?\b(?:charset|encoding)\s*=\s*["']?\s*([\w:.\-]+))re", std::regex::icase};
        std::string charset;
        std::smatch match;
        const std::string head = bytes.substr(0, 8192);
        if (std::regex_search(head, match, re_charset)) charset = Glib::ustring{match[1].str()}.lowercase().raw();
        if (charset == "gb2312") charset = "gb18030"; // the larger one, that is meant
        if (str::startswith(charset, "utf-16") or str::startswith(charset, "utf-32")) charset.clear(); // it could not be read here
        static const std::set<std::string> western{"ascii", "us-ascii", "iso-8859-1", "iso8859-1", "latin1", "windows-1252", "cp1252"};
        if (0u == western.count(charset)) {
            if (not charset.empty() and is_codeset_not_utf8(Glib::ustring{charset}.uppercase().raw()) and _decode(bytes, charset.c_str(), text)) return text;
            if (0u == beyond_ascii) return utf8;
            // Other alphabets are recognised. The encodings of the Latin one are not, when there are few letters with accents
            static const std::regex re_latin{"^(ISO-8859-([1-4]|9|1[03-6])|WINDOWS-125[02478]|IBM852|IBM865|MAC-CENTRALEUROPE|VISCII)$", std::regex::icase};
            const std::string found = get_encoding(bytes.data(), bytes.size());
            if (not found.empty() and is_codeset_not_utf8(found) and not std::regex_match(found, re_latin) and _decode(bytes, found.c_str(), text)) return text;
        }
        return _decode_windows_1252(bytes);
    };
    return str::sanitize_bad_symbols(f_text());
}

std::string CtStrUtil::link_with_new_node_id(const std::string& link, const std::map<gint64, gint64>& newIds)
{
    const std::string start = CtConst::LINK_TYPE_NODE + CtConst::CHAR_SPACE;
    if (not str::startswith(link, start)) return link;
    const size_t end = std::min(link.find(CtConst::CHAR_SPACE, start.size()), link.size());
    const auto it = newIds.find(CtStrUtil::stoll_or_default(link.substr(start.size(), end - start.size()), 0));
    return newIds.end() == it ? "" : start + std::to_string(it->second) + link.substr(end);
}

bool CtStrUtil::file_any_encoding_to_utf8(const std::string& filepath, Glib::ustring& utf8_text)
{
    GtkSourceBuffer* pGtkSourceBuffer = gtk_source_buffer_new(NULL);
    if (CtStrUtil::file_any_encoding_load_into_source_buffer(filepath, pGtkSourceBuffer)) {
        auto pGtkTextBuffer = GTK_TEXT_BUFFER(pGtkSourceBuffer);
        GtkTextIter start, end;
        gtk_text_buffer_get_start_iter(pGtkTextBuffer, &start);
        gtk_text_buffer_get_end_iter(pGtkTextBuffer, &end);
        g_autofree gchar* pText = gtk_text_buffer_get_text(pGtkTextBuffer, &start, &end, false/*include_hidden_chars*/);
        if (pText) {
            if (g_str_has_prefix(pText, "\xEF\xBB\xBF")) {
                // remove UTF-8 BOM
                utf8_text = pText+3;
            }
            else {
                utf8_text = pText;
            }
            return true;
        }
    }
    return false;
}

Glib::ustring CtFontUtil::get_font_family(const Glib::ustring& fontStr)
{
    try {
        std::vector<Glib::ustring> fontStr_splitted = str::split(fontStr, " ");
        fontStr_splitted.pop_back();
        Glib::ustring retVal = str::join(fontStr_splitted, CtConst::CHAR_SPACE);
        return retVal;
    }
    catch (...) {
        spdlog::warn("{} {}", __FUNCTION__, fontStr.raw());
    }
    return Pango::FontDescription(fontStr).get_family();
}

int CtFontUtil::get_font_size(const Glib::ustring& fontStr)
{
    try {
        const std::vector<Glib::ustring> fontStr_splitted = str::split(fontStr, " ");
        const int retVal = std::stoi(fontStr_splitted.back());
        return retVal;
    }
    catch (...) {
        spdlog::warn("{} {}", __FUNCTION__, fontStr.raw());
    }
    return Pango::FontDescription(fontStr).get_size()/Pango::SCALE;
}

Glib::ustring CtFontUtil::get_font_str(const Glib::ustring& fontFamily, const int fontSize)
{
    return fontFamily + CtConst::CHAR_SPACE + std::to_string(fontSize);
}

double CtFontUtil::get_font_size_d(const Glib::ustring& fontStr)
{
    // Pango stores size in 1/PANGO_SCALE pt. Read directly to preserve
    // fractional precision (avoids the integer truncation in get_font_size).
    return (double)Pango::FontDescription(fontStr).get_size() / (double)Pango::SCALE;
}

Glib::ustring CtFontUtil::get_font_str(const Glib::ustring& fontFamily, const double fontSize)
{
    // If size is whole, emit as integer for backward-compatible config files.
    // Otherwise emit one decimal — Pango parses "Family 11.5" natively.
    if (std::abs(fontSize - std::round(fontSize)) < 0.001) {
        return fontFamily + CtConst::CHAR_SPACE + std::to_string((int)std::round(fontSize));
    }
    // fmt::format uses '.' as decimal separator regardless of LC_NUMERIC,
    // unlike snprintf("%.1f"). Pango font-description parsing requires '.'
    // (e.g. "Sans 11,5" gets parsed as size 5 in a comma-decimal locale),
    // so use fmt to stay locale-independent.
    return fontFamily + CtConst::CHAR_SPACE + fmt::format("{:.1f}", fontSize);
}

void CtRgbUtil::set_rgb24str_from_rgb24int(guint32 rgb24Int, char* rgb24StrOut)
{
    guint8 r = (rgb24Int >> 16) & 0xff;
    guint8 g = (rgb24Int >> 8) & 0xff;
    guint8 b = rgb24Int & 0xff;
    sprintf(rgb24StrOut, "#%.2x%.2x%.2x", r, g, b);
}

guint32 CtRgbUtil::get_rgb24int_from_rgb24str(const char* rgb24Str)
{
    const char* scanStart = g_str_has_prefix(rgb24Str, "#") ? rgb24Str + 1 : rgb24Str;
    guint32 r = CtStrUtil::guint32_from_hex_chars(scanStart, 2);
    guint32 g = CtStrUtil::guint32_from_hex_chars(scanStart+2, 2);
    guint32 b = CtStrUtil::guint32_from_hex_chars(scanStart+4, 2);
    return (r << 16 | g << 8 | b);
}

char* CtRgbUtil::set_rgb24str_from_str_any(const char* rgbStrAny, char* rgb24StrOut)
{
    if (g_str_has_prefix(rgbStrAny, "rgb")) {
        Gdk::RGBA rgba{rgbStrAny};
        guint16 r = rgba.get_red_u();
        guint16 g = rgba.get_green_u();
        guint16 b = rgba.get_blue_u();
        r >>= 8;
        g >>= 8;
        b >>= 8;
        sprintf(rgb24StrOut, "#%.2x%.2x%.2x", r, g, b);
        return rgb24StrOut;
    }
    const char* scanStart = g_str_has_prefix(rgbStrAny, "#") ? rgbStrAny + 1 : rgbStrAny;
    switch (strlen(scanStart)) {
        case 12: {
            guint16 r = (guint16)CtStrUtil::guint32_from_hex_chars(scanStart, 4);
            guint16 g = (guint16)CtStrUtil::guint32_from_hex_chars(scanStart+4, 4);
            guint16 b = (guint16)CtStrUtil::guint32_from_hex_chars(scanStart+8, 4);
            r >>= 8;
            g >>= 8;
            b >>= 8;
            sprintf(rgb24StrOut, "#%.2x%.2x%.2x", r, g, b);
        } break;
        case 6: {
            sprintf(rgb24StrOut, "#%s", scanStart);
        } break;
        case 3: {
            sprintf(rgb24StrOut, "#%c%c%c%c%c%c", scanStart[0], scanStart[0], scanStart[1], scanStart[1], scanStart[2], scanStart[2]);
        } break;
        default:
            spdlog::error("!! set_rgb24str_from_str_any {}", rgbStrAny);
            sprintf(rgb24StrOut, "#");
    }
    return rgb24StrOut;
}


Glib::ustring CtRgbUtil::rgb_to_no_white(Glib::ustring in_rgb)
{
    char out_rgb[16] = {};
    const char* scanStart = in_rgb[0] == '#' ? in_rgb.c_str() + 1 : in_rgb.c_str();
    if (strlen(scanStart) == 12)
    {
        guint32 r = CtStrUtil::guint32_from_hex_chars(scanStart, 4);
        guint32 g = CtStrUtil::guint32_from_hex_chars(scanStart+4, 4);
        guint32 b = CtStrUtil::guint32_from_hex_chars(scanStart+8, 4);
        // r+g+b black is 0
        // r+g+b white is 3*65535
        guint32 max_48 = 65535;
        if (r+g+b > 2.2 * max_48)
        {
            r = max_48 - r;
            g = max_48 - g;
            b = max_48 - b;
            sprintf(out_rgb, "#%.4x%.4x%.4x", r, g, b);
            return out_rgb;
        }
    }
    else
    {
        guint32 rgb24Int = get_rgb24int_from_str_any(scanStart);
        guint32 r = (rgb24Int >> 16) & 0xff;
        guint32 g = (rgb24Int >> 8) & 0xff;
        guint32 b = rgb24Int & 0xff;
        // r+g+b black is 0
        // r+g+b white is 3*255
        guint32 max_24 = 255;
        if (r+g+b > 2.2*max_24)
        {
            r = max_24 - r;
            g = max_24 - g;
            b = max_24 - b;
            sprintf(out_rgb, "#%.2x%.2x%.2x", r, g, b);
            return out_rgb;
        }
    }
    return in_rgb;
}

std::string CtRgbUtil::get_rgb24str_from_str_any(const std::string& rgbStrAny)
{
    char rgb24Str[8];
    set_rgb24str_from_str_any(rgbStrAny.c_str(), rgb24Str);
    return rgb24Str;
}


guint32 CtRgbUtil::get_rgb24int_from_str_any(const char* rgbStrAny)
{
    char rgb24Str[8];
    set_rgb24str_from_str_any(rgbStrAny, rgb24Str);
    return get_rgb24int_from_rgb24str(rgb24Str);
}

std::string CtRgbUtil::rgb_to_string_48(const Gdk::RGBA& color)
{
    char rgbStrOut[14];
    snprintf(rgbStrOut, sizeof(rgbStrOut), "#%.4x%.4x%.4x", color.get_red_u(), color.get_green_u(), color.get_blue_u());
    return rgbStrOut;
}

std::string CtRgbUtil::rgb_to_string_24(const Gdk::RGBA& color)
{
    char rgb24StrOut[16];
    set_rgb24str_from_str_any(CtRgbUtil::rgb_to_string_48(color).c_str(), rgb24StrOut);
    return rgb24StrOut;
}

double CtRgbUtil::get_relative_luminance(const Gdk::RGBA& rgba)
{
    auto sRGBtoLin = [](double colorChannel) {
        if (colorChannel <= 0.04045) return colorChannel / 12.92;
        return std::pow((colorChannel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * sRGBtoLin(rgba.get_red()) +
           0.7152 * sRGBtoLin(rgba.get_green()) +
           0.0722 * sRGBtoLin(rgba.get_blue());
}

double CtRgbUtil::get_contrast_ratio(const Gdk::RGBA& c1, const Gdk::RGBA& c2)
{
    double l1 = get_relative_luminance(c1);
    double l2 = get_relative_luminance(c2);
    if (l1 < l2) std::swap(l1, l2);
    return (l1 + 0.05) / (l2 + 0.05);
}

Gdk::RGBA CtRgbUtil::ensure_contrast(const Gdk::RGBA& fg, const Gdk::RGBA& bg, double min_contrast)
{
    if (get_contrast_ratio(fg, bg) >= min_contrast) {
        return fg;
    }

    double r = fg.get_red();
    double g = fg.get_green();
    double b = fg.get_blue();
    double max_c = std::max({r, g, b});
    double min_c = std::min({r, g, b});
    double h = 0.0, s = 0.0, l = (max_c + min_c) / 2.0;

    if (max_c != min_c) {
        double d = max_c - min_c;
        s = l > 0.5 ? d / (2.0 - max_c - min_c) : d / (max_c + min_c);
        if (max_c == r) {
            h = (g - b) / d + (g < b ? 6.0 : 0.0);
        } else if (max_c == g) {
            h = (b - r) / d + 2.0;
        } else {
            h = (r - g) / d + 4.0;
        }
        h /= 6.0;
    }

    double bg_lum = get_relative_luminance(bg);
    bool bg_is_light = (bg_lum > 0.5);

    auto hsl2rgb = [](double h, double s, double l, double a) -> Gdk::RGBA {
        auto hue2rgb = [](double p, double q, double t) {
            if (t < 0.0) t += 1.0;
            if (t > 1.0) t -= 1.0;
            if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
            if (t < 1.0 / 2.0) return q;
            if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
            return p;
        };

        Gdk::RGBA out;
        if (s == 0.0) {
            out.set_rgba(l, l, l, a);
        } else {
            double q = l < 0.5 ? l * (1.0 + s) : l + s - l * s;
            double p = 2.0 * l - q;
            out.set_rgba(hue2rgb(p, q, h + 1.0 / 3.0),
                         hue2rgb(p, q, h),
                         hue2rgb(p, q, h - 1.0 / 3.0),
                         a);
        }
        return out;
    };

    Gdk::RGBA adjusted = fg;
    if (bg_is_light) {
        for (double target_l = std::min(l, 0.45); target_l >= 0.05; target_l -= 0.05) {
            adjusted = hsl2rgb(h, s, target_l, fg.get_alpha());
            if (get_contrast_ratio(adjusted, bg) >= min_contrast) {
                return adjusted;
            }
        }
    } else {
        for (double target_l = std::max(l, 0.55); target_l <= 0.95; target_l += 0.05) {
            adjusted = hsl2rgb(h, s, target_l, fg.get_alpha());
            if (get_contrast_ratio(adjusted, bg) >= min_contrast) {
                return adjusted;
            }
        }
    }

    return adjusted;
}

bool str::startswith(const std::string& str, const std::string& starting)
{
    if (str.length() >= starting.length())
        return (0 == str.compare(0, starting.length(), starting));
    return false;
}

bool str::endswith(const std::string& str, const std::string& ending)
{
    if (str.length() >= ending.length())
        return (0 == str.compare(str.length() - ending.length(), ending.length(), ending));
    return false;
}

int str::indexOf(const Glib::ustring& str, const Glib::ustring& lookup_str)
{
    size_t index = str.find(lookup_str);
    return index != std::string::npos ? static_cast<int>(index) : -1;
}

int str::indexOf(const Glib::ustring& str, const gunichar& uc)
{
    size_t index = str.find(Glib::ustring(1, uc));
    return index != std::string::npos ? static_cast<int>(index) : -1;
}

std::string str::xml_escape(const Glib::ustring& text)
{
    Glib::ustring buffer;
    buffer.reserve(text.size());
    for (auto ch = text.begin(); ch != text.end(); ++ch)
    {
        switch(*ch) {
            case '&':  buffer.append("&amp;");       break;
            case '\"': buffer.append("&quot;");      break;
            case '\'': buffer.append("&#39;");       break;
            case '<':  buffer.append("&lt;");        break;
            case '>':  buffer.append("&gt;");        break;
            default:   buffer.append(1, *ch);        break;
        }
    }
    return buffer.raw();
}

Glib::ustring str::sanitize_bad_symbols(const Glib::ustring& xml_content)
{
    // remove everything forbidden by XML 1.0 specifications
    static Glib::RefPtr<Glib::Regex> re_pattern = Glib::Regex::create("[^\x09\x0A\x0D\x20-\xFF\x85\xA0-\uD7FF\uE000-\uFDCF\uFDE0-\uFFFD\U00010000-\U0010FFFF]");
    return re_pattern->replace(xml_content, 0/*start_position*/, "", static_cast<Glib::RegexMatchFlags>(0u));
}

struct DiacrToAscii {
    DiacrToAscii(const char* replacement_, const char* pattern_)
     : replacement{replacement_}
     , pattern{pattern_}
    {}
    Glib::ustring replacement;
    Glib::ustring pattern;
    Glib::RefPtr<Glib::Regex> pRegExp;
};
static std::list<DiacrToAscii> list_DiacrToAscii{
    {"a", "[àáâãäåāăąạ]"},
    {"A", "[ÀÁÂÃÄÅĀĂĄẠ]"},
    {"b", "[ḅ]"},
    {"B", "[Ḅ]"},
    {"c", "[çćĉċč]"},
    {"C", "[ÇĆĈĊČ]"},
    {"d", "[ďđḍ]"},
    {"D", "[ĎĐḌ]"},
    {"e", "[èéêëēĕėęěẹ]"},
    {"E", "[ÈÉÊËĒĔĖĘĚẸ]"},
    {"g", "[ĝğġģ]"},
    {"G", "[ĜĞĠĢ]"},
    {"h", "[ĥħḥ]"},
    {"H", "[ĤĦḤ]"},
    {"i", "[ìíîïĩīĭįıị]"},
    {"I", "[ÌÍÎÏĨĪĬĮİỊ]"},
    {"j", "[ĵ]"},
    {"J", "[Ĵ]"},
    {"k", "[ķḳ]"},
    {"K", "[ĶḲ]"},
    {"l", "[ĺļľŀłḷ]"},
    {"L", "[ĹĻĽĿŁḶ]"},
    {"m", "[ṃ]"},
    {"M", "[Ṃ]"},
    {"n", "[ñńņňŉṇ]"},
    {"N", "[ÑŃŅŇṆ]"},
    {"o", "[òóôõöøōŏőọ]"},
    {"O", "[ÒÓÔÕÖØŌŎŐỌ]"},
    {"r", "[ŕŗřṛ]"},
    {"R", "[ŔŖŘṚ]"},
    {"s", "[śŝşšṣ]"},
    {"S", "[ŚŜŞŠṢ]"},
    {"t", "[ţťŧṭ]"},
    {"T", "[ŢŤŦṬ]"},
    {"u", "[ùúûüũūŭůűųụ]"},
    {"U", "[ÙÚÛÜŨŪŬŮŰŲỤ]"},
    {"w", "[ŵẉ]"},
    {"W", "[ŴẈ]"},
    {"y", "[ýŷÿỵ]"},
    {"Y", "[ÝŶŸỴ]"},
    {"z", "[źżžẓ]"},
    {"Z", "[ŹŻŽẒ]"},
};
static bool list_DiacrToAscii_initialised{false};

// https://docs.oracle.com/cd/E29584_01/webhelp/mdex_basicDev/src/rbdv_chars_mapping.html
Glib::ustring str::diacritical_to_ascii(const Glib::ustring& in_text)
{
    const Glib::RegexMatchFlags re_flags{static_cast<Glib::RegexMatchFlags>(0u)};
    Glib::ustring tmp_str{in_text};
    if (not list_DiacrToAscii_initialised) {
        list_DiacrToAscii_initialised = true;
        for (DiacrToAscii& curr_DiacrToAscii : list_DiacrToAscii) {
            curr_DiacrToAscii.pRegExp = Glib::Regex::create(curr_DiacrToAscii.pattern);
        }
    }
    for (DiacrToAscii& curr_DiacrToAscii : list_DiacrToAscii) {
        if (curr_DiacrToAscii.pRegExp->match(tmp_str, re_flags)) {
            tmp_str = curr_DiacrToAscii.pRegExp->replace(tmp_str, 0/*start_position*/, curr_DiacrToAscii.replacement, re_flags);
        }
    }
    return tmp_str;
}

Glib::ustring str::re_escape(const Glib::ustring& text)
{
    return Glib::Regex::escape_string(text);
}

Glib::ustring str::time_format(const std::string& format, const time_t& time)
{
    std::tm* localtime = std::localtime(&time);
    if (not localtime) return "";
    char buffer[100];
    size_t len = strftime(buffer, sizeof(buffer), format.c_str(), localtime);
    if (len == 0)
        len = strftime(buffer, sizeof(buffer), CtConst::TIMESTAMP_FORMAT_DEFAULT, localtime);

    if (len == 0) return "";
    if (g_utf8_validate(buffer, len, NULL)) return buffer;

    g_autofree gchar* date = g_locale_to_utf8(buffer, len, NULL, NULL, NULL);
    if (date) return date;

    const std::string codeset = CtStrUtil::get_encoding(buffer, len);
    std::string converted{buffer, len};
    CtStrUtil::convert_if_not_utf8(converted, true/*sanitise*/);
    return converted;
}

int str::symb_pos_to_byte_pos(const Glib::ustring& text, int symb_pos)
{
    gchar* pointer = g_utf8_offset_to_pointer(text.data(), symb_pos);
    return (int)(pointer - text.data());
}

int str::byte_pos_to_symb_pos(const Glib::ustring& text, int byte_pos)
{
    return (int)g_utf8_pointer_to_offset(text.data(), text.data() + byte_pos);
}

Glib::ustring str::swapcase(const Glib::ustring& text)
{
    Glib::ustring ret_text;
    for (size_t index = 0; index < text.size(); ++index)
    {
        // takes every symbol and tries to figure out if it's uppercase or not
        // to change the case
        Glib::ustring test_text(text, index, 1);
        if (test_text == test_text.uppercase())
            test_text = test_text.lowercase();
        else
            test_text = test_text.uppercase();
        ret_text += test_text;
    }
    return ret_text;
}

Glib::ustring str::replace_xml_body(const Glib::ustring& xml_content, const std::string& replacement_text)
{
    const auto xmlregex = "(.*?<cherrytree>.*?<node.*?>).*(</node>.*?</cherrytree>.*?)";
#if GTKMM_MAJOR_VERSION >= 4
    static Glib::RefPtr<Glib::Regex> re_pattern = Glib::Regex::create(xmlregex, Glib::Regex::CompileFlags::DOTALL);
    const Glib::ustring replacement = std::string{"\\1"} + replacement_text + "\\2";
    return re_pattern->replace(xml_content, 0/*start_position*/, replacement, static_cast<Glib::Regex::MatchFlags>(0));
#else
    static Glib::RefPtr<Glib::Regex> re_pattern = Glib::Regex::create(xmlregex, Glib::REGEX_DOTALL);
    return re_pattern->replace(xml_content, 0/*start_position*/, "\\1" + replacement_text + "\\2", static_cast<Glib::RegexMatchFlags>(0u));
#endif
}

Glib::ustring str::repeat(const Glib::ustring& input, int num)
{
    Glib::ustring ret;
    if (num <= 0) return ret;
    ret.reserve(input.size() * num);
    while (num--)
        ret += input;
    return ret;
}





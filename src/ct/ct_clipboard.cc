/*
 * ct_clipboard.cc
 *
 * Copyright 2009-2026
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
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

#include "ct_clipboard.h"
#include "ct_codebox.h"
#include "ct_main_win.h"
#include "ct_image.h"
#include "ct_export2html.h"
#include "ct_export2txt.h"
#include "ct_imports.h"
#include "ct_misc_utils.h"
#include "ct_actions.h"
#include "ct_storage_xml.h"
#include <gio/gio.h> // to get mime type
#include <glibmm/regex.h>
#include "ct_logging.h"
#include "ct_parser.h"

bool CtClipboard::_static_force_plain_text{false};
bool CtClipboard::_static_from_column_edit{false};

CtClipboard::CtClipboard(CtMainWin* pCtMainWin)
 : _pCtMainWin{pCtMainWin}
{
}

/*static*/void CtClipboard::on_cut_clipboard(GtkTextView* pTextView,  gpointer pCtPairCodeboxMainWin)
{
    CtPairCodeboxMainWin& ctPairCodeboxMainWin = *static_cast<CtPairCodeboxMainWin*>(pCtPairCodeboxMainWin);
    auto clipb = CtClipboard{ctPairCodeboxMainWin.second};
    clipb._cut_clipboard(Glib::wrap(pTextView), ctPairCodeboxMainWin.first);
}

/*static*/void CtClipboard::on_copy_clipboard(GtkTextView* pTextView, gpointer pCtPairCodeboxMainWin)
{
    CtPairCodeboxMainWin& ctPairCodeboxMainWin = *static_cast<CtPairCodeboxMainWin*>(pCtPairCodeboxMainWin);
    auto clipb = CtClipboard{ctPairCodeboxMainWin.second};
    clipb._copy_clipboard(Glib::wrap(pTextView), ctPairCodeboxMainWin.first);
}

/*static*/void CtClipboard::on_paste_clipboard(GtkTextView* pTextView, gpointer pCtPairCodeboxMainWin)
{
    CtPairCodeboxMainWin& ctPairCodeboxMainWin = *static_cast<CtPairCodeboxMainWin*>(pCtPairCodeboxMainWin);
    auto clipb = CtClipboard{ctPairCodeboxMainWin.second};
    clipb._paste_clipboard(Glib::wrap(pTextView), ctPairCodeboxMainWin.first);
}

// Cut to Clipboard
void CtClipboard::_cut_clipboard(Gtk::TextView* pTextView, CtCodebox* pCodebox)
{
    auto on_scope_exit = scope_guard([&](void*) { CtClipboard::_static_force_plain_text = false; });
    auto text_buffer = pTextView->get_buffer();
    if (text_buffer->get_has_selection()) {
        Gtk::TextIter iter_sel_start, iter_sel_end;
        text_buffer->get_selection_bounds(iter_sel_start, iter_sel_end);
        const int num_chars = iter_sel_end.get_offset() - iter_sel_start.get_offset();
        const CtTreeIter ctTreeIter = _pCtMainWin->curr_tree_iter();
        const bool isRichText = ctTreeIter.get_node_is_rich_text();
        if ((pCodebox or not isRichText) and num_chars > 30000) {
            spdlog::warn("cut-clipboard not overridden for num_chars {}", num_chars);
        }
        else {
            g_signal_stop_emission_by_name(G_OBJECT(pTextView->gobj()), "cut-clipboard");
            if (isRichText) {
                (void)CtTextIterUtil::extend_selection_if_collapsed_text(iter_sel_end, ctTreeIter, _pCtMainWin);
            }
            _selection_to_clipboard(text_buffer, pTextView, iter_sel_start, iter_sel_end, num_chars, pCodebox);
            if (_pCtMainWin->get_ct_actions()->_is_curr_node_not_read_only_or_error()) {
                text_buffer->erase_selection(true, pTextView->get_editable());
                pTextView->grab_focus();
            }
        }
    }
    else {
        auto pCtTextView = dynamic_cast<CtTextView*>(pTextView);
        if (pCtTextView and CtColEditState::PrEdit == pCtTextView->column_edit_get_state()) {
            g_signal_stop_emission_by_name(G_OBJECT(pTextView->gobj()), "cut-clipboard");
            CtClipboardData* clip_data = new CtClipboardData{};
            clip_data->plain_text = pCtTextView->column_edit_cut();
            clip_data->from_column_edit = true;
            _set_clipboard_data({CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
        }
    }
}

// Copy to Clipboard
void CtClipboard::_copy_clipboard(Gtk::TextView* pTextView, CtCodebox* pCodebox)
{
    auto on_scope_exit = scope_guard([&](void*) { CtClipboard::_static_force_plain_text = false; });
    auto text_buffer = pTextView->get_buffer();
    if (text_buffer->get_has_selection()) {
        Gtk::TextIter iter_sel_start, iter_sel_end;
        text_buffer->get_selection_bounds(iter_sel_start, iter_sel_end);
        const int num_chars = iter_sel_end.get_offset() - iter_sel_start.get_offset();
        const CtTreeIter ctTreeIter = _pCtMainWin->curr_tree_iter();
        const bool isRichText = ctTreeIter.get_node_is_rich_text();
        if ((pCodebox or not isRichText) and num_chars > 30000) {
            spdlog::warn("copy-clipboard not overridden for num_chars {}", num_chars);
        }
        else {
            g_signal_stop_emission_by_name(G_OBJECT(pTextView->gobj()), "copy-clipboard");
            if (isRichText) {
                (void)CtTextIterUtil::extend_selection_if_collapsed_text(iter_sel_end, ctTreeIter, _pCtMainWin);
            }
            _selection_to_clipboard(text_buffer, pTextView, iter_sel_start, iter_sel_end, num_chars, pCodebox);
        }
    }
    else {
        auto pCtTextView = dynamic_cast<CtTextView*>(pTextView);
        if (pCtTextView and CtColEditState::PrEdit == pCtTextView->column_edit_get_state()) {
            g_signal_stop_emission_by_name(G_OBJECT(pTextView->gobj()), "copy-clipboard");
            CtClipboardData* clip_data = new CtClipboardData{};
            clip_data->plain_text = pCtTextView->column_edit_copy();
            clip_data->from_column_edit = true;
            _set_clipboard_data({CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
        }
    }
}

// Paste from Clipboard
void CtClipboard::_paste_clipboard(Gtk::TextView* pTextView, CtCodebox* pCodebox)
{
    auto on_scope_exit = scope_guard([&](void*) { CtClipboard::_static_force_plain_text = false; });
#if GTKMM_MAJOR_VERSION >= 4
    g_signal_stop_emission_by_name(G_OBJECT(pTextView->gobj()), "paste-clipboard");
    if (_pCtMainWin->curr_tree_iter().get_node_read_only())
        return;
    auto display = Gdk::Display::get_default();
    if (not display)
        return;
    auto clipboard = display->get_clipboard();
    if (not clipboard)
        return;
    auto formats = clipboard->get_formats();
    if (not formats)
        return;
    std::vector<Glib::ustring> targets = formats->get_mime_types();
    const bool has_texture = formats->contain_gtype(GDK_TYPE_TEXTURE);
    if (targets.empty() and not has_texture)
        return;

    auto text_buffer = pTextView->get_buffer();
    text_buffer->erase_selection(true, pTextView->get_editable());

    enum class PasteKind { Plain, RichText, Codebox, Table, Html, Image, UriList };
    Glib::ustring chosen_target;
    PasteKind chosen_kind{PasteKind::Plain};
    bool force_plain{false};
    bool found{false};

    auto pick_plain = [&]() -> bool {
        for (const auto& t : CtConst::TARGETS_PLAIN_TEXT) {
            if (vec::exists(targets, t)) {
                chosen_target = t;
                chosen_kind = PasteKind::Plain;
                return true;
            }
        }
        for (const char* t : {"text/plain;charset=utf-8", "text/plain"}) {
            if (vec::exists(targets, Glib::ustring{t})) {
                chosen_target = t;
                chosen_kind = PasteKind::Plain;
                return true;
            }
        }
        return false;
    };

    if (CtClipboard::_static_force_plain_text) {
        force_plain = true;
        found = pick_plain();
    }
    else {
        const bool is_rich_text = not pCodebox and _pCtMainWin->curr_tree_iter().get_node_is_rich_text();
        if (is_rich_text) {
            if (vec::exists(targets, CtConst::TARGET_CTD_RICH_TEXT)) {
                chosen_target = CtConst::TARGET_CTD_RICH_TEXT;
                chosen_kind = PasteKind::RichText;
                found = true;
            }
            else if (vec::exists(targets, CtConst::TARGET_CTD_CODEBOX)) {
                chosen_target = CtConst::TARGET_CTD_CODEBOX;
                chosen_kind = PasteKind::Codebox;
                found = true;
            }
            else if (vec::exists(targets, CtConst::TARGET_CTD_TABLE)) {
                chosen_target = CtConst::TARGET_CTD_TABLE;
                chosen_kind = PasteKind::Table;
                found = true;
            }
            else {
#if defined(_WIN32)
                if (vec::exists(targets, CtConst::TARGET_WIN_HTML)) {
                    chosen_target = CtConst::TARGET_WIN_HTML;
                    chosen_kind = PasteKind::Html;
                    found = true;
                }
#endif
                if (not found) {
                    for (const auto& t : CtConst::TARGETS_HTML) {
                        if (vec::exists(targets, t)) {
                            chosen_target = t;
                            chosen_kind = PasteKind::Html;
                            found = true;
                            break;
                        }
                    }
                }
                if (not found) {
                    for (const auto& t : CtConst::TARGETS_IMAGES) {
                        if (vec::exists(targets, t)) {
                            chosen_target = t;
                            chosen_kind = PasteKind::Image;
                            found = true;
                            break;
                        }
                    }
                }
                if (not found and has_texture) {
                    chosen_kind = PasteKind::Image;
                    found = true;
                }
                if (not found and vec::exists(targets, CtConst::TARGET_URI_LIST)) {
                    chosen_target = CtConst::TARGET_URI_LIST;
                    chosen_kind = PasteKind::UriList;
                    found = true;
                }
                if (not found) {
                    found = pick_plain();
                }
            }
        }
        else {
            found = pick_plain();
            if (not found and vec::exists(targets, CtConst::TARGET_URI_LIST)) {
                chosen_target = CtConst::TARGET_URI_LIST;
                chosen_kind = PasteKind::UriList;
                found = true;
            }
        }
    }
    if (not found)
        return;

    struct Gtk4PasteState {
        CtMainWin* win;
        GtkTextView* pGtkTextView;
        PasteKind kind;
        Glib::ustring target;
        bool force_plain;
    };
    auto* state = new Gtk4PasteState{_pCtMainWin, GTK_TEXT_VIEW(g_object_ref(pTextView->gobj())), chosen_kind, chosen_target, force_plain};

    if (chosen_kind == PasteKind::Image) {
        gdk_clipboard_read_texture_async(clipboard->gobj(), nullptr,
            [](GObject* source, GAsyncResult* res, gpointer user_data) {
                std::unique_ptr<Gtk4PasteState> st(static_cast<Gtk4PasteState*>(user_data));
                GError* error = nullptr;
                GdkTexture* texture = gdk_clipboard_read_texture_finish(GDK_CLIPBOARD(source), res, &error);
                if (error) {
                    spdlog::debug("GTK4 clipboard image read error: {}", error->message);
                    g_error_free(error);
                }
                if (texture) {
                    GdkPixbuf* raw_pixbuf = gdk_pixbuf_get_from_texture(texture);
                    g_object_unref(texture);
                    if (raw_pixbuf) {
                        auto pixbuf = Glib::wrap(raw_pixbuf, false/*take_copy*/);
                        auto* tv = Glib::wrap(st->pGtkTextView, true/*take_copy*/);
                        st->win->get_ct_actions()->image_insert_png(tv->get_buffer()->get_insert()->get_iter(), pixbuf, "", "");
                        tv->scroll_to(tv->get_buffer()->get_insert());
                    }
                }
                g_object_unref(st->pGtkTextView);
            }, state);
        return;
    }

    const char* mimes[2] = { chosen_target.c_str(), nullptr };
    gdk_clipboard_read_async(clipboard->gobj(), mimes, G_PRIORITY_DEFAULT, nullptr,
        [](GObject* source, GAsyncResult* res, gpointer user_data) {
            std::unique_ptr<Gtk4PasteState> st(static_cast<Gtk4PasteState*>(user_data));
            GError* error = nullptr;
            const char* out_mime = nullptr;
            GInputStream* stream = gdk_clipboard_read_finish(GDK_CLIPBOARD(source), res, &out_mime, &error);
            if (error) {
                spdlog::debug("GTK4 clipboard read error: {}", error->message);
                g_error_free(error);
            }
            std::string data;
            if (stream) {
                char buf[8192];
                gssize n = 0;
                while ((n = g_input_stream_read(stream, buf, sizeof(buf), nullptr, nullptr)) > 0) {
                    data.append(buf, static_cast<size_t>(n));
                }
                g_input_stream_close(stream, nullptr, nullptr);
                g_object_unref(stream);
            }
            if (not data.empty()) {
                auto* tv = Glib::wrap(st->pGtkTextView, true/*take_copy*/);
                CtClipboard clip{st->win};
                switch (st->kind) {
                    case PasteKind::Plain: {
                        if (CtStrUtil::convert_if_not_utf8(data, false/*sanitise*/)) {
                            clip.on_received_to_plain_text_gtk4(str::sanitize_bad_symbols(data), tv, st->force_plain);
                        }
                        break;
                    }
                    case PasteKind::RichText: {
                        clip.on_received_to_rich_text_gtk4(data, tv);
                        break;
                    }
                    case PasteKind::Codebox: {
                        clip._xml_to_codebox(data, tv);
                        break;
                    }
                    case PasteKind::Table: {
                        clip.from_xml_string_to_buffer(tv->get_buffer(), data, nullptr);
                        break;
                    }
                    case PasteKind::Html: {
                        std::string source_url;
                        Glib::ustring html_content = data;
                        if (st->target == CtConst::TARGETS_HTML[1] or st->target == CtConst::TARGET_WIN_HTML) {
                            html_content = Win32HtmlFormat().convert_from_ms_clipboard(html_content, &source_url);
                        }
                        html_content = str::sanitize_bad_symbols(html_content);
                        try {
                            CtHtml2Xml parser(st->win->get_ct_config(), source_url, true);
                            parser.feed(html_content);
                            bool pasteHadWidgets{false};
                            clip.from_xml_string_to_buffer(tv->get_buffer(), parser.to_string(), &pasteHadWidgets);
                            tv->scroll_to(tv->get_buffer()->get_insert());
                        }
                        catch (const std::exception& ex) {
                            spdlog::warn("GTK4 html clipboard parse failed: {}", ex.what());
                        }
                        break;
                    }
                    case PasteKind::UriList: {
                        clip.on_received_to_uri_list_gtk4(data, tv, st->force_plain);
                        break;
                    }
                    case PasteKind::Image:
                        break;
                }
            }
            g_object_unref(st->pGtkTextView);
        }, state);
#else
    g_signal_stop_emission_by_name(G_OBJECT(pTextView->gobj()), "paste-clipboard");
    if (_pCtMainWin->curr_tree_iter().get_node_read_only())
        return;
    std::vector<Glib::ustring> targets = Gtk::Clipboard::get()->wait_for_targets();
    if (targets.empty())
        return;
    auto text_buffer = pTextView->get_buffer();
    text_buffer->erase_selection(true, pTextView->get_editable());

    // need to recreate CtClipboard, because 'this' will be destroyed
    auto get_target = [&](const std::vector<Glib::ustring>& targets) -> std::tuple<Glib::ustring, std::function<void(const Gtk::SelectionData&, CtMainWin*, Gtk::TextView*, bool)>, bool>
    {
        auto received_plain_text = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool force) { CtClipboard{win}.on_received_to_plain_text(s, v, force); };
        auto received_rich_text = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool force) { CtClipboard{win}.on_received_to_rich_text(s, v, force); };
        auto received_codebox = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool force) { CtClipboard{win}.on_received_to_codebox(s, v, force); };
        auto received_table = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool/*force*/) { CtClipboard{win}.on_received_to_table(s, v, false/*is_column*/, nullptr); };
        auto received_html = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool force) { CtClipboard{win}.on_received_to_html(s, v, force); };
        auto received_image = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool force) { CtClipboard{win}.on_received_to_image(s, v, force); };
        auto received_uri = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool force) { CtClipboard{win}.on_received_to_uri_list(s, v, force); };
#if defined(_WIN32)
        auto received_cf_hdrop = [](const Gtk::SelectionData& s, CtMainWin* win, Gtk::TextView* v, bool force) { CtClipboard{win}.on_received_to_cf_hdrop(s, v, force); };
#endif // _WIN32
        if (CtClipboard::_static_force_plain_text)
            for (auto& target : CtConst::TARGETS_PLAIN_TEXT)
                if (vec::exists(targets, target))
                    return std::make_tuple(target, received_plain_text, true);
        const bool is_rich_text = not pCodebox and _pCtMainWin->curr_tree_iter().get_node_is_rich_text();
        if (is_rich_text) {
            if (vec::exists(targets, CtConst::TARGET_CTD_RICH_TEXT))
                return std::make_tuple(CtConst::TARGET_CTD_RICH_TEXT, received_rich_text, false);
            if (vec::exists(targets, CtConst::TARGET_CTD_CODEBOX))
                return std::make_tuple(CtConst::TARGET_CTD_CODEBOX, received_codebox, false);
            if (vec::exists(targets, CtConst::TARGET_CTD_TABLE))
                return std::make_tuple(CtConst::TARGET_CTD_TABLE, received_table, false);
#if defined(_WIN32)
            if (vec::exists(targets, CtConst::TARGET_WIN_HTML))
                return std::make_tuple(CtConst::TARGET_WIN_HTML, received_html, false);
#endif // _WIN32
            for (auto& target : CtConst::TARGETS_HTML)
                if (vec::exists(targets, target))
                    return std::make_tuple(target, received_html, false);
        }
#if defined(_WIN32)
        if (vec::exists(targets, CtConst::TARGET_WINDOWS_URI_LIST_CF_HDROP))
            return std::make_tuple(CtConst::TARGET_WINDOWS_URI_LIST_CF_HDROP, received_cf_hdrop, false);
#endif // _WIN32
#ifdef __APPLE__
        if (vec::exists(targets, "NSFilenamesPboardType")) {
            return std::make_tuple("NSFilenamesPboardType", received_uri, false);
        }
#endif // __APPLE__
        if (vec::exists(targets, CtConst::TARGET_URI_LIST)) {
            return std::make_tuple(CtConst::TARGET_URI_LIST, received_uri, false);
        }
        for (auto& target : CtConst::TARGETS_PLAIN_TEXT) {
            if (vec::exists(targets, target)) {
                return std::make_tuple(target, received_plain_text, not is_rich_text/*force_plain_text*/);
            }
        }
        if (is_rich_text) {
            // images at very last because of mac os target of mime type icon
            for (auto& target : CtConst::TARGETS_IMAGES) {
                if (vec::exists(targets, target)) {
                    return std::make_tuple(target, received_image, false);
                }
            }
        }
        return std::make_tuple(Glib::ustring(), received_plain_text, false);
    };

    auto [target, target_fun, force_plain_text] = get_target(targets);
    if (target.empty()) {
        spdlog::warn("targets not handled {}", str::join(targets, ", "));
        return;
    };
    auto receive_fun = sigc::bind(target_fun, _pCtMainWin, pTextView, force_plain_text);
    Gtk::Clipboard::get()->request_contents(target, receive_fun);
#endif
}

void CtClipboard::plain_text_to_clipboard(const char* plain_text)
{
    CtClipboardData* clip_data = new CtClipboardData{};
    clip_data->plain_text = plain_text;
    _set_clipboard_data({CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
}

void CtClipboard::table_row_to_clipboard(CtTableCommon* pTable)
{
    CtClipboardData* clip_data = new CtClipboardData{};
    pTable->to_xml(clip_data->xml_doc.create_root_node("root"), 0, nullptr, std::string{});
    clip_data->html_text = CtExport2Html{_pCtMainWin}.table_export_to_html(pTable);

    _set_clipboard_data({CtConst::TARGET_CTD_TABLE, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1]}, clip_data);
}

void CtClipboard::table_row_paste(CtTableCommon* pTable)
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    std::vector<Glib::ustring> targets = Gtk::Clipboard::get()->wait_for_targets();
    if (vec::exists(targets, CtConst::TARGET_CTD_TABLE)) {
        auto win = _pCtMainWin;
        Gtk::TextView* view = &_pCtMainWin->get_text_view().mm();
        auto received_table = [win, view, pTable](const Gtk::SelectionData& s) {
            CtClipboard{win}.on_received_to_table(s, view, false/*is_column*/, pTable);
        };
        Gtk::Clipboard::get()->request_contents(CtConst::TARGET_CTD_TABLE, received_table);
    }
#else
    (void)pTable; // TODO GTK4 table paste
#endif
}

void CtClipboard::table_column_to_clipboard(CtTableCommon* pTable)
{
    CtClipboardData* clip_data = new CtClipboardData{};
    pTable->to_xml(clip_data->xml_doc.create_root_node("root"), 0, nullptr, std::string{});
    clip_data->html_text = CtExport2Html{_pCtMainWin}.table_export_to_html(pTable);

    _set_clipboard_data({CtConst::TARGET_CTD_TABLE, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1]}, clip_data);
}

void CtClipboard::table_column_paste(CtTableCommon* pTable)
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    std::vector<Glib::ustring> targets = Gtk::Clipboard::get()->wait_for_targets();
    if (vec::exists(targets, CtConst::TARGET_CTD_TABLE)) {
        auto win = _pCtMainWin;
        Gtk::TextView* view = &_pCtMainWin->get_text_view().mm();
        auto received_table = [win, view, pTable](const Gtk::SelectionData& s) {
            CtClipboard{win}.on_received_to_table(s, view, true/*is_column*/, pTable);
        };
        Gtk::Clipboard::get()->request_contents(CtConst::TARGET_CTD_TABLE, received_table);
    }
#else
    (void)pTable; // TODO GTK4 column paste
#endif
}

void CtClipboard::node_link_to_clipboard(CtTreeIter node)
{
    node_links_to_clipboard({node});
}

void CtClipboard::node_links_to_clipboard(const std::vector<CtTreeIter>& nodes)
{
    if (nodes.empty()) return;
    CtClipboardData* clip_data = new CtClipboardData{};
    clip_data->rich_text = R"XML(<?xml version="1.0" encoding="UTF-8"?><root><slot>)XML";
    for (const CtTreeIter& node : nodes) {
        clip_data->rich_text += fmt::format(
            R"XML(<rich_text link="node {}">{}</rich_text>)XML",
            node.get_node_id(), str::xml_escape(node.get_node_name()));
        if (not clip_data->plain_text.empty()) clip_data->plain_text += "\n";
        clip_data->plain_text += fmt::format(
            "{} - {}", node.get_cherrytree_filepath(),
            CtMiscUtil::get_node_hierarchical_name(node, " / ", false/*for_filename*/).c_str());
    }
    clip_data->rich_text += "</slot></root>";

    _set_clipboard_data({CtConst::TARGET_CTD_RICH_TEXT, CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
}

void CtClipboard::anchor_link_to_clipboard(CtTreeIter node, const Glib::ustring& anchor_name)
{
    CtClipboardData* clip_data = new CtClipboardData{};
    std::string tml = R"XML(<?xml version="1.0" encoding="UTF-8"?><root><slot><rich_text link="node {} {}">{}</rich_text></slot></root>)XML";
    clip_data->rich_text = fmt::format(CT_FMT_RUNTIME(tml), node.get_node_id(), str::xml_escape(anchor_name), str::xml_escape(anchor_name));
    clip_data->plain_text = fmt::format("{} - {} - {}", node.get_cherrytree_filepath(), CtMiscUtil::get_node_hierarchical_name(node, " / ", false/*for_filename*/).c_str(), anchor_name.raw());

    _set_clipboard_data({CtConst::TARGET_CTD_RICH_TEXT, CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
}

// Given text_buffer and selection, returns the rich text xml
Glib::ustring CtClipboard::rich_text_get_from_text_buffer_selection(CtTreeIter node_iter,
                                                                    Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                                                    Gtk::TextIter iter_sel_start,
                                                                    Gtk::TextIter iter_sel_end,
                                                                    gchar change_case/*="n"*/,
                                                                    bool exclude_iter_sel_end/*=false*/)
{
    int iter_sel_start_offset = iter_sel_start.get_offset();
    int iter_sel_end_offset = iter_sel_end.get_offset();
    if (exclude_iter_sel_end)
        iter_sel_end_offset -= 1;
    std::list<CtAnchoredWidget*> widget_vector = node_iter.get_anchored_widgets(iter_sel_start_offset, iter_sel_end_offset);

    xmlpp::Document doc;
    auto root = doc.create_root_node("root");
    int start_offset = iter_sel_start_offset;
    for (CtAnchoredWidget* widget : widget_vector) {
        int end_offset = widget->getOffset();
        _rich_text_process_slot(root, start_offset, end_offset, text_buffer, widget, change_case);
        start_offset = end_offset;
    }
    _rich_text_process_slot(root, start_offset, iter_sel_end.get_offset(), text_buffer, nullptr, change_case);
    return doc.write_to_string();
}

// Process a Single Pango Slot
void CtClipboard::_rich_text_process_slot(xmlpp::Element* root,
                                          int start_offset,
                                          int end_offset,
                                          Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                          CtAnchoredWidget* obj_element,
                                          gchar change_case/*='n'*/)
{
    xmlpp::Element* dom_iter = root->add_child("slot");
    CtStorageXmlHelper{_pCtMainWin}.save_buffer_no_widgets_to_xml(dom_iter, text_buffer, start_offset, end_offset, change_case);

    if (obj_element != nullptr)
    {
        xmlpp::Element* elm_dom_iter = root->add_child("slot");
        obj_element->to_xml(elm_dom_iter, 0, nullptr, std::string{});
    }
}

// From XML String to Text Buffer
void CtClipboard::from_xml_string_to_buffer(Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                            const Glib::ustring& xml_string,
                                            bool* const pPasteHadWidgets/*= nullptr*/)
{
    xmlpp::DomParser parser;
    if (not CtXmlHelper::safe_parse_memory(parser, xml_string) or
        parser.get_document()->get_root_node()->get_name() != "root")
    {
        throw std::invalid_argument("rich text from clipboard error");
    }

    auto on_scope_exit = scope_guard([&](void*) {
        _pCtMainWin->get_state_machine().not_undoable_timeslot_set(false);
        _pCtMainWin->get_state_machine().update_state();
    });
    _pCtMainWin->get_state_machine().not_undoable_timeslot_set(true);

    std::list<CtAnchoredWidget*> widgets;
    for (xmlpp::Node* slot_node: parser.get_document()->get_root_node()->get_children()) {
        if (slot_node->get_name() != "slot")
            continue;
        for (xmlpp::Node* child_node : slot_node->get_children()) {
            Gtk::TextIter insert_iter = text_buffer->get_insert()->get_iter();
            CtStorageXmlHelper{_pCtMainWin}.get_text_buffer_one_slot_from_xml(
                text_buffer,
                child_node,
                widgets,
                &insert_iter,
                insert_iter.get_offset(),
                "");
        }
    }
    if (not widgets.empty()) {
        _pCtMainWin->get_tree_store().addAnchoredWidgets(_pCtMainWin->curr_tree_iter(),
                                                         widgets,
                                                         &_pCtMainWin->get_text_view().mm());
        if (pPasteHadWidgets) {
            *pPasteHadWidgets = true;
        }
    }
    else if (pPasteHadWidgets) {
        *pPasteHadWidgets = false;
    }
}

// Write the Selected Content to the Clipboard
void CtClipboard::_selection_to_clipboard(Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                          Gtk::TextView* /*sourceview*/,
                                          Gtk::TextIter iter_sel_start,
                                          Gtk::TextIter iter_sel_end,
                                          int num_chars,
                                          CtCodebox* pCodebox)
{
    CtTreeIter ct_tree_iter = _pCtMainWin->curr_tree_iter();
    const Glib::ustring node_syntax_high = ct_tree_iter.get_node_syntax_highlighting();
    CtImage* pixbuf_target{nullptr};
    if (not pCodebox and
        CtConst::RICH_TEXT_ID == node_syntax_high and
        1 == num_chars)
    {
        std::list<CtAnchoredWidget*> widget_vector = ct_tree_iter.get_anchored_widgets(iter_sel_start.get_offset(), iter_sel_end.get_offset());
        if (widget_vector.size() > 0) {
            if (auto image = dynamic_cast<CtImage*>(widget_vector.front())) {
                pixbuf_target = image;
#ifdef _WIN32
                // image target doesn't work on Win32 with other targets, so have to set it directly
                // then copy/paste into MS Paint will work. Pasting into CT back also will work
                if (image->get_type() == CtAnchWidgType::ImagePng) {
#if GTKMM_MAJOR_VERSION >= 4
                    if (auto display = Gdk::Display::get_default()) {
                        if (auto clipboard = display->get_clipboard()) {
                            clipboard->set_texture(Gdk::Texture::create_for_pixbuf(image->get_pixbuf()));
                            return;
                        }
                    }
#else
                    Gtk::Clipboard::get()->set_image(image->get_pixbuf());
                    return;
#endif
                }
#endif
            }
            else if (auto table = dynamic_cast<CtTableCommon*>(widget_vector.front())) {
                CtClipboardData* clip_data = new CtClipboardData{};
                table->to_xml(clip_data->xml_doc.create_root_node("root"), 0, nullptr, std::string{});
                clip_data->html_text = CtExport2Html{_pCtMainWin}.table_export_to_html(table);
                clip_data->plain_text = CtExport2Txt{_pCtMainWin}.get_table_plain(table);

                _set_clipboard_data({CtConst::TARGET_CTD_TABLE, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1], CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
                return;
            }
            else if (auto codebox = dynamic_cast<CtCodebox*>(widget_vector.front())) {
                CtClipboardData* clip_data = new CtClipboardData{};
                codebox->to_xml(clip_data->xml_doc.create_root_node("root"), 0, nullptr, std::string{});
                clip_data->html_text = CtExport2Html{_pCtMainWin}.codebox_export_to_html(codebox);
                if (1 == num_chars) {
                    clip_data->plain_text = _codebox_to_yaml(codebox);
                }
                else {
                    clip_data->plain_text = CtExport2Txt{_pCtMainWin}.get_codebox_plain(codebox);
                }
                _set_clipboard_data({CtConst::TARGET_CTD_CODEBOX, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1], CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
                return;
            }
        }
    }

    CtClipboardData* clip_data = new CtClipboardData{};
    clip_data->html_text = CtExport2Html{_pCtMainWin}.selection_export_to_html(text_buffer, iter_sel_start, iter_sel_end, !pCodebox ? node_syntax_high : CtConst::PLAIN_TEXT_ID);
    if (not pCodebox and CtConst::RICH_TEXT_ID == node_syntax_high) {
        std::vector<std::string> targets_vector;
        clip_data->plain_text = CtExport2Txt{_pCtMainWin}.selection_export_to_txt(ct_tree_iter, text_buffer, iter_sel_start.get_offset(), iter_sel_end.get_offset(), true);
        clip_data->rich_text = rich_text_get_from_text_buffer_selection(ct_tree_iter, text_buffer, iter_sel_start, iter_sel_end);
        if (not CtClipboard::_static_force_plain_text) {
            targets_vector = {CtConst::TARGET_CTD_PLAIN_TEXT, CtConst::TARGET_CTD_RICH_TEXT, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1]};
            if (pixbuf_target) {
                clip_data->pix_buf = pixbuf_target->get_pixbuf();
                targets_vector.push_back(CtConst::TARGETS_IMAGES[0]);
            }
        }
        else {
            targets_vector = {CtConst::TARGET_CTD_PLAIN_TEXT};
        }
        _set_clipboard_data(targets_vector, clip_data);
    }
    else {
        clip_data->plain_text = text_buffer->get_text(iter_sel_start, iter_sel_end);
        std::vector<std::string> targets_vector;
        if (not CtClipboard::_static_force_plain_text) {
            targets_vector = {CtConst::TARGET_CTD_PLAIN_TEXT, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1]};
        }
        else {
            targets_vector = {CtConst::TARGET_CTD_PLAIN_TEXT};
        }
        _set_clipboard_data(targets_vector, clip_data);
    }
}

void CtClipboard::_set_clipboard_data(const std::vector<std::string>& targets_list, CtClipboardData* clip_data)
{
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    std::vector<Gtk::TargetEntry> target_entries;
    for (const auto& target : targets_list) {
        target_entries.push_back(Gtk::TargetEntry{target});
    }
    CtMainWin* win = _pCtMainWin; // can't use this, because it will be invalid, so make a copy
    auto clip_data_get = [win, clip_data](Gtk::SelectionData& selection_data, guint/*info*/){
        CtClipboard{win}._on_clip_data_get(selection_data, clip_data);
    };
    auto clip_data_clear = [clip_data]() {
        delete clip_data;
    };
    Gtk::Clipboard::get()->set(target_entries, clip_data_get, clip_data_clear);
    #else
    CtClipboard::_static_from_column_edit = clip_data->from_column_edit;
    auto display = Gdk::Display::get_default();
    if (display) {
        auto clipboard = display->get_clipboard();
        if (clipboard) {
            std::vector<GdkContentProvider*> providers;
            auto add_bytes_provider = [&providers](const std::string& mime, const void* ptr, gsize len) {
                if (len == 0 or not ptr) return;
                GBytes* bytes = g_bytes_new(ptr, len);
                providers.push_back(gdk_content_provider_new_for_bytes(mime.c_str(), bytes));
                g_bytes_unref(bytes);
            };
            for (const auto& target : targets_list) {
                if (CtConst::TARGET_CTD_PLAIN_TEXT == target) {
                    add_bytes_provider(target, clip_data->plain_text.c_str(), clip_data->plain_text.bytes());
                    add_bytes_provider("text/plain;charset=utf-8", clip_data->plain_text.c_str(), clip_data->plain_text.bytes());
                    add_bytes_provider("text/plain", clip_data->plain_text.c_str(), clip_data->plain_text.bytes());
                }
                else if (CtConst::TARGET_CTD_RICH_TEXT == target) {
                    add_bytes_provider(target, clip_data->rich_text.c_str(), clip_data->rich_text.bytes());
                }
                else if (vec::exists(CtConst::TARGETS_HTML, target)) {
#ifndef _WIN32
                    add_bytes_provider(target, clip_data->html_text.c_str(), clip_data->html_text.bytes());
#else
                    if (CtConst::TARGETS_HTML[0] == target) {
                        glong utf16text_len{0};
                        g_autofree gunichar2* utf16text = g_utf8_to_utf16(clip_data->html_text.c_str(), (glong)clip_data->html_text.bytes(), nullptr, &utf16text_len, nullptr);
                        if (utf16text and utf16text_len > 0) {
                            add_bytes_provider(target, utf16text, static_cast<gsize>(utf16text_len) * sizeof(gunichar2));
                        }
                    }
                    else {
                        std::string html = Win32HtmlFormat{}.encode(clip_data->html_text);
                        add_bytes_provider(target, html.c_str(), html.size());
                    }
#endif
                }
                else if (CtConst::TARGET_CTD_CODEBOX == target or CtConst::TARGET_CTD_TABLE == target) {
                    Glib::ustring xml = clip_data->xml_doc.write_to_string();
                    add_bytes_provider(target, xml.c_str(), xml.bytes());
                }
                else if (CtConst::TARGETS_IMAGES[0] == target and clip_data->pix_buf) {
                    gchar* png_buf = nullptr;
                    gsize png_len = 0;
                    if (gdk_pixbuf_save_to_buffer(clip_data->pix_buf->gobj(), &png_buf, &png_len, "png", nullptr, nullptr) and png_buf and png_len > 0) {
                        add_bytes_provider(target, png_buf, png_len);
                        g_free(png_buf);
                    }
                    if (GdkTexture* texture = gdk_texture_new_for_pixbuf(clip_data->pix_buf->gobj())) {
                        providers.push_back(gdk_content_provider_new_typed(GDK_TYPE_TEXTURE, texture));
                        g_object_unref(texture);
                    }
                }
            }
            if (not providers.empty()) {
                GdkContentProvider* union_provider = gdk_content_provider_new_union(providers.data(), providers.size());
                gdk_clipboard_set_content(clipboard->gobj(), union_provider);
                g_object_unref(union_provider);
            }
            else if (not clip_data->plain_text.empty()) {
                clipboard->set_text(clip_data->plain_text);
            }
        }
    }
    delete clip_data;
    #endif
}

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::_on_clip_data_get(Gtk::SelectionData& selection_data, CtClipboardData* clip_data)
{
    CtClipboard::_static_from_column_edit = clip_data->from_column_edit;
    const Glib::ustring target = selection_data.get_target();
    if (CtConst::TARGET_CTD_PLAIN_TEXT == target) {
        selection_data.set(target, 8, (const guint8*)clip_data->plain_text.c_str(), (int)clip_data->plain_text.bytes());
    }
    else if (CtConst::TARGET_CTD_RICH_TEXT == target) {
        selection_data.set("UTF8_STRING", 8, (const guint8*)clip_data->rich_text.c_str(), (int)clip_data->rich_text.bytes());
    }
    else if (vec::exists(CtConst::TARGETS_HTML, target)) {
#ifndef _WIN32
        selection_data.set(target, 8, (const guint8*)clip_data->html_text.c_str(), (int)clip_data->html_text.bytes());
#else
        if (CtConst::TARGETS_HTML[0] == target) {
            glong utf16text_len{0};
            g_autofree gunichar2* utf16text = g_utf8_to_utf16(clip_data->html_text.c_str(), (glong)clip_data->html_text.bytes(), nullptr, &utf16text_len, nullptr);
            if (utf16text and utf16text_len > 0) {
                selection_data.set(target, 8, (guint8*)utf16text, (int)utf16text_len);
            }
        }
        else {
            std::string html = Win32HtmlFormat{}.encode(clip_data->html_text);
            selection_data.set(target, 8, (const guint8*)html.c_str(), (int)html.size());
        }
#endif // _WIN32
    }
    else if (CtConst::TARGET_CTD_CODEBOX == target) {
        Glib::ustring xml = clip_data->xml_doc.write_to_string();
        selection_data.set("UTF8_STRING", 8, (const guint8*)xml.c_str(), (int)xml.bytes());
    }
    else if (CtConst::TARGET_CTD_TABLE == target) {
        Glib::ustring xml = clip_data->xml_doc.write_to_string();
        selection_data.set("UTF8_STRING", 8, (const guint8*)xml.c_str(), (int)xml.bytes());
    }
    else if (CtConst::TARGETS_IMAGES[0] == target) {
        selection_data.set_pixbuf(clip_data->pix_buf);
    }
}
#endif

// From Clipboard to Plain Text
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_plain_text(const Gtk::SelectionData& selection_data, Gtk::TextView* pTextView, bool force_plain_text)
{
    std::string plain_text = selection_data.get_text(); // returns UTF-8 string if text type recognised and could be converted to UTF-8; empty otherwise
    if (plain_text.empty()) {
        plain_text = selection_data.get_data_as_string();
        if (not CtStrUtil::convert_if_not_utf8(plain_text, false/*sanitise*/)) {
            CtDialogs::error_dialog(_("Failed to decode clipboard text."), *_pCtMainWin);
            return;
        }
    }
    plain_text = str::sanitize_bad_symbols(plain_text);
    if (plain_text.empty()) {
        // Some clipboard providers advertise text targets for image content but return empty text.
        // In rich text mode, retry via image targets before failing.
        const bool can_try_image = not force_plain_text and
                                   CtConst::RICH_TEXT_ID == _pCtMainWin->curr_tree_iter().get_node_syntax_highlighting();
        if (can_try_image) {
            std::vector<Glib::ustring> targets = Gtk::Clipboard::get()->wait_for_targets();
            spdlog::debug("empty plain-text clipboard payload, available targets: {}", str::join(targets, ", "));
            for (auto& target : CtConst::TARGETS_IMAGES) {
                if (vec::exists(targets, target)) {
                    spdlog::debug("retrying clipboard paste as image via target '{}'", target.raw());
                    auto win = _pCtMainWin;
                    Gtk::Clipboard::get()->request_contents(target,
                        [win, pTextView](const Gtk::SelectionData& s) {
                            CtClipboard{win}.on_received_to_image(s, pTextView, false);
                        });
                    return;
                }
            }
            spdlog::debug("no known image target found during plain-text fallback");
        }
        spdlog::error("? no clipboard plain text");
        return;
    }

    if (CtClipboard::_static_from_column_edit) {
        auto pCtTextView = dynamic_cast<CtTextView*>(pTextView);
        if (pCtTextView) {
            pCtTextView->column_edit_paste(plain_text);
            return;
        }
    }
    const bool is_rich_text = not force_plain_text and CtConst::RICH_TEXT_ID == _pCtMainWin->curr_tree_iter().get_node_syntax_highlighting();
    if (is_rich_text) {
        if (str::startswith(plain_text, "- codebox:")) {
            _yaml_to_codebox(plain_text, pTextView);
            return;
        }
    }
    auto curr_buffer = pTextView->get_buffer();
    Gtk::TextIter iter_insert = curr_buffer->get_insert()->get_iter();
    const int start_offset = iter_insert.get_offset();
    curr_buffer->insert(iter_insert, plain_text);
    if (is_rich_text) {
        auto web_links_offsets = CtImports::get_web_links_offsets_from_plain_text(plain_text);
        if (web_links_offsets.size()) {
            for (auto& offset : web_links_offsets) {
                Gtk::TextIter iter_sel_start = curr_buffer->get_iter_at_offset(start_offset + offset.first);
                Gtk::TextIter iter_sel_end = curr_buffer->get_iter_at_offset(start_offset + offset.second);
                Glib::ustring link_url = iter_sel_start.get_text(iter_sel_end);
                if (not str::startswith_url(link_url.c_str())) {
                    link_url = "http://" + link_url;
                }
                Glib::ustring property_value = "webs " + link_url;
                curr_buffer->apply_tag_by_name(_pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_LINK, property_value),
                                               iter_sel_start, iter_sel_end);
            }
        }
        else {
            // check for file or folder path
            if (plain_text.find(CtConst::CHAR_NEWLINE) == Glib::ustring::npos) {
                Glib::ustring property_value;
                if (Glib::file_test(plain_text, Glib::FILE_TEST_IS_DIR)) {
                    property_value = "fold " + Glib::Base64::encode(plain_text);
                }
                else if (Glib::file_test(plain_text, Glib::FILE_TEST_IS_REGULAR)) {
                    property_value = "file " + Glib::Base64::encode(plain_text);
                }
                if (not property_value.empty()) {
                    Gtk::TextIter iter_sel_end = curr_buffer->get_insert()->get_iter();
                    Gtk::TextIter iter_sel_start = curr_buffer->get_iter_at_offset(start_offset);
                    curr_buffer->apply_tag_by_name(_pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_LINK, property_value),
                                                   iter_sel_start, iter_sel_end);
                }
            }
        }
    }
    pTextView->scroll_to(curr_buffer->get_insert());
}
#endif

#if GTKMM_MAJOR_VERSION >= 4 || defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_plain_text_gtk4(const Glib::ustring& text, Gtk::TextView* pTextView, bool force_plain_text)
{
    if (!pTextView) return;
    auto buffer = pTextView->get_buffer();
    if (!buffer) return;
    if (force_plain_text) {
        buffer->insert_at_cursor(text);
        return;
    }
    // Plain text path identical currently
    buffer->insert_at_cursor(text);
}

void CtClipboard::on_received_to_rich_text_gtk4(const Glib::ustring& rich_text_xml, Gtk::TextView* pTextView)
{
    if (!pTextView) return;
    auto buffer = pTextView->get_buffer();
    if (!buffer) return;
    from_xml_string_to_buffer(buffer, rich_text_xml, nullptr);
}

void CtClipboard::on_received_to_uri_list_gtk4(const Glib::ustring& uri_list, Gtk::TextView* pTextView, const bool forcePlain, const bool /*fromDragNDrop*/)
{
    if (!pTextView) return;
    std::vector<std::string> uris;
    std::istringstream iss(uri_list);
    std::string line;
    while (std::getline(iss, line)) {
        str::trim(line);
        if (!line.empty()) uris.push_back(line);
    }
    if (uris.empty()) return;
    for (const auto& u : uris) {
        // Reuse existing logic: insert as link or plain text
        if (forcePlain) {
            pTextView->get_buffer()->insert_at_cursor(u + "\n");
        } else {
            // Basic insertion; richer handling can be added later
            pTextView->get_buffer()->insert_at_cursor(u + "\n");
        }
    }
}
#endif

// From Clipboard to Rich Text
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_rich_text(const Gtk::SelectionData& selection_data, Gtk::TextView* pTextView, bool)
{
#ifdef __APPLE__
    Glib::ustring rich_text = selection_data.get_data_as_string();
#else
    Glib::ustring rich_text = selection_data.get_text();
#endif
    if (rich_text.empty())
    {
        spdlog::error("? no clipboard rich text");
        return;
    }
    bool pasteHadWidgets{false};
    from_xml_string_to_buffer(pTextView->get_buffer(), rich_text, &pasteHadWidgets);
    pTextView->scroll_to(pTextView->get_buffer()->get_insert());
}
#endif

// From Clipboard to CodeBox
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_codebox(const Gtk::SelectionData& selection_data, Gtk::TextView* pTextView, bool)
{
#ifdef __APPLE__
    Glib::ustring xml_text = selection_data.get_data_as_string();
#else
    Glib::ustring xml_text = selection_data.get_text();
#endif
    if (xml_text.empty())
    {
        spdlog::error("? no clipboard xml text");
        return;
    }

    _xml_to_codebox(xml_text, pTextView);
}
#endif

// From Clipboard to Table
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_table(const Gtk::SelectionData& selection_data,
                                       Gtk::TextView* pTextView,
                                       const bool is_column,
                                       CtTableCommon* parentTable)
{
#ifdef __APPLE__
    Glib::ustring xml_text = selection_data.get_data_as_string();
#else
    Glib::ustring xml_text = selection_data.get_text();
#endif
    if (xml_text.empty()) {
        spdlog::error("? no clipboard xml text");
        return;
    }

    xmlpp::DomParser parser;
    if (not CtXmlHelper::safe_parse_memory(parser, xml_text) or
        parser.get_document()->get_root_node()->get_name() != "root" or
        not parser.get_document()->get_root_node()->get_first_child("table"))
    {
        spdlog::error("table from clipboard error");
        return;
    }

    if (parentTable) {
        CtTableMatrix tableFromClipboardMatrix;
        CtTableColWidths tableColWidths;
        bool is_light{parentTable->get_is_light()};
        if (not CtStorageXmlHelper{_pCtMainWin}.populate_table_matrix(
                tableFromClipboardMatrix,
                static_cast<xmlpp::Element*>(parser.get_document()->get_root_node()->get_first_child("table")),
                tableColWidths,
                is_light))
        {
            spdlog::error("table from clipboard error");
            return;
        }

        auto f_cellToString = [is_light](void* cell){
            if (is_light) {
                return *static_cast<Glib::ustring*>(cell);
            }
            return static_cast<CtTextCell*>(cell)->get_text_content();
        };

        if (is_column) {
            // column paste
            const size_t insert_after = parentTable->current_column();
            std::vector<Glib::ustring> new_column;
            const size_t num_rows = tableFromClipboardMatrix.size();
            for (size_t row = 0u; row < num_rows; ++row) {
                new_column.push_back(f_cellToString(tableFromClipboardMatrix[row][0]));
            }
            parentTable->column_add(insert_after, &new_column);
        }
        else {
            // row paste
            const size_t insert_after = parentTable->current_row();
            for (size_t row = 1u/*skip header*/; row < tableFromClipboardMatrix.size(); ++row) {
                std::vector<Glib::ustring> new_row;
                std::transform(tableFromClipboardMatrix[row].begin(),
                               tableFromClipboardMatrix[row].end(),
                               std::back_inserter(new_row),
                               f_cellToString);
                parentTable->row_add(insert_after + (row - 1u), &new_row);
            }
        }
        for (auto& row : tableFromClipboardMatrix) {
            for (void* cell : row) {
                if (is_light) delete static_cast<Glib::ustring*>(cell);
                else delete static_cast<CtTextCell*>(cell);
            }
        }
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
    }
    else {
        std::list<CtAnchoredWidget*> widgets;
        Gtk::TextIter insert_iter = pTextView->get_buffer()->get_insert()->get_iter();
        CtStorageXmlHelper{_pCtMainWin}.get_text_buffer_one_slot_from_xml(
            pTextView->get_buffer(),
            parser.get_document()->get_root_node()->get_first_child("table"),
            widgets,
            &insert_iter,
            insert_iter.get_offset(),
            "");
        if (not widgets.empty()) {
            _pCtMainWin->get_tree_store().addAnchoredWidgets(_pCtMainWin->curr_tree_iter(),
                                                             widgets,
                                                             &_pCtMainWin->get_text_view().mm());
            _pCtMainWin->get_state_machine().update_state();
        }

        pTextView->scroll_to(pTextView->get_buffer()->get_insert());
    }
}
#endif

// From Clipboard to HTML Text
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_html(const Gtk::SelectionData& selection_data, Gtk::TextView* pTextView, bool)
{
    std::string html_content = selection_data.get_text(); // returns UTF-8 string if text type recognised and could be converted to UTF-8; empty otherwise
    if (html_content.empty()) {
        html_content = selection_data.get_data_as_string();
#ifndef _WIN32
        if (not CtStrUtil::convert_if_not_utf8(html_content, false/*sanitise*/)) {
            CtDialogs::error_dialog(_("Failed to decode clipboard HTML."), *_pCtMainWin);
            return;
        }
#endif
    }

    std::string source_url;
    if (not html_content.empty()) {
#ifdef _WIN32
        html_content = Win32HtmlFormat().convert_from_ms_clipboard(html_content, &source_url);
#endif
    }

    if (html_content.empty()) {
        std::vector<Glib::ustring> targets = Gtk::Clipboard::get()->wait_for_targets();
        spdlog::debug("empty HTML clipboard payload for target '{}', available targets: {}",
                      selection_data.get_target(),
                      str::join(targets, ", "));
        for (auto& target : CtConst::TARGETS_PLAIN_TEXT) {
            if (vec::exists(targets, target)) {
                spdlog::debug("falling back from empty HTML clipboard payload to target '{}'", target.raw());
                auto win = _pCtMainWin;
                Gtk::Clipboard::get()->request_contents(target,
                    [win, pTextView](const Gtk::SelectionData& s) {
                        CtClipboard{win}.on_received_to_plain_text(s, pTextView, true/*force_plain_text*/);
                    });
                return;
            }
        }
        spdlog::warn("HTML clipboard payload is empty and no plain-text target is available");
        return;
    }

    html_content = str::sanitize_bad_symbols(html_content);

    try {
        CtHtml2Xml parser(_pCtMainWin->get_ct_config(), source_url, true);
        parser.feed(html_content);
        bool pasteHadWidgets{false};
        from_xml_string_to_buffer(pTextView->get_buffer(), parser.to_string(), &pasteHadWidgets);
        pTextView->scroll_to(pTextView->get_buffer()->get_insert());
    }
    catch (const std::exception& ex) {
        spdlog::warn("html clipboard parse failed for target '{}': {}", selection_data.get_target(), ex.what());
        // Fallback to plain text if rich HTML conversion fails.
        auto win = _pCtMainWin;
        Gtk::Clipboard::get()->request_contents(CtConst::TARGET_CTD_PLAIN_TEXT,
            [win, pTextView](const Gtk::SelectionData& s) {
                CtClipboard{win}.on_received_to_plain_text(s, pTextView, true/*force_plain_text*/);
            });
    }
}
#endif

// From Clipboard to Image
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_image(const Gtk::SelectionData& selection_data, Gtk::TextView* pTextView, bool)
{
    Glib::RefPtr<const Gdk::Pixbuf> rPixbuf = selection_data.get_pixbuf();
    if (not rPixbuf and selection_data.get_length() > 0) {
        try {
            auto pixbuf_loader = Gdk::PixbufLoader::create();
            pixbuf_loader->write(selection_data.get_data(), selection_data.get_length());
            pixbuf_loader->close();
            rPixbuf = pixbuf_loader->get_pixbuf();
        }
        catch (const Glib::Error& ex) {
            spdlog::debug("image decode fallback failed for target '{}': {}", selection_data.get_target(), ex.what().raw());
        }
    }
    if (not rPixbuf) {
        // On macOS, some image selections expose empty payload for a specific target
        // but still allow image retrieval from the clipboard object.
        spdlog::debug("image target '{}' yielded no pixbuf, trying wait_for_image()", selection_data.get_target());
        rPixbuf = Gtk::Clipboard::get()->wait_for_image();
    }
    if (rPixbuf) {
        Glib::ustring link = "";
        _pCtMainWin->get_ct_actions()->image_insert_png(pTextView->get_buffer()->get_insert()->get_iter(), rPixbuf->copy(), link, "");
        pTextView->scroll_to(pTextView->get_buffer()->get_insert());
    }
    else {
        std::vector<Glib::ustring> targets = Gtk::Clipboard::get()->wait_for_targets();
        spdlog::debug("invalid image in clipboard target='{}' length={} available targets: {}",
                      selection_data.get_target(),
                      selection_data.get_length(),
                      str::join(targets, ", "));
    }
}
#endif

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_cf_hdrop(const Gtk::SelectionData& selection_data,
                                          Gtk::TextView* pTextView,
                                          const bool/*forcePlain*/,
                                          const bool/*fromDragNDrop = false*/)
{
    if (selection_data.get_length() <= 0) {
        spdlog::warn("Clipboard provided no data for CF_HDROP.");
        return;
    }
    // Get the raw binary data from the clipboard
    const guint8* data = selection_data.get_data();
    int len = selection_data.get_length();

    // The DROPFILES struct header is 20 bytes.
    // We only need the first member: a 4-byte offset to the file list.
    if (len < 20) {
        spdlog::warn("Invalid CF_HDROP data received (too short).");
        return;
    }
    // Read the offset to where the file list begins.
    // This assumes a little-endian system like Windows.
    guint32 file_list_offset = *reinterpret_cast<const guint32*>(data);

    // The file list is a sequence of null-terminated UTF-16 strings.
    // The entire list is terminated by an extra null character.
    const wchar_t* current_path_ptr = reinterpret_cast<const wchar_t*>(data + file_list_offset);

    std::vector<Glib::ustring> file_paths;
    // Loop until we hit the double-null terminator at the end of the list.
    while (*current_path_ptr != L'\0') {
        // Create a standard wide string from the current pointer.
        std::wstring wpath(current_path_ptr);

        try {
            // Convert the UTF-16 wstring to a UTF-8 Glib::ustring.
            Glib::ustring utf8_path = Glib::convert(
                std::string(reinterpret_cast<const char*>(wpath.c_str()), wpath.length() * sizeof(wchar_t)),
                "UTF-8", "UTF-16LE"
            );
            file_paths.push_back(utf8_path);
        }
        catch(const Glib::Error& ex) {
            spdlog::error("Failed to convert path from UTF-16: {}", ex.what().raw());
        }

        // Move the pointer to the start of the next path.
        current_path_ptr += wpath.length() + 1;
    }

    std::string syntax_highlighting;
    if (auto pCtTextView = dynamic_cast<CtTextView*>(pTextView)) {
        syntax_highlighting = pCtTextView->get_syntax_highlighting();
    }
    else {
        syntax_highlighting = _pCtMainWin->curr_tree_iter().get_node_syntax_highlighting();
    }
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = pTextView->get_buffer();
    if (syntax_highlighting != CtConst::RICH_TEXT_ID) {
        for (const Glib::ustring& path : file_paths) {
            pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), path + CtConst::CHAR_NEWLINE);
        }
    }
    else {
        _uri_or_filepath_list_into_rich_text(file_paths, pTextView);
    }
    pTextView->scroll_to(pTextBuffer->get_insert());
}
#endif

void CtClipboard::_uri_or_filepath_list_into_rich_text(const std::vector<Glib::ustring>& uri_or_file_paths,
                                                       Gtk::TextView* pTextView)
{
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = pTextView->get_buffer();
    bool subsequent_insert{false};
    for (const Glib::ustring& element : uri_or_file_paths) {
        if (element.empty()) continue;
        Glib::ustring property_value;
        if (str::startswith_any(element, CtConst::WEB_LINK_STARTERS)) {
            property_value = "webs " + element;
        }
        //else if (str::startswith(element, "file://")) {
        else {
            //std::string file_path = element.substr(7);
            //file_path = str::replace(file_path, "%20", CtConst::CHAR_SPACE);
            std::string file_path;
            try {
                file_path = Glib::filename_from_uri(element);
            }
            catch (const Glib::Error& ex) {
                //spdlog::warn("Error converting URI: {}", ex.what().raw());
                file_path = element;
            }
            if (fs::is_file_image(file_path)) {
                try {
                    auto pixbuf = Gdk::Pixbuf::create_from_file(file_path);
                    _pCtMainWin->get_ct_actions()->image_insert_png(pTextBuffer->get_insert()->get_iter(), pixbuf, "", "");
                    for (int i = 0; i < 3; ++i) {
                        pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), CtConst::CHAR_SPACE);
                    }
                    continue;
                }
                catch (...) {}
            }
            if (Glib::file_test(file_path, Glib::FILE_TEST_IS_DIR)) {
                property_value = "fold " + Glib::Base64::encode(file_path);
            }
            else if (Glib::file_test(file_path, Glib::FILE_TEST_IS_REGULAR)) {
                if (subsequent_insert) {
                    pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), CtConst::CHAR_NEWLINE);
                }
                _pCtMainWin->get_ct_actions()->embfile_insert_path(file_path);
            }
            else {
                spdlog::debug("'{}' not dir or file", file_path);
            }
        }
#if 0
        else {
            if (Glib::file_test(element, Glib::FILE_TEST_IS_DIR)) {
                property_value = "fold " + Glib::Base64::encode(element);
            }
            else if (Glib::file_test(element, Glib::FILE_TEST_IS_REGULAR)) {
                if (subsequent_insert) {
                    pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), CtConst::CHAR_NEWLINE);
                }
                _pCtMainWin->get_ct_actions()->embfile_insert_path(element);
            }
            else {
                spdlog::debug("'{}' not dir or file", element.raw());
            }
        }
#endif
        if (not property_value.empty()) {
            if (subsequent_insert) {
                pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), CtConst::CHAR_NEWLINE);
            }
            const int start_offset = pTextBuffer->get_insert()->get_iter().get_offset();
            pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), element);
            Gtk::TextIter iter_sel_start = pTextBuffer->get_iter_at_offset(start_offset);
            Gtk::TextIter iter_sel_end = pTextBuffer->get_iter_at_offset(start_offset + (int)element.length());
            pTextBuffer->apply_tag_by_name(_pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_LINK, property_value),
                                           iter_sel_start, iter_sel_end);
        }
        subsequent_insert = true;
    }
}

// From Clipboard to URI list
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::on_received_to_uri_list(const Gtk::SelectionData& selection_data,
                                          Gtk::TextView* pTextView,
                                          const bool/*forcePlain*/,
                                          const bool/*fromDragNDrop = false*/)
{
    std::string uri_content = selection_data.get_text(); // returns UTF-8 string if text type recognised and could be converted to UTF-8; empty otherwise
    //spdlog::debug("1: '{}'", uri_content);
    if (uri_content.empty()) {
        uri_content = selection_data.get_data_as_string();
        //spdlog::debug("2: '{}'", uri_content);
        if (not CtStrUtil::convert_if_not_utf8(uri_content, false/*sanitise*/)) {
            CtDialogs::error_dialog(_("Failed to decode clipboard links."), *_pCtMainWin);
            return;
        }
    }
    uri_content = str::sanitize_bad_symbols(uri_content);

    std::string syntax_highlighting;
    if (auto pCtTextView = dynamic_cast<CtTextView*>(pTextView)) {
        syntax_highlighting = pCtTextView->get_syntax_highlighting();
    }
    else {
        syntax_highlighting = _pCtMainWin->curr_tree_iter().get_node_syntax_highlighting();
    }
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = pTextView->get_buffer();
    if (syntax_highlighting != CtConst::RICH_TEXT_ID) {
        pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), uri_content);
    }
    else {
        std::vector<Glib::ustring> uri_list = selection_data.get_uris();
        //spdlog::debug("3: {}", uri_list.size());
        if (uri_list.empty() and not uri_content.empty()) {
#ifdef __APPLE__
            std::string::size_type startOffset{0};
            const std::string tagStart{"<string>"};
            const std::string tagEnd{"</string>"};
            do {
                startOffset = uri_content.find(tagStart, startOffset);
                if (std::string::npos == startOffset) {
                    break;
                }
                startOffset += tagStart.size();
                std::string::size_type endOffset = uri_content.find(tagEnd, startOffset);
                if (std::string::npos == endOffset) {
                    break;
                }
                uri_list.push_back(uri_content.substr(startOffset, endOffset-startOffset));
                startOffset = endOffset + tagEnd.size();
            } while (true);
#else // !__APPLE__
            for (const auto& uri : str::split(uri_content, "\r\n")) {
                if (not uri.empty()) {
                    uri_list.push_back(uri);
                }
            }
#endif // !__APPLE__
        }
        _uri_or_filepath_list_into_rich_text(uri_list, pTextView);
    }
    pTextView->scroll_to(pTextBuffer->get_insert());
}
#endif

Glib::ustring CtClipboard::_codebox_to_yaml(CtCodebox *codebox)
{
    // indent every line by 6 spaces to use them in yaml block
    Glib::ustring indent = "      ";
    Glib::ustring source = codebox->get_text_content();
    source = indent + source;
    source = str::replace(source, "\n", "\n" + indent);

    Glib::ustring yaml_text;
    yaml_text.append("- codebox:\n");
    yaml_text.append("    syntax: " + codebox->get_syntax_highlighting() + "\n");
    yaml_text.append("    width: " + std::to_string(codebox->get_frame_width()) + "\n");
    yaml_text.append("    height: " + std::to_string(codebox->get_frame_height()) + "\n");
    yaml_text.append("    width_in_pixels: " + std::string(codebox->get_frame_width() ? "true" : "false") + "\n");
    yaml_text.append("    highlight_brackets: " + std::string(codebox->get_highlight_brackets() ? "true" : "false") + "\n");
    yaml_text.append("    source: |-\n");
    yaml_text.append(source);
    yaml_text.append("\n");

    return yaml_text;
}

void CtClipboard::_yaml_to_codebox(const Glib::ustring& yaml_text, Gtk::TextView* pTextView)
{
    // don't want to duplicate code, so convert yaml to xml
    // it has overhead, but text volume is small, so it's ok
    try
    {
        xmlpp::Document xml_doc;
        xmlpp::Element* p_node_parent = xml_doc.create_root_node("root");
        xmlpp::Element* p_codebox_node = p_node_parent->add_child("codebox");
        p_codebox_node->set_attribute("char_offset", "0");
        p_codebox_node->set_attribute(CtConst::TAG_JUSTIFICATION, CtConst::TAG_PROP_VAL_LEFT);
        p_codebox_node->set_attribute("show_line_numbers", std::to_string(false));

        auto get_value = [](const std::string& pair) -> std::string {
            return str::trim(str::split(pair, ":")[1]);
        };

        enum class ParseState {OUT_BLOCK, IN_BLOCK};
        ParseState state = ParseState::OUT_BLOCK;
        std::string block_indent = "      ";
        std::vector<Glib::ustring> block_lines;
        std::vector<Glib::ustring> lines = str::split(yaml_text, "\n");
        for (const auto& curr_line : lines) {
            if (state == ParseState::OUT_BLOCK) {
                Glib::ustring trim_line = str::trim(curr_line);
                if (trim_line == "source: |-") {
                    state = ParseState::IN_BLOCK;
                }
                else if (str::startswith(trim_line, "syntax:"))             p_codebox_node->set_attribute("syntax_highlighting", get_value(trim_line));
                else if (str::startswith(trim_line, "width:"))              p_codebox_node->set_attribute("frame_width", get_value(trim_line));
                else if (str::startswith(trim_line, "height:"))             p_codebox_node->set_attribute("frame_height", get_value(trim_line));
                else if (str::startswith(trim_line, "width_in_pixels:"))    p_codebox_node->set_attribute("width_in_pixels", get_value(trim_line));
                else if (str::startswith(trim_line, "highlight_brackets:")) p_codebox_node->set_attribute("highlight_brackets", get_value(trim_line));
            }
            else {
                if (!str::startswith(curr_line, block_indent)) {
                    state = ParseState::OUT_BLOCK;
                }
                else {
                    block_lines.push_back(curr_line.substr(6)); // don't add \n at the end of the block
                }
            }
        }
        p_codebox_node->add_child_text(str::join(block_lines, "\n"));
        _xml_to_codebox(xml_doc.write_to_string(), pTextView);
    }
    catch (std::exception& e) {
        spdlog::error("_yaml_to_codebox exception: {}\n{}", e.what(), yaml_text.raw());
    }
    catch (...) {
        spdlog::error("_yaml_to_codebox unknown exception\n{}", yaml_text.raw());
    }
}

void CtClipboard::_xml_to_codebox(const Glib::ustring &xml_text, Gtk::TextView* pTextView)
{
    xmlpp::DomParser parser;
    if (not CtXmlHelper::safe_parse_memory(parser, xml_text) or
        parser.get_document()->get_root_node()->get_name() != "root" or
        not parser.get_document()->get_root_node()->get_first_child("codebox"))
    {
        spdlog::error("codebox from clipboard error");
        return;
    }

    std::list<CtAnchoredWidget*> widgets;
    Gtk::TextIter insert_iter = pTextView->get_buffer()->get_insert()->get_iter();
    CtStorageXmlHelper{_pCtMainWin}.get_text_buffer_one_slot_from_xml(
        pTextView->get_buffer(),
        parser.get_document()->get_root_node()->get_first_child("codebox"),
        widgets,
        &insert_iter,
        insert_iter.get_offset(),
        "");
    if (not widgets.empty()) {
        _pCtMainWin->get_tree_store().addAnchoredWidgets(_pCtMainWin->curr_tree_iter(),
                                                         widgets,
                                                         &_pCtMainWin->get_text_view().mm());
        _pCtMainWin->get_state_machine().update_state();
    }
    pTextView->scroll_to(pTextView->get_buffer()->get_insert());
}

std::string Win32HtmlFormat::encode(std::string html_in)
{
    const auto bodyStart = html_in.find("<body>");
    const auto bodyEnd = html_in.rfind("</body>");
    if (bodyStart != std::string::npos and bodyEnd != std::string::npos and bodyEnd >= bodyStart + 6) {
        html_in = html_in.substr(bodyStart + 6, bodyEnd - bodyStart - 6);
    }

    std::string MARKER_BLOCK_OUTPUT = \
            "Version:1.0\r\n" \
            "StartHTML:{:09d}\r\n" \
            "EndHTML:{:09d}\r\n" \
            "StartFragment:{:09d}\r\n" \
            "EndFragment:{:09d}\r\n" \
            "StartSelection:{:09d}\r\n" \
            "EndSelection{:09d}\r\n" \
            "SourceURL:{}\r\n";

    std::string DEFAULT_HTML_BODY = \
            "<!DOCTYPE HTML PUBLIC \"-//W3C//DTD HTML 4.0 Transitional//EN\">" \
            "<HTML><HEAD>{}</HEAD><BODY><!--StartFragment-->{}<!--EndFragment--></BODY></HTML>";

    std::string head = "", source = CtConst::APP_NAME + std::string(CtConst::CT_VERSION);
    std::string html = fmt::format(CT_FMT_RUNTIME(DEFAULT_HTML_BODY), head, html_in);
    std::string::size_type fragmentStart = html.find(html_in);
    std::string::size_type fragmentEnd = fragmentStart + html_in.size();

    // How long is the prefix going to be?
    std::string dummyPrefix = fmt::format(CT_FMT_RUNTIME(MARKER_BLOCK_OUTPUT), 0, 0, 0, 0, 0, 0, source);
    std::string::size_type lenPrefix = dummyPrefix.size();

    std::string prefix = fmt::format(CT_FMT_RUNTIME(MARKER_BLOCK_OUTPUT),
                lenPrefix, html.size() + lenPrefix,
                fragmentStart + lenPrefix, fragmentEnd + lenPrefix,
                fragmentStart + lenPrefix, fragmentEnd + lenPrefix,
                source);
    return prefix + html;
}

Glib::ustring Win32HtmlFormat::convert_from_ms_clipboard(const Glib::ustring& html_in, std::string* source_url)
{
    auto f_get_arg_value = [&](Glib::ustring arg_name) {
#if GTKMM_MAJOR_VERSION < 4
    auto re = Glib::Regex::create(Glib::ustring{"(?im)"} + arg_name + "\\s*:\\s*(.*?)$");
#else
        auto re = Glib::Regex::create(arg_name + "\\s*:\\s*(.*?)$", Glib::Regex::CompileFlags::CASELESS | Glib::Regex::CompileFlags::MULTILINE);
#endif
        Glib::MatchInfo match;
        if (not re->match(html_in, match)) {
            return -1;
        }
        return std::atoi(match.fetch(1).c_str());
    };

    if (source_url) {
#if GTKMM_MAJOR_VERSION < 4
        auto source_url_regex = Glib::Regex::create("(?im)^SourceURL\\s*:\\s*(.*?)$");
#else
        auto source_url_regex = Glib::Regex::create("SourceURL\\s*:\\s*(.*?)$", Glib::Regex::CompileFlags::CASELESS | Glib::Regex::CompileFlags::MULTILINE);
#endif
        Glib::MatchInfo match;
        if (source_url_regex->match(html_in, match)) {
            const auto candidate = str::trim(match.fetch(1));
            if (str::startswith(candidate, "http://") || str::startswith(candidate, "https://"))
                *source_url = candidate.raw();
        }
    }

    const int start = f_get_arg_value("StartHTML");
    const int end = f_get_arg_value("EndHTML");
    if (start < 0 || end < 0 || end < start) {
        return html_in;
    }

    Glib::ustring html_out = html_in.substr(start, end - start);
    html_out = str::replace(html_out, "\r", "");
    return html_out;
}

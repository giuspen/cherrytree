/*
 * ct_clipboard.cc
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
#include "ct_text_commands.h"
#include "ct_widget_commands.h"
#include "ct_command_bridge.h"
#include <gio/gio.h> // to get mime type
#include <glibmm/regex.h>
#include "ct_logging.h"
#include "ct_parser.h"

bool CtClipboard::_static_force_plain_text{false};
bool CtClipboard::_static_from_column_edit{false};

// Quick scan for widget element names in CherryTree XML.
// Used to decide whether the delta paste path is safe (text-only) or
// the XML snapshot path is needed (widget anchors present).
// False positives are safe (falls back to XML); false negatives are not.
static bool xmlContainsWidgets(const Glib::ustring& xml) {
    return xml.find("<encoded_png") != Glib::ustring::npos ||
           xml.find("<table")       != Glib::ustring::npos ||
           xml.find("<codebox")     != Glib::ustring::npos ||
           xml.find("<embfile")     != Glib::ustring::npos ||
           xml.find("<latex")       != Glib::ustring::npos;
}

// Decide whether a paste must use the XML snapshot path instead of the
// lightweight delta path. The delta path captures run attributes from the
// buffer during the insert-text signal, before insert_with_tags_by_name()
// applies the tags, so formatted runs end up with no attributes and lose all
// formatting on undo/redo. Formatted runs serialize as "<rich_text ATTR=...>"
// (note the space) whereas plain runs are "<rich_text>"; only genuinely plain,
// widget-free pastes are safe for the delta path.
static bool xmlNeedsSnapshotPaste(const Glib::ustring& xml) {
    return xmlContainsWidgets(xml) ||
           xml.find("<rich_text ") != Glib::ustring::npos;
}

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
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    g_signal_stop_emission_by_name(G_OBJECT(pTextView), "paste-clipboard");
    clipb._paste_clipboard(Glib::wrap(pTextView), ctPairCodeboxMainWin.first, Gtk::Clipboard::get());
#else
    clipb._paste_clipboard(Glib::wrap(pTextView), ctPairCodeboxMainWin.first);
#endif
}

void CtClipboard::paste_from_primary(Gtk::TextView* pTextView, CtCodebox* pCodebox)
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    _paste_clipboard(pTextView, pCodebox, Gtk::Clipboard::get(GDK_SELECTION_PRIMARY));
#else
    (void)pTextView; (void)pCodebox;
#endif
}

void CtClipboard::paste_primary_at_click(Gtk::TextView* pTextView, int event_x, int event_y, CtCodebox* pCodebox)
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    // place_cursor() clears the buffer selection, which releases X11 PRIMARY ownership.
    // If this buffer currently owns PRIMARY (has a selection), save the text first so
    // we can restore it after cursor placement.
    auto text_buffer = pTextView->get_buffer();
    Glib::ustring savedPrimary;
    if (text_buffer->get_has_selection()) {
        Gtk::TextIter sel_start, sel_end;
        text_buffer->get_selection_bounds(sel_start, sel_end);
        savedPrimary = text_buffer->get_text(sel_start, sel_end);
    }
    int x, y;
    pTextView->window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, event_x, event_y, x, y);
    Gtk::TextIter text_iter;
    pTextView->get_iter_at_location(text_iter, x, y);
    text_buffer->place_cursor(text_iter);
    pTextView->grab_focus();
    if (not savedPrimary.empty()) {
        Gtk::Clipboard::get(GDK_SELECTION_PRIMARY)->set_text(savedPrimary);
    }
    paste_from_primary(pTextView, pCodebox);
#else
    (void)pTextView; (void)event_x; (void)event_y; (void)pCodebox;
#endif
}

/*static*/gboolean CtClipboard::on_button_press_event(GtkWidget* pWidget, GdkEventButton* event, gpointer pCtPairCodeboxMainWin)
{
    if (event->type != GDK_BUTTON_PRESS or event->button != 2) {
        return FALSE;
    }
    CtPairCodeboxMainWin& pair = *static_cast<CtPairCodeboxMainWin*>(pCtPairCodeboxMainWin);
    auto clipb = CtClipboard{pair.second};
    auto* pTextView = Glib::wrap(GTK_TEXT_VIEW(pWidget));
    clipb.paste_primary_at_click(pTextView, (int)event->x, (int)event->y, pair.first);
    return TRUE;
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
                auto pBridge = _pCtMainWin->get_command_bridge();
                if (pBridge && pBridge->isActive() && pBridge->isTrackingRichCell()) {
                    // Rich cell cut: the deletion touches the cell buffer, not the main
                    // node buffer, so beginCut/endCut would record no change.  Use the
                    // cell-level undo path instead.
                    pBridge->cancelRichCellSession();
                    text_buffer->erase_selection(true, pTextView->get_editable());
                    pBridge->commitRichCellFormatChange("Cut");
                } else {
                    // Main node cut: standard command-tracking path.
                    if (pBridge && pBridge->isActive()) {
                        pBridge->endTextEditSession();  // Save any pending text as its own undo command
                        pBridge->beginCut(_pCtMainWin->curr_tree_iter().get_node_id());
                    }
                    text_buffer->erase_selection(true, pTextView->get_editable());
                    if (pBridge && pBridge->isActive()) {
                        pBridge->endCut();
                        pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
                    }
                }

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
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtClipboard::_paste_clipboard(Gtk::TextView* pTextView, CtCodebox* pCodebox, Glib::RefPtr<Gtk::Clipboard> pClipboard)
{
    auto on_scope_exit = scope_guard([&](void*) { CtClipboard::_static_force_plain_text = false; });
    if (_pCtMainWin->curr_tree_iter().get_node_read_only())
        return;
    std::vector<Glib::ustring> targets = pClipboard->wait_for_targets();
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
        if (is_rich_text) {
            for (auto& target : CtConst::TARGETS_IMAGES) {
                if (vec::exists(targets, target)) {
                    return std::make_tuple(target, received_image, false);
                }
            }
        }
        for (auto& target : CtConst::TARGETS_PLAIN_TEXT) {
            if (vec::exists(targets, target)) {
                return std::make_tuple(target, received_plain_text, not is_rich_text/*force_plain_text*/);
            }
        }
        return std::make_tuple(Glib::ustring(), received_plain_text, false);
    };

    auto [target, target_fun, force_plain_text] = get_target(targets);
    if (target.empty()) {
        spdlog::warn("targets not handled {}", str::join(targets, ", "));
        return;
    };
    spdlog::debug("paste: selected target '{}' from available [{}]", target.raw(), str::join(targets, ", "));
    auto receive_fun = sigc::bind(target_fun, _pCtMainWin, pTextView, force_plain_text);
    pClipboard->request_contents(target, receive_fun);
}
#else
void CtClipboard::_paste_clipboard(Gtk::TextView* pTextView, CtCodebox* pCodebox)
{
    auto on_scope_exit = scope_guard([&](void*) { CtClipboard::_static_force_plain_text = false; });
    (void)pTextView; (void)pCodebox;
}
#endif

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
    if (auto* tn = static_cast<xmlpp::Element*>(clip_data->xml_doc.get_root_node()->get_first_child("table")))
        tn->set_attribute("clip_orientation", "row");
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
    if (auto* tn = static_cast<xmlpp::Element*>(clip_data->xml_doc.get_root_node()->get_first_child("table")))
        tn->set_attribute("clip_orientation", "col");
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
    CtClipboardData* clip_data = new CtClipboardData{};
    std::string tml = R"XML(<?xml version="1.0" encoding="UTF-8"?><root><slot><rich_text link="node {}">{}</rich_text></slot></root>)XML";
    clip_data->rich_text = fmt::format(CT_FMT_RUNTIME(tml), node.get_node_id(), str::xml_escape(node.get_node_name()));
    clip_data->plain_text = fmt::format("{} - {}", node.get_cherrytree_filepath(), CtMiscUtil::get_node_hierarchical_name(node, " / ", false/*for_filename*/).c_str());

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

// Given text_buffer and selection, returns the rich text xml.
// When pCellWidgets is non-null the widget list comes from a rich cell's embedded
// widgets rather than from the main node iter (used when copying from a rich cell).
Glib::ustring CtClipboard::rich_text_get_from_text_buffer_selection(CtTreeIter node_iter,
                                                                    Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                                                    Gtk::TextIter iter_sel_start,
                                                                    Gtk::TextIter iter_sel_end,
                                                                    gchar change_case/*="n"*/,
                                                                    bool exclude_iter_sel_end/*=false*/,
                                                                    const std::list<CtAnchoredWidget*>* pCellWidgets/*=nullptr*/)
{
    int iter_sel_start_offset = iter_sel_start.get_offset();
    int iter_sel_end_offset = iter_sel_end.get_offset();
    if (exclude_iter_sel_end)
        iter_sel_end_offset -= 1;

    // Build an ordered list of (buffer_offset, widget*) pairs in the selection.
    // For rich cells we resolve current positions via child anchors to avoid stale offsets.
    std::list<std::pair<int, CtAnchoredWidget*>> ordered_widgets;
    if (pCellWidgets) {
        for (auto* w : *pCellWidgets) {
            if (auto anchor = w->getTextChildAnchor()) {
                auto wIter = text_buffer->get_iter_at_child_anchor(anchor);
                int off = wIter.get_offset();
                if (off >= iter_sel_start_offset && off < iter_sel_end_offset) {
                    ordered_widgets.emplace_back(off, w);
                }
            }
        }
        ordered_widgets.sort([](const auto& a, const auto& b) { return a.first < b.first; });
    } else {
        for (auto* w : node_iter.get_anchored_widgets(iter_sel_start_offset, iter_sel_end_offset)) {
            ordered_widgets.emplace_back(w->getOffset(), w);
        }
    }

    xmlpp::Document doc;
    auto root = doc.create_root_node("root");
    int start_offset = iter_sel_start_offset;
    for (auto& [end_offset, widget] : ordered_widgets) {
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

// From XML String to Text Buffer.
// When pOutWidgets is non-null, any created widget objects are returned there and
// NOT registered with the main tree store — the caller (rich cell paste) owns them.
void CtClipboard::from_xml_string_to_buffer(Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                            const Glib::ustring& xml_string,
                                            bool* const pPasteHadWidgets/*= nullptr*/,
                                            std::list<CtAnchoredWidget*>* pOutWidgets/*= nullptr*/)
{
    xmlpp::DomParser parser;
    if (not CtXmlHelper::safe_parse_memory(parser, xml_string) or
        parser.get_document()->get_root_node()->get_name() != "root")
    {
        throw std::invalid_argument("rich text from clipboard error");
    }

    // When pOutWidgets is set we're pasting into a rich cell — the caller
    // handles undo tracking, so skip all bridge interaction here.
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (!pOutWidgets && pBridge && pBridge->isActive() && !pBridge->isSuppressingTextEdits()) {
        // End any active text edit session before pasting content, unless the
        // caller already owns a paste session (delta path) — in that case the
        // session must remain open to capture the buffer signals below.
        pBridge->endTextEditSession();
    }

    // Capture state before paste.
    CtNodeContent oldContent;
    if (!pOutWidgets && pBridge && pBridge->isActive() && !pBridge->isSuppressingTextEdits()) {
        CtTreeIter ctIter = _pCtMainWin->curr_tree_iter();
        oldContent = buildContentFromBuffer(text_buffer, ctIter.get_anchored_widgets());
    }

    std::list<CtAnchoredWidget*> widgets;
    for (xmlpp::Node* slot_node: parser.get_document()->get_root_node()->get_children()) {
        if (slot_node->get_name() != "slot")
            continue;
        for (xmlpp::Node* child_node : slot_node->get_children()) {
            // Nested rich tables are not supported — skip table nodes when pasting into a rich cell.
            if (pOutWidgets && child_node->get_name() == "table") continue;
            Gtk::TextIter insert_iter = text_buffer->get_insert()->get_iter();
            // When pasting into the main buffer (not into a rich cell), reset widget
            // justification to "left" so alignment from the source cell doesn't carry over.
            const Glib::ustring justOverride = pOutWidgets ? "" : CtConst::TAG_PROP_VAL_LEFT;
            CtStorageXmlHelper{_pCtMainWin}.get_text_buffer_one_slot_from_xml(
                text_buffer,
                child_node,
                widgets,
                &insert_iter,
                insert_iter.get_offset(),
                "",
                justOverride);
        }
    }
    if (not widgets.empty()) {
        // Apply current zoom to the freshly-pasted widgets. Images/tables
        // created from clipboard XML default to unzoomed size otherwise.
        // Applies to both main-buffer and rich-cell paste paths — nested
        // tables are skipped for rich-cell paste above, but images/codeboxes
        // still flow through here and would otherwise end up at 100%.
        const double scaleFactor = _pCtMainWin->get_rt_zoom_scale_factor();
        if (scaleFactor != 1.0) {
            for (auto* widget : widgets) {
                const auto wtype = widget->get_type();
                if (wtype == CtAnchWidgType::ImagePng or wtype == CtAnchWidgType::ImageLatex) {
                    static_cast<CtImage*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::CodeBox) {
                    static_cast<CtCodebox*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::TableHeavy) {
                    static_cast<CtTableHeavy*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::TableLight) {
                    static_cast<CtTableLight*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::TableRich) {
                    static_cast<CtTableRich*>(widget)->apply_zoom(scaleFactor);
                    // CtRichCell::populateFromContent already applies zoom to
                    // its own embedded images during construction.
                }
            }
        }
        if (pOutWidgets) {
            // Rich cell paste: hand ownership to caller; don't touch main tree store.
            pOutWidgets->splice(pOutWidgets->end(), widgets);
        } else {
            _pCtMainWin->get_tree_store().addAnchoredWidgets(_pCtMainWin->curr_tree_iter(),
                                                             widgets,
                                                             &_pCtMainWin->get_text_view().mm());
        }
        if (pPasteHadWidgets) {
            *pPasteHadWidgets = true;
        }
    }
    else if (pPasteHadWidgets) {
        *pPasteHadWidgets = false;
    }

    // Only create a command if we're not already inside a paste/cut/format operation
    // (those callers create their own command with the proper description).
    // Skip for rich cell pastes (pOutWidgets) — caller handles undo.
    if (!pOutWidgets && pBridge && pBridge->isActive() && !pBridge->isSuppressingTextEdits()) {
        CtTreeIter ctIter = _pCtMainWin->curr_tree_iter();
        CtNodeContent newContent = buildContentFromBuffer(text_buffer, ctIter.get_anchored_widgets());
        if (oldContent != newContent) {
            gint64 nodeId = ctIter.get_node_id();
            auto cmd = std::make_unique<TextEditCommand>(
                pBridge->getDocumentModel(),
                nodeId,
                std::move(oldContent),
                newContent
            );
            pBridge->addCommandToStack(std::move(cmd));

            // Update model without triggering observer (content already in buffer)
            auto node = pBridge->getDocumentModel()->getNodeById(nodeId);
            if (node) {
                node->setContent(newContent);
            }
        }
    }
}

std::string CtClipboard::_clipboard_html_flatten_lists(const std::string& html)
{
    std::string out;
    out.reserve(html.size());
    int depth = 0;
    size_t i = 0;
    while (i < html.size()) {
        if (html.compare(i, 3, "<ul") == 0 || html.compare(i, 3, "<ol") == 0) {
            auto end = html.find('>', i);
            if (end != std::string::npos) {
                if (!out.empty() && out.size() >= 5 && out.compare(out.size() - 5, 5, "<br/>") != 0) {
                    out += "<br/>";
                }
                depth++;
                i = end + 1;
                continue;
            }
        }
        if (html.compare(i, 5, "</ul>") == 0 || html.compare(i, 5, "</ol>") == 0) {
            if (depth > 0) depth--;
            i += 5;
            continue;
        }
        if (depth > 0 && html.compare(i, 4, "<li>") == 0) {
            for (int d = 0; d < depth; d++) {
                out += "\xc2\xa0\xc2\xa0\xc2\xa0";
            }
            out += "\xe2\x80\xa2 ";
            i += 4;
            continue;
        }
        if (depth > 0 && html.compare(i, 5, "</li>") == 0) {
            i += 5;
            size_t next = i;
            while (next < html.size() && (html[next] == ' ' || html[next] == '\n')) next++;
            bool lastItem = (next >= html.size() ||
                             html.compare(next, 5, "</ul>") == 0 ||
                             html.compare(next, 5, "</ol>") == 0);
            if (!lastItem) {
                out += "<br/>";
            }
            continue;
        }
        out += html[i];
        i++;
    }

    // Convert leading spaces after <br/> to non-breaking spaces
    // so HTML renderers preserve the indentation
    std::string result;
    result.reserve(out.size());
    size_t j = 0;
    while (j < out.size()) {
        if (out.compare(j, 5, "<br/>") == 0) {
            result += "<br/>";
            j += 5;
            while (j < out.size() && out[j] == ' ') {
                result += "\xc2\xa0";
                j++;
            }
        }
        else {
            result += out[j];
            j++;
        }
    }
    return result;
}

Glib::ustring CtClipboard::_clipboard_html_add_inline_styles(Glib::ustring html)
{
    html = Glib::ustring{_clipboard_html_flatten_lists(html.raw())};
    html = str::replace(html, "<th style=\"", "<th style=\"font-weight:normal;font-family:sans-serif;");
    html = str::replace(html, "<td style=\"", "<td style=\"font-family:sans-serif;");
    return html;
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

    // When copying from inside a rich table cell, widgets live in the cell's
    // embedded widget list rather than the main node's anchored widget list.
    auto pBridge = _pCtMainWin->get_command_bridge();
    const bool isRichCell = not pCodebox && pBridge && pBridge->isActive() && pBridge->isTrackingRichCell();
    CtRichCell* pRichCell = isRichCell ? pBridge->getActiveRichCellPtr() : nullptr;

    // Build a widget list for the selection: cell embedded widgets or main-node widgets.
    auto getSelectionWidgets = [&]() -> std::list<CtAnchoredWidget*> {
        if (pRichCell) {
            std::list<CtAnchoredWidget*> result;
            for (auto* w : pRichCell->getEmbeddedWidgets()) {
                if (auto anchor = w->getTextChildAnchor()) {
                    auto wIter = text_buffer->get_iter_at_child_anchor(anchor);
                    int off = wIter.get_offset();
                    if (off >= iter_sel_start.get_offset() && off < iter_sel_end.get_offset()) {
                        result.push_back(w);
                    }
                }
            }
            return result;
        }
        return ct_tree_iter.get_anchored_widgets(iter_sel_start.get_offset(), iter_sel_end.get_offset());
    };

    CtImage* pixbuf_target{nullptr};
    if (not pCodebox and
        CtConst::RICH_TEXT_ID == node_syntax_high and
        1 == num_chars)
    {
        std::list<CtAnchoredWidget*> widget_vector = getSelectionWidgets();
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
                            clipboard->set_texture(Gdk::Texture::create_for_pixbuf(image->get_zoom_base_pixbuf()));
                            return;
                        }
                    }
#else
                    Gtk::Clipboard::get()->set_image(image->get_zoom_base_pixbuf());
                    return;
#endif
                }
#endif
            }
            else if (auto table = dynamic_cast<CtTableCommon*>(widget_vector.front())) {
                CtClipboardData* clip_data = new CtClipboardData{};
                table->to_xml(clip_data->xml_doc.create_root_node("root"), 0, nullptr, std::string{});
                clip_data->html_text = _clipboard_html_add_inline_styles(CtExport2Html{_pCtMainWin}.table_export_to_html(table));
                clip_data->plain_text = CtExport2Txt{_pCtMainWin}.get_table_plain(table);

                _set_clipboard_data({CtConst::TARGET_CTD_TABLE, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1], CtConst::TARGET_CTD_PLAIN_TEXT}, clip_data);
                return;
            }
            else if (auto codebox = dynamic_cast<CtCodebox*>(widget_vector.front())) {
                CtClipboardData* clip_data = new CtClipboardData{};
                codebox->to_xml(clip_data->xml_doc.create_root_node("root"), 0, nullptr, std::string{});
                clip_data->html_text = _clipboard_html_add_inline_styles(CtExport2Html{_pCtMainWin}.codebox_export_to_html(codebox));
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

    // Collect the full cell widget list for XML serialization (only needed once).
    std::list<CtAnchoredWidget*> cellWidgetsFull;
    if (pRichCell) {
        cellWidgetsFull = pRichCell->getEmbeddedWidgets();
    }
    const std::list<CtAnchoredWidget*>* pCellWidgets = pRichCell ? &cellWidgetsFull : nullptr;

    CtClipboardData* clip_data = new CtClipboardData{};
    clip_data->html_text = _clipboard_html_add_inline_styles(CtExport2Html{_pCtMainWin}.selection_export_to_html(text_buffer, iter_sel_start, iter_sel_end, !pCodebox ? node_syntax_high : CtConst::PLAIN_TEXT_ID, pCellWidgets));
    if (not pCodebox and CtConst::RICH_TEXT_ID == node_syntax_high) {
        std::vector<std::string> targets_vector;
        clip_data->plain_text = CtExport2Txt{_pCtMainWin}.selection_export_to_txt(ct_tree_iter, text_buffer, iter_sel_start.get_offset(), iter_sel_end.get_offset(), true, pCellWidgets);
        clip_data->rich_text = rich_text_get_from_text_buffer_selection(ct_tree_iter, text_buffer, iter_sel_start, iter_sel_end, 'n', false, pCellWidgets);
        if (not CtClipboard::_static_force_plain_text) {
            targets_vector = {CtConst::TARGET_CTD_PLAIN_TEXT, CtConst::TARGET_CTD_RICH_TEXT, CtConst::TARGETS_HTML[0], CtConst::TARGETS_HTML[1]};
            if (pixbuf_target) {
                clip_data->pix_buf = pixbuf_target->get_export_pixbuf_full();
                if (CtAnchWidgType::ImagePng == pixbuf_target->get_type()) {
                    // a picture alone: the picture, as a screenshot is offered, so that web pages
                    // take it rather than the HTML or the empty text; CherryTree pastes its own
                    // format, which keeps the size, alignment and link
                    targets_vector = {CtConst::TARGET_CTD_RICH_TEXT, CtConst::TARGETS_IMAGES[0]};
                }
                else {
                    targets_vector.push_back(CtConst::TARGETS_IMAGES[0]);
                }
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

    if (isRichCell) {
        for (auto* w : ct_tree_iter.get_anchored_widgets()) {
            if (w->get_type() == CtAnchWidgType::TableRich) {
                static_cast<CtTableRich*>(w)->refreshCellBorders();
            }
        }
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
    // GTK4: minimal clipboard support (text only)
    (void)targets_list;
    auto display = Gdk::Display::get_default();
    if (display) {
        auto clipboard = display->get_clipboard();
        if (clipboard) {
            if (!clip_data->rich_text.empty()) {
                clipboard->set_text(clip_data->rich_text);
            } else if (!clip_data->html_text.empty()) {
                clipboard->set_text(clip_data->html_text);
            } else {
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
            const auto bodyStart = clip_data->html_text.find("<body>");
            const auto bodyEnd = clip_data->html_text.rfind("</body>");
            std::string html = Win32HtmlFormat{}.encode(bodyStart != std::string::npos and bodyEnd != std::string::npos ?
                clip_data->html_text.substr(bodyStart, bodyEnd - bodyStart) : clip_data->html_text);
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
        CtStrUtil::convert_if_not_utf8(plain_text, false/*sanitise*/);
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

    auto pBridge = _pCtMainWin->get_command_bridge();

    // Rich cell: insert plain text into the cell buffer and record undo
    if (pBridge && pBridge->isActive() && pBridge->isTrackingRichCell()) {
        if (auto* pCell = pBridge->getActiveRichCellPtr()) {
            pBridge->cancelRichCellSession();  // stop signal capture during bulk insert
            auto cellBuf = pCell->get_buffer();
            cellBuf->insert(cellBuf->get_insert()->get_iter(), plain_text);
            pBridge->commitRichCellFormatChange("Paste clipboard");
        }
        pTextView->scroll_to(pTextView->get_buffer()->get_insert());
        return;
    }

    // Begin paste operation for command tracking.
    // Plain text never inserts widget anchors, so use the lightweight delta path.
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();  // Save any pending text as its own undo command
        pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id(), false/*pasteContainsWidgets*/);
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

    // End paste operation for command tracking
    if (pBridge && pBridge->isActive()) {
        pBridge->endPaste();
        pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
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

// Find a CtRichCell whose buffer matches cellBuf and return metadata for creating undo commands.
// Returns nullptr if no matching cell is found.
static CtRichCell* findRichCellByBuffer(
    CtMainWin* pCtMainWin,
    const Glib::RefPtr<Gtk::TextBuffer>& cellBuf,
    gint64& outNodeId,
    int& outTableCharOffset,
    size_t& outRow,
    size_t& outCol)
{
    CtTreeIter treeIter = pCtMainWin->curr_tree_iter();
    if (!treeIter) return nullptr;
    outNodeId = treeIter.get_node_id();
    for (auto* w : treeIter.get_anchored_widgets()) {
        auto* richTable = dynamic_cast<CtTableRich*>(w);
        if (!richTable) continue;
        const size_t nRows = richTable->get_num_rows();
        const size_t nCols = richTable->get_num_columns();
        for (size_t r = 0; r < nRows; ++r) {
            for (size_t c = 0; c < nCols; ++c) {
                auto* cell = richTable->getRichCell(r, c);
                if (cell && cell->get_buffer() == cellBuf) {
                    outTableCharOffset = richTable->getOffset();
                    outRow = r;
                    outCol = c;
                    return cell;
                }
            }
        }
    }
    return nullptr;
}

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

    auto pBridge = _pCtMainWin->get_command_bridge();

    // Rich cell: parse XML into the cell buffer and hand any embedded widget
    // objects to the cell rather than the main tree store.
    // Primary path: bridge is actively tracking the cell (normal focus-in flow).
    // Fallback path: bridge lost tracking (e.g. right-click context menu stole focus-out)
    //                but pTextView is a cell buffer — detect by buffer comparison.
    CtRichCell* pCell = nullptr;
    gint64 richNodeId{0};
    int richTableCharOffset{-1};
    size_t richRow{0}, richCol{0};

    if (pBridge && pBridge->isActive() && pBridge->isTrackingRichCell()) {
        pCell = pBridge->getActiveRichCellPtr();
        if (pCell) {
            pBridge->cancelRichCellSession();  // stop signal capture during bulk insert
            std::list<CtAnchoredWidget*> pastedWidgets;
            from_xml_string_to_buffer(pCell->get_buffer(), rich_text, nullptr, &pastedWidgets);
            for (auto* w : pastedWidgets) {
                pCell->addEmbeddedWidget(w);
            }
            pBridge->commitRichCellFormatChange("Paste clipboard");
            _pCtMainWin->ocr_enqueue_new_in_cell(_pCtMainWin->curr_tree_iter().get_node_id(), *pCell);
            pTextView->scroll_to(pTextView->get_buffer()->get_insert());
            return;
        }
    } else if (pBridge && pBridge->isActive() &&
               pTextView->get_buffer() != _pCtMainWin->curr_buffer()) {
        // Fallback: tracking state was lost (e.g. context-menu focus-out), but pTextView
        // belongs to a rich cell buffer.  Locate the cell and paste directly.
        pCell = findRichCellByBuffer(_pCtMainWin, pTextView->get_buffer(),
                                     richNodeId, richTableCharOffset, richRow, richCol);
        if (pCell) {
            CtCellContent oldContent = pCell->extractContent();
            std::list<CtAnchoredWidget*> pastedWidgets;
            from_xml_string_to_buffer(pCell->get_buffer(), rich_text, nullptr, &pastedWidgets);
            for (auto* w : pastedWidgets) {
                pCell->addEmbeddedWidget(w);
            }
            CtCellContent newContent = pCell->extractContent();
            if (newContent != oldContent) {
                // Sync model
                auto node = pBridge->getDocumentModel()->getNodeById(richNodeId);
                if (node) {
                    node->getContent().setWidgetRichTableCell(
                        richTableCharOffset, richRow, richCol, newContent);
                }
                // Create undo command
                int cursorPos = richTableCharOffset;
                auto cmd = std::make_unique<EditRichCellCommand>(
                    pBridge->getDocumentModel(),
                    pBridge,
                    richNodeId,
                    richTableCharOffset,
                    richRow,
                    richCol,
                    oldContent,
                    newContent,
                    cursorPos,
                    cursorPos,
                    "Paste clipboard");
                double scrollPos = -1.0;
                if (auto adj = _pCtMainWin->getScrolledwindowText().get_vadjustment()) {
                    scrollPos = adj->get_value();
                }
                cmd->setOldScrollPos(scrollPos);
                cmd->setNewScrollPos(scrollPos);
                pBridge->addCommandToStack(std::move(cmd));
            }
            _pCtMainWin->ocr_enqueue_new_in_cell(richNodeId, *pCell);
            pTextView->scroll_to(pTextView->get_buffer()->get_insert());
            return;
        }
    }

    // Begin paste operation for command tracking.
    // Plain, widget-free text uses the lightweight session (delta) path; pastes
    // with widgets or formatting need the XML snapshot path (see
    // xmlNeedsSnapshotPaste).
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();  // Save any pending text as its own undo command
        const bool needsSnapshot = xmlNeedsSnapshotPaste(rich_text);
        pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id(), needsSnapshot);
    }

    bool pasteHadWidgets{false};
    from_xml_string_to_buffer(pTextView->get_buffer(), rich_text, &pasteHadWidgets);

    // End paste operation for command tracking
    if (pBridge && pBridge->isActive()) {
        pBridge->endPaste();
        pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
    }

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

    // Begin paste operation for command tracking
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id());
    }

    _xml_to_codebox(xml_text, pTextView);

    // End paste operation for command tracking
    if (pBridge && pBridge->isActive()) {
        pBridge->endPaste();
        pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
    }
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

    // Nested tables (pasting a table widget into a rich table cell) are not supported.
    // Row/column paste (parentTable != nullptr) always proceeds regardless of rich-cell tracking.
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (!parentTable && pBridge && pBridge->isActive() && pBridge->isTrackingRichCell()) return;

    if (parentTable) {
        auto* tableElem = static_cast<xmlpp::Element*>(parser.get_document()->get_root_node()->get_first_child("table"));

        // Reject orientation mismatches (e.g. pasting a copied column as a row).
        const Glib::ustring clipOrientation = tableElem->get_attribute_value("clip_orientation");
        if (!clipOrientation.empty() && (clipOrientation == "col") != is_column) return;

        const bool clipboardIsRich = CtStrUtil::is_str_true(tableElem->get_attribute_value("is_rich"));
        auto* parentRich = dynamic_cast<CtTableRich*>(parentTable);

        // Rich-to-rich path: preserve formatting (spans + embedded widgets + per-cell style).
        // Uses commitWidgetModification (same pattern as table_column_add/delete) so the paste
        // is recorded as a single undoable command.
        if (parentRich && clipboardIsRich) {
            const gint64 nodeId = _pCtMainWin->curr_tree_iter().get_node_id();
            const int widgetOffset = parentRich->getOffset();
            CtWidgetDesc oldDesc;
            if (pBridge && pBridge->isActive()) {
                pBridge->endTextEditSession();
                if (auto dm = pBridge->getDocumentModel()) {
                    if (auto dn = dm->getNodeById(nodeId)) {
                        oldDesc = dn->getContent().getWidgetDescAt(widgetOffset);
                    }
                }
            }

            // Parse the clipboard XML into a temporary CtTableRich so we can use
            // its already-built rich-cell content extraction.
            std::unique_ptr<CtTableRich> tmpRich{
                static_cast<CtTableRich*>(
                    CtStorageXmlHelper{_pCtMainWin}._create_rich_table_from_xml(
                        tableElem, 0/*charOffset*/, CtConst::TAG_PROP_VAL_LEFT,
                        parentRich->get_col_width_default(), CtTableColWidths{}))};
            // Reject if row/column count doesn't match.
            if (is_column && tmpRich->get_num_rows() != parentRich->get_num_rows()) return;
            if (!is_column && tmpRich->get_num_columns() != parentRich->get_num_columns()) return;

            const CtTableStyle& srcStyle = tmpRich->getTableStyle();
            CtTableStyle dstStyle = parentRich->getTableStyle();

            if (is_column) {
                // Column paste: insert one new column after current column,
                // populate from temp single-column data, copy per-cell style.
                const size_t insert_after = parentRich->current_column();
                const size_t newColIdx = insert_after + 1;
                parentRich->column_add(insert_after);
                // Refresh dstStyle so it reflects the index shift that column_add
                // applied internally via remapAfterColInsert; without this the
                // subsequent setTableStyle call would overwrite those shifts and
                // the column to the right of the insert would lose its style.
                dstStyle = parentRich->getTableStyle();
                const size_t srcRows = tmpRich->get_num_rows();
                const size_t copyRows = std::min(srcRows, parentRich->get_num_rows());
                for (size_t r = 0; r < copyRows; ++r) {
                    parentRich->getRichCell(r, newColIdx)->populateFromContent(
                        tmpRich->getRichCell(r, 0)->extractContent());
                }
                // Replace any cloned style at the new column with the source column's style.
                auto stripCol = [](auto& m, size_t col){
                    for (auto it = m.begin(); it != m.end();) {
                        if (it->first.second == col) it = m.erase(it); else ++it;
                    }
                };
                stripCol(dstStyle.cellBgColors, newColIdx);
                stripCol(dstStyle.cellBorderWidths, newColIdx);
                stripCol(dstStyle.cellBorderColors, newColIdx);
                stripCol(dstStyle.cellBorderSeq, newColIdx);
                auto remapCol = [&](const auto& srcMap, auto& dstMap){
                    for (const auto& [key, val] : srcMap) {
                        if (key.first < copyRows) dstMap[{key.first, newColIdx}] = val;
                    }
                };
                remapCol(srcStyle.cellBgColors,      dstStyle.cellBgColors);
                remapCol(srcStyle.cellBorderWidths,  dstStyle.cellBorderWidths);
                remapCol(srcStyle.cellBorderColors,  dstStyle.cellBorderColors);
                remapCol(srcStyle.cellBorderSeq,     dstStyle.cellBorderSeq);
                remapCol(srcStyle.cellHAlign,        dstStyle.cellHAlign);
                remapCol(srcStyle.cellVAlign,        dstStyle.cellVAlign);
                remapCol(srcStyle.cellWrap,          dstStyle.cellWrap);
                parentRich->setTableStyle(dstStyle);
            }
            else {
                // Row paste: table_row_copy puts the selected row into row 0
                // of a 1-row CtTableRich clipboard temp. Insert exactly one
                // row into the destination and copy from temp row 0.
                const size_t insert_after = parentRich->current_row();
                const size_t newRowIdx = insert_after + 1;
                parentRich->row_add(insert_after);
                const size_t srcRowIdx = 0;
                const size_t copyCols = std::min(tmpRich->get_num_columns(), parentRich->get_num_columns());
                for (size_t c = 0; c < copyCols; ++c) {
                    parentRich->getRichCell(newRowIdx, c)->populateFromContent(
                        tmpRich->getRichCell(srcRowIdx, c)->extractContent());
                }
                // Refresh dstStyle (row_add may have shifted entries via
                // remapAfterRowInsert) and strip cloned entries at newRowIdx
                // that we are about to replace.
                dstStyle = parentRich->getTableStyle();
                auto stripRow = [](auto& m, size_t row){
                    for (auto it = m.begin(); it != m.end();) {
                        if (it->first.first == row) it = m.erase(it); else ++it;
                    }
                };
                stripRow(dstStyle.cellBgColors, newRowIdx);
                stripRow(dstStyle.cellBorderWidths, newRowIdx);
                stripRow(dstStyle.cellBorderColors, newRowIdx);
                stripRow(dstStyle.cellBorderSeq, newRowIdx);
                const size_t copyColsStyle = parentRich->get_num_columns();
                auto remapRow = [&](const auto& srcMap, auto& dstMap){
                    for (const auto& [key, val] : srcMap) {
                        if (key.first != srcRowIdx) continue;
                        if (key.second >= copyColsStyle) continue;
                        dstMap[{newRowIdx, key.second}] = val;
                    }
                };
                remapRow(srcStyle.cellBgColors,      dstStyle.cellBgColors);
                remapRow(srcStyle.cellBorderWidths,  dstStyle.cellBorderWidths);
                remapRow(srcStyle.cellBorderColors,  dstStyle.cellBorderColors);
                remapRow(srcStyle.cellBorderSeq,     dstStyle.cellBorderSeq);
                remapRow(srcStyle.cellHAlign,        dstStyle.cellHAlign);
                remapRow(srcStyle.cellVAlign,        dstStyle.cellVAlign);
                remapRow(srcStyle.cellWrap,          dstStyle.cellWrap);
                parentRich->setTableStyle(dstStyle);
            }
            _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
            if (pBridge && pBridge->isActive()) {
                const auto newDesc = extractWidgetDesc(parentRich, widgetOffset);
                pBridge->commitWidgetModification(nodeId, widgetOffset, oldDesc, newDesc,
                    is_column ? "Paste table column" : "Paste table row");
            }
            return;
        }

        // Heavy/light path: use beginPaste/endPaste (XML snapshot).
        if (pBridge && pBridge->isActive()) {
            pBridge->endTextEditSession();
            pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id());
        }

        CtTableMatrix tableFromClipboardMatrix;
        CtTableColWidths tableColWidths;
        bool is_light{parentTable->get_is_light()};
        if (not CtStorageXmlHelper{_pCtMainWin}.populate_table_matrix(
                tableFromClipboardMatrix,
                tableElem,
                tableColWidths,
                is_light))
        {
            spdlog::error("table from clipboard error");
            if (pBridge && pBridge->isActive()) {
                pBridge->endPaste();
            }
            return;
        }

        auto f_freeMatrix = [is_light](CtTableMatrix& m){
            for (auto& row : m)
                for (void* cell : row)
                    if (is_light) delete static_cast<Glib::ustring*>(cell);
                    else delete static_cast<CtTextCell*>(cell);
        };

        // Reject if row/column count doesn't match.
        const size_t clipRows = tableFromClipboardMatrix.size();
        const size_t clipCols = clipRows > 0 ? tableFromClipboardMatrix[0].size() : 0;
        if (is_column && clipRows != parentTable->get_num_rows()) {
            f_freeMatrix(tableFromClipboardMatrix); return;
        }
        if (!is_column && clipCols != parentTable->get_num_columns()) {
            f_freeMatrix(tableFromClipboardMatrix); return;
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
        // New widget paste into text view.
        if (pBridge && pBridge->isActive()) {
            pBridge->endTextEditSession();
            pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id());
        }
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
            // Command pattern handles state tracking automatically
        }

        pTextView->scroll_to(pTextView->get_buffer()->get_insert());
    }

    // End paste operation for command tracking
    if (pBridge && pBridge->isActive()) {
        pBridge->endPaste();
        pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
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
    }

    std::string source_url;
    if (not html_content.empty()) {
#ifdef _WIN32
        html_content = Win32HtmlFormat().convert_from_ms_clipboard(html_content, &source_url);
#else
        CtStrUtil::convert_if_not_utf8(html_content, false/*sanitise*/);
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
        // Convert HTML to CherryTree XML first so we can inspect it for widgets
        // before deciding which paste path to use.
        CtHtml2Xml htmlParser{_pCtMainWin->get_ct_config(), source_url, true};
        auto fallbackPixbuf = Gtk::Clipboard::get()->wait_for_image();
        if (fallbackPixbuf) {
            htmlParser.set_fallback_pixbuf(fallbackPixbuf);
        }
        htmlParser.feed(html_content);
        const Glib::ustring xmlStr = htmlParser.to_string();

        auto pBridge = _pCtMainWin->get_command_bridge();

        // Rich cell: parse XML into the cell buffer, record undo via commitRichCellFormatChange.
        // Primary path: bridge is actively tracking the cell.
        // Fallback path: tracking state lost (e.g. context-menu focus-out) — detect by buffer.
        {
            CtRichCell* pCell = nullptr;
            gint64 richNodeId{0};
            int richTableCharOffset{-1};
            size_t richRow{0}, richCol{0};
            bool useDirectUndo = false;

            if (pBridge && pBridge->isActive() && pBridge->isTrackingRichCell()) {
                pCell = pBridge->getActiveRichCellPtr();
            } else if (pBridge && pBridge->isActive() &&
                       pTextView->get_buffer() != _pCtMainWin->curr_buffer()) {
                pCell = findRichCellByBuffer(_pCtMainWin, pTextView->get_buffer(),
                                             richNodeId, richTableCharOffset, richRow, richCol);
                useDirectUndo = (pCell != nullptr);
            }

            if (pCell) {
                CtCellContent oldContent;
                if (useDirectUndo) oldContent = pCell->extractContent();
                else pBridge->cancelRichCellSession();

                std::list<CtAnchoredWidget*> pastedWidgets;
                try {
                    from_xml_string_to_buffer(pCell->get_buffer(), xmlStr, nullptr, &pastedWidgets);
                } catch (std::exception& e) {
                    spdlog::warn("HTML paste into rich cell failed XML conversion: {}", e.what());
                }
                for (auto* w : pastedWidgets) {
                    pCell->addEmbeddedWidget(w);
                }

                if (useDirectUndo) {
                    CtCellContent newContent = pCell->extractContent();
                    if (newContent != oldContent) {
                        auto node = pBridge->getDocumentModel()->getNodeById(richNodeId);
                        if (node) {
                            node->getContent().setWidgetRichTableCell(
                                richTableCharOffset, richRow, richCol, newContent);
                        }
                        int cursorPos = richTableCharOffset;
                        auto cmd = std::make_unique<EditRichCellCommand>(
                            pBridge->getDocumentModel(), pBridge,
                            richNodeId, richTableCharOffset, richRow, richCol,
                            oldContent, newContent, cursorPos, cursorPos, "Paste clipboard");
                        double scrollPos = -1.0;
                        if (auto adj = _pCtMainWin->getScrolledwindowText().get_vadjustment()) {
                            scrollPos = adj->get_value();
                        }
                        cmd->setOldScrollPos(scrollPos);
                        cmd->setNewScrollPos(scrollPos);
                        pBridge->addCommandToStack(std::move(cmd));
                    }
                } else {
                    pBridge->commitRichCellFormatChange("Paste clipboard");
                }
                _pCtMainWin->ocr_enqueue_new_in_cell(_pCtMainWin->curr_tree_iter().get_node_id(), *pCell);
                pTextView->scroll_to(pTextView->get_buffer()->get_insert());
                return;
            }
        }

        // Begin paste operation for command tracking.
        if (pBridge && pBridge->isActive()) {
            pBridge->endTextEditSession();
            const bool needsSnapshot = xmlNeedsSnapshotPaste(xmlStr);
            pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id(), needsSnapshot);
        }

        bool pasteHadWidgets{false};
        from_xml_string_to_buffer(pTextView->get_buffer(), xmlStr, &pasteHadWidgets);
        pTextView->scroll_to(pTextView->get_buffer()->get_insert());

        if (pBridge && pBridge->isActive()) {
            pBridge->endPaste();
            pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
        }
    }
    catch (const std::exception& ex) {
        spdlog::warn("html clipboard parse failed for target '{}': {}", selection_data.get_target(), ex.what());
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
        // Screenshots have more pixels than the units GTK uses for sizes when the
        // screen has a scale: twice as many at 200%, a third more at 133%. The
        // current text zoom enlarges the image as well. Show the image in the size
        // that the captured area had on the screen, and keep all its pixels.
        Glib::RefPtr<Gdk::Pixbuf> pastePixbuf = rPixbuf->copy();
        const double pixelsPerUnit = std::max(1., CtMiscUtil::get_screen_capture_scale(*pTextView)) *
                                     _pCtMainWin->get_rt_zoom_scale_factor();
        const int displayWidth = std::max(1, (int)std::round(pastePixbuf->get_width() / pixelsPerUnit));
        const int displayHeight = std::max(1, (int)std::round(pastePixbuf->get_height() / pixelsPerUnit));

        auto pBridge = _pCtMainWin->get_command_bridge();

        // Rich cell: image_insert_png handles undo tracking internally via
        // commitRichCellFormatChange.  Calling beginPaste/endPaste would clear
        // the rich-cell tracking state before image_insert_png can use it.
        if (pBridge && pBridge->isActive() && pBridge->isTrackingRichCell()) {
            Glib::ustring link = "";
            _pCtMainWin->get_ct_actions()->image_insert_png(
                pTextView->get_buffer()->get_insert()->get_iter(), pastePixbuf, link, "", displayWidth, displayHeight);
            pTextView->scroll_to(pTextView->get_buffer()->get_insert());
            return;
        }

        // Standard paste path (main editor or codebox)
        if (pBridge && pBridge->isActive()) {
            pBridge->endTextEditSession();  // Save any pending text as its own undo command
            pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id());
        }

        Glib::ustring link = "";
        _pCtMainWin->get_ct_actions()->image_insert_png(pTextView->get_buffer()->get_insert()->get_iter(), pastePixbuf, link, "", displayWidth, displayHeight);

        // End paste operation for command tracking
        if (pBridge && pBridge->isActive()) {
            pBridge->endPaste();
            pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
        }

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

    // Begin paste operation for command tracking
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id());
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

    // End paste operation for command tracking
    if (pBridge && pBridge->isActive()) {
        pBridge->endPaste();
        pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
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
    if (uri_content.empty()) {
        uri_content = selection_data.get_data_as_string();
        CtStrUtil::convert_if_not_utf8(uri_content, false/*sanitise*/);
    }
    uri_content = str::sanitize_bad_symbols(uri_content);

    // Begin paste operation for command tracking
    auto pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge && pBridge->isActive()) {
        pBridge->endTextEditSession();
        pBridge->beginPaste(_pCtMainWin->curr_tree_iter().get_node_id());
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
        pTextBuffer->insert(pTextBuffer->get_insert()->get_iter(), uri_content);
    }
    else {
        std::vector<Glib::ustring> uri_list = selection_data.get_uris();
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

    // End paste operation for command tracking
    if (pBridge && pBridge->isActive()) {
        pBridge->endPaste();
        pBridge->beginTextEditSession(_pCtMainWin->curr_tree_iter().get_node_id());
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
        // Command pattern handles state tracking automatically
    }
    pTextView->scroll_to(pTextView->get_buffer()->get_insert());
}

std::string Win32HtmlFormat::encode(std::string html_in)
{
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

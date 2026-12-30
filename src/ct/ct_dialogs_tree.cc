/*
 * ct_dialogs_tree.cc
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

#include "ct_dialogs.h"
#include "ct_main_win.h"
#include "ct_treestore.h"
#include "ct_image.h"

namespace {

Glib::RefPtr<Gdk::Pixbuf> _create_colour_swatch(const Gdk::RGBA& colour)
{
    auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, true, 8, 32, 20);
    const guint32 red = static_cast<guint32>(colour.get_red() * 255.0);
    const guint32 green = static_cast<guint32>(colour.get_green() * 255.0);
    const guint32 blue = static_cast<guint32>(colour.get_blue() * 255.0);
    pixbuf->fill((red << 24) | (green << 16) | (blue << 8) | 0xff);
    return pixbuf;
}

#if GTKMM_MAJOR_VERSION >= 4
int _run_dialog_blocking(Gtk::Dialog& dialog)
{
    int response = Gtk::ResponseType::NONE;
    auto loop = Glib::MainLoop::create(false);
    dialog.signal_response().connect([&](int resp) {
        response = resp;
        dialog.hide();
        if (loop->is_running()) {
            loop->quit();
        }
    });
    dialog.signal_hide().connect([&]() {
        if (loop->is_running()) {
            loop->quit();
        }
    });
    dialog.present();
    loop->run();
    return response;
}
#endif


size_t _calc_node_size(CtTreeIter treeIter)
{
    size_t totalBytes = 0;
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = treeIter.get_node_text_buffer();
    if (pTextBuffer) {
        totalBytes += pTextBuffer->get_text().bytes();
    }
    totalBytes += treeIter.get_node_name().bytes();
    totalBytes += treeIter.get_node_tags().bytes();
    for (auto* pWidget : treeIter.get_anchored_widgets_fast()) {
        switch (pWidget->get_type()) {
            case CtAnchWidgType::ImagePng:
                totalBytes += dynamic_cast<CtImagePng*>(pWidget)->get_raw_blob().size();
                break;
            case CtAnchWidgType::ImageEmbFile:
                totalBytes += dynamic_cast<CtImageEmbFile*>(pWidget)->get_raw_blob().size();
                break;
            case CtAnchWidgType::CodeBox:
                totalBytes += dynamic_cast<CtCodebox*>(pWidget)->get_text_content().bytes();
                break;
            case CtAnchWidgType::ImageLatex:
                totalBytes += dynamic_cast<CtImageLatex*>(pWidget)->get_latex_text().bytes();
                break;
            case CtAnchWidgType::TableHeavy:
            case CtAnchWidgType::TableLight:
            case CtAnchWidgType::TableRich: {
                auto* pTable = dynamic_cast<CtTableCommon*>(pWidget);
                for (size_t r = 0; r < pTable->get_num_rows(); ++r) {
                    for (size_t c = 0; c < pTable->get_num_columns(); ++c) {
                        auto* pCell = pTable->getCellAt(r, c);
                        if (pCell) totalBytes += pCell->get_text_content().bytes();
                    }
                }
                break;
            }
            default:
                break;
        }
    }
    return totalBytes;
}

size_t _calc_subtree_size(CtTreeIter treeIter)
{
    size_t totalBytes = _calc_node_size(treeIter);
    CtTreeIter child = treeIter.first_child();
    while (child) {
        totalBytes += _calc_subtree_size(child);
        ++child;
    }
    return totalBytes;
}

Glib::ustring _format_size(size_t bytes)
{
    if (bytes < 1024) {
        return std::to_string(bytes) + " B";
    }
    else if (bytes < 1024 * 1024) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%.1f KB", bytes / 1024.0);
        return buf;
    }
    else {
        char buf[32];
        snprintf(buf, sizeof(buf), "%.1f MB", bytes / (1024.0 * 1024.0));
        return buf;
    }
}

struct ImageStats {
    int total{0};
    int scanned{0};
};

void _calc_node_image_stats(CtTreeIter treeIter, ImageStats& stats)
{
    for (auto* pWidget : treeIter.get_anchored_widgets_fast()) {
        if (pWidget->get_type() == CtAnchWidgType::ImagePng) {
            ++stats.total;
            if (not dynamic_cast<CtImagePng*>(pWidget)->get_ocr_boxes().empty()) {
                ++stats.scanned;
            }
        }
    }
}

void _calc_subtree_image_stats(CtTreeIter treeIter, ImageStats& stats)
{
    _calc_node_image_stats(treeIter, stats);
    CtTreeIter child = treeIter.first_child();
    while (child) {
        _calc_subtree_image_stats(child, stats);
        ++child;
    }
}

} // anonymous namespace

bool CtDialogs::node_prop_dialog(const Glib::ustring &title,
                                 CtMainWin* pCtMainWin,
                                 CtNodeData& nodeData,
                                 const std::set<Glib::ustring>& tags_set)
{
#if GTKMM_MAJOR_VERSION >= 4
    CtConfig* pCtConfig = pCtMainWin->get_ct_config();
    Gtk::Dialog dialog{title, *pCtMainWin, true/*modal*/, true/*use_header_bar*/};
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_response(Gtk::ResponseType::ACCEPT);
    dialog.set_default_size(300, -1);

    auto name_entry = Gtk::manage(new Gtk::Entry{});
    name_entry->set_text(nodeData.name);

    auto grid_icons = Gtk::manage(new Gtk::Grid{});
    grid_icons->set_row_spacing(0);
    grid_icons->set_column_spacing(0);
    grid_icons->set_row_homogeneous(true);

    auto is_bold_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Bold")});
    is_bold_checkbutton->set_active(nodeData.isBold);
    auto is_italic_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Italic")});
    is_italic_checkbutton->set_active(nodeData.isItalic);
    auto is_underline_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Underline")});
    is_underline_checkbutton->set_active(nodeData.isUnderline);
    auto is_strikethrough_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Strikethrough")});
    is_strikethrough_checkbutton->set_active(nodeData.isStrikethrough);

    auto fg_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Use Selected Color")});
    fg_checkbutton->set_active(not nodeData.foregroundRgb24.empty());
    Glib::ustring real_fg = not nodeData.foregroundRgb24.empty() ? nodeData.foregroundRgb24 : (not pCtConfig->currColour_nn.empty() ? pCtConfig->currColour_nn.c_str() : "red");
    Gdk::RGBA selected_colour{real_fg};
    auto fg_colorbutton = Gtk::manage(new Gtk::Button{});
    auto fg_colour_swatch = Gtk::manage(new Gtk::Image{_create_colour_swatch(selected_colour)});
    fg_colorbutton->set_child(*fg_colour_swatch);
    fg_colorbutton->set_size_request(44, 30);
    fg_colorbutton->set_sensitive(not nodeData.foregroundRgb24.empty());

    auto c_icon_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Use Selected Icon")});
    c_icon_checkbutton->set_active(nodeData.customIconId > 0 and nodeData.customIconId < CtStockIcon::size());
    auto c_icon_button = Gtk::manage(new Gtk::Button{});
    int currCustomIconId = c_icon_checkbutton->get_active() ? nodeData.customIconId : pCtConfig->lastIconSel;
    c_icon_button->set_child(*pCtMainWin->new_managed_image_from_stock(CtStockIcon::at(currCustomIconId), static_cast<Gtk::BuiltinIconSize>(GTK_ICON_SIZE_NORMAL)));
    c_icon_button->set_sensitive(c_icon_checkbutton->get_active());

    grid_icons->attach(*fg_checkbutton, 0, 1, 1, 1);
    grid_icons->attach(*fg_colorbutton, 1, 1, 1, 1);
    grid_icons->attach(*c_icon_checkbutton, 0, 2, 1, 1);
    grid_icons->attach(*c_icon_button, 1, 2, 1, 1);

    auto format_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL});
    format_hbox->set_spacing(8);
    format_hbox->append(*is_bold_checkbutton);
    format_hbox->append(*is_italic_checkbutton);
    format_hbox->append(*is_underline_checkbutton);
    format_hbox->append(*is_strikethrough_checkbutton);

    auto name_vbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::VERTICAL});
    name_vbox->append(*name_entry);
    name_vbox->append(*format_hbox);
    name_vbox->append(*grid_icons);
    auto name_frame = Gtk::manage(new Gtk::Frame{Glib::ustring{"<b>"} + _("Node Name") + "</b>"});
    dynamic_cast<Gtk::Label*>(name_frame->get_label_widget())->set_use_markup(true);
    name_frame->set_child(*name_vbox);

    auto radiobutton_rich_text = Gtk::manage(new Gtk::CheckButton{_("Rich Text")});
    auto radiobutton_plain_text = Gtk::manage(new Gtk::CheckButton{_("Plain Text")});
    radiobutton_plain_text->set_group(*radiobutton_rich_text);
    auto radiobutton_auto_syntax_highl = Gtk::manage(new Gtk::CheckButton{_("Automatic Syntax Highlighting")});
    radiobutton_auto_syntax_highl->set_group(*radiobutton_rich_text);
    auto button_prog_lang = Gtk::manage(new Gtk::Button{});
    std::string syntax_hl_id = nodeData.syntax;
    if (CtConst::RICH_TEXT_ID == nodeData.syntax or CtConst::PLAIN_TEXT_ID == nodeData.syntax) {
        syntax_hl_id = pCtConfig->autoSynHighl;
    }
    button_prog_lang->set_label(syntax_hl_id);
    if (CtConst::RICH_TEXT_ID == nodeData.syntax) {
        radiobutton_rich_text->set_active(true);
        button_prog_lang->set_sensitive(false);
    }
    else if (CtConst::PLAIN_TEXT_ID == nodeData.syntax) {
        radiobutton_plain_text->set_active(true);
        button_prog_lang->set_sensitive(false);
    }
    else {
        radiobutton_auto_syntax_highl->set_active(true);
    }
    auto type_vbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::VERTICAL});
    type_vbox->append(*radiobutton_rich_text);
    type_vbox->append(*radiobutton_plain_text);
    type_vbox->append(*radiobutton_auto_syntax_highl);
    type_vbox->append(*button_prog_lang);
    auto type_frame = Gtk::manage(new Gtk::Frame{Glib::ustring{"<b>"} + _("Node Type") + "</b>"});
    dynamic_cast<Gtk::Label*>(type_frame->get_label_widget())->set_use_markup(true);
    type_frame->set_child(*type_vbox);
    type_frame->set_sensitive(not nodeData.isReadOnly);

    auto tags_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 2});
    auto tags_entry = Gtk::manage(new Gtk::Entry{});
    tags_entry->set_text(nodeData.tags);
    auto button_browse_tags = Gtk::manage(new Gtk::Button{});
    button_browse_tags->set_icon_name("ct_find");
    button_browse_tags->set_sensitive(not tags_set.empty());
    tags_hbox->append(*tags_entry);
    tags_hbox->append(*button_browse_tags);
    auto tags_frame = Gtk::manage(new Gtk::Frame{Glib::ustring{"<b>"} + _("Tags for Searching") + "</b>"});
    dynamic_cast<Gtk::Label*>(tags_frame->get_label_widget())->set_use_markup(true);
    tags_frame->set_child(*tags_hbox);

    auto excl_label = Gtk::manage(new Gtk::Label{_("Exclude from Searches")});
    auto excl_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 2});
    excl_hbox->set_margin_start(5);
    auto excl_me_checkbutton = Gtk::manage(new Gtk::CheckButton{_("This Node")});
    excl_me_checkbutton->set_active(nodeData.excludeMeFromSearch);
    auto excl_ch_checkbutton = Gtk::manage(new Gtk::CheckButton{_("The Subnodes")});
    excl_ch_checkbutton->set_active(nodeData.excludeChildrenFromSearch);
    excl_hbox->append(*excl_label);
    excl_hbox->append(*excl_me_checkbutton);
    excl_hbox->append(*excl_ch_checkbutton);

    auto agent_label = Gtk::manage(new Gtk::Label{_("Hide from AI Agents")});
    auto agent_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 2});
    agent_hbox->set_margin_start(5);
    auto agent_me_checkbutton = Gtk::manage(new Gtk::CheckButton{_("This Node")});
    agent_me_checkbutton->set_active(nodeData.hideMeFromAgent);
    auto agent_ch_checkbutton = Gtk::manage(new Gtk::CheckButton{_("The Subnodes")});
    agent_ch_checkbutton->set_active(nodeData.hideChildrenFromAgent);
    agent_hbox->append(*agent_label);
    agent_hbox->append(*agent_me_checkbutton);
    agent_hbox->append(*agent_ch_checkbutton);

    auto ro_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Read Only")});
    ro_checkbutton->set_active(nodeData.isReadOnly);

    Glib::ustring id_str = Glib::ustring{_("Unique Id")} + ": " + std::to_string(nodeData.nodeId);
    CtSharedNodesMap shared_nodes_map;
    if (pCtMainWin->get_tree_store().populate_shared_nodes_map(shared_nodes_map) > 0u) {
        for (auto& currPair : shared_nodes_map) {
            if (nodeData.nodeId == currPair.first or nodeData.sharedNodesMasterId == currPair.first) {
                id_str += CtConst::CHAR_NEWLINE + _("Shared Nodes Group") + ": " + std::to_string(currPair.first);
                for (const gint64 nodeId : currPair.second) {
                    id_str += ", " + std::to_string(nodeId);
                }
                break;
            }
        }
    }
    auto id_label = Gtk::manage(new Gtk::Label{id_str});
    id_label->set_xalign(0.0);
    id_label->set_margin_start(3);
    id_label->set_margin_end(3);

    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->set_spacing(5);
    pContentArea->append(*name_frame);
    pContentArea->append(*type_frame);
    pContentArea->append(*tags_frame);
    pContentArea->append(*excl_hbox);
    pContentArea->append(*agent_hbox);
    pContentArea->append(*ro_checkbutton);
    pContentArea->append(*id_label);
    name_entry->grab_focus();

    button_prog_lang->signal_clicked().connect([&dialog, pCtMainWin, button_prog_lang]() {
        auto rItemStore = CtChooseDialogListStore::create();
        unsigned pathSelectIdx{0};
        unsigned pathCurrIdx{0};
        const auto currSyntaxHighl = button_prog_lang->get_label();
        const gchar* const* pLanguageIDs = gtk_source_language_manager_get_language_ids(pCtMainWin->get_language_manager());
        for (auto pLang = pLanguageIDs; *pLang; ++pLang) {
            rItemStore->add_row(pCtMainWin->get_code_icon_name(*pLang), "", *pLang);
            if (*pLang == currSyntaxHighl) {
                pathSelectIdx = pathCurrIdx;
            }
            ++pathCurrIdx;
        }
        const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog,
                                                                                 _("Automatic Syntax Highlighting"),
                                                                                 rItemStore,
                                                                                 nullptr,
                                                                                 std::to_string(pathSelectIdx),
                                                                                 std::make_pair(200, pCtMainWin->get_ct_config()->winRect[3]));
        if (treeIter) {
            const Glib::ustring syntax_hl_id = treeIter->get_value(rItemStore->columns.desc);
            button_prog_lang->set_label(syntax_hl_id);
        }
    });
    radiobutton_auto_syntax_highl->signal_toggled().connect([radiobutton_auto_syntax_highl, button_prog_lang]() {
        button_prog_lang->set_sensitive(radiobutton_auto_syntax_highl->get_active());
    });
    button_browse_tags->signal_clicked().connect([&dialog, tags_entry, &tags_set]() {
        auto itemStore = CtChooseDialogListStore::create();
        for (const auto& tag : tags_set) {
            itemStore->add_row("", "", tag);
        }
        const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog, _("Choose Existing Tag"), itemStore, _("Tag Name"));
        if (treeIter) {
            std::string cur_tag = tags_entry->get_text();
            if (str::endswith(cur_tag, CtConst::CHAR_SPACE)) {
                tags_entry->set_text(cur_tag + treeIter->get_value(itemStore->columns.desc));
            }
            else {
                tags_entry->set_text(cur_tag + CtConst::CHAR_SPACE + treeIter->get_value(itemStore->columns.desc));
            }
        }
    });
    ro_checkbutton->signal_toggled().connect([ro_checkbutton, type_frame]() {
        type_frame->set_sensitive(not ro_checkbutton->get_active());
    });
    fg_checkbutton->signal_toggled().connect([fg_colorbutton, fg_checkbutton]() {
        fg_colorbutton->set_sensitive(fg_checkbutton->get_active());
    });
    fg_colorbutton->signal_clicked().connect([pCtMainWin, fg_colour_swatch, &selected_colour](){
        Glib::ustring ret_colour = selected_colour.to_string();
        CtDialogs::CtPickDlgState res{CtDialogs::CtPickDlgState::CALL_AGAIN};
        while (CtDialogs::CtPickDlgState::CALL_AGAIN == res) {
            res = CtDialogs::colour_pick_dialog(pCtMainWin, _("Pick a Color"), ret_colour, false/*allow_remove_colour*/);
        }
        if (CtPickDlgState::SELECTED == res) {
            selected_colour = Gdk::RGBA{ret_colour};
            fg_colour_swatch->set(_create_colour_swatch(selected_colour));
        }
    });
    c_icon_checkbutton->signal_toggled().connect([c_icon_checkbutton, c_icon_button, &nodeData, &currCustomIconId]() {
        const bool custom_icon_active = c_icon_checkbutton->get_active();
        c_icon_button->set_sensitive(custom_icon_active);
        nodeData.customIconId = custom_icon_active ? currCustomIconId : 0;
    });
    c_icon_button->signal_clicked().connect([&dialog, pCtMainWin, c_icon_button, &nodeData, &currCustomIconId]() {
        auto itemStore = CtChooseDialogListStore::create();
        int pathCurrIdx{0};
        int pathSelectIdx{0};
        for (const auto i : CtConst::NODE_CUSTOM_ICONS_ORDERED) {
            itemStore->add_row(CtStockIcon::at(i), std::to_string(i), "");
            if (static_cast<int>(nodeData.customIconId) == i) {
                pathSelectIdx = pathCurrIdx;
            }
            ++pathCurrIdx;
        }
        const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog,
                                                                                 _("Select Node Icon"),
                                                                                 itemStore,
                                                                                 nullptr,
                                                                                 std::to_string(pathSelectIdx),
                                                                                 std::make_pair(200, pCtMainWin->get_ct_config()->winRect[3]));
        if (treeIter) {
            nodeData.customIconId = static_cast<guint32>(std::stoi(treeIter->get_value(itemStore->columns.key)));
            currCustomIconId = nodeData.customIconId;
            c_icon_button->set_label("");
            c_icon_button->set_child(*pCtMainWin->new_managed_image_from_stock(treeIter->get_value(itemStore->columns.stock_id), static_cast<Gtk::BuiltinIconSize>(GTK_ICON_SIZE_NORMAL)));
        }
    });

    if (_run_dialog_blocking(dialog) != Gtk::ResponseType::ACCEPT) {
        return false;
    }

    nodeData.name = str::trim(name_entry->get_text());
    nodeData.name = str::replace(nodeData.name, "\r", "");
    nodeData.name = str::replace(nodeData.name, "\n", "");
    nodeData.name = str::replace(nodeData.name, "\t", " ");
    if (nodeData.name.empty()) {
        nodeData.name = CtConst::CHAR_QUESTION;
    }
    if (radiobutton_rich_text->get_active()) {
        nodeData.syntax = CtConst::RICH_TEXT_ID;
    }
    else if (radiobutton_plain_text->get_active()) {
        nodeData.syntax = CtConst::PLAIN_TEXT_ID;
    }
    else {
        nodeData.syntax = button_prog_lang->get_label();
        pCtConfig->autoSynHighl = nodeData.syntax;
    }
    nodeData.tags = tags_entry->get_text();
    nodeData.isReadOnly = ro_checkbutton->get_active();
    nodeData.excludeMeFromSearch = excl_me_checkbutton->get_active();
    nodeData.excludeChildrenFromSearch = excl_ch_checkbutton->get_active();
    nodeData.hideMeFromAgent = agent_me_checkbutton->get_active();
    nodeData.hideChildrenFromAgent = agent_ch_checkbutton->get_active();
    if (c_icon_checkbutton->get_active()) {
        pCtConfig->lastIconSel = nodeData.customIconId;
    }
    nodeData.isBold = is_bold_checkbutton->get_active();
    nodeData.isItalic = is_italic_checkbutton->get_active();
    nodeData.isUnderline = is_underline_checkbutton->get_active();
    nodeData.isStrikethrough = is_strikethrough_checkbutton->get_active();
    if (fg_checkbutton->get_active()) {
        nodeData.foregroundRgb24 = CtRgbUtil::get_rgb24str_from_str_any(selected_colour.to_string());
        pCtConfig->currColour_nn = nodeData.foregroundRgb24;
    }
    else {
        nodeData.foregroundRgb24.clear();
    }
    return true;
#else
    CtConfig* pCtConfig = pCtMainWin->get_ct_config();
    Gtk::Dialog dialog = Gtk::Dialog{title,
                                     *pCtMainWin,
                                     Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};

    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);

    dialog.set_default_size(300, -1);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    auto name_entry = Gtk::manage(new Gtk::Entry);
    name_entry->set_text(nodeData.name);

    auto grid_icons = Gtk::manage(new Gtk::Grid{});
    grid_icons->set_row_spacing(0);
    grid_icons->set_column_spacing(0);
    grid_icons->set_row_homogeneous(true);

    auto is_bold_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Bold")});
    is_bold_checkbutton->set_active(nodeData.isBold);

    auto is_italic_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Italic")});
    is_italic_checkbutton->set_active(nodeData.isItalic);
    auto is_underline_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Underline")});
    is_underline_checkbutton->set_active(nodeData.isUnderline);
    auto is_strikethrough_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Strikethrough")});
    is_strikethrough_checkbutton->set_active(nodeData.isStrikethrough);

    auto fg_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Use Selected Color")});
    fg_checkbutton->set_active(not nodeData.foregroundRgb24.empty());
    Glib::ustring real_fg = not nodeData.foregroundRgb24.empty() ? nodeData.foregroundRgb24 : (not pCtConfig->currColour_nn.empty() ? pCtConfig->currColour_nn.c_str() : "red");
    Gdk::RGBA selected_colour{real_fg};
    auto fg_colorbutton = Gtk::manage(new Gtk::Button);
    auto fg_colour_swatch = Gtk::manage(new Gtk::Image{_create_colour_swatch(selected_colour)});
    fg_colorbutton->set_image(*fg_colour_swatch);
    fg_colorbutton->set_size_request(44, 30);
    fg_colorbutton->set_sensitive(not nodeData.foregroundRgb24.empty());

    auto c_icon_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Use Selected Icon")});
    c_icon_checkbutton->set_active(nodeData.customIconId > 0 and nodeData.customIconId < CtStockIcon::size());
    auto c_icon_button = Gtk::manage(new Gtk::Button);
    int currCustomIconId = c_icon_checkbutton->get_active() ? nodeData.customIconId : pCtConfig->lastIconSel;
    c_icon_button->set_image(*pCtMainWin->new_managed_image_from_stock(CtStockIcon::at(currCustomIconId), Gtk::ICON_SIZE_BUTTON));
    c_icon_button->set_sensitive(c_icon_checkbutton->get_active());

    grid_icons->attach(*fg_checkbutton, 0, 1, 1, 1);
    grid_icons->attach(*fg_colorbutton, 1, 1, 1, 1);
    grid_icons->attach(*c_icon_checkbutton, 0, 2, 1, 1);
    grid_icons->attach(*c_icon_button, 1, 2, 1, 1);

    auto format_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
    format_hbox->set_spacing(8);
    format_hbox->pack_start(*is_bold_checkbutton, false, false);
    format_hbox->pack_start(*is_italic_checkbutton, false, false);
    format_hbox->pack_start(*is_underline_checkbutton, false, false);
    format_hbox->pack_start(*is_strikethrough_checkbutton, false, false);

    auto name_vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL});
    name_vbox->pack_start(*name_entry);
    name_vbox->pack_start(*format_hbox);
    name_vbox->pack_start(*grid_icons);
    auto name_frame = Gtk::manage(new Gtk::Frame{Glib::ustring{"<b>"}+_("Node Name")+"</b>"});
    dynamic_cast<Gtk::Label*>(name_frame->get_label_widget())->set_use_markup(true);
    name_frame->set_shadow_type(Gtk::SHADOW_NONE);
    name_frame->add(*name_vbox);
    auto radiobutton_rich_text = Gtk::manage(new Gtk::RadioButton{_("Rich Text")});
    Gtk::RadioButton::Group rbGroup = radiobutton_rich_text->get_group();
    auto radiobutton_plain_text = Gtk::manage(new Gtk::RadioButton{rbGroup, _("Plain Text")});
    auto radiobutton_auto_syntax_highl = Gtk::manage(new Gtk::RadioButton{rbGroup, _("Automatic Syntax Highlighting")});
    auto button_prog_lang = Gtk::manage(new Gtk::Button);
    std::string syntax_hl_id = nodeData.syntax;
    if (CtConst::RICH_TEXT_ID == nodeData.syntax or CtConst::PLAIN_TEXT_ID == nodeData.syntax) {
        syntax_hl_id = pCtConfig->autoSynHighl;
    }
    std::string stock_id = pCtMainWin->get_code_icon_name(syntax_hl_id);
    button_prog_lang->set_label(syntax_hl_id);
    button_prog_lang->set_image(*pCtMainWin->new_managed_image_from_stock(stock_id, Gtk::ICON_SIZE_MENU));
    if (CtConst::RICH_TEXT_ID == nodeData.syntax) {
        radiobutton_rich_text->set_active(true);
        button_prog_lang->set_sensitive(false);
    }
    else if (CtConst::PLAIN_TEXT_ID == nodeData.syntax) {
        radiobutton_plain_text->set_active(true);
        button_prog_lang->set_sensitive(false);
    }
    else {
        radiobutton_auto_syntax_highl->set_active(true);
    }
    auto type_vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL});
    type_vbox->pack_start(*radiobutton_rich_text);
    type_vbox->pack_start(*radiobutton_plain_text);
    type_vbox->pack_start(*radiobutton_auto_syntax_highl);
    type_vbox->pack_start(*button_prog_lang);
    auto type_frame = Gtk::manage(new Gtk::Frame{Glib::ustring{"<b>"}+_("Node Type")+"</b>"});
    dynamic_cast<Gtk::Label*>(type_frame->get_label_widget())->set_use_markup(true);
    type_frame->set_shadow_type(Gtk::SHADOW_NONE);
    type_frame->add(*type_vbox);
    type_frame->set_sensitive(not nodeData.isReadOnly);

    auto tags_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 2/*spacing*/});
    auto tags_entry = Gtk::manage(new Gtk::Entry);
    tags_entry->set_text(nodeData.tags);
    auto button_browse_tags = Gtk::manage(new Gtk::Button);
    button_browse_tags->set_image(*pCtMainWin->new_managed_image_from_stock("ct_find", Gtk::ICON_SIZE_BUTTON));
    button_browse_tags->set_sensitive(not tags_set.empty());
    tags_hbox->pack_start(*tags_entry);
    tags_hbox->pack_start(*button_browse_tags, false, false);
    auto tags_frame = Gtk::manage(new Gtk::Frame{Glib::ustring{"<b>"}+_("Tags for Searching")+"</b>"});
    dynamic_cast<Gtk::Label*>(tags_frame->get_label_widget())->set_use_markup(true);
    tags_frame->set_shadow_type(Gtk::SHADOW_NONE);
    tags_frame->add(*tags_hbox);

    auto excl_label = Gtk::manage(new Gtk::Label{_("Exclude from Searches")});
    auto excl_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 2/*spacing*/});
    excl_hbox->set_margin_start(5);
    auto excl_me_checkbutton = Gtk::manage(new Gtk::CheckButton{_("This Node")});
    excl_me_checkbutton->set_active(nodeData.excludeMeFromSearch);
    auto excl_ch_checkbutton = Gtk::manage(new Gtk::CheckButton{_("The Subnodes")});
    excl_ch_checkbutton->set_active(nodeData.excludeChildrenFromSearch);
    excl_hbox->pack_start(*excl_label);
    excl_hbox->pack_start(*excl_me_checkbutton);
    excl_hbox->pack_start(*excl_ch_checkbutton);

    auto agent_label = Gtk::manage(new Gtk::Label{_("Hide from AI Agents")});
    auto agent_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 2/*spacing*/});
    agent_hbox->set_margin_start(5);
    auto agent_me_checkbutton = Gtk::manage(new Gtk::CheckButton{_("This Node")});
    agent_me_checkbutton->set_active(nodeData.hideMeFromAgent);
    auto agent_ch_checkbutton = Gtk::manage(new Gtk::CheckButton{_("The Subnodes")});
    agent_ch_checkbutton->set_active(nodeData.hideChildrenFromAgent);
    agent_hbox->pack_start(*agent_label);
    agent_hbox->pack_start(*agent_me_checkbutton);
    agent_hbox->pack_start(*agent_ch_checkbutton);

    auto ro_wrap_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 5});
    auto ro_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Read Only")});
    ro_checkbutton->set_active(nodeData.isReadOnly);
    auto wrap_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Wrap Lines")});
    wrap_checkbutton->set_active(nodeData.lineWrap);
    ro_wrap_hbox->pack_start(*ro_checkbutton, false, false);
    ro_wrap_hbox->pack_start(*wrap_checkbutton, false, false);

    // Protection state is shown, not edited: it is changed from the
    // Tree -> Password Protection menu, which asks for the password.
    CtProtectedAreas& protectedAreas = pCtMainWin->get_protected_areas();
    if (protectedAreas.is_protected_root(nodeData.nodeId)) {
        const bool isUnlocked = protectedAreas.is_unlocked(nodeData.nodeId);
        auto protected_label = Gtk::manage(new Gtk::Label{});
        protected_label->set_markup(Glib::ustring{"<b>"} +
            (isUnlocked ? _("Password Protected (unlocked)") : _("Password Protected (locked)")) + "</b>");
        protected_label->set_margin_start(10);
        auto protected_image = pCtMainWin->new_managed_image_from_stock(isUnlocked ? "ct_keys" : "ct_shield",
                                                                       Gtk::ICON_SIZE_BUTTON);
        ro_wrap_hbox->pack_start(*protected_image, false, false);
        ro_wrap_hbox->pack_start(*protected_label, false, false);
    }
    else {
        const gint64 enclosingAreaId = protectedAreas.enclosing_area_id(
            pCtMainWin->get_tree_store().get_node_from_node_id(nodeData.nodeId));
        if (0 != enclosingAreaId) {
            const Glib::ustring areaName = pCtMainWin->get_tree_store().get_node_name_from_node_id(enclosingAreaId);
            auto inside_label = Gtk::manage(new Gtk::Label{});
            inside_label->set_markup(str::format(_("Inside the protected area '%s'"), areaName.raw()));
            inside_label->set_margin_start(10);
            ro_wrap_hbox->pack_start(*inside_label, false, false);
        }
    }

    Glib::ustring id_str = Glib::ustring{_("Unique Id")} + ": " + std::to_string(nodeData.nodeId);
    CtTreeIter currIter = pCtMainWin->get_tree_store().get_node_from_node_id(nodeData.nodeId);
    bool hasCurrIter = static_cast<bool>(currIter);
    if (hasCurrIter) {
        id_str += Glib::ustring{"  —  "} + _("Total Size") + _(": ") + _("…");
        id_str += CtConst::CHAR_NEWLINE + _("Images") + _(": ") + _("…");
    }
    CtSharedNodesMap shared_nodes_map;
    if (pCtMainWin->get_tree_store().populate_shared_nodes_map(shared_nodes_map) > 0u) {
        for (auto& currPair : shared_nodes_map) {
            if (nodeData.nodeId == currPair.first or
                nodeData.sharedNodesMasterId == currPair.first)
            {
                id_str += CtConst::CHAR_NEWLINE + _("Shared Nodes Group") + ": " + std::to_string(currPair.first);
                for (const gint64 nodeId : currPair.second) {
                    id_str += ", " + std::to_string(nodeId);
                }
                break;
            }
        }
    }
    auto id_label = Gtk::manage(new Gtk::Label{id_str});
    id_label->set_xalign(0.0);
    id_label->set_margin_start(3);
    id_label->set_margin_end(3);

    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->set_spacing(5);
    pContentArea->pack_start(*name_frame);
    pContentArea->pack_start(*type_frame);
    pContentArea->pack_start(*tags_frame);
    pContentArea->pack_start(*excl_hbox);
    pContentArea->pack_start(*agent_hbox);
    pContentArea->pack_start(*ro_wrap_hbox);
    pContentArea->pack_start(*id_label);
    pContentArea->show_all();
    name_entry->grab_focus();

    if (hasCurrIter) {
        Glib::signal_timeout().connect_once([id_label, currIter, &nodeData](){
            size_t subtreeSize = _calc_subtree_size(currIter);
            ImageStats imgStats;
            _calc_subtree_image_stats(currIter, imgStats);

            Glib::ustring updated = Glib::ustring{_("Unique Id")} + ": " + std::to_string(nodeData.nodeId);
            updated += Glib::ustring{"  —  "} + _("Total Size") + _(": ") + _format_size(subtreeSize);

            if (imgStats.total > 0) {
                updated += CtConst::CHAR_NEWLINE + _("Images") + _(": ") + std::to_string(imgStats.total);
                updated += Glib::ustring{"  —  "} + _("OCR Scanned") + _(": ")
                    + std::to_string(imgStats.scanned) + "/" + std::to_string(imgStats.total);
            }
            else {
                updated += CtConst::CHAR_NEWLINE + _("Images") + _(": ") + _("None");
            }

            Glib::ustring current = id_label->get_text();
            auto firstNewline = current.find('\n');
            if (firstNewline != Glib::ustring::npos) {
                auto secondNewline = current.find('\n', firstNewline + 1);
                Glib::ustring tail;
                if (secondNewline != Glib::ustring::npos) {
                    tail = current.substr(secondNewline);
                }
                updated += tail;
            }
            id_label->set_text(updated);
        }, 50);
    }

    button_prog_lang->signal_clicked().connect([&dialog, pCtMainWin, button_prog_lang](){
        auto rItemStore = CtChooseDialogListStore::create();
        unsigned pathSelectIdx{0};
        unsigned pathCurrIdx{0};
        const auto currSyntaxHighl = button_prog_lang->get_label();
        const gchar * const * pLanguageIDs = gtk_source_language_manager_get_language_ids(pCtMainWin->get_language_manager());
        for (auto pLang = pLanguageIDs; *pLang; ++pLang) {
            GtkSourceLanguage* pLanguage = gtk_source_language_manager_get_language(pCtMainWin->get_language_manager(), *pLang);
            if (pLanguage and gtk_source_language_get_hidden(pLanguage)) continue;
            rItemStore->add_row(pCtMainWin->get_code_icon_name(*pLang), "", *pLang);
            if (*pLang == currSyntaxHighl) {
                pathSelectIdx = pathCurrIdx;
            }
            ++pathCurrIdx;
        }
        const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog,
                                                                     _("Automatic Syntax Highlighting"),
                                                                     rItemStore,
                                                                     nullptr/*single_column_name*/,
                                                                     std::to_string(pathSelectIdx),
                                                                     std::make_pair(200, pCtMainWin->get_ct_config()->winRect[3]));
        if (treeIter) {
            const Glib::ustring syntax_hl_id = treeIter->get_value(rItemStore->columns.desc);
            const std::string stock_id = pCtMainWin->get_code_icon_name(syntax_hl_id);
            button_prog_lang->set_label(syntax_hl_id);
            button_prog_lang->set_image(*pCtMainWin->new_managed_image_from_stock(stock_id, Gtk::ICON_SIZE_MENU));
        }
    });
    radiobutton_auto_syntax_highl->signal_toggled().connect([radiobutton_auto_syntax_highl, button_prog_lang](){
       button_prog_lang->set_sensitive(radiobutton_auto_syntax_highl->get_active());
    });
    button_browse_tags->signal_clicked().connect([&dialog, tags_entry, &tags_set](){
        auto itemStore = CtChooseDialogListStore::create();
        for (const auto& tag : tags_set) {
            itemStore->add_row("", "", tag);
        }
        const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog, _("Choose Existing Tag"), itemStore, _("Tag Name"));
        if (treeIter) {
            std::string cur_tag = tags_entry->get_text();
            if  (str::endswith(cur_tag, CtConst::CHAR_SPACE)) {
                tags_entry->set_text(cur_tag + treeIter->get_value(itemStore->columns.desc));
            }
            else {
                tags_entry->set_text(cur_tag + CtConst::CHAR_SPACE + treeIter->get_value(itemStore->columns.desc));
            }
        }
    });
    ro_checkbutton->signal_toggled().connect([ro_checkbutton, type_frame](){
        type_frame->set_sensitive(not ro_checkbutton->get_active());
    });
    fg_checkbutton->signal_toggled().connect([fg_colorbutton, fg_checkbutton](){
        fg_colorbutton->set_sensitive(fg_checkbutton->get_active());
    });
    fg_colorbutton->signal_clicked().connect([pCtMainWin, fg_colour_swatch, &selected_colour](){
        Glib::ustring ret_colour = selected_colour.to_string();
        CtDialogs::CtPickDlgState res{CtDialogs::CtPickDlgState::CALL_AGAIN};
        while (CtDialogs::CtPickDlgState::CALL_AGAIN == res) {
            res = CtDialogs::colour_pick_dialog(pCtMainWin, _("Pick a Color"), ret_colour, false/*allow_remove_colour*/);
        }
        if (CtPickDlgState::SELECTED == res) {
            selected_colour = Gdk::RGBA{ret_colour};
            fg_colour_swatch->set(_create_colour_swatch(selected_colour));
        }
    });
    c_icon_checkbutton->signal_toggled().connect([c_icon_checkbutton, c_icon_button, &nodeData, &currCustomIconId](){
        const bool custom_icon_active = c_icon_checkbutton->get_active();
        c_icon_button->set_sensitive(custom_icon_active);
        if (custom_icon_active) {
            nodeData.customIconId = currCustomIconId;
        }
        else {
            nodeData.customIconId = 0;
        }
    });
    c_icon_button->signal_clicked().connect([&dialog, pCtMainWin, c_icon_button, &nodeData, &currCustomIconId](){
        auto itemStore = CtChooseDialogListStore::create();
        int pathCurrIdx{0};
        int pathSelectIdx{0};
        for (const auto i : CtConst::NODE_CUSTOM_ICONS_ORDERED) {
            itemStore->add_row(CtStockIcon::at(i), std::to_string(i), "");
            if (static_cast<int>(nodeData.customIconId) == i) {
                pathSelectIdx = pathCurrIdx;
            }
            ++pathCurrIdx;
        }
        const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog,
                                                                     _("Select Node Icon"),
                                                                     itemStore,
                                                                     nullptr/*single_column_name*/,
                                                                     std::to_string(pathSelectIdx),
                                                                     std::make_pair(200, pCtMainWin->get_ct_config()->winRect[3]));
        if (treeIter) {
            nodeData.customIconId = static_cast<guint32>(std::stoi(treeIter->get_value(itemStore->columns.key)));
            currCustomIconId = nodeData.customIconId;
            c_icon_button->set_label("");
            c_icon_button->property_always_show_image() = true; // to fix not showing image on Win32
            c_icon_button->set_image(*pCtMainWin->new_managed_image_from_stock(treeIter->get_value(itemStore->columns.stock_id), Gtk::ICON_SIZE_BUTTON));
        }
    });
    auto on_key_press_dialog = [&](GdkEventKey* pEventKey)->bool{
        if (GDK_KEY_Return == pEventKey->keyval or GDK_KEY_KP_Enter == pEventKey->keyval) {
            Gtk::Button* pButton = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_ACCEPT));
            pButton->grab_focus();
            pButton->clicked();
            return true;
        }
        if (GDK_KEY_Escape == pEventKey->keyval) {
            Gtk::Button* pButton = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_REJECT));
            pButton->grab_focus();
            pButton->clicked();
            return true;
        }
        return false;
    };
    dialog.signal_key_press_event().connect(on_key_press_dialog, false/*call me before other*/);

    if (dialog.run() != Gtk::RESPONSE_ACCEPT) {
        return false;
    }

    nodeData.name = str::trim(name_entry->get_text());
    nodeData.name = str::replace(nodeData.name, "\r", ""); // the given name can contain \r and \n as a result
    nodeData.name = str::replace(nodeData.name, "\n", ""); // of a copy & paste
    nodeData.name = str::replace(nodeData.name, "\t", " ");

    if (nodeData.name.empty()) {
        nodeData.name = CtConst::CHAR_QUESTION;
    }
    if (radiobutton_rich_text->get_active()) {
        nodeData.syntax = CtConst::RICH_TEXT_ID;
    }
    else if (radiobutton_plain_text->get_active()) {
        nodeData.syntax = CtConst::PLAIN_TEXT_ID;
    }
    else {
        nodeData.syntax = button_prog_lang->get_label();
        pCtConfig->autoSynHighl = nodeData.syntax;
    }
    nodeData.tags = tags_entry->get_text();
    nodeData.isReadOnly = ro_checkbutton->get_active();
    nodeData.lineWrap = wrap_checkbutton->get_active();
    nodeData.excludeMeFromSearch = excl_me_checkbutton->get_active();
    nodeData.excludeChildrenFromSearch = excl_ch_checkbutton->get_active();
    nodeData.hideMeFromAgent = agent_me_checkbutton->get_active();
    nodeData.hideChildrenFromAgent = agent_ch_checkbutton->get_active();
    if (c_icon_checkbutton->get_active()) {
        pCtConfig->lastIconSel = nodeData.customIconId;
    }
    nodeData.isBold = is_bold_checkbutton->get_active();
    nodeData.isItalic = is_italic_checkbutton->get_active();
    nodeData.isUnderline = is_underline_checkbutton->get_active();
    nodeData.isStrikethrough = is_strikethrough_checkbutton->get_active();
    if (fg_checkbutton->get_active()) {
        nodeData.foregroundRgb24 = CtRgbUtil::get_rgb24str_from_str_any(selected_colour.to_string());
        pCtConfig->currColour_nn = nodeData.foregroundRgb24;
    }
    else {
        nodeData.foregroundRgb24.clear();
    }
    return true;
#endif
}

Gtk::TreeModel::iterator CtDialogs::choose_node_dialog(CtMainWin* pCtMainWin,
                                            Gtk::TreeView& parentTreeView,
                                            const Glib::ustring& title,
                                            CtTreeStore* pCtTreeStore,
                                            Gtk::TreeModel::iterator sel_tree_iter)
{
#if GTKMM_MAJOR_VERSION >= 4
    Gtk::Dialog dialog{title, *pCtMainWin, true/*modal*/, true/*use_header_bar*/};
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_size(600, 500);
    Gtk::TreeView treeview_2{pCtTreeStore->get_store()};
    treeview_2.set_headers_visible(false);
    treeview_2.set_search_column(1);
    treeview_2.append_column("", pCtTreeStore->get_columns().rColPixbuf);
    treeview_2.append_column("", pCtTreeStore->get_columns().colNodeName);
    Gtk::ScrolledWindow scrolledwindow;
    scrolledwindow.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    scrolledwindow.set_child(treeview_2);
    dialog.get_content_area()->append(scrolledwindow);

    std::string expanded_collapsed_string = pCtTreeStore->treeview_get_tree_expanded_collapsed_string(parentTreeView);
    pCtTreeStore->treeview_set_tree_expanded_collapsed_string(expanded_collapsed_string, treeview_2, pCtMainWin->get_ct_config()->nodesBookmExp);
    if (sel_tree_iter) {
        Gtk::TreePath sel_path = treeview_2.get_model()->get_path(sel_tree_iter);
        treeview_2.expand_to_path(sel_path);
        treeview_2.set_cursor(sel_path);
        treeview_2.scroll_to_row(sel_path);
    }

    return _run_dialog_blocking(dialog) == Gtk::ResponseType::ACCEPT ? treeview_2.get_selection()->get_selected() : Gtk::TreeModel::iterator{};
#else
    Gtk::Dialog dialog{title,
                       *pCtMainWin,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};

    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done");

    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.set_default_size(600, 500);
    Gtk::TreeView treeview_2{pCtTreeStore->get_store()};
    treeview_2.set_headers_visible(false);
    treeview_2.set_search_column(1);
    treeview_2.append_column("", pCtTreeStore->get_columns().rColPixbuf);
    treeview_2.append_column("", pCtTreeStore->get_columns().colNodeName);
    Gtk::ScrolledWindow scrolledwindow;
    scrolledwindow.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    scrolledwindow.add(treeview_2);
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->pack_start(scrolledwindow);

    auto expand_collapse_row = [&treeview_2](Gtk::TreePath path){
        if (treeview_2.row_expanded(path)) {
            treeview_2.collapse_row(path);
        }
        else {
            treeview_2.expand_row(path, false);
        }
    };

    treeview_2.signal_event().connect([&treeview_2, &expand_collapse_row](GdkEvent* event)->bool{
        bool retVal{false}; // propagate event
        if ( (event->type != GDK_BUTTON_PRESS) &&
             (event->type != GDK_2BUTTON_PRESS) &&
             (event->type != GDK_KEY_PRESS) )
        {
            // do nothing
        }
        else if ( (event->type == GDK_BUTTON_PRESS) &&
                  (event->button.button == 2) )
        {
            Gtk::TreePath path_at_click;
            if (treeview_2.get_path_at_pos((int)event->button.x, (int)event->button.y, path_at_click))
            {
                expand_collapse_row(path_at_click);
                retVal = true; // stop event
            }
        }
        else if ( (event->type == GDK_2BUTTON_PRESS) &&
                  (event->button.button == 1) )
        {
            if (treeview_2.get_selection()->get_selected()) {
                expand_collapse_row(treeview_2.get_model()->get_path(treeview_2.get_selection()->get_selected()));
                retVal = true; // stop event
            }
        }
        else if ( (event->type == GDK_KEY_PRESS) &&
                  (treeview_2.get_selection()->get_selected()) )
        {
            if (event->key.keyval == GDK_KEY_Left) {
                treeview_2.collapse_row(treeview_2.get_model()->get_path(treeview_2.get_selection()->get_selected()));
                retVal = true; // stop event
            }
            else if (event->key.keyval == GDK_KEY_Right) {
                treeview_2.expand_row(treeview_2.get_model()->get_path(treeview_2.get_selection()->get_selected()), false);
                retVal = true; // stop event
            }
        }
        return retVal;
    });

    pContentArea->show_all();
    std::string expanded_collapsed_string = pCtTreeStore->treeview_get_tree_expanded_collapsed_string(parentTreeView);
    pCtTreeStore->treeview_set_tree_expanded_collapsed_string(expanded_collapsed_string, treeview_2, pCtMainWin->get_ct_config()->nodesBookmExp);
    if (sel_tree_iter) {
        Gtk::TreePath sel_path = treeview_2.get_model()->get_path(sel_tree_iter);
        treeview_2.expand_to_path(sel_path);
        treeview_2.set_cursor(sel_path);
        treeview_2.scroll_to_row(sel_path);
    }

    return dialog.run() == Gtk::RESPONSE_ACCEPT ? treeview_2.get_selection()->get_selected() : Gtk::TreeModel::iterator{};
#endif
}

// Dialog to select between the Selected Node/Selected Node + Subnodes/All Tree
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
CtExporting CtDialogs::selnode_selnodeandsub_alltree_dialog(Gtk::Window& parent,
                                                            bool also_selection,
                                                            bool* last_include_node_name,
                                                            bool* last_new_node_page,
                                                            bool* last_index_in_page,
                                                            bool* last_single_file)
{
    Gtk::Dialog dialog{_("Involved Nodes"),
                       parent,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    dialog.set_transient_for(parent);

    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);

    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);

    auto radiobutton_selection = Gtk::RadioButton{_("Selected Text Only")};
    auto radiobutton_selnode = Gtk::RadioButton{_("Selected Node Only")};
    auto radiobutton_selnodeandsub = Gtk::RadioButton{_("Selected Node and Subnodes")};
    auto radiobutton_alltree = Gtk::RadioButton{_("All the Tree")};
    radiobutton_selnodeandsub.join_group(radiobutton_selnode);
    radiobutton_alltree.join_group(radiobutton_selnode);

    auto content_area = dialog.get_content_area();
    if (also_selection) {
        radiobutton_selection.join_group(radiobutton_selnode);
        content_area->pack_start(radiobutton_selection);
    }
    content_area->pack_start(radiobutton_selnode);
    content_area->pack_start(radiobutton_selnodeandsub);
    content_area->pack_start(radiobutton_alltree);

    auto separator_item_1 = Gtk::Separator();
    auto checkbutton_node_name = Gtk::CheckButton(_("Include Node Name"));
    if (last_include_node_name != nullptr) {
        checkbutton_node_name.set_active(*last_include_node_name);
        content_area->pack_start(separator_item_1);
        content_area->pack_start(checkbutton_node_name);
    }
    auto separator_item_2 = Gtk::Separator();
    auto checkbutton_index_in_page = Gtk::CheckButton(_("Links Tree in Every Page"));
    if (last_index_in_page != nullptr) {
        checkbutton_index_in_page.set_active(*last_index_in_page);
        content_area->pack_start(separator_item_2);
        content_area->pack_start(checkbutton_index_in_page);
    }
    auto checkbutton_new_node_page = Gtk::CheckButton(_("New Node in New Page"));
    if (last_new_node_page != nullptr) {
        checkbutton_new_node_page.set_active(*last_new_node_page);
        content_area->pack_start(checkbutton_new_node_page);
    }
    auto checkbutton_single_file = Gtk::CheckButton(_("Single File"));
    if (last_single_file != nullptr) {
        checkbutton_single_file.set_active(*last_single_file);
        content_area->pack_start(checkbutton_single_file);
    }
    content_area->show_all();
    const int response = dialog.run();

    if (last_include_node_name != nullptr) *last_include_node_name = checkbutton_node_name.get_active();
    if (last_index_in_page != nullptr) *last_index_in_page = checkbutton_index_in_page.get_active();
    if (last_new_node_page != nullptr) *last_new_node_page = checkbutton_new_node_page.get_active();
    if (last_single_file != nullptr) *last_single_file = checkbutton_single_file.get_active();

    if (response != Gtk::RESPONSE_ACCEPT) return CtExporting::NONESAVE;
    if (radiobutton_selnode.get_active()) return CtExporting::CURRENT_NODE;
    if (radiobutton_selnodeandsub.get_active()) return CtExporting::CURRENT_NODE_AND_SUBNODES;
    if (radiobutton_alltree.get_active()) return CtExporting::ALL_TREE;
    return CtExporting::SELECTED_TEXT;
}
#else
CtExporting CtDialogs::selnode_selnodeandsub_alltree_dialog(Gtk::Window& parent,
                                                            bool also_selection,
                                                            bool* last_include_node_name,
                                                            bool* last_new_node_page,
                                                            bool* last_index_in_page,
                                                            bool* last_single_file)
{
    Gtk::Dialog dialog{_("Involved Nodes"), parent, true/*modal*/, true/*use_header_bar*/};
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);

    auto radiobutton_selection = Gtk::CheckButton{_("Selected Text Only")};
    auto radiobutton_selnode = Gtk::CheckButton{_("Selected Node Only")};
    auto radiobutton_selnodeandsub = Gtk::CheckButton{_("Selected Node and Subnodes")};
    auto radiobutton_alltree = Gtk::CheckButton{_("All the Tree")};
    radiobutton_selnodeandsub.set_group(radiobutton_selnode);
    radiobutton_alltree.set_group(radiobutton_selnode);

    auto content_area = dialog.get_content_area();
    if (also_selection) {
        radiobutton_selection.set_group(radiobutton_selnode);
        content_area->append(radiobutton_selection);
    }
    content_area->append(radiobutton_selnode);
    content_area->append(radiobutton_selnodeandsub);
    content_area->append(radiobutton_alltree);

    auto separator_item_1 = Gtk::Separator{};
    auto checkbutton_node_name = Gtk::CheckButton(_("Include Node Name"));
    if (last_include_node_name != nullptr) {
        checkbutton_node_name.set_active(*last_include_node_name);
        content_area->append(separator_item_1);
        content_area->append(checkbutton_node_name);
    }
    auto separator_item_2 = Gtk::Separator{};
    auto checkbutton_index_in_page = Gtk::CheckButton(_("Links Tree in Every Page"));
    if (last_index_in_page != nullptr) {
        checkbutton_index_in_page.set_active(*last_index_in_page);
        content_area->append(separator_item_2);
        content_area->append(checkbutton_index_in_page);
    }
    auto checkbutton_new_node_page = Gtk::CheckButton(_("New Node in New Page"));
    if (last_new_node_page != nullptr) {
        checkbutton_new_node_page.set_active(*last_new_node_page);
        content_area->append(checkbutton_new_node_page);
    }
    auto checkbutton_single_file = Gtk::CheckButton(_("Single File"));
    if (last_single_file != nullptr) {
        checkbutton_single_file.set_active(*last_single_file);
        content_area->append(checkbutton_single_file);
    }

    const int response = _run_dialog_blocking(dialog);
    if (last_include_node_name != nullptr) *last_include_node_name = checkbutton_node_name.get_active();
    if (last_index_in_page != nullptr) *last_index_in_page = checkbutton_index_in_page.get_active();
    if (last_new_node_page != nullptr) *last_new_node_page = checkbutton_new_node_page.get_active();
    if (last_single_file != nullptr) *last_single_file = checkbutton_single_file.get_active();

    if (response != Gtk::ResponseType::ACCEPT) return CtExporting::NONESAVE;
    if (radiobutton_selnode.get_active()) return CtExporting::CURRENT_NODE;
    if (radiobutton_selnodeandsub.get_active()) return CtExporting::CURRENT_NODE_AND_SUBNODES;
    if (radiobutton_alltree.get_active()) return CtExporting::ALL_TREE;
    return CtExporting::SELECTED_TEXT;
}
#endif

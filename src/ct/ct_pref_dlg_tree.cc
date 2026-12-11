/*
 * ct_pref_dlg_tree.cc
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

#include "ct_pref_dlg.h"
#include "ct_main_win.h"

Gtk::Widget* CtPrefDlg::build_tab_tree()
{
    auto add_to_box = [](Gtk::Box* box, Gtk::Widget& child, bool expand = false, bool fill = false) {
#if GTKMM_MAJOR_VERSION >= 4
        box->append(child);
        if (box->get_orientation() == Gtk::Orientation::HORIZONTAL) {
            child.set_hexpand(expand);
            if (expand) {
                child.set_halign(fill ? Gtk::Align::FILL : Gtk::Align::CENTER);
            }
        }
        else {
            child.set_vexpand(expand);
            if (expand) {
                child.set_valign(fill ? Gtk::Align::FILL : Gtk::Align::CENTER);
            }
        }
#else
        box->pack_start(child, expand, fill);
#endif
    };

    auto vbox_nodes_icons = Gtk::manage(new Gtk::Box{
#if GTKMM_MAJOR_VERSION >= 4
        Gtk::Orientation::VERTICAL
#else
        Gtk::ORIENTATION_VERTICAL
#endif
    });

#if GTKMM_MAJOR_VERSION >= 4
    auto radiobutton_node_icon_cherry = Gtk::manage(new Gtk::CheckButton{_("Use Different Cherries per Level")});
    auto radiobutton_node_icon_custom = Gtk::manage(new Gtk::CheckButton{_("Use Selected Icon")});
    radiobutton_node_icon_custom->set_group(*radiobutton_node_icon_cherry);
    auto radiobutton_node_icon_none = Gtk::manage(new Gtk::CheckButton{_("No Icon")});
    radiobutton_node_icon_none->set_group(*radiobutton_node_icon_cherry);
#else
    auto radiobutton_node_icon_cherry = Gtk::manage(new Gtk::RadioButton{_("Use Different Cherries per Level")});
    auto radiobutton_node_icon_custom = Gtk::manage(new Gtk::RadioButton{_("Use Selected Icon")});
    radiobutton_node_icon_custom->join_group(*radiobutton_node_icon_cherry);
    auto radiobutton_node_icon_none = Gtk::manage(new Gtk::RadioButton{_("No Icon")});
    radiobutton_node_icon_none->join_group(*radiobutton_node_icon_cherry);
#endif
    auto checkbutton_aux_icon_hide = Gtk::manage(new Gtk::CheckButton{_("Hide Auxiliary Icon")});
    checkbutton_aux_icon_hide->set_active(_pConfig->auxIconHide);

    auto c_icon_button = Gtk::manage(new Gtk::Button{});
#if GTKMM_MAJOR_VERSION >= 4
    c_icon_button->set_child(*_pCtMainWin->new_managed_image_from_stock(CtStockIcon::at(_pConfig->defaultIconText), Gtk::BuiltinIconSize::ICON_SIZE_BUTTON));
#else
    c_icon_button->set_image(*_pCtMainWin->new_managed_image_from_stock(CtStockIcon::at(_pConfig->defaultIconText), Gtk::ICON_SIZE_BUTTON));
#endif
    auto c_icon_hbox = Gtk::manage(new Gtk::Box{
#if GTKMM_MAJOR_VERSION >= 4
        Gtk::Orientation::HORIZONTAL
#else
        Gtk::ORIENTATION_HORIZONTAL
#endif
        , 2/*spacing*/});
    add_to_box(c_icon_hbox, *radiobutton_node_icon_custom);
    add_to_box(c_icon_hbox, *c_icon_button);

    add_to_box(vbox_nodes_icons, *radiobutton_node_icon_cherry);
    add_to_box(vbox_nodes_icons, *c_icon_hbox);
    add_to_box(vbox_nodes_icons, *radiobutton_node_icon_none);
    add_to_box(vbox_nodes_icons, *checkbutton_aux_icon_hide);
    Gtk::Frame* frame_nodes_icons = new_managed_frame_with_align(_("Default Text Nodes Icons"), vbox_nodes_icons);

    radiobutton_node_icon_cherry->set_active(_pConfig->nodesIcons == "c");
    radiobutton_node_icon_custom->set_active(_pConfig->nodesIcons == "b");
    radiobutton_node_icon_none->set_active(_pConfig->nodesIcons == "n");

    auto vbox_nodes_startup = Gtk::manage(new Gtk::Box{
#if GTKMM_MAJOR_VERSION >= 4
        Gtk::Orientation::VERTICAL
#else
        Gtk::ORIENTATION_VERTICAL
#endif
    });

#if GTKMM_MAJOR_VERSION >= 4
    auto radiobutton_nodes_startup_restore = Gtk::manage(new Gtk::CheckButton{_("Restore Expanded/Collapsed Status")});
    auto radiobutton_nodes_startup_expand = Gtk::manage(new Gtk::CheckButton{_("Expand all Nodes")});
    radiobutton_nodes_startup_expand->set_group(*radiobutton_nodes_startup_restore);
    auto radiobutton_nodes_startup_collapse = Gtk::manage(new Gtk::CheckButton{_("Collapse all Nodes")});
    radiobutton_nodes_startup_collapse->set_group(*radiobutton_nodes_startup_restore);
#else
    auto radiobutton_nodes_startup_restore = Gtk::manage(new Gtk::RadioButton{_("Restore Expanded/Collapsed Status")});
    auto radiobutton_nodes_startup_expand = Gtk::manage(new Gtk::RadioButton{_("Expand all Nodes")});
    radiobutton_nodes_startup_expand->join_group(*radiobutton_nodes_startup_restore);
    auto radiobutton_nodes_startup_collapse = Gtk::manage(new Gtk::RadioButton{_("Collapse all Nodes")});
    radiobutton_nodes_startup_collapse->join_group(*radiobutton_nodes_startup_restore);
#endif
    auto checkbutton_nodes_bookm_exp = Gtk::manage(new Gtk::CheckButton{_("Nodes in Bookmarks Always Visible")});
    checkbutton_nodes_bookm_exp->set_active(_pConfig->nodesBookmExp);
    checkbutton_nodes_bookm_exp->set_sensitive(_pConfig->restoreExpColl != CtRestoreExpColl::ALL_EXP);

    add_to_box(vbox_nodes_startup, *radiobutton_nodes_startup_restore);
    add_to_box(vbox_nodes_startup, *radiobutton_nodes_startup_expand);
    add_to_box(vbox_nodes_startup, *radiobutton_nodes_startup_collapse);
    add_to_box(vbox_nodes_startup, *checkbutton_nodes_bookm_exp);
    Gtk::Frame* frame_nodes_startup = new_managed_frame_with_align(_("Nodes Status at Startup"), vbox_nodes_startup);

    radiobutton_nodes_startup_restore->set_active(_pConfig->restoreExpColl == CtRestoreExpColl::FROM_STR);
    radiobutton_nodes_startup_expand->set_active(_pConfig->restoreExpColl == CtRestoreExpColl::ALL_EXP);
    radiobutton_nodes_startup_collapse->set_active(_pConfig->restoreExpColl == CtRestoreExpColl::ALL_COLL);

    auto vbox_misc_tree = Gtk::manage(new Gtk::Box{
#if GTKMM_MAJOR_VERSION >= 4
        Gtk::Orientation::VERTICAL
#else
        Gtk::ORIENTATION_VERTICAL
#endif
    });
    auto hbox_tree_nodes_names_width = Gtk::manage(new Gtk::Box{
#if GTKMM_MAJOR_VERSION >= 4
        Gtk::Orientation::HORIZONTAL
#else
        Gtk::ORIENTATION_HORIZONTAL
#endif
        , 4/*spacing*/});
    auto checkbutton_tree_nodes_names_wrap_ena = Gtk::manage(new Gtk::CheckButton{_("Tree Nodes Names Wrapping Width")});
    checkbutton_tree_nodes_names_wrap_ena->set_active(_pConfig->cherryWrapEnabled);
    Glib::RefPtr<Gtk::Adjustment> adj_tree_nodes_names_width = Gtk::Adjustment::create(_pConfig->cherryWrapWidth, 10, 10000, 1);
    auto spinbutton_tree_nodes_names_width = Gtk::manage(new Gtk::SpinButton{adj_tree_nodes_names_width});
    spinbutton_tree_nodes_names_width->set_value(_pConfig->cherryWrapWidth);
    spinbutton_tree_nodes_names_width->set_sensitive(_pConfig->cherryWrapEnabled);
    add_to_box(hbox_tree_nodes_names_width, *checkbutton_tree_nodes_names_wrap_ena);
    add_to_box(hbox_tree_nodes_names_width, *spinbutton_tree_nodes_names_width);
    auto checkbutton_tree_right_side = Gtk::manage(new Gtk::CheckButton{_("Display Tree on the Right Side")});
    checkbutton_tree_right_side->set_active(_pConfig->treeRightSide);
    auto checkbutton_tree_click_focus_text = Gtk::manage(new Gtk::CheckButton{_("Move Focus to Text at Mouse Click")});
    checkbutton_tree_click_focus_text->set_active(_pConfig->treeClickFocusText);
    auto checkbutton_tree_click_expand = Gtk::manage(new Gtk::CheckButton{_("Expand Node at Mouse Click")});
    checkbutton_tree_click_expand->set_active(_pConfig->treeClickExpand);
    auto checkbutton_multi_node_titles = Gtk::manage(new Gtk::CheckButton{_("Show Node Titles in Multi-Node Selection")});
    checkbutton_multi_node_titles->set_active(_pConfig->multiNodeShowTitles);

    add_to_box(vbox_misc_tree, *hbox_tree_nodes_names_width);
    add_to_box(vbox_misc_tree, *checkbutton_tree_right_side);
    add_to_box(vbox_misc_tree, *checkbutton_tree_click_focus_text);
    add_to_box(vbox_misc_tree, *checkbutton_tree_click_expand);
    add_to_box(vbox_misc_tree, *checkbutton_multi_node_titles);
    Gtk::Frame* frame_misc_tree = new_managed_frame_with_align(_("Miscellaneous"), vbox_misc_tree);

    auto pMainBox = Gtk::manage(new Gtk::Box{
#if GTKMM_MAJOR_VERSION >= 4
        Gtk::Orientation::VERTICAL
#else
        Gtk::ORIENTATION_VERTICAL
#endif
        , 3/*spacing*/});
    pMainBox->set_margin_start(6);
    pMainBox->set_margin_top(6);
    add_to_box(pMainBox, *frame_nodes_icons);
    add_to_box(pMainBox, *frame_nodes_startup);
    add_to_box(pMainBox, *frame_misc_tree);

    checkbutton_tree_nodes_names_wrap_ena->signal_toggled().connect([this,
                                                                     checkbutton_tree_nodes_names_wrap_ena,
                                                                     spinbutton_tree_nodes_names_width](){
        _pConfig->cherryWrapEnabled = checkbutton_tree_nodes_names_wrap_ena->get_active();
        spinbutton_tree_nodes_names_width->set_sensitive(_pConfig->cherryWrapEnabled);
        need_restart(RESTART_REASON::TREE_NODE_WRAP);
    });
    spinbutton_tree_nodes_names_width->signal_value_changed().connect([this, spinbutton_tree_nodes_names_width](){
        _pConfig->cherryWrapWidth = spinbutton_tree_nodes_names_width->get_value_as_int();
        need_restart(RESTART_REASON::TREE_NODE_WRAP);
    });
    checkbutton_tree_right_side->signal_toggled().connect([this, checkbutton_tree_right_side](){
        _pConfig->treeRightSide = checkbutton_tree_right_side->get_active();
        apply_for_each_window([](CtMainWin* win) { win->config_switch_tree_side(); });
    });
    checkbutton_tree_click_focus_text->signal_toggled().connect([this, checkbutton_tree_click_focus_text](){
        _pConfig->treeClickFocusText = checkbutton_tree_click_focus_text->get_active();
    });
    checkbutton_tree_click_expand->signal_toggled().connect([this, checkbutton_tree_click_expand](){
        _pConfig->treeClickExpand = checkbutton_tree_click_expand->get_active();
    });
    checkbutton_multi_node_titles->signal_toggled().connect([this, checkbutton_multi_node_titles](){
        _pConfig->multiNodeShowTitles = checkbutton_multi_node_titles->get_active();
        apply_for_each_window([](CtMainWin* win) { win->refresh_multi_node_editor(); });
    });

    radiobutton_node_icon_cherry->signal_toggled().connect([this, radiobutton_node_icon_cherry](){
        if (!radiobutton_node_icon_cherry->get_active()) return;
        _pConfig->nodesIcons = "c";
        apply_for_each_window([](CtMainWin* win) { win->get_tree_store().update_nodes_icon(Gtk::TreeModel::iterator(), false); });
    });
    radiobutton_node_icon_custom->signal_toggled().connect([this, radiobutton_node_icon_custom](){
        if (!radiobutton_node_icon_custom->get_active()) return;
        _pConfig->nodesIcons = "b";
        apply_for_each_window([](CtMainWin* win) { win->get_tree_store().update_nodes_icon(Gtk::TreeModel::iterator(), false); });
    });
    radiobutton_node_icon_none->signal_toggled().connect([this, radiobutton_node_icon_none](){
        if (!radiobutton_node_icon_none->get_active()) return;
        _pConfig->nodesIcons = "n";
        apply_for_each_window([](CtMainWin* win) { win->get_tree_store().update_nodes_icon(Gtk::TreeModel::iterator(), false); });
    });
    c_icon_button->signal_clicked().connect([this, c_icon_button](){
        auto itemStore = CtChooseDialogListStore::create();
        int pathCurrIdx{0};
        int pathSelectIdx{0};
        for (const auto i : CtConst::NODE_CUSTOM_ICONS_ORDERED) {
            itemStore->add_row(CtStockIcon::at(i), std::to_string(i), "");
            if (i == _pConfig->defaultIconText) {
                pathSelectIdx = pathCurrIdx;
            }
            ++pathCurrIdx;
        }
        auto res = CtDialogs::choose_item_dialog(*this,
                                                 _("Select Node Icon"),
                                                 itemStore,
                                                 nullptr/*single_column_name*/,
                                                 std::to_string(pathSelectIdx),
                                                 std::make_pair(200, _pConfig->winRect[3]));
        if (res) {
            _pConfig->defaultIconText = std::stoi(res->get_value(itemStore->columns.key));
#if GTKMM_MAJOR_VERSION >= 4
            c_icon_button->set_child(*_pCtMainWin->new_managed_image_from_stock(res->get_value(itemStore->columns.stock_id), Gtk::BuiltinIconSize::ICON_SIZE_BUTTON));
#else
            c_icon_button->set_image(*_pCtMainWin->new_managed_image_from_stock(res->get_value(itemStore->columns.stock_id), Gtk::ICON_SIZE_BUTTON));
#endif
            apply_for_each_window([](CtMainWin* win) { win->get_tree_store().update_nodes_icon(Gtk::TreeModel::iterator(), false);});
        }
    });
    radiobutton_nodes_startup_restore->signal_toggled().connect([this, radiobutton_nodes_startup_restore, checkbutton_nodes_bookm_exp](){
        if (!radiobutton_nodes_startup_restore->get_active()) return;
        _pConfig->restoreExpColl = CtRestoreExpColl::FROM_STR;
        checkbutton_nodes_bookm_exp->set_sensitive(true);
    });
    radiobutton_nodes_startup_expand->signal_toggled().connect([this, radiobutton_nodes_startup_expand, checkbutton_nodes_bookm_exp](){
        if (!radiobutton_nodes_startup_expand->get_active()) return;
        _pConfig->restoreExpColl = CtRestoreExpColl::ALL_EXP;
        checkbutton_nodes_bookm_exp->set_sensitive(false);
    });
    radiobutton_nodes_startup_collapse->signal_toggled().connect([this, radiobutton_nodes_startup_collapse, checkbutton_nodes_bookm_exp](){
        if (!radiobutton_nodes_startup_collapse->get_active()) return;
        _pConfig->restoreExpColl = CtRestoreExpColl::ALL_COLL;
        checkbutton_nodes_bookm_exp->set_sensitive(true);
    });
    checkbutton_nodes_bookm_exp->signal_toggled().connect([this, checkbutton_nodes_bookm_exp](){
        _pConfig->nodesBookmExp = checkbutton_nodes_bookm_exp->get_active();
    });
    checkbutton_aux_icon_hide->signal_toggled().connect([this, checkbutton_aux_icon_hide](){
        _pConfig->auxIconHide = checkbutton_aux_icon_hide->get_active();
        apply_for_each_window([](CtMainWin* win) { win->get_tree_view().queue_draw(); });
    });

    return pMainBox;
}

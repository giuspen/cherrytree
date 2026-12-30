/*
 * ct_pref_dlg_kb_shortcuts.cc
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

#include "ct_pref_dlg.h"
#include "ct_main_win.h"
#include <optional>

namespace {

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

}

Gtk::Widget* CtPrefDlg::build_tab_kb_shortcuts()
{
    Glib::RefPtr<Gtk::TreeStore> treestore = Gtk::TreeStore::create(_shortcutModelColumns);
    fill_shortcut_model(treestore);
    auto treeview = Gtk::manage(new Gtk::TreeView{treestore});
    treeview->set_headers_visible(false);
    treeview->set_reorderable(true);
    treeview->set_size_request(300, 300);
    treeview->set_reorderable(false);
    treeview->set_search_column(1);

    // icon column
    Gtk::CellRendererPixbuf pixbuf_renderer;
#if GTKMM_MAJOR_VERSION >= 4
    pixbuf_renderer.property_icon_size() = Gtk::IconSize::LARGE;
#else
    pixbuf_renderer.property_stock_size() = Gtk::BuiltinIconSize::ICON_SIZE_LARGE_TOOLBAR;
#endif
    const int col_num_pixbuf = treeview->append_column("", pixbuf_renderer) - 1;
    treeview->get_column(col_num_pixbuf)->add_attribute(pixbuf_renderer, "icon-name", _shortcutModelColumns.icon);
    // shortcut column
    auto shortcut_cell_renderer = Gtk::manage(new Gtk::CellRendererText{});
    shortcut_cell_renderer->property_xalign() = 1;
    auto shortcut_column = Gtk::manage(new Gtk::TreeViewColumn{});
    shortcut_column->pack_start(*shortcut_cell_renderer, true);
    shortcut_column->set_cell_data_func(*shortcut_cell_renderer, [&](Gtk::CellRenderer* cell,
#if GTKMM_MAJOR_VERSION >= 4
        const Gtk::TreeModel::const_iterator& iter
#else
        const Gtk::TreeModel::iterator& iter
#endif
    ){
        ((Gtk::CellRendererText*)cell)->property_markup() = "  " + str::xml_escape(CtStrUtil::get_accelerator_label(iter->get_value(_shortcutModelColumns.shortcut))) + "  ";
    });
    shortcut_column->add_attribute(shortcut_cell_renderer->property_weight(), _shortcutModelColumns.colWeight);
    treeview->append_column(*shortcut_column);
    // desc column
    auto desc_cell_renderer = Gtk::manage(new Gtk::CellRendererText{});
    auto desc_column = Gtk::manage(new Gtk::TreeViewColumn{});
    desc_column->pack_start(*desc_cell_renderer, true);
    desc_column->add_attribute(desc_cell_renderer->property_text(), _shortcutModelColumns.desc);
    desc_column->add_attribute(desc_cell_renderer->property_weight(), _shortcutModelColumns.colWeight);
    treeview->append_column(*desc_column);

    treeview->expand_all();
    auto scrolledwindow = Gtk::manage(new Gtk::ScrolledWindow{});
#if GTKMM_MAJOR_VERSION >= 4
    scrolledwindow->set_child(*treeview);
#else
    scrolledwindow->add(*treeview);
#endif

    auto vbox_buttons = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL});
    auto button_edit = Gtk::manage(new Gtk::Button{});
#if GTKMM_MAJOR_VERSION < 4
    button_edit->set_image(*_pCtMainWin->new_managed_image_from_stock("ct_edit",  Gtk::ICON_SIZE_BUTTON));
#endif
    button_edit->set_tooltip_text(_("Change Selected"));
    auto button_reset = Gtk::manage(new Gtk::Button{});
#if GTKMM_MAJOR_VERSION < 4
    
#if GTKMM_MAJOR_VERSION < 4
    button_reset->set_image(*_pCtMainWin->new_managed_image_from_stock("ct_undo",  Gtk::ICON_SIZE_BUTTON));
#endif
#endif
    button_reset->set_tooltip_text(_("Reset to Default"));
#if GTKMM_MAJOR_VERSION >= 4
    vbox_buttons->append(*button_edit);
    vbox_buttons->append(*Gtk::manage(new Gtk::Label{}));
    vbox_buttons->append(*button_reset);
#else
    vbox_buttons->pack_start(*button_edit, false, false);
    vbox_buttons->pack_start(*Gtk::manage(new Gtk::Label{}), true, true);
    vbox_buttons->pack_start(*button_reset, false, false);
#endif
    auto hbox_main = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
#if GTKMM_MAJOR_VERSION >= 4
    hbox_main->append(*scrolledwindow);
    hbox_main->append(*vbox_buttons);
#else
    hbox_main->pack_start(*scrolledwindow, true, true);
    hbox_main->pack_start(*vbox_buttons, false, false);
#endif

    auto pMainBox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL, 3/*spacing*/});
#if GTKMM_MAJOR_VERSION >= 4
    pMainBox->append(*hbox_main);
#else
    pMainBox->pack_start(*hbox_main);
#endif

    auto f_after_treestore_changes = [this, scrolledwindow, treeview, treestore](){
        const auto vscroll = scrolledwindow->get_vadjustment()->get_value();
        auto tree_iter = treeview->get_selection()->get_selected();
        std::optional<Gtk::TreePath> tree_path;
        if (tree_iter) tree_path = treestore->get_path(tree_iter);
        fill_shortcut_model(treestore);
        treeview->expand_all();
        #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        while (gtk_events_pending()) gtk_main_iteration();
        #else
        while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
        #endif
        scrolledwindow->get_vadjustment()->set_value(vscroll);
        if (tree_path.has_value()) treeview->set_cursor(tree_path.value());
        need_restart(RESTART_REASON::SHORTCUT);
    };
    button_edit->signal_clicked().connect([this, treeview, f_after_treestore_changes](){
        if (edit_shortcut(treeview)) {
            f_after_treestore_changes();
        }
    });
    button_reset->signal_clicked().connect([this, f_after_treestore_changes](){
        if (CtDialogs::question_dialog(reset_warning, *this)) {
            _pConfig->customKbShortcuts.clear();
            f_after_treestore_changes();
        }
    });
    treeview->signal_row_activated().connect([this, treeview, f_after_treestore_changes](const Gtk::TreeModel::Path&, Gtk::TreeViewColumn*){
        if (edit_shortcut(treeview)) {
            f_after_treestore_changes();
        }
    });
    auto button_edit_test_sensitive = [this, button_edit, treeview](){
        auto iter_sel = treeview->get_selection()->get_selected();
        button_edit->set_sensitive(iter_sel and not iter_sel->get_value(_shortcutModelColumns.key).empty());
    };
    treeview->signal_cursor_changed().connect(button_edit_test_sensitive);
    button_edit_test_sensitive();

    return pMainBox;
}

bool CtPrefDlg::edit_shortcut(Gtk::TreeView* treeview)
{
    auto tree_iter = treeview->get_selection()->get_selected();
    if (not tree_iter or tree_iter->get_value(_shortcutModelColumns.key).empty()) return false;
    std::string id = tree_iter->get_value(_shortcutModelColumns.key);
    std::string shortcut = tree_iter->get_value(_shortcutModelColumns.shortcut);
    const std::string& default_shortcut = _pCtMainWin->get_ct_menu().find_action(id)->built_in_shortcut;
    if (edit_shortcut_dialog(shortcut, default_shortcut)) {
        if (not shortcut.empty()) {
            for (const CtMenuAction& action : _pCtMenu->get_actions()) {
                if (action.id != id and
                    Glib::ustring{action.get_shortcut(_pCtMainWin->get_ct_config())}.lowercase() == Glib::ustring{shortcut}.lowercase())
                {
                    std::string message = "<b>" + str::format(_("The Keyboard Shortcut '%s' is already in use."), str::xml_escape(CtStrUtil::get_accelerator_label(shortcut))) + "</b>\n\n";
                    message += str::format(_("The current associated action is '%s'"), str::xml_escape(str::replace(action.name, "_", ""))) + "\n\n";
                    message += "<b>" + std::string(_("Do you want to steal the shortcut?")) + "</b>";
                    if (!CtDialogs::question_dialog(message, *this))
                        return false;
                    _pCtMainWin->get_ct_config()->customKbShortcuts[action.id] = "";
                }
            }
        }
        _pCtMainWin->get_ct_config()->customKbShortcuts[id] = shortcut;
        return true;
    }
    return false;
}

bool CtPrefDlg::edit_shortcut_dialog(std::string& shortcut, const std::string& default_shortcut)
{
        Gtk::Dialog dialog{
    #if GTKMM_MAJOR_VERSION >= 4
        _("Edit Keyboard Shortcut"), *this, true, true
    #else
        _("Edit Keyboard Shortcut"), *this,
        Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT
    #endif
        };

#if GTKMM_MAJOR_VERSION >= 4
    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::ResponseType::REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::ResponseType::ACCEPT, "ct_done", true/*isDefault*/);
#else
    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);
#endif

    
#if GTKMM_MAJOR_VERSION >= 4
    dialog.set_transient_for(*this);
#else
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
#endif
    dialog.set_default_size(400, 100);
#if GTKMM_MAJOR_VERSION >= 4
    auto radiobutton_kb_none = Gtk::manage(new Gtk::CheckButton{_("No Keyboard Shortcut")});
    auto radiobutton_kb_shortcut = Gtk::manage(new Gtk::CheckButton{});
    radiobutton_kb_shortcut->set_group(*radiobutton_kb_none);
#else
    auto radiobutton_kb_none = Gtk::manage(new Gtk::RadioButton{_("No Keyboard Shortcut")});
    auto radiobutton_kb_shortcut = Gtk::manage(new Gtk::RadioButton{});
    radiobutton_kb_shortcut->join_group(*radiobutton_kb_none);
#endif
    auto ctrl_toggle = Gtk::manage(new Gtk::ToggleButton{"Ctrl"});
    auto shift_toggle = Gtk::manage(new Gtk::ToggleButton{"Shift"});
    auto alt_toggle = Gtk::manage(new Gtk::ToggleButton{"Alt"});
    auto meta_toggle = Gtk::manage(new Gtk::ToggleButton{"Meta"});
    ctrl_toggle->set_size_request(70, 1);
    shift_toggle->set_size_request(70, 1);
    alt_toggle->set_size_request(70, 1);
    meta_toggle->set_size_request(70,1);
    auto key_entry = Gtk::manage(new Gtk::Entry{});
    auto button_reset = Gtk::manage(new Gtk::Button{});
#if GTKMM_MAJOR_VERSION < 4
    button_reset->set_image(*_pCtMainWin->new_managed_image_from_stock("ct_undo",  Gtk::ICON_SIZE_BUTTON));
#endif
    button_reset->set_tooltip_text(_("Reset to Default"));
    auto vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL});
    auto hbox_combo = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 5/*spacing*/});
    auto hbox_reset = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
#if GTKMM_MAJOR_VERSION >= 4
    hbox_combo->append(*radiobutton_kb_shortcut);
    hbox_combo->append(*ctrl_toggle);
    hbox_combo->append(*shift_toggle);
    hbox_combo->append(*alt_toggle);
    hbox_combo->append(*meta_toggle);
    hbox_combo->append(*key_entry);
    hbox_reset->append(*Gtk::manage(new Gtk::Label{}));
    hbox_reset->append(*button_reset);
    vbox->append(*radiobutton_kb_none);
    vbox->append(*hbox_combo);
    vbox->append(*hbox_reset);
#else
    hbox_combo->pack_start(*radiobutton_kb_shortcut);
    hbox_combo->pack_start(*ctrl_toggle);
    hbox_combo->pack_start(*shift_toggle);
    hbox_combo->pack_start(*alt_toggle);
    hbox_combo->pack_start(*meta_toggle);
    hbox_combo->pack_start(*key_entry);
    hbox_reset->pack_start(*Gtk::manage(new Gtk::Label{}), true, true);
    hbox_reset->pack_start(*button_reset, false, false);
    vbox->pack_start(*radiobutton_kb_none);
    vbox->pack_start(*hbox_combo);
    vbox->pack_start(*hbox_reset);
#endif
    auto content_area = dialog.get_content_area();
#if GTKMM_MAJOR_VERSION >= 4
    content_area->append(*vbox);
#else
    content_area->pack_start(*vbox);
#endif

    auto f_apply_shortcut = [&](const std::string in_shortcut){
        std::string kb_shortcut_key = in_shortcut;
        kb_shortcut_key = str::replace(kb_shortcut_key, _pCtMenu->KB_CONTROL.c_str(), "");
        kb_shortcut_key = str::replace(kb_shortcut_key, _pCtMenu->KB_SHIFT.c_str(), "");
        kb_shortcut_key = str::replace(kb_shortcut_key, _pCtMenu->KB_ALT.c_str(), "");
        kb_shortcut_key = str::replace(kb_shortcut_key, _pCtMenu->KB_META.c_str(), "");
        key_entry->set_text(kb_shortcut_key);
        if (kb_shortcut_key.empty()) radiobutton_kb_none->set_active();
        else radiobutton_kb_shortcut->set_active();
        ctrl_toggle->set_active(in_shortcut.find(_pCtMenu->KB_CONTROL) != std::string::npos);
        shift_toggle->set_active(in_shortcut.find(_pCtMenu->KB_SHIFT) != std::string::npos);
        alt_toggle->set_active(in_shortcut.find(_pCtMenu->KB_ALT) != std::string::npos);
        meta_toggle->set_active(in_shortcut.find(_pCtMenu->KB_META) != std::string::npos);
    };
    f_apply_shortcut(shortcut);

    auto f_kb_shortcut_on_off = [ctrl_toggle, shift_toggle, alt_toggle, meta_toggle, key_entry, radiobutton_kb_shortcut](){
        const bool isSensitive = radiobutton_kb_shortcut->get_active();
        ctrl_toggle->set_sensitive(isSensitive);
        shift_toggle->set_sensitive(isSensitive);
        alt_toggle->set_sensitive(isSensitive);
        meta_toggle->set_sensitive(isSensitive);
        key_entry->set_sensitive(isSensitive);
    };
    f_kb_shortcut_on_off();

    radiobutton_kb_shortcut->signal_toggled().connect(f_kb_shortcut_on_off);
    radiobutton_kb_none->signal_toggled().connect(f_kb_shortcut_on_off);

#if GTKMM_MAJOR_VERSION >= 4
    auto controller_key = Gtk::EventControllerKey::create();
    controller_key->signal_key_pressed().connect([key_entry](guint keyval, guint, Gdk::ModifierType){
        Glib::ustring keyname = gdk_keyval_name(keyval);
        if (keyname.size() == 1) keyname = keyname.uppercase();
        key_entry->set_text(keyname);
        key_entry->select_region(0, (int)keyname.size());
        return true;
    }, false);
    key_entry->add_controller(controller_key);
#else
    key_entry->signal_key_press_event().connect([key_entry](GdkEventKey* key)->bool{
        Glib::ustring keyname = gdk_keyval_name(key->keyval);
        if (keyname.size() == 1) keyname = keyname.uppercase();
        key_entry->set_text(keyname);
        key_entry->select_region(0, (int)keyname.size());
        return true;
    }, false);
#endif

    button_reset->signal_clicked().connect([&](){
        f_apply_shortcut(default_shortcut);
    });

#if GTKMM_MAJOR_VERSION < 4
    content_area->show_all();
    if (dialog.run() != Gtk::RESPONSE_ACCEPT)
        return false;
#else
    if (_run_dialog_blocking(dialog) != static_cast<int>(Gtk::ResponseType::ACCEPT))
        return false;
#endif

    const std::string was_shortcut{shortcut};
    shortcut.clear();
    if (radiobutton_kb_shortcut->get_active() and not key_entry->get_text().empty()) {
        if (ctrl_toggle->get_active()) shortcut += _pCtMenu->KB_CONTROL;
        if (shift_toggle->get_active()) shortcut += _pCtMenu->KB_SHIFT;
        if (alt_toggle->get_active()) shortcut += _pCtMenu->KB_ALT;
        if (meta_toggle->get_active()) shortcut += _pCtMenu->KB_META;
        shortcut += key_entry->get_text();
    }
    return shortcut != was_shortcut;
}

void CtPrefDlg::fill_shortcut_model(Glib::RefPtr<Gtk::TreeStore> model)
{
    model->clear();
    std::string category_name = "no name";
    Gtk::TreeModel::Row cat_row;
    for (const CtMenuAction& action : _pCtMenu->get_actions()) {
        if (action.category.empty()) continue;
        if (action.category != category_name) {
            category_name = action.category;
            cat_row = *model->append();
            cat_row[_shortcutModelColumns.desc] = action.category;
        }
        auto row = *model->append(cat_row.children());
        row[_shortcutModelColumns.icon] = action.image;
        row[_shortcutModelColumns.key] = action.id;
        row[_shortcutModelColumns.desc] = action.desc;
        row[_shortcutModelColumns.shortcut] = action.get_shortcut(_pCtMainWin->get_ct_config());
        const bool is_overridden = action.is_shortcut_overridden(_pCtMainWin->get_ct_config());
        row[_shortcutModelColumns.colWeight] = CtTreeIter::get_pango_weight_from_is_bold(is_overridden);
    }
}

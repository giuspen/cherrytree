/*
 * ct_dialogs_gen_purp.cc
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

void _set_file_chooser_current_folder(Gtk::FileChooserDialog& chooser, const fs::path& folder)
{
    const fs::path current_folder = folder.empty() || not fs::is_directory(folder) ? Glib::get_home_dir() : folder;
    chooser.set_current_folder(Gio::File::create_for_path(current_folder.string()));
}

std::string _get_chooser_selected_path(Gtk::FileChooserDialog& chooser)
{
    const auto file = chooser.get_file();
    return file ? file->get_path() : std::string{};
}
#elif GTKMM_MAJOR_VERSION == 3 && GTKMM_MINOR_VERSION >= 24
int _run_native_dialog_blocking(Gtk::NativeDialog& dialog)
{
    int response = GTK_RESPONSE_NONE;
    bool response_received = false;
    auto loop = Glib::MainLoop::create(false);
    dialog.signal_response().connect([&](int resp) {
        response = resp;
        response_received = true;
        dialog.hide();
        if (loop->is_running()) {
            loop->quit();
        }
    });
    dialog.show();
    if (not response_received) {
        loop->run();
    }
    return response;
}
#endif

}

CtDialogTextEntry::CtDialogTextEntry(const Glib::ustring& title,
                                     const bool forPassword,
                                     Gtk::Window* pParentWin)
{
    set_title(title);
    set_transient_for(*pParentWin);
    property_destroy_with_parent() = true;
    set_modal();

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    (void)CtMiscUtil::dialog_add_button(this, _("Cancel"), Gtk::RESPONSE_CANCEL, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(this, _("OK"), Gtk::RESPONSE_OK, "ct_done", true/*isDefault*/);
    _entry.set_icon_from_gicon(Gio::ThemedIcon::create("ct_clear"), Gtk::ENTRY_ICON_SECONDARY);
    _entry.set_size_request(350, -1);
    if (forPassword) {
        _entry.set_visibility(false);
    }
    get_content_area()->pack_start(_entry, true, true, 0);
    if (forPassword) {
        _checkbuttonShow.set_label(_("Show Password"));
        _checkbuttonShow.signal_toggled().connect([this](){
            _entry.set_visibility(_checkbuttonShow.get_active());
        });
        get_content_area()->pack_start(_checkbuttonShow, false, false, 0);
    }
    _entry.signal_key_press_event().connect(sigc::mem_fun(*this, &CtDialogTextEntry::_on_entry_key_press_event), false/*call me before other*/);
    _entry.signal_icon_press().connect(sigc::mem_fun(*this, &CtDialogTextEntry::_on_entry_icon_press));
    get_content_area()->show_all();
#else
    add_button(_("Cancel"), 0);
    add_button(_("OK"), 1);
    set_default_response(1);
    _entry.set_size_request(350, -1);
    if (forPassword) {
        _entry.set_visibility(false);
    }
    _entry.signal_activate().connect([this]() {
        response(1);
    });
    get_content_area()->append(_entry);
#endif
}

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtDialogTextEntry::_on_entry_key_press_event(GdkEventKey* pEventKey)
{
    if (GDK_KEY_Return == pEventKey->keyval or GDK_KEY_KP_Enter == pEventKey->keyval) {
        Gtk::Button* pButton = static_cast<Gtk::Button*>(get_widget_for_response(Gtk::RESPONSE_OK));
        pButton->grab_focus();
        pButton->clicked();
        return true;
    }
    if (GDK_KEY_Escape == pEventKey->keyval) {
        Gtk::Button* pButton = static_cast<Gtk::Button*>(get_widget_for_response(Gtk::RESPONSE_CANCEL));
        pButton->grab_focus();
        pButton->clicked();
        return true;
    }
    return false;
}
#endif

Gtk::TreeModel::iterator CtDialogs::choose_item_dialog(Gtk::Window& parent,
                                            const Glib::ustring& title,
                                            Glib::RefPtr<CtChooseDialogListStore> pModel,
                                            const gchar* single_column_name/*= nullptr*/,
                                            const std::string& pathToSelect/*= "0"*/,
                                            std::optional<std::pair<int,int>> use_size/*= std::nullopt*/,
                                            const bool column_is_colour/*= false*/)
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    Gtk::Dialog dialog{title,
                       parent,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    dialog.set_transient_for(parent);
    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    int use_width, use_height;
    if (use_size.has_value()) { use_width = use_size.value().first; use_height = use_size.value().second; }
    else { parent.get_size(use_width, use_height); use_width = 200; }
    dialog.set_default_size(use_width, use_height);
    auto pScrolledwindow = Gtk::manage(new Gtk::ScrolledWindow{});
    pScrolledwindow->set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    auto pElementsTreeview = Gtk::manage(new Gtk::TreeView{pModel});
    pElementsTreeview->set_headers_visible(false);
    const auto treePathToSelect = Gtk::TreePath{pathToSelect};
    pElementsTreeview->get_selection()->select(treePathToSelect);
    pElementsTreeview->signal_row_activated().connect([&](const Gtk::TreeModel::Path&, Gtk::TreeViewColumn*) {
        if (Gtk::TreeModel::iterator iter = pElementsTreeview->get_selection()->get_selected()) {
            static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_ACCEPT))->clicked();
        }
    });
    Gtk::CellRendererPixbuf pixbuf_renderer;
    if (nullptr == single_column_name) {
        pixbuf_renderer.property_stock_size() = Gtk::BuiltinIconSize::ICON_SIZE_LARGE_TOOLBAR;
        const int col_num = pElementsTreeview->append_column("", pixbuf_renderer) - 1;
        pElementsTreeview->get_column(col_num)->add_attribute(pixbuf_renderer, "icon-name", pModel->columns.stock_id);
        pElementsTreeview->append_column("", pModel->columns.desc);
        pElementsTreeview->set_search_column(2);
    } else {
        const int col_num = pElementsTreeview->append_column(single_column_name, pModel->columns.desc) - 1;
        if (column_is_colour) {
            Gtk::TreeViewColumn* pTVCol = pElementsTreeview->get_column(col_num);
            std::vector<Gtk::CellRenderer*> cellRenderers = pTVCol->get_cells();
            if (cellRenderers.size() > 0) {
                auto pCellRendererText = dynamic_cast<Gtk::CellRendererText*>(cellRenderers.front());
                if (pCellRendererText) {
                    pTVCol->add_attribute(pCellRendererText->property_foreground(), pModel->columns.desc);
                }
            }
        }
    }
    pScrolledwindow->add(*pElementsTreeview);
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->pack_start(*pScrolledwindow);
    pContentArea->show_all();
    pElementsTreeview->grab_focus();
    pElementsTreeview->scroll_to_row(treePathToSelect, 0.5);
    return Gtk::RESPONSE_ACCEPT == dialog.run() ? pElementsTreeview->get_selection()->get_selected() : Gtk::TreeModel::iterator{};
#else
    Gtk::Dialog dialog{title, parent, true/*modal*/};
    dialog.set_transient_for(parent);
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_response(Gtk::ResponseType::ACCEPT);
    int use_width = 200;
    int use_height = 300;
    if (use_size.has_value()) {
        use_width = use_size->first;
        use_height = use_size->second;
    }
    else {
        use_width = parent.get_size(Gtk::Orientation::HORIZONTAL);
        use_height = parent.get_size(Gtk::Orientation::VERTICAL);
        if (use_width <= 0) use_width = 600;
        if (use_height <= 0) use_height = 400;
    }
    dialog.set_default_size(use_width, use_height);

    auto pScrolledwindow = Gtk::manage(new Gtk::ScrolledWindow{});
    pScrolledwindow->set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    auto pElementsTreeview = Gtk::manage(new Gtk::TreeView{pModel});
    pElementsTreeview->set_headers_visible(false);
    const auto treePathToSelect = Gtk::TreePath{pathToSelect};
    pElementsTreeview->get_selection()->select(treePathToSelect);
    pElementsTreeview->signal_row_activated().connect([&](const Gtk::TreeModel::Path&, Gtk::TreeViewColumn*) {
        if (Gtk::TreeModel::iterator iter = pElementsTreeview->get_selection()->get_selected()) {
            dialog.response(Gtk::ResponseType::ACCEPT);
        }
    });

    Gtk::CellRendererPixbuf pixbuf_renderer;
    if (nullptr == single_column_name) {
        const int col_num = pElementsTreeview->append_column("", pixbuf_renderer) - 1;
        pElementsTreeview->get_column(col_num)->add_attribute(pixbuf_renderer.property_icon_name(), pModel->columns.stock_id);
        pElementsTreeview->append_column("", pModel->columns.desc);
        pElementsTreeview->set_search_column(2);
    }
    else {
        const int col_num = pElementsTreeview->append_column(single_column_name, pModel->columns.desc) - 1;
        if (column_is_colour) {
            Gtk::TreeViewColumn* pTVCol = pElementsTreeview->get_column(col_num);
            std::vector<Gtk::CellRenderer*> cellRenderers = pTVCol->get_cells();
            if (not cellRenderers.empty()) {
                auto pCellRendererText = dynamic_cast<Gtk::CellRendererText*>(cellRenderers.front());
                if (pCellRendererText) {
                    pTVCol->add_attribute(pCellRendererText->property_foreground(), pModel->columns.desc);
                }
            }
        }
    }

    pScrolledwindow->set_child(*pElementsTreeview);
    dialog.get_content_area()->append(*pScrolledwindow);
    pElementsTreeview->grab_focus();
    pElementsTreeview->scroll_to_row(treePathToSelect, 0.5);
    return Gtk::ResponseType::ACCEPT == _run_dialog_blocking(dialog) ? pElementsTreeview->get_selection()->get_selected() : Gtk::TreeModel::iterator{};
#endif
}

Glib::ustring CtDialogs::img_n_entry_dialog(Gtk::Window& parent,
                                            const Glib::ustring& title,
                                            const Glib::ustring& entry_content,
                                            const char* img_stock,
                                            const Glib::ustring& timestampFormat,
                                            gint64 tsCreation,
                                            gint64 tsLastSave)
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    Gtk::Dialog dialog{title,
                       parent,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.set_default_size(300, -1);
    Gtk::Image image;
    image.set_from_icon_name(img_stock, Gtk::ICON_SIZE_BUTTON);
    Gtk::Entry entry;
    entry.set_text(entry_content);
    Gtk::Box hbox{Gtk::ORIENTATION_HORIZONTAL, 5/*spacing*/};
    hbox.pack_start(image, false, false);
    hbox.pack_start(entry);
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->pack_start(hbox);
    append_widget_timestamps(*pContentArea, tsCreation, tsLastSave, timestampFormat);
    pContentArea->show_all();
    entry.grab_focus();
    entry.signal_activate().connect([&](){ if (not entry.get_text().empty()) dialog.response(Gtk::RESPONSE_ACCEPT); });
    return Gtk::RESPONSE_ACCEPT == dialog.run() ? str::trim(entry.get_text()) : "";
#else
    (void)timestampFormat; (void)tsCreation; (void)tsLastSave;
    Gtk::Dialog dialog{title, parent, true/*modal*/};
    dialog.set_transient_for(parent);
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_response(Gtk::ResponseType::ACCEPT);
    dialog.set_default_size(300, -1);

    Gtk::Image image;
    if (img_stock && *img_stock) {
        image.set_from_icon_name(img_stock);
    }
    Gtk::Entry entry;
    entry.set_text(entry_content);
    Gtk::Box hbox{Gtk::Orientation::HORIZONTAL, 5};
    if (img_stock && *img_stock) {
        hbox.append(image);
    }
    hbox.append(entry);
    dialog.get_content_area()->append(hbox);
    entry.grab_focus();
    entry.signal_activate().connect([&]() {
        if (not entry.get_text().empty()) {
            dialog.response(Gtk::ResponseType::ACCEPT);
        }
    });
    return Gtk::ResponseType::ACCEPT == _run_dialog_blocking(dialog) ? str::trim(entry.get_text()) : "";
#endif
}

std::time_t CtDialogs::date_select_dialog(Gtk::Window& parent,
                                          const Glib::ustring& title,
                                          const std::time_t& curr_time)
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    Gtk::Dialog dialog{title,
                       parent,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    dialog.set_transient_for(parent);
    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    std::tm struct_time = *std::localtime(&curr_time);
    Gtk::Box* pContentArea = dialog.get_content_area();
    Gtk::Calendar calendar;
    calendar.select_month((guint)(struct_time.tm_mon), (guint)(struct_time.tm_year + 1900));
    calendar.select_day((guint)struct_time.tm_mday);
    Glib::RefPtr<Gtk::Adjustment> rAdj_h = Gtk::Adjustment::create(struct_time.tm_hour, 0, 23, 1);
    Gtk::SpinButton spinbutton_h{rAdj_h};
    spinbutton_h.set_value(struct_time.tm_hour);
    Glib::RefPtr<Gtk::Adjustment> rAdj_m = Gtk::Adjustment::create(struct_time.tm_min, 0, 59, 1);
    Gtk::SpinButton spinbutton_m{rAdj_m};
    spinbutton_m.set_value(struct_time.tm_min);
    Gtk::Box hbox{Gtk::ORIENTATION_HORIZONTAL};
    hbox.pack_start(spinbutton_h);
    hbox.pack_start(spinbutton_m);
    pContentArea->pack_start(calendar);
    pContentArea->pack_start(hbox);
    pContentArea->show_all();
    if (dialog.run() != Gtk::RESPONSE_ACCEPT) return 0;
    guint new_year, new_month, new_day;
    calendar.get_date(new_year, new_month, new_day);
    std::tm tmtime = {};
    tmtime.tm_year = (int)new_year - 1900;
    tmtime.tm_mon = (int)(new_month);
    tmtime.tm_mday = (int)new_day;
    tmtime.tm_hour = spinbutton_h.get_value_as_int();
    tmtime.tm_min = spinbutton_m.get_value_as_int();
    std::time_t new_time = std::mktime(&tmtime);
    return new_time;
#else
    Gtk::Dialog dialog{title, parent, true/*modal*/};
    dialog.set_transient_for(parent);
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_response(Gtk::ResponseType::ACCEPT);

    std::tm struct_time = *std::localtime(&curr_time);
    auto date_time = Glib::DateTime::create_local(struct_time.tm_year + 1900,
                                                  struct_time.tm_mon + 1,
                                                  struct_time.tm_mday,
                                                  struct_time.tm_hour,
                                                  struct_time.tm_min,
                                                  0.0);
    Gtk::Calendar calendar;
    calendar.select_day(date_time);
    Glib::RefPtr<Gtk::Adjustment> rAdj_h = Gtk::Adjustment::create(struct_time.tm_hour, 0, 23, 1);
    Gtk::SpinButton spinbutton_h{rAdj_h};
    spinbutton_h.set_value(struct_time.tm_hour);
    Glib::RefPtr<Gtk::Adjustment> rAdj_m = Gtk::Adjustment::create(struct_time.tm_min, 0, 59, 1);
    Gtk::SpinButton spinbutton_m{rAdj_m};
    spinbutton_m.set_value(struct_time.tm_min);
    Gtk::Box hbox{Gtk::Orientation::HORIZONTAL};
    hbox.append(spinbutton_h);
    hbox.append(spinbutton_m);
    dialog.get_content_area()->append(calendar);
    dialog.get_content_area()->append(hbox);

    if (Gtk::ResponseType::ACCEPT != _run_dialog_blocking(dialog)) return 0;
    const auto selected_date = calendar.get_date();
    std::tm tmtime = {};
    tmtime.tm_year = selected_date.get_year() - 1900;
    tmtime.tm_mon = selected_date.get_month() - 1;
    tmtime.tm_mday = selected_date.get_day_of_month();
    tmtime.tm_hour = spinbutton_h.get_value_as_int();
    tmtime.tm_min = spinbutton_m.get_value_as_int();
    return std::mktime(&tmtime);
#endif
}

CtDialogs::CtPickDlgState CtDialogs::colour_pick_dialog(CtMainWin* pCtMainWin,
                                                        const Glib::ustring& title,
                                                        Glib::ustring& ret_colour,
                                                        bool allow_remove_colour)
{
#if GTK_MAJOR_VERSION < 4
    Gtk::ColorChooserDialog dialog{title};
    dialog.set_transient_for(*pCtMainWin);
    dialog.set_modal(true);
    dialog.property_destroy_with_parent() = true;
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    // The ColorChooserDialog adds Cancel and Select Color buttons internally using plain text
    // (no stock image), so we must explicitly set images and force them to show
    if (auto* pBtnCancel = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_CANCEL))) {
        pBtnCancel->set_image(*pCtMainWin->new_managed_image_from_stock("ct_close", Gtk::ICON_SIZE_BUTTON));
        pBtnCancel->set_always_show_image(true);
    }
    if (auto* pBtnOk = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_OK))) {
        pBtnOk->set_image(*pCtMainWin->new_managed_image_from_stock("ct_painting", Gtk::ICON_SIZE_BUTTON));
        pBtnOk->set_always_show_image(true);
    }
    if (allow_remove_colour) {
        Gtk::Button* pBtnRemove = dialog.add_button(_("Remove"), Gtk::RESPONSE_NONE);
        pBtnRemove->set_image(*pCtMainWin->new_managed_image_from_stock("ct_remove", Gtk::ICON_SIZE_BUTTON));
        pBtnRemove->set_always_show_image(true);
    }
    // from gtk3 branch gtk-3-24 file gtk/gtk/gtkcolorchooserwidget.c function add_default_palette
    const gchar* default_colors[45]{
        "#99c1f1", "#62a0ea", "#3584e4", "#1c71d8", "#1a5fb4", /* Blue */
        "#8ff0a4", "#57e389", "#33d17a", "#2ec27e", "#26a269", /* Green */
        "#f9f06b", "#f8e45c", "#f6d32d", "#f5c211", "#e5a50a", /* Yellow */
        "#ffbe6f", "#ffa348", "#ff7800", "#e66100", "#c64600", /* Orange */
        "#f66151", "#ed333b", "#e01b24", "#c01c28", "#a51d2d", /* Red */
        "#dc8add", "#c061cb", "#9141ac", "#813d9c", "#613583", /* Purple */
        "#cdab8f", "#b5835a", "#986a44", "#865e3c", "#63452c", /* Brown */
        "#ffffff", "#f6f5f4", "#deddda", "#c0bfbc", "#9a9996", /* Light */
        "#77767b", "#5e5c64", "#3d3846", "#241f31", "#000000"};/* Dark */
    std::vector<Gdk::RGBA> default_colours;
    auto& coloursUserPalette = pCtMainWin->get_ct_config()->coloursUserPalette;
    auto f_add_palette = [&](){
        default_colours.clear();
        std::vector<Gdk::RGBA> palette_colours;
        size_t column_idx{0u};
        for (int i = 0; i < 45; ++i) {
            const Gdk::RGBA curr_colour{default_colors[i]};
            default_colours.push_back(curr_colour);
            palette_colours.push_back(curr_colour);
            if (coloursUserPalette.size() > 0u) {
                if (4 == i % 5) {
                    if (coloursUserPalette.size() > column_idx) palette_colours.push_back(*coloursUserPalette.at(column_idx));
                    else palette_colours.push_back(Gdk::RGBA{});
                    if (coloursUserPalette.size() > 9u) {
                        if (coloursUserPalette.size() > (9+column_idx)) palette_colours.push_back(*coloursUserPalette.at(9+column_idx));
                        else palette_colours.push_back(Gdk::RGBA{});
                    }
                    ++column_idx;
                }
            }
        }
        dialog.add_palette(Gtk::Orientation::ORIENTATION_VERTICAL, 5 + (coloursUserPalette.size() + 8)/9, palette_colours);
    };
    f_add_palette();
    dialog.set_rgba(Gdk::RGBA{ret_colour});

    auto on_key_press_dialog = [&](GdkEventKey* pEventKey)->bool{
        if (GDK_KEY_Return == pEventKey->keyval or GDK_KEY_KP_Enter == pEventKey->keyval) {
            Gtk::Button* pButton = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_OK));
            pButton->grab_focus();
            pButton->clicked();
            return true;
        }
        return false;
    };
    dialog.signal_key_press_event().connect(on_key_press_dialog, false/*call me before other*/);

    Gtk::Box* pContentArea = dialog.get_content_area();
    std::vector<Gtk::Widget*> content_children = pContentArea->get_children();
    //spdlog::debug("{} content_children", content_children.size());
    if (content_children.size() > 0u) {
        auto pInnerBox = dynamic_cast<Gtk::Box*>(content_children.front());
        if (pInnerBox) {
            std::vector<Gtk::Widget*> inner_children = pInnerBox->get_children();
            //spdlog::debug("{} inner_children", inner_children.size());
            if (inner_children.size() > 0u) {
                auto pInner2Box = dynamic_cast<Gtk::Box*>(inner_children.front());
                if (pInner2Box) {
                    std::vector<Gtk::Widget*> inner2_children = pInner2Box->get_children();
                    spdlog::debug("{} inner2_children", inner2_children.size());
                    if (3u == inner2_children.size()) {
                        inner2_children.at(1)->hide();
                        inner2_children.at(2)->hide();
                        auto hbox_more_less = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 4/*spacing*/});
                        auto button_more = Gtk::manage(new Gtk::Button{});
                        button_more->set_image(*pCtMainWin->new_managed_image_from_stock("ct_add", Gtk::ICON_SIZE_BUTTON));
                        hbox_more_less->pack_start(*button_more, false, false);
                        auto button_less = Gtk::manage(new Gtk::Button{});
                        button_less->set_image(*pCtMainWin->new_managed_image_from_stock("ct_remove", Gtk::ICON_SIZE_BUTTON));
                        button_less->set_sensitive(coloursUserPalette.size() > 0u);
                        hbox_more_less->pack_start(*button_less, false, false);
                        hbox_more_less->show_all();
                        pInner2Box->pack_start(*hbox_more_less, false, false);
                        button_more->signal_clicked().connect([&](){
                            dialog.property_show_editor() = true;
                        });
                        button_less->signal_clicked().connect([&](){
                            auto itemStore = CtChooseDialogListStore::create();
                            for (const Gdk::RGBA& curr_rgba : coloursUserPalette) {
                                itemStore->add_row("", "", curr_rgba.to_string());
                            }
                            const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog,
                                                                                         _("Remove User Colour from Palette"),
                                                                                         itemStore,
                                                                                         _("Colour"),
                                                                                         "0"/*pathToSelect*/,
                                                                                         std::nullopt/*use_size*/,
                                                                                         true/*column_is_colour*/);
                            if (treeIter) {
                                const Glib::ustring colour_to_rm = treeIter->get_value(itemStore->columns.desc);
                                for (const Gdk::RGBA& curr_rgba : coloursUserPalette) {
                                    if (colour_to_rm == curr_rgba.to_string()) {
                                        coloursUserPalette.remove(curr_rgba);
                                        break;
                                    }
                                }
                                dialog.response(Gtk::RESPONSE_HELP);
                            }
                        });
                    }
                }
            }
        }
    }

    const int response = dialog.run();

    if (Gtk::RESPONSE_NONE == response) {
        return CtPickDlgState::REMOVE_COLOR;
    }
    if (Gtk::RESPONSE_HELP == response) {
        return CtPickDlgState::CALL_AGAIN;
    }
    if (Gtk::RESPONSE_OK != response) {
        return CtPickDlgState::CANCEL;
    }
    const Gdk::RGBA sel_colour = dialog.get_rgba();
    ret_colour = CtRgbUtil::rgb_to_string_24(sel_colour);
    if (not vec::exists(default_colours, sel_colour)) {
        coloursUserPalette.move_or_push_front(sel_colour);
    }
    return CtPickDlgState::SELECTED;
#else
    Gtk::ColorChooserDialog dialog{title, *pCtMainWin};
    dialog.set_modal(true);
    if (allow_remove_colour) {
        dialog.add_button(_("Remove"), Gtk::ResponseType::NONE);
    }
    const gchar* default_colors[45]{
        "#99c1f1", "#62a0ea", "#3584e4", "#1c71d8", "#1a5fb4",
        "#8ff0a4", "#57e389", "#33d17a", "#2ec27e", "#26a269",
        "#f9f06b", "#f8e45c", "#f6d32d", "#f5c211", "#e5a50a",
        "#ffbe6f", "#ffa348", "#ff7800", "#e66100", "#c64600",
        "#f66151", "#ed333b", "#e01b24", "#c01c28", "#a51d2d",
        "#dc8add", "#c061cb", "#9141ac", "#813d9c", "#613583",
        "#cdab8f", "#b5835a", "#986a44", "#865e3c", "#63452c",
        "#ffffff", "#f6f5f4", "#deddda", "#c0bfbc", "#9a9996",
        "#77767b", "#5e5c64", "#3d3846", "#241f31", "#000000"};
    std::vector<Gdk::RGBA> default_colours;
    auto& coloursUserPalette = pCtMainWin->get_ct_config()->coloursUserPalette;
    auto f_add_palette = [&]() {
        default_colours.clear();
        std::vector<Gdk::RGBA> palette_colours;
        size_t column_idx{0u};
        for (int i = 0; i < 45; ++i) {
            const Gdk::RGBA curr_colour{default_colors[i]};
            default_colours.push_back(curr_colour);
            palette_colours.push_back(curr_colour);
            if (coloursUserPalette.size() > 0u && 4 == i % 5) {
                if (coloursUserPalette.size() > column_idx) palette_colours.push_back(*coloursUserPalette.at(column_idx));
                else palette_colours.push_back(Gdk::RGBA{});
                if (coloursUserPalette.size() > 9u) {
                    if (coloursUserPalette.size() > (9 + column_idx)) palette_colours.push_back(*coloursUserPalette.at(9 + column_idx));
                    else palette_colours.push_back(Gdk::RGBA{});
                }
                ++column_idx;
            }
        }
        dialog.add_palette(Gtk::Orientation::VERTICAL, 5 + (coloursUserPalette.size() + 8) / 9, palette_colours);
    };
    f_add_palette();
    dialog.set_rgba(Gdk::RGBA{ret_colour});

    Gtk::Box palette_buttons{Gtk::Orientation::HORIZONTAL, 4};
    Gtk::Button button_more{_ ("More")};
    Gtk::Button button_less{_ ("Less")};
    button_less.set_sensitive(coloursUserPalette.size() > 0u);
    palette_buttons.append(button_more);
    palette_buttons.append(button_less);
    dialog.get_content_area()->append(palette_buttons);

    button_more.signal_clicked().connect([&]() {
        dialog.property_show_editor() = true;
    });
    button_less.signal_clicked().connect([&]() {
        auto itemStore = CtChooseDialogListStore::create();
        for (const Gdk::RGBA& curr_rgba : coloursUserPalette) {
            itemStore->add_row("", "", curr_rgba.to_string());
        }
        const Gtk::TreeModel::iterator treeIter = CtDialogs::choose_item_dialog(dialog,
                                                                                 _("Remove User Colour from Palette"),
                                                                                 itemStore,
                                                                                 _("Colour"),
                                                                                 "0",
                                                                                 std::nullopt,
                                                                                 true);
        if (treeIter) {
            const Glib::ustring colour_to_rm = treeIter->get_value(itemStore->columns.desc);
            for (const Gdk::RGBA& curr_rgba : coloursUserPalette) {
                if (colour_to_rm == curr_rgba.to_string()) {
                    coloursUserPalette.remove(curr_rgba);
                    break;
                }
            }
            dialog.response(Gtk::ResponseType::HELP);
        }
    });

    const int response = _run_dialog_blocking(dialog);
    if (Gtk::ResponseType::NONE == response) {
        return CtPickDlgState::REMOVE_COLOR;
    }
    if (Gtk::ResponseType::HELP == response) {
        return CtPickDlgState::CALL_AGAIN;
    }
    if (Gtk::ResponseType::OK != response) {
        return CtPickDlgState::CANCEL;
    }
    const Gdk::RGBA sel_colour = dialog.get_rgba();
    ret_colour = CtRgbUtil::rgb_to_string_24(sel_colour);
    if (not vec::exists(default_colours, sel_colour)) {
        coloursUserPalette.move_or_push_front(sel_colour);
    }
    return CtPickDlgState::SELECTED;
#endif
}

// Returns True if the user presses OK
bool CtDialogs::question_dialog(const Glib::ustring& message,
                                Gtk::Window& parent,
                                const bool isNoDefault/*= false*/)
{
#if GTK_MAJOR_VERSION < 4
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_YES_NO, true/*modal*/};
    dialog.set_title(_("Question"));
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.property_destroy_with_parent() = true;
    auto* pBtnYes = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_YES));
    pBtnYes->set_image_from_icon_name("ct_done", Gtk::ICON_SIZE_BUTTON);
    pBtnYes->set_always_show_image(true);
    pBtnYes->grab_focus();
    auto* pBtnNo = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_NO));
    pBtnNo->set_image_from_icon_name("ct_close", Gtk::ICON_SIZE_BUTTON);
    pBtnNo->set_always_show_image(true);
    if (isNoDefault) pBtnNo->grab_focus();
    return (Gtk::RESPONSE_YES == dialog.run());
#else
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MessageType::QUESTION, Gtk::ButtonsType::YES_NO, true/*modal*/};
    dialog.set_title(_("Question"));
    if (auto pYesButton = dynamic_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::ResponseType::YES))) {
        pYesButton->grab_focus();
    }
    return Gtk::ResponseType::YES == _run_dialog_blocking(dialog);
#endif
}

void CtDialogs::info_dialog(const Glib::ustring& message,
                            Gtk::Window& parent)
{
#if GTK_MAJOR_VERSION < 4
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MESSAGE_INFO, Gtk::BUTTONS_OK, true/*modal*/};
    dialog.set_title(_("Info"));
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.property_destroy_with_parent() = true;
    auto* pBtnOkInfo = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_OK));
    pBtnOkInfo->set_image_from_icon_name("ct_done", Gtk::ICON_SIZE_BUTTON);
    pBtnOkInfo->set_always_show_image(true);
    dialog.run();
#else
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MessageType::INFO, Gtk::ButtonsType::OK, true/*modal*/};
    dialog.set_title(_("Info"));
    (void)_run_dialog_blocking(dialog);
#endif
}

void CtDialogs::info_dialog_with_copy(const Glib::ustring& message,
                                      const std::vector<std::pair<Glib::ustring, Glib::ustring>>& itemsToCopy,
                                      const Glib::ustring& messageAfter,
                                      Gtk::Window& parent)
{
    auto pGrid = Gtk::manage(new Gtk::Grid{});
    pGrid->set_row_spacing(4);
    pGrid->set_column_spacing(6);
    int row{0};
    for (const auto& item : itemsToCopy) {
        const Glib::ustring textToCopy = item.second;
        auto pLabel = Gtk::manage(new Gtk::Label{});
        pLabel->set_markup(item.first);
        pLabel->set_xalign(0.0);
        auto pEntry = Gtk::manage(new Gtk::Entry{});
        pEntry->set_text(textToCopy);
        pEntry->set_editable(false);
        pEntry->set_width_chars(std::min(70, static_cast<int>(textToCopy.size())));
        pEntry->set_hexpand(true);
        auto pButtonCopy = Gtk::manage(new Gtk::Button{_("Copy")});
        pButtonCopy->signal_clicked().connect([pButtonCopy, textToCopy](){
#if GTK_MAJOR_VERSION < 4
            Gtk::Clipboard::get()->set_text(textToCopy);
#else
            Gdk::Display::get_default()->get_clipboard()->set_text(textToCopy);
#endif
            pButtonCopy->set_label(_("Copied"));
        });
        pGrid->attach(*pLabel, 0, row++, 2, 1);
        pGrid->attach(*pEntry, 0, row);
        pGrid->attach(*pButtonCopy, 1, row++);
    }
    auto pLabelAfter = Gtk::manage(new Gtk::Label{});
    pLabelAfter->set_markup(messageAfter);
#if GTK_MAJOR_VERSION < 4
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MESSAGE_INFO, Gtk::BUTTONS_OK, true/*modal*/};
    dialog.set_name(INFO_WITH_COPY);
    dialog.set_title(_("Info"));
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.property_destroy_with_parent() = true;
    dialog.get_message_area()->pack_start(*pGrid, false, false);
    dialog.get_message_area()->pack_start(*pLabelAfter, false, false);
    dialog.get_message_area()->show_all();
    auto* pBtnOkInfo = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_OK));
    pBtnOkInfo->set_image_from_icon_name("ct_done", Gtk::ICON_SIZE_BUTTON);
    pBtnOkInfo->set_always_show_image(true);
    dialog.run();
#else
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MessageType::INFO, Gtk::ButtonsType::OK, true/*modal*/};
    dialog.set_title(_("Info"));
    dialog.get_message_area()->append(*pGrid);
    dialog.get_message_area()->append(*pLabelAfter);
    (void)_run_dialog_blocking(dialog);
#endif
}

CtDialogs::CtAgentConfirm CtDialogs::agent_confirm_dialog(Gtk::Window& parent,
                                                          const Glib::ustring& summary,
                                                          const std::vector<Glib::ustring>& details,
                                                          Glib::RefPtr<Gdk::Pixbuf> preview,
                                                          const bool offerTimed)
{
    enum { RESPONSE_ALLOW = 1, RESPONSE_ALLOW_TIMED = 2 };
    Glib::ustring detailsText;
    for (const Glib::ustring& line : details) {
        if (not detailsText.empty()) detailsText += "\n";
        detailsText += line;
    }
#if GTKMM_MAJOR_VERSION < 4
    Gtk::Dialog dialog{_("AI Agent"), parent, true/*modal*/};
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.property_destroy_with_parent() = true;
    auto pLabelSummary = Gtk::manage(new Gtk::Label{});
    pLabelSummary->set_markup("<b>" + str::xml_escape(summary) + "</b>");
    pLabelSummary->set_line_wrap(true);
    pLabelSummary->set_max_width_chars(80);
    pLabelSummary->set_xalign(0.0);
    auto pLabelDetails = Gtk::manage(new Gtk::Label{detailsText});
    pLabelDetails->set_line_wrap(true);
    pLabelDetails->set_max_width_chars(80);
    pLabelDetails->set_selectable(true);
    pLabelDetails->set_xalign(0.0);
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->set_spacing(8);
    pContentArea->set_border_width(8);
    pContentArea->pack_start(*pLabelSummary, false, false);
    if (not detailsText.empty()) pContentArea->pack_start(*pLabelDetails, false, false);
    if (preview) pContentArea->pack_start(*Gtk::manage(new Gtk::Image{preview}), false, false);
    (void)CtMiscUtil::dialog_add_button(&dialog, _("Deny"), Gtk::RESPONSE_REJECT, "ct_cancel", true/*isDefault*/);
    if (offerTimed) {
        dialog.add_button(_("Allow Deletions for 10 Minutes"), RESPONSE_ALLOW_TIMED);
    }
    dialog.add_button(_("Allow"), RESPONSE_ALLOW);
    pContentArea->show_all();
    const int response = dialog.run();
#else
    Gtk::Dialog dialog{_("AI Agent"), parent, true/*modal*/};
    dialog.set_transient_for(parent);
    auto pLabelSummary = Gtk::manage(new Gtk::Label{});
    pLabelSummary->set_markup("<b>" + str::xml_escape(summary) + "</b>");
    pLabelSummary->set_wrap(true);
    pLabelSummary->set_max_width_chars(80);
    pLabelSummary->set_xalign(0.0);
    auto pLabelDetails = Gtk::manage(new Gtk::Label{detailsText});
    pLabelDetails->set_wrap(true);
    pLabelDetails->set_max_width_chars(80);
    pLabelDetails->set_selectable(true);
    pLabelDetails->set_xalign(0.0);
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->set_spacing(8);
    pContentArea->append(*pLabelSummary);
    if (not detailsText.empty()) pContentArea->append(*pLabelDetails);
    if (preview) pContentArea->append(*Gtk::manage(new Gtk::Picture{preview}));
    dialog.add_button(_("Deny"), Gtk::ResponseType::REJECT);
    if (offerTimed) {
        dialog.add_button(_("Allow Deletions for 10 Minutes"), RESPONSE_ALLOW_TIMED);
    }
    dialog.add_button(_("Allow"), RESPONSE_ALLOW);
    dialog.set_default_response(Gtk::ResponseType::REJECT);
    const int response = _run_dialog_blocking(dialog);
#endif
    if (RESPONSE_ALLOW == response) return CtAgentConfirm::Allow;
    if (RESPONSE_ALLOW_TIMED == response and offerTimed) return CtAgentConfirm::AllowTimed;
    return CtAgentConfirm::Deny;
}

void CtDialogs::warning_dialog(const Glib::ustring& message,
                               Gtk::Window& parent)
{
#if GTK_MAJOR_VERSION < 4
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_OK, true/*modal*/};
    dialog.set_title(_("Warning"));
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.property_destroy_with_parent() = true;
    auto* pBtnOkWarn = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_OK));
    pBtnOkWarn->set_image_from_icon_name("ct_done", Gtk::ICON_SIZE_BUTTON);
    pBtnOkWarn->set_always_show_image(true);
    dialog.run();
#else
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MessageType::WARNING, Gtk::ButtonsType::OK, true/*modal*/};
    dialog.set_title(_("Warning"));
    (void)_run_dialog_blocking(dialog);
#endif
}

void CtDialogs::error_dialog(const Glib::ustring& message,
                             Gtk::Window& parent)
{
    if (auto* pCtMainWin = dynamic_cast<CtMainWin*>(&parent)) {
        if (pCtMainWin->no_gui()) {
            // Export from the command line: nobody can close a dialog, and the program would wait for ever
            spdlog::error("{}", message.raw());
            return;
        }
    }
#if GTK_MAJOR_VERSION < 4
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MESSAGE_ERROR, Gtk::BUTTONS_OK, true/*modal*/};
    dialog.set_title(_("Error"));
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.property_destroy_with_parent() = true;
    auto* pBtnOkErr = static_cast<Gtk::Button*>(dialog.get_widget_for_response(Gtk::RESPONSE_OK));
    pBtnOkErr->set_image_from_icon_name("ct_done", Gtk::ICON_SIZE_BUTTON);
    pBtnOkErr->set_always_show_image(true);
    dialog.run();
#else
    Gtk::MessageDialog dialog{parent, message, true/*use_markup*/, Gtk::MessageType::ERROR, Gtk::ButtonsType::OK, true/*modal*/};
    dialog.set_title(_("Error"));
    (void)_run_dialog_blocking(dialog);
#endif
}

std::string CtDialogs::file_select_dialog(Gtk::Window* pParentWin, const CtFileSelectArgs& args)
{
#if GTK_MAJOR_VERSION >= 4
    Gtk::FileChooserDialog chooser{*pParentWin, _("Select File"), Gtk::FileChooser::Action::OPEN};
    chooser.add_button(_("Cancel"), Gtk::ResponseType::CANCEL);
    chooser.add_button(_("Open"), Gtk::ResponseType::ACCEPT);
    _set_file_chooser_current_folder(chooser, args.curr_folder);
    if (not args.filter_pattern.empty() or not args.filter_mime.empty()) {
        Glib::RefPtr<Gtk::FileFilter> rFileFilter = Gtk::FileFilter::create();
        rFileFilter->set_name(args.filter_name);
        for (const auto& element : args.filter_pattern) {
            rFileFilter->add_pattern(element);
        }
        for (const auto& element : args.filter_mime) {
            rFileFilter->add_mime_type(element);
        }
        chooser.add_filter(rFileFilter);
    }
    return Gtk::ResponseType::ACCEPT == _run_dialog_blocking(chooser) ? _get_chooser_selected_path(chooser) : std::string{};
#else
#if GTKMM_MAJOR_VERSION == 3 && GTKMM_MINOR_VERSION >= 24
    auto native_chooser = Gtk::FileChooserNative::create(_("Select File"), *pParentWin,
                                                         Gtk::FILE_CHOOSER_ACTION_OPEN, _("Open"), _("Cancel"));
    Gtk::FileChooser& chooser = *native_chooser.operator->();
#else
    auto dialog_chooser = std::make_unique<Gtk::FileChooserDialog>(*pParentWin, _("Select File"), Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog_chooser->add_button(Gtk::StockID{GTK_STOCK_CANCEL}, Gtk::RESPONSE_CANCEL);
    dialog_chooser->add_button(Gtk::StockID{GTK_STOCK_OPEN}, Gtk::RESPONSE_ACCEPT);
    dialog_chooser->property_destroy_with_parent() = true;
    Gtk::FileChooser& chooser = *dialog_chooser;
#endif
    if (args.curr_folder.empty() or not fs::is_directory(args.curr_folder)) {
        chooser.set_current_folder(Glib::get_home_dir());
    }
    else {
        chooser.set_current_folder(args.curr_folder.string());
    }
    if (not args.filter_pattern.empty() or not args.filter_mime.empty()) {
        Glib::RefPtr<Gtk::FileFilter> rFileFilter = Gtk::FileFilter::create();
        rFileFilter->set_name(args.filter_name);
        for (const auto& element : args.filter_pattern) {
            rFileFilter->add_pattern(element);
        }
        for (const auto& element : args.filter_mime) {
            rFileFilter->add_mime_type(element);
        }
        chooser.add_filter(rFileFilter);
    }
#if GTKMM_MAJOR_VERSION == 3 && GTKMM_MINOR_VERSION >= 24
    return _run_native_dialog_blocking(*native_chooser.operator->()) == GTK_RESPONSE_ACCEPT ? chooser.get_filename() : "";
#else
    return dialog_chooser->run() == Gtk::RESPONSE_ACCEPT ? chooser.get_filename() : "";
#endif
#endif
}

std::string CtDialogs::folder_select_dialog(Gtk::Window* pParentWin, const std::string& curr_folder)
{
#if GTK_MAJOR_VERSION >= 4
    Gtk::FileChooserDialog chooser{*pParentWin, _("Select Folder"), Gtk::FileChooser::Action::SELECT_FOLDER};
    chooser.add_button(_("Cancel"), Gtk::ResponseType::CANCEL);
    chooser.add_button(_("Open"), Gtk::ResponseType::ACCEPT);
    _set_file_chooser_current_folder(chooser, curr_folder);
    return Gtk::ResponseType::ACCEPT == _run_dialog_blocking(chooser) ? _get_chooser_selected_path(chooser) : std::string{};
#else
#if GTKMM_MAJOR_VERSION == 3 && GTKMM_MINOR_VERSION >= 24
    auto native_chooser = Gtk::FileChooserNative::create(_("Select Folder"), *pParentWin,
                                                         Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER, _("Open"), _("Cancel"));
    Gtk::FileChooser& chooser = *native_chooser.operator->();
#else
    auto dialog_chooser = std::make_unique<Gtk::FileChooserDialog>(*pParentWin, _("Select Folder"), Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER);
    dialog_chooser->add_button(Gtk::StockID{GTK_STOCK_CANCEL}, Gtk::RESPONSE_CANCEL);
    dialog_chooser->add_button(Gtk::StockID{GTK_STOCK_OPEN}, Gtk::RESPONSE_ACCEPT);
    dialog_chooser->property_destroy_with_parent() = true;
    Gtk::FileChooser& chooser = *dialog_chooser;
#endif
    if (curr_folder.empty() or not Glib::file_test(curr_folder, Glib::FILE_TEST_IS_DIR)) {
        chooser.set_current_folder(g_get_home_dir());
    }
    else {
        chooser.set_current_folder(curr_folder);
    }
#if GTKMM_MAJOR_VERSION == 3 && GTKMM_MINOR_VERSION >= 24
    return _run_native_dialog_blocking(*native_chooser.operator->()) == GTK_RESPONSE_ACCEPT ? chooser.get_filename() : "";
#else
    return dialog_chooser->run() == Gtk::RESPONSE_ACCEPT ? chooser.get_filename() : "";
#endif
#endif
}

std::string CtDialogs::file_save_as_dialog(Gtk::Window* pParentWin, const CtFileSelectArgs& args)
{
#if GTK_MAJOR_VERSION >= 4
    Gtk::FileChooserDialog chooser{*pParentWin, _("Save File as"), Gtk::FileChooser::Action::SAVE};
    chooser.add_button(_("Cancel"), Gtk::ResponseType::CANCEL);
    chooser.add_button(_("Save"), Gtk::ResponseType::ACCEPT);
    _set_file_chooser_current_folder(chooser, args.curr_folder);
    if (not args.curr_file_name.empty()) {
        chooser.set_current_name(args.curr_file_name.string());
    }
    if (not args.filter_pattern.empty()) {
        Glib::RefPtr<Gtk::FileFilter> rFileFilter = Gtk::FileFilter::create();
        rFileFilter->set_name(args.filter_name);
        for (const auto& element : args.filter_pattern) {
            rFileFilter->add_pattern(element);
        }
        chooser.add_filter(rFileFilter);
    }
    return Gtk::ResponseType::ACCEPT == _run_dialog_blocking(chooser) ? _get_chooser_selected_path(chooser) : std::string{};
#else
#if GTKMM_MAJOR_VERSION == 3 && GTKMM_MINOR_VERSION >= 24
    auto native_chooser = Gtk::FileChooserNative::create(_("Save File as"), *pParentWin,
                                                         Gtk::FILE_CHOOSER_ACTION_SAVE, _("Save"), _("Cancel"));
    Gtk::FileChooser& chooser = *native_chooser.operator->();
#else
    auto dialog_chooser = std::make_unique<Gtk::FileChooserDialog>(*pParentWin, _("Save File as"), Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog_chooser->add_button(Gtk::StockID{GTK_STOCK_CANCEL}, Gtk::RESPONSE_CANCEL);
    dialog_chooser->add_button(Gtk::StockID{GTK_STOCK_SAVE_AS}, Gtk::RESPONSE_ACCEPT);
    dialog_chooser->property_destroy_with_parent() = true;
    Gtk::FileChooser& chooser = *dialog_chooser;
#endif
    chooser.set_do_overwrite_confirmation(args.overwrite_confirmation);
    if (args.curr_folder.empty() or not fs::is_directory(args.curr_folder)) {
        chooser.set_current_folder(g_get_home_dir());
    }
    else {
        chooser.set_current_folder(args.curr_folder.string());
    }
    if (not args.curr_file_name.empty()) {
        chooser.set_current_name(args.curr_file_name.string());
    }
    if (not args.filter_pattern.empty()) {
        Glib::RefPtr<Gtk::FileFilter> rFileFilter = Gtk::FileFilter::create();
        rFileFilter->set_name(args.filter_name);
        for (const Glib::ustring& element : args.filter_pattern) {
            rFileFilter->add_pattern(element);
        }
        chooser.add_filter(rFileFilter);
    }
#if GTKMM_MAJOR_VERSION == 3 && GTKMM_MINOR_VERSION >= 24
    return _run_native_dialog_blocking(*native_chooser.operator->()) == GTK_RESPONSE_ACCEPT ? chooser.get_filename() : "";
#else
    return dialog_chooser->run() == Gtk::RESPONSE_ACCEPT ? chooser.get_filename() : "";
#endif
#endif
}

std::string CtDialogs::folder_save_as_dialog(Gtk::Window* pParentWin, const CtFileSelectArgs& args)
{
#if GTK_MAJOR_VERSION >= 4
    Gtk::FileChooserDialog chooser{*pParentWin, _("Save To Folder"), Gtk::FileChooser::Action::SELECT_FOLDER};
    chooser.add_button(_("Cancel"), Gtk::ResponseType::CANCEL);
    chooser.add_button(_("Save"), Gtk::ResponseType::ACCEPT);
    chooser.set_create_folders(true);
    _set_file_chooser_current_folder(chooser, args.curr_folder);
    if (not args.curr_file_name.empty()) {
        chooser.set_current_name(args.curr_file_name.string());
    }
    return Gtk::ResponseType::ACCEPT == _run_dialog_blocking(chooser) ? _get_chooser_selected_path(chooser) : std::string{};
#else
    // GTK4 minimal: use SELECT_FOLDER instead of create folder
    auto chooser = std::make_unique<Gtk::FileChooserDialog>(*pParentWin, _("Save To Folder"), Gtk::FILE_CHOOSER_ACTION_CREATE_FOLDER);
    (void)CtMiscUtil::dialog_add_button(chooser.get(), _("Cancel"), Gtk::RESPONSE_CANCEL, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(chooser.get(), _("Save"), Gtk::RESPONSE_ACCEPT, "ct_save-as");
    chooser->property_destroy_with_parent() = true;
    //chooser->set_do_overwrite_confirmation(true); unfortunately works only with Gtk::FILE_CHOOSER_ACTION_SAVE
    if (args.curr_folder.empty() or not fs::is_directory(args.curr_folder)) {
        chooser->set_current_folder(g_get_home_dir());
    }
    else {
        chooser->set_current_folder(args.curr_folder.string());
    }
    if (not args.curr_file_name.empty()) {
        chooser->set_current_name(args.curr_file_name.string());
    }
    return chooser->run() == Gtk::RESPONSE_ACCEPT ? chooser->get_filename() : "";
#endif
}

Glib::ustring CtDialogs::ask_area_password_dialog(const Glib::ustring& nodeName, Gtk::Window& parent)
{
    CtDialogTextEntry dialogTextEntry{str::format(_("Enter Password for '%s'"), nodeName.raw()),
                                      true/*forPassword*/,
                                      &parent};
    if (Gtk::RESPONSE_OK != dialogTextEntry.run()) {
        return Glib::ustring{};
    }
    return dialogTextEntry.get_entry_text();
}

Glib::ustring CtDialogs::new_area_password_dialog(const Glib::ustring& nodeName, Gtk::Window& parent, const bool isNewArea/*= true*/)
{
#if GTK_MAJOR_VERSION >= 4
    (void)nodeName; (void)parent;
    return Glib::ustring{};
#else
    Gtk::Dialog dialog{str::format(_("Password Protect '%s'"), nodeName.raw()),
                       parent,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    Gtk::Button* pButtonOk = CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done");
    dialog.set_default_size(400, -1);
    dialog.set_position(Gtk::WIN_POS_CENTER_ON_PARENT);

    Gtk::Entry entry_passw_1;
    entry_passw_1.set_visibility(false);
    entry_passw_1.set_placeholder_text(_("Password"));
    Gtk::Entry entry_passw_2;
    entry_passw_2.set_visibility(false);
    entry_passw_2.set_placeholder_text(_("Repeat Password"));

    Gtk::Label label_warning;
    Glib::ustring warning = Glib::ustring{"<b>"} +
        _("This node and all its subnodes will be encrypted in the document.") + "</b>\n" +
        _("If you lose this password the content cannot be recovered.");
    if (isNewArea) {
        // the first save makes a backup of the file as it is now
        warning += Glib::ustring{"\n\n"} + _("The backups of the document still have this content without encryption. After the next save, "
                                             "CherryTree asks whether to delete them.");
    }
    label_warning.set_markup(warning);
    label_warning.set_width_chars(60);
    label_warning.set_line_wrap(true);

    Gtk::CheckButton checkbutton_show{_("Show Password")};
    checkbutton_show.signal_toggled().connect([&](){
        const bool isVisible = checkbutton_show.get_active();
        entry_passw_1.set_visibility(isVisible);
        entry_passw_2.set_visibility(isVisible);
    });

    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->set_spacing(6);
    pContentArea->pack_start(entry_passw_1, false, false);
    pContentArea->pack_start(entry_passw_2, false, false);
    pContentArea->pack_start(checkbutton_show, false, false);
    pContentArea->pack_start(label_warning, false, false);
    pContentArea->show_all();
    entry_passw_1.grab_focus();

    auto f_onEntryActivate = [&pButtonOk](){ pButtonOk->clicked(); };
    entry_passw_1.signal_activate().connect(f_onEntryActivate);
    entry_passw_2.signal_activate().connect(f_onEntryActivate);

    while (true) {
        if (Gtk::RESPONSE_ACCEPT != dialog.run()) {
            return Glib::ustring{};
        }
        const Glib::ustring password = entry_passw_1.get_text();
        if (password.empty()) {
            error_dialog(_("The Password Fields Must be Filled."), dialog);
            continue;
        }
        if (password != entry_passw_2.get_text()) {
            error_dialog(_("The Two Inserted Passwords Do Not Match."), dialog);
            continue;
        }
        return password;
    }
#endif
}

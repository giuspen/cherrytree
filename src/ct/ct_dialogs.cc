/*
 * ct_dialogs.cc
 *
 * Copyright 2009-2027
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

#include "ct_dialogs.h"
#include "ct_treestore.h"
#include "ct_main_win.h"

namespace {
Glib::ustring _get_translator_credits()
{
    return Glib::ustring{} +
 _("Arabic")+" (ar) Abdulrahman Karajeh <abdulrahmankarajeh08@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Armenian")+" (hy) Seda Stamboltsyan <sedastam@yandex.com>"+CtConst::CHAR_NEWLINE+
 _("Bulgarian")+" (bg) Iliya Nikolaev <iliya.nikolaev@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Chinese Simplified")+" (zh_CN) Wang Yu <krwy0330@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Chinese Traditional")+" (zh_TW) Emer Chen <ldsemerchen@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Croatian")+" (hr) Filip Bakula <filip.test46@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Czech")+" (cs) Pavel Fric <fripohled@blogspot.com>"+CtConst::CHAR_NEWLINE+
 _("Dutch")+" (nl) "+CtConst::CHAR_NEWLINE+
 _("Finnish")+" (fi) "+CtConst::CHAR_NEWLINE+
 _("French")+" (fr) Francis Gernet <fgernet@concretx.com>"+CtConst::CHAR_NEWLINE+
 _("German")+" (de) Mr.Update"+CtConst::CHAR_NEWLINE+
 _("Greek")+" (el) Asterios Siomos <terry.sio@hotmail.com>"+CtConst::CHAR_NEWLINE+
 _("Hindi India")+" (hi_IN) "+CtConst::CHAR_NEWLINE+
 _("Hungarian")+" (hu) Stiener Norbert <stienernorbert@protonmail.com>"+CtConst::CHAR_NEWLINE+
 _("Italian")+" (it) Vincenzo Reale <smart2128vr@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Japanese")+" (ja) Piyo <py2@live.jp>"+CtConst::CHAR_NEWLINE+
 _("Kazakh")+" (kk_KZ) Viktor Polyanskiy <camilot55@yandex.ru>"+CtConst::CHAR_NEWLINE+
 _("Kazakh (Latin)")+" (kk_LA) Viktor Polyanskiy <camilot55@yandex.ru>"+CtConst::CHAR_NEWLINE+
 _("Korean")+" (ko) Sean Lee <icarusean@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Lithuanian")+" (lt) Zygis <zygimantus@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Persian")+" (fa) Majid Abri <majid.brisk@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Polish")+" (pl) Mariusz Gasperaniec <margsp@vivaldi.net>"+CtConst::CHAR_NEWLINE+
 _("Portuguese")+" (pt) Rui Santos <ruiagfsantos@mail.com>"+CtConst::CHAR_NEWLINE+
 _("Portuguese Brazil")+" (pt_BR) Raysa Dutra <raysadutra.dev@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Romanian")+" (ro) Tudor Sprinceana <tudorsprinceana@yahoo.com>"+CtConst::CHAR_NEWLINE+
 _("Russian")+" (ru) Viktor Polyanskiy <camilot55@yandex.ru>"+CtConst::CHAR_NEWLINE+
 _("Slovak")+" (sk) Michal Fusatý <fusaty@proton.me>"+CtConst::CHAR_NEWLINE+
 _("Slovenian")+" (sl) Erik Lovrič <erik.lovric@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Spanish")+" (es) MP"+CtConst::CHAR_NEWLINE+
 _("Swedish")+" (sv) Åke Engelbrektson <eson@svenskasprakfiler.se>"+CtConst::CHAR_NEWLINE+
 _("Tamil")+" (ta) TamilNeram <TamilNeram247@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Turkish")+" (tr) Ferhat Aydin <ferhataydin44@gmail.com>"+CtConst::CHAR_NEWLINE+
 _("Ukrainian")+" (uk) Giuseppe Penone <giuspen@gmail.com>";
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

struct CtStartDialogColumns : public Gtk::TreeModelColumnRecord
{
    Gtk::TreeModelColumn<Glib::ustring> name;
    Gtk::TreeModelColumn<Glib::ustring> path;
    CtStartDialogColumns()
    {
        add(name);
        add(path);
    }
};
}

CtDialogs::CtStartDialogAction CtDialogs::start_dialog(CtMainWin* pCtMainWin,
                                                      const CtRecentDocsFilepaths& recent_docs,
                                                      bool remember_recent_docs,
                                                      std::string& recent_filepath,
                                                      bool& dont_show_again)
{
    recent_filepath.clear();
    dont_show_again = false;

    Gtk::Dialog dialog(_("Start in CherryTree"), *pCtMainWin);
#if GTKMM_MAJOR_VERSION < 4
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
#else
    dialog.set_modal(true);
#endif
    dialog.set_default_size(520, 360);

    constexpr int RESPONSE_NEW_DOC = 1;
    constexpr int RESPONSE_OPEN_FILE = 2;
    constexpr int RESPONSE_OPEN_FOLDER = 3;
    constexpr int RESPONSE_OPEN_RECENT = 4;

#if GTKMM_MAJOR_VERSION >= 4
    auto set_button_icon = [pCtMainWin](Gtk::Button* button, const std::string& icon_name) {
        auto* button_contents = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 6});
        button_contents->append(*pCtMainWin->new_managed_image_from_stock(icon_name, Gtk::BuiltinIconSize::ICON_SIZE_BUTTON));
        auto* label = Gtk::manage(new Gtk::Label{button->get_label()});
        label->set_use_underline(button->get_use_underline());
        label->set_mnemonic_widget(*button);
        button_contents->append(*label);
        button->set_child(*button_contents);
    };
#endif

    Gtk::Button* btn_new_doc = dialog.add_button(_("New Document"), RESPONSE_NEW_DOC);
    Gtk::Button* btn_open_file = dialog.add_button(_("Open File"), RESPONSE_OPEN_FILE);
    Gtk::Button* btn_open_folder = dialog.add_button(_("Open Folder"), RESPONSE_OPEN_FOLDER);
#if GTKMM_MAJOR_VERSION >= 4
    set_button_icon(btn_new_doc, "ct_new-instance");
    set_button_icon(btn_open_file, "ct_open");
    set_button_icon(btn_open_folder, "ct_open");
    Gtk::Button* btn_cancel = dialog.add_button(_("Cancel"), Gtk::ResponseType::CANCEL);
    set_button_icon(btn_cancel, "ct_close");
#else
    Gtk::Button* btn_cancel = dialog.add_button(Gtk::Stock::CANCEL, Gtk::RESPONSE_CANCEL);

    btn_new_doc->set_image(*pCtMainWin->new_managed_image_from_stock("ct_new-instance", Gtk::ICON_SIZE_BUTTON));
    btn_new_doc->set_always_show_image(true);
    btn_open_file->set_image(*pCtMainWin->new_managed_image_from_stock("ct_open", Gtk::ICON_SIZE_BUTTON));
    btn_open_file->set_always_show_image(true);
    btn_open_folder->set_image(*pCtMainWin->new_managed_image_from_stock("ct_open", Gtk::ICON_SIZE_BUTTON));
    btn_open_folder->set_always_show_image(true);
    btn_cancel->set_always_show_image(true);
#endif

    Gtk::Box* content = dialog.get_content_area();
    Gtk::Box vbox{Gtk::ORIENTATION_VERTICAL, 10};
    Gtk::Label intro_label;
    intro_label.set_text(_("Create a new document or open an existing one."));
    intro_label.set_xalign(0.0);
#if GTKMM_MAJOR_VERSION >= 4
    vbox.append(intro_label);
#else
    vbox.pack_start(intro_label, false, false);
#endif

    Gtk::CheckButton dont_show_check(_("Don't show again"));
#if GTKMM_MAJOR_VERSION >= 4
    dont_show_check.set_halign(Gtk::Align::START);
#else
    dont_show_check.set_halign(Gtk::ALIGN_START);
#endif

    Gtk::ScrolledWindow scrolled_window;
    Gtk::TreeView recent_view;
    Glib::RefPtr<Gtk::ListStore> recent_model;
    CtStartDialogColumns columns;

    Gtk::Button* open_recent_button = nullptr;
    if (remember_recent_docs && not recent_docs.empty()) {
        Gtk::Label recent_label(_("Recent Documents"));
        recent_label.set_xalign(0.0);
    #if GTKMM_MAJOR_VERSION >= 4
        vbox.append(recent_label);
    #else
        vbox.pack_start(recent_label, false, false);
    #endif

        recent_model = Gtk::ListStore::create(columns);
        for (const fs::path& filepath : recent_docs) {
            Gtk::TreeRow row = *recent_model->append();
            const std::string filepath_str = filepath.string();
            row[columns.name] = Glib::path_get_basename(filepath_str);
            row[columns.path] = filepath_str;
        }

        recent_view.set_model(recent_model);
        recent_view.set_headers_visible(true);
        recent_view.append_column(_("Name"), columns.name);
        recent_view.append_column(_("Path"), columns.path);
    #if GTKMM_MAJOR_VERSION >= 4
        recent_view.get_selection()->set_mode(Gtk::SelectionMode::SINGLE);
    #else
        recent_view.get_selection()->set_mode(Gtk::SELECTION_SINGLE);
    #endif

        scrolled_window.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
        scrolled_window.set_size_request(-1, 180);
    #if GTKMM_MAJOR_VERSION >= 4
        scrolled_window.set_child(recent_view);
        vbox.append(scrolled_window);
    #else
        scrolled_window.add(recent_view);
        vbox.pack_start(scrolled_window, true, true);
    #endif

        open_recent_button = dialog.add_button(_("Open Selected"), RESPONSE_OPEN_RECENT);
#if GTKMM_MAJOR_VERSION >= 4
        set_button_icon(open_recent_button, "ct_open");
#else
        open_recent_button->set_image(*pCtMainWin->new_managed_image_from_stock("ct_open", Gtk::ICON_SIZE_BUTTON));
        open_recent_button->set_always_show_image(true);
#endif
        if (open_recent_button) {
            open_recent_button->set_sensitive(false);
        }
        recent_view.get_selection()->signal_changed().connect([&]() {
            if (open_recent_button) {
                open_recent_button->set_sensitive(static_cast<bool>(recent_view.get_selection()->get_selected()));
            }
        });
        recent_view.signal_row_activated().connect([&](const Gtk::TreeModel::Path&, Gtk::TreeViewColumn*) {
            dialog.response(RESPONSE_OPEN_RECENT);
        });
    }

#if GTKMM_MAJOR_VERSION >= 4
    vbox.append(dont_show_check);
    content->append(vbox);
    dialog.show();
#else
    vbox.pack_start(dont_show_check, false, false);
    content->pack_start(vbox, true, true);
    content->show_all();
#endif

    CtStartDialogAction action = CtStartDialogAction::None;
#if GTKMM_MAJOR_VERSION >= 4
    int response = Gtk::ResponseType::NONE;
#else
    int response = Gtk::RESPONSE_NONE;
#endif
#if GTKMM_MAJOR_VERSION >= 4
    auto loop = Glib::MainLoop::create(false);
    dialog.signal_response().connect([&](int resp) {
        response = resp;
        loop->quit();
    });
    dialog.signal_hide().connect([&]() {
        if (loop->is_running()) {
            loop->quit();
        }
    });
    dialog.present();
    loop->run();
#else
    response = dialog.run();
#endif
    if (dont_show_check.get_active()) {
        dont_show_again = true;
    }

    switch (response) {
        case RESPONSE_NEW_DOC:
            action = CtStartDialogAction::NewDoc;
            break;
        case RESPONSE_OPEN_FILE:
            action = CtStartDialogAction::OpenFile;
            break;
        case RESPONSE_OPEN_FOLDER:
            action = CtStartDialogAction::OpenFolder;
            break;
        case RESPONSE_OPEN_RECENT: {
            if (recent_view.get_selection()) {
                Gtk::TreeModel::iterator iter = recent_view.get_selection()->get_selected();
                if (iter) {
                    const Glib::ustring path = (*iter)[columns.path];
                    recent_filepath = path.raw();
                    action = CtStartDialogAction::OpenRecent;
                }
            }
        } break;
        default:
            break;
    }

    return action;
}

void CtDialogs::bookmarks_handle_dialog(CtMainWin* pCtMainWin)
{
#if GTKMM_MAJOR_VERSION >= 4
    CtTreeStore& ctTreestore = pCtMainWin->get_tree_store();
    const std::list<gint64>& bookmarks = ctTreestore.bookmarks_get();

    Gtk::Dialog dialog(_("Handle the Bookmarks List"), *pCtMainWin, true/*modal*/, true/*use_header_bar*/);
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_size(500, 400);

    Glib::RefPtr<CtChooseDialogTreeStore> pModel = CtChooseDialogTreeStore::create();
    for (const gint64 node_id : bookmarks) {
        CtTreeIter ct_tree_iter = ctTreestore.get_node_from_node_id(node_id);
        const char* node_icon = ctTreestore.get_node_icon(
            ctTreestore.get_store()->iter_depth(ct_tree_iter),
            ct_tree_iter.get_node_syntax_highlighting(),
            ct_tree_iter.get_node_custom_icon_id());
        pModel->add_row(node_icon, "", ctTreestore.get_node_name_from_node_id(node_id), node_id);
    }

    Gtk::TreeView treeview(pModel);
    treeview.set_headers_visible(false);
    treeview.set_reorderable(true);
    Gtk::CellRendererPixbuf pixbuf_renderer;
    int col_num = treeview.append_column("", pixbuf_renderer) - 1;
    treeview.get_column(col_num)->add_attribute(pixbuf_renderer.property_icon_name(), pModel->columns.stock_id);
    treeview.append_column("", pModel->columns.desc);
    Gtk::ScrolledWindow scrolledwindow;
    scrolledwindow.set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    scrolledwindow.set_child(treeview);

    Gtk::Button button_move_up;
    button_move_up.set_icon_name("ct_go-up");
    button_move_up.set_tooltip_text(_("Move the Selected Bookmark Up"));
    Gtk::Button button_move_down;
    button_move_down.set_icon_name("ct_go-down");
    button_move_down.set_tooltip_text(_("Move the Selected Bookmark Down"));
    Gtk::Button button_delete;
    button_delete.set_icon_name("ct_remove");
    button_delete.set_tooltip_text(_("Remove the Selected Bookmark"));
    Gtk::Button button_sort_desc;
    button_sort_desc.set_icon_name("ct_sort-desc");
    button_sort_desc.set_tooltip_text(_("Sort the Bookmarks Descending"));
    Gtk::Button button_sort_asc;
    button_sort_asc.set_icon_name("ct_sort-asc");
    button_sort_asc.set_tooltip_text(_("Sort the Bookmarks Ascending"));
    Gtk::Label label1;
    Gtk::Label label2;
    Gtk::Box hbox{Gtk::Orientation::HORIZONTAL};
    Gtk::Box vbox{Gtk::Orientation::VERTICAL, 1};
    vbox.append(button_move_up);
    vbox.append(button_move_down);
    vbox.append(button_delete);
    vbox.append(label1);
    vbox.append(button_sort_desc);
    vbox.append(button_sort_asc);
    vbox.append(label2);
    hbox.append(scrolledwindow);
    hbox.append(vbox);
    dialog.get_content_area()->append(hbox);

    button_move_up.signal_clicked().connect([&treeview, &pModel]() {
        Gtk::TreeModel::iterator curr_iter = treeview.get_selection()->get_selected();
        Gtk::TreeModel::iterator prev_iter = curr_iter;
        if (curr_iter && --prev_iter) {
            pModel->iter_swap(curr_iter, prev_iter);
        }
    });
    button_move_down.signal_clicked().connect([&treeview, &pModel]() {
        Gtk::TreeModel::iterator curr_iter = treeview.get_selection()->get_selected();
        Gtk::TreeModel::iterator next_iter = curr_iter;
        if (curr_iter && ++next_iter) {
            pModel->iter_swap(curr_iter, next_iter);
        }
    });
    button_delete.signal_clicked().connect([&treeview, &pModel]() {
        Gtk::TreeModel::iterator tree_iter = treeview.get_selection()->get_selected();
        if (tree_iter) {
            pModel->erase(tree_iter);
        }
    });
    button_sort_asc.signal_clicked().connect([&pModel]() {
        auto need_swap = [&pModel](Gtk::TreeModel::iterator& l, Gtk::TreeModel::iterator& r) {
            int cmp = l->get_value(pModel->columns.desc).compare(r->get_value(pModel->columns.desc));
            return (cmp > 0);
        };
        CtMiscUtil::node_siblings_sort(pModel, pModel->children(), need_swap);
    });
    button_sort_desc.signal_clicked().connect([&pModel]() {
        auto need_swap = [&pModel](Gtk::TreeModel::iterator& l, Gtk::TreeModel::iterator& r) {
            int cmp = l->get_value(pModel->columns.desc).compare(r->get_value(pModel->columns.desc));
            return (cmp < 0);
        };
        CtMiscUtil::node_siblings_sort(pModel, pModel->children(), need_swap);
    });
    treeview.signal_row_activated().connect([&](const Gtk::TreeModel::Path& path, Gtk::TreeViewColumn*) {
        Gtk::TreeModel::iterator clicked_iter = pModel->get_iter(path);
        if (!clicked_iter) return;
        gint64 node_id = clicked_iter->get_value(pModel->columns.node_id);
        Gtk::TreeModel::iterator tree_iter = ctTreestore.get_node_from_node_id(node_id);
        pCtMainWin->get_tree_view().set_cursor_safe(tree_iter);
    });

    if (_run_dialog_blocking(dialog) != Gtk::ResponseType::ACCEPT) {
        return;
    }

    std::set<gint64> temp_bookmarks;
    std::list<gint64> temp_bookmarks_order;
    pModel->foreach_iter([&temp_bookmarks, &temp_bookmarks_order, &pModel](const Gtk::TreeModel::iterator& iter)
    {
        gint64 node_id = iter->get_value(pModel->columns.node_id);
        temp_bookmarks.insert(node_id);
        temp_bookmarks_order.push_back(node_id);
        return false;
    });

    std::list<gint64> removed_bookmarks;
    for (const gint64& node_id : bookmarks) {
        if (0 == temp_bookmarks.count(node_id)) {
            removed_bookmarks.push_back(node_id);
        }
    }

    ctTreestore.bookmarks_set(temp_bookmarks_order);
    gint64 curr_node_id = pCtMainWin->curr_tree_iter().get_node_id();
    for (gint64& node_id: removed_bookmarks) {
        CtTreeIter ct_tree_iter = ctTreestore.get_node_from_node_id(node_id);
        if (ct_tree_iter) {
            ctTreestore.update_node_aux_icon(ct_tree_iter);
            if (curr_node_id == node_id) {
                pCtMainWin->menu_update_bookmark_menu_item(false);
            }
        }
    }

    pCtMainWin->menu_set_bookmark_menu_items();
    ctTreestore.pending_edit_db_bookmarks();
    pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::book);
#else
    CtTreeStore& ctTreestore = pCtMainWin->get_tree_store();
    const std::list<gint64>& bookmarks = ctTreestore.bookmarks_get();

    Gtk::Dialog dialog(_("Handle the Bookmarks List"),
                       *pCtMainWin,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT);

    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done");

    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.set_default_size(500, 400);
    CtDialogs::apply_parent_keep_above(dialog, *pCtMainWin);

    Glib::RefPtr<CtChooseDialogTreeStore> pModel = CtChooseDialogTreeStore::create();
    for (const gint64 node_id : bookmarks) {
        CtTreeIter ct_tree_iter = ctTreestore.get_node_from_node_id(node_id);
        const char* node_icon = ctTreestore.get_node_icon(
            ctTreestore.get_store()->iter_depth(ct_tree_iter),
            ct_tree_iter.get_node_syntax_highlighting(),
            ct_tree_iter.get_node_custom_icon_id());
        pModel->add_row(node_icon, "", ctTreestore.get_node_name_from_node_id(node_id), node_id);
    }

    Gtk::TreeView treeview(pModel);
    treeview.set_headers_visible(false);
    treeview.set_reorderable(true);
    Gtk::CellRendererPixbuf pixbuf_renderer;
    int col_num = treeview.append_column("", pixbuf_renderer) - 1;
    treeview.get_column(col_num)->add_attribute(pixbuf_renderer, "icon-name", pModel->columns.stock_id);
    treeview.append_column("", pModel->columns.desc);
    Gtk::ScrolledWindow scrolledwindow;
    scrolledwindow.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    scrolledwindow.add(treeview);
    Gtk::Box* pContentArea = dialog.get_content_area();

    Gtk::Button button_move_up;
    button_move_up.set_image_from_icon_name("ct_go-up", Gtk::ICON_SIZE_DND);
    button_move_up.set_tooltip_text(_("Move the Selected Bookmark Up"));
    Gtk::Button button_move_down;
    button_move_down.set_image_from_icon_name("ct_go-down", Gtk::ICON_SIZE_DND);
    button_move_down.set_tooltip_text(_("Move the Selected Bookmark Down"));
    Gtk::Button button_delete;
    button_delete.set_image_from_icon_name("ct_remove", Gtk::ICON_SIZE_DND);
    button_delete.set_tooltip_text(_("Remove the Selected Bookmark"));
    Gtk::Button button_sort_desc;
    button_sort_desc.set_image_from_icon_name("ct_sort-desc", Gtk::ICON_SIZE_DND);
    button_sort_desc.set_tooltip_text(_("Sort the Bookmarks Descending"));
    Gtk::Button button_sort_asc;
    button_sort_asc.set_image_from_icon_name("ct_sort-asc", Gtk::ICON_SIZE_DND);
    button_sort_asc.set_tooltip_text(_("Sort the Bookmarks Ascending"));
    Gtk::Label label1;
    Gtk::Label label2;
    Gtk::Box hbox{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Box vbox{Gtk::ORIENTATION_VERTICAL, 1/*spacing*/};
    vbox.pack_start(button_move_up, false, false);
    vbox.pack_start(button_move_down, false, false);
    vbox.pack_start(button_delete, false, false);
    vbox.pack_start(label1, true, true);
    vbox.pack_start(button_sort_desc, false, false);
    vbox.pack_start(button_sort_asc, false, false);
    vbox.pack_start(label2, true, false);
    hbox.pack_start(scrolledwindow, true, true);
    hbox.pack_start(vbox, false, false);
    pContentArea->pack_start(hbox);
    pContentArea->show_all();

    treeview.signal_key_press_event().connect([&pModel, &treeview](GdkEventKey* key)->bool
    {
        if (key->keyval == GDK_KEY_Delete)
        {
            Gtk::TreeModel::iterator tree_iter = treeview.get_selection()->get_selected();
            if (tree_iter)
            {
                pModel->erase(tree_iter);
            }
            return true; // stop event
        }
        return false; // propagate event
    });
    treeview.signal_button_press_event().connect([&treeview, &pModel, &pCtMainWin, &ctTreestore](GdkEventButton* event)->bool
    {
        if (event->button != 1 || event->type != GDK_2BUTTON_PRESS)
        {
            return false; // propagate event
        }
        Gtk::TreePath clicked_path;
        if (false == treeview.get_path_at_pos((int)event->x, (int)event->y, clicked_path))
        {
            return false; // propagate event
        }
        Gtk::TreeModel::iterator clicked_iter = pModel->get_iter(clicked_path);
        gint64 node_id = clicked_iter->get_value(pModel->columns.node_id);
        Gtk::TreeModel::iterator tree_iter = ctTreestore.get_node_from_node_id(node_id);
        pCtMainWin->get_tree_view().set_cursor_safe(tree_iter);
        return true; // stop event
    });
    button_move_up.signal_clicked().connect([&treeview, &pModel]()
    {
        Gtk::TreeModel::iterator curr_iter = treeview.get_selection()->get_selected();
        Gtk::TreeModel::iterator prev_iter = --treeview.get_selection()->get_selected();
        if (curr_iter && prev_iter)
        {
            pModel->iter_swap(curr_iter, prev_iter);
        }
    });
    button_move_down.signal_clicked().connect([&treeview, &pModel]()
    {
        Gtk::TreeModel::iterator curr_iter = treeview.get_selection()->get_selected();
        Gtk::TreeModel::iterator next_iter = ++treeview.get_selection()->get_selected();
        if (curr_iter && next_iter)
        {
            pModel->iter_swap(curr_iter, next_iter);
        }
    });
    button_delete.signal_clicked().connect([&treeview, &pModel]()
    {
        Gtk::TreeModel::iterator tree_iter = treeview.get_selection()->get_selected();
        if (tree_iter)
        {
            pModel->erase(tree_iter);
        }
    });
    button_sort_asc.signal_clicked().connect([&pModel]()
    {
        auto need_swap = [&pModel](Gtk::TreeModel::iterator& l, Gtk::TreeModel::iterator& r)
        {
            int cmp = l->get_value(pModel->columns.desc).compare(r->get_value(pModel->columns.desc));
            return (cmp > 0);
        };
        CtMiscUtil::node_siblings_sort(pModel, pModel->children(), need_swap);
    });
    button_sort_desc.signal_clicked().connect([&pModel]()
    {
        auto need_swap = [&pModel](Gtk::TreeModel::iterator& l, Gtk::TreeModel::iterator& r)
        {
            int cmp = l->get_value(pModel->columns.desc).compare(r->get_value(pModel->columns.desc));
            return (cmp < 0);
        };
        CtMiscUtil::node_siblings_sort(pModel, pModel->children(), need_swap);
    });

    if (dialog.run() != Gtk::RESPONSE_ACCEPT) {
        return;
    }

    std::set<gint64> temp_bookmarks;
    std::list<gint64> temp_bookmarks_order;
    pModel->foreach_iter([&temp_bookmarks, &temp_bookmarks_order, &pModel](const Gtk::TreeModel::iterator& iter)
    {
        gint64 node_id = iter->get_value(pModel->columns.node_id);
        temp_bookmarks.insert(node_id);
        temp_bookmarks_order.push_back(node_id);
        return false; /* to continue */
    });

    std::list<gint64> removed_bookmarks;
    for (const gint64& node_id : bookmarks) {
        if (0 == temp_bookmarks.count(node_id)) {
            removed_bookmarks.push_back(node_id);
        }
    }

    ctTreestore.bookmarks_set(temp_bookmarks_order);
    gint64 curr_node_id = pCtMainWin->curr_tree_iter().get_node_id();
    for (gint64& node_id: removed_bookmarks) {
        CtTreeIter ct_tree_iter = ctTreestore.get_node_from_node_id(node_id);
        if (ct_tree_iter) {
            ctTreestore.update_node_aux_icon(ct_tree_iter);
            if (curr_node_id == node_id) {
                pCtMainWin->menu_update_bookmark_menu_item(false);
            }
        }
    }

    pCtMainWin->menu_set_bookmark_menu_items();
    ctTreestore.pending_edit_db_bookmarks();
    pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::book);
#endif
}

// Choose the CherryTree data storage type and protection
bool CtDialogs::choose_data_storage_dialog(CtMainWin* pCtMainWin, CtStorageSelectArgs& args)
{
#if GTK_MAJOR_VERSION >= 4
    Gtk::Dialog dialog{_("Choose Storage Type"), *pCtMainWin, true/*modal*/, true/*use_header_bar*/};
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_response(Gtk::ResponseType::ACCEPT);
    dialog.set_default_size(350, -1);

    Gtk::CheckButton radiobutton_sqlite_not_protected(Glib::ustring{_("Single SQLite File")} + " (.ctb)");
    Gtk::CheckButton radiobutton_sqlite_pass_protected(Glib::ustring{_("Single SQLite File, 7-zip Encrypted and Password Protected")} + " (.ctx)");
    Gtk::CheckButton radiobutton_xml_not_protected(Glib::ustring{_("Single XML File")} + " (.ctd)");
    Gtk::CheckButton radiobutton_xml_pass_protected(Glib::ustring{_("Single XML File, 7-zip Encrypted and Password Protected")} + " (.ctz)");
    Gtk::CheckButton radiobutton_multifile(Glib::ustring{_("Multiple Files in Hierarchical Folder Structure")});
    radiobutton_sqlite_pass_protected.set_group(radiobutton_sqlite_not_protected);
    radiobutton_xml_not_protected.set_group(radiobutton_sqlite_not_protected);
    radiobutton_xml_pass_protected.set_group(radiobutton_sqlite_not_protected);
    radiobutton_multifile.set_group(radiobutton_sqlite_not_protected);

    auto icon_size = static_cast<Gtk::BuiltinIconSize>(GTK_ICON_SIZE_NORMAL);
    Gtk::Image* image_sqlite_not_protected = pCtMainWin->new_managed_image_from_stock("ct_db", icon_size);
    Gtk::Image* image_sqlite_pass_protected = pCtMainWin->new_managed_image_from_stock("ct_7zip", icon_size);
    Gtk::Image* image_xml_not_protected = pCtMainWin->new_managed_image_from_stock("ct_xml", icon_size);
    Gtk::Image* image_xml_pass_protected = pCtMainWin->new_managed_image_from_stock("ct_7zip", icon_size);
    Gtk::Image* image_multifile = pCtMainWin->new_managed_image_from_stock("ct_directory", icon_size);

    auto grid_type = Gtk::make_managed<Gtk::Grid>();
    grid_type->set_row_spacing(2);
    grid_type->set_column_spacing(4);
    grid_type->set_row_homogeneous(true);

    grid_type->attach(*image_sqlite_not_protected,          0, 0, 1, 1);
    grid_type->attach(*image_sqlite_pass_protected,         0, 1, 1, 1);
    grid_type->attach(*image_xml_not_protected,             0, 2, 1, 1);
    grid_type->attach(*image_xml_pass_protected,            0, 3, 1, 1);
    grid_type->attach(*image_multifile,                     0, 4, 1, 1);

    grid_type->attach(radiobutton_sqlite_not_protected,     1, 0, 1, 1);
    grid_type->attach(radiobutton_sqlite_pass_protected,    1, 1, 1, 1);
    grid_type->attach(radiobutton_xml_not_protected,        1, 2, 1, 1);
    grid_type->attach(radiobutton_xml_pass_protected,       1, 3, 1, 1);
    grid_type->attach(radiobutton_multifile,                1, 4, 1, 1);

    Gtk::Frame type_frame;
    auto type_label = Gtk::make_managed<Gtk::Label>();
    type_label->set_markup(Glib::ustring("<b>") + _("Storage Type") + "</b>");
    type_frame.set_label_widget(*type_label);
    type_frame.set_child(*grid_type);

    Gtk::Entry entry_passw_1;
    entry_passw_1.set_visibility(false);
    Gtk::Entry entry_passw_2;
    entry_passw_2.set_visibility(false);
    Gtk::Label label_passwd(_("CT saves the document in an encrypted 7zip archive. When viewing or editing the document, CT extracts the encrypted archive to a temporary folder, and works on the unencrypted copy. When closing, the unencrypted copy is deleted from the temporary directory. Note that in the case of application or system crash, the unencrypted document will remain in the temporary folder."));
    label_passwd.set_width_chars(70);
    label_passwd.set_wrap(true);
    Gtk::Box vbox_passw{Gtk::Orientation::VERTICAL};
    vbox_passw.append(entry_passw_1);
    vbox_passw.append(entry_passw_2);
    vbox_passw.append(label_passwd);

    Gtk::Frame passw_frame;
    auto passw_label = Gtk::make_managed<Gtk::Label>();
    passw_label->set_markup(Glib::ustring("<b>") + _("Enter the New Password Twice") + "</b>");
    passw_frame.set_label_widget(*passw_label);
    passw_frame.set_child(vbox_passw);

    if (args.ctDocEncrypt == CtDocEncrypt::False) {
        passw_frame.set_sensitive(false);
        if (args.ctDocType == CtDocType::SQLite) {
            radiobutton_sqlite_not_protected.set_active(true);
        }
        else if (args.ctDocType == CtDocType::XML) {
            radiobutton_xml_not_protected.set_active(true);
        }
        else if (args.ctDocType == CtDocType::MultiFile) {
            radiobutton_multifile.set_active(true);
        }
    }
    else if (args.ctDocEncrypt == CtDocEncrypt::True) {
        passw_frame.set_sensitive(true);
        if (args.ctDocType == CtDocType::SQLite) {
            radiobutton_sqlite_pass_protected.set_active(true);
        }
        else {
            radiobutton_xml_pass_protected.set_active(true);
        }
    }
    else {
        radiobutton_sqlite_not_protected.set_active(true);
        passw_frame.set_sensitive(false);
    }

    auto pCtConfig = pCtMainWin->get_ct_config();
    auto hbox_autosave = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::HORIZONTAL, 4/*spacing*/);
    auto checkbutton_autosave = Gtk::make_managed<Gtk::CheckButton>(_("Autosave Every"));
    Glib::RefPtr<Gtk::Adjustment> adjustment_autosave = Gtk::Adjustment::create(pCtConfig->autosaveMinutes, 1, 1000, 1);
    auto spinbutton_autosave = Gtk::make_managed<Gtk::SpinButton>(adjustment_autosave);
    auto label_autosave = Gtk::make_managed<Gtk::Label>(_("Minutes"));
    checkbutton_autosave->set_active(pCtConfig->autosaveOn);
    spinbutton_autosave->set_value(pCtConfig->autosaveMinutes);
    spinbutton_autosave->set_sensitive(pCtConfig->autosaveOn);
    hbox_autosave->append(*checkbutton_autosave);
    hbox_autosave->append(*spinbutton_autosave);
    hbox_autosave->append(*label_autosave);

    checkbutton_autosave->signal_toggled().connect([pCtConfig, pCtMainWin, checkbutton_autosave, spinbutton_autosave](){
        pCtConfig->autosaveOn = checkbutton_autosave->get_active();
        pCtMainWin->file_autosave_restart();
        spinbutton_autosave->set_sensitive(pCtConfig->autosaveOn);
    });
    spinbutton_autosave->signal_value_changed().connect([pCtConfig, pCtMainWin, spinbutton_autosave](){
        pCtConfig->autosaveMinutes = spinbutton_autosave->get_value_as_int();
        pCtMainWin->file_autosave_restart();
    });

    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->set_spacing(5);
    pContentArea->set_margin_start(5);
    pContentArea->set_margin_end(5);
    pContentArea->append(type_frame);
    pContentArea->append(passw_frame);
    if (args.showAutosaveOptions) {
        pContentArea->append(*hbox_autosave);
    }

    auto on_radiobutton_savetype_toggled = [&](){
        if ( radiobutton_sqlite_pass_protected.get_active() ||
             radiobutton_xml_pass_protected.get_active() )
        {
            passw_frame.set_sensitive(true);
            entry_passw_1.grab_focus();
        }
        else {
            passw_frame.set_sensitive(false);
        }
    };
    radiobutton_sqlite_not_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_sqlite_pass_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_xml_not_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_xml_pass_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_multifile.signal_toggled().connect(on_radiobutton_savetype_toggled);

    auto key_controller = Gtk::EventControllerKey::create();
    key_controller->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
    key_controller->signal_key_pressed().connect([&dialog](guint keyval, guint, Gdk::ModifierType) -> bool {
        if (GDK_KEY_Return == keyval or GDK_KEY_KP_Enter == keyval) {
            dialog.response(Gtk::ResponseType::ACCEPT);
            return true;
        }
        if (GDK_KEY_Escape == keyval) {
            dialog.response(Gtk::ResponseType::REJECT);
            return true;
        }
        return false;
    }, false);
    dialog.add_controller(key_controller);
    dialog.signal_show().connect([&dialog]() {
        dialog.set_focus_visible(false);
    });

    const int response = _run_dialog_blocking(dialog);

    bool retVal{Gtk::ResponseType::ACCEPT == response};
    if (retVal) {
        if (radiobutton_multifile.get_active()) {
            args.ctDocType = CtDocType::MultiFile;
        }
        else if (radiobutton_xml_not_protected.get_active() or radiobutton_xml_pass_protected.get_active()) {
            args.ctDocType = CtDocType::XML;
        }
        else {
            args.ctDocType = CtDocType::SQLite;
        }
        args.ctDocEncrypt = radiobutton_sqlite_pass_protected.get_active() or radiobutton_xml_pass_protected.get_active() ?
                            CtDocEncrypt::True : CtDocEncrypt::False;
        if (CtDocEncrypt::True == args.ctDocEncrypt) {
            args.password = entry_passw_1.get_text();
            if (args.password.empty()) {
                error_dialog(_("The Password Fields Must be Filled."), *pCtMainWin);
                retVal = false;
            }
            else if (args.password != entry_passw_2.get_text()) {
                error_dialog(_("The Two Inserted Passwords Do Not Match."), *pCtMainWin);
                retVal = false;
            }
        }
    }
    return retVal;
#else
    Gtk::Dialog dialog{_("Choose Storage Type"),
                       *pCtMainWin,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};

    Gtk::Button* pButtonCancel = CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    Gtk::Button* pButtonOk = CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done");

    dialog.set_default_size(350, -1);
    dialog.set_position(Gtk::WIN_POS_CENTER_ON_PARENT);
    CtDialogs::apply_parent_keep_above(dialog, *pCtMainWin);

    Gtk::RadioButton radiobutton_sqlite_not_protected(Glib::ustring{_("Single SQLite File")} + " (.ctb)");
    Gtk::RadioButton::Group rbGroup = radiobutton_sqlite_not_protected.get_group();
    Gtk::RadioButton radiobutton_sqlite_pass_protected(rbGroup, Glib::ustring{_("Single SQLite File, 7-zip Encrypted and Password Protected")} + " (.ctx)");
    Gtk::RadioButton radiobutton_xml_not_protected(rbGroup, Glib::ustring{_("Single XML File")}  + " (.ctd)");
    Gtk::RadioButton radiobutton_xml_pass_protected(rbGroup, Glib::ustring{_("Single XML File, 7-zip Encrypted and Password Protected")} + " (.ctz)");
    Gtk::RadioButton radiobutton_multifile(rbGroup, Glib::ustring{_("Multiple Files in Hierarchical Folder Structure")});

    Gtk::Image* image_sqlite_not_protected = pCtMainWin->new_managed_image_from_stock("ct_db", Gtk::ICON_SIZE_MENU);
    Gtk::Image* image_sqlite_pass_protected = pCtMainWin->new_managed_image_from_stock("ct_7zip", Gtk::ICON_SIZE_MENU);
    Gtk::Image* image_xml_not_protected = pCtMainWin->new_managed_image_from_stock("ct_xml", Gtk::ICON_SIZE_MENU);
    Gtk::Image* image_xml_pass_protected = pCtMainWin->new_managed_image_from_stock("ct_7zip", Gtk::ICON_SIZE_MENU);
    Gtk::Image* image_multifile = pCtMainWin->new_managed_image_from_stock("ct_directory", Gtk::ICON_SIZE_MENU);

    auto grid_type = Gtk::manage(new Gtk::Grid{});
    grid_type->set_row_spacing(2);
    grid_type->set_column_spacing(4);
    grid_type->set_row_homogeneous(true);

    grid_type->attach(*image_sqlite_not_protected,          0, 0, 1, 1);
    grid_type->attach(*image_sqlite_pass_protected,         0, 1, 1, 1);
    grid_type->attach(*image_xml_not_protected,             0, 2, 1, 1);
    grid_type->attach(*image_xml_pass_protected,            0, 3, 1, 1);
    grid_type->attach(*image_multifile,                     0, 4, 1, 1);

    grid_type->attach(radiobutton_sqlite_not_protected,     1, 0, 1, 1);
    grid_type->attach(radiobutton_sqlite_pass_protected,    1, 1, 1, 1);
    grid_type->attach(radiobutton_xml_not_protected,        1, 2, 1, 1);
    grid_type->attach(radiobutton_xml_pass_protected,       1, 3, 1, 1);
    grid_type->attach(radiobutton_multifile,                1, 4, 1, 1);

    Gtk::Frame type_frame(Glib::ustring("<b>")+_("Storage Type")+"</b>");
    dynamic_cast<Gtk::Label*>(type_frame.get_label_widget())->set_use_markup(true);
    type_frame.set_shadow_type(Gtk::SHADOW_NONE);
    type_frame.add(*grid_type);

    Gtk::Entry entry_passw_1;
    entry_passw_1.set_visibility(false);
    Gtk::Entry entry_passw_2;
    entry_passw_2.set_visibility(false);
    Gtk::Label label_passwd(_("CT saves the document in an encrypted 7zip archive. When viewing or editing the document, CT extracts the encrypted archive to a temporary folder, and works on the unencrypted copy. When closing, the unencrypted copy is deleted from the temporary directory. Note that in the case of application or system crash, the unencrypted document will remain in the temporary folder."));
    label_passwd.set_width_chars(70);
    label_passwd.set_line_wrap(true);
    Gtk::Box vbox_passw{Gtk::ORIENTATION_VERTICAL};
    vbox_passw.pack_start(entry_passw_1);
    vbox_passw.pack_start(entry_passw_2);
    vbox_passw.pack_start(label_passwd);

    Gtk::Frame passw_frame(Glib::ustring("<b>")+_("Enter the New Password Twice")+"</b>");
    dynamic_cast<Gtk::Label*>(passw_frame.get_label_widget())->set_use_markup(true);
    passw_frame.set_shadow_type(Gtk::SHADOW_NONE);
    passw_frame.add(vbox_passw);

    if (args.ctDocEncrypt == CtDocEncrypt::False) {
        passw_frame.set_sensitive(false);
        if (args.ctDocType == CtDocType::SQLite) {
            radiobutton_sqlite_not_protected.set_active(true);
        }
        else if (args.ctDocType == CtDocType::XML) {
            radiobutton_xml_not_protected.set_active(true);
        }
        else if (args.ctDocType == CtDocType::MultiFile) {
            radiobutton_multifile.set_active(true);
        }
    }
    else if (args.ctDocEncrypt == CtDocEncrypt::True) {
        passw_frame.set_sensitive(true);
        if (args.ctDocType == CtDocType::SQLite) {
            radiobutton_sqlite_pass_protected.set_active(true);
        }
        else {
            radiobutton_xml_pass_protected.set_active(true);
        }
    }
    else {
        radiobutton_sqlite_not_protected.set_active(true);
        passw_frame.set_sensitive(false);
    }

    auto pCtConfig = pCtMainWin->get_ct_config();
    auto hbox_autosave = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 4/*spacing*/});
    auto checkbutton_autosave = Gtk::manage(new Gtk::CheckButton{_("Autosave Every")});
    Glib::RefPtr<Gtk::Adjustment> adjustment_autosave = Gtk::Adjustment::create(pCtConfig->autosaveMinutes, 1, 1000, 1);
    auto spinbutton_autosave = Gtk::manage(new Gtk::SpinButton(adjustment_autosave));
    auto label_autosave = Gtk::manage(new Gtk::Label{_("Minutes")});
    checkbutton_autosave->set_active(pCtConfig->autosaveOn);
    spinbutton_autosave->set_value(pCtConfig->autosaveMinutes);
    spinbutton_autosave->set_sensitive(pCtConfig->autosaveOn);
    hbox_autosave->pack_start(*checkbutton_autosave, false, false);
    hbox_autosave->pack_start(*spinbutton_autosave, false, false);
    hbox_autosave->pack_start(*label_autosave, false, false);

    checkbutton_autosave->signal_toggled().connect([pCtConfig, pCtMainWin, checkbutton_autosave, spinbutton_autosave](){
        pCtConfig->autosaveOn = checkbutton_autosave->get_active();
        pCtMainWin->file_autosave_restart();
        spinbutton_autosave->set_sensitive(pCtConfig->autosaveOn);
    });
    spinbutton_autosave->signal_value_changed().connect([pCtConfig, pCtMainWin, spinbutton_autosave](){
        pCtConfig->autosaveMinutes = spinbutton_autosave->get_value_as_int();
        pCtMainWin->file_autosave_restart();
    });

    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->set_spacing(5);
    pContentArea->set_margin_start(5);
    pContentArea->set_margin_end(5);
    pContentArea->pack_start(type_frame);
    pContentArea->pack_start(passw_frame);
    if (args.showAutosaveOptions) {
        pContentArea->pack_start(*hbox_autosave);
    }
    pContentArea->show_all();

    auto on_radiobutton_savetype_toggled = [&](){
        if ( radiobutton_sqlite_pass_protected.get_active() ||
             radiobutton_xml_pass_protected.get_active() )
        {
            passw_frame.set_sensitive(true);
            entry_passw_1.grab_focus();
        }
        else {
            passw_frame.set_sensitive(false);
        }
    };
    auto on_key_press_edit_data_storage_type_dialog = [&](GdkEventKey* pEventKey)->bool{
        if (GDK_KEY_Return == pEventKey->keyval or GDK_KEY_KP_Enter == pEventKey->keyval) {
            pButtonOk->grab_focus();
            pButtonOk->clicked();
            return true;
        }
        if (GDK_KEY_Escape == pEventKey->keyval) {
            pButtonCancel->grab_focus();
            pButtonCancel->clicked();
            return true;
        }
        return false;
    };
    radiobutton_sqlite_not_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_sqlite_pass_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_xml_not_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_xml_pass_protected.signal_toggled().connect(on_radiobutton_savetype_toggled);
    radiobutton_multifile.signal_toggled().connect(on_radiobutton_savetype_toggled);
    dialog.signal_key_press_event().connect(on_key_press_edit_data_storage_type_dialog, false/*call me before other*/);
    dialog.signal_show().connect([&dialog]() {
        dialog.set_focus_visible(false);
    });

    const int response = dialog.run();
    dialog.hide();

    bool retVal{Gtk::RESPONSE_ACCEPT == response};
    if (retVal) {
        if (radiobutton_multifile.get_active()) {
            args.ctDocType = CtDocType::MultiFile;
        }
        else if (radiobutton_xml_not_protected.get_active() or radiobutton_xml_pass_protected.get_active()) {
            args.ctDocType = CtDocType::XML;
        }
        else {
            args.ctDocType = CtDocType::SQLite;
        }
        args.ctDocEncrypt = radiobutton_sqlite_pass_protected.get_active() or radiobutton_xml_pass_protected.get_active() ?
                            CtDocEncrypt::True : CtDocEncrypt::False;
        if (CtDocEncrypt::True == args.ctDocEncrypt) {
            args.password = entry_passw_1.get_text();
            if (args.password.empty()) {
                error_dialog(_("The Password Fields Must be Filled."), *pCtMainWin);
                retVal = false;
            }
            else if (args.password != entry_passw_2.get_text()) {
                error_dialog(_("The Two Inserted Passwords Do Not Match."), *pCtMainWin);
                retVal = false;
            }
        }
    }
    return retVal;
#endif
}

CtYesNoCancel CtDialogs::exit_save_dialog(CtMainWin& ct_main_win)
{
#if GTK_MAJOR_VERSION >= 4
    (void)ct_main_win;
    return CtYesNoCancel::Cancel;
#else
    Gtk::Dialog dialog = Gtk::Dialog(_("Warning"),
                                     ct_main_win,
                                     Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT);

    (void)CtMiscUtil::dialog_add_button(&dialog, _("Discard"), Gtk::RESPONSE_NO, "ct_clear");
    Gtk::Button* pButtonCancel = CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_CANCEL, "ct_cancel");
    Gtk::Button* pButtonSave = CtMiscUtil::dialog_add_button(&dialog, _("Save"), Gtk::RESPONSE_YES, "ct_save", true/*isDefault*/);

    dialog.set_default_size(350, 150);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    CtDialogs::apply_parent_keep_above(dialog, ct_main_win);
    Gtk::Image image;
    image.set_from_icon_name("ct_warning", Gtk::ICON_SIZE_DIALOG);
    Gtk::Label label(Glib::ustring("<b>")+_("The Current Document was Updated.")+"</b>\n\n<b>"+_("Do you want to Save the Changes?")+"</b>");
    label.set_use_markup(true);
    Gtk::Box hbox{Gtk::ORIENTATION_HORIZONTAL, 5/*spacing*/};
    hbox.pack_start(image);
    hbox.pack_start(label);
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->pack_start(hbox);
    auto on_key_press_dialog = [&](GdkEventKey* pEventKey)->bool{
        if (GDK_KEY_Return == pEventKey->keyval or GDK_KEY_KP_Enter == pEventKey->keyval) {
            pButtonSave->grab_focus();
            pButtonSave->clicked();
            return true;
        }
        if (GDK_KEY_Escape == pEventKey->keyval) {
            pButtonCancel->grab_focus();
            pButtonCancel->clicked();
            return true;
        }
        return false;
    };
    dialog.signal_key_press_event().connect(on_key_press_dialog, false/*call me before other*/);
    pContentArea->show_all();
    const int response = dialog.run();
    dialog.hide();
    if (Gtk::RESPONSE_YES == response) {
        return CtYesNoCancel::Yes;
    }
    if (Gtk::RESPONSE_NO == response) {
        return CtYesNoCancel::No;
    }
    return CtYesNoCancel::Cancel;
#endif
}

bool CtDialogs::exec_code_confirm_dialog(CtMainWin& ct_main_win,
                                         const std::string& syntax_highl,
                                         const Glib::ustring& code_txt)
{
#if GTK_MAJOR_VERSION >= 4
    (void)ct_main_win; (void)syntax_highl; (void)code_txt;
    return false;
#else
    Gtk::Dialog dialog = Gtk::Dialog(_("Warning"),
                                     ct_main_win,
                                     Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT);

Gtk::Button* pButtonCancel = CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_CANCEL, "ct_cancel");
    Gtk::Button* pButtonExecute = CtMiscUtil::dialog_add_button(&dialog, _("Execute"), Gtk::RESPONSE_YES, "ct_execute", true/*isDefault*/);

    dialog.set_default_size(350, 150);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    CtDialogs::apply_parent_keep_above(dialog, ct_main_win);
    Gtk::Image image;
    image.set_from_icon_name(ct_main_win.get_code_icon_name(syntax_highl), Gtk::ICON_SIZE_DIALOG);
    image.set_tooltip_text(syntax_highl);
    Gtk::Label label{Glib::ustring{"<b>"}+_("Do you want to Execute the Code?")+"</b>"};
    label.set_use_markup(true);
    Gtk::Label label_separator{" "};
    Gtk::Box hbox{Gtk::ORIENTATION_HORIZONTAL, 5/*spacing*/};
    hbox.pack_start(image);
    hbox.pack_start(label);
    Gtk::Label code_preview;
    if (code_txt.size() < 200) {
        code_preview.set_markup(Glib::ustring{"<tt>"} + code_txt + "</tt>");
    }
    else {
        code_preview.set_markup(Glib::ustring{"<tt>"} + code_txt.substr(0, 200) + " ...</tt>");
    }
    Gtk::CheckButton checkbutton_code_exec_confirm{_("Ask Confirmation Before Executing the Code")};
    checkbutton_code_exec_confirm.set_active(ct_main_win.get_ct_config()->codeExecConfirm);
    checkbutton_code_exec_confirm.set_can_focus(false);
#if defined(HAVE_VTE)
    Gtk::CheckButton checkbutton_code_exec_vte{_("Use Internal Terminal")};
    checkbutton_code_exec_vte.set_active(ct_main_win.get_ct_config()->codeExecVte);
    checkbutton_code_exec_vte.set_can_focus(false);
#endif // HAVE_VTE
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->pack_start(hbox);
    pContentArea->pack_start(code_preview);
    pContentArea->pack_start(label_separator);
    pContentArea->pack_start(checkbutton_code_exec_confirm);
#if defined(HAVE_VTE)
    pContentArea->pack_start(checkbutton_code_exec_vte);
#endif // HAVE_VTE
    auto on_key_press_dialog = [&](GdkEventKey* pEventKey)->bool{
        if (GDK_KEY_Return == pEventKey->keyval or GDK_KEY_KP_Enter == pEventKey->keyval) {
            pButtonExecute->grab_focus();
            pButtonExecute->clicked();
            return true;
        }
        if (GDK_KEY_Escape == pEventKey->keyval) {
            pButtonCancel->grab_focus();
            pButtonCancel->clicked();
            return true;
        }
        return false;
    };
    dialog.signal_key_press_event().connect(on_key_press_dialog, false/*call me before other*/);
    checkbutton_code_exec_confirm.signal_toggled().connect([&](){
        ct_main_win.get_ct_config()->codeExecConfirm = checkbutton_code_exec_confirm.get_active();
    });
#if defined(HAVE_VTE)
    checkbutton_code_exec_vte.signal_toggled().connect([&](){
        ct_main_win.get_ct_config()->codeExecVte = checkbutton_code_exec_vte.get_active();
    });
#endif // HAVE_VTE
    pContentArea->show_all();
    const int response = dialog.run();
    dialog.hide();
    if (Gtk::RESPONSE_YES == response) {
        return true;
    }
    return false;
#endif
}

// Application About Dialog
#if GTK_MAJOR_VERSION >= 4
void CtDialogs::dialog_about(Gtk::Window& parent, Glib::RefPtr<Gtk::IconPaintable> icon)
#else
void CtDialogs::dialog_about(Gtk::Window& parent, Glib::RefPtr<Gdk::Pixbuf> icon)
#endif
{
    #if GTK_MAJOR_VERSION >= 4
    auto* dialog = new Gtk::AboutDialog();
    dialog->set_program_name("CherryTree");
    dialog->set_version(CtConst::CT_VERSION);
    dialog->set_copyright("Copyright © 2009-2027\n"
                         "Giuseppe Penone <giuspen@gmail.com>\n"
                         "Evgenii Gurianov <https://github.com/txe>");
    dialog->set_comments(_("A Hierarchical Note Taking Application, featuring Rich Text and Syntax Highlighting"));
    dialog->set_license(_(R"STR(
This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
MA 02110-1301, USA.
)STR"));
    dialog->set_website("https://www.giuspen.net/cherrytree/");
    dialog->set_authors({"Giuseppe Penone <giuspen@gmail.com>", "Evgenii Gurianov <https://github.com/txe>"});
#if GTKMM_MAJOR_VERSION >= 4
    if (icon)
        dialog->set_logo(icon);
#else
    if (icon)
        dialog->set_logo(icon);
#endif
    dialog->set_artists({"Ugo Yak <https://www.instagram.com/ugoyak.art/>", "SVG Repo <https://www.svgrepo.com/>", "OCAL <http://www.openclipart.org/>", "Zeltak <zeltak@gmail.com>", "Angelo Penone <angelo.penone@gmail.com>"});
    dialog->set_translator_credits(_get_translator_credits());
    dialog->set_logo(icon);
    dialog->set_title(_("About CherryTree"));

    dialog->signal_activate_link().connect([](const Glib::ustring& link){
       fs::open_weblink(link);
       return true;
    }, false);

    dialog->set_transient_for(parent);
#if GTK_MAJOR_VERSION < 4
    dialog->set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog->property_destroy_with_parent() = true;
    dialog->set_modal(true);
    dialog->run();
#else
    // GTK4 present() is async, so keep dialog alive until it is hidden.
    dialog->set_modal(true);
    dialog->set_hide_on_close(true);
    dialog->signal_hide().connect([dialog]() {
        delete dialog;
    });
    dialog->present();
#endif
    #else
    auto dialog = Gtk::AboutDialog();
    dialog.set_program_name("CherryTree");
    dialog.set_version(CtConst::CT_VERSION);
    dialog.set_copyright("Copyright © 2009-2027\n"
                         "Giuseppe Penone <giuspen@gmail.com>\n"
                         "Evgenii Gurianov <https://github.com/txe>");
    dialog.set_comments(_("A Hierarchical Note Taking Application, featuring Rich Text and Syntax Highlighting"));
    dialog.set_license(_(R"STR(
This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
MA 02110-1301, USA.
)STR"));
    dialog.set_website("https://www.giuspen.net/cherrytree/");
    dialog.set_authors({"Giuseppe Penone <giuspen@gmail.com>", "Evgenii Gurianov <https://github.com/txe>"});
    if (icon)
        dialog.set_logo(icon);
    dialog.set_artists({"Ugo Yak <https://www.instagram.com/ugoyak.art/>", "SVG Repo <https://www.svgrepo.com/>", "OCAL <http://www.openclipart.org/>", "Zeltak <zeltak@gmail.com>", "Angelo Penone <angelo.penone@gmail.com>"});
    dialog.set_translator_credits(_get_translator_credits());
    dialog.set_logo(icon);
    dialog.set_title(_("About CherryTree"));

    dialog.signal_activate_link().connect([](const Glib::ustring& link){
       fs::open_weblink(link);
       return true;
    }, false);

    dialog.set_transient_for(parent);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.property_destroy_with_parent() = true;
    dialog.set_modal(true);
    dialog.run();
    #endif
}

void CtDialogs::summary_info_dialog(CtMainWin* pCtMainWin, const CtSummaryInfo& summaryInfo)
{
#if GTK_MAJOR_VERSION >= 4
    (void)pCtMainWin; (void)summaryInfo;
    return;
#else
    Gtk::Dialog dialog = Gtk::Dialog{_("Tree Summary Information"),
                                     *pCtMainWin,
                                     Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};

    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done");

    dialog.set_default_size(400, 300);
    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    CtDialogs::apply_parent_keep_above(dialog, *pCtMainWin);
    Gtk::Grid grid;
    grid.property_margin() = 6;
    grid.set_row_spacing(4);
    grid.set_column_spacing(8);
    grid.set_row_homogeneous(true);
    Gtk::Label label_rt_key;
    label_rt_key.set_markup(Glib::ustring{"<b>"} + _("Number of Rich Text Nodes") + "</b>");
    grid.attach(label_rt_key, 0, 0, 1, 1);
    Gtk::Label label_rt_val{std::to_string(summaryInfo.nodes_rich_text_num)};
    grid.attach(label_rt_val, 1, 0, 1, 1);
    Gtk::Label label_pt_key;
    label_pt_key.set_markup(Glib::ustring{"<b>"} + _("Number of Plain Text Nodes") + "</b>");
    grid.attach(label_pt_key, 0, 1, 1, 1);
    Gtk::Label label_pt_val{std::to_string(summaryInfo.nodes_plain_text_num)};
    grid.attach(label_pt_val, 1, 1, 1, 1);
    Gtk::Label label_co_key;
    label_co_key.set_markup(Glib::ustring{"<b>"} + _("Number of Code Nodes") + "</b>");
    grid.attach(label_co_key, 0, 2, 1, 1);
    Gtk::Label label_co_val{std::to_string(summaryInfo.nodes_code_num)};
    grid.attach(label_co_val, 1, 2, 1, 1);
    Gtk::Label label_im_key;
    label_im_key.set_markup(Glib::ustring{"<b>"} + _("Number of Images") + "</b>");
    grid.attach(label_im_key, 0, 3, 1, 1);
    Gtk::Label label_im_val{std::to_string(summaryInfo.images_num)};
    grid.attach(label_im_val, 1, 3, 1, 1);
    Gtk::Label label_lx_key;
    label_lx_key.set_markup(Glib::ustring{"<b>"} + _("Number of LatexBoxes") + "</b>");
    grid.attach(label_lx_key, 0, 4, 1, 1);
    Gtk::Label label_lx_val{std::to_string(summaryInfo.latexes_num)};
    grid.attach(label_lx_val, 1, 4, 1, 1);
    Gtk::Label label_ef_key;
    label_ef_key.set_markup(Glib::ustring{"<b>"} + _("Number of Embedded Files") + "</b>");
    grid.attach(label_ef_key, 0, 5, 1, 1);
    Gtk::Label label_ef_val{std::to_string(summaryInfo.embfile_num)};
    grid.attach(label_ef_val, 1, 5, 1, 1);
    Gtk::Label label_ta_key;
    label_ta_key.set_markup(Glib::ustring{"<b>"} + _("Number of Tables") + "</b>");
    grid.attach(label_ta_key, 0, 6, 1, 1);
    Gtk::Label label_ta_val{fmt::format("{} + {}", summaryInfo.heavytables_num, summaryInfo.lighttables_num)};
    grid.attach(label_ta_val, 1, 6, 1, 1);
    Gtk::Label label_cb_key;
    label_cb_key.set_markup(Glib::ustring{"<b>"} + _("Number of CodeBoxes") + "</b>");
    grid.attach(label_cb_key, 0, 7, 1, 1);
    Gtk::Label label_cb_val{std::to_string(summaryInfo.codeboxes_num)};
    grid.attach(label_cb_val, 1, 7, 1, 1);
    Gtk::Label label_an_key;
    label_an_key.set_markup(Glib::ustring{"<b>"} + _("Number of Anchors") + "</b>");
    grid.attach(label_an_key, 0, 8, 1, 1);
    Gtk::Label label_an_val{std::to_string(summaryInfo.anchors_num)};
    grid.attach(label_an_val, 1, 8, 1, 1);
    Gtk::Label label_shared_key;
    label_shared_key.set_markup(Glib::ustring{"<b>"} + _("Number of Shared Nodes / Groups") + "</b>");
    grid.attach(label_shared_key, 0, 9, 1, 1);
    Gtk::Label label_shared_val{fmt::format("{} / {}", summaryInfo.nodes_shared_tot, summaryInfo.nodes_shared_groups)};
    grid.attach(label_shared_val, 1, 9, 1, 1);
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->pack_start(grid);
    pContentArea->show_all();
    dialog.run();
    dialog.hide();
#endif
}

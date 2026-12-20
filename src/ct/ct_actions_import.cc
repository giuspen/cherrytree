/*
 * ct_actions_import.cc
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

#include "ct_actions.h"
#include "ct_clipboard.h"
#include "ct_imports.h"
#include "ct_storage_control.h"
#include "ct_export2html.h"
#include "ct_storage_xml.h"
#include "ct_logging.h"
#include <optional>

// GtkSourceView 5 removed begin/end_not_undoable_action
#if GTK_SOURCE_MAJOR_VERSION >= 5
#define CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(buf) /* no-op */
#define CT_SOURCE_BUFFER_END_NOT_UNDOABLE(buf)   /* no-op */
#else
#define CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(buf) gtk_source_buffer_begin_not_undoable_action(buf)
#define CT_SOURCE_BUFFER_END_NOT_UNDOABLE(buf)   gtk_source_buffer_end_not_undoable_action(buf)
#endif

static std::optional<Gtk::TreeModel::iterator> select_parent_dialog(CtMainWin* pCtMainWin)
{
    #if GTKMM_MAJOR_VERSION >= 4
    if (!pCtMainWin->tree_cursor_iter()) {
        return Gtk::TreeModel::iterator{};
    }
    Gtk::Dialog dialog{_("Who is the Parent?"), *pCtMainWin, true/*modal*/, true/*use_header_bar*/};
    dialog.add_button(_("Cancel"), Gtk::ResponseType::REJECT);
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_response(Gtk::ResponseType::ACCEPT);
    dialog.set_default_size(350, -1);

    Gtk::CheckButton radiobutton_root{_("The Tree Root")};
    Gtk::CheckButton radiobutton_curr_node{_("The Selected Node")};
    radiobutton_curr_node.set_group(radiobutton_root);
    radiobutton_root.set_active(true);
    auto pContentArea = dialog.get_content_area();
    pContentArea->append(radiobutton_root);
    pContentArea->append(radiobutton_curr_node);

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

    if (response == Gtk::ResponseType::ACCEPT) {
        if (radiobutton_curr_node.get_active()) {
            return pCtMainWin->tree_cursor_iter();
        }
        return Gtk::TreeModel::iterator{};
    }
    return std::nullopt;
    #else
    if (!pCtMainWin->tree_cursor_iter()) {
        return Gtk::TreeModel::iterator{};
    }
    Gtk::Dialog dialog{_("Who is the Parent?"),
                       *pCtMainWin,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    dialog.set_transient_for(*pCtMainWin);

    (void)CtMiscUtil::dialog_add_button(&dialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);

    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.set_default_size(350, -1);

    Gtk::RadioButton radiobutton_root{_("The Tree Root")};
    Gtk::RadioButton radiobutton_curr_node{_("The Selected Node")};
    radiobutton_curr_node.join_group(radiobutton_root);
    auto pContentArea = dialog.get_content_area();
    pContentArea->pack_start(radiobutton_root);
    pContentArea->pack_start(radiobutton_curr_node);
    pContentArea->show_all();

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
    dialog.signal_show().connect([&dialog]() {
        dialog.set_focus_visible(false);
    });

    if (dialog.run() == Gtk::RESPONSE_ACCEPT) {
        if (radiobutton_curr_node.get_active()) {
            return pCtMainWin->tree_cursor_iter();
        }
        return Gtk::TreeModel::iterator{};
    }
    return std::nullopt;
    #endif
}

static bool select_text_import_encoding(CtMainWin* pCtMainWin, CtImporterInterface* importer)
{
    auto plainTextImporter = dynamic_cast<CtPlainTextImport*>(importer);
    if (not plainTextImporter) return true;

    auto model = CtChooseDialogListStore::create();
    model->add_row("", "", _("Automatic"));
    GSList* encodings = gtk_source_encoding_get_all();
    for (GSList* item = encodings; item; item = item->next) {
        const auto encoding = static_cast<const GtkSourceEncoding*>(item->data);
        const char* charset = gtk_source_encoding_get_charset(encoding);
        model->add_row("", charset, Glib::ustring{charset} + " - " + gtk_source_encoding_get_name(encoding));
    }
    g_slist_free(encodings);
    const auto selected = CtDialogs::choose_item_dialog(
        *pCtMainWin, _("Select Text Encoding (applies to all imported files)"),
        model, _("Encoding"), "0", std::make_pair(450, 450));
    if (not selected) return false;
    const Glib::ustring encoding = (*selected)[model->columns.key];
    plainTextImporter->set_encoding(encoding.raw());
    return true;
}

// Import a node from a html file
void CtActions::import_node_from_html_file()
{
    CtHtmlImport importer(_pCtConfig);
    _import_from_file(&importer);
}

// Import a directory of html files - non recursive
void CtActions::import_node_from_html_directory()
{
    CtHtmlImport importer(_pCtConfig);
    _import_from_dir(&importer, "");
}

void CtActions::import_nodes_from_ct_folder()
{
    try {
        const std::string folder_path = CtDialogs::folder_select_dialog(_pCtMainWin, _pCtConfig->pickDirImport);
        if (folder_path.empty()) return; // No folder selected
        _pCtConfig->pickDirImport = Glib::path_get_dirname(folder_path);

        std::optional<Gtk::TreeModel::iterator> parent_iter = select_parent_dialog(_pCtMainWin);
        if (not parent_iter.has_value()) {
            return;
        }

        // Add the nodes through the storage type
        _pCtMainWin->get_ct_storage()->add_nodes_from_storage(folder_path, parent_iter.value(), true/*is_folder*/);
    }
    catch(std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_nodes_from_ct_file()
{
    try {
        CtDialogs::CtFileSelectArgs args{};
        args.curr_folder = _pCtConfig->pickDirImport;
        args.filter_name = _("CherryTree File");
        args.filter_pattern.push_back("*.ctb"); // macos doesn't understand *.ct*
        args.filter_pattern.push_back("*.ctx");
        args.filter_pattern.push_back("*.ctd");
        args.filter_pattern.push_back("*.ctz");

        const std::string file_path = CtDialogs::file_select_dialog(_pCtMainWin, args);
        if (file_path.empty()) return; // No file selected
        _pCtConfig->pickDirImport = Glib::path_get_dirname(file_path);

        std::optional<Gtk::TreeModel::iterator> parent_iter = select_parent_dialog(_pCtMainWin);
        if (not parent_iter.has_value()) {
            return;
        }

        // Add the nodes through the storage type
        _pCtMainWin->get_ct_storage()->add_nodes_from_storage(file_path, parent_iter.value(), false/*is_folder*/);
    }
    catch(std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_node_from_plaintext_file()
{
    CtPlainTextImport importer(_pCtConfig);
    _import_from_file(&importer);
}

void CtActions::import_nodes_from_plaintext_directory()
{
    CtPlainTextImport importer(_pCtConfig);
    _import_from_dir(&importer, "");
}

void CtActions::import_node_from_md_file()
{
    CtMDImport importer(_pCtConfig);
    _import_from_file(&importer);
}

void CtActions::import_nodes_from_md_directory()
{
    CtMDImport importer(_pCtConfig);
    _import_from_dir(&importer, "");
}

void CtActions::import_nodes_from_zim_directory()
{
    CtZimImport importer{_pCtConfig};
    _import_from_dir(&importer, Glib::build_filename(Glib::get_home_dir(), "Notebooks", "Notes"));
}

void CtActions::import_nodes_from_gnote_directory()
{
    CtTomboyImport importer(_pCtConfig);
    _import_from_dir(&importer, Glib::build_filename(g_get_user_data_dir(), "gnote"));
}

void CtActions::import_nodes_from_tomboy_directory()
{
    CtTomboyImport importer(_pCtConfig);
    _import_from_dir(&importer, Glib::build_filename(g_get_user_data_dir(), "tomboy"));
}

void CtActions::import_nodes_from_keepnote_directory() {
    try {
        CtKeepnoteImport importer(_pCtConfig);
        _import_from_dir(&importer, "");
    } catch(const std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_nodes_from_treepad_file()
{
    try {
        CtTreepadImporter importer;
        _import_from_file(&importer, true/*dummy_root*/);
    } catch(const std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_nodes_from_mempad_file()
{
    try {
        CtMempadImporter importer;
        _import_from_file(&importer, true/*dummy_root*/);
    } catch(const std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_nodes_from_indented_list_file()
{
    try {
        CtIndentedListImporter importer;
        _import_from_file(&importer, true/*dummy_root*/);
    } catch(const std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_nodes_from_leo_file()
{
    try {
        CtLeoImporter importer;
        _import_from_file(&importer);
    } catch(const std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_nodes_from_rednotebook_html()
{
    try {
        CtRedNotebookImporter importer{_pCtConfig};
        _import_from_file(&importer);
    } catch(const std::exception& e) {
        spdlog::error("{}: {}", __FUNCTION__, e.what());
    }
}

void CtActions::import_nodes_from_notecase_html()
{
    CtNoteCaseHTMLImporter importer{_pCtConfig};
    _import_from_file(&importer);
}

void CtActions::_import_from_file(CtImporterInterface* importer, const bool dummy_root)
{
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder = _pCtConfig->pickDirImport;
    args.filter_name = importer->file_pattern_name();
    args.filter_pattern = importer->file_patterns();
    args.filter_mime = importer->file_mime_types();
    const std::string filepath = CtDialogs::file_select_dialog(_pCtMainWin, args);
    if (filepath.empty()) return;
    spdlog::debug("{} {}", __FUNCTION__, filepath);
    _pCtConfig->pickDirImport = Glib::path_get_dirname(filepath);

    if (not select_text_import_encoding(_pCtMainWin, importer)) return;
    try {
        std::unique_ptr<CtImportedNode> pNode = importer->import_file(filepath);
        if (pNode) {
            _create_imported_nodes(pNode.get(), dummy_root);
        }
    }
    catch (std::exception& ex) {
        spdlog::error("import exception: {}", ex.what());
        if (dynamic_cast<CtPlainTextImport*>(importer)) {
            CtDialogs::error_dialog(str::xml_escape(ex.what()), *_pCtMainWin);
        }
    }
}

void CtActions::_import_from_dir(CtImporterInterface* importer, const std::string& custom_dir)
{
    std::string start_dir = custom_dir.empty() or not fs::is_directory(custom_dir) ? _pCtConfig->pickDirImport : custom_dir;
    std::string import_dir = CtDialogs::folder_select_dialog(_pCtMainWin, start_dir);
    if (import_dir.empty()) return;
    if (custom_dir.empty()) {
        _pCtConfig->pickDirImport = import_dir;
    }
    if (not select_text_import_encoding(_pCtMainWin, importer)) return;
    try {
        auto dir_node = CtImports::traverse_dir(import_dir, importer);
        _create_imported_nodes(dir_node.get());
    }
    catch (std::exception& ex) {
        spdlog::error("import exception: {}", ex.what());
        if (dynamic_cast<CtPlainTextImport*>(importer)) {
            CtDialogs::error_dialog(str::xml_escape(ex.what()), *_pCtMainWin);
        }
    }
}

void CtActions::_create_imported_nodes(CtImportedNode* imported_nodes, const bool dummy_root)
{
    if (not imported_nodes) {
        return;
    }

    // to apply functions to nodes
    std::function<void(CtImportedNode*, std::function<void(CtImportedNode*)>)> f_foreach_node;
    f_foreach_node = [&](CtImportedNode* imported_node, std::function<void(CtImportedNode*)> f_apply) {
        f_apply(imported_node);
        for (auto& node : imported_node->children) {
            f_foreach_node(node.get(), f_apply);
        }
    };

    // setup node id
    std::map<Glib::ustring, gint64> node_ids;
    CtTreeStore& ct_treestore = _pCtMainWin->get_tree_store();
    gint64 max_node_id = ct_treestore.node_id_get();
    f_foreach_node(imported_nodes, [&](CtImportedNode* node) {
        node->node_id = max_node_id++;
        node_ids[node->node_name] = node->node_id;
    });

    // fix broken links, node name -> node id
    f_foreach_node(imported_nodes, [&](CtImportedNode* node) {
        for (auto& broken_link : node->content_broken_links)
            if (node_ids.count(broken_link.first))
                for (xmlpp::Element* link_el : broken_link.second)
                    link_el->set_attribute(CtConst::TAG_LINK, "node " + std::to_string(node_ids[broken_link.first]));
    });

    auto f_create_node = [&](CtImportedNode* imported_node, Gtk::TreeModel::iterator curr_iter, bool is_child) {
        CtNodeData node_data{};
        node_data.name = imported_node->node_name;
        node_data.nodeId = imported_node->node_id;
        node_data.syntax = imported_node->node_syntax;
        node_data.tsCreation = std::time(nullptr);
        node_data.tsLastSave = node_data.tsCreation;
        node_data.sequence = -1;
        if (imported_node->has_content()) {
            Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = _pCtMainWin->get_new_text_buffer();
            #if GTKMM_MAJOR_VERSION < 4
            auto pGtkSourceBuffer = GTK_SOURCE_BUFFER(pTextBuffer->gobj());
            #endif
            CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(pGtkSourceBuffer);
            for (xmlpp::Node* xml_slot : imported_node->xml_content->get_root_node()->get_children("slot")) {
                for (xmlpp::Node* child: xml_slot->get_children()) {
                    Gtk::TextIter insert_iter = pTextBuffer->get_insert()->get_iter();
                    CtStorageXmlHelper{_pCtMainWin}.get_text_buffer_one_slot_from_xml(pTextBuffer, child, node_data.anchoredWidgets, &insert_iter, -1, "");
                }
            }
            CT_SOURCE_BUFFER_END_NOT_UNDOABLE(pGtkSourceBuffer);
            pTextBuffer->set_modified(false);
            node_data.pTextBuffer = pTextBuffer;
        }
        else {
            node_data.pTextBuffer = _pCtMainWin->get_new_text_buffer();
        }

        Gtk::TreeModel::iterator node_iter;
        if (is_child and curr_iter)
            node_iter = ct_treestore.append_node(&node_data, &curr_iter /* as parent */);
        else if (curr_iter)
            node_iter = ct_treestore.insert_node(&node_data, curr_iter /* after */);
        else
            node_iter = ct_treestore.append_node(&node_data);

        CtTreeIter ct_tree_iter = ct_treestore.to_ct_tree_iter(node_iter);
        ct_tree_iter.pending_new_db_node();
        ct_treestore.update_node_aux_icon(ct_tree_iter);
        return node_iter;
    };

    // just create nodes
    std::function<void(Gtk::TreeModel::iterator, CtImportedNode*)> f_create_nodes;
    f_create_nodes = [&](Gtk::TreeModel::iterator curr_iter, CtImportedNode* imported_node) {
        auto iter = f_create_node(imported_node, curr_iter, true);
        for (auto& child : imported_node->children)
            f_create_nodes(iter, child.get());
    };

    std::optional<Gtk::TreeModel::iterator> parent_iter = select_parent_dialog(_pCtMainWin);
    if (not parent_iter.has_value()) {
        return;
    }
    if (not dummy_root and imported_nodes->has_content()) {
        f_create_nodes(parent_iter.value(), imported_nodes);
    }
    else { // skip top if it's dir
        for (auto& child : imported_nodes->children) {
            f_create_nodes(parent_iter.value(), child.get());
        }
    }

    ct_treestore.nodes_sequences_fix(parent_iter.value(), true);
    _pCtMainWin->update_window_save_needed();
}

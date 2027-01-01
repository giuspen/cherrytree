/*
 * ct_storage_xml.cc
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

#include "ct_storage_xml.h"
#include "ct_const.h"
#include "ct_misc_utils.h"
#include <type_traits>
#include <glib/gstdio.h>
#include <cerrno>
#include <libxml++/libxml++.h>
#include <libxml2/libxml/parser.h>
#include "ct_image.h"
#include "ct_codebox.h"
#include "ct_table.h"
#include "ct_main_win.h"
#include "ct_command_bridge.h"
#include "ct_storage_control.h"
#include "ct_storage_multifile.h"
#include "ct_logging.h"
#include "ct_gtk_compat.h"

// GtkSourceView 5 removed begin/end_not_undoable_action
#if GTK_SOURCE_MAJOR_VERSION >= 5
#define CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(buf) /* no-op */
#define CT_SOURCE_BUFFER_END_NOT_UNDOABLE(buf)   /* no-op */
#else
#define CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(buf) gtk_source_buffer_begin_not_undoable_action(buf)
#define CT_SOURCE_BUFFER_END_NOT_UNDOABLE(buf)   gtk_source_buffer_end_not_undoable_action(buf)
#endif

bool CtStorageXml::populate_treestore(const fs::path& file_path, Glib::ustring& error)
{
    try {
        // open file
        std::unique_ptr<xmlpp::DomParser> parser = CtStorageXml::get_parser(file_path);

        CtTreeStore& ct_tree_store = _pCtMainWin->get_tree_store();

        // load bookmarks
        for (xmlpp::Node* xml_node : parser->get_document()->get_root_node()->get_children("bookmarks")) {
            Glib::ustring bookmarks_csv = static_cast<xmlpp::Element*>(xml_node)->get_attribute_value("list");
            for (const auto nodeId : CtStrUtil::gstring_split_to_int64(bookmarks_csv.c_str(), ",")) {
                if (not _isDryRun) {
                    ct_tree_store.bookmarks_add(nodeId);
                }
            }
        }

        // load node tree
        std::list<CtTreeIter> nodes_with_duplicated_id;
        std::list<CtTreeIter> nodes_shared_non_master;
        std::function<void(xmlpp::Element*, const gint64, Gtk::TreeModel::iterator)> f_nodes_from_xml;
        f_nodes_from_xml = [&](xmlpp::Element* xml_element, const gint64 sequence, Gtk::TreeModel::iterator parent_iter) {
            bool has_duplicated_id{false};
            bool is_shared_non_master{false};
            Gtk::TreeModel::iterator new_iter = CtStorageXmlHelper{_pCtMainWin}.node_from_xml(
                xml_element,
                sequence,
                parent_iter,
                -1/*new_id*/,
                &has_duplicated_id,
                &is_shared_non_master,
                nullptr/*pImportedIdsRemap*/,
                _delayed_text_buffers,
                _isDryRun,
                ""/*multifile_dir*/);
            if (has_duplicated_id and not _isDryRun) {
                nodes_with_duplicated_id.push_back(ct_tree_store.to_ct_tree_iter(new_iter));
            }
            if (is_shared_non_master and not _isDryRun) {
                nodes_shared_non_master.push_back(ct_tree_store.to_ct_tree_iter(new_iter));
            }
            gint64 child_sequence{0};
            for (xmlpp::Node* xml_node : xml_element->get_children("node")) {
                f_nodes_from_xml(static_cast<xmlpp::Element*>(xml_node), ++child_sequence, new_iter);
            }
        };
        gint64 sequence{0};
        for (xmlpp::Node* xml_node : parser->get_document()->get_root_node()->get_children("node")) {
            f_nodes_from_xml(static_cast<xmlpp::Element*>(xml_node), ++sequence, Gtk::TreeModel::iterator{});
        }
        // fix duplicated ids by allocating new ids
        // new ids can be allocated only after the whole tree is parsed
        for (CtTreeIter& ctTreeIter : nodes_with_duplicated_id) {
            ctTreeIter.set_node_id(ct_tree_store.node_id_get());
        }
        // populate shared non master nodes now that the master nodes
        // are in the tree
        for (CtTreeIter& ctTreeIter : nodes_shared_non_master) {
            CtNodeData nodeData{};
            ct_tree_store.get_node_data(ctTreeIter, nodeData, false/*loadTextBuffer*/);
            ct_tree_store.update_node_data(ctTreeIter, nodeData);
        }
        return true;
    }
    catch (std::exception& e) {
        error = e.what();
        return false;
    }
}

// The functions of libxml++ that write a file do not notice when the disk is full
static void _write_content(const fs::path& file_path, const std::string& content)
{
    FILE* const pFile = g_fopen(file_path.c_str(), "wb");
    if (not pFile) throw std::runtime_error(file_path.string() + ": " + g_strerror(errno));
    const bool isWritten = content.size() == fwrite(content.data(), 1, content.size(), pFile) and 0 == fflush(pFile);
    const int writeErrno = errno;
    if (0 != fclose(pFile) or not isWritten) {
        throw std::runtime_error(file_path.string() + ": " + g_strerror(isWritten ? errno : writeErrno));
    }
}

// A file that is there is replaced when the new one is complete
static void _write_file(const fs::path& file_path, const std::string& content)
{
    if (not fs::is_regular_file(file_path)) {
        _write_content(file_path, content);
        return;
    }
    fs::path target = file_path;
#ifndef _WIN32
    g_autofree char* pRealPath = ::realpath(file_path.c_str(), nullptr); // a symbolic link stays
    if (pRealPath) target = pRealPath;
#endif // !_WIN32
    const fs::path temporary = CtStorageControl::get_temporary_path(target);
    FILE* const pFile = g_fopen(temporary.c_str(), "wb");
    if (not pFile) {
        // the folder does not accept new files
        _write_content(target, content);
        return;
    }
    fclose(pFile);
    try {
        GStatBuf info;
        if (0 == g_stat(target.c_str(), &info)) (void)g_chmod(temporary.c_str(), info.st_mode & 0777);
        _write_content(temporary, content);
        if (not fs::move_file(temporary, target)) throw std::runtime_error(str::format(_("You Have No Write Access to %s"), target.string()));
    }
    catch (std::exception&) {
        (void)fs::remove(temporary);
        throw;
    }
}

bool CtStorageXml::save_treestore(const fs::path& file_path,
                                  const CtStorageSyncPending&,
                                  Glib::ustring& error,
                                  const CtExporting export_type,
                                  const std::map<gint64, gint64>* pExpoMasterReassign/*= nullptr*/,
                                  const int start_offset/*= 0*/,
                                  const int end_offset/*=-1*/)
{
    // A locked area exists only as an encrypted blob, which this format cannot
    // store. Writing the tree as it stands would silently drop that content, so
    // refuse instead. The UI unlocks and confirms before ever getting here.
    {
        CtProtectedAreas& areas = _pCtMainWin->get_protected_areas();
        for (const gint64 nodeId : areas.area_ids()) {
            if (not areas.is_unlocked(nodeId)) {
                error = _("This format cannot store password protected areas. Unlock them first.");
                return false;
            }
        }
    }
    try {
        xmlpp::Document xml_doc;
        xml_doc.create_root_node(CtConst::APP_NAME);

        if ( CtExporting::NONESAVE == export_type or
             CtExporting::NONESAVEAS == export_type or
             CtExporting::ALL_TREE == export_type )
        {
            // save bookmarks
            xmlpp::Element* p_bookmarks_node = xml_doc.get_root_node()->add_child("bookmarks");
            p_bookmarks_node->set_attribute("list", str::join_numbers(_pCtMainWin->get_tree_store().bookmarks_get(), ","));

            // the timeline is written by CtTimelineStorage (separate file)
        }

        CtStorageCache storage_cache;
        storage_cache.generate_cache(_pCtMainWin, nullptr, true/*for_xml*/);

        // save nodes
        if ( CtExporting::NONESAVE == export_type or
             CtExporting::NONESAVEAS == export_type or
             CtExporting::ALL_TREE == export_type )
        {
            auto ct_tree_iter = _pCtMainWin->get_tree_store().get_ct_iter_first();
            while (ct_tree_iter) {
                _nodes_to_xml(&ct_tree_iter,
                              xml_doc.get_root_node(),
                              &storage_cache,
                              export_type,
                              pExpoMasterReassign,
                              start_offset,
                              end_offset);
                ++ct_tree_iter;
            }
        }
        else {
            CtTreeIter ct_tree_iter = _pCtMainWin->curr_tree_iter();
            _nodes_to_xml(&ct_tree_iter,
                          xml_doc.get_root_node(),
                          &storage_cache,
                          export_type,
                          pExpoMasterReassign,
                          start_offset,
                          end_offset);
        }

        // write file
        _write_file(file_path, xml_doc.write_to_string_formatted());

        return true;
    }
    catch (std::exception& e) {
        error = e.what();
        return false;
    }
}

void CtStorageXml::import_nodes(const fs::path& filepath, const Gtk::TreeModel::iterator& parent_iter)
{
    std::unique_ptr<xmlpp::DomParser> parser = CtStorageXml::get_parser(filepath);

    CtTreeStore& ct_tree_store = _pCtMainWin->get_tree_store();

    std::list<CtTreeIter> nodes_shared_non_master;
    std::map<gint64,gint64>& imported_ids_remap = _importedIds;
    std::function<void(xmlpp::Element*, const gint64 sequence, Gtk::TreeModel::iterator)> f_nodes_from_xml;
    f_nodes_from_xml = [&](xmlpp::Element* xml_element, const gint64 sequence, Gtk::TreeModel::iterator parent_iter) {
        bool is_shared_non_master{false};
        Gtk::TreeModel::iterator new_iter = CtStorageXmlHelper{_pCtMainWin}.node_from_xml(
            xml_element,
            sequence,
            parent_iter,
            ct_tree_store.node_id_get(),
            nullptr/*pHasDuplicatedId*/,
            &is_shared_non_master,
            &imported_ids_remap,
            _delayed_text_buffers,
            _isDryRun,
            ""/*multifile_dir*/);
        CtTreeIter new_ct_iter = ct_tree_store.to_ct_tree_iter(new_iter);
        new_ct_iter.pending_new_db_node();
        if (is_shared_non_master) {
            nodes_shared_non_master.push_back(ct_tree_store.to_ct_tree_iter(new_iter));
        }
        gint64 child_sequence{0};
        for (xmlpp::Node* xml_node : xml_element->get_children("node")) {
            f_nodes_from_xml(static_cast<xmlpp::Element*>(xml_node), ++child_sequence, new_iter);
        }
    };
    gint64 sequence{0};
    for (xmlpp::Node* xml_node : parser->get_document()->get_root_node()->get_children("node")) {
        f_nodes_from_xml(static_cast<xmlpp::Element*>(xml_node), ++sequence, ct_tree_store.to_ct_tree_iter(parent_iter));
    }
    // populate shared non master nodes now that the master nodes
    // are in the tree
    for (CtTreeIter& ctTreeIter : nodes_shared_non_master) {
        // the shared node master id is remapped after the import
        const gint64 origMasterId = ctTreeIter.get_node_shared_master_id();
        const auto it = imported_ids_remap.find(origMasterId);
        if (imported_ids_remap.end() == it) {
            spdlog::error("!! unexp missing master id {} from remap", origMasterId);
        }
        else {
            ctTreeIter.set_node_shared_master_id(it->second);
            CtNodeData nodeData{};
            ct_tree_store.get_node_data(ctTreeIter, nodeData, false/*loadTextBuffer*/);
            ct_tree_store.update_node_data(ctTreeIter, nodeData);
        }
    }
}

Glib::RefPtr<Gtk::TextBuffer> CtStorageXml::get_delayed_text_buffer(const gint64 node_id,
                                                                    const std::string& syntax,
                                                                    std::list<CtAnchoredWidget*>& widgets) const
{
    if (_delayed_text_buffers.count(node_id) == 0) {
        spdlog::error("!! {} node_id {}", __FUNCTION__, node_id);
        return Glib::RefPtr<Gtk::TextBuffer>{};
    }
    try {
        std::shared_ptr<xmlpp::Document> node_buffer = _delayed_text_buffers[node_id];
        auto xml_element = dynamic_cast<xmlpp::Element*>(node_buffer->get_root_node()->get_first_child());
        auto ret_buffer = CtStorageXmlHelper{_pCtMainWin}.create_buffer_and_widgets_from_xml(xml_element, syntax, widgets, nullptr, -1, "");
        if (ret_buffer) {
            _delayed_text_buffers.erase(node_id);
        }
        return ret_buffer;
    }
    catch (const std::exception& e) {
        spdlog::error("!! {} node_id {}: {}", __FUNCTION__, node_id, e.what());
        return Glib::RefPtr<Gtk::TextBuffer>{};
    }
}

void CtStorageXml::_nodes_to_xml(CtTreeIter* ct_tree_iter,
                                 xmlpp::Element* p_node_parent,
                                 CtStorageCache* storage_cache,
                                 const CtExporting export_type,
                                 const std::map<gint64, gint64>* pExpoMasterReassign/*= nullptr*/,
                                 const int start_offset/*= 0*/,
                                 const int end_offset/*= -1*/)
{
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ct_tree_iter->get_node_text_buffer();
    if (not pTextBuffer) {
        throw std::runtime_error(str::format(_("Failed to retrieve the content of the node '%s'"), ct_tree_iter->get_node_name().raw()));
    }
    xmlpp::Element* p_node_node =  CtStorageXmlHelper{_pCtMainWin}.node_to_xml(
        ct_tree_iter,
        p_node_parent,
        std::string{}/*multifile_dir*/,
        storage_cache,
        export_type,
        pExpoMasterReassign,
        start_offset,
        end_offset
    );
    if ( CtExporting::CURRENT_NODE != export_type and
         CtExporting::SELECTED_TEXT != export_type )
    {
        CtTreeIter ct_tree_iter_child = ct_tree_iter->first_child();
        while (ct_tree_iter_child) {
            _nodes_to_xml(&ct_tree_iter_child,
                          p_node_node,
                          storage_cache,
                          export_type,
                          pExpoMasterReassign,
                          start_offset,
                          end_offset);
            ++ct_tree_iter_child;
        }
    }
}

/*static*/std::unique_ptr<xmlpp::DomParser> CtStorageXml::get_parser(const fs::path& file_path)
{
    if (not fs::exists(file_path)) {
        throw std::runtime_error(fmt::format("{} missing", file_path.string()));
    }
    // open file
    auto parser = std::make_unique<xmlpp::DomParser>();
    bool parseOk{true};
    try {
        parser->set_parser_options(xmlParserOption::XML_PARSE_HUGE);
        parser->parse_file(file_path.string());
    }
    catch (xmlpp::exception& e) {
        spdlog::error("{} {} {}", __FUNCTION__, file_path.string(), e.what());

        std::string buffer = Glib::file_get_contents(file_path.string());
        CtStrUtil::convert_if_not_utf8(buffer, true/*sanitise*/);
        parseOk = CtXmlHelper::safe_parse_memory(*parser, buffer);
    }

    if (not parseOk) {
        throw std::runtime_error("xml parse fail");
    }
    if (not parser->get_document()) {
        throw std::runtime_error("document is null");
    }
    if (parser->get_document()->get_root_node()->get_name() != CtConst::APP_NAME) {
        throw std::runtime_error("document contains the wrong node root");
    }
    return parser;
}


// Remove the body from the XML file before parsing.
// Last chance for a node file we definitely can't parse. 
/*static*/std::unique_ptr<xmlpp::DomParser> CtStorageXml::get_parser_header_only(const fs::path &file_path)
{
    auto parser = std::make_unique<xmlpp::DomParser>();
    parser->set_parser_options(xmlParserOption::XML_PARSE_HUGE);

    std::string buffer = Glib::file_get_contents(file_path.string());
    CtStrUtil::convert_if_not_utf8(buffer, true /*sanitise*/);

    // Remove the file content, only keeps headers
    buffer = str::replace_xml_body(buffer, "<rich_text>PARSING ERROR</rich_text>");

    (void)CtXmlHelper::safe_parse_memory(*parser, buffer);

    // Set the node read-only
    auto this_node = (xmlpp::Element*) parser->get_document()->get_root_node()->get_first_child("node");
    this_node->set_attribute("readonly", "1");

    return parser;
}

xmlpp::Element* CtStorageXmlHelper::node_to_xml(const CtTreeIter* ct_tree_iter,
                                                xmlpp::Element* p_node_parent,
                                                const std::string& multifile_dir,
                                                CtStorageCache* storage_cache,
                                                const CtExporting export_type,
                                                const std::map<gint64, gint64>* pExpoMasterReassign/*= nullptr*/,
                                                const int start_offset/*= 0*/,
                                                const int end_offset/*= -1*/)
{
    xmlpp::Element* p_node_node = p_node_parent->add_child("node");
    const gint64 my_node_id = ct_tree_iter->get_node_id();
    p_node_node->set_attribute("unique_id", std::to_string(my_node_id));
    gint64 master_id = ct_tree_iter->get_node_shared_master_id();
    if (CtExporting::SELECTED_TEXT == export_type or
        CtExporting::CURRENT_NODE == export_type)
    {
        // this is the only node that we are exporting, so we certainly drop the master
        if (0 != master_id) master_id = 0;
    }
    else if (CtExporting::CURRENT_NODE_AND_SUBNODES == export_type) {
        if (master_id > 0 and pExpoMasterReassign and 0u != pExpoMasterReassign->count(master_id)) {
            const gint64 reassigned_master_id = pExpoMasterReassign->at(master_id);
            if (reassigned_master_id != my_node_id) {
                master_id = reassigned_master_id;
            }
            else {
                // the reassigned master node is me
                master_id = 0;
            }
        }
    }
    p_node_node->set_attribute("master_id", std::to_string(master_id));
    if (master_id <= 0) {
        p_node_node->set_attribute("name", ct_tree_iter->get_node_name());
        p_node_node->set_attribute("prog_lang", ct_tree_iter->get_node_syntax_highlighting());
        p_node_node->set_attribute("tags", ct_tree_iter->get_node_tags());
        p_node_node->set_attribute("readonly", std::to_string(ct_tree_iter->get_node_read_only()));
        p_node_node->set_attribute("nosearch_me", std::to_string(ct_tree_iter->get_node_is_excluded_from_search()));
        p_node_node->set_attribute("nosearch_ch", std::to_string(ct_tree_iter->get_node_children_are_excluded_from_search()));
        p_node_node->set_attribute("line_wrap", std::to_string(ct_tree_iter->get_node_line_wrap()));
        if (ct_tree_iter->get_node_is_hidden_from_agent()) p_node_node->set_attribute("hide_agent_me", "1");
        if (ct_tree_iter->get_node_children_are_hidden_from_agent()) p_node_node->set_attribute("hide_agent_ch", "1");
        p_node_node->set_attribute("custom_icon_id", std::to_string(ct_tree_iter->get_node_custom_icon_id()));
        p_node_node->set_attribute("is_bold", std::to_string(ct_tree_iter->get_node_is_bold()));
        p_node_node->set_attribute("is_italic", std::to_string(ct_tree_iter->get_node_is_italic()));
        p_node_node->set_attribute("is_underline", std::to_string(ct_tree_iter->get_node_is_underline()));
        p_node_node->set_attribute("is_strikethrough", std::to_string(ct_tree_iter->get_node_is_strikethrough()));
        p_node_node->set_attribute("foreground", ct_tree_iter->get_node_foreground());
        p_node_node->set_attribute("ts_creation", std::to_string(ct_tree_iter->get_node_creating_time()));
        p_node_node->set_attribute("ts_lastsave", std::to_string(ct_tree_iter->get_node_modification_time()));

        Glib::RefPtr<Gtk::TextBuffer> buffer = ct_tree_iter->get_node_text_buffer();
        save_buffer_no_widgets_to_xml(p_node_node, buffer, start_offset, end_offset, 'n');

        for (CtAnchoredWidget* pAnchoredWidget : ct_tree_iter->get_anchored_widgets(start_offset, end_offset)) {
            pAnchoredWidget->to_xml(p_node_node, start_offset > 0 ? -start_offset : 0, storage_cache, multifile_dir);
        }

        // serialize drawing canvases from the document model
        auto* bridge = _pCtMainWin->get_command_bridge();
        if (bridge && bridge->isActive()) {
            auto nodeModel = bridge->getDocumentModel()->getNodeById(my_node_id);
            if (nodeModel) {
                CtXmlHelper::drawing_canvases_to_xml(p_node_node, nodeModel->getDrawingCanvases());
            }
        }
    }
    return p_node_node;
}

Gtk::TreeModel::iterator CtStorageXmlHelper::node_from_xml(CT_XML_CONST xmlpp::Element* xml_element,
                                                const gint64 sequence,
                                                const Gtk::TreeModel::iterator parent_iter,
                                                const gint64 new_id,
                                                bool* pHasDuplicatedId,
                                                bool* pIsSharedNonMaster,
                                                std::map<gint64,gint64>* pImportedIdsRemap,
                                                CtDelayedTextBufferMap& delayed_text_buffers,
                                                const bool isDryRun,
                                                const std::string& multifile_dir)
{
    CtNodeData node_data{};
    const gint64 readNodeId = CtStrUtil::gint64_from_gstring(xml_element->get_attribute_value("unique_id").c_str());
    if (-1 == new_id) {
        // use the id found in the xml
        node_data.nodeId = readNodeId;
    }
    else {
        // use the passed new_id
        node_data.nodeId = new_id;
        if (pImportedIdsRemap) (*pImportedIdsRemap)[readNodeId] = new_id;
    }
    node_data.sharedNodesMasterId = CtStrUtil::gint64_from_gstring(xml_element->get_attribute_value("master_id").c_str());
    node_data.sequence = sequence;
    if (node_data.sharedNodesMasterId <= 0) {
        node_data.name = xml_element->get_attribute_value("name");
        node_data.syntax = xml_element->get_attribute_value("prog_lang");
        if (node_data.syntax.empty()) node_data.syntax = CtConst::RICH_TEXT_ID;
        node_data.tags = xml_element->get_attribute_value("tags");
        node_data.isReadOnly = CtStrUtil::is_str_true(xml_element->get_attribute_value("readonly"));
        node_data.excludeMeFromSearch = CtStrUtil::is_str_true(xml_element->get_attribute_value("nosearch_me"));
        node_data.excludeChildrenFromSearch = CtStrUtil::is_str_true(xml_element->get_attribute_value("nosearch_ch"));
        node_data.lineWrap = CtStrUtil::is_str_true(xml_element->get_attribute_value("line_wrap"));
        node_data.hideMeFromAgent = CtStrUtil::is_str_true(xml_element->get_attribute_value("hide_agent_me"));
        node_data.hideChildrenFromAgent = CtStrUtil::is_str_true(xml_element->get_attribute_value("hide_agent_ch"));
        node_data.customIconId = (guint32)CtStrUtil::gint64_from_gstring(xml_element->get_attribute_value("custom_icon_id").c_str());
        node_data.isBold = CtStrUtil::is_str_true(xml_element->get_attribute_value("is_bold"));
        node_data.isItalic = CtStrUtil::is_str_true(xml_element->get_attribute_value("is_italic"));
        node_data.isUnderline = CtStrUtil::is_str_true(xml_element->get_attribute_value("is_underline"));
        node_data.isStrikethrough = CtStrUtil::is_str_true(xml_element->get_attribute_value("is_strikethrough"));
        node_data.foregroundRgb24 = xml_element->get_attribute_value("foreground");
        node_data.tsCreation = CtStrUtil::gint64_from_gstring(xml_element->get_attribute_value("ts_creation").c_str());
        node_data.tsLastSave = CtStrUtil::gint64_from_gstring(xml_element->get_attribute_value("ts_lastsave").c_str());
    }
    else if (pIsSharedNonMaster) {
        *pIsSharedNonMaster = true;
    }

    // parse drawing canvases (always, even for shared nodes — they're per-node)
    node_data.drawingCanvases = CtXmlHelper::drawing_canvases_from_xml(xml_element);

    if (isDryRun) {
        return Gtk::TreeModel::iterator{};
    }

    if (-1 == new_id) {
        // use the id found in the xml
        if (delayed_text_buffers.count(node_data.nodeId) != 0) {
            spdlog::debug("node has duplicated id {}, will be fixed", node_data.nodeId);
            if (pHasDuplicatedId) *pHasDuplicatedId = true;
            // create buffer now because we cannot put a duplicate id in _delayed_text_buffers
            // the id will be fixed on top level code
            node_data.pTextBuffer = create_buffer_and_widgets_from_xml(xml_element, node_data.syntax, node_data.anchoredWidgets, nullptr, -1, multifile_dir);
        }
        else {
            // because of widgets which are slow to insert for now, delay creating buffers
            // save node data in a separate document
            auto node_buffer = std::make_shared<xmlpp::Document>();
            node_buffer->create_root_node("root")->import_node(xml_element);
            delayed_text_buffers[node_data.nodeId] = node_buffer;
        }
    }
    else {
        // (use the passed new_id)
        // create buffer now because imported document will be closed
        node_data.pTextBuffer = create_buffer_and_widgets_from_xml(xml_element, node_data.syntax, node_data.anchoredWidgets, nullptr, -1, multifile_dir);
    }
    return _pCtMainWin->get_tree_store().append_node(&node_data, &parent_iter);
}

Glib::RefPtr<Gtk::TextBuffer> CtStorageXmlHelper::create_buffer_and_widgets_from_xml(CT_XML_CONST xmlpp::Element* parent_xml_element,
                                                                                     const Glib::ustring&/*syntax*/,
                                                                                     std::list<CtAnchoredWidget*>& widgets,
                                                                                     Gtk::TextIter* text_insert_pos,
                                                                                     const int force_offset,
                                                                                     const std::string& multifile_dir)
{
    Glib::RefPtr<Gtk::TextBuffer> pBuffer = _pCtMainWin->get_new_text_buffer();
    bool error{false};
    #if GTK_SOURCE_MAJOR_VERSION < 5
    auto pGtkSourceBuffer = GTK_SOURCE_BUFFER(pBuffer->gobj());
    #endif
    CT_SOURCE_BUFFER_BEGIN_NOT_UNDOABLE(pGtkSourceBuffer);
    for (xmlpp::Node* xml_slot : parent_xml_element->get_children()) {
        try {
            if (not get_text_buffer_one_slot_from_xml(pBuffer, xml_slot, widgets, text_insert_pos, force_offset, multifile_dir)) {
                error = true;
                break;
            }
        }
        catch (const std::exception& e) {
            spdlog::error("!! {} slot error: {}", __FUNCTION__, e.what());
        }
    }
    CT_SOURCE_BUFFER_END_NOT_UNDOABLE(pGtkSourceBuffer);
    pBuffer->set_modified(false);
    return error ? Glib::RefPtr<Gtk::TextBuffer>{} : pBuffer;
}

bool CtStorageXmlHelper::get_text_buffer_one_slot_from_xml(Glib::RefPtr<Gtk::TextBuffer> buffer,
                                                           xmlpp::Node* slot_node,
                                                           std::list<CtAnchoredWidget*>& widgets,
                                                           Gtk::TextIter* text_insert_pos,
                                                           const int force_offset,
                                                           const std::string& multifile_dir,
                                                           const Glib::ustring& overrideJustification)
{
    xmlpp::Element* slot_element = static_cast<xmlpp::Element*>(slot_node);
    Glib::ustring slot_element_name = slot_element->get_name();

    enum class SlotType {None, RichText, Image, Table, Codebox};
    SlotType slot_type{SlotType::None};
    if (slot_element_name == "rich_text")        slot_type = SlotType::RichText;
    else if (slot_element_name == "encoded_png") slot_type = SlotType::Image;
    else if (slot_element_name == "table")       slot_type = SlotType::Table;
    else if (slot_element_name == "codebox")     slot_type = SlotType::Codebox;

    if (SlotType::RichText == slot_type) {
        _add_rich_text_from_xml(buffer, slot_element, text_insert_pos);
    }
    else if (SlotType::None != slot_type) {
        const int default_offset = text_insert_pos ? text_insert_pos->get_offset() : buffer->get_char_count();
        const int char_offset = -1 != force_offset ? force_offset : std::max(0, CtStrUtil::stoi_or_default(slot_element->get_attribute_value("char_offset"), default_offset));
        Glib::ustring justification = overrideJustification.empty()
            ? Glib::ustring(slot_element->get_attribute_value(CtConst::TAG_JUSTIFICATION))
            : overrideJustification;
        if (justification.empty()) justification = CtConst::TAG_PROP_VAL_LEFT;

        CtAnchoredWidget* widget{nullptr};
        if (SlotType::Image == slot_type) {
            widget = _create_image_from_xml(slot_element, char_offset, justification, multifile_dir);
            if (not widget) {
                return false;
            }
        }
        else if (SlotType::Table == slot_type) {
            widget = _create_table_from_xml(slot_element, char_offset, justification);
        }
        else if (SlotType::Codebox == slot_type) {
            widget = _create_codebox_from_xml(slot_element, char_offset, justification);
        }
        if (widget) {
            const std::string tsCr = slot_element->get_attribute_value("ts_creation");
            const std::string tsLs = slot_element->get_attribute_value("ts_lastsave");
            widget->setTsCreation(tsCr.empty() ? 0 : CtStrUtil::stoll_or_default(tsCr));
            widget->setTsLastSave(tsLs.empty() ? 0 : CtStrUtil::stoll_or_default(tsLs));
            widget->insertInTextBuffer(buffer);
            widgets.push_back(widget);
        }
    }
    return true;
}

Glib::RefPtr<Gtk::TextBuffer> CtStorageXmlHelper::create_buffer_no_widgets(const Glib::ustring& syntax, const char* xml_content)
{
    xmlpp::DomParser parser;
    std::list<CtAnchoredWidget*> widgets;
    if (CtXmlHelper::safe_parse_memory(parser, xml_content)) {
        return create_buffer_and_widgets_from_xml(parser.get_document()->get_root_node(), syntax, widgets, nullptr, -1, "");
    }
    return Glib::RefPtr<Gtk::TextBuffer>{};
}

bool CtStorageXmlHelper::populate_table_matrix(CtTableMatrix& tableMatrix,
                                               const char* xml_content,
                                               CtTableColWidths& tableColWidths,
                                               bool& is_light)
{
    xmlpp::DomParser parser;
    if (CtXmlHelper::safe_parse_memory(parser, xml_content)) {
        return populate_table_matrix(tableMatrix,
                                     parser.get_document()->get_root_node(),
                                     tableColWidths,
                                     is_light);
    }
    return false;
}

bool CtStorageXmlHelper::populate_table_matrix(CtTableMatrix& tableMatrix,
                                               xmlpp::Element* xml_element,
                                               CtTableColWidths& tableColWidths,
                                               bool& is_light)
{
    const Glib::ustring isLightStr = xml_element->get_attribute_value("is_light");
    if (not isLightStr.empty()) {
        is_light = CtStrUtil::is_str_true(isLightStr);
    }
    // Rich tables (is_rich="1"): extract plain text from <rich_text> children as fallback.
    // RT-2 will replace this with CtTableRich creation once that class exists.
    const bool is_rich = CtStrUtil::is_str_true(xml_element->get_attribute_value("is_rich"));
    for (xmlpp::Node* pNodeRow : xml_element->get_children("row")) {
        tableMatrix.push_back(CtTableRow{});
        for (xmlpp::Node* pNodeCell : pNodeRow->get_children("cell")) {
            xmlpp::Element* cellElem = static_cast<xmlpp::Element*>(pNodeCell);
            Glib::ustring textContent;
            if (is_rich) {
                // Join plain text from all <rich_text> spans
                for (xmlpp::Node* pRtNode : cellElem->get_children("rich_text")) {
                    xmlpp::TextNode* pTextNode = static_cast<xmlpp::Element*>(pRtNode)->get_child_text();
                    if (pTextNode) textContent += pTextNode->get_content();
                }
            } else {
                xmlpp::TextNode* pTextNode = cellElem->get_child_text();
                textContent = pTextNode ? pTextNode->get_content() : "";
            }
            if (is_light) {
                tableMatrix.back().push_back(new Glib::ustring{textContent});
            }
            else {
                tableMatrix.back().push_back(new CtTextCell{_pCtMainWin, textContent, CtConst::TABLE_CELL_TEXT_ID});
            }
        }
    }
    if (tableMatrix.empty()) {
        return false;
    }
    bool has_cells{false};
    for (const CtTableRow& tableRow : tableMatrix) {
        if (not tableRow.empty()) {
            has_cells = true;
            break;
        }
    }
    if (not has_cells) {
        return false;
    }
    tableMatrix.insert(tableMatrix.begin(), tableMatrix.back());
    tableMatrix.pop_back();
    const Glib::ustring colWidthsStr = xml_element->get_attribute_value("col_widths");
    if (not colWidthsStr.empty()) {
        tableColWidths = CtStrUtil::gstring_split_to_int(colWidthsStr.c_str(), ",");
    }
    return true;
}

void CtStorageXmlHelper::save_buffer_no_widgets_to_xml(xmlpp::Element* p_node_parent,
                                                       Glib::RefPtr<Gtk::TextBuffer> rBuffer,
                                                       int start_offset,
                                                       int end_offset,
                                                       const gchar change_case)
{
    CtTextIterUtil::SerializeFunc rich_txt_serialize = [&](Gtk::TextIter& start_iter,
                                                           Gtk::TextIter& end_iter,
                                                           CtCurrAttributesMap& curr_attributes,
                                                           CtListInfo*/*pCurrListInfo*/)
    {
        xmlpp::Element* p_rich_text_node = p_node_parent->add_child("rich_text");
        for (const auto& map_iter : curr_attributes) {
            if (not map_iter.second.empty()) {
                p_rich_text_node->set_attribute(map_iter.first.data(), map_iter.second);
            }
        }
        Glib::ustring slot_text = start_iter.get_text(end_iter);
        if ('n' != change_case) {
            if ('l' == change_case) slot_text = slot_text.lowercase();
            else if ('u' == change_case) slot_text = slot_text.uppercase();
            else if ('t' == change_case) slot_text = str::swapcase(slot_text);
        }
        p_rich_text_node->add_child_text(slot_text);
    };

    CtTextIterUtil::generic_process_slot(_pCtMainWin->get_ct_config(), start_offset, end_offset, rBuffer, rich_txt_serialize);
}

void CtStorageXmlHelper::_add_rich_text_from_xml(Glib::RefPtr<Gtk::TextBuffer> buffer, xmlpp::Element* xml_element, Gtk::TextIter* text_insert_pos)
{
    xmlpp::TextNode* text_node = xml_element->get_child_text();
    if (not text_node) return;
    const Glib::ustring text_content = text_node->get_content();
    if (text_content.empty()) return;
    std::vector<Glib::ustring> tags;
    for (const xmlpp::Attribute* pAttribute : xml_element->get_attributes()) {
        if (CtStrUtil::contains(CtConst::TAG_PROPERTIES, pAttribute->get_name().c_str())) {
            tags.push_back(_pCtMainWin->get_text_tag_name_exist_or_create(pAttribute->get_name(), pAttribute->get_value()));
        }
    }
    Gtk::TextIter iter = text_insert_pos ? *text_insert_pos : buffer->end();
    if (tags.size() > 0)
        buffer->insert_with_tags_by_name(iter, text_content, tags);
    else
        buffer->insert(iter, text_content);
}

CtAnchoredWidget* CtStorageXmlHelper::_create_image_from_xml(xmlpp::Element* xml_element,
                                                             int charOffset,
                                                             const Glib::ustring& justification,
                                                             const std::string& multifile_dir)
{
    const Glib::ustring anchorName = xml_element->get_attribute_value("anchor");
    if (not anchorName.empty()) {
        CtAnchorExpCollState expCollState{CtAnchorExpCollState::None};
        if (0 != CtStrUtil::is_header_anchor_name(anchorName)) {
            const Glib::ustring state = xml_element->get_attribute_value("state");
            if (0 == strcmp(state.c_str(), "coll")) expCollState = CtAnchorExpCollState::Collapsed;
            else expCollState = CtAnchorExpCollState::Expanded;
        }
        return new CtImageAnchor{_pCtMainWin, anchorName, expCollState, charOffset, justification};
    }
    fs::path file_name = static_cast<std::string>(xml_element->get_attribute_value("filename"));
    xmlpp::TextNode* pTextNode = xml_element->get_child_text();
    const std::string encodedBlob = pTextNode ? pTextNode->get_content() : "";
    if (file_name == CtHorizLine::SpecialFilename) {
        return new CtHorizLine{_pCtMainWin, charOffset, justification};
    }
    if (file_name == CtImageLatex::LatexSpecialFilename) {
        return new CtImageLatex{_pCtMainWin, encodedBlob, charOffset, justification, CtImageEmbFile::get_next_unique_id()};
    }
    if (not file_name.empty()) {
        file_name = CtImageEmbFile::sanitize_filename(file_name);
    }
    std::string rawBlob;
    if (multifile_dir.empty()) {
        // type is single file
        if (encodedBlob.empty()) {
            spdlog::warn("!! {} unexp image with empty encodedBlob (filename {})", __FUNCTION__, file_name.string());
        }
        else {
            rawBlob = Glib::Base64::decode(encodedBlob);
        }
    }
    else {
        // type multifile
        const std::string sha256sum = xml_element->get_attribute_value("sha256sum");
        if (sha256sum.empty()) {
            if (file_name.empty()) {
                spdlog::warn("!! {} unexp in {} image with empty sha256sum", __FUNCTION__, multifile_dir);
                return nullptr;
            }
            // if file name is non empty, it is ok since this is a multifile type and it means file name is constant on disk
        }
        else if (not CtStorageMultiFile::read_blob(multifile_dir, sha256sum, rawBlob)) {
            spdlog::warn("!! {} unexp not found {} in {}", __FUNCTION__, sha256sum, multifile_dir);
            return nullptr;
        }
    }
    if (not file_name.empty()) {
        std::string timeStr = xml_element->get_attribute_value("time");
        const time_t timeInt = static_cast<time_t>(CtStrUtil::stoll_or_default(timeStr, 0));
        const fs::path pathLast = multifile_dir.empty() ? fs::path{} : (fs::path{multifile_dir} / file_name);
        return new CtImageEmbFile{_pCtMainWin,
                                  file_name,
                                  rawBlob,
                                  timeInt,
                                  charOffset,
                                  justification,
                                  CtImageEmbFile::get_next_unique_id(),
                                  pathLast};
    }
    const Glib::ustring link = xml_element->get_attribute_value("link");
    auto* pImage = new CtImagePng{_pCtMainWin, rawBlob, link, charOffset, justification};
    const std::string displayWidthStr = xml_element->get_attribute_value("display_width");
    const std::string displayHeightStr = xml_element->get_attribute_value("display_height");
    if (not displayWidthStr.empty() and not displayHeightStr.empty()) {
        const int displayWidth = CtStrUtil::size_or_default(displayWidthStr);
        const int displayHeight = CtStrUtil::size_or_default(displayHeightStr);
        if (displayWidth > 0 and displayHeight > 0) {
            pImage->set_display_size(displayWidth, displayHeight);
        }
    }
    const Glib::ustring ocrText = xml_element->get_attribute_value("ocr_text");
    if (not ocrText.empty()) {
        pImage->set_ocr_text(ocrText);
    }
    const std::string ocrBoxes = xml_element->get_attribute_value("ocr_boxes");
    if (not ocrBoxes.empty()) {
        pImage->set_ocr_boxes(ocrBoxes);
    }
    return pImage;
}

CtAnchoredWidget* CtStorageXmlHelper::_create_codebox_from_xml(xmlpp::Element* xml_element,
                                                               int charOffset,
                                                               const Glib::ustring& justification)
{
    xmlpp::TextNode* pTextNode = xml_element->get_child_text();
    const Glib::ustring textContent = pTextNode ? pTextNode->get_content() : "";
    Glib::ustring syntaxHighlighting = xml_element->get_attribute_value("syntax_highlighting");
    if (syntaxHighlighting.empty()) syntaxHighlighting = CtConst::PLAIN_TEXT_ID;
    const int defaultWidth = static_cast<int>(_pCtMainWin->get_ct_config()->codeboxWidth);
    const int defaultHeight = static_cast<int>(_pCtMainWin->get_ct_config()->codeboxHeight);
    int frameWidth = CtStrUtil::size_or_default(xml_element->get_attribute_value("frame_width"), defaultWidth);
    int frameHeight = CtStrUtil::size_or_default(xml_element->get_attribute_value("frame_height"), defaultHeight);
    if (frameWidth <= 0) frameWidth = defaultWidth;
    if (frameHeight <= 0) frameHeight = defaultHeight;
    const bool widthInPixels = CtStrUtil::is_str_true(xml_element->get_attribute_value("width_in_pixels"));
    const bool highlightBrackets = CtStrUtil::is_str_true(xml_element->get_attribute_value("highlight_brackets"));
    const bool showLineNumbers = CtStrUtil::is_str_true(xml_element->get_attribute_value("show_line_numbers"));

    auto pCodebox = new CtCodebox{_pCtMainWin,
                                  textContent,
                                  syntaxHighlighting,
                                  frameWidth,
                                  frameHeight,
                                  charOffset,
                                  justification,
                                  widthInPixels,
                                  highlightBrackets,
                                  showLineNumbers};
    const std::optional<bool> autoResizeH = CtCodebox::auto_resize_from_str(xml_element->get_attribute_value("auto_resize_h"));
    const std::optional<bool> autoResizeW = CtCodebox::auto_resize_from_str(xml_element->get_attribute_value("auto_resize_w"));
    if (autoResizeH.has_value() or autoResizeW.has_value()) pCodebox->set_auto_resize(autoResizeH, autoResizeW);
    return pCodebox;
}

static CtTableStyle _parseTableStyle(xmlpp::Element* xml_element)
{
    CtTableStyle style;
    const Glib::ustring borderWidthStr = xml_element->get_attribute_value("border_width");
    if (!borderWidthStr.empty()) style.borderWidth = CtStrUtil::size_or_default(borderWidthStr.raw());
    const Glib::ustring borderColorStr = xml_element->get_attribute_value("border_color");
    if (!borderColorStr.empty()) style.borderColor = borderColorStr.raw();
    const Glib::ustring tableBgStr = xml_element->get_attribute_value("table_bg_color");
    if (!tableBgStr.empty()) style.tableBgColor = tableBgStr.raw();
    // Helper to parse "row,col:value;row,col:value" format
    auto parseCellMap = [&](const char* attrName, auto& targetMap) {
        const Glib::ustring attrStr = xml_element->get_attribute_value(attrName);
        if (attrStr.empty()) return;
        for (const auto& entry : str::split(attrStr.raw(), ";")) {
            const auto colon = entry.find(':');
            if (colon == std::string::npos) continue;
            const std::string coords = entry.substr(0, colon);
            const std::string value = entry.substr(colon + 1);
            const auto comma = coords.find(',');
            if (comma == std::string::npos) continue;
            size_t row = static_cast<size_t>(std::stoul(coords.substr(0, comma)));
            size_t col = static_cast<size_t>(std::stoul(coords.substr(comma + 1)));
            if constexpr (std::is_same_v<typename std::decay_t<decltype(targetMap)>::mapped_type, int>) {
                targetMap[{row, col}] = CtStrUtil::size_or_default(value);
            } else if constexpr (std::is_same_v<typename std::decay_t<decltype(targetMap)>::mapped_type, size_t>) {
                targetMap[{row, col}] = static_cast<size_t>(std::stoul(value));
            } else if constexpr (std::is_same_v<typename std::decay_t<decltype(targetMap)>::mapped_type, bool>) {
                targetMap[{row, col}] = (value != "0");
            } else {
                targetMap[{row, col}] = value;
            }
        }
    };
    // Helper to parse "row:value;row:value" format (row-only keys)
    auto parseRowMap = [&](const char* attrName, std::map<size_t, int>& targetMap) {
        const Glib::ustring attrStr = xml_element->get_attribute_value(attrName);
        if (attrStr.empty()) return;
        for (const auto& entry : str::split(attrStr.raw(), ";")) {
            const auto colon = entry.find(':');
            if (colon == std::string::npos) continue;
            const size_t row = static_cast<size_t>(std::stoul(entry.substr(0, colon)));
            targetMap[row] = CtStrUtil::size_or_default(entry.substr(colon + 1));
        }
    };
    parseCellMap("cell_bg_colors", style.cellBgColors);
    parseCellMap("cell_border_widths", style.cellBorderWidths);
    parseCellMap("cell_border_colors", style.cellBorderColors);
    parseCellMap("cell_border_seq", style.cellBorderSeq);
    const Glib::ustring seqCounterStr = xml_element->get_attribute_value("border_seq_counter");
    if (!seqCounterStr.empty()) style.borderSeqCounter = static_cast<size_t>(std::stoul(seqCounterStr.raw()));
    // New attrs: row height, alignment, wrap
    const Glib::ustring rowHDefaultStr = xml_element->get_attribute_value("row_height_default");
    if (!rowHDefaultStr.empty()) style.rowMinHeightDefault = CtStrUtil::size_or_default(rowHDefaultStr.raw());
    parseRowMap("row_heights", style.rowMinHeights);
    const Glib::ustring halignDefaultStr = xml_element->get_attribute_value("halign_default");
    if (!halignDefaultStr.empty()) style.tableHAlignDefault = halignDefaultStr.raw();
    const Glib::ustring valignDefaultStr = xml_element->get_attribute_value("valign_default");
    if (!valignDefaultStr.empty()) style.tableVAlignDefault = valignDefaultStr.raw();
    parseCellMap("cell_halign", style.cellHAlign);
    parseCellMap("cell_valign", style.cellVAlign);
    const Glib::ustring wrapDefaultStr = xml_element->get_attribute_value("wrap_default");
    if (!wrapDefaultStr.empty()) {
        style.tableWrapDefaultSet = true;
        style.tableWrapDefault = (wrapDefaultStr != "0");
    }
    parseCellMap("cell_wrap", style.cellWrap);
    return style;
}

CtAnchoredWidget* CtStorageXmlHelper::_create_table_from_xml(xmlpp::Element* xml_element,
                                                             int charOffset,
                                                             const Glib::ustring& justification)
{
    const int defaultColWidth = _pCtMainWin->get_ct_config()->tableColWidthDefault;
    int colWidthDefault = CtStrUtil::size_or_default(xml_element->get_attribute_value("col_max"), defaultColWidth);
    if (colWidthDefault <= 0) colWidthDefault = defaultColWidth;

    const Glib::ustring colWidthsStr = xml_element->get_attribute_value("col_widths");
    CtTableColWidths tableColWidths;
    if (not colWidthsStr.empty()) {
        tableColWidths = CtStrUtil::gstring_split_to_int(colWidthsStr.c_str(), ",");
    }

    if (CtStrUtil::is_str_true(xml_element->get_attribute_value("is_rich"))) {
        return _create_rich_table_from_xml(xml_element, charOffset, justification,
                                           colWidthDefault, tableColWidths);
    }

    CtTableMatrix tableMatrix;
    bool is_light{false};
    if (not populate_table_matrix(tableMatrix, xml_element, tableColWidths, is_light)) {
        spdlog::error("!! empty table xml");
        return nullptr;
    }
    const CtTableStyle style = _parseTableStyle(xml_element);
    CtTableCommon* pTable{nullptr};
    if (is_light) {
        pTable = new CtTableLight{_pCtMainWin, tableMatrix, colWidthDefault, charOffset, justification, tableColWidths};
    } else {
        pTable = new CtTableHeavy{_pCtMainWin, tableMatrix, colWidthDefault, charOffset, justification, tableColWidths};
    }
    if (pTable) pTable->setTableStyle(style);
    return pTable;
}

CtWidgetDesc CtStorageXmlHelper::_parse_embedded_widget_xml(xmlpp::Element* elem)
{
    CtAnchWidgType wtype = CtAnchWidgType::None;
    if (!elem->get_attribute_value("anchor").empty()) {
        wtype = CtAnchWidgType::ImageAnchor;
    } else if (elem->get_attribute_value("filename") == CtImageLatex::LatexSpecialFilename) {
        wtype = CtAnchWidgType::ImageLatex;
    } else if (!elem->get_attribute_value("filename").empty()) {
        wtype = CtAnchWidgType::ImageEmbFile;
    } else {
        wtype = CtAnchWidgType::ImagePng;
    }
    CtWidgetDesc desc(wtype);
    for (const auto* attr : elem->get_attributes()) {
        desc.setProperty(attr->get_name(), attr->get_value());
    }
    const xmlpp::TextNode* tn = elem->get_child_text();
    if (tn && !tn->get_content().empty()) {
        desc.contentData = CT_XML_STRING(tn->get_content());
    }
    return desc;
}

CtAnchoredWidget* CtStorageXmlHelper::_create_rich_table_from_xml(xmlpp::Element* xml_element,
                                                                   int charOffset,
                                                                   const Glib::ustring& justification,
                                                                   int colWidthDefault,
                                                                   const CtTableColWidths& colWidths)
{
    std::vector<std::vector<CtCellContent>> richData;
    for (xmlpp::Node* pNodeRow : xml_element->get_children("row")) {
        std::vector<CtCellContent> richRow;
        for (xmlpp::Node* pNodeCell : pNodeRow->get_children("cell")) {
            CtCellContent cellContent;
            auto* cellElem = dynamic_cast<xmlpp::Element*>(pNodeCell);
            if (cellElem) {
                for (xmlpp::Node* pChild : cellElem->get_children()) {
                    auto* childElem = dynamic_cast<xmlpp::Element*>(pChild);
                    if (!childElem) continue;
                    if (childElem->get_name() == "rich_text") {
                        CtTextSpan span;
                        for (const auto* attr : childElem->get_attributes()) {
                            span.attributes[attr->get_name()] = attr->get_value();
                        }
                        const xmlpp::TextNode* tn = childElem->get_child_text();
                        span.text = tn ? tn->get_content() : "";
                        cellContent.textSpans.push_back(std::move(span));
                    }
                    else if (childElem->get_name() == "encoded_png") {
                        CtWidgetDesc wd = _parse_embedded_widget_xml(childElem);
                        if (wd.type != CtAnchWidgType::None) {
                            cellContent.embeddedWidgets.push_back(std::move(wd));
                        }
                    }
                }
            }
            richRow.push_back(std::move(cellContent));
        }
        if (!richRow.empty()) richData.push_back(std::move(richRow));
    }
    // Header row is serialized last — rotate it to front
    if (!richData.empty()) {
        richData.insert(richData.begin(), richData.back());
        richData.pop_back();
    }
    const CtTableStyle style = _parseTableStyle(xml_element);
    auto* pTable = new CtTableRich{_pCtMainWin, richData, colWidthDefault, charOffset, justification, colWidths};
    pTable->setTableStyle(style);
    return pTable;
}

void CtXmlHelper::table_to_xml(xmlpp::Element* p_parent,
                               const std::vector<std::vector<Glib::ustring>>& rows,
                               const int char_offset,
                               const Glib::ustring justification,
                               const int defaultWidth,
                               const Glib::ustring colWidths,
                               const bool is_light)
{
    xmlpp::Element* p_table_node = p_parent->add_child("table");
    p_table_node->set_attribute("char_offset", std::to_string(char_offset));
    p_table_node->set_attribute(CtConst::TAG_JUSTIFICATION, justification);
    p_table_node->set_attribute("col_min", std::to_string(defaultWidth)); // todo get rid of column min
    p_table_node->set_attribute("col_max", std::to_string(defaultWidth));
    p_table_node->set_attribute("col_widths", colWidths);
    if (is_light) {
        p_table_node->set_attribute("is_light", "1");
    }

    auto row_to_xml = [&](const std::vector<Glib::ustring>& tableRow) {
        xmlpp::Element* row_element = p_table_node->add_child("row");
        for (const auto& cell : tableRow) {
            xmlpp::Element* cell_element = row_element->add_child("cell");
            cell_element->set_child_text(cell);
        }
    };

    // put header at the end
    bool is_header = true;
    for (auto& row : rows) {
        if (is_header) { is_header = false; }
        else row_to_xml(row);
    }
    row_to_xml(rows[0]);
}

bool CtXmlHelper::safe_parse_memory(xmlpp::DomParser& parser, const Glib::ustring& xml_content)
{
    bool parseOk{false};
    try {
        parser.parse_memory(xml_content);
        parseOk = true;
    }
    catch (xmlpp::parse_error& e) {
        spdlog::error("{} [1] {}", __FUNCTION__, e.what());
    }
    if (not parseOk) {
        g_autofree gchar* pMadeValid = g_utf8_make_valid(xml_content.c_str(), xml_content.bytes());
        try {
            parser.parse_memory(pMadeValid);
            parseOk = true;
        }
        catch (xmlpp::parse_error& e) {
            spdlog::error("{} [2] {}", __FUNCTION__, e.what());
        }
        if (not parseOk) {
            auto sanitised = str::sanitize_bad_symbols(pMadeValid);
            try {
                parser.parse_memory(sanitised);
                parseOk = true;
            }
            catch (xmlpp::parse_error& e) {
                spdlog::error("{} [3] {}", __FUNCTION__, e.what());
            }
            if (not parseOk) {
                return false;
            }
        }
    }
    return parser.get_document() and parser.get_document()->get_root_node();
}

void CtXmlHelper::drawing_canvases_to_xml(xmlpp::Element* p_node_node,
                                           const std::vector<CtDrawingCanvas>& canvases)
{
    if (canvases.empty()) return;
    auto* p_dc = p_node_node->add_child("drawing_canvases");
    for (const auto& canvas : canvases) {
        auto* p_canvas = p_dc->add_child("canvas");
        p_canvas->set_attribute("x", ct_double_to_str(canvas.x));
        p_canvas->set_attribute("y", ct_double_to_str(canvas.y));
        p_canvas->set_attribute("width", ct_double_to_str(canvas.width));
        p_canvas->set_attribute("height", ct_double_to_str(canvas.height));
        p_canvas->set_attribute("corner_radius", ct_double_to_str(canvas.cornerRadius));
        if (!canvas.name.empty()) {
            p_canvas->set_attribute("name", canvas.name);
        }
        p_canvas->set_attribute("bg_color", canvas.bgColor);
        p_canvas->set_attribute("bg_opacity", ct_double_to_str(canvas.bgOpacity));
        if (canvas.showBorderWhenInactive) {
            p_canvas->set_attribute("show_border_inactive", "1");
        }
        if (canvas.tsCreation != 0) p_canvas->set_attribute("ts_creation", std::to_string(canvas.tsCreation));
        if (canvas.tsLastSave != 0) p_canvas->set_attribute("ts_lastsave", std::to_string(canvas.tsLastSave));
        for (const auto& stroke : canvas.strokes) {
            auto* p_stroke = p_canvas->add_child("stroke");
            p_stroke->set_attribute("color", stroke.color);
            if (stroke.fillColor != "#ffffff") {
                p_stroke->set_attribute("fill_color", stroke.fillColor);
            }
            p_stroke->set_attribute("width", ct_double_to_str(stroke.lineWidth));
            p_stroke->set_attribute("opacity", ct_double_to_str(stroke.opacity));
            if (stroke.type != CtDrawingElementType::Freehand) {
                p_stroke->set_attribute("type", std::to_string(static_cast<int>(stroke.type)));
            }
            if (stroke.lineStyle != CtDrawingLineStyle::Solid) {
                p_stroke->set_attribute("line_style", std::to_string(static_cast<int>(stroke.lineStyle)));
            }
            if (stroke.filled) {
                p_stroke->set_attribute("filled", "1");
            }
            if (std::abs(stroke.rotation) > 1e-6) {
                p_stroke->set_attribute("rotation", ct_double_to_str(stroke.rotation));
            }
            if (stroke.arrowHead != CtDrawingArrowHead::None) {
                p_stroke->set_attribute("arrow_head", std::to_string(static_cast<int>(stroke.arrowHead)));
                p_stroke->set_attribute("arrow_style", std::to_string(static_cast<int>(stroke.arrowStyle)));
            }
            if (!stroke.textContent.empty()) {
                p_stroke->set_attribute("text", stroke.textContent);
            }
            if (stroke.type == CtDrawingElementType::Text) {
                p_stroke->set_attribute("font_family", stroke.fontFamily);
                p_stroke->set_attribute("font_size", ct_double_to_str(stroke.fontSize));
                if (!stroke.fontTransform.isIdentity()) {
                    p_stroke->set_attribute("font_tf_a", ct_double_to_str(stroke.fontTransform.a));
                    p_stroke->set_attribute("font_tf_b", ct_double_to_str(stroke.fontTransform.b));
                    p_stroke->set_attribute("font_tf_c", ct_double_to_str(stroke.fontTransform.c));
                    p_stroke->set_attribute("font_tf_d", ct_double_to_str(stroke.fontTransform.d));
                }
            }
            std::string pointsStr;
            for (size_t i = 0; i < stroke.points.size(); ++i) {
                if (i > 0) pointsStr += ";";
                pointsStr += ct_double_to_str(stroke.points[i].x) + "," +
                             ct_double_to_str(stroke.points[i].y);
            }
            p_stroke->add_child_text(pointsStr);
        }
    }
}

std::vector<CtDrawingCanvas> CtXmlHelper::drawing_canvases_from_xml(const xmlpp::Element* p_node_node)
{
    std::vector<CtDrawingCanvas> canvases;
    for (auto* child : p_node_node->get_children("drawing_canvases")) {
        auto* dcElem = dynamic_cast<const xmlpp::Element*>(child);
        if (!dcElem) continue;
        for (auto* canvasChild : dcElem->get_children("canvas")) {
            auto* canvasElem = dynamic_cast<const xmlpp::Element*>(canvasChild);
            if (!canvasElem) continue;
            CtDrawingCanvas canvas;
            canvas.x = ct_double_from_str(canvasElem->get_attribute_value("x"));
            canvas.y = ct_double_from_str(canvasElem->get_attribute_value("y"));
            canvas.width = ct_double_from_str(canvasElem->get_attribute_value("width"));
            canvas.height = ct_double_from_str(canvasElem->get_attribute_value("height"));
            auto crStr = canvasElem->get_attribute_value("corner_radius");
            if (!crStr.empty()) canvas.cornerRadius = ct_double_from_str(crStr);
            auto nameStr = canvasElem->get_attribute_value("name");
            if (!nameStr.empty()) canvas.name = nameStr;
            auto bgColorStr = canvasElem->get_attribute_value("bg_color");
            if (!bgColorStr.empty()) canvas.bgColor = bgColorStr;
            auto bgOpStr = canvasElem->get_attribute_value("bg_opacity");
            if (!bgOpStr.empty()) canvas.bgOpacity = ct_double_from_str(bgOpStr);
            auto showBorderStr = canvasElem->get_attribute_value("show_border_inactive");
            if (!showBorderStr.empty()) canvas.showBorderWhenInactive = (showBorderStr == "1");
            auto tsCrStr = canvasElem->get_attribute_value("ts_creation");
            if (!tsCrStr.empty()) canvas.tsCreation = CtStrUtil::stoll_or_default(tsCrStr);
            auto tsLsStr = canvasElem->get_attribute_value("ts_lastsave");
            if (!tsLsStr.empty()) canvas.tsLastSave = CtStrUtil::stoll_or_default(tsLsStr);
            for (auto* strokeChild : canvasElem->get_children("stroke")) {
                auto* strokeElem = dynamic_cast<const xmlpp::Element*>(strokeChild);
                if (!strokeElem) continue;
                CtDrawingStroke stroke;
                stroke.color = strokeElem->get_attribute_value("color");
                auto fillColorStr = strokeElem->get_attribute_value("fill_color");
                if (!fillColorStr.empty()) stroke.fillColor = fillColorStr;
                auto wStr = strokeElem->get_attribute_value("width");
                if (!wStr.empty()) stroke.lineWidth = ct_double_from_str(wStr);
                auto oStr = strokeElem->get_attribute_value("opacity");
                if (!oStr.empty()) stroke.opacity = ct_double_from_str(oStr);
                auto typeStr = strokeElem->get_attribute_value("type");
                if (!typeStr.empty()) stroke.type = static_cast<CtDrawingElementType>(CtStrUtil::stoi_or_default(typeStr));
                auto lineStyleStr = strokeElem->get_attribute_value("line_style");
                if (!lineStyleStr.empty()) stroke.lineStyle = static_cast<CtDrawingLineStyle>(CtStrUtil::stoi_or_default(lineStyleStr));
                auto filledStr = strokeElem->get_attribute_value("filled");
                if (!filledStr.empty()) stroke.filled = (filledStr == "1");
                auto rotationStr = strokeElem->get_attribute_value("rotation");
                if (!rotationStr.empty()) stroke.rotation = ct_double_from_str(rotationStr);
                auto arrowHeadStr = strokeElem->get_attribute_value("arrow_head");
                if (!arrowHeadStr.empty()) stroke.arrowHead = static_cast<CtDrawingArrowHead>(CtStrUtil::stoi_or_default(arrowHeadStr));
                auto arrowStyleStr = strokeElem->get_attribute_value("arrow_style");
                if (!arrowStyleStr.empty()) stroke.arrowStyle = static_cast<CtDrawingArrowStyle>(CtStrUtil::stoi_or_default(arrowStyleStr));
                auto textStr = strokeElem->get_attribute_value("text");
                if (!textStr.empty()) stroke.textContent = textStr;
                auto fontFamStr = strokeElem->get_attribute_value("font_family");
                if (!fontFamStr.empty()) stroke.fontFamily = fontFamStr;
                auto fontSzStr = strokeElem->get_attribute_value("font_size");
                if (!fontSzStr.empty()) stroke.fontSize = ct_double_from_str(fontSzStr);
                auto ftA = strokeElem->get_attribute_value("font_tf_a");
                if (!ftA.empty()) stroke.fontTransform.a = ct_double_from_str(ftA);
                auto ftB = strokeElem->get_attribute_value("font_tf_b");
                if (!ftB.empty()) stroke.fontTransform.b = ct_double_from_str(ftB);
                auto ftC = strokeElem->get_attribute_value("font_tf_c");
                if (!ftC.empty()) stroke.fontTransform.c = ct_double_from_str(ftC);
                auto ftD = strokeElem->get_attribute_value("font_tf_d");
                if (!ftD.empty()) stroke.fontTransform.d = ct_double_from_str(ftD);
                // parse points from text content
                auto* textNode = strokeElem->get_child_text();
                if (textNode) {
                    std::string content = textNode->get_content();
                    size_t pos = 0;
                    while (pos < content.size()) {
                        size_t commaPos = content.find(',', pos);
                        if (commaPos == std::string::npos) break;
                        size_t semiPos = content.find(';', commaPos);
                        if (semiPos == std::string::npos) semiPos = content.size();
                        double px = ct_double_from_str(content.substr(pos, commaPos - pos));
                        double py = ct_double_from_str(content.substr(commaPos + 1, semiPos - commaPos - 1));
                        stroke.points.push_back({px, py});
                        pos = semiPos + 1;
                    }
                }
                canvas.strokes.push_back(std::move(stroke));
            }
            canvases.push_back(std::move(canvas));
        }
    }
    return canvases;
}

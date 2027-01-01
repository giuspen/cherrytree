/*
 * ct_imports.cc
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

#include "ct_imports.h"
#include "ct_parser.h"
#include "ct_misc_utils.h"
#include "ct_main_win.h"
#include "ct_export2html.h"
#include <glib/gstdio.h>
#include <unistd.h>
#include "ct_logging.h"
#include <libxml2/libxml/SAX.h>
#include <algorithm>
#include <cstdlib>
#ifdef _WIN32
#include "ct_agent_win32.h"
#endif

namespace {

xmlpp::Element* create_root_plaintext_text_el(xmlpp::Document& doc, const Glib::ustring& text) {
    xmlpp::Element* el = doc.create_root_node("root")->add_child("slot")->add_child("rich_text");
    el->set_child_text(text);
    return el;
}

} // namespace (anonymous)

namespace CtXML {

xmlpp::Element* codebox_to_xml(xmlpp::Element* parent, const Glib::ustring& justification, int char_offset, int frame_width, int frame_height, int width_in_pixels, const Glib::ustring& syntax_highlighting, bool highlight_brackets, bool show_line_numbers)
{
    xmlpp::Element* p_codebox_node = parent->add_child("codebox");
    p_codebox_node->set_attribute("char_offset", std::to_string(char_offset));
    p_codebox_node->set_attribute(CtConst::TAG_JUSTIFICATION, justification);
    p_codebox_node->set_attribute("frame_width", std::to_string(frame_width));
    p_codebox_node->set_attribute("frame_height", std::to_string(frame_height));
    p_codebox_node->set_attribute("width_in_pixels", std::to_string(width_in_pixels));
    p_codebox_node->set_attribute("syntax_highlighting", syntax_highlighting);
    p_codebox_node->set_attribute("highlight_brackets", std::to_string(highlight_brackets));
    p_codebox_node->set_attribute("show_line_numbers", std::to_string(show_line_numbers));
    return p_codebox_node;
}

void table_row_to_xml(const std::vector<std::string>& row, xmlpp::Element* parent)
{
    xmlpp::Element* row_element = parent->add_child("row");
    for (const auto& cell : row) {
        xmlpp::Element* cell_element = row_element->add_child("cell");
        cell_element->set_child_text(cell);
    }
}

xmlpp::Element *image_to_xml(xmlpp::Element *parent, const std::string &path, int char_offset, const Glib::ustring &justification, CtStatusBar* status_bar /* = nullptr */)
{
    Glib::RefPtr<Gdk::Pixbuf> pixbuf;

    // Get uri type
    CtMiscUtil::URI_TYPE path_type = CtMiscUtil::get_uri_type(path);
    if (path_type == CtMiscUtil::URI_TYPE::UNKNOWN) {
        throw std::runtime_error(fmt::format("Could not determine type for path: {}", path));
    }
    if (path_type == CtMiscUtil::URI_TYPE::WEB_URL) {

        if (status_bar) {
            status_bar->update_status(std::string(_("Downloading")) + " " + path + " ...");
            #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
            while (gtk_events_pending()) gtk_main_iteration();
            #else
            while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
            #endif
        }

        // Download
        try {
            std::string file_buffer = fs::download_file(path);
            if (!file_buffer.empty()) {
                Glib::RefPtr<Gdk::PixbufLoader> pixbuf_loader = Gdk::PixbufLoader::create();
                pixbuf_loader->write(reinterpret_cast<const guint8 *>(file_buffer.c_str()), file_buffer.size());
                pixbuf_loader->close();
                pixbuf = pixbuf_loader->get_pixbuf();

            }
        }
        catch (std::exception &e) {
            spdlog::error("Exception occurred while downloading image at url: '{}'; Message: {}", path, e.what());
            throw;
        }
    } else if (path_type == CtMiscUtil::URI_TYPE::LOCAL_FILEPATH) {

        // Load from local
        try {
            if (Glib::file_test(path, Glib::FILE_TEST_IS_REGULAR)) {
                pixbuf = Gdk::Pixbuf::create_from_file(path);
                if (!pixbuf) throw std::runtime_error("Failed to create pixbuf from file");
            }

        }
        catch (std::exception& e) {
            spdlog::error("Exception occured while loading image from disk: {}", e.what());
            throw;
        }
    } else {
        throw std::logic_error("Unknown uri in image_to_xml");
    }
    if (!pixbuf) throw std::runtime_error("pixbuf is invalid, this should not have happened");

    g_autofree gchar* pBuffer{NULL};
    gsize buffer_size;
    pixbuf->save_to_buffer(pBuffer, buffer_size, "png");
    const std::string rawBlob = std::string(pBuffer, buffer_size);
    const std::string encodedBlob = Glib::Base64::encode(rawBlob);

    xmlpp::Element* image_element = parent->add_child("encoded_png");
    image_element->set_attribute("char_offset", std::to_string(char_offset));
    image_element->set_attribute(CtConst::TAG_JUSTIFICATION, justification);
    image_element->set_attribute("link", CtConst::LINK_TYPE_WEBS + CtConst::CHAR_SPACE + path);
    image_element->add_child_text(encodedBlob);

    if (status_bar) status_bar->update_status("");
    return image_element;
}

} // namespace CtXML

// Parse plain text for possible web links
std::vector<std::pair<size_t, size_t>> CtImports::get_web_links_offsets_from_plain_text(const Glib::ustring& plain_text)
{
    std::vector<std::pair<size_t, size_t>> web_links;
    size_t max_end_offset = plain_text.size();
    if (max_end_offset < 7) {
        return web_links;
    }
    size_t max_start_offset = max_end_offset - 7;
    size_t start_offset = 0;
    unsigned lastCharBeforeURL = 0;
    while (start_offset < max_start_offset) {
        if (str::startswith_any(plain_text.substr(start_offset), CtConst::WEB_LINK_STARTERS)) {
            size_t end_offset = start_offset + 3;
            unsigned closingParenthesisChar = 0;
            if (lastCharBeforeURL == '(') closingParenthesisChar = ')';
            else if (lastCharBeforeURL == '[') closingParenthesisChar = ']';
            while (end_offset < max_end_offset and
                   not strchr(CtConst::URL_INVALID_CHARS, plain_text[end_offset]) and
                   plain_text[end_offset] != closingParenthesisChar)
            {
                ++end_offset;
            }
            web_links.push_back(std::make_pair(start_offset, end_offset));
            start_offset = end_offset + 1;
        }
        else {
            lastCharBeforeURL = plain_text.at(start_offset);
            ++start_offset;
        }
    }
    return web_links;
}

static std::string read_file(const std::string& filepath)
{
    try {
        return Glib::file_get_contents(filepath);
    }
    catch (const Glib::Error& error) { // not a std::exception in GTK3
        throw CtImportException{error.what()};
    }
}

// Without links
static std::string real_dir_path(const fs::path& dir)
{
#ifdef _WIN32
    return CtAgentWin32::real_path(dir.string());
#else
    char* pPath = realpath(dir.c_str(), nullptr);
    const std::string path{pPath ? pPath : ""};
    free(pPath);
    return path;
#endif
}

// parent_dirs: the real paths of the folders that this one is inside of
static std::unique_ptr<CtImportedNode> traverse_dir_in(const fs::path& dir, CtImporterInterface* importer, std::vector<std::string>& parent_dirs)
{
    // A link to one of them would never end
    const std::string real_path = real_dir_path(dir);
    if (not real_path.empty() and parent_dirs.end() != std::find(parent_dirs.begin(), parent_dirs.end(), real_path)) return nullptr;
    parent_dirs.push_back(real_path);

    if (0 != g_access(dir.c_str(), R_OK | X_OK)) {
        importer->left_out_files.push_back(dir.string());
        parent_dirs.pop_back();
        return nullptr;
    }

    auto dir_node = std::make_unique<CtImportedNode>(dir, dir.filename().string());
    for (const auto& dir_item: fs::get_dir_entries(dir))
    {
        if (fs::is_directory(dir_item))
        {
            if (auto node = traverse_dir_in(dir_item, importer, parent_dirs))
                dir_node->children.emplace_back(std::move(node));
        }
        else {
            try {
                if (auto node = importer->import_file(dir_item)) dir_node->children.emplace_back(std::move(node));
            }
            catch (const std::exception& error) {
                spdlog::error("{}: {}", __FUNCTION__, error.what());
                importer->left_out_files.push_back(dir_item.string());
            }
        }
    }

    parent_dirs.pop_back();

    // skip empty dirs
    if (dir_node->children.empty())
        return nullptr;

    // not the best place but
    // two cases:
    // 1. children with the same names, one with content and other as dir, join them
    // 2. dir contains  note with the same name, join them (from keepnote)

    std::function<void(std::unique_ptr<CtImportedNode>&)> join_subdir_subnote;
    join_subdir_subnote = [&](std::unique_ptr<CtImportedNode>& node) {
        for (auto iter1 = node->children.begin(); iter1 != node->children.end(); ++iter1)
        {
            if ((*iter1)->has_content() && (*iter1)->children.empty()) // node with content
            {
                for (auto iter2 = node->children.begin(); iter2 != node->children.end(); ++iter2)
                {
                    if (!(*iter2)->has_content()) // dir node
                    {
                        if (iter1->get() == iter2->get()) continue; // same node?
                        if ((*iter1)->node_name == (*iter2)->node_name)
                        {
                            std::swap((*iter1)->children, (*iter2)->children);
                            node->children.erase(iter2);
                            break;
                        }
                    }
                }
            }
        }
        for (auto& child: node->children)
            join_subdir_subnote(child);
    };

    std::function<void(std::unique_ptr<CtImportedNode>&)> join_parent_dir_subnote;
    join_parent_dir_subnote = [&](std::unique_ptr<CtImportedNode>& node) {
        if (!node->has_content())
        {
            for (auto iter = node->children.begin(); iter != node->children.end(); ++iter)
            {
                if ((*iter)->has_content() && (*iter)->children.empty() && node->node_name == (*iter)->node_name)
                {
                    node->copy_content((*iter));
                    node->children.erase(iter);
                    break;
                }
            }
        }
        for (auto& child: node->children)
            join_parent_dir_subnote(child);
    };

    join_subdir_subnote(dir_node);
    join_parent_dir_subnote(dir_node);

    return dir_node;
}

std::unique_ptr<CtImportedNode> CtImports::traverse_dir(const fs::path& dir, CtImporterInterface* importer)
{
    std::vector<std::string> parent_dirs;
    return traverse_dir_in(dir, importer, parent_dirs);
}

void CtImporterInterface::_add_left_out_pictures(const fs::path& file, const std::vector<std::string>& pictures)
{
    constexpr size_t MAX_LENGTH{80}; // one can be the data of a picture
    for (const std::string& picture : pictures) {
        const Glib::ustring name{picture};
        left_out_pictures.push_back(file.filename().string() + ": " + (name.size() > MAX_LENGTH ? name.substr(0, MAX_LENGTH) + "…" : name));
    }
}

CtHtmlImport::CtHtmlImport(CtConfig* config) : _config{config}
{
}

std::unique_ptr<CtImportedNode> CtHtmlImport::import_file(const fs::path& file)
{
    if (file.extension() != ".html" && file.extension() != ".htm") {
        return nullptr;
    }
    const Glib::ustring htmlStr = CtStrUtil::markup_to_text(read_file(file.string()));
    auto node = std::make_unique<CtImportedNode>(file, file.stem());
    CtHtml2Xml html2xml{_config};
    html2xml.set_local_dir(file.parent_path().string());
    html2xml.set_outter_xml_doc(node->xml_content.get());
    html2xml.feed(htmlStr);
    _add_left_out_pictures(file, html2xml.missing_images());
    return node;
}

CtTomboyImport::CtTomboyImport(CtConfig* config) : _config{config}
{
}

std::unique_ptr<CtImportedNode> CtTomboyImport::import_file(const fs::path& file)
{
    xmlpp::DomParser tomboy_doc;
    try {
        tomboy_doc.parse_file(file.string());
    }
    catch (std::exception& ex) {
        spdlog::error("{}: cannot parse xml file ({}): {}", __FUNCTION__, ex.what(), file.string());
        return nullptr;
    }

    // find note
    xmlpp::Node* note_el = tomboy_doc.get_document()->get_root_node();
    if (note_el->get_name() != "note") {
        note_el->get_first_child("note");
        if (not note_el) {
            return nullptr;
        }
    }

    // find note name
    Glib::ustring node_name = "???";
    if (xmlpp::Node* el = note_el->get_first_child("title")) {
        if (auto title_el = dynamic_cast<xmlpp::Element*>(el)->get_child_text()) {
            node_name = title_el->get_content();
            if (node_name.size() > 18 && str::endswith(node_name, " Notebook Template"))
                return nullptr;
        }
    }

    // find note's parent
    Glib::ustring parent_name;
    if (xmlpp::Node* tags_el = note_el->get_first_child("tags")) {
        if (xmlpp::Node* tag_el = tags_el->get_first_child("tag")) {
            if (auto* tag_element = dynamic_cast<xmlpp::Element*>(tag_el)) {
                if (auto* tag_text = tag_element->get_child_text()) {
                    Glib::ustring tag_name = tag_text->get_content();
                    if (tag_name.size() > 16 && str::startswith(tag_name, "system:notebook:"))
                        parent_name = tag_name.substr(16);
                }
            }
        }
    }

    // parse note's content
    if (xmlpp::Node* text_el = note_el->get_first_child("text")) {
        if (xmlpp::Node* content_el = text_el->get_first_child("note-content")) {
            
            auto thisNode = std::make_unique<CtImportedNode>(file, node_name);

            _current_node = thisNode->xml_content->create_root_node("root")->add_child("slot");
            _curr_attributes.clear();
            _chars_counter = 0;
            _is_list_item = false;
            _is_link_to_node = false;
            _iterate_tomboy_note(dynamic_cast<xmlpp::Element*>(content_el), thisNode);

            if (not parent_name.empty()) {
                auto parent_node = std::make_unique<CtImportedNode>(file, parent_name);
                parent_node->children.emplace_back(std::move(thisNode));
                return parent_node;
            }
            return thisNode;
        }
    }
    return nullptr;
}

void CtTomboyImport::_iterate_tomboy_note(xmlpp::Element* iter, std::unique_ptr<CtImportedNode>& node)
{
    for (auto dom_iter : iter->get_children()) {
        if (auto dom_iter_el = dynamic_cast<xmlpp::Element*>(dom_iter)) {
            if (dom_iter->get_name() == "bold") {
                _curr_attributes[CtConst::TAG_WEIGHT] = CtConst::TAG_PROP_VAL_HEAVY;
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_WEIGHT] = "";
            }
            else if (dom_iter->get_name() == CtConst::TAG_PROP_VAL_ITALIC) {
                _curr_attributes[CtConst::TAG_STYLE] = CtConst::TAG_PROP_VAL_ITALIC;
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_STYLE] = "";
            }
            else if (dom_iter->get_name() == CtConst::TAG_STRIKETHROUGH) {
                _curr_attributes[CtConst::TAG_STRIKETHROUGH] = CtConst::TAG_PROP_VAL_TRUE;
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_STRIKETHROUGH] = "";
            }
            else if (dom_iter->get_name() == "highlight") {
                _curr_attributes[CtConst::TAG_BACKGROUND] = CtConst::COLOR_48_YELLOW;
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_BACKGROUND] = "";
            }
            else if (dom_iter->get_name() == CtConst::TAG_PROP_VAL_MONOSPACE) {
                _curr_attributes[CtConst::TAG_FAMILY] = dom_iter->get_name();
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_FAMILY] = "";
            }
            else if (dom_iter->get_name() == "size:small") {
                _curr_attributes[CtConst::TAG_SCALE] = CtConst::TAG_PROP_VAL_SMALL;
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_SCALE] = "";
            }
            else if (dom_iter->get_name() == "size:large") {
                _curr_attributes[CtConst::TAG_SCALE] = CtConst::TAG_PROP_VAL_H2;
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_SCALE] = "";
            }
            else if (dom_iter->get_name() == "size:huge") {
                _curr_attributes[CtConst::TAG_SCALE] = CtConst::TAG_PROP_VAL_H1;
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_SCALE] = "";
            }
            else if (dom_iter->get_name() == "link:url") {
                _curr_attributes[CtConst::TAG_LINK] = "webs ";
                _iterate_tomboy_note(dom_iter_el, node);
                _curr_attributes[CtConst::TAG_LINK] = "";
            }
            else if (dom_iter->get_name() == "list-item") {
                _is_list_item = true;
                _iterate_tomboy_note(dom_iter_el, node);
                _is_list_item = false;
            }
            else if (dom_iter->get_name() == "link:internal") {
                _is_link_to_node = true;
                _iterate_tomboy_note(dom_iter_el, node);
                _is_link_to_node = false;
            }
            else {
                spdlog::debug(CT_XML_STRING(dom_iter->get_name()));
                _iterate_tomboy_note(dom_iter_el, node);
            }
        }
        else {
            Glib::ustring text_data = dynamic_cast<xmlpp::TextNode*>(dom_iter)->get_content();
            if (_curr_attributes[CtConst::TAG_LINK] == "webs ") {
                _curr_attributes[CtConst::TAG_LINK] += text_data;
            }
            else if (_is_list_item) {
                text_data = _config->charsListbul[0] + CtConst::CHAR_SPACE + text_data;
            }
            xmlpp::Element* el = _rich_text_serialize(text_data);
            if (_is_link_to_node) {
                node->add_broken_link(text_data, el);
            }
            _chars_counter += text_data.size();
        }
    }
}

xmlpp::Element* CtTomboyImport::_rich_text_serialize(const Glib::ustring& text_data)
{
    auto dom_iter = _current_node->add_child("rich_text");
    for (auto atr: _curr_attributes)
        if (!atr.second.empty())
            dom_iter->set_attribute(atr.first, atr.second);
    dom_iter->add_child_text(CT_XML_TEXT(text_data));
    return dom_iter;
}

CtZimImport::CtZimImport(CtConfig* config) : _zim_parser{std::make_unique<CtZimParser>(config)} {}

std::unique_ptr<CtImportedNode> CtZimImport::import_file(const fs::path& file)
{
    if (file.extension() != ".txt") return nullptr;

    std::unique_ptr<CtImportedNode> node = std::make_unique<CtImportedNode>(file, file.stem());

    const std::string file_contents = read_file(file.string());

    _zim_parser->wipe_doc();
    _zim_parser->feed(file_contents);

    node->xml_content = _zim_parser->doc().document();
    node->content_broken_links = _zim_parser->doc().broken_links();

    return node;
}

CtZimImport::~CtZimImport() = default;

CtMDImport::~CtMDImport() = default;

std::unique_ptr<CtImportedNode> CtPlainTextImport::import_file(const fs::path& file)
{
    // The kind of a file that cannot be read is not known either
    if (0 != g_access(file.c_str(), R_OK)) throw CtImportException{"Failed to open file '" + file.string() + "'"};
    if (not CtMiscUtil::mime_type_contains(file.string(), "text/")) {
        return nullptr;
    }
    try {
        Glib::ustring utf8_text;
        if (CtStrUtil::file_any_encoding_to_utf8(file.string(), utf8_text)) {
            auto pNode = std::make_unique<CtImportedNode>(file, file.stem());
            pNode->xml_content->create_root_node("root")->add_child("slot")->add_child("rich_text")->add_child_text(CT_XML_TEXT(utf8_text));
            pNode->node_syntax = CtConst::PLAIN_TEXT_ID;
            return pNode;
        }
    }
    catch (std::exception& ex) {
        spdlog::error("{}, what: {}, file: {}", __FUNCTION__, ex.what(), file.string());
    }
    return nullptr;
}

CtMDImport::CtMDImport(CtConfig* config) : _parser{std::make_unique<CtMDParser>(config)}
{
}

std::unique_ptr<CtImportedNode> CtMDImport::import_file(const fs::path& file)
{
    if (file.extension() != ".md")
        return nullptr;

    const Glib::ustring file_contents = CtStrUtil::markup_to_text(read_file(file.string()));
    _parser->wipe_doc();
    _parser->set_local_dir(file.parent_path().string());
    _parser->feed(file_contents);
    _add_left_out_pictures(file, _parser->doc().missing_images());
    if (not _parser->last_error().empty()) left_out_files.push_back(file.string()); // a part of it is missing

    std::unique_ptr<CtImportedNode> node = std::make_unique<CtImportedNode>(file, file.stem());
    node->xml_content = _parser->doc().document();

    return node;
}

std::unique_ptr<CtImportedNode> CtKeepnoteImport::import_file(const fs::path& file)
{
    for (auto ignore: {"__TRASH__", "__NOTEBOOK__"})
        if (file.string().find(ignore) != std::string::npos)
            return nullptr;
    if (file.filename().string() != "page.html")
        return nullptr;

    const Glib::ustring keepnoteStr = CtStrUtil::markup_to_text(read_file(file.string()));
    CtHtml2Xml parser{_config};
    parser.set_local_dir(file.parent_path().string());
    parser.feed(keepnoteStr);
    _add_left_out_pictures(file, parser.missing_images());
    auto node = std::make_unique<CtImportedNode>(file, file.parent_path().stem());
    node->xml_content->create_root_node_by_import(parser.doc().get_root_node());
    //spdlog::debug(keepnoteStr);
    //spdlog::debug(node->xml_content->write_to_string());
    return node;
}

namespace {

std::unique_ptr<CtImportedNode> mempad_page_to_node(const CtMempadParser::page& page, const fs::path& path)
{
    auto node = std::make_unique<CtImportedNode>(path, page.name);
    auto& doc = node->xml_content;
    create_root_plaintext_text_el(*doc, page.contents);

    return node;
}

template<typename ITER>
ITER up_to_same_level(ITER start, ITER upper_bound, int level)
{
    while (start != upper_bound) {
        if (start->level == level) {
            return start;
        }
        ++start;
    }
    return start;
}

std::unique_ptr<CtImportedNode> mempad_pages_to_nodes(const CtMempadParser::page& page,
                                                      const std::vector<CtMempadParser::page>& child_pages,
                                                      const fs::path& path)
{
    auto node = mempad_page_to_node(page, path);
    for (auto iter = child_pages.begin(); iter != child_pages.end(); ++iter) {
        if (iter->level == page.level + 1) {
            // Direct child
            auto last_child_child = up_to_same_level(iter + 1, child_pages.end(), iter->level);
            std::vector<CtMempadParser::page> child_children;
            if (iter + 1 != last_child_child) {
                child_children.insert(child_children.end(), iter + 1, last_child_child);
            }
            node->children.emplace_back(mempad_pages_to_nodes(*iter, child_children, path));
        }
    }
    return node;
}

std::unique_ptr<CtImportedNode> mempad_tree_to_node(const std::vector<CtMempadParser::page>& pages,
                                                    const fs::path& path)
{
    CtMempadParser::page dummy_page{
        .level = 0,
        .name = "Root",
        .contents = ""
    };
    auto node = mempad_pages_to_nodes(dummy_page, pages, path);
    return node;
}

} // namespace (anonymous)

std::unique_ptr<CtImportedNode> CtMempadImporter::import_file(const fs::path& file)
{
    const std::string file_contents = read_file(file.string());
    CtMempadParser parser;
    parser.feed(file_contents);
    std::vector<CtMempadParser::page> pages = parser.parsed_pages();
    auto node = mempad_tree_to_node(pages, file);
    return node;
}

std::unique_ptr<CtImportedNode> CtIndentedListImporter::import_file(const fs::path& file)
{
    const std::string file_contents = read_file(file.string());
    CtIndentedListParser parser;
    parser.feed(file_contents);
    std::vector<CtMempadParser::page> pages = parser.parsed_pages();
    auto node = mempad_tree_to_node(pages, file);
    return node;
}

std::unique_ptr<CtImportedNode> CtTreepadImporter::import_file(const fs::path& file)
{
    const std::string file_contents = read_file(file.string());
    CtTreepadParser parser;
    parser.feed(file_contents);
    std::vector<CtMempadParser::page> pages = parser.parsed_pages();
    auto node = mempad_tree_to_node(pages, file);
    return node;
}

namespace {

std::unique_ptr<CtImportedNode> to_ct_node(const CtLeoParser::leo_node& leo_node, const fs::path& path)
{
    auto node = std::make_unique<CtImportedNode>(path, leo_node.name);
    node->xml_content = std::make_shared<xmlpp::Document>();
    create_root_plaintext_text_el(*node->xml_content, leo_node.content);

    for (const auto& l_node : leo_node.children) {
        node->children.emplace_back(to_ct_node(l_node, path));
    }

    return node;
}

std::unique_ptr<CtImportedNode> generate_leo_root_node(std::vector<CtLeoParser::leo_node> leo_nodes, const fs::path& path) {
    CtLeoParser::leo_node dummy_node;
    dummy_node.name = "Leo Root";
    dummy_node.children = std::move(leo_nodes);

    return to_ct_node(dummy_node, path);
}

std::unique_ptr<CtImportedNode> node_to_ct_node(const CtRedNotebookParser::node& node, const fs::path& path)
{
    auto ct_node = std::make_unique<CtImportedNode>(path, node.name);

    if (!node.doc) {
        ct_node->xml_content = std::make_shared<xmlpp::Document>();
        create_root_plaintext_text_el(*ct_node->xml_content, "");
    } else {
        ct_node->xml_content = node.doc;
    }

    return ct_node;
}

std::unique_ptr<CtImportedNode> generate_ct_node_hierarchy(std::string&& root_name, const std::vector<CtRedNotebookParser::node>& nodes, const fs::path& path)
{
    CtRedNotebookParser::node root{ std::move(root_name) };
    auto ct_root = node_to_ct_node(root, path);

    for (const auto& node : nodes) {
        ct_root->children.emplace_back(node_to_ct_node(node, path));
    }
    return ct_root;
}

} // namespace (anonymous)

std::unique_ptr<CtImportedNode> CtLeoImporter::import_file(const fs::path& path)
{
    const std::string file_contents = read_file(path.string());
    CtLeoParser parser;
    parser.feed(file_contents);
    return generate_leo_root_node(parser.nodes(), path);
}

std::unique_ptr<CtImportedNode> CtRedNotebookImporter::import_file(const fs::path& path)
{
    return _parse_input(path);
}

std::unique_ptr<CtImportedNode> CtRedNotebookImporter::_parse_input(const fs::path& path)
{
    const std::string file_contents = read_file(path.string());
    CtRedNotebookParser parser{_ct_config};
    parser.feed(file_contents);
    return generate_ct_node_hierarchy("RedNotebook Root", parser.nodes(), path);
}

std::unique_ptr<CtImportedNode> CtNoteCaseHTMLImporter::import_file(const fs::path& path)
{
    const std::string file_contents = read_file(path.string());
    CtNoteCaseHTMLParser parser{_ct_config};
    parser.feed(file_contents);
    return generate_ct_node_hierarchy("NoteCase Root", parser.nodes(), path);
}

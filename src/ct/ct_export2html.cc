/*
 * ct_export2html.cc
 *
 * Copyright 2009-2025 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2025 Evgenii Gurianov <https://github.com/txe>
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

#include "ct_export2html.h"
#include "ct_misc_utils.h"
#include "ct_main_win.h"
#include "ct_image.h"
#include "ct_dialogs.h"
#include "ct_storage_control.h"
#include "ct_logging.h"
#include "ct_filesystem.h"
#include "ct_list.h"
#include <glib/gstdio.h>
#include <fstream>

namespace {

class CtWriteError : public std::runtime_error
{
public:
    explicit CtWriteError(const fs::path& filepath) : std::runtime_error{str::format(_("Write to %s Failed"), filepath.string())} {}
};

void write_file(const fs::path& filepath, const std::string& content)
{
    if (not g_file_set_contents(filepath.c_str(), content.data(), static_cast<gssize>(content.size()), nullptr)) throw CtWriteError{filepath};
}

} // namespace

CtExport2Html::CtExport2Html(CtMainWin* pCtMainWin)
 : _pCtMainWin{pCtMainWin}
 , _pCtConfig{pCtMainWin->get_ct_config()}
{
}

bool CtExport2Html::prepare_html_folder(fs::path dir_place,
                                        fs::path new_folder,
                                        bool export_overwrite,
                                        fs::path& export_path)
{
    if (dir_place.empty()) {
        dir_place = CtDialogs::folder_select_dialog(_pCtMainWin, _pCtConfig->pickDirExport);
        if (dir_place.empty())
            return false;
    }
    new_folder = CtMiscUtil::clean_from_chars_not_for_filename(new_folder.string()) + "_HTML";
    new_folder = fs::prepare_export_folder(dir_place, new_folder, export_overwrite);
    _export_dir = dir_place / new_folder;
    _images_dir = _export_dir / "images";
    _embed_dir = _export_dir / "EmbeddedFiles";
    _res_dir = _export_dir / "res";
    g_mkdir_with_parents(_export_dir.c_str(), 0777);
    g_mkdir_with_parents(_images_dir.c_str(), 0777);
    g_mkdir_with_parents(_embed_dir.c_str(), 0777);
    g_mkdir_with_parents(_res_dir.c_str(), 0777);

    // The stylesheet is copied to the config dir once and reused from there so
    // that a user can customise it. That also means a shipped fix never reaches
    // anyone who already has a copy, so the file is versioned: bump the number
    // when data/*.css changes and existing users pick the new one up, keeping
    // any edits they made to the old file.
    fs::path config_dir = fs::get_cherrytree_configdir();
    fs::path styles_css_filepath = config_dir / "styles5.css";
    if (not fs::is_regular_file(styles_css_filepath)) {
        fs::path styles_css_original = fs::path(fs::get_cherrytree_datadir()) / fs::path("data") / "styles5.css";
        fs::copy_file(styles_css_original, styles_css_filepath);
    }
    fs::copy_file(styles_css_filepath, _res_dir / "styles5.css");

    fs::path styles_js_filepath = config_dir / "script3.js";
    if (not fs::is_regular_file(styles_js_filepath)) {
        fs::path script_js_original = fs::get_cherrytree_datadir() / "data" / "script3.js";
        fs::copy_file(script_js_original, styles_js_filepath);
    }
    fs::copy_file(styles_js_filepath, _res_dir / "script3.js");

    export_path = _export_dir;

    return true;
}

void CtExport2Html::node_export_to_html(CtTreeIter tree_iter,
                                        const CtExportOptions& options,
                                        const Glib::ustring& index,
                                        int sel_start,
                                        int sel_end)
{
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = tree_iter.get_node_text_buffer();
    if (not pTextBuffer) {
        throw std::runtime_error(str::format(_("Failed to retrieve the content of the node '%s'"), tree_iter.get_node_name().raw()));
    }
    Glib::ustring html_text = str::format(HTML_HEADER, tree_iter.get_node_name().raw(), _get_doc_css().raw());
    if (not index.empty() and options.index_in_page) {
        auto script = R"HTML(
            <script type='text/javascript'>
                function in_frame () { try { return window.self !== window.top; } catch (e) { return true; } }
                if (!in_frame()) {
                    var page = location.pathname.substring(location.pathname.lastIndexOf("/") + 1);
                    window.location = 'index.html#' + page;
                }
            </script>)HTML";
        html_text = str::replace(html_text, "<script></script>", script);
    }
    html_text += "<div class='page'>";
    if (options.include_node_name) {
        html_text += "<h1 class='title'>" + tree_iter.get_node_name() + "</h1><br/>";
    }
    std::vector<Glib::ustring> html_slots;
    std::vector<CtAnchoredWidget*> widgets;
    if (tree_iter.get_node_is_text()) {
        Glib::ustring node_html_text;
        _html_get_from_treestore_node(tree_iter, sel_start, sel_end, html_slots, widgets, false/*single_file*/);
        int images_count{0};
        for (size_t i = 0; i < html_slots.size(); ++i) {
            node_html_text += html_slots[i];
            if (i < widgets.size()) {
                try {
                    if (dynamic_cast<CtHorizLine*>(widgets[i]))
                        node_html_text += "<hr/>";
                    else if (auto embfile = dynamic_cast<CtImageEmbFile*>(widgets[i]))
                        node_html_text += _get_embfile_html(embfile, tree_iter, _embed_dir);
                    else if (auto image = dynamic_cast<CtImage*>(widgets[i]))
                        node_html_text += _get_image_html(image, _images_dir, images_count, &tree_iter, false/*single_file*/);
                    else if (auto table = dynamic_cast<CtTableCommon*>(widgets[i]))
                        node_html_text += _get_table_html(table, &tree_iter, &images_count, false/*single_file*/);
                    else if (auto codebox = dynamic_cast<CtCodebox*>(widgets[i]))
                        node_html_text += _get_codebox_html(codebox);
                }
                catch (const CtWriteError&) { throw; }
                catch (std::exception& ex) {
                    spdlog::debug("caught ex: {}", ex.what());
                }
                catch (...) {
                    spdlog::debug("unknown ex");
                }
            }
        }
        Gtk::TextIter start_iter = pTextBuffer->get_iter_at_offset(sel_start == -1 ? 0 : sel_start);
        Gtk::TextIter end_iter = sel_end == -1 ? pTextBuffer->end() : pTextBuffer->get_iter_at_offset(sel_end);
        std::vector<Glib::ustring> node_lines = str::split(node_html_text, "\n");
        if (node_lines.size() > 0) {
            std::vector<bool> rtl_for_lines = CtStrUtil::get_rtl_for_lines(start_iter.get_text(end_iter));
            while (rtl_for_lines.size() < node_lines.size()) { rtl_for_lines.push_back(false); }
            const size_t lastIdx = node_lines.size() - 1;
            for (size_t i = 0; i <= lastIdx; ++i) {
                if (i < lastIdx or not node_lines.at(i).empty()) {
                    html_text += _wrap_html_line(node_lines.at(i), rtl_for_lines.at(i));
                }
            }
            html_text += _get_canvases_html(tree_iter, _images_dir, images_count);
        }
    }
    else {
        html_text += _html_get_from_code_buffer(pTextBuffer, sel_start, sel_end, tree_iter.get_node_syntax_highlighting());
    }
    if (not index.empty() and not options.index_in_page) {
        html_text += Glib::ustring("<p align=\"center\">") + "<img src=\"" + Glib::build_filename("images", "home.svg") + "\" height=\"22\" width=\"22\">" +
                CtConst::CHAR_SPACE + CtConst::CHAR_SPACE + "<a href=\"index.html\">" + _("Index") + "</a></p>";
    }
    html_text += "</div>"; // div class='page'
    html_text += HTML_FOOTER;

    fs::path node_html_filepath = _export_dir / _get_html_filename(tree_iter);
    write_file(node_html_filepath, html_text.raw());
}

void CtExport2Html::nodes_all_export_to_multiple_html(bool all_tree,
                                                      const CtExportOptions& options)
{
    fs::path home_svg = fs::get_cherrytree_datadir() / fs::path("icons") / "ct_home.svg";
    fs::copy_file(home_svg, _images_dir / "home.svg");

    // create tree links text
    Glib::ustring tree_links_text = // dont' use R"HTML, it gives unnecessary " "
          "<div class='tree'>\n"
          "<p>\n"
          "<strong>Index</strong></br>\n"
          "<button onclick='expandAllSubtrees()'>Expand All</button> <button onclick='collapseAllSubtrees()'>Collapse All</button>\n"
          "</p>\n"
          "<ul class='outermost'>\n";
    CtTreeIter tree_iter = all_tree ? _pCtMainWin->get_tree_store().get_ct_iter_first() : _pCtMainWin->curr_tree_iter();
    for (; tree_iter; ++tree_iter) {
        _tree_links_text_iter(tree_iter, tree_links_text, 1, options.index_in_page);
        if (not all_tree) break;
    }
    tree_links_text += "</ul>\n";
    tree_links_text += "</div>\n";

    // create index html page
    Glib::ustring html_text = str::format(HTML_HEADER, _pCtMainWin->get_ct_storage()->get_file_name().string(), _get_doc_css().raw());
    if (options.index_in_page) {
        html_text += "<div class='two-panels'>\n<div class='tree-panel'>\n";
        html_text += tree_links_text;
        html_text += "</div>\n";
        html_text += "<div class='page-panel'><iframe src='' id='page_frame'></iframe></div>";
        html_text += "</div>"; // two-panels
    }
    else {
        html_text += "<div class='page'>" + tree_links_text + "</div>";
    }
    html_text += "<script src='res/script3.js'></script>\n";
    html_text += HTML_FOOTER;
    fs::path node_html_filepath = _export_dir / "index.html";
    write_file(node_html_filepath, html_text.raw());

    // create html pages
    // function to iterate nodes
    std::function<void(CtTreeIter)> f_traverseFunc;
    f_traverseFunc = [this, &f_traverseFunc, &options, &tree_links_text](CtTreeIter tree_iter) {
        node_export_to_html(tree_iter, options, tree_links_text, -1, -1);
        for (auto child_iter = tree_iter->children().begin(); child_iter != tree_iter->children().end(); ++child_iter) {
            f_traverseFunc(_pCtMainWin->get_tree_store().to_ct_tree_iter(child_iter));
        }
    };
    // start to iterarte nodes
    tree_iter = all_tree ? _pCtMainWin->get_tree_store().get_ct_iter_first() : _pCtMainWin->curr_tree_iter();
    for (; tree_iter; ++tree_iter) {
        f_traverseFunc(tree_iter);
        if (not all_tree) break;
    }
}

void CtExport2Html::nodes_all_export_to_single_html(bool all_tree, const CtExportOptions&)
{
    fs::path index_html_filepath = _export_dir / "index.html";
    // no half page stays when there is no room for the end of it
    const std::string part_filepath = index_html_filepath.string() + ".part";
    std::ofstream file{fs::path{part_filepath}.c_str(), std::ios::binary | std::ios::trunc};
    auto remove_part = scope_guard([&](void*) {
        if (file.is_open()) file.close();
        if (fs::exists(part_filepath)) (void)fs::remove(part_filepath);
    });
    const auto f_write = [&](const Glib::ustring& text) {
        if (not file.write(text.data(), static_cast<std::streamsize>(text.bytes()))) throw CtWriteError{index_html_filepath};
    };

    // create html pages
    // function to iterate nodes
    Glib::ustring tree_links_text;
    std::function<void(CtTreeIter, int)> f_traverseFunc;
    f_traverseFunc = [this, &f_traverseFunc, &f_write](CtTreeIter tree_iter, int node_level) {
        Glib::ustring html_text = "<div class='page'>";
        html_text += "<a name=\"" + _get_html_filename(tree_iter) + "\"></a>";
        html_text += "<h1 class='title level-" + std::to_string(node_level) + "'>" + tree_iter.get_node_name() + "</h1><br/>";
        std::vector<Glib::ustring> html_slots;
        std::vector<CtAnchoredWidget*> widgets;
        if (tree_iter.get_node_is_text()) {
            Glib::ustring node_html_text;
            _html_get_from_treestore_node(tree_iter, -1, -1, html_slots, widgets, true/*single_file*/);
            int images_count = 0;
            for (size_t i = 0; i < html_slots.size(); ++i) {
                node_html_text += html_slots[i];
                if (i < widgets.size()) {
                    try {
                        if (dynamic_cast<CtHorizLine*>(widgets[i]))
                            node_html_text += "<hr/>";
                        else if (auto embfile = dynamic_cast<CtImageEmbFile*>(widgets[i]))
                            node_html_text += _get_embfile_html(embfile, tree_iter, _embed_dir);
                        else if (auto image = dynamic_cast<CtImage*>(widgets[i]))
                            node_html_text += _get_image_html(image, _images_dir, images_count, &tree_iter, true/*single_file*/);
                        else if (auto table = dynamic_cast<CtTableCommon*>(widgets[i]))
                            node_html_text += _get_table_html(table, &tree_iter, &images_count, true/*single_file*/);
                        else if (auto codebox = dynamic_cast<CtCodebox*>(widgets[i]))
                            node_html_text += _get_codebox_html(codebox);
                    }
                    catch (const CtWriteError&) { throw; }
                    catch (std::exception& ex) {
                        spdlog::debug("caught ex: {}", ex.what());
                    }
                    catch (...) {
                        spdlog::debug("unknown ex");
                    }
                }
            }
            std::vector<Glib::ustring> node_lines = str::split(node_html_text, "\n");
            if (node_lines.size() > 0) {
                std::vector<bool> rtl_for_lines = CtStrUtil::get_rtl_for_lines(tree_iter.get_node_text_buffer()->get_text());
                while (rtl_for_lines.size() < node_lines.size()) { rtl_for_lines.push_back(false); }
                const size_t lastIdx = node_lines.size() - 1;
                for (size_t i = 0; i <= lastIdx; ++i) {
                    if (i < lastIdx or not node_lines.at(i).empty()) {
                        html_text += _wrap_html_line(node_lines.at(i), rtl_for_lines.at(i));
                    }
                }
                html_text += _get_canvases_html(tree_iter, _images_dir, images_count);
            }
        }
        else {
            Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = tree_iter.get_node_text_buffer();
            if (not pTextBuffer) {
                throw std::runtime_error(str::format(_("Failed to retrieve the content of the node '%s'"), tree_iter.get_node_name().raw()));
            }
            html_text += _html_get_from_code_buffer(pTextBuffer, -1, -1, tree_iter.get_node_syntax_highlighting());
        }
        html_text += "</div>"; // div class='page'
        f_write(html_text);
        html_text.clear();

        for (auto child_iter = tree_iter->children().begin(); child_iter != tree_iter->children().end(); ++child_iter) {
            f_traverseFunc(_pCtMainWin->get_tree_store().to_ct_tree_iter(child_iter), node_level + 1);
        }
    };

    Glib::ustring html_header = str::format(HTML_HEADER, _pCtMainWin->get_ct_storage()->get_file_name().string(), _get_doc_css().raw());
    f_write(html_header);

    // start to iterarte nodes
    CtTreeIter tree_iter = all_tree ? _pCtMainWin->get_tree_store().get_ct_iter_first() : _pCtMainWin->curr_tree_iter();
    for (; tree_iter; ++tree_iter) {
        f_traverseFunc(tree_iter, 1);
        if (not all_tree) break;
    }
    f_write(HTML_FOOTER);
    file.close();
    if (not file or 0 != g_rename(part_filepath.c_str(), index_html_filepath.c_str())) throw CtWriteError{index_html_filepath};
}

Glib::ustring CtExport2Html::_get_node_icon_html(CtTreeIter& tree_iter)
{
    CtTreeStore& treeStore = _pCtMainWin->get_tree_store();
    const char* icon_name = treeStore.get_node_icon(treeStore.get_store()->iter_depth(tree_iter),
                                                    tree_iter.get_node_syntax_highlighting(),
                                                    tree_iter.get_node_custom_icon_id());
    if (not icon_name) return {};
    const std::string filename = std::string{"icon_"} + icon_name + ".png";
    // The icons live in the compiled gresource, not as installable files, so
    // take the same pixbuf the tree draws and write it out once per distinct
    // icon rather than trying to copy an svg that is not on disk.
    if (_exported_icon_names.insert(icon_name).second) {
        try {
            auto rPixbuf = _pCtMainWin->get_icon_theme()->load_icon(icon_name, treeStore.get_tree_icon_size());
            if (rPixbuf) rPixbuf->save((_images_dir / filename).string(), "png");
        }
        catch (const Glib::Error& ex) {
            spdlog::warn("html export: node icon {} not exported, {}", icon_name, ex.what().raw());
            return {};
        }
    }
    return "<img src='" + Glib::ustring{Glib::build_filename("images", filename)} +
           "' class='ct-node-icon' alt=''/> ";
}

void CtExport2Html::_tree_links_text_iter(CtTreeIter tree_iter,
                                          Glib::ustring& tree_links_text,
                                          int tree_count_level,
                                          bool index_in_page)
{
    Glib::ustring href = str::replace(_get_html_filename(tree_iter), "'", "\\'");
    Glib::ustring node_name = _get_node_icon_html(tree_iter) + tree_iter.get_node_name();
    if (tree_iter->children().empty()) {
        if (index_in_page)
            tree_links_text += "<li class='leaf'><a href='#' onclick=\"changeFrame('" + href + "')\">" + node_name + "</a></li>\n";
        else
            tree_links_text += "<li class='leaf'><a href='" + href + "'>" + node_name + "</a></li>\n";
    }
    else {
        if (index_in_page)
            tree_links_text += "<li><button onclick='toggleSubTree(this)'>-</button> <a href='#' onclick=\"changeFrame('" + href + "')\">" + node_name + "</a></li>";
        else
            tree_links_text += "<li><button onclick='toggleSubTree(this)'>-</button> <a href='" + href + "'>" + node_name +"</a></li>";
        tree_links_text += "<ul class='subtree'>\n";
        for (auto child_iter = tree_iter->children().begin(); child_iter != tree_iter->children().end(); ++child_iter) {
            _tree_links_text_iter(_pCtMainWin->get_tree_store().to_ct_tree_iter(child_iter), tree_links_text, tree_count_level + 1, index_in_page);
        }
        tree_links_text += "</ul>\n";
    }
}

Glib::ustring CtExport2Html::selection_export_to_html(Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                                      Gtk::TextIter start_iter,
                                                      Gtk::TextIter end_iter,
                                                      const Glib::ustring& syntax_highlighting,
                                                      const std::list<CtAnchoredWidget*>* pCellWidgets/*=nullptr*/)
{
    Glib::ustring html_text{HTML_HEADER_CLIPBOARD};
    if (syntax_highlighting == CtConst::RICH_TEXT_ID) {
        Glib::ustring node_html_text;
        int images_count{0};
        fs::path tempFolder = _pCtMainWin->get_ct_tmp()->getHiddenDirPath("IMAGE_TEMP_FOLDER");
        int start_offset = start_iter.get_offset();
        std::list<CtAnchoredWidget*> widgets;
        if (pCellWidgets) {
            for (auto* w : *pCellWidgets) {
                if (auto anchor = w->getTextChildAnchor()) {
                    auto wIter = text_buffer->get_iter_at_child_anchor(anchor);
                    int off = wIter.get_offset();
                    if (off >= start_iter.get_offset() && off < end_iter.get_offset()) {
                        widgets.push_back(w);
                    }
                }
            }
        }
        else {
            widgets = _pCtMainWin->curr_tree_iter().get_anchored_widgets(start_iter.get_offset(), end_iter.get_offset());
        }
        for (CtAnchoredWidget* widget : widgets) {
            int end_offset = widget->getOffset();
            node_html_text += html_process_slot(_pCtConfig, _pCtMainWin, start_offset, end_offset, text_buffer, false/*single_file*/);
            if (dynamic_cast<CtHorizLine*>(widget)) node_html_text += "<hr/>";
            else if (CtImage* image = dynamic_cast<CtImage*>(widget)) node_html_text += _get_image_html(image, tempFolder, images_count, nullptr, false/*single_file*/);
            else if (auto table = dynamic_cast<CtTableCommon*>(widget)) node_html_text += _get_table_html(table, nullptr, &images_count, false/*single_file*/);
            else if (auto codebox = dynamic_cast<CtCodebox*>(widget)) node_html_text += _get_codebox_html(codebox);
            start_offset = end_offset;
        }
        node_html_text += html_process_slot(_pCtConfig, _pCtMainWin, start_offset, end_iter.get_offset(), text_buffer, false/*single_file*/);

        // For clipboard, use <br/> for line breaks instead of wrapping each line
        // in <p> tags — the <p> wrapping breaks <ul>/<ol> list structure and
        // produces invalid HTML that external apps cannot parse correctly.
        while (node_html_text.size() >= 1 and node_html_text[node_html_text.size() - 1] == '\n') {
            node_html_text.erase(node_html_text.size() - 1);
        }
        html_text += str::replace(node_html_text, "\n", "<br/>");
    }
    else {
        html_text += _html_get_from_code_buffer(text_buffer,
                                                start_iter.get_offset(),
                                                end_iter.get_offset(),
                                                syntax_highlighting,
                                                true/*from_selection*/);
    }
    html_text += HTML_FOOTER_CLIPBOARD;
    return html_text;
}

Glib::ustring CtExport2Html::table_export_to_html(CtTableCommon* table)
{
    Glib::ustring html_text{HTML_HEADER_CLIPBOARD};
    html_text += _get_table_html(table);
    html_text += HTML_FOOTER_CLIPBOARD;
    return html_text;
}

Glib::ustring CtExport2Html::codebox_export_to_html(CtCodebox* codebox)
{
    Glib::ustring html_text{HTML_HEADER_CLIPBOARD};
    html_text += _get_codebox_html(codebox);
    html_text += HTML_FOOTER_CLIPBOARD;
    return html_text;
}

Glib::ustring CtExport2Html::_get_embfile_html(CtImageEmbFile* embfile,
                                               CtTreeIter tree_iter,
                                               fs::path embed_dir)
{
    const Glib::ustring embfile_align_text = _get_object_alignment_string(embfile->getJustification());
    const std::string file_name = embfile->get_file_name().string();
    const std::string node_id = std::to_string(tree_iter.get_node_id_data_holder()) + "-";
    std::string name = node_id + file_name;
    // Another file with this name stays. Some file systems take "A" and "a" for the same
    gchar* const pChecksum = g_compute_checksum_for_data(G_CHECKSUM_SHA256, reinterpret_cast<const guchar*>(embfile->get_raw_blob().data()), embfile->get_raw_blob().size());
    const std::string checksum{pChecksum};
    g_free(pChecksum);
    for (int num = 2;; ++num) {
        const auto it = _embfile_checksums.find(Glib::ustring{name}.lowercase().raw());
        if (_embfile_checksums.end() == it or it->second == checksum) break; // a shared node has the same files again
        name = node_id + std::to_string(num) + "-" + file_name;
    }
    write_file(embed_dir / name, embfile->get_raw_blob());
    _embfile_checksums[Glib::ustring{name}.lowercase().raw()] = checksum;

    Glib::ustring href{name};
    for (const auto& item : {std::pair{"%", "%25"}, std::pair{"#", "%23"}, std::pair{"?", "%3F"}}) href = str::replace(href, item.first, item.second);
    const Glib::ustring embfile_html = "<table style=\"" + embfile_align_text + "\"><tr><td><a href=\"EmbeddedFiles/" +
            str::xml_escape(href) + "\">Linked file: " + str::xml_escape(file_name) + " </a></td></tr></table>";
    return embfile_html;
}

Glib::ustring CtExport2Html::_get_image_html(CtImage* image,
                                             const fs::path& images_dir,
                                             int& images_count,
                                             CtTreeIter* pCtTreeIter,
                                             const bool single_file)
{
    if (CtImageAnchor* imageAnchor = dynamic_cast<CtImageAnchor*>(image)) {
        return "<a name=\"" + imageAnchor->get_anchor_name() + "\"></a>";
    }
    images_count += 1;
    Glib::RefPtr<Gdk::Pixbuf> rShownPixbuf = image->get_export_pixbuf();
    Glib::RefPtr<Gdk::Pixbuf> rFilePixbuf = image->get_export_pixbuf_full();
    Glib::ustring image_size;
    if (rFilePixbuf->get_width() != rShownPixbuf->get_width() or rFilePixbuf->get_height() != rShownPixbuf->get_height()) {
        image_size = " width=\"" + std::to_string(rShownPixbuf->get_width()) +
                     "\" height=\"" + std::to_string(rShownPixbuf->get_height()) + "\"";
    }
    Glib::ustring image_name, image_rel_path;
    if (pCtTreeIter) {
        image_name = std::to_string(pCtTreeIter->get_node_id_data_holder()) + "-" + std::to_string(images_count) + ".png";
        image_rel_path = (fs::path{"images"} / image_name).string_unix();
    }
    else if (single_file) {
        image_name = std::to_string(images_count) + ".png";
        image_rel_path = (fs::path{"images"} / image_name).string_unix();
    }
    else {
        // Clipboard path: embed as base64 data URI so external apps can paste the image
        g_autofree gchar* pBuffer{NULL};
        gsize buffer_size;
        rFilePixbuf->save_to_buffer(pBuffer, buffer_size, "png");
        Glib::ustring data_uri = "data:image/png;base64," + Glib::Base64::encode(std::string(pBuffer, buffer_size));
        Glib::ustring image_html = "<img src=\"" + data_uri + "\"" + image_size + " />";
        CtImagePng* png = dynamic_cast<CtImagePng*>(image);
        if (png and not png->get_link().empty()) {
            Glib::ustring href = _get_href_from_link_prop_val(_pCtMainWin, png->get_link(), single_file);
            image_html = "<a href=\"" + href + "\">" + image_html + "</a>";
        }
        return image_html;
    }

    Glib::ustring image_html = "<img src=\"" + image_rel_path + "\" alt=\"" + image_rel_path + "\"" + image_size + " />";
    CtImagePng* png = dynamic_cast<CtImagePng*>(image);
    if (png and not png->get_link().empty()) {
        Glib::ustring href = _get_href_from_link_prop_val(_pCtMainWin, png->get_link(), single_file);
        image_html = "<a href=\"" + href + "\">" + image_html + "</a>";
    }

    rFilePixbuf->save((images_dir / image_name).string(), "png");
    return image_html;
}

// The shipped stylesheet pins a font so an export looks the same everywhere, but
// that also means it never looks like the editor. Emit the user's configured
// fonts as an override. Sizes are the un-zoomed ones, so the exported file does
// not depend on the zoom level in force when it was made.
// Wrap one line of node content for output.
//
// Two things this gets right that the plain "<p>" + line + "</p>" did not:
//  - A line holding a block element (table, div, hr, list, pre) must not go
//    inside a <p>: the browser closes the paragraph at the block start, which
//    splits lists and breaks table nesting. Such a line is wrapped in a <div>.
//  - Paragraph alignment arrives as a marker class on a span, because
//    text-align does nothing on an inline element. Move it onto the wrapper.
Glib::ustring CtExport2Html::_wrap_html_line(const Glib::ustring& line, const bool is_rtl)
{
    Glib::ustring style;
    Glib::ustring content = line;
    if (content.find("<!--ct-align-center-->") != Glib::ustring::npos)       style = " style=\"text-align: center;\"";
    else if (content.find("<!--ct-align-right-->") != Glib::ustring::npos)   style = " style=\"text-align: right;\"";
    else if (content.find("<!--ct-align-justify-->") != Glib::ustring::npos) style = " style=\"text-align: justify;\"";
    for (const char* marker : {"<!--ct-align-center-->", "<!--ct-align-right-->", "<!--ct-align-justify-->"}) {
        content = str::replace(content, marker, "");
    }

    bool has_block = false;
    for (const char* tag : {"<table", "<div", "<hr", "<ul", "<ol", "<pre"}) {
        if (content.find(tag) != Glib::ustring::npos) { has_block = true; break; }
    }
    const Glib::ustring tag = has_block ? "div" : "p";
    const Glib::ustring dir = is_rtl ? " dir=\"rtl\"" : "";
    return "<" + tag + dir + style + ">" + content + "</" + tag + ">";
}

// Drawing canvases are document-model objects rather than anchored widgets, so
// they never reach the widget dispatch and used to be dropped from every export.
// Render each with the same painter the editor uses and emit it as an image.
Glib::ustring CtExport2Html::_get_canvases_html(CtTreeIter tree_iter, const fs::path& images_dir, int& images_count)
{
    Glib::ustring html;
    const auto canvases = tree_iter.get_drawing_canvases();
    for (size_t i = 0; i < canvases.size(); ++i) {
        const CtDrawingCanvas& canvas = canvases[i];
        if (canvas.width <= 0.0 or canvas.height <= 0.0) continue;
        const int w = std::max(1, static_cast<int>(std::ceil(canvas.width)));
        const int h = std::max(1, static_cast<int>(std::ceil(canvas.height)));
        auto surface = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, w, h);
        auto cr = Cairo::Context::create(surface);
        CtDrawingOverlay::render_for_export(cr, canvas, 0.0, 0.0, 1.0);
        surface->flush();
        auto pixbuf = Gdk::Pixbuf::create(surface, 0, 0, w, h);
        if (not pixbuf) continue;
        ++images_count;
        const std::string name = std::to_string(tree_iter.get_node_id_data_holder()) + "-canvas-" +
                                 std::to_string(i + 1) + ".png";
        pixbuf->save((images_dir / name).string(), "png");
        html += "<div><img src=\"" + Glib::ustring{(fs::path("images") / name).string_unix()} +
                "\" alt=\"" + str::xml_escape(canvas.name.empty() ? Glib::ustring{"drawing"} : Glib::ustring{canvas.name}) +
                "\" /></div>";
    }
    return html;
}

Glib::ustring CtExport2Html::_get_doc_css()
{
    auto f_size = [](const Glib::ustring& fontStr, const int resetSize)->int{
        return resetSize > 0 ? resetSize : CtFontUtil::get_font_size(fontStr);
    };
    auto f_hex = [](const Gdk::RGBA& rgba)->std::string{
        char buf[8];
        snprintf(buf, sizeof buf, "#%02x%02x%02x",
                 static_cast<int>(rgba.get_red()   * 255),
                 static_cast<int>(rgba.get_green() * 255),
                 static_cast<int>(rgba.get_blue()  * 255));
        return buf;
    };
    const CtConfig* cfg = _pCtMainWin->get_ct_config();
    // The monospace tag and a codebox look nothing alike on screen. The tag is a
    // character style -- family and colours, and GTK cannot draw a border on a
    // text tag at all -- while a codebox really is a framed box. Give each its
    // own rule here, with a div.page prefix so these beat the shipped stylesheet
    // even when an installed copy of it is older than this build.
    const bool msDedicated = cfg->msDedicatedFont and not cfg->monospaceFont.empty();
    const Glib::ustring msFamily = CtFontUtil::get_font_family(msDedicated ? cfg->monospaceFont : cfg->codeFont);
    const int msSize = msDedicated ? f_size(cfg->monospaceFont, cfg->msResetFontSize)
                                   : f_size(cfg->codeFont, cfg->codeResetFontSize);
    // Colours come from the editor rather than from the stylesheet's own fixed
    // palette: pages from the rich text style scheme, codeboxes from the code
    // one, and the index tree from the tree colours. The node title banner has
    // no counterpart on screen, so it follows the tree -- it names the node the
    // way a tree row does.
    const std::string pageBg = f_hex(cfg->get_rt_bg_color());
    const std::string pageFg = f_hex(cfg->get_rt_fg_color());
    const std::string codeBg = f_hex(cfg->get_style_scheme_bg_color(cfg->taStyleScheme));
    const std::string codeFg = f_hex(cfg->get_style_scheme_fg_color(cfg->taStyleScheme));

    Glib::ustring css = "  <style type=\"text/css\">\n";
    css += "    body, div.page { font-family: \"" + CtFontUtil::get_font_family(cfg->rtFont) +
           "\", sans-serif; font-size: " + std::to_string(f_size(cfg->rtFont, cfg->rtResetFontSize)) + "pt;"
           " color: " + pageFg + "; background-color: " + pageBg + "; }\n";
    css += "    div.page pre, div.page .codebox { font-family: \"" + CtFontUtil::get_font_family(cfg->codeFont) +
           "\", monospace; font-size: " + std::to_string(f_size(cfg->codeFont, cfg->codeResetFontSize)) + "pt;"
           " color: " + codeFg + "; background-color: " + codeBg + "; }\n";
    css += "    div.page code { font-family: \"" + msFamily +
           "\", monospace; font-size: " + std::to_string(msSize) + "pt;"
           " border: none; padding: 0;";
    // Colours travel as a pair or not at all. The configured monospace
    // foreground defaults to a light grey meant for the editor's dark theme --
    // emitting that on its own over a light page would render the text
    // invisible. With no configured background, inherit the page colours the
    // way every other run of exported text does.
    if (not cfg->monospaceBg.empty()) {
        css += " background-color: " + cfg->monospaceBg + ";";
        if (not cfg->monospaceFg.empty()) css += " color: " + cfg->monospaceFg + ";";
    }
    else {
        // stated rather than left out: an installed stylesheet older than this
        // build paints a codebox grey behind every monospace run
        css += " background-color: transparent;";
    }
    css += " }\n";
    // One buffer line becomes one <p>, so the browser's default paragraph margin
    // would open a blank line between every pair of lines. The editor puts the
    // configured space around lines there, nothing more.
    css += "    div.page p { margin: " + std::to_string(cfg->spaceAroundLines) + "px 0; }\n";
    css += "    div.page h1.title { color: " + cfg->ttDefFg + "; background: " + cfg->ttDefBg + "; }\n";
    css += "    .tree, .tree-panel { color: " + cfg->ttDefFg +
           "; background: " + cfg->ttDefBg + "; }\n";
    css += "    .page-panel, .page-panel iframe { background: " + pageBg + "; }\n";
    css += "    .tree li:hover { color: " + cfg->ttSelFg + "; background: " + cfg->ttSelBg + "; }\n";
    css += "    img.ct-node-icon { vertical-align: text-bottom; border: none; }\n";
    css += "  </style>\n";
    return css;
}

Glib::ustring CtExport2Html::_get_codebox_html(CtCodebox* codebox)
{
    Glib::ustring codebox_html = "<div class=\"codebox\">";
    codebox_html += _html_get_from_code_buffer(codebox->get_buffer(), -1, -1, codebox->get_syntax_highlighting());
    codebox_html += "</div>";
    return codebox_html;
}

Glib::ustring CtExport2Html::_get_rich_cell_html(CtRichCell* pCell,
                                                 CtTreeIter* pTreeIter,
                                                 int* pImagesCount,
                                                 bool single_file)
{
    auto rBuffer = pCell->get_buffer();
    if (not rBuffer) return {};

    // Refresh widget offsets from their child anchors so they are accurate
    // (the cell content may have been edited after load).
    std::vector<CtAnchoredWidget*> widgets;
    widgets.reserve(pCell->getEmbeddedWidgets().size());
    for (Gtk::TextIter it = rBuffer->begin(); ; ) {
        Glib::RefPtr<Gtk::TextChildAnchor> rAnchor = it.get_child_anchor();
        if (rAnchor) {
            for (CtAnchoredWidget* pW : pCell->getEmbeddedWidgets()) {
                if (pW->getTextChildAnchor() == rAnchor) {
                    pW->updateOffset(it.get_offset());
                    widgets.push_back(pW);
                    break;
                }
            }
        }
        if (not it.forward_char()) break;
    }
    std::sort(widgets.begin(), widgets.end(),
              [](CtAnchoredWidget* a, CtAnchoredWidget* b) { return a->getOffset() < b->getOffset(); });

    int dummy_images_count{0};
    int& images_count = pImagesCount ? *pImagesCount : dummy_images_count;

    Glib::ustring cell_html;
    int start_offset{0};
    for (CtAnchoredWidget* pW : widgets) {
        const int widget_offset = pW->getOffset();
        cell_html += html_process_slot(_pCtConfig, _pCtMainWin, start_offset, widget_offset, rBuffer, single_file);
        if (auto* pEmbFile = dynamic_cast<CtImageEmbFile*>(pW)) {
            if (pTreeIter) {
                cell_html += _get_embfile_html(pEmbFile, *pTreeIter, _embed_dir);
            }
        }
        else if (auto* pImage = dynamic_cast<CtImage*>(pW)) {
            cell_html += _get_image_html(pImage, _images_dir, images_count, pTreeIter, single_file);
        }
        start_offset = widget_offset + 1; // skip past the OBJECT REPLACEMENT CHARACTER
    }
    cell_html += html_process_slot(_pCtConfig, _pCtMainWin, start_offset, -1, rBuffer, single_file);

    // html_process_slot uses '\n' as the line separator; the outer code splits the
    // node body on '\n' to wrap each line in <p>...</p>. Inside a <td>, newlines
    // would leak out and break the paragraph wrapping, so convert them to <br/>.
    cell_html = str::replace(cell_html, "\n", "<br/>");
    while (cell_html.size() >= 5 and cell_html.compare(cell_html.size() - 5, 5, "<br/>") == 0) {
        cell_html.erase(cell_html.size() - 5);
    }
    return cell_html;
}

Glib::ustring CtExport2Html::_get_table_html(CtTableCommon* table,
                                             CtTreeIter* pTreeIter,
                                             int* pImagesCount,
                                             bool single_file)
{
    auto* pRichTable = dynamic_cast<CtTableRich*>(table);
    std::vector<std::vector<Glib::ustring>> rows;
    if (not pRichTable) {
        table->write_strings_matrix(rows);
    }
    const CtTableStyle& style = table->getTableStyle();

    // Only emit inline styles when they differ from the default appearance
    const bool hasCustomBorder = (style.borderWidth != 1 || style.borderColor != "#000000");
    const bool hasCustomBg = !style.tableBgColor.empty();
    const bool hasCustomCellBg = !style.cellBgColors.empty();
    const bool hasCustomCellBorder = !style.cellBorderWidths.empty() || !style.cellBorderColors.empty();
    const bool hasAnyStyling = hasCustomBorder || hasCustomBg || hasCustomCellBg || hasCustomCellBorder;

    std::string tableStyle;
    if (hasCustomBorder) {
        if (style.borderWidth > 0) {
            tableStyle += "border: " + std::to_string(style.borderWidth) + "px solid " + style.borderColor + "; ";
        }
    }
    if (hasAnyStyling) {
        // Per-cell borders need collapsed borders; otherwise adjacent cells double up.
        tableStyle += "border-collapse: collapse; ";
    }
    if (hasCustomBg) {
        tableStyle += "background-color: " + style.tableBgColor + "; ";
    }

    Glib::ustring table_html = "<table class=\"table\"";
    if (!tableStyle.empty()) {
        table_html += " style=\"" + Glib::ustring{tableStyle} + "\"";
    }
    table_html += ">";

    // Preserve column widths so the exported table matches what the user sees in the editor.
    {
        const auto colWidths = table->get_col_widths();
        Glib::ustring colgroup;
        for (size_t i = 0; i < colWidths.size(); ++i) {
            const int w = colWidths.at(i);
            if (w > 0) {
                colgroup += "<col style=\"width: " + std::to_string(w) + "px;\"/>";
            }
            else {
                colgroup += "<col/>";
            }
        }
        if (!colgroup.empty()) {
            table_html += "<colgroup>" + colgroup + "</colgroup>";
        }
    }

    const size_t numRows = pRichTable ? pRichTable->get_num_rows() : rows.size();
    const size_t numCols = pRichTable ? pRichTable->get_num_columns()
                                      : (rows.empty() ? 0u : rows.front().size());

    auto resolveCellBorderWidth = [&](size_t r, size_t c) -> int {
        const auto it = style.cellBorderWidths.find({r, c});
        return (it != style.cellBorderWidths.end()) ? it->second : style.borderWidth;
    };
    auto resolveCellBorderColor = [&](size_t r, size_t c) -> std::string {
        const auto it = style.cellBorderColors.find({r, c});
        return (it != style.cellBorderColors.end()) ? it->second : style.borderColor;
    };
    auto resolveCellBg = [&](size_t r, size_t c) -> std::string {
        const auto it = style.cellBgColors.find({r, c});
        if (it != style.cellBgColors.end()) return it->second;
        return style.tableBgColor; // empty if not set
    };
    auto resolveCellHAlign = [&](size_t r, size_t c) -> std::string {
        const auto it = style.cellHAlign.find({r, c});
        if (it != style.cellHAlign.end()) return it->second;
        return style.tableHAlignDefault;
    };
    auto resolveCellVAlign = [&](size_t r, size_t c) -> std::string {
        const auto it = style.cellVAlign.find({r, c});
        if (it != style.cellVAlign.end()) return it->second;
        return style.tableVAlignDefault;
    };
    auto resolveCellWrap = [&](size_t r, size_t c) -> bool {
        // Returns true if wrap is on (the default), false if off.
        const auto it = style.cellWrap.find({r, c});
        if (it != style.cellWrap.end()) return it->second;
        if (style.tableWrapDefaultSet) return style.tableWrapDefault;
        return true; // default: wrap on
    };

    auto resolveRowMinHeight = [&](size_t r) -> int {
        const auto it = style.rowMinHeights.find(r);
        if (it != style.rowMinHeights.end()) return it->second;
        return style.rowMinHeightDefault;
    };

    bool first{true};
    for (size_t rowIdx = 0; rowIdx < numRows; ++rowIdx) {
        const int rowMinH = resolveRowMinHeight(rowIdx);
        if (rowMinH > 0) {
            table_html += "<tr style=\"height: " + std::to_string(rowMinH) + "px;\">";
        }
        else {
            table_html += "<tr>";
        }
        for (size_t colIdx = 0; colIdx < numCols; ++colIdx) {
            Glib::ustring content;
            if (pRichTable) {
                // Rich cells: serialize per-cell formatted HTML (formatting + embedded widgets).
                CtRichCell* pCell = pRichTable->getRichCell(rowIdx, colIdx);
                if (pCell) {
                    content = _get_rich_cell_html(pCell, pTreeIter, pImagesCount, single_file);
                }
            }
            else {
                content = str::xml_escape(rows.at(rowIdx).at(colIdx));
            }
            if (content.empty()) {
                content = " "; // Otherwise the table will render with squashed cells
            }
            std::string cellStyle;
            if (hasCustomBorder || hasCustomCellBorder) {
                const int w = resolveCellBorderWidth(rowIdx, colIdx);
                if (w > 0) {
                    cellStyle += "border: " + std::to_string(w) + "px solid " +
                                 resolveCellBorderColor(rowIdx, colIdx) + "; ";
                }
                else {
                    cellStyle += "border: none; ";
                }
            }
            // Browsers (and historically the shipped styles4.css) fill <th> with a grey
            // background. The CherryTree editor doesn't grey its headers, so always emit
            // an explicit background-color on header cells to neutralise that default.
            const std::string bgColor = resolveCellBg(rowIdx, colIdx);
            if (!bgColor.empty()) {
                cellStyle += "background-color: " + bgColor + "; ";
            }
            else if (first) {
                cellStyle += "background-color: transparent; ";
            }
            // Horizontal alignment. styles4.css centers cells by default, but the
            // CherryTree editor uses left-alignment for rich cells; emit the resolved
            // halign (or "left" for rich tables) so the export matches what the user sees.
            const std::string halign = resolveCellHAlign(rowIdx, colIdx);
            if (!halign.empty()) {
                cellStyle += "text-align: " + halign + "; ";
            }
            else if (pRichTable) {
                cellStyle += "text-align: left; ";
            }
            // Vertical alignment. Browsers default <td> to "middle"; CherryTree's editor
            // shows rich cells top-aligned, so emit "top" when nothing else is set.
            const std::string valign = resolveCellVAlign(rowIdx, colIdx);
            if (!valign.empty()) {
                cellStyle += "vertical-align: " + valign + "; ";
            }
            else if (pRichTable) {
                cellStyle += "vertical-align: top; ";
            }
            // Word wrapping: when the editor has wrap off, the cell expands to fit its content.
            if (!resolveCellWrap(rowIdx, colIdx)) {
                cellStyle += "white-space: nowrap; ";
            }
            const Glib::ustring cellAttr = cellStyle.empty() ? "" : Glib::ustring{" style=\"" + cellStyle + "\""};
            if (first) {
                table_html += "<th" + cellAttr + ">" + content + "</th>";
            } else {
                table_html += "<td" + cellAttr + ">" + content + "</td>";
            }
        }
        if (first) {
            first = false;
        }
        table_html += "</tr>";
    }
    table_html += "</table>";
    return table_html;
}

Glib::ustring CtExport2Html::_html_get_from_code_buffer(const Glib::RefPtr<Gtk::TextBuffer>& code_buffer,
                                                        int sel_start,
                                                        int sel_end,
                                                        const std::string& syntax_highlighting,
                                                        const bool from_selection/*=false*/)
{
    Gtk::TextIter curr_iter = sel_start >= 0 ? code_buffer->get_iter_at_offset(sel_start) : code_buffer->begin();
    Gtk::TextIter end_iter = sel_end >= 0 ? code_buffer->get_iter_at_offset(sel_end) : code_buffer->end();

    _pCtMainWin->apply_syntax_highlighting(code_buffer, syntax_highlighting, false/*forceReApply*/);
    gtk_source_buffer_ensure_highlight(GTK_SOURCE_BUFFER(code_buffer->gobj()), curr_iter.gobj(), end_iter.gobj());

    Glib::ustring html_text;
    Glib::ustring former_tag_str = CtConst::COLOR_48_BLACK;
    bool span_opened = false;
    for (;;) {
        std::vector<Glib::RefPtr<Gtk::TextTag>> curr_tags = curr_iter.get_tags();
        if (curr_tags.size() > 0) {
            Glib::ustring curr_tag_str{CtConst::COLOR_48_BLACK};
            int font_weight = curr_tags[0]->property_weight().get_value();
            for (auto& curr_tag : curr_tags) {
                if (curr_tag->property_foreground_set()) {
                    Glib::ustring tmpTagStr = curr_tag->property_foreground_rgba().get_value().to_string();
                    if (tmpTagStr != curr_tag_str) {
                        curr_tag_str = tmpTagStr;
                        font_weight = curr_tag->property_weight().get_value();
                        break;
                    }
#if 0
                    spdlog::debug("{} TAG FG={} BG={} WEIGHT={}", curr_iter.get_offset(),
                        curr_tag->property_foreground_rgba().get_value().to_string().c_str(),
                        curr_tag->property_background_rgba().get_value().to_string().c_str(),
                        curr_tag->property_weight().get_value());
#endif
                }
            }
            if (curr_tag_str == CtConst::COLOR_48_BLACK) {
                if (former_tag_str != curr_tag_str) {
                    former_tag_str = curr_tag_str;
                    // end of tag
                    html_text += "</span>";
                    span_opened = false;
                }
            }
            else {
                if (former_tag_str != curr_tag_str) {
                    former_tag_str = curr_tag_str;
                    if (span_opened) html_text += "</span>";
                    // start of tag
                    Glib::ustring color = CtRgbUtil::rgb_to_no_white(curr_tag_str);
                    color = CtRgbUtil::get_rgb24str_from_str_any(color);
                    html_text += "<span style=\"color:" + color + ";font-weight:" + std::to_string(font_weight) + "\">";
                    span_opened = true;
                }
            }
        }
        else if (span_opened) {
            span_opened = false;
            former_tag_str = CtConst::COLOR_48_BLACK;
            html_text += "</span>";
        }
        Glib::ustring sym = str::xml_escape(Glib::ustring(1, curr_iter.get_char()));
        html_text += sym;
        if (not curr_iter.forward_char() || (sel_end >= 0 && curr_iter.get_offset() >= sel_end)) {
            if (span_opened) html_text += "</span>";
            break;
        }
    }

    html_text = str::replace(html_text, CtConst::CHAR_NEWLINE, "<br />");
    if (from_selection) html_text = "<pre style=\"display:inline;\">" + html_text + "</pre>";
    else html_text = "<pre>" + html_text + "</pre>";
    //spdlog::debug("{}", html_text);
    return html_text;
}

void CtExport2Html::_html_get_from_treestore_node(CtTreeIter tree_iter,
                                                  int sel_start,
                                                  int sel_end,
                                                  std::vector<Glib::ustring>& out_slots,
                                                  std::vector<CtAnchoredWidget*>& out_widgets,
                                                  const bool single_file)
{
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = tree_iter.get_node_text_buffer();
    if (not pTextBuffer) {
        throw std::runtime_error(str::format(_("Failed to retrieve the content of the node '%s'"), tree_iter.get_node_name().raw()));
    }
    auto widgets = tree_iter.get_anchored_widgets(sel_start, sel_end);
    out_widgets = std::vector<CtAnchoredWidget*>(widgets.begin(), widgets.end()); // copy from list to vector

    out_slots.clear();
    int start_offset = sel_start == -1 ? 0 : sel_start;
    for (auto widget : out_widgets) {
        int end_offset = widget->getOffset();
        out_slots.push_back(html_process_slot(_pCtConfig, _pCtMainWin, start_offset, end_offset, pTextBuffer, single_file));
        start_offset = end_offset;
    }
    if (sel_end == -1) {
        out_slots.push_back(html_process_slot(_pCtConfig, _pCtMainWin, start_offset, -1, pTextBuffer, single_file));
    }
    else {
        out_slots.push_back(html_process_slot(_pCtConfig, _pCtMainWin, start_offset, sel_end, pTextBuffer, single_file));
    }
}

/*static*/int CtExport2Html::_html_process_list_info_change(Glib::ustring& curr_html_text,
                                                            std::list<CtListType>& nested_list_types,
                                                            CtListInfo* pListInfoFrom,
                                                            const CtListInfo* pListInfoTo)
{
    if (*pListInfoFrom == *pListInfoTo) {
        return 0;
    }
    int ret_forward_start{0};
    // With its number: otherwise the browser counts from 1 in each list
    const Glib::ustring li_start = CtListType::Number == pListInfoTo->type ? Glib::ustring{"<li value=\""} + std::to_string(pListInfoTo->num_seq) + "\">" : CtConst::TAG_LI_START;
    auto f_increase_level_ol = [&](){
        curr_html_text += (CtConst::TAG_OL_START + li_start);
        nested_list_types.push_back(pListInfoTo->type);
        ret_forward_start = 3*pListInfoTo->level + CtList::get_leading_chars_num(pListInfoTo->type, pListInfoTo->num_seq);
    };
    auto f_increase_level_ul = [&](){
        curr_html_text += (CtConst::TAG_UL_START + CtConst::TAG_LI_START);
        nested_list_types.push_back(pListInfoTo->type);
        if (CtListType::Bullet == pListInfoTo->type) {
            // we don't want to remove the TODO status character, only if bullet
            ret_forward_start = 3*pListInfoTo->level + CtList::get_leading_chars_num(pListInfoTo->type, pListInfoTo->num_seq);
        }
    };
    auto f_new_li = [&](){
        const bool to_number = CtListType::Number == pListInfoTo->type;
        if (not nested_list_types.empty() and to_number != (CtListType::Number == nested_list_types.back())) {
            // numbers and bullets on the same level are two lists
            curr_html_text += CtConst::TAG_LI_END + (to_number ? CtConst::TAG_UL_END : CtConst::TAG_OL_END);
            nested_list_types.pop_back();
            if (to_number) f_increase_level_ol();
            else f_increase_level_ul();
            return;
        }
        curr_html_text += (CtConst::TAG_LI_END + li_start);
        ret_forward_start = 3*pListInfoTo->level + CtList::get_leading_chars_num(pListInfoTo->type, pListInfoTo->num_seq);
    };
    auto f_same_li_new_line = [&](){
        ret_forward_start = 3*(pListInfoTo->level + 1) - 1;
    };
    auto f_decrease_level_to_current = [&](){
        int delta_levels = pListInfoFrom->level - pListInfoTo->level;
        while (delta_levels-- > 0 and nested_list_types.size() > 0) {
            const CtListType leaf_type = nested_list_types.back();
            nested_list_types.pop_back();
            curr_html_text += (CtConst::TAG_LI_END +
                (CtListType::Number == leaf_type ? CtConst::TAG_OL_END : CtConst::TAG_UL_END));
        }
    };
    if (/*FROM*/CtListType::None == pListInfoFrom->type) {
        if (/*TO*/CtListType::None == pListInfoTo->type) {
            spdlog::debug("?? unexp None to None");
        }
        else if (/*TO*/CtListType::Number == pListInfoTo->type) {
            f_increase_level_ol();
        }
        else {
            // TO CtListType::Bullet, CtListType::Todo
            f_increase_level_ul();
        }
    }
    else if (/*FROM*/CtListType::Number == pListInfoFrom->type) {
        if (/*TO*/CtListType::None == pListInfoTo->type) {
            f_decrease_level_to_current();
        }
        else if (/*TO*/CtListType::Number == pListInfoTo->type) {
            if (pListInfoTo->level == pListInfoFrom->level) {
                if (pListInfoTo->startoffs == pListInfoFrom->startoffs and
                    pListInfoTo->count_nl > pListInfoFrom->count_nl)
                {
                    // continuation of the list item on a new line
                    f_same_li_new_line();
                }
                else {
                    // a new list item
                    f_new_li();
                }
            }
            else if (pListInfoTo->level > pListInfoFrom->level) {
                for (int i = 0; i < (pListInfoTo->level - pListInfoFrom->level); ++i) {
                    f_increase_level_ol();
                }
            }
            else {
                f_decrease_level_to_current();
                f_new_li();
            }
        }
        else {
            // TO != TYPE CtListType::Bullet, CtListType::Todo
            if (pListInfoTo->level == pListInfoFrom->level) {
                spdlog::debug("?? unexp same level != type");
                f_new_li();
            }
            else if (pListInfoTo->level > pListInfoFrom->level) {
                for (int i = 0; i < (pListInfoTo->level - pListInfoFrom->level); ++i) {
                    f_increase_level_ul();
                }
            }
            else {
                f_decrease_level_to_current();
                f_new_li();
            }
        }
    }
    else {
        // FROM CtListType::Bullet, CtListType::Todo
        if (/*TO*/CtListType::None == pListInfoTo->type) {
            f_decrease_level_to_current();
        }
        else if (/*TO != type*/CtListType::Number == pListInfoTo->type) {
            if (pListInfoTo->level == pListInfoFrom->level) {
                spdlog::debug("?? unexp same level != type");
                f_new_li();
            }
            else if (pListInfoTo->level > pListInfoFrom->level) {
                for (int i = 0; i < (pListInfoTo->level - pListInfoFrom->level); ++i) {
                    f_increase_level_ol();
                }
            }
            else {
                f_decrease_level_to_current();
                f_new_li();
            }
        }
        else {
            // TO CtListType::Bullet, CtListType::Todo
            if (pListInfoTo->level == pListInfoFrom->level) {
                if (pListInfoTo->startoffs == pListInfoFrom->startoffs and
                    pListInfoTo->count_nl > pListInfoFrom->count_nl)
                {
                    // continuation of the list item on a new line
                    f_same_li_new_line();
                }
                else {
                    // a new list item
                    f_new_li();
                }
            }
            else if (pListInfoTo->level > pListInfoFrom->level) {
                for (int i = 0; i < (pListInfoTo->level - pListInfoFrom->level); ++i) {
                    f_increase_level_ul();
                }
            }
            else {
                f_decrease_level_to_current();
                f_new_li();
            }
        }
    }
    *pListInfoFrom = *pListInfoTo;
    return ret_forward_start;
}

/*static*/Glib::ustring CtExport2Html::html_process_slot(const CtConfig* const pCtConfig,
                                                         CtMainWin* const pCtMainWin, // the unit tests may pass nullptr here!
                                                         int start_offset,
                                                         int end_offset,
                                                         Glib::RefPtr<Gtk::TextBuffer> curr_buffer,
                                                         const bool single_file)
{
    Glib::ustring curr_html_text;
    CtListInfo curr_list_info;
    std::list<CtListType> nested_list_types;
    CtTextIterUtil::SerializeFunc f_html_serialise = [&](Gtk::TextIter& start_iter,
                                                         Gtk::TextIter& curr_iter,
                                                         CtCurrAttributesMap& curr_attributes,
                                                         CtListInfo* pCurrListInfo)
    {
        //spdlog::debug("'{}' t={} s={} l={} c={} n={}", start_iter.get_text(curr_iter), static_cast<int>(pCurrListInfo->type),
        //    pCurrListInfo->startoffs, pCurrListInfo->level, pCurrListInfo->count_nl, pCurrListInfo->num_seq);
        Glib::ustring list_html_tags;
        const int forward_start = _html_process_list_info_change(list_html_tags, nested_list_types, &curr_list_info, pCurrListInfo);
        //spdlog::debug("fw={} +'{}'", forward_start, list_html_tags.raw());
        if (list_html_tags.size() > 0) curr_html_text += list_html_tags;
        if (forward_start > 0) {
            while ('\n' == start_iter.get_char()) {
                if (not start_iter.forward_char()) break;
            }
            start_iter.forward_chars(forward_start);
        }
        const Glib::ustring html_slot = _html_text_serialize(pCtMainWin, start_iter, curr_iter, curr_attributes, single_file);
        //spdlog::debug("slot({})='{}'", html_slot.size(), html_slot.raw());
        curr_html_text += html_slot;
    };
    CtTextIterUtil::generic_process_slot(pCtConfig, start_offset, end_offset, curr_buffer, f_html_serialise, true/*list_info*/);

    for (auto header : {CtConst::TAG_PROP_VAL_H1, CtConst::TAG_PROP_VAL_H2, CtConst::TAG_PROP_VAL_H3,
                        CtConst::TAG_PROP_VAL_H4, CtConst::TAG_PROP_VAL_H5, CtConst::TAG_PROP_VAL_H6})
    {
        curr_html_text = str::replace(curr_html_text, ("</" + Glib::ustring{header} + "><" + Glib::ustring{header} + " >").c_str(), "");
    }
    CtListInfo list_info_none;
    (void)_html_process_list_info_change(curr_html_text, nested_list_types, &curr_list_info, &list_info_none);

    return curr_html_text;
}

/*static*/Glib::ustring CtExport2Html::_html_text_serialize(CtMainWin* const pCtMainWin, // the unit tests may pass nullptr here!
                                                            Gtk::TextIter start_iter,
                                                            Gtk::TextIter end_iter,
                                                            const CtCurrAttributesMap& curr_attributes,
                                                            const bool single_file)
{
    Glib::ustring html_attrs;
    bool superscript_active{false};
    bool subscript_active{false};
    bool monospace_active{false};
    bool bold_active{false};
    bool italic_active{false};
    Glib::ustring hN_active;
    Glib::ustring href;
    // Paragraph alignment cannot be applied to an inline span, so it is carried
    // out on a marker class and moved onto the enclosing <p> by the wrapper.
    Glib::ustring justify_marker;
    for (auto tag_property : CtConst::TAG_PROPERTIES) {
        if (curr_attributes.at(tag_property).empty()) {
            continue;
        }
        Glib::ustring property_value = curr_attributes.at(tag_property);
        if (tag_property == CtConst::TAG_WEIGHT) {
            // font-weight:bolder
            // tag_property = "font-weight"
            // property_value = "bolder"
            bold_active = true;
            continue;
        }
        else if (tag_property == CtConst::TAG_FOREGROUND) {
            // color:#FFFF00
            tag_property = "color";
            Glib::ustring color_no_white = CtRgbUtil::rgb_to_no_white(property_value);
            property_value = CtRgbUtil::get_rgb24str_from_str_any(color_no_white);
        }
        else if (tag_property == CtConst::TAG_BACKGROUND) {
            // background-color:#FFFF00
            tag_property = "background-color";
            property_value = CtRgbUtil::get_rgb24str_from_str_any(property_value);
        }
        else if (tag_property == CtConst::TAG_STYLE) {
            // font-style:italic
            // tag_property = "font-style"
            // property_value = cons.TAG_PROP_ITALIC
            italic_active = true;
            continue;
        }
        else if (tag_property == CtConst::TAG_UNDERLINE) {
            // text-decoration:underline
            tag_property = "text-decoration";
            property_value = CtConst::TAG_UNDERLINE;
        }
        else if (tag_property == CtConst::TAG_STRIKETHROUGH) {
            // text-decoration:line-through
            tag_property = "text-decoration";
            property_value = "line-through";
        }
        else if (tag_property == CtConst::TAG_SCALE) {
            if (property_value == CtConst::TAG_PROP_VAL_SUP) {
                superscript_active = true;
                continue;
            }
            else if (property_value == CtConst::TAG_PROP_VAL_SUB) {
                subscript_active = true;
                continue;
            }
            else {
                // font-size:xx-large/x-large/x-small
                tag_property = "font-size";
                if (property_value == CtConst::TAG_PROP_VAL_SMALL) {
                    property_value = "x-small";
                }
                else if (property_value == CtConst::TAG_PROP_VAL_H1 or
                         property_value == CtConst::TAG_PROP_VAL_H2 or
                         property_value == CtConst::TAG_PROP_VAL_H3 or
                         property_value == CtConst::TAG_PROP_VAL_H4 or
                         property_value == CtConst::TAG_PROP_VAL_H5 or
                         property_value == CtConst::TAG_PROP_VAL_H6)
                {
                    // TODO apply user defined scalable tag properies
                    hN_active = property_value;
                }
            }
        }
        else if (tag_property == CtConst::TAG_FAMILY) {
            monospace_active = true;
            continue;
        }
        else if (tag_property == CtConst::TAG_JUSTIFICATION) {
            // Paragraph alignment: text-align does nothing on an inline span, so
            // it cannot be emitted here. Mark the run instead and let the
            // paragraph wrapper move it onto the enclosing <p>.
            if (CtConst::TAG_PROP_VAL_CENTER == property_value) justify_marker = "ct-align-center";
            else if (CtConst::TAG_PROP_VAL_RIGHT == property_value) justify_marker = "ct-align-right";
            else if (CtConst::TAG_PROP_VAL_FILL == property_value) justify_marker = "ct-align-justify";
            continue;
        }
        else if (tag_property == CtConst::TAG_INVISIBLE) {
            // not a CSS property; emitting it produced a bogus "invisible:...;"
            continue;
        }
        else if (tag_property == CtConst::TAG_LINK) {
            // <a href="http://www.example.com/">link-text goes here</a>
            if (pCtMainWin) {
                href = _get_href_from_link_prop_val(pCtMainWin, property_value, single_file);
            }
            continue;
        }
        html_attrs += Glib::ustring{tag_property.data()} + ":" + property_value + ";";
    }

    // split by \n to support RTL lines
    Glib::ustring html_text;
    std::vector<Glib::ustring> lines = str::split(start_iter.get_text(end_iter), "\n");
    const size_t lastIdx = lines.size() - 1;
    for (size_t i = 0; i < lines.size(); ++i) {
        Glib::ustring tagged_text = str::xml_escape(lines[i]);

        if (not hN_active.empty()) {
            tagged_text = Glib::ustring{"<"} + hN_active + ">" + tagged_text + Glib::ustring{"</"} + hN_active + ">";
        }
        else if (not href.empty()) {
            tagged_text = "<a href=\"" + href + "\">" + tagged_text + "</a>";
        }
        else if (not html_attrs.empty()) {
            if (html_attrs.find("x-small") != Glib::ustring::npos) {
                tagged_text = "<small>" + tagged_text + "</small>";
            }
            else {
                tagged_text = "<span style=\"" + html_attrs + "\">" + tagged_text + "</span>";
            }
        }
        if (superscript_active) tagged_text = "<sup>" + tagged_text + "</sup>";
        if (subscript_active) tagged_text = "<sub>" + tagged_text + "</sub>";
        if (monospace_active) tagged_text = "<code>" + tagged_text + "</code>";
        if (bold_active) tagged_text = "<strong>" + tagged_text + "</strong>";
        if (italic_active) tagged_text = "<em>" + tagged_text + "</em>";
        if (not justify_marker.empty() and not tagged_text.empty()) {
            // A comment, not a span: it cannot affect rendering, and the wrapper
            // strips it once the alignment has been moved onto the paragraph.
            tagged_text = "<!--" + justify_marker + "-->" + tagged_text;
        }
        html_text += tagged_text;

        // add '\n' between lines
        if (i < lastIdx) {
            html_text += CtConst::CHAR_NEWLINE;
        }
    }
    return html_text;
}

/*static*/std::string CtExport2Html::_get_href_from_link_prop_val(CtMainWin* const pCtMainWin,
                                                                  const Glib::ustring& link_prop_val,
                                                                  const bool single_file)
{
    CtLinkEntry link_entry = CtMiscUtil::get_link_entry_from_property(link_prop_val);
    if (CtLinkType::None == link_entry.type) {
        return "";
    }

    std::string href;
    if (CtLinkType::Webs == link_entry.type) {
        href = link_entry.webs;
    }
    else if (CtLinkType::File == link_entry.type) {
        href = "file://" + link_process_filepath(link_entry.file, pCtMainWin->get_ct_storage()->get_file_path().parent_path().string(), true/*forHtml*/);
    }
    else if (CtLinkType::Fold == link_entry.type) {
        href = "file://" + link_process_folderpath(link_entry.fold, pCtMainWin->get_ct_storage()->get_file_path().parent_path().string(), true/*forHtml*/);
    }
    else if (CtLinkType::Node == link_entry.type) {
        CtTreeIter node = pCtMainWin->get_tree_store().get_node_from_node_id(link_entry.node_id);
        if (node) {
            href = _get_html_filename(node);
            if (not link_entry.anch.empty()) {
                if (single_file) {
                    href = "#" + link_entry.anch;
                }
                else {
                    href += "#" + link_entry.anch;
                }
            }
            else if (single_file) {
                href = "#" + href; // we use the name of the multi file html file as a single file anchor name
            }
        }
    }
    return href;
}

std::string CtExport2Html::link_process_filepath(const std::string& filepath_raw, const std::string& relative_to, const bool forHtml)
{
    fs::path filepath = filepath_raw;
    fs::path abs_filepath = fs::canonical(filepath, relative_to);
    if (not fs::is_regular_file(filepath) && fs::is_regular_file(abs_filepath))
        filepath = abs_filepath;
    return forHtml ? filepath.string_unix() : filepath.string();
}

std::string CtExport2Html::link_process_folderpath(const std::string& folderpath_raw, const std::string& relative_to, const bool forHtml)
{
    fs::path folderpath = folderpath_raw;
    fs::path abs_folderpath = fs::canonical(folderpath, relative_to);
    if (not fs::is_directory(folderpath) && fs::is_directory(abs_folderpath))
        folderpath = abs_folderpath;
    return forHtml ? folderpath.string_unix() : folderpath.string();
}

// Returns the style attribute(s) according to the alignment
Glib::ustring CtExport2Html::_get_object_alignment_string(Glib::ustring alignment)
{
    if (alignment == CtConst::TAG_PROP_VAL_CENTER) return "margin-left:auto;margin-right:auto";
    if (alignment == CtConst::TAG_PROP_VAL_RIGHT) return "margin-left:auto";
    return "display:inline-table";
}

// Get the HTML page filename given the tree iter
/*static*/Glib::ustring CtExport2Html::_get_html_filename(CtTreeIter tree_iter)
{
    Glib::ustring name = CtMiscUtil::get_node_hierarchical_name(tree_iter, "--"/*separator*/,
        true/*for_filename*/, true/*root_to_leaf*/, true/*trail_node_id*/, ".html"/*trailer*/);
    return str::replace(name, "#", "~");
}

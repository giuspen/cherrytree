/*
 * ct_actions_export.cc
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
#include "ct_export2pdf.h"
#include "ct_export2html.h"
#include "ct_export2txt.h"
#include "ct_storage_control.h"
#include <glib/gstdio.h>
#include "ct_logging.h"

// Print Page Setup Operations
void CtActions::export_print_page_setup()
{
    _pCtMainWin->get_ct_print().run_page_setup_dialog(_pCtMainWin);
}

void CtActions::export_print()
{
    _export_print(false, "", false);
}

void CtActions::export_to_pdf()
{
    _export_print(true, "", false);
}

void CtActions::export_to_html()
{
    _export_to_html("", false);
}

void CtActions::export_to_txt()
{
    _export_to_txt("", false);
}

void CtActions::export_to_ct()
{
    if (not _is_there_selected_node_or_error()) {
        return;
    }
    const auto selected_roots = _selected_tree_roots();
    const CtExporting export_type = CtDialogs::selnode_selnodeandsub_alltree_dialog(
        *_pCtMainWin,
        true/*also_selection*/,
        nullptr/*include_node_name*/,
        nullptr/*new_node_page*/,
        nullptr/*last_index_in_page*/,
        nullptr/*last_single_file*/,
        _pCtMainWin->selected_tree_node_ids().size() > 1u
    );
    if (CtExporting::NONESAVE == export_type) {
        return;
    }
    int start_offset{0};
    int end_offset{-1};
    if (CtExporting::SELECTED_TEXT == export_type) {
        if (not _is_there_text_selection_or_error()) {
            return;
        }
        Gtk::TextIter iter_sel_start, iter_sel_end;
        _curr_buffer()->get_selection_bounds(iter_sel_start, iter_sel_end);
        start_offset = iter_sel_start.get_offset();
        end_offset = iter_sel_end.get_offset();
    }
    const fs::path& currDocFilepath = _pCtMainWin->get_ct_storage()->get_file_path();
    CtDialogs::CtStorageSelectArgs storageSelArgs{};
    if (not currDocFilepath.empty()) {
        storageSelArgs.ctDocType = fs::get_doc_type_from_file_ext(currDocFilepath);
        storageSelArgs.ctDocEncrypt = fs::get_doc_encrypt_from_file_ext(currDocFilepath);
    }
    if (not CtDialogs::choose_data_storage_dialog(_pCtMainWin, storageSelArgs)) {
        return;
    }
    const std::string fileExtension = CtMiscUtil::get_doc_extension(storageSelArgs.ctDocType, storageSelArgs.ctDocEncrypt);
    std::string proposed_name;
    if (CtExporting::ALL_TREE == export_type) {
        proposed_name = currDocFilepath.string();
        CtMiscUtil::filepath_extension_fix(storageSelArgs.ctDocType, storageSelArgs.ctDocEncrypt, proposed_name);
    }
    else {
        const CtTreeIter name_node = selected_roots.empty()
            ? _pCtMainWin->curr_tree_iter()
            : selected_roots.front();
        proposed_name = CtMiscUtil::get_node_hierarchical_name(name_node) + fileExtension;
    }
    CtDialogs::CtFileSelectArgs fileSelArgs{};
    fileSelArgs.curr_file_name = proposed_name;
    if (not currDocFilepath.empty()) {
        fileSelArgs.curr_folder = currDocFilepath.parent_path();
    }
    std::string new_filepath;
    do {
        if (CtDocType::MultiFile == storageSelArgs.ctDocType) {
            new_filepath = CtDialogs::folder_save_as_dialog(_pCtMainWin, fileSelArgs);
        }
        else {
            fileSelArgs.filter_name = _("CherryTree File");
            fileSelArgs.filter_pattern.push_back(std::string{CtConst::CHAR_STAR}+fileExtension);
            fileSelArgs.overwrite_confirmation = false; // as not supported for the multifile, we do in both cases elsewhere
            new_filepath = CtDialogs::file_save_as_dialog(_pCtMainWin, fileSelArgs);
        }
        if (new_filepath.empty()) {
            return;
        }
        CtMiscUtil::filepath_extension_fix(storageSelArgs.ctDocType, storageSelArgs.ctDocEncrypt, new_filepath);
        if (currDocFilepath == new_filepath) {
            CtDialogs::warning_dialog(_("The file/folder in use cannot be overwritten!\nPlease use a different name or location."), *_pCtMainWin);
        }
    }
    while (currDocFilepath == new_filepath);
    
    if (Glib::file_test(new_filepath, Glib::FILE_TEST_EXISTS)) {
        // overwrite confirmation here
        std::string message;
        if (Glib::file_test(new_filepath, Glib::FILE_TEST_IS_DIR)) {
            // if the output is multifile and the folder is empty, then we are good, otherwise we need to ask
            if (CtDocType::MultiFile != storageSelArgs.ctDocType or
                fs::get_dir_entries(new_filepath).size())
            {
                message = str::format(_("A folder '%s' already exists in '%s'.\n<b>Do you want to replace it?</b>"),
                    str::xml_escape(Glib::path_get_basename(new_filepath)), str::xml_escape(Glib::path_get_dirname(new_filepath)));
            }
        }
        else {
            message = str::format(_("A file '%s' already exists in '%s'.\n<b>Do you want to replace it?</b>"),
                str::xml_escape(Glib::path_get_basename(new_filepath)), str::xml_escape(Glib::path_get_dirname(new_filepath)));
        }
        if (message.size()) {
            if (not CtDialogs::question_dialog(message, *_pCtMainWin)) {
                return;
            }
            (void)fs::remove_all(new_filepath);
        }
    }
    Glib::ustring error;
    std::unique_ptr<CtStorageControl> new_storage{
        CtStorageControl::save_as(_pCtMainWin,
                                  new_filepath,
                                  storageSelArgs.ctDocType,
                                  storageSelArgs.password,
                                  error,
                                  export_type,
                                  start_offset,
                                  end_offset)};
    if (not new_storage) {
        CtDialogs::error_dialog(str::xml_escape(error), *_pCtMainWin);
    }
}

void CtActions::export_to_pdf_auto(const std::string& dir, bool overwrite)
{
    spdlog::debug("pdf export to: {}", dir);
    spdlog::debug("overwrite: {}", overwrite);
    _export_print(true, dir, overwrite);
}

void CtActions::export_to_html_auto(const std::string& dir, bool overwrite, bool single_file)
{
    spdlog::debug("html export to: {}", dir);
    spdlog::debug("overwrite: {} single_file: {}", overwrite, single_file);
    _export_options.single_file = single_file;
    _export_to_html(dir, overwrite);
}

void CtActions::export_to_txt_auto(const std::string& dir, bool overwrite, bool single_file)
{
    spdlog::debug("txt export to: {}", dir);
    spdlog::debug("overwrite: {} single_file: {}", overwrite, single_file);
    _export_options.single_file = single_file;
    _export_to_txt(dir, overwrite);
}

void CtActions::_export_print(bool save_to_pdf, const fs::path& auto_path, bool auto_overwrite)
{
    CtExporting export_type;
    std::vector<CtTreeIter> selected_roots;
    if (not auto_path.empty()) {
        export_type = CtExporting::ALL_TREE;
    }
    else {
        if (not _is_there_selected_node_or_error()) return;
        selected_roots = _selected_tree_roots();
        export_type = CtDialogs::selnode_selnodeandsub_alltree_dialog(*_pCtMainWin, true, &_export_options.include_node_name,
                                                                      &_export_options.new_node_page, nullptr, nullptr,
                                                                      _pCtMainWin->selected_tree_node_ids().size() > 1u);
    }
    if (export_type == CtExporting::NONESAVE) return;
    try {
        fs::path pdf_filepath;
        if (export_type == CtExporting::CURRENT_NODE) {
            const std::vector<CtTreeIter> selected_nodes = _pCtMainWin->selected_tree_iters_or_cursor();
            const CtTreeIter name_node = selected_nodes.empty()
                ? _pCtMainWin->curr_tree_iter()
                : selected_nodes.front();
            if (save_to_pdf) {
                pdf_filepath = CtMiscUtil::get_node_hierarchical_name(name_node);
                pdf_filepath = _get_pdf_filepath(pdf_filepath);
                if (pdf_filepath.empty()) return;
            }
            if (selected_nodes.size() > 1u) {
                CtExport2Pdf{_pCtMainWin}.nodes_export_print(pdf_filepath, selected_nodes, false, _export_options);
            }
            else {
                CtExport2Pdf{_pCtMainWin}.node_export_print(pdf_filepath, name_node, _export_options, -1, -1);
            }
        }
        else if (export_type == CtExporting::CURRENT_NODE_AND_SUBNODES) {
            if (save_to_pdf) {
                pdf_filepath = _get_pdf_filepath(_pCtMainWin->get_ct_storage()->get_file_name());
                if (pdf_filepath == "") return;
            }
            if (selected_roots.size() > 1u) {
                CtExport2Pdf{_pCtMainWin}.nodes_export_print(pdf_filepath, selected_roots, true, _export_options);
            }
            else {
                const CtTreeIter root = selected_roots.empty()
                    ? _pCtMainWin->curr_tree_iter()
                    : selected_roots.front();
                CtExport2Pdf{_pCtMainWin}.node_and_subnodes_export_print(pdf_filepath, root, _export_options);
            }
        }
        else if (export_type == CtExporting::ALL_TREE) {
            if (not auto_path.empty()) {
                pdf_filepath = auto_path / (_pCtMainWin->get_ct_storage()->get_file_name().string() + ".pdf");
                if (not auto_overwrite && fs::is_regular_file(pdf_filepath)) {
                    spdlog::info("pdf exists and overwrite is off, export is stopped"); 
                    return;
                }
            }
            else if (save_to_pdf) {
                pdf_filepath = _get_pdf_filepath(_pCtMainWin->get_ct_storage()->get_file_name());
                if (pdf_filepath.empty()) return;
            }
            CtExport2Pdf{_pCtMainWin}.tree_export_print(pdf_filepath, _pCtMainWin->get_tree_store().get_ct_iter_first(), _export_options);
        }
        else if (export_type == CtExporting::SELECTED_TEXT) {
            if (not _is_there_text_selection_or_error()) return;
            Gtk::TextIter iter_start, iter_end;
            _curr_buffer()->get_selection_bounds(iter_start, iter_end);

            if (save_to_pdf) {
                pdf_filepath = CtMiscUtil::get_node_hierarchical_name(_pCtMainWin->curr_tree_iter());
                pdf_filepath = _get_pdf_filepath(pdf_filepath);
                if (pdf_filepath == "") return;
            }
            CtExport2Pdf{_pCtMainWin}.node_export_print(pdf_filepath, _pCtMainWin->curr_tree_iter(), _export_options, iter_start.get_offset(), iter_end.get_offset());
        }
    }
    catch (std::exception& e) {
        spdlog::error(e.what());
        CtDialogs::error_dialog(e.what(), *_pCtMainWin);
    }
}

// Export to HTML
void CtActions::_export_to_html(const fs::path& auto_path, bool auto_overwrite)
{
    CtExporting export_type;
    std::vector<CtTreeIter> selected_roots;
    if (not auto_path.empty()) {
        export_type = CtExporting::ALL_TREE;
    }
    else {
        if (not _is_there_selected_node_or_error()) return;
        selected_roots = _selected_tree_roots();
        export_type = CtDialogs::selnode_selnodeandsub_alltree_dialog(
            *_pCtMainWin, true, &_export_options.include_node_name,
            nullptr, &_export_options.index_in_page, &_export_options.single_file,
            _pCtMainWin->selected_tree_node_ids().size() > 1u);
    }
    if (export_type == CtExporting::NONESAVE) return;

    CtExport2Html export2html{_pCtMainWin};
    fs::path ret_html_path;
    try {
        if (export_type == CtExporting::CURRENT_NODE) {
            const std::vector<CtTreeIter> selected_nodes = _pCtMainWin->selected_tree_iters_or_cursor();
            const CtTreeIter name_node = selected_nodes.empty()
                ? _pCtMainWin->curr_tree_iter()
                : selected_nodes.front();
            std::string folder_name = CtMiscUtil::get_node_hierarchical_name(name_node);
            if (export2html.prepare_html_folder("", folder_name, false, ret_html_path)) {
                if (selected_nodes.size() > 1u and _export_options.single_file) {
                    export2html.nodes_all_export_to_single_html(
                        false, _export_options, selected_nodes, false/*include_subnodes*/);
                }
                else if (selected_nodes.size() > 1u) {
                    for (const CtTreeIter& node : selected_nodes) {
                        export2html.node_export_to_html(node, _export_options, "", -1, -1);
                    }
                }
                else {
                    export2html.node_export_to_html(name_node, _export_options, "", -1, -1);
                }
            }
        }
        else if (export_type == CtExporting::CURRENT_NODE_AND_SUBNODES) {
            const CtTreeIter name_node = selected_roots.empty()
                ? _pCtMainWin->curr_tree_iter()
                : selected_roots.front();
            std::string folder_name = CtMiscUtil::get_node_hierarchical_name(name_node);
            if (export2html.prepare_html_folder("", folder_name, false, ret_html_path)) {
                if (_export_options.single_file) {
                    export2html.nodes_all_export_to_single_html(false, _export_options, selected_roots);
                }
                else {
                    export2html.nodes_all_export_to_multiple_html(false, _export_options, selected_roots);
                }
            }
        }
        else if (export_type == CtExporting::ALL_TREE) {
            fs::path folder_name = _pCtMainWin->get_ct_storage()->get_file_name();
            if (export2html.prepare_html_folder(auto_path, folder_name, auto_overwrite, ret_html_path)) {
                if (_export_options.single_file) {
                    export2html.nodes_all_export_to_single_html(true, _export_options);
                }
                else {
                    export2html.nodes_all_export_to_multiple_html(true, _export_options);
                }
            }
        }
        else if (export_type == CtExporting::SELECTED_TEXT) {
            if (not _is_there_text_selection_or_error()) return;
            Gtk::TextIter iter_start, iter_end;
            _curr_buffer()->get_selection_bounds(iter_start, iter_end);

            std::string folder_name = CtMiscUtil::get_node_hierarchical_name(_pCtMainWin->curr_tree_iter());
            if (export2html.prepare_html_folder("", folder_name, false, ret_html_path)) {
                export2html.node_export_to_html(_pCtMainWin->curr_tree_iter(), _export_options, "", iter_start.get_offset(), iter_end.get_offset());
            }
        }
        if (not ret_html_path.empty() and auto_path.empty()) {
           fs::open_folderpath(ret_html_path, _pCtConfig);
        }
    }
    catch (std::exception& e) {
        spdlog::error(e.what());
        CtDialogs::error_dialog(e.what(), *_pCtMainWin);
    }
}

// Export To Plain Text Multiple (or single) Files
void CtActions::_export_to_txt(const fs::path& auto_path, bool auto_overwrite)
{
    CtExporting export_type;
    std::vector<CtTreeIter> selected_roots;
    if (not auto_path.empty()) {
        _export_options.include_node_name = true;
        export_type = CtExporting::ALL_TREE;
    }
    else {
        if (not _is_there_selected_node_or_error()) return;
        selected_roots = _selected_tree_roots();
        export_type = CtDialogs::selnode_selnodeandsub_alltree_dialog(
            *_pCtMainWin, true, &_export_options.include_node_name, nullptr, nullptr, &_export_options.single_file,
            _pCtMainWin->selected_tree_node_ids().size() > 1u, &_export_options.subfolders,
            &_export_options.exclude_node_id, &_export_options.include_empty_parents);
    }
    if (export_type == CtExporting::NONESAVE) return;

    try {
        if (export_type == CtExporting::CURRENT_NODE) {
            const std::vector<CtTreeIter> selected_nodes = _pCtMainWin->selected_tree_iters_or_cursor();
            const CtTreeIter name_node = selected_nodes.empty()
                ? _pCtMainWin->curr_tree_iter()
                : selected_nodes.front();
            const fs::path proposed_name = CtMiscUtil::get_node_hierarchical_name(name_node);
            if (selected_nodes.size() > 1u and not _export_options.single_file) {
                const fs::path folder_path = _get_txt_folder("", proposed_name, false);
                if (folder_path.empty()) return;
                CtExport2Txt{_pCtMainWin}.nodes_all_export_to_txt(
                    false, folder_path, "", _export_options, selected_nodes, false/*include_subnodes*/);
                return;
            }
            const fs::path txt_filepath = _get_txt_filepath("", proposed_name);
            if (txt_filepath.empty()) return;
            if (selected_nodes.size() > 1u) {
                CtExport2Txt{_pCtMainWin}.nodes_all_export_to_txt(
                    false, "", txt_filepath, _export_options, selected_nodes, false);
            }
            else {
                CtExport2Txt{_pCtMainWin}.node_export_to_txt(name_node, txt_filepath, _export_options, -1, -1);
            }
        }
        else if (export_type == CtExporting::CURRENT_NODE_AND_SUBNODES) {
            if (_export_options.single_file) {
               fs::path txt_filepath = _get_txt_filepath("", _pCtMainWin->get_ct_storage()->get_file_name());
               if (txt_filepath.empty()) return;
               CtExport2Txt{_pCtMainWin}.nodes_all_export_to_txt(false, "", txt_filepath, _export_options,
                                                                  selected_roots);
            }
            else {
                const CtTreeIter name_node = selected_roots.empty()
                    ? _pCtMainWin->curr_tree_iter()
                    : selected_roots.front();
                fs::path folder_path = _get_txt_folder("", CtMiscUtil::get_node_hierarchical_name(name_node), false);
                if (folder_path.empty()) return;
                CtExport2Txt{_pCtMainWin}.nodes_all_export_to_txt(false, folder_path, "", _export_options,
                                                                  selected_roots);
            }
        }
        else if (export_type == CtExporting::ALL_TREE) {
            if (_export_options.single_file) {
                fs::path txt_filepath = _get_txt_filepath(auto_path, _pCtMainWin->get_ct_storage()->get_file_name());
                if (txt_filepath.empty()) return;
                CtExport2Txt{_pCtMainWin}.nodes_all_export_to_txt(true, "", txt_filepath, _export_options);
            }
            else {
                auto folder_path = _get_txt_folder(auto_path, _pCtMainWin->get_ct_storage()->get_file_name(), auto_overwrite);
                if (folder_path.empty()) return;
                CtExport2Txt{_pCtMainWin}.nodes_all_export_to_txt(true, folder_path, "", _export_options);
            }
        }
        else if (export_type == CtExporting::SELECTED_TEXT) {
            if (not _is_there_text_selection_or_error()) return;
            Gtk::TextIter iter_start, iter_end;
            _curr_buffer()->get_selection_bounds(iter_start, iter_end);

            fs::path txt_filepath = CtMiscUtil::get_node_hierarchical_name(_pCtMainWin->curr_tree_iter());
            txt_filepath = _get_txt_filepath("", txt_filepath);
            if (txt_filepath.empty()) return;
            CtExport2Txt{_pCtMainWin}.node_export_to_txt(_pCtMainWin->curr_tree_iter(), txt_filepath, _export_options, iter_start.get_offset(), iter_end.get_offset());
        }
    }
    catch (std::exception& e) {
        spdlog::error(e.what());
        CtDialogs::error_dialog(e.what(), *_pCtMainWin);
    }
}

fs::path CtActions::_get_pdf_filepath(const fs::path& proposed_name)
{
    CtDialogs::CtFileSelectArgs args{};
    args.curr_folder = _pCtConfig->pickDirExport;
    args.curr_file_name = proposed_name.string() + ".pdf";
    args.filter_name = _("PDF File");
    args.filter_pattern = {"*.pdf"};

    fs::path filename = CtDialogs::file_save_as_dialog(_pCtMainWin, args);
    if (not filename.empty())
    {
        if (filename.extension() != ".pdf") filename += ".pdf";
        _pCtConfig->pickDirExport = filename.parent_path().string();
    }
    return filename;
}

// Prepare for the txt file save
fs::path CtActions::_get_txt_filepath(const fs::path& dir_place, const fs::path& proposed_name)
{
    fs::path filename;
    if (dir_place.empty())
    {
        CtDialogs::CtFileSelectArgs args{};
        args.curr_folder = _pCtConfig->pickDirExport;
        args.curr_file_name = proposed_name.string() + ".txt";
        args.filter_name = _("Plain Text Document");
        args.filter_pattern = {"*.txt"};

        filename = CtDialogs::file_save_as_dialog(_pCtMainWin, args);
    }
    else
    {
        filename = dir_place / proposed_name.string();
    }

    if (not filename.empty())
    {
        if (filename.extension() != ".txt") filename += ".txt";
        _pCtConfig->pickDirExport = filename.parent_path().string();

        if (fs::is_regular_file(filename)) fs::remove(filename);
    }
    return filename;
}

fs::path CtActions::_get_txt_folder(fs::path dir_place, fs::path new_folder, bool export_overwrite)
{
    if (dir_place.empty())
    {
        dir_place = CtDialogs::folder_select_dialog(_pCtMainWin, _pCtConfig->pickDirExport);
        if (dir_place.empty())
            return "";
    }
    new_folder = CtMiscUtil::clean_from_chars_not_for_filename(new_folder.string()) + "_TXT";
    new_folder = fs::prepare_export_folder(dir_place, new_folder, export_overwrite);
    fs::path export_dir = dir_place / new_folder;
    g_mkdir_with_parents(export_dir.c_str(), 0777);

    return export_dir;
}

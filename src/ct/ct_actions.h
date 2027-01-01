/*
 * ct_actions.h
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

#pragma once

#include "ct_main_win.h"
#include "ct_dialogs.h"
#include "ct_codebox.h"
#include "ct_image.h"
#include "ct_table.h"
#include "ct_types.h"
#include "ct_filesystem.h"
#include <functional>
#include <optional>

class CtMainWin;
class CtCommand;
class CtImporterInterface;
struct CtImportedNode;
struct TocEntry;
class CtActions
{
public:
    CtActions(CtMainWin* pCtMainWin)
     : _pCtMainWin{pCtMainWin}
     , _pCtConfig{pCtMainWin->get_ct_config()}
    {
        _s_options.pMultipleWordsSearchType = &_pCtConfig->multipleWordsSearchType;
        _find_init();
        _validate_enable_spell_check();
    }
    ~CtActions() { _embfiles_timeout_connection.disconnect(); }

public:
    CtCodebox*      curr_codebox_anchor{nullptr};
    CtTableCommon*  curr_table_anchor{nullptr};
    CtImageAnchor*  curr_anchor_anchor{nullptr};
    CtImageLatex*   curr_latex_anchor{nullptr};
    CtImagePng*     curr_image_anchor{nullptr};
    CtImageEmbFile* curr_file_anchor{nullptr};

private:
    void _validate_enable_spell_check();
    CtLinkEntry _link_entry;

private:
    // An embedded file that another program has open. The object of the page changes with each undo,
    // and the file can be moved to another page: it is found again by its name, its content and its creation
    struct CtEmbFileOpened {
        fs::path         document;
        fs::path         tmp_filepath;
        fs::FileState    state;
        gint64           node_id;
        std::string      file_name;
        gint64           ts_creation;
        std::string      last_content;
        std::set<size_t> past_contents; // undo can bring back an older one
        bool             is_user_told{false};
    };
    std::vector<CtEmbFileOpened> _embfiles_open;
    size_t _embfiles_opened{0u}; // how many, for the names of the files
    sigc::connection _embfiles_timeout_connection;
    bool _embfile_is_here(const CtEmbFileOpened& opened) const;
    int _embfile_rank(const CtEmbFileOpened& opened, CtImageEmbFile* pFile, bool isInItsPage) const;
    CtImageEmbFile* _embfile_find(const CtEmbFileOpened& opened, const CtTreeIter& treeIter, bool isInItsPage, int& rBest) const;
    bool _embfile_follow(CtEmbFileOpened& opened); // false when it is in no page any more
    static Glib::ustring _embfile_without_place(const CtEmbFileOpened& opened);
    void _embfiles_wait();
    bool _embfiles_check(bool isQuiet, bool isLast = false); // true when a page has taken a change
    void _embfiles_delete_locked();

private:
    CtMainWin* const _pCtMainWin;
    CtConfig* const _pCtConfig;
    bool _in_action{false};

private:
    CtExportOptions _export_options;

private:
    CtSearchOptions _s_options;
    CtSearchState _s_state;

public:
    CtMainWin*   getCtMainWin() { return _pCtMainWin; }
    bool         get_were_embfiles_opened();
    // Before the file is saved under another name
    void         embfiles_saved_as(const fs::path& from, const fs::path& to);
    // Before the document is closed. False when the user wants to go back
    bool         embfiles_take_changes_or_ask();
    void         embfiles_take_changes_before_lock();
    // What is left of a protected area in the list of matches and in the files for other programs
    void         area_was_locked();
    void         find_forget_locked();

private:
    Glib::RefPtr<Gtk::TextBuffer> _curr_buffer() { return _pCtMainWin->get_text_view().get_buffer(); }
    bool          _node_sel_and_rich_text();

public: // todo: fix naming
    bool          _is_there_selected_node_or_error();
    bool          _is_tree_not_empty_or_error();
    bool          _is_curr_node_not_read_only_or_error();
    bool          _is_curr_node_not_syntax_highlighting_or_error(bool plain_text_ok = false);
    void          _show_unreadable(const Glib::ustring& nodeName);
    bool          _is_step_allowed_or_error();
    // Asks before a copy of protected nodes goes to a place without encryption
    bool          _node_copy_protected_check(const CtTreeIter& sourceIter, const CtTreeIter& fatherIter, bool withSubnodes, CtMainWin* pSourceWin = nullptr);
    bool          _is_there_text_selection_or_error();
    bool          _is_there_anch_widg_selection_or_error(const char anch_widg_id);

public:
    void object_set_selection(CtAnchoredWidget* widget);

private:
    // helpers for file actions
    void _file_save(bool need_vacuum);

public:
    // file actions
    void file_new();
    void file_open();
    void folder_open();
    void file_save();
    void file_vacuum();
    void file_save_as();
    void quit_or_hide_window();
    void quit_window();
    void dialog_preferences();
    void preferences_import();
    void preferences_export();
    void command_selnode() { command_selnode_str(Glib::ustring{}); }
    void command_selnode_str(const Glib::ustring& entryStr);
    void command_palette();

private:
    // helpers for tree actions
    Gtk::TreeModel::iterator _node_add(const CtDuplicateShared duplicate_shared,
                   const bool add_as_child,
                   const CtTreeIter* pCtTreeIterFrom = nullptr,
                   CtMainWin* pWinToCopyFrom = nullptr,
                   const Glib::ustring* pNewName = nullptr,
                   bool select_new = true);
    Gtk::TreeModel::iterator _node_add_with_data(Gtk::TreeModel::iterator curr_iter,
                                      CtNodeData& nodeData,
                                      const bool add_as_child,
                                      bool select_new = true);

public:
    Gtk::TreeModel::iterator node_child_exist_or_create(Gtk::TreeModel::iterator parentIter,
                                             const std::string& nodeName,
                                             const bool focusIfExisting = true);
    bool _node_move_protected_check(Gtk::TreeModel::iterator iter_to_move, Gtk::TreeModel::iterator father_iter);
    void node_move_after(Gtk::TreeModel::iterator iter_to_move,
                         Gtk::TreeModel::iterator father_iter,
                         Gtk::TreeModel::iterator brother_iter = Gtk::TreeModel::iterator{},
                         bool set_first = false,
                         bool keep_focus = false);

private:
    bool _need_node_swap(Gtk::TreeModel::iterator& leftIter,
                         Gtk::TreeModel::iterator& rightIter,
                         bool ascendings);
    bool _tree_sort_level_and_sublevels(const Gtk::TreeNodeChildren& children,
                                        bool ascending);
    void _node_date(const bool from_sel_not_root, const int days_offset = 0);

public:
    // tree actions
    void node_add() {
        _node_add(CtDuplicateShared::None, false/*add_as_child*/);
    }
    gint64 node_duplicate_cli(gint64 source_node_id, const Glib::ustring* pNewName);
    void node_duplicate() {
        if (not _is_there_selected_node_or_error()) return;
        CtTreeIter treeIter = _pCtMainWin->curr_tree_iter();
        _node_add(CtDuplicateShared::Duplicate, false/*add_as_child*/, &treeIter, _pCtMainWin);
    }
    void node_make_shared() {
        if (not _is_there_selected_node_or_error()) return;
        CtTreeIter treeIter = _pCtMainWin->curr_tree_iter();
        _node_add(CtDuplicateShared::Shared, false/*add_as_child*/, &treeIter, _pCtMainWin);
    }
    void node_child_add() {
        if (not _is_there_selected_node_or_error()) return;
        _node_add(CtDuplicateShared::None, true/*add_as_child*/);
    }
    void node_subnodes_duplicate();
    void node_subnodes_copy();
    void node_subnodes_paste();
    void node_subnodes_paste2(CtTreeIter& other_ct_tree_iter,
                              CtMainWin* pWinToCopyFrom);
    void node_edit();
    void node_inherit_syntax();
    void node_delete();
    std::unique_ptr<CtCommand> node_delete_build_command(CtTreeIter topCtIter);
    void node_toggle_read_only();
    bool _protected_areas_allow_doc_type(const CtDocType targetDocType);
    // Locked areas are not in an export: all of them, or only this node. False when the user does not want to go on without them
    bool _protected_areas_warn_before_export(const std::optional<gint64> onlyNodeId = std::nullopt);
    bool _protected_areas_ask_before_export(const CtExporting export_type, const bool is_ct_file = false);
    void node_protect();
    void node_unprotect();
    void node_change_password();
    void tree_lock_protected_areas();
    void node_date_from_root() { _node_date(false/*from_sel_not_root*/); }
    void node_date_from_sel() { _node_date(true/*from_sel_not_root*/); }
    void node_date_tomorrow_from_root() { _node_date(false/*from_sel_not_root*/, 1/*days_offset*/); }
    void node_date_tomorrow_from_sel() { _node_date(true/*from_sel_not_root*/, 1/*days_offset*/); }
    void node_up();
    void node_down();
    void node_right();
    void node_left();
    void node_change_father();
    void move_to_parent(const Glib::ustring& targetNodeName);
    bool node_move(Gtk::TreeModel::Path src_path,
                   Gtk::TreeModel::Path dest_path,
                   bool only_test_dest);
    void tree_sort_ascending();
    void tree_sort_descending();
    void tree_info();
    void doc_path_to_clipboard();
    void tree_clear_property_exclude_from_search();
    void node_link_to_clipboard();
    void node_siblings_sort_ascending();
    void node_siblings_sort_descending();
    void node_go_back();    // was as go_back
    void node_go_forward(); // was as go_forward

    void bookmark_curr_node();
    void bookmark_curr_node_remove();
    void bookmarks_handle();

private:
    // helpers for find actions
    void _find_init();
    CtMatchType _parse_given_node_content(CtTreeIter node_iter,
                                          Glib::RefPtr<Glib::Regex> re_pattern,
                                          bool forward,
                                          bool first_fromsel,
                                          bool all_matches,
                                          CtMatchType thisNodeLastMatchType);
    bool _parse_node_content_iter(const CtTreeIter& tree_iter,
                                  Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                  Glib::RefPtr<Glib::Regex> re_pattern,
                                  bool forward,
                                  bool first_fromsel,
                                  bool all_matches,
                                  bool first_node);
    bool _parse_node_name_n_tags_iter(CtTreeIter& tree_iter,
                                      Glib::RefPtr<Glib::Regex> re_pattern,
                                      const bool all_matches);
    bool _parse_node_drawing_canvases_iter(CtTreeIter& tree_iter,
                                           Glib::RefPtr<Glib::Regex> re_pattern,
                                           const bool all_matches);
    bool _parse_node_image_ocr_text_iter(CtTreeIter& tree_iter,
                                          Glib::RefPtr<Glib::Regex> re_pattern,
                                          const bool all_matches);
    Gtk::TextIter _get_inner_start_iter(Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                                        const bool forward,
                                        const bool all_matches);
    bool _is_node_within_time_filter(const CtTreeIter& node_iter);
    Glib::RefPtr<Glib::Regex> _create_re_pattern(Glib::ustring pattern);
    bool _find_pattern(CtTreeIter tree_iter,
                       Glib::RefPtr<Gtk::TextBuffer> text_buffer,
                       Glib::RefPtr<Glib::Regex> re_pattern,
                       Gtk::TextIter start_iter,
                       bool forward,
                       bool all_matches);
    bool _check_pattern_in_object(Glib::RefPtr<Glib::Regex> re_pattern,
                                  CtAnchoredWidget* pAnchWidg,
                                  CtAnchMatchList& anchMatchList);
    void _rich_cell_replace_begin(const CtTreeIter& tree_iter, CtTableRich* pTable, const size_t rowIdx, const size_t colIdx);
    void _rich_cell_replace_end(const CtTreeIter& tree_iter);
    void _check_pattern_in_cell_links(Glib::RefPtr<Glib::Regex> re_pattern,
                                      CtTableRich* pTable,
                                      const size_t rowIdx,
                                      const size_t colIdx,
                                      CtAnchMatchList& anchMatchList);
    bool _check_pattern_in_object_between(CtTreeIter tree_iter,
                                          Glib::RefPtr<Glib::Regex> pattern,
                                          int start_offset,
                                          int end_offset,
                                          const bool forward,
                                          const bool all_matches,
                                          CtAnchMatchList& anchMatchList);
    int  _get_num_objs_before_offset(Glib::RefPtr<Gtk::TextBuffer> text_buffer, int max_offset);
    void _update_all_matches_progress();
public:
    void find_matches_store_reset();
    static void find_match_in_obj_focus(const int obj_offset,
                                        Glib::RefPtr<Gtk::TextBuffer> pTextBuffer,
                                        CtMainWin* pCtMainWin,
                                        const CtTreeIter& tree_iter,
                                        const CtAnchWidgType anch_type,
                                        const size_t anch_cell_idx,
                                        const int anch_offs_start,
                                        const int anch_offs_end,
                                        const int anch_cell_img_offs = -1);

public:
    // find actions
    void find_in_selected_node();
    void find_in_multiple_nodes();
    void find_in_multiple_nodes_act() { _s_options.node_content = true; find_in_multiple_nodes(); }
    void find_a_node() { _s_options.node_content = false; _s_options.node_name_n_tags = true; find_in_multiple_nodes(); }
    void find_again() { find_again_iter(false/*fromIterativeDialog*/); }
    void find_back() { find_back_iter(false/*fromIterativeDialog*/); }
    void replace_in_selected_node();
    void replace_in_multiple_nodes();
    void replace_again();
    void find_allmatchesdialog_restore();

public:
    // helpers for find actions
    void find_again_iter(const bool fromIterativeDialog);
    void find_back_iter(const bool fromIterativeDialog);
    void find_in_selected_node_ok_clicked();
    void find_in_multiple_nodes_ok_clicked();
    void find_replace_in_selected_node();
    void find_replace_in_multiple_nodes();

private:
    // helper for view actions
    void _menubar_in_titlebar_set(const bool setOn);

public:
    // view actions
    void toggle_show_hide_tree();
    void toggle_show_hide_vte();
    void toggle_show_hide_menubar();
    void toggle_show_hide_toolbars();
    void toggle_show_hide_statusbar();
    void toggle_show_hide_tree_lines();
    void toggle_show_hide_node_name_header();
    void toggle_show_hide_timeline_panel();
    void toggle_agent_access();
    void toggle_focus_tree_text();
    void toggle_focus_vte_text();
    void nodes_expand_all();
    void nodes_collapse_all();
    void toolbar_icons_size_increase();
    void toolbar_icons_size_decrease();
    void more_nodes_on_node_name_header();
    void less_nodes_on_node_name_header();
    void toggle_fullscreen();

#if GTKMM_MAJOR_VERSION < 4
    void toggle_always_on_top();
#endif /* GTKMM_MAJOR_VERSION < 4 */

    void disable_menubar_in_titlebar() { _menubar_in_titlebar_set(false); }
    void enable_menubar_in_titlebar() { _menubar_in_titlebar_set(true); }

public:
    // helper for format actions
    int get_word_count_for_statusbar();
    void apply_tag(const Glib::ustring& tag_property,
                   Glib::ustring property_value = "",
                   std::optional<Gtk::TextIter> iter_sel_start = std::nullopt,
                   std::optional<Gtk::TextIter> iter_sel_end = std::nullopt,
                   Glib::RefPtr<Gtk::TextBuffer> text_buffer = Glib::RefPtr<Gtk::TextBuffer>{});

private:
    struct text_view_n_buffer_codebox_proof {
        CtTextView*  text_view;
        std::string  syntax_highl;
        CtCodebox*   codebox;
        CtTableHeavy*     table;
    };
    text_view_n_buffer_codebox_proof _get_text_view_n_buffer_codebox_proof();
    CtCodebox* _codebox_in_use();
    CtTableCommon* _table_in_use();
    void _save_tags_at_cursor_as_latest(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer,
                                        int cursorOffset);
    bool _links_entries_pre_dialog(const Glib::ustring& curr_link,
                                   CtLinkEntry& link_entry);

public:
    // format actions
    void save_tags_at_cursor_as_latest();
    void apply_tags_latest();
    void remove_text_formatting() { _remove_text_formatting(false/*dismiss_link*/); }
    void apply_tag_foreground();
    void apply_tag_background();
    void apply_tag_bold();
    void apply_tag_italic();
    void apply_tag_underline();
    void apply_tag_strikethrough();
    void apply_tag_indent();
    void reduce_tag_indent();
    void headers_toc_expand();
    void headers_toc_collapse();
    void apply_tag_h1() { _apply_tag_hN(CtConst::TAG_PROP_VAL_H1); }
    void apply_tag_h2() { _apply_tag_hN(CtConst::TAG_PROP_VAL_H2); }
    void apply_tag_h3() { _apply_tag_hN(CtConst::TAG_PROP_VAL_H3); }
    void apply_tag_h4() { _apply_tag_hN(CtConst::TAG_PROP_VAL_H4); }
    void apply_tag_h5() { _apply_tag_hN(CtConst::TAG_PROP_VAL_H5); }
    void apply_tag_h6() { _apply_tag_hN(CtConst::TAG_PROP_VAL_H6); }
    void apply_tag_small();
    void apply_tag_superscript();
    void apply_tag_subscript();
    void apply_tag_monospace();
    void list_bulleted_handler();
    void list_numbered_handler();
    void list_todo_handler();
    void apply_tag_justify_left();
    void apply_tag_justify_center();
    void apply_tag_justify_right();
    void apply_tag_justify_fill();

private:
    // helper for edit actions
    void _image_edit_dialog(Glib::RefPtr<Gdk::Pixbuf> rPixbuf,
                            Gtk::TextIter insertIter,
                            Gtk::TextIter* pIterBound,
                            CtRichCell* pRichCell = nullptr,
                            Glib::RefPtr<Gdk::Pixbuf> rOrigPixbuf = Glib::RefPtr<Gdk::Pixbuf>{});
    void _latex_edit_dialog(const Glib::ustring& latex_text,
                            Gtk::TextIter insertIter,
                            Gtk::TextIter* pIterBound,
                            CtRichCell* pRichCell = nullptr);
    void _text_selection_change_case(gchar change_type);
    int  _find_previous_indent_margin(Glib::RefPtr<Gtk::TextBuffer> text_buffer = Glib::RefPtr<Gtk::TextBuffer>{});
    void _apply_tag_hN(const char* tagPropScaleVal);
    void _remove_text_formatting(const bool dismiss_link);
    // A CodeBox or a cell of a table that is not rich has the focus: shows that its text
    // cannot be formatted and returns true.
    bool _is_plain_widget_in_use_error();
    // RT-4: routes a format operation into the active rich table cell.
    // Returns true (and handles everything) when a CtRichCell has focus, and also when the
    // focused widget has no text formatting (see _is_plain_widget_in_use_error).
    bool _apply_format_to_active_rich_cell(const Glib::ustring& tagProperty, const Glib::ustring& value = "", const std::string& description = "Format text");
    bool _apply_paragraph_format_to_rich_cell(const Glib::ustring& tagProperty, const Glib::ustring& value, const std::string& description = "Format text");

public:
    void image_insert_png(Gtk::TextIter iter_insert,
                          Glib::RefPtr<Gdk::Pixbuf> pixbuf,
                          const Glib::ustring& link,
                          const Glib::ustring& image_justification,
                          const int display_width = 0,   // 0: the size of the pixbuf
                          const int display_height = 0);
    void image_insert_anchor(Gtk::TextIter iter_insert,
                             const Glib::ustring& name,
                             const CtAnchorExpCollState expCollState,
                             const Glib::ustring& image_justification,
                             gint64 origTsCreation = -1);
    void image_insert_latex(Gtk::TextIter iter_insert,
                            const Glib::ustring& latex_text,
                            const Glib::ustring& image_justification,
                            gint64 origTsCreation = -1);

private:
    void _insert_toc_at_pos(Glib::RefPtr<Gtk::TextBuffer> text_buffer, const std::list<TocEntry>& entries);

public:
    // edit actions
    void requested_step_back();
    void requested_step_ahead();
    void image_insert();
    void latex_insert();
    void table_insert();
    void codebox_insert();
    void embfile_insert();
    void embfile_insert_path(const std::string& filepath);
    void apply_tag_link();
    void anchor_handle();
    void toc_insert();
    void timestamp_insert();
    void special_char_insert();
    void emoji_insert();
    void horizontal_rule_insert();
    void horiz_line_insert();
    void text_selection_lower_case();
    void text_selection_upper_case();
    void text_selection_toggle_case();
    void toggle_ena_dis_spellcheck();
    void toggle_ena_dis_vim_mode();
    void cut_rich_text();
    void copy_rich_text();
    void paste_rich_text();
    void cut_as_plain_text();
    void copy_as_plain_text();
    void paste_as_plain_text();
    void text_row_cut();
    void text_row_copy();
    void text_row_delete();
    void text_row_selection_duplicate();
    void text_row_up();
    void text_row_down();
    void strip_trailing_spaces();
    void replace_tabs_with_spaces();

private:
    // helper for others actions
    void _anchor_edit_dialog(CtImageAnchor* anchor,
                             Gtk::TextIter insert_iter,
                             Gtk::TextIter* iter_bound,
                             CtRichCell* pRichCell = nullptr);
    CtRichCell* _use_rich_cell_of_object(CtAnchoredWidget* pObject);
    void _change_in_rich_cell(const char* description, const std::function<void()>& f_change);
    void _object_cut_or_copy(CtAnchoredWidget* pObject, const bool isCut);
    void _object_delete(CtAnchoredWidget* pObject, const char* description);
    Gtk::TextIter _leave_object(CtAnchoredWidget* pObject);
    void _leave_and_erase_object(CtAnchoredWidget* pObject);
    void _image_link_set(const Glib::ustring& link, const char* description);
    bool _on_embfiles_sentinel_timeout();
    void _change_object(const char* description, CtAnchoredWidget* pObject, const std::function<void()>& change);
    void _exec_code(const bool is_all);
    void _link_right_click_pre_action();
    CtTextView& _link_text_view();

public:
    // others actions
    void link_cut();
    void link_copy();
    void link_dismiss();
    void link_delete();
    void anchor_cut();
    void anchor_copy();
    void anchor_delete();
    void anchor_edit();
    void anchor_link_to_clipboard();
    void embfile_cut();
    void embfile_copy();
    void embfile_delete();
    void embfile_save();
    void embfile_open();
    void embfile_rename();
    void latex_save();
    void latex_edit();
    void latex_cut();
    void latex_copy();
    void latex_delete();
    void image_save();
    void image_edit();
    void image_cut();
    void image_copy();
    void image_delete();
    void image_link_edit();
    void image_link_dismiss();
#ifdef HAVE_NCNN
    void image_ocr();
    void ocr_all_images();
    void reocr_all_images();
#endif
    void toggle_show_hide_main_window();

    void link_clicked(const Glib::ustring& tag_property_value, bool from_wheel);
    void current_node_scroll_to_anchor(Glib::ustring anchor_name);

    void codebox_cut();
    void codebox_copy();
    void codebox_copy_content();
    void codebox_delete();
    void codebox_delete_keeping_text();
    void codebox_change_properties();
    void exec_code_all() { _exec_code(true/*is_all*/); }
    void exec_code_line_or_selection() { _exec_code(false/*is_all*/); }
    void codebox_load_from_file();
    void codebox_save_to_file();
    void codebox_increase_width();
    void codebox_decrease_width();
    void codebox_increase_height();
    void codebox_decrease_height();

    void table_cut();
    void table_copy();
    void table_delete();
    void table_column_add();
    void table_column_cut();
    void table_column_copy();
    void table_column_paste();
    void table_column_delete();
    void table_column_left();
    void table_column_right();
    void table_column_increase_width();
    void table_column_decrease_width();
    void table_row_add();
    void table_row_cut();
    void table_row_copy();
    void table_row_paste();
    void table_row_delete();
    void table_row_up();
    void table_row_down();
    void table_rows_sort_descending();
    void table_rows_sort_ascending();
    void table_cell_align_left();
    void table_cell_align_center();
    void table_cell_align_right();
    void table_edit_properties();
    void table_export();

private:
    void _table_cell_set_halign(const std::string& halign);
    // helper for import actions
    void _import_from_file(CtImporterInterface* importer, const bool dummy_root = false);
    void _import_from_dir(CtImporterInterface* importer, const std::string& custom_dir);
    // Tells the user when the document cannot be imported
    void _add_nodes_of_document(const std::string& path, const Gtk::TreeModel::iterator& parent_iter, const bool is_folder);
public: // for the tests
    void _import_path(CtImporterInterface* importer, const std::string& path, const bool is_folder, const bool dummy_root);
    // False when the user chose no place for them
    bool _create_imported_nodes(CtImportedNode* imported_nodes, const bool dummy_root = false);

public:
    // import actions
    void import_node_from_html_file();
    void import_node_from_html_directory();
    void import_node_from_plaintext_file();
    void import_nodes_from_plaintext_directory();
    void import_nodes_from_ct_file();
    void import_nodes_from_ct_folder();
    void import_nodes_from_zim_directory();
    void import_node_from_md_file();
    void import_nodes_from_md_directory();
    void import_nodes_from_gnote_directory();
    void import_nodes_from_tomboy_directory();
    void import_nodes_from_keepnote_directory();
    void import_nodes_from_mempad_file();
    void import_nodes_from_indented_list_file();
    void import_nodes_from_treepad_file();
    void import_nodes_from_leo_file();
    void import_nodes_from_rednotebook_html();
    void import_nodes_from_notecase_html();

private:
    // helper for export actions
    void _export_print(bool save_to_pdf, const fs::path& auto_path, bool auto_overwrite);
    void _export_to_html(const fs::path& auto_path, bool auto_overwrite);
    void _export_to_txt(const fs::path& auto_path, bool auto_overwrite);

    fs::path _get_pdf_filepath(const fs::path& proposed_name);
    fs::path _get_txt_filepath(const fs::path& dir_place, const fs::path& proposed_name);
    fs::path _get_txt_folder(fs::path dir_place, fs::path new_folder, bool export_overwrite);

public:
    // export actions
    void export_print_page_setup();
    void export_print();
    void export_to_pdf();
    void export_to_html();
    void export_to_txt();
    void export_to_ct();

    void export_to_pdf_auto(const std::string& dir, bool overwrite);
    void export_to_html_auto(const std::string& dir, bool overwrite, bool single_file);
    void export_to_txt_auto(const std::string& dir, bool overwrite, bool single_file);

private:
    // helpers for help actions
    std::string _get_latest_version_from_server();

public:
    // help actions
    void check_for_newer_version();
    void online_help();
    void online_home();
    void online_code();
    void online_issues();
    void online_donate();
    void folder_cfg_open();
    void dialog_about();

public:
    // drawing actions
    void new_drawing_canvas();
    void toggle_drawing_mode();

public:
    void terminal_copy();
    void terminal_paste();
    void terminal_reset();
};

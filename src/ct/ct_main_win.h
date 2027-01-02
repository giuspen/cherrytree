/*
 * ct_main_win.h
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

#pragma once

#include <sigc++/sigc++.h>
#include <unordered_map>
#include <unordered_set>
#include <optional>

#include <glibmm/i18n.h>
#include <memory>
#include <gtkmm.h>
#include <sigc++/sigc++.h>
#include <sigc++/signal.h>
#include <sigc++/functors/slot.h>
#include <gtksourceview/gtksource.h>
#include "ct_treestore.h"
#include "ct_misc_utils.h"
#include "ct_menu.h"
#include "ct_widgets.h"
#include "ct_config.h"
#include "ct_table.h"
#include "ct_image.h"
#include "ct_export2pdf.h"
#include "ct_state_machine.h"

struct CtStatusBar
{
    Gtk::Statusbar   statusBar;
    Gtk::Label       cursorPos;
    guint            statusId;
    Gtk::ProgressBar progressBar;
    Gtk::Button      stopButton;
    Gtk::Frame       frame;
    Gtk::Box         hbox{Gtk::ORIENTATION_HORIZONTAL};

    void set_progress_stop(bool stop) { _progress_stop = stop; }
    bool is_progress_stop()           { return _progress_stop; }
    void push(const Glib::ustring& text) { statusBar.push(text, statusId); }
    void pop() { statusBar.pop(statusId); }
    void update_status(const Glib::ustring& text) { pop(); push(text); }
    void new_cursor_pos(const int r, const int c);

private:
    bool _progress_stop{false};
    int _r{-1};
    int _c{-1};
};

struct CtWinHeader
{
    Gtk::Box         headerBox{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::ButtonBox   buttonBox{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Label       nameLabel;
    Gtk::Image       nodeIcon;
    Gtk::Image       lockIcon;
    Gtk::Image       bookmarkIcon;
    Gtk::Image       ghostIcon;
    Gtk::EventBox    eventBox;
    std::unordered_map<Gtk::Button*, gint64> button_to_node_id;
};

class CtConfig;
class CtActions;
class CtTmp;
class CtMenu;
class CtPrint;
class CtStorageControl;

class CtMainWin;

struct CtSelectedHierarchy
{
    std::vector<CtTreeIter> roots;
    std::unordered_map<gint64, std::vector<CtTreeIter>> children_by_parent_id;

    static CtSelectedHierarchy build(const std::vector<CtTreeIter>& nodes);
    const std::vector<CtTreeIter>& children_of(gint64 parent_id) const;
};

class CtMainWin : public Gtk::ApplicationWindow
{
public:
    CtMainWin(
        bool                     no_gui,
        CtConfig*                pCtConfig,
        CtTmp*                   pCtTmp,
        Gtk::IconTheme*          pGtkIconTheme,
        Glib::RefPtr<Gtk::TextTagTable> rGtkTextTagTable,
        Glib::RefPtr<Gtk::CssProvider> rGtkCssProvider,
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        CtStatusIcon*            pCtStatusIcon,
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
        GtkSourceLanguageManager* pGtkSourceLanguageManager
    );
    virtual ~CtMainWin();

    void config_apply();
    void config_update_data_from_curr_status();
    void text_view_apply_cursor_position(CtTreeIter& treeIter, const int cursor_pos, const int v_adj_val);

    void update_theme();

    bool file_open(const fs::path& filepath,
                   const std::string& node_to_focus,
                   const std::string& anchor_to_focus,
                   const Glib::ustring password = "",
                   const bool is_reload = false);
    bool file_save_ask_user();
    bool file_save(const bool need_vacuum);
    void file_save_as(const std::string& new_filepath, const CtDocType doc_type, const Glib::ustring& password);
    void file_autosave_restart();
    void mod_time_sentinel_restart();
    bool file_insert_plain_text(const fs::path& filepath);

    void reset();
    void update_window_save_needed(const CtSaveNeededUpdType update_type = CtSaveNeededUpdType::None,
                                   const bool new_machine_state = false,
                                   const CtTreeIter* give_tree_iter = nullptr);
    void load_buffer_from_state(std::shared_ptr<CtNodeState> state, CtTreeIter tree_iter, bool update_view = true);
    void re_load_current_buffer(const bool new_machine_state = false);
    void switch_buffer_text_source(Glib::RefPtr<Gtk::TextBuffer> text_buffer, CtTreeIter tree_iter, const std::string& new_syntax, const std::string& old_syntax);
    void update_window_save_not_needed();
    void try_clear_save_needed_if_clean(CtTreeIter treeIter);
    bool get_file_save_needed();

    void update_selected_node_statusbar_info();
    void refresh_multi_node_editor();
    void begin_multi_node_tree_update();
    void end_multi_node_tree_update();
    void activate_editor_for_widget(CtAnchoredWidget* pWidget);
    void set_show_line_numbers(bool show);
    void set_scroll_beyond_last_line(bool enabled);

    void tree_node_paste_from_other_window(CtMainWin* pWinToCopyFrom,
                                           const std::vector<gint64>& nodeIdsToCopyFrom);

    Glib::RefPtr<Gtk::TextBuffer>     curr_buffer() { return get_text_view().get_buffer(); }
    // The node displayed by the focused editor section.
    CtTreeIter                        curr_tree_iter() { return _activeTreeIter ? _activeTreeIter : tree_cursor_iter(); }
    // The tree cursor node targeted by structural tree actions.
    CtTreeIter                        tree_cursor_iter();
    // Selected data holders in tree order, with shared nodes returned once.
    std::vector<CtTreeIter>           selected_tree_iters(bool unique_data_holders = true);
    std::vector<CtTreeIter>           selected_tree_iters_or_cursor(bool unique_data_holders = true);
    std::vector<CtTreeIter>           selected_tree_root_iters();
    std::vector<CtTreeIter>           selected_tree_root_iters_or_cursor();
    std::vector<gint64>               selected_tree_node_ids();
    void                              restore_tree_selection(const std::vector<gint64>& node_ids, gint64 cursor_id);
    CtTreeStore&                      get_tree_store()  { return *_uCtTreestore; }
    CtTreeView&                       get_tree_view()   { return *_uCtTreeview; }
    CtTextView&                       get_text_view()   { return *_pActiveTextview; }
    CtStatusBar&                      get_status_bar()  { return _ctStatusBar; }
    CtMenu&                           get_ct_menu()     { return *_uCtMenu; }
    CtPrint&                          get_ct_print()    { return *_uCtPrint; }
    CtConfig*                         get_ct_config()   { return _pCtConfig; }
    CtStorageControl*                 get_ct_storage()  { return _uCtStorage.get(); }
    CtActions*                        get_ct_actions()  { return _uCtActions.get(); }
    CtTmp*                            get_ct_tmp()      { return _pCtTmp; }
    Gtk::IconTheme*                   get_icon_theme()  { return _pGtkIconTheme; }
    CtStateMachine&                   get_state_machine() { return _ctStateMachine; }
    Glib::RefPtr<Gtk::TextTagTable>&  get_text_tag_table() { return _rGtkTextTagTable; }
    Glib::RefPtr<Gtk::CssProvider>&   get_css_provider()   { return _rGtkCssProvider; }
    GtkSourceLanguageManager*         get_language_manager() { return _pGtkSourceLanguageManager; }

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    Gtk::StatusIcon*                  get_status_icon() { return _pCtStatusIcon->get(); }
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

    Gtk::ScrolledWindow&              getScrolledwindowText() { return _scrolledwindowText; }

    bool&         user_active()      { return _userActive; } // use as a function, because it's easier to put breakpoint
    bool&         force_exit()       { return _forceExit; }
    bool          no_gui()           { return _no_gui; }
    int&          cursor_key_press() { return _cursorKeyPress; }
    int&          hovering_link_iter_offset() { return _hovering_link_iter_offset; }
    void          tree_clear_expanded_nodes() { _treeExpandedNodeIds.clear(); }

public:
    const char*               get_code_icon_name(std::string code_type);
    Gtk::Image*               new_managed_image_from_stock(const std::string& stockImage, Gtk::BuiltinIconSize size);
    void                      apply_syntax_highlighting(Glib::RefPtr<Gtk::TextBuffer> text_buffer, const std::string& syntax, const bool forceReApply);
    void                      reapply_syntax_highlighting(const char target/*'r':RichText, 'p':PlainTextNCode, 't':Table*/);
    void                      resetup_for_syntax(const char target/*'r':RichText, 'p':PlainTextNCode*/);
    void                      codeboxes_reload_toolbar();
    Glib::RefPtr<Gtk::TextBuffer> get_new_text_buffer(const Glib::ustring& textContent="");
    std::string               get_text_tag_name_exist_or_create(const std::string& propertyName, const std::string& propertyValue);
    void                      apply_scalable_properties(Glib::RefPtr<Gtk::TextTag> rTextTag, CtScalableTag* pCtScalableTag);
    Glib::ustring             sourceview_hovering_link_get_tooltip(const Glib::ustring& link);
    bool                      apply_tag_try_automatic_bounds(Glib::RefPtr<Gtk::TextBuffer> text_buffer, Gtk::TextIter iter_start);
    void                      apply_tag_try_automatic_bounds_paragraph(Glib::RefPtr<Gtk::TextBuffer> text_buffer, Gtk::TextIter iter_start);

private:
    Gtk::Box&      _init_status_bar();
    Gtk::EventBox& _init_window_header();
    void           _resolve_bookmarks_submenus();

public:
    void window_title_update(std::optional<bool> saveNeeded = std::nullopt);

    void window_header_update();
    void window_header_update_lock_icon(const bool show);
    void window_header_update_ghost_icon(const bool show);
    void window_header_update_bookmark_icon(const bool show);

    void menu_update_bookmark_menu_item(bool is_bookmarked);
    void menu_update_doc_path_menu_item();
    void menu_set_bookmark_menu_items();
    void menu_top_optional_bookmarks_enforce();

    void maybe_show_start_dialog();

    void menu_set_items_recent_documents();
    void menu_set_visible_exit_app(bool visible);
    void menu_rebuild_toolbars(bool new_toolbar);
#if GTKMM_MAJOR_VERSION >= 4
    void init_app_actions_gtk4();
#endif /* GTKMM_MAJOR_VERSION >= 4 */

    void config_switch_tree_side();

    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    void show_hide_toolbars(bool visible)   { for (auto pToolbar : _pToolbars) pToolbar->property_visible() = visible; }
    void show_hide_menubar(bool visible)    {
        if (visible) _pScrolledWindowMenuBar->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_NEVER);
        else _pScrolledWindowMenuBar->set_policy(Gtk::POLICY_EXTERNAL, Gtk::POLICY_EXTERNAL);
    }
    void set_toolbars_icon_size(int size)   { for (auto pToolbar: _pToolbars) pToolbar->property_icon_size() = CtMiscUtil::getIconSize(size); }
    #else
    void show_hide_toolbars(bool visible)   { for (auto pToolbar : _gtk4Toolbars) pToolbar->property_visible() = visible; }
    void show_hide_menubar(bool visible)    {
        if (_pPopoverMenuBar4) _pPopoverMenuBar4->property_visible() = visible;
        if (_pMenuButton4)     _pMenuButton4->property_visible() = visible;
    }
    void set_toolbars_icon_size(int /*size*/) { /* GTK4 uses default icon sizes */ }
    #endif
    void show_hide_statusbar(bool visible)  { _ctStatusBar.hbox.property_visible() = visible; }
    void show_hide_tree_lines(bool visible) { _uCtTreeview->set_enable_tree_lines(visible); }
    void show_hide_tree_view(bool visible)  { _scrolledwindowTree.property_visible() = visible; }

    Gtk::Widget* get_vte()        { return _pVte; }
    bool         is_vte_visible() { return _hBoxVte.property_visible(); }
    bool         show_hide_vte_cmd_passed_as_first_in_session(bool visible, const char* first_cmd_passed); // return true if the command was passed as first in the session
    void         exec_in_vte(const std::string& shell_cmd);
    void         update_vte_settings();
    void         restart_vte(const char* first_cmd_passed);

    void show_hide_win_header(bool visible) { _ctWinHeader.headerBox.property_visible() = visible; }

    void resetPrevTreeIter()                { _prevTreeIter = CtTreeIter(); }

#if GTKMM_MAJOR_VERSION < 4
    void save_position()                    { get_position(_savedXpos, _savedYpos); }
    void restore_position()                 { if (_savedXpos != -1) move(_savedXpos, _savedYpos); }
#else
    void save_position()                    { /* Position saving not available in gtkmm4 */ }
    void restore_position()                 { /* Position restoring not available in gtkmm4 */ }
#endif

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    bool start_on_systray_is_active() const;
    void start_on_systray_delayed_file_open_set(const std::string& filepath, const std::string& nodename, const std::string& anchorname);
    bool start_on_systray_delayed_file_open_kick();
    void set_systray_can_hide(const bool systrayCanHide) { _systrayCanHide = systrayCanHide; }
    bool get_systray_can_hide() const { return _systrayCanHide; }
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

#if GTKMM_MAJOR_VERSION < 4
    void toggle_always_on_top() {
        _alwaysOnTop = not _alwaysOnTop;
        const bool keepAbove = _alwaysOnTop;
        // Defer so the menu popup releases its grab before Win32 changes Z-order.
        Glib::signal_idle().connect_once([this, keepAbove](){
            if (keepAbove == _alwaysOnTop) {
                set_keep_above(keepAbove);
            }
        });
    }
    bool is_always_on_top() const { return _alwaysOnTop; }
#endif /* GTKMM_MAJOR_VERSION < 4 */

    void resetAutoSaveCounter() { if (_autoSaveCounter) { _autoSaveCounter = 0; spdlog::debug("autoSaveCounter->0"); } }

private:
    struct CtMultiNodeSection;

#if GTKMM_MAJOR_VERSION < 4
    bool _on_window_key_press_event(GdkEventKey* event);
    bool _on_window_configure_event(GdkEventConfigure* configure_event);
#endif

    void _on_treeview_selection_changed(); // pygtk: on_node_changed
    void _setup_multi_node_editor();
    void _show_multi_node_editor(const std::vector<CtTreeIter>& tree_iters, size_t requested_page_start = static_cast<size_t>(-1));
    void _clear_multi_node_editor();
    void _set_active_editor(CtTreeIter tree_iter, CtTextView* pTextView, bool update_history = true);
    CtMultiNodeSection* _find_multi_node_section(gint64 node_id, CtTextView* pTextView);
    void _store_previous_editor_state(CtTreeIter next_tree_iter);
    void _connect_text_view_events(CtTextView& text_view);
    void _update_multi_node_section_height(CtTextView& text_view);
#if GTKMM_MAJOR_VERSION < 4
    void _reselect_tree_nodes(const std::vector<gint64>& node_ids);
    bool _multi_node_tree_button_press(GdkEventButton* event);
    void _multi_node_tree_button_release(GdkEventButton* event);
    void _multi_node_tree_event_after(GdkEvent* event);
    bool _on_treeview_button_press_event(GdkEventButton* event);
    bool _on_treeview_button_release_event(GdkEventButton* event);
    void _on_treeview_event_after(GdkEvent* event); // pygtk: on_event_after_tree
#endif
    void _on_treeview_row_activated(const Gtk::TreeModel::Path&, Gtk::TreeViewColumn*);
    void _on_treeview_row_expanded(const Gtk::TreeModel::iterator&, const Gtk::TreeModel::Path&);
    void _on_treeview_row_collapsed(const Gtk::TreeModel::iterator&, const Gtk::TreeModel::Path&);
    bool _on_treeview_test_collapse_row(const Gtk::TreeModel::iterator&,const Gtk::TreeModel::Path&);
    
#if GTKMM_MAJOR_VERSION < 4
    bool _on_treeview_key_press_event(GdkEventKey* event);
    bool _on_treeview_popup_menu();
    bool _on_treeview_scroll_event(GdkEventScroll* event);
#endif
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    void _multi_node_drag_data_received(const Glib::RefPtr<Gdk::DragContext>& context,
                                       int x, int y,
                                       const Gtk::SelectionData& selection_data, guint time);
    void _multi_node_drag_data_get(Gtk::SelectionData& selection_data);
    bool _on_treeview_drag_motion(const Glib::RefPtr<Gdk::DragContext>& context,
                                  int x,
                                  int y,
                                  guint time);
    void _on_treeview_drag_data_received(const Glib::RefPtr<Gdk::DragContext>& context,
                                         int x,
                                         int y,
                                         const Gtk::SelectionData& selection_data,
                                         guint info,
                                         guint time);
    void _on_treeview_drag_data_get(const Glib::RefPtr<Gdk::DragContext>& context,
                                    Gtk::SelectionData& selection_data,
                                    guint info,
                                    guint time);
    #else
    void _setup_treeview_drag_and_drop_gtk4();
    Glib::RefPtr<Gdk::ContentProvider> _on_treeview_drag_source_prepare_gtk4(double x, double y);
    bool _on_treeview_drop_target_drop_gtk4(const Glib::ValueBase& value, double x, double y);
    Glib::RefPtr<Gtk::DragSource> _treeDragSource4;
    Glib::RefPtr<Gtk::DropTarget> _treeDropTarget4;
    #endif
    bool _move_tree_nodes_on_drop(const Glib::ustring& source_path_str, int x, int y, bool keep_focus);

    #if GTKMM_MAJOR_VERSION < 4
    void _on_textview_populate_popup(Gtk::Menu* menu);
    #endif
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    bool _on_textview_motion_notify_event(GdkEventMotion* event);
    #endif
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    bool _on_textview_visibility_notify_event(GdkEventVisibility* event);
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
    void _on_textview_size_allocate(Gtk::Allocation& allocation);
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    bool _on_textview_event(GdkEvent* event);
    void _on_textview_event_after(GdkEvent* event);
    bool _on_textview_scroll_event(GdkEventScroll* event);
    #endif

    void _reset_CtTreestore_CtTreeview();
    void _ensure_curr_doc_in_recent_docs();
    void _zoom_tree(const std::optional<bool> is_increase);
    bool _try_move_focus_to_anchored_widget_if_on_it();
    void _treeview_restore_expanded_descendants(const Gtk::TreeModel::iterator& iter);

private:
    const bool                   _no_gui;
    CtConfig*                    _pCtConfig;
    CtTmp*                       _pCtTmp;
    Gtk::Widget*                 _pVte{nullptr};
    GPid                         _vtePid{0};
    Gtk::IconTheme*              _pGtkIconTheme;
    Glib::RefPtr<Gtk::TextTagTable> _rGtkTextTagTable;
    Glib::RefPtr<Gtk::CssProvider>  _rGtkCssProvider;
    GtkSourceLanguageManager*    const _pGtkSourceLanguageManager;

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    CtStatusIcon*                _pCtStatusIcon;
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

    std::unique_ptr<CtActions>        _uCtActions;
    std::unique_ptr<CtMenu>           _uCtMenu;
    std::unique_ptr<CtPrint>          _uCtPrint;
    std::unique_ptr<CtStorageControl> _uCtStorage;

    Gtk::Box                     _vboxMain{Gtk::ORIENTATION_VERTICAL};
    Gtk::Box                     _vboxText{Gtk::ORIENTATION_VERTICAL};
    Gtk::Box                     _hBoxVte{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Paned                   _hPaned{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Paned                   _vPaned{Gtk::ORIENTATION_VERTICAL};
    Gtk::HeaderBar*              _pHeaderBar{nullptr};
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    Gtk::MenuBar*                _pMenuBar{nullptr};
    Gtk::ScrolledWindow*         _pScrolledWindowMenuBar{nullptr};
    std::vector<Gtk::Toolbar*>   _pToolbars;
    #endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
    CtStatusBar                  _ctStatusBar;
    CtWinHeader                  _ctWinHeader;
    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    std::array<Gtk::MenuItem*,3> _pBookmarksSubmenus{nullptr,nullptr,nullptr};
    Gtk::MenuItem*               _pRecentDocsSubmenu{nullptr};
    Gtk::MenuToolButton*         _pRecentDocsMenuToolButton{nullptr};
    Gtk::ToolButton*             _pSaveToolButton{nullptr};
    #endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
    #if GTKMM_MAJOR_VERSION >= 4
    Gtk::MenuButton*             _pMenuButton4{nullptr};          // fallback hamburger (hidden when PopoverMenuBar active)
    Gtk::PopoverMenuBar*         _pPopoverMenuBar4{nullptr};      // GTK4 full menubar via Gio::Menu
    Gtk::MenuButton*             _pRecentDocsMenuButton4{nullptr};
    std::vector<Gtk::Box*>       _gtk4Toolbars; // primary + category toolbars
    #endif /* GTKMM_MAJOR_VERSION >= 4 */
    CtMenuAction*                _pSaveMenuAction{nullptr};
    Gtk::ScrolledWindow          _scrolledwindowTree;
    Gtk::ScrolledWindow          _scrolledwindowText;
#if GTKMM_MAJOR_VERSION >= 4
    Gtk::Box                     _multiNodeBox{Gtk::Orientation::VERTICAL};
    Gtk::Box                     _multiNodePageBar{Gtk::Orientation::HORIZONTAL, 6};
#else
    Gtk::Box                     _multiNodeBox{Gtk::ORIENTATION_VERTICAL};
    Gtk::Box                     _multiNodePageBar{Gtk::ORIENTATION_HORIZONTAL, 6};
#endif
    Gtk::Button                  _multiNodePrevButton;
    Gtk::Label                   _multiNodePageLabel;
    Gtk::Button                  _multiNodeNextButton;
    std::unique_ptr<CtTreeStore> _uCtTreestore;
    std::unique_ptr<CtTreeView>  _uCtTreeview;
    CtTextView                   _ctTextview;
    CtTextView*                  _pActiveTextview{&_ctTextview};
    CtTreeIter                   _activeTreeIter;

    struct CtMultiNodeSection
    {
        CtTreeIter treeIter;
        std::unique_ptr<CtTextView> ownedTextView;
        CtTextView* textView{nullptr};
        Gtk::Separator separator;
        Gtk::Label title;
        Gtk::ScrolledWindow scrolledWindow;
        bool usesScrolledWindow{false};
        bool separatorAdded{false};
        bool titleAdded{false};
        sigc::connection focusConnection;
        sigc::connection heightConnection;
    };
    std::vector<std::unique_ptr<CtMultiNodeSection>> _multiNodeSections;
    bool                         _multiNodeMode{false};
    bool                         _multiNodeEditorRebuilding{false};
    guint64                      _multiNodeEditorGeneration{0};
    size_t                       _multiNodePageStart{0};
    bool                         _multiNodePageBarVisible{false};
    CtStateMachine               _ctStateMachine;
    std::unique_ptr<CtPairCodeboxMainWin> _uCtPairCodeboxMainWin;

    Glib::RefPtr<Gtk::CssProvider> _css_provider_theme;

private:
    bool                _userActive{true}; // pygtk: user_active
    bool                _isUpdatingStatusbarInfo{false};
    bool                _forceExit{false};
    int                 _cursorKeyPress{-1};
    int                 _autoSaveCounter{0};
    int                 _hovering_link_iter_offset{-1};
    int                 _prevTextviewWidth{0};
    bool                _fileSaveNeeded{false}; // pygtk: file_update
    std::unordered_map<gint64, gint64> _latestStatusbarUpdateTime; // pygtk: latest_statusbar_update_time
    CtTreeIter          _prevTreeIter;
    int                 _savedXpos{-1};
    int                 _savedYpos{-1};
    sigc::connection    _autosave_timout_connection;
    sigc::connection    _mod_time_sentinel_timout_connection;
    sigc::connection    _startDialogShowConn;
    bool                _tree_just_auto_expanded{false};
    bool                _treeRestoreInProgress{false};
    std::vector<gint64> _treeRightClickSelectionIds;
    std::vector<gint64> _treeDragSelectionIds;
    gint64              _treeDragSourceNodeId{-1};
    bool                _treeDragStarted{false};
    bool                _treePreservingSelectionOnPress{false};
    bool                _drag_shift_held{false};
    std::unordered_set<gint64> _treeExpandedNodeIds;
    std::unordered_map<gint64, int> _nodesCursorPos;
    std::unordered_map<gint64, int> _nodesVScrollPos;

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    std::string         _startOnSystray_delayedFilepath;
    std::string         _startOnSystray_delayedNodeName;
    std::string         _startOnSystray_delayedAnchorName;
    bool                _systrayCanHide{true};
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

    bool                _alwaysOnTop{false};
    bool                _startDialogShown{false};

public:
    // Unified signals for GTK3/GTK4
#if GTKMM_MAJOR_VERSION < 4
    sigc::signal<void>             signal_app_new_instance;
    sigc::signal<void>             signal_app_show_hide_main_win;
    sigc::signal<void>             signal_app_tree_node_copy;
    sigc::signal<void>             signal_app_tree_node_paste;
    sigc::signal<void, std::function<void(CtMainWin*)>> signal_app_apply_for_each_window;
    sigc::signal<void, CtMainWin*> signal_app_quit_or_hide_window;
    sigc::signal<void, CtMainWin*> signal_app_quit_window;
#else
    std::vector<std::function<void()>>             signal_app_new_instance;
    std::vector<std::function<void()>>             signal_app_show_hide_main_win;
    std::vector<std::function<void()>>             signal_app_tree_node_copy;
    std::vector<std::function<void()>>             signal_app_tree_node_paste;
    std::vector<std::function<void(std::function<void(CtMainWin*)>)>> signal_app_apply_for_each_window;
    std::vector<std::function<void()>>             signal_app_quit_or_hide_window;
    std::vector<std::function<void()>>             signal_app_quit_window;
#endif

public:
    // Helper wrappers to emit/connect signals from translation units that
    // don't include the full sigc++ definitions (avoids incomplete-type issues).
    void emit_app_new_instance();
    void emit_app_show_hide_main_win();
    void emit_app_tree_node_copy();
    void emit_app_tree_node_paste();
    void connect_app_tree_node_copy(const std::function<void()>& cb);
    void connect_app_tree_node_paste(const std::function<void()>& cb);
    void emit_app_apply_for_each_window(const std::function<void(CtMainWin*)>& cb);
    void emit_app_quit_or_hide_window(CtMainWin* pWin);
    void emit_app_quit_window(CtMainWin* pWin);

    void connect_app_new_instance(const std::function<void()>& cb);
    void connect_app_apply_for_each_window(const std::function<void(std::function<void(CtMainWin*)>)>& cb);
    void connect_app_quit_or_hide_window(const std::function<void(CtMainWin*)>& cb);
    void connect_app_quit_window(const std::function<void(CtMainWin*)>& cb);

public:
    Glib::Dispatcher dispatcherErrorMsg;
    ThreadSafeDEQueue<std::string, 2> errorsDEQueue;

private:
    void _on_dispatcher_error_msg();
};

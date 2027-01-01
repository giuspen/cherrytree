/*
 * ct_main_win.h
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

#include <sigc++/sigc++.h>
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <deque>

#include <glibmm/i18n.h>
#include <memory>
#include <gtkmm.h>
#include <sigc++/sigc++.h>
#include <sigc++/signal.h>
#include <sigc++/functors/slot.h>
#include <gtksourceview/gtksource.h>
#include "ct_treestore.h"
#include "ct_protected_area.h"
#include "ct_misc_utils.h"
#include "ct_menu.h"
#include "ct_widgets.h"
#include "ct_config.h"
#include "ct_table.h"
#include "ct_image.h"
#include "ct_export2pdf.h"
#include "ct_drawing.h"
#ifdef HAVE_NCNN
#include "ct_ocr.h"
#else
class CtOcrManager;
#endif
#include "ct_timeline_panel.h"

struct CtStatusBar
{
    Gtk::Label       cursorPos;
    Gtk::Label       nodeField;
    Gtk::Label       typeField;
    Gtk::Label       tagsField;
    Gtk::Label       spellField;
    Gtk::Label       wordCountField;
    Gtk::Label       sizeField;
    Gtk::Label       dateCreatedField;
    Gtk::Label       dateModifiedField;
    Gtk::Label       subnodesField;
    Gtk::Separator   fieldSeparators[9];
    Gtk::Label       messageLabel;
    Gtk::Label       canvasEditLabel;
    Gtk::Label       zoomLabel;
    Gtk::Label       ocrLabel;
    Gtk::ProgressBar progressBar;
    Gtk::Button      stopButton;
    Gtk::Frame       frame;
    Gtk::Box         hbox{Gtk::ORIENTATION_HORIZONTAL};

    void set_progress_stop(bool stop) { _progress_stop = stop; }
    bool is_progress_stop()           { return _progress_stop; }
    void push(const Glib::ustring& text);
    void pop();
    void update_status(const Glib::ustring& text);
    void update_node_fields(const Glib::ustring& nodeId,
                            const Glib::ustring& type,
                            const Glib::ustring& tags,
                            const Glib::ustring& spell,
                            const Glib::ustring& wordCount,
                            const Glib::ustring& size,
                            const Glib::ustring& dateCreated,
                            const Glib::ustring& dateModified,
                            const Glib::ustring& subnodes);
    void clear_node_fields();
    void set_restore_callback(std::function<void()> cb) { _restoreFieldsCb = std::move(cb); }
    void new_cursor_pos(const int r, const int c);
    void update_zoom_level(int zoomPercent);

private:
    static void _set_field(Gtk::Label& label, Gtk::Separator& sep, const Glib::ustring& boldKey, const Glib::ustring& val);
    bool _progress_stop{false};
    int _r{-1};
    int _c{-1};
    std::vector<Glib::ustring> _msgStack;
    std::function<void()> _restoreFieldsCb;
};

struct CtWinHeader
{
    Gtk::Box         headerBox{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Box         buttonBox{Gtk::ORIENTATION_HORIZONTAL, 2};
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
    bool file_save_ask_user(const bool isDiscard = false);
    bool file_save(const bool need_vacuum);
    bool file_save_as(const std::string& new_filepath, const CtDocType doc_type, const Glib::ustring& password);
    // False when the document that was to be opened could not be opened, and nothing was made since then
    bool has_document();
    // The system ends the session: in the file or, when this is not possible, in a copy in the folder of the settings
    void file_save_without_questions();
    const fs::path& rescued_as() const { return _rescuedAs; }
    // The backups from before the protection of a new area still have its content
    void offer_to_delete_backups();
    void file_autosave_restart();
    // the autosave interval has passed: save now, or once a timeline replay has finished
    void file_autosave_due();
    void mod_time_sentinel_restart();
    void mod_time_check(); // of the file of the document
    bool file_insert_plain_text(const fs::path& filepath);

    void reset();
    void update_window_save_needed(const CtSaveNeededUpdType update_type = CtSaveNeededUpdType::None,
                                   const bool new_machine_state = false,
                                   const CtTreeIter* give_tree_iter = nullptr);
    void re_load_current_buffer(const bool new_machine_state = false);
    void switch_buffer_text_source(Glib::RefPtr<Gtk::TextBuffer> text_buffer, CtTreeIter tree_iter, const std::string& new_syntax, const std::string& old_syntax);
    void update_window_save_not_needed();
    bool get_file_save_needed();

    void update_selected_node_statusbar_info();
    void update_node_zoom_label();
    double get_rt_zoom_scale_factor() const; // 1.0 when not zoomed

    void tree_node_paste_from_other_window(CtMainWin* pWinToCopyFrom, gint64 nodeIdToCopyFrom);

    Glib::RefPtr<Gtk::TextBuffer>     curr_buffer() { return _ctTextview.get_buffer(); }
    CtTreeIter                        curr_tree_iter()  {
        return _uCtTreestore->to_ct_tree_iter(_uCtTreeview->get_selection()->get_selected());
    }
    CtTreeStore&                      get_tree_store()  { return *_uCtTreestore; }
    bool                              has_tree_store() const { return _uCtTreestore != nullptr; }
    CtTreeView&                       get_tree_view()   { return *_uCtTreeview; }
    CtTextView&                       get_text_view()   { return _ctTextview; }
    CtStatusBar&                      get_status_bar()  { return _ctStatusBar; }
    CtMenu&                           get_ct_menu()     { return *_uCtMenu; }
    CtPrint&                          get_ct_print()    { return *_uCtPrint; }
    CtConfig*                         get_ct_config()   { return _pCtConfig; }
    CtStorageControl*                 get_ct_storage()  { return _uCtStorage.get(); }
    CtProtectedAreas&                 get_protected_areas() { return *_uCtProtectedAreas; }
    bool                              prompt_unlock_if_locked(CtTreeIter& treeIter);
    // Before an action puts nodes below treeIter: in a locked area they would be in no file.
    // Asks for the password; false when the area stays locked
    bool                              unlock_for_action(CtTreeIter treeIter);
    CtActions*                        get_ct_actions()  { return _uCtActions.get(); }
    CtTmp*                            get_ct_tmp()      { return _pCtTmp; }
    Gtk::IconTheme*                   get_icon_theme()  { return _pGtkIconTheme; }
    class CtCommandBridge*            get_command_bridge() { return _pCtCommandBridge.get(); }
    Glib::RefPtr<Gtk::TextTagTable>&  get_text_tag_table() { return _rGtkTextTagTable; }
    Glib::RefPtr<Gtk::CssProvider>&   get_css_provider()   { return _rGtkCssProvider; }
    GtkSourceLanguageManager*         get_language_manager() { return _pGtkSourceLanguageManager; }
#ifdef HAVE_NCNN
    CtOcrManager*                     get_ocr_manager() { _init_ocr_manager(); return _pOcrManager.get(); }
    // For a command of the user, who is told when the models are missing or do not work
    CtOcrManager*                     get_ocr_manager_or_tell();
    // For the tests, before the first image is read
    void                              set_ocr_model_dir(const std::string& modelDir) { _ocrModelDir = modelDir; }
#else
    CtOcrManager*                     get_ocr_manager() { return nullptr; }
#endif
    // Read the text in the images of the cell that have not been read
    void                              ocr_enqueue_new_in_cell(const gint64 nodeId, const class CtRichCell& cell);

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    Gtk::StatusIcon*                  get_status_icon() { return _pCtStatusIcon->get(); }
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

    Gtk::ScrolledWindow&              getScrolledwindowText() { return _scrolledwindowText; }
    CtDrawingOverlay*                 get_drawing_overlay() { return _pDrawingOverlay.get(); }
    void                              update_drawing_mode_toggle(bool active);

    // The user is in the middle of something that works with the pages: a window or a menu is open, a mouse button
    // is pressed, or something is half drawn
    bool          is_user_busy();
    // The same for the changes of an AI agent: the window with the commands to connect it does not count
    bool          is_user_busy_for_agents();
    // Tells the documents apart that this window and the others show. The same one when it is loaded again or saved as another file
    gint64        document_id() const { return _documentId; }
    void          rotate_todo_status(const Glib::RefPtr<Gtk::TextBuffer>& buffer, const int offset);
    // The questions about password protected areas
    bool          confirm_move_out_of_area();
    bool          confirm_copy_out_of_area();
    bool&         user_active()      { return _userActive; } // use as a function, because it's easier to put breakpoint
    bool&         force_exit()       { return _forceExit; }
    bool          no_gui()           { return _no_gui; }
    int&          cursor_key_press() { return _cursorKeyPress; }
    int&          hovering_link_iter_offset() { return _hovering_link_iter_offset; }
    void          place_cursor_on_hovering_link(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer);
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
    void menu_rebuild_menubar();
    void menu_update_undo_redo_menus();
#if GTKMM_MAJOR_VERSION >= 4
    void init_app_actions_gtk4();
#endif /* GTKMM_MAJOR_VERSION >= 4 */

    void config_switch_tree_side();
    void config_switch_header_full_width();

    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    void show_hide_toolbars(bool visible)   { for (auto pToolbar : _pToolbars) pToolbar->property_visible() = visible; }
    void show_hide_menubar(bool visible)    {
        if (visible) _pScrolledWindowMenuBar->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_NEVER);
        else _pScrolledWindowMenuBar->set_policy(Gtk::POLICY_EXTERNAL, Gtk::POLICY_EXTERNAL);
    }
    void set_toolbars_icon_size(int size, const double scale = CtMiscUtil::get_icons_missing_scale()) {
        const Gtk::IconSize iconSize = CtMiscUtil::getIconSizeScaled(size, scale);
        // not the property, that only accepts the built-in sizes
        for (auto pToolbar: _pToolbars) pToolbar->set_icon_size(iconSize);
    }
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
    void show_hide_timeline_panel(bool visible) { _uCtTimelinePanel->get_widget().property_visible() = visible; }
    CtTimelinePanel* get_timeline_panel() { return _uCtTimelinePanel.get(); }

    void resetPrevTreeIter()                { _prevTreeIter = CtTreeIter(); }
    void setPrevTreeIter(const CtTreeIter& treeIter) { _prevTreeIter = treeIter; }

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
    void toggle_always_on_top() { _alwaysOnTop = not _alwaysOnTop; set_keep_above(_alwaysOnTop); }
#endif /* GTKMM_MAJOR_VERSION < 4 */

    void resetAutoSaveCounter() { if (_autoSaveCounter) { _autoSaveCounter = 0; spdlog::debug("autoSaveCounter->0"); } }

private:
#if GTKMM_MAJOR_VERSION < 4
    bool _on_window_key_press_event(GdkEventKey* event);
    bool _on_window_configure_event(GdkEventConfigure* configure_event);
#endif

    void _on_treeview_cursor_changed(); // pygtk: on_node_changed
#if GTKMM_MAJOR_VERSION < 4
    bool _on_treeview_button_press_event(GdkEventButton* event);
    bool _on_treeview_button_release_event(GdkEventButton* event);
    bool _isPressOnCurrNode{false};
    static gboolean _on_any_widget_event(GSignalInvocationHint* pHint, guint numParams, const GValue* pParams, gpointer pData);
    gulong _anyWidgetEventHook{0u};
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
    void _on_treeview_drag_source_prepare_gtk4(const Glib::RefPtr<Gdk::Drag>& drag);
    bool _on_treeview_drop_target_drop_gtk4(const Glib::ValueBase& value, double x, double y);
    Glib::RefPtr<Gtk::DragSource> _treeDragSource4;
    Glib::RefPtr<Gtk::DropTarget> _treeDropTarget4;
    #endif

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
    std::unique_ptr<CtProtectedAreas> _uCtProtectedAreas;

    Gtk::Box                     _vboxMain{Gtk::ORIENTATION_VERTICAL};
    Gtk::Box                     _vboxText{Gtk::ORIENTATION_VERTICAL};
    Gtk::Box                     _hBoxVte{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Paned                   _hPaned{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Paned                   _hPanedRight{Gtk::ORIENTATION_HORIZONTAL};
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
    Gtk::MenuToolButton*         _pUndoMenuToolButton{nullptr};
    Gtk::MenuToolButton*         _pRedoMenuToolButton{nullptr};
    Gtk::ToggleToolButton*       _pToggleDrawingModeButton{nullptr};
    bool                         _updatingDrawingModeToggle{false};
    bool                         _updatingUndoRedoMenus{false};
    void _setup_undo_redo_popovers();
    void _setup_drawing_mode_toggle();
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
    std::unique_ptr<CtTreeStore> _uCtTreestore;
    std::unique_ptr<CtTreeView>  _uCtTreeview;
    CtTextView                   _ctTextview;
    std::unique_ptr<class CtCommandBridge> _pCtCommandBridge;
    std::unique_ptr<CtPairCodeboxMainWin> _uCtPairCodeboxMainWin;
    std::unique_ptr<CtDrawingOverlay> _pDrawingOverlay;
#ifdef HAVE_NCNN
    std::unique_ptr<CtOcrManager> _pOcrManager;
    std::string _ocrModelDir{CtOcrManager::model_dir()};
    bool _ocrAvailable{false};
    bool _ocrAskedByUser{false};
    std::vector<gint64> _ocrNodeIds;
    size_t _ocrNodeIdx{0};
    int _ocrImgSkip{0};
    void _init_ocr_manager();
    void _ocr_start_scan();
    void _ocr_enqueue_incremental();
    void _ocr_enqueue_next_node();
    void _on_ocr_result_ready();
    void _on_ocr_failed();
    void _ocr_failed_dialog();
    void _process_one_ocr_result();
#endif
    std::unique_ptr<CtTimelinePanel>   _uCtTimelinePanel;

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
    sigc::connection    _autosave_after_replay_connection;
    sigc::connection    _mod_time_sentinel_timout_connection;
    fs::FileState       _fileStateAsked; // of a change of the file by another program that the user knows about
    bool                _hasOpenFailed{false};
    static gint64       _new_document_id();
    gint64              _documentId{_new_document_id()};
    bool                _is_user_busy(const int numMainLoops, const bool hasOwnGrab);
    fs::path            _rescuedAs; // the copy made when the system ends the session
    void                _forget_rescued();
    bool                _file_save_over_itself();
    bool                _file_reload();
    void                _show_timeline_message(const Glib::ustring& message);
    sigc::connection    _startDialogShowConn;
    bool                _tree_just_auto_expanded{false};
    bool                _treeRestoreInProgress{false};
    bool                _drag_shift_held{false};
    std::unordered_set<gint64> _treeExpandedNodeIds;
    std::unordered_map<gint64, int> _nodesCursorPos;
    std::unordered_map<gint64, int> _nodesVScrollPos;
    std::unordered_set<gint64>      _nodesEditedSinceLastVisit;
    std::unordered_map<gint64, std::pair<int,int>> _nodesLastCanvasEditPos;

public:
    void set_last_canvas_edit_pos(gint64 nodeId, int bufX, int bufY) { _nodesLastCanvasEditPos[nodeId] = {bufX, bufY}; }
    std::pair<int,int> get_last_canvas_edit_pos(gint64 nodeId) const {
        auto it = _nodesLastCanvasEditPos.find(nodeId);
        return it != _nodesLastCanvasEditPos.end() ? it->second : std::pair<int,int>{-1, -1};
    }
    // Navigation history (back/forward buttons) - public for friend class CtCommandBridge
    std::deque<gint64>  _visitedNodes;
    size_t              _visitedNodesIdx{0};
    bool                _navigatingHistory{false};

private:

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

/*
 * ct_text_view.cc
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

#include <sigc++/sigc++.h>
#include <algorithm>
#include <cmath>
#include "ct_main_win.h"
#include "ct_text_view.h"
#include "ct_actions.h"
#include "ct_list.h"
#include "ct_clipboard.h"
#include "ct_command_bridge.h"

#ifdef HAVE_GSPELL
std::unordered_map<std::string, GspellChecker*> CtTextView::_static_spell_checkers;
#endif

/*static*/std::vector<CtTextView*> CtTextView::_views;

CtTextView::CtTextView(CtMainWin* pCtMainWin)
 : _pCtMainWin{pCtMainWin}
 , _pCtConfig{_pCtMainWin->get_ct_config()}
 , _pCtStatusBar{&_pCtMainWin->get_status_bar()}
 , _pGtkSourceView{GTK_SOURCE_VIEW(gtk_source_view_new())}
 , _pTextView{Gtk::manage(Glib::wrap(GTK_TEXT_VIEW(_pGtkSourceView)))}
 , _columnEdit{*_pTextView}
{
    // Increment Glib's internal refcount to prevent the destruction of the
    // textview by a parent widget (if any); the textview is owned by us!
    g_object_ref(G_OBJECT(_pGtkSourceView));
    _views.push_back(this);

    gtk_source_view_set_smart_home_end(_pGtkSourceView, GTK_SOURCE_SMART_HOME_END_AFTER);
    _pTextView->set_left_margin(_pCtConfig->textMarginLeft);
    _pTextView->set_right_margin(_pCtConfig->textMarginRight);
    gtk_source_view_set_insert_spaces_instead_of_tabs(_pGtkSourceView, _pCtConfig->spacesInsteadTabs);
    gtk_source_view_set_tab_width(_pGtkSourceView, (guint)_pCtConfig->tabsWidth);
    if (_pCtConfig->lineWrapping) {
#if GTKMM_MAJOR_VERSION >= 4
        _pTextView->set_wrap_mode(Gtk::WrapMode::WORD_CHAR);
#else
        _pTextView->set_wrap_mode(Gtk::WrapMode::WRAP_WORD_CHAR);
#endif
    }
    else {
#if GTKMM_MAJOR_VERSION >= 4
        _pTextView->set_wrap_mode(Gtk::WrapMode::NONE);
#else
        _pTextView->set_wrap_mode(Gtk::WrapMode::WRAP_NONE);
#endif
    }

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    for (const Gtk::TextWindowType& textWinType : std::list<Gtk::TextWindowType>{Gtk::TEXT_WINDOW_LEFT,
                                                                                 Gtk::TEXT_WINDOW_RIGHT,
                                                                                 Gtk::TEXT_WINDOW_TOP,
                                                                                 Gtk::TEXT_WINDOW_BOTTOM})
    {
        _pTextView->set_border_window_size(textWinType, 1);
    }

    // column edit signals
    _columnEditConnections.push_back(_pTextView->signal_event_after().connect([this](GdkEvent* pEvent){
        switch (pEvent->type) {
            case GDK_KEY_PRESS: {
                if (pEvent->key.keyval == GDK_KEY_Control_L) {
                    _columnEdit.button_control_changed(true/*isDown*/);
                }
                else if (pEvent->key.keyval == GDK_KEY_Alt_L) {
                    _columnEdit.button_alt_changed(true/*isDown*/);
                }
            } break;
            case GDK_KEY_RELEASE: {
                if (pEvent->key.keyval == GDK_KEY_Control_L) {
                    _columnEdit.button_control_changed(false/*isDown*/);
                }
                else if (pEvent->key.keyval == GDK_KEY_Alt_L) {
                    _columnEdit.button_alt_changed(false/*isDown*/);
                }
            } break;
            case GDK_BUTTON_RELEASE: {
                if (pEvent->button.button == 1) {
                    _columnEdit.button_1_released();
                }
            } break;
            default:
                break;
        }
    }, false));
    _columnEditConnections.push_back(_pTextView->signal_focus_out_event().connect([this](GdkEventFocus*/*gdk_event*/){
        _columnEdit.column_mode_off();
        _set_highlight_current_line_enabled(false);
        return false; /*propagate event*/
    }, false));
    _columnEditConnections.push_back(_pTextView->signal_focus_in_event().connect([this](GdkEventFocus*/*gdk_event*/){
        _set_highlight_current_line_enabled(true);
        _columnEdit.focus_in();
        return false; /*propagate event*/
    }, false));
#endif

    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    std::vector<Gtk::TargetEntry> dest_targets;
    dest_targets.push_back(Gtk::TargetEntry(CtConst::TARGET_URI_LIST));
    dest_targets.push_back(Gtk::TargetEntry(CtConst::TARGET_GTK_TEXT_BUFFER_CONTENTS, Gtk::TARGET_SAME_APP, 0));
    _pTextView->drag_dest_set(dest_targets);

    _pTextView->signal_drag_drop().connect(sigc::mem_fun(*this, &CtTextView::_on_drag_drop), false); // 'false' ensures we run before default handlers
    _pTextView->signal_drag_data_received().connect(sigc::mem_fun(*this, &CtTextView::_on_drag_data_received), false);
    _pTextView->signal_drag_begin().connect(sigc::mem_fun(*this, &CtTextView::_on_drag_begin), false);
    _pTextView->signal_drag_end().connect(sigc::mem_fun(*this, &CtTextView::_on_drag_end), false);
    #else
    _setup_drag_and_drop_gtk4();
    #endif
    _columnEdit.register_on_off_callback([this](const bool col_edit_on){
        _set_highlight_current_line_enabled(not col_edit_on);
        spdlog::debug("colMode {}", col_edit_on);
    });
    _columnEdit.register_new_cursor_row_col_callback([this](const int r, const int c){
        _pCtStatusBar->new_cursor_pos(r, c);
    });
}

CtTextView::~CtTextView()
{
    vec::remove(_views, this);
    // the widget of a cell with the focus loses it later, when it is taken out of the page
    for (sigc::connection& connection : _columnEditConnections) connection.disconnect();
#ifdef HAVE_LIBSPELLING
    g_clear_object(&_spellingAdapter);
    g_clear_object(&_spellingChecker);
#endif
    g_object_unref(G_OBJECT(_pGtkSourceView));
}

void CtTextView::_set_highlight_current_line_enabled(const bool enabled)
{
    if (enabled) {
        const bool isRichTextOrTable{CtConst::RICH_TEXT_ID == _syntaxHighlighting or
                                     CtConst::TABLE_CELL_TEXT_ID == _syntaxHighlighting};
        gtk_source_view_set_highlight_current_line(_pGtkSourceView, isRichTextOrTable ? _pCtConfig->rtHighlCurrLine : _pCtConfig->ptHighlCurrLine);
    }
    else {
        gtk_source_view_set_highlight_current_line(_pGtkSourceView, false);
    }
}

void CtTextView::setup_for_syntax(const std::string& syntax)
{
    _syntaxHighlighting = syntax;
#ifdef MD_AUTO_REPLACEMENT
    if (_markdown_filter_active()) _md_handler->active(_syntaxHighlighting == CtConst::RICH_TEXT_ID);
#endif // MD_AUTO_REPLACEMENT

    std::string new_class;
    const bool isRichTextOrTable{CtConst::RICH_TEXT_ID == _syntaxHighlighting or
                                 CtConst::TABLE_CELL_TEXT_ID == _syntaxHighlighting};
    if (isRichTextOrTable)                                  { new_class = "ct-view-rich-text"; }
    else if (CtConst::PLAIN_TEXT_ID == _syntaxHighlighting) { new_class = "ct-view-plain-text"; }
    else                                                    { new_class = "ct-view-code"; }

    if (new_class != "ct-view-rich-text") _pTextView->get_style_context()->remove_class("ct-view-rich-text");
    if (new_class != "ct-view-plain-text") _pTextView->get_style_context()->remove_class("ct-view-plain-text");
    if (new_class != "ct-view-code") _pTextView->get_style_context()->remove_class("ct-view-code");
    _pTextView->get_style_context()->add_class(new_class);

    bool drawSpaces{false};
    if (isRichTextOrTable) {
        if (_pCtConfig->rtShowWhiteSpaces) {
            drawSpaces = true;
        }
    }
    else {
        if (_pCtConfig->ptShowWhiteSpaces) {
            drawSpaces = true;
        }
    }
#if GTK_SOURCE_MAJOR_VERSION >= 4
    GtkSourceSpaceDrawer* pGtkSourceSpaceDrawer = gtk_source_view_get_space_drawer(_pGtkSourceView);
    if (drawSpaces) {
        gtk_source_space_drawer_set_types_for_locations(pGtkSourceSpaceDrawer,
                                                        GTK_SOURCE_SPACE_LOCATION_ALL,
                                                        static_cast<GtkSourceSpaceTypeFlags>(GTK_SOURCE_SPACE_TYPE_ALL & ~GTK_SOURCE_SPACE_TYPE_NEWLINE));
    }
    else {
        gtk_source_space_drawer_set_types_for_locations(pGtkSourceSpaceDrawer,
                                                        GTK_SOURCE_SPACE_LOCATION_ALL,
                                                        GTK_SOURCE_SPACE_TYPE_NONE);
    }
    gtk_source_space_drawer_set_enable_matrix(pGtkSourceSpaceDrawer, TRUE);
#else
    const GtkSourceDrawSpacesFlags drawSpacesFlags{drawSpaces
        ? static_cast<GtkSourceDrawSpacesFlags>(GTK_SOURCE_DRAW_SPACES_ALL & ~GTK_SOURCE_DRAW_SPACES_NEWLINE)
        : static_cast<GtkSourceDrawSpacesFlags>(0)};
    gtk_source_view_set_draw_spaces(_pGtkSourceView, drawSpacesFlags);
#endif
}

void CtTextView::set_pixels_inside_wrap(int space_around_lines, int relative_wrapped_space)
{
    int pixels_around_wrap = (int)((double)space_around_lines * ((double)relative_wrapped_space / 100.0));
    _pTextView->set_pixels_inside_wrap(pixels_around_wrap);
}

int CtTextView::expand_collapsed_anchors(const int offset,
                                         const int delta,
                                         Glib::RefPtr<Gtk::TextBuffer> pTextBuffer/*= Glib::RefPtr<Gtk::TextBuffer>{}*/)
{
    if (not pTextBuffer) {
        pTextBuffer = get_buffer();
    }
    int curr_offset = offset + delta;
    Gtk::TextIter iterCurr;
    while (not (iterCurr = pTextBuffer->get_iter_at_offset(curr_offset))) {
        --curr_offset;
        if (curr_offset < offset) {
            return 0;
        }
    }
    int expandedHeaders{0};
    while (iterCurr.get_offset() >= offset) {
        const std::optional<Glib::ustring> invisibleCurr = CtTextIterUtil::iter_get_tag_startingwith(iterCurr, CtConst::TAG_INVISIBLE_PREFIX);
        if (invisibleCurr) {
            const char hNChar = invisibleCurr.value().at(invisibleCurr.value().size()-1);
            const int hNum = hNChar - '0';
            spdlog::debug("found collapsed h{}", hNum);
            CtTreeIter ct_tree_iter = _pCtMainWin->curr_tree_iter();
            while (iterCurr.backward_char()) {
                std::list<CtAnchoredWidget*> widgets = ct_tree_iter.get_anchored_widgets(iterCurr.get_offset(), iterCurr.get_offset());
                if (not widgets.empty()) {
                    if (auto pAnchor = dynamic_cast<CtImageAnchor*>(widgets.front())) {
                        const Glib::ustring& anchorName = pAnchor->get_anchor_name();
                        const int headerNum = CtStrUtil::is_header_anchor_name(anchorName);
                        if (hNum == headerNum and CtAnchorExpCollState::Collapsed == pAnchor->get_exp_coll_state()) {
                            spdlog::debug("--> anchor {}", anchorName.c_str());
                            ++expandedHeaders;
                            pAnchor->toggle_exp_coll_state();
                            break;
                        }
                    }
                }
            }
        }
        else if (not iterCurr.backward_char()) {
            break;
        }
    }
    return expandedHeaders;
}

void CtTextView::set_selection_at_offset_n_delta(const int offset,
                                                 const int delta,
                                                 Glib::RefPtr<Gtk::TextBuffer> pTextBuffer/*= Glib::RefPtr<Gtk::TextBuffer>{}*/)
{
    if (not pTextBuffer) {
        pTextBuffer = get_buffer();
    }
    (void)expand_collapsed_anchors(offset, delta, pTextBuffer);
    const Gtk::TextIter iterStart = pTextBuffer->get_iter_at_offset(offset);
    if (not iterStart) {
        return;
    }
    Gtk::TextIter iterEnd{iterStart};
    (void)iterEnd.forward_chars(delta);
    pTextBuffer->place_cursor(iterStart);
    pTextBuffer->move_mark(pTextBuffer->get_selection_bound(), iterEnd);
    mm().scroll_to(pTextBuffer->get_insert(), CtTextView::TEXT_SCROLL_MARGIN);
}

// Called at list indent/unindent time
void CtTextView::list_change_level(Gtk::TextIter iter_insert, const CtListInfo& list_info, bool level_increase)
{
    if (not _pCtMainWin->get_ct_actions()->_is_curr_node_not_read_only_or_error()) return;

    auto on_scope_exit = scope_guard([&](void*) { _pCtMainWin->user_active() = true; });
    _pCtMainWin->user_active() = false;

    CtList{_pCtConfig, get_buffer()}.list_change_level(iter_insert, list_info, level_increase);

    _pCtMainWin->user_active() = true;
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
}

void CtTextView::replace_text(const Glib::ustring& text, int start_offset, int end_offset)
{
    get_buffer()->erase(get_buffer()->get_iter_at_offset(start_offset), get_buffer()->get_iter_at_offset(end_offset));
    get_buffer()->insert(get_buffer()->get_iter_at_offset(start_offset), text);
}

// Called after every Double Click with button 1 or 2
void CtTextView::for_event_after_double_click_button12(GdkEvent* event)
{
#if GTKMM_MAJOR_VERSION >= 4
    (void)event;
    return;
#else
    auto text_buffer = get_buffer();
    int x, y;
    _pTextView->window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, (int)event->button.x, (int)event->button.y, x, y);
    Gtk::TextIter text_iter;
    _pTextView->get_iter_at_location(text_iter, x, y);
    GtkSourceGutter* pGtkSourceGutter = gtk_source_view_get_gutter(_pGtkSourceView, GTK_TEXT_WINDOW_LEFT);
    if (pGtkSourceGutter) {
        GtkSourceView* pGutterGtkSourceView = gtk_source_gutter_get_view(pGtkSourceGutter);
        if (pGutterGtkSourceView) {
            GdkWindow* pGutterLNWindow = gtk_widget_get_window(GTK_WIDGET(pGutterGtkSourceView));
            if (pGutterLNWindow and pGutterLNWindow == event->button.window) {
                // line number click
                _pCtMainWin->apply_tag_try_automatic_bounds_paragraph(text_buffer, text_iter);
                return;
            }
        }
    }
    // the issue: get_iter_at_position always gives iter, so we have to check if iter is valid
    Gdk::Rectangle iter_rect;
    _pTextView->get_iter_location(text_iter, iter_rect);
    if ( (iter_rect.get_width() >= 0/*LTR*/ and iter_rect.get_x() <= x and x <= (iter_rect.get_x() + iter_rect.get_width())) or
         (iter_rect.get_width() < 0/*RTL*/ and (iter_rect.get_x() + iter_rect.get_width()) <= x and x <= iter_rect.get_x()) )
    {
        if (_pCtConfig->doubleClickLink) {
            auto tags = text_iter.get_tags();
            // check whether we are hovering a link
            for (auto& tag : tags) {
                Glib::ustring tag_name = tag->property_name();
                if (str::startswith(tag_name, CtConst::TAG_LINK)) {
                    _pCtMainWin->get_ct_actions()->link_clicked(tag_name.substr(5), event->button.button == 2);
                    text_buffer->place_cursor(text_iter);
                    return;
                }
            }
        }
    }
    _pCtMainWin->apply_tag_try_automatic_bounds(text_buffer, text_iter);
#endif
}

// Called after every Triple Click with button 1 or 2
void CtTextView::for_event_after_triple_click_button12(GdkEvent* event)
{
#if GTKMM_MAJOR_VERSION >= 4
    (void)event;
    return;
#else
    if (_pCtConfig->tripleClickParagraph and
        _pCtMainWin->curr_tree_iter().get_node_is_rich_text() and
        get_todo_rotate_time() != event->button.time)
    {
        auto text_buffer = get_buffer();
        int x, y;
        _pTextView->window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, (int)event->button.x, (int)event->button.y, x, y);
        Gtk::TextIter iter_start;
        _pTextView->get_iter_at_location(iter_start, x, y);
        _pCtMainWin->apply_tag_try_automatic_bounds_paragraph(text_buffer, iter_start);
    }
#endif
}

#ifdef MD_AUTO_REPLACEMENT
bool CtTextView::_markdown_filter_active() {
    bool is_active = _pCtConfig->enableMdFormatting;
    if (is_active && !_md_handler) {
        _md_handler = std::make_unique<CtMarkdownFilter>(std::make_unique<CtClipboard>(_pCtMainWin), get_buffer(), _pCtConfig);
    }
    return is_active;
}
#endif // MD_AUTO_REPLACEMENT

void CtTextView::set_buffer(const Glib::RefPtr<Gtk::TextBuffer>& buffer)
{
    // reset the column mode on the previous buffer
    _columnEdit.column_mode_off();

    GtkTextBuffer* pGtkTextBuffer = buffer ? buffer->gobj() : NULL;
    gtk_text_view_set_buffer(GTK_TEXT_VIEW(_pGtkSourceView), pGtkTextBuffer);

#ifdef HAVE_LIBSPELLING
    _libspelling_rebuild_adapter(pGtkTextBuffer);
#endif

#ifdef MD_AUTO_REPLACEMENT
    // Setup the markdown filter for a new buffer
    if (_markdown_filter_active()) _md_handler->buffer(get_buffer());
#endif // MD_AUTO_REPLACEMENT
}

#ifdef HAVE_LIBSPELLING
void CtTextView::_libspelling_rebuild_adapter(GtkTextBuffer* pGtkTextBuffer)
{
    g_clear_object(&_spellingAdapter);
    gtk_text_view_set_extra_menu(GTK_TEXT_VIEW(_pGtkSourceView), nullptr);
    gtk_widget_insert_action_group(GTK_WIDGET(_pGtkSourceView), "spelling", nullptr);

    if (not pGtkTextBuffer or not GTK_SOURCE_IS_BUFFER(pGtkTextBuffer)) {
        return;
    }

    if (not _spellingChecker) {
        _spellingChecker = spelling_checker_get_default();
        if (_spellingChecker) {
            g_object_ref(_spellingChecker);
        }
    }
    if (not _spellingChecker) {
        return;
    }

    if (not _pCtConfig->spellCheckLang.empty()) {
        spelling_checker_set_language(_spellingChecker, _pCtConfig->spellCheckLang.c_str());
    }

    _spellingAdapter = spelling_text_buffer_adapter_new(GTK_SOURCE_BUFFER(pGtkTextBuffer), _spellingChecker);
    if (not _spellingAdapter) {
        return;
    }

    gtk_text_view_set_extra_menu(GTK_TEXT_VIEW(_pGtkSourceView), spelling_text_buffer_adapter_get_menu_model(_spellingAdapter));
    gtk_widget_insert_action_group(GTK_WIDGET(_pGtkSourceView), "spelling", G_ACTION_GROUP(_spellingAdapter));
}
#endif

// Called after every gtk.gdk.BUTTON_PRESS on the SourceView
void CtTextView::for_event_after_button_press(GdkEvent* event)
{
#if GTKMM_MAJOR_VERSION >= 4
    (void)event;
    return;
#else
    auto text_buffer = get_buffer();
    spdlog::debug("for_event_after_button_press: button={} type={} buf_chars={}",
                  event->button.button, (int)event->type, text_buffer->get_char_count());
    if (event->button.button == 1 or event->button.button == 2) {
        int x, y, trailing;
        _pTextView->window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, (int)event->button.x, (int)event->button.y, x, y);
        Gtk::TextIter text_iter;
        _pTextView->get_iter_at_position(text_iter, trailing, x, y); // works better than get_iter_at_location
        spdlog::debug("  coords: event({},{}) -> buffer({},{}) iter_offset={} trailing={}",
                      (int)event->button.x, (int)event->button.y, x, y, text_iter.get_offset(), trailing);
        if (1 == event->button.button) {
            GtkSourceGutter* pGtkSourceGutter = gtk_source_view_get_gutter(_pGtkSourceView, GTK_TEXT_WINDOW_LEFT);
            if (pGtkSourceGutter) {
                GtkSourceView* pGutterGtkSourceView = gtk_source_gutter_get_view(pGtkSourceGutter);
                if (pGutterGtkSourceView) {
                    GdkWindow* pGutterLNWindow = gtk_widget_get_window(GTK_WIDGET(pGutterGtkSourceView));
                    if (pGutterLNWindow and pGutterLNWindow == event->button.window) {
                        // line number click
                        _pCtMainWin->apply_tag_try_automatic_bounds(text_buffer, text_iter);
                        return;
                    }
                }
            }
        }
        // the issue: get_iter_at_position always gives iter, so we have to check if iter is valid
        Gdk::Rectangle iter_rect;
        _pTextView->get_iter_location(text_iter, iter_rect);
        spdlog::debug("  iter_rect: x={} y={} w={} h={} vs buffer_x={}",
                      iter_rect.get_x(), iter_rect.get_y(), iter_rect.get_width(), iter_rect.get_height(), x);
            if ( (iter_rect.get_width() >= 0/*LTR*/ and iter_rect.get_x() <= x and x <= (iter_rect.get_x() + iter_rect.get_width())) or
             (iter_rect.get_width() < 0/*RTL*/ and (iter_rect.get_x() + iter_rect.get_width()) <= x and x <= iter_rect.get_x()) )
        {
            auto tags = text_iter.get_tags();
            spdlog::debug("  iter in range, num_tags={}", tags.size());
            // check whether we are hovering a link
            for (auto& tag : tags) {
                Glib::ustring tag_name = tag->property_name();
                spdlog::debug("  tag: '{}'", tag_name.raw());
                if (str::startswith(tag_name, CtConst::TAG_LINK)) {
                    if (not _pCtConfig->doubleClickLink) {
                        spdlog::debug("  -> calling link_clicked with '{}'", tag_name.substr(5).raw());
                        _pCtMainWin->get_ct_actions()->link_clicked(tag_name.substr(5), event->button.button == 2);
                    }
                    else {
                        spdlog::debug("  -> doubleClickLink is ON, skipping single-click link");
                    }
                    return;
                }
            }
            if (CtList{_pCtConfig, text_buffer}.is_list_todo_beginning(text_iter)) {
                if (_pCtMainWin->get_ct_actions()->_is_curr_node_not_read_only_or_error()) {
                    _pCtMainWin->rotate_todo_status(text_buffer, text_iter.get_offset());
                    _todoRotateTime = event->button.time; // to prevent triple click
                }
            }
        }
        else {
            spdlog::debug("  iter NOT in range — click outside character bounds");
        }
    }
    else if (event->button.button == 3 and not text_buffer->get_has_selection()) {
        int x, y;
        _pTextView->window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, (int)event->button.x, (int)event->button.y, x, y);
        Gtk::TextIter text_iter;
        _pTextView->get_iter_at_location(text_iter, x, y);
        text_buffer->place_cursor(text_iter);
    }
#endif
}

// Called after every gtk.gdk.KEY_PRESS on the SourceView
void CtTextView::for_event_after_key_press(GdkEvent* event, const Glib::ustring& syntaxHighlighting)
{
#if GTKMM_MAJOR_VERSION >= 4
    (void)event;
    (void)syntaxHighlighting;
    return;
#else
    if (_pCtMainWin->curr_tree_iter().get_node_read_only()) {
        return;
    }
    auto text_buffer = get_buffer();
    bool is_code = syntaxHighlighting != CtConst::RICH_TEXT_ID and syntaxHighlighting != CtConst::PLAIN_TEXT_ID and syntaxHighlighting != CtConst::TABLE_CELL_TEXT_ID;

    if (not is_code and
        _pCtConfig->autoSmartQuotes and
        (event->key.keyval == GDK_KEY_quotedbl or event->key.keyval == GDK_KEY_apostrophe))
    {
        Gtk::TextIter iter_insert = text_buffer->get_insert()->get_iter();
        int offset_1 = iter_insert.get_offset()-1;
        if (offset_1 > 0) {
            Glib::ustring  start_char, char_0, char_1;
            if (event->key.keyval == GDK_KEY_quotedbl) {
                start_char = CtConst::CHAR_DQUOTE;
                char_0 = _pCtConfig->chars_smart_dquote[0];
                char_1 = _pCtConfig->chars_smart_dquote[1];
            }
            else {
                start_char = CtConst::CHAR_SQUOTE;
                char_0 = _pCtConfig->chars_smart_squote[0];
                char_1 = _pCtConfig->chars_smart_squote[1];
            }
            Gtk::TextIter iter_start = text_buffer->get_iter_at_offset(offset_1-1);
            int offset_0 = -1;
            while (true) {
                auto curr_char = iter_start.get_char();
                if (curr_char == start_char[0]) {
                    int candidate_offset = iter_start.get_offset();
                    if (not iter_start.backward_char()
                            or iter_start.get_char() == '\n'
                            or iter_start.get_char() == ' '
                            or iter_start.get_char() == '\t')
                        offset_0 = candidate_offset;
                    break;
                }
                if (curr_char == '\n') break;
                if (not iter_start.backward_char()) break;
            }
            if (offset_0 >= 0) {
                replace_text(char_0, offset_0, offset_0+1);
                replace_text(char_1, offset_1, offset_1+1);
            }
        }
    }
    else if (event->key.state & Gdk::SHIFT_MASK) {
        if (GDK_KEY_Return == event->key.keyval or GDK_KEY_KP_Enter == event->key.keyval) {
            Gtk::TextIter iter_insert = text_buffer->get_insert()->get_iter();
            Gtk::TextIter iter_start = iter_insert;
            iter_start.backward_char();
            CtListInfo list_info = CtList{_pCtConfig, text_buffer}.get_paragraph_list_info(iter_start);
            if (list_info) {
                text_buffer->insert(iter_insert, Glib::ustring(3*(1+(size_t)list_info.level), CtConst::CHAR_SPACE[0]));
            }
        }
    }
    else if (GDK_KEY_Return == event->key.keyval or GDK_KEY_KP_Enter == event->key.keyval or GDK_KEY_space == event->key.keyval) {
        Gtk::TextIter iter_insert = text_buffer->get_insert()->get_iter();
        if (syntaxHighlighting == CtConst::RICH_TEXT_ID) {
            Gtk::TextIter iter_end_link = iter_insert;
            iter_end_link.backward_char();
            if (_apply_tag_try_link(iter_end_link, iter_insert.get_offset())) {
                iter_insert = text_buffer->get_insert()->get_iter();
            }
        }
        Gtk::TextIter iter_start = iter_insert;
        if (GDK_KEY_Return == event->key.keyval or GDK_KEY_KP_Enter == event->key.keyval) {
            int cursor_key_press = iter_insert.get_offset();
            //print "cursor_key_press", cursor_key_press
            if (cursor_key_press == _pCtMainWin->cursor_key_press()) {
                // problem of event-after called twice, once before really executing
                return;
            }
            if (not iter_start.backward_char()) return;
            if (iter_start.get_char() != '\n') return;
            if (iter_start.backward_char() and iter_start.get_char() == '\n')
                return; // former was an empty row
            CtListInfo list_info = CtList{_pCtConfig, text_buffer}.get_paragraph_list_info(iter_start);
            if (not list_info) {
                if (_pCtConfig->autoIndent) {
                    iter_start = iter_insert;
                    Glib::ustring former_line_indent = _get_former_line_indentation(iter_start);
                    if (not former_line_indent.empty()) text_buffer->insert_at_cursor(former_line_indent);
                }
                return; // former was not a list
            }
            // possible enter on empty list element
            int insert_offset = iter_insert.get_offset();
            int chars_to_startoffs = 1 + CtList{_pCtConfig, text_buffer}.get_leading_chars_num(list_info.type, list_info.num_seq) + 3*list_info.level;
            if ((insert_offset - list_info.startoffs) == chars_to_startoffs) {
                if (iter_insert.ends_line()) {
                    // enter on empty list element
                    Gtk::TextIter iter_list_quit;
                    if (list_info.level > 0) {
                        list_change_level(iter_insert, list_info, false);
                        iter_insert = text_buffer->get_insert()->get_iter();
                        iter_list_quit = text_buffer->get_iter_at_offset(iter_insert.get_offset()-1);
                    }
                    else {
                        iter_list_quit = text_buffer->get_iter_at_offset(list_info.startoffs);
                    }
                    int quit_offset = iter_list_quit.get_offset();
                    text_buffer->erase(iter_list_quit, iter_insert);
                    if (list_info.type == CtListType::Number and list_info.level == 0) {
                        auto iter_from = text_buffer->get_iter_at_offset(quit_offset);
                        CtList{_pCtConfig, text_buffer}.renumber_following_numbered_items(iter_from, list_info.num_seq, list_info.num_seq + 1, list_info.level);
                    }
                    return;
                }
                // the list element was not empty, this list element should get a new list prefix
                iter_start = iter_insert;
                (void)iter_start.backward_chars(2);
                list_info = CtList{_pCtConfig, text_buffer}.get_paragraph_list_info(iter_start);
            }
            // list new element
            int curr_level = list_info.level;
            Glib::ustring pre_spaces = curr_level ? Glib::ustring((size_t)(3*curr_level), CtConst::CHAR_SPACE[0]) : "";
            if (list_info.type == CtListType::Bullet) {
                text_buffer->insert(iter_insert, pre_spaces+_pCtConfig->charsListbul[(size_t)list_info.aux]+CtConst::CHAR_SPACE);
            }
            else if (list_info.type == CtListType::Todo) {
                text_buffer->insert(iter_insert, pre_spaces+_pCtConfig->charsTodo[0]+CtConst::CHAR_SPACE);
            }
            else {
                int new_num = list_info.num_seq + 1;
                int index = list_info.aux;
                text_buffer->insert(iter_insert, pre_spaces + std::to_string(new_num) + CtConst::CHARS_LISTNUM[(size_t)index] + CtConst::CHAR_SPACE);
                iter_start = text_buffer->get_iter_at_offset(insert_offset);
                CtList{_pCtConfig, text_buffer}.char_iter_forward_to_newline(iter_start);
                CtList{_pCtConfig, text_buffer}.renumber_following_numbered_items(iter_start, new_num + 1, new_num, curr_level);
            }
        }
        else { // keyname == CtConst::STR_KEY_SPACE
            if (not is_code and _pCtConfig->enableSymbolAutoreplace and iter_start.backward_chars(2)) {
                if (iter_start.get_char() == '>' and iter_start.backward_char()) {
                    if (iter_start.get_line_offset() == 0) {
                        // at line start
                        if (iter_start.get_char() == '<') {
                            // "<> " becoming "◇ "
                            _special_char_replace(CtConst::CHARS_LISTBUL_DEFAULT[1], iter_start, iter_insert);
                        }
                        else if (iter_start.get_char() == '-') {
                            // "-> " becoming "→ "
                            _special_char_replace(CtConst::CHARS_LISTBUL_DEFAULT[4], iter_start, iter_insert);
                        }
                        else if (iter_start.get_char() == '=') {
                            // "=> " becoming "⇒ "
                            _special_char_replace(CtConst::CHARS_LISTBUL_DEFAULT[5], iter_start, iter_insert);
                        }
                    }
                    else if (iter_start.get_char() == '-' and iter_start.backward_char()) {
                        if (iter_start.get_char() == '<') {
                            // "<-> " becoming "↔ "
                            _special_char_replace(CtConst::SPECIAL_CHAR_ARROW_DOUBLE[0], iter_start, iter_insert);
                        }
                        else if (iter_start.get_char() == '-') {
                            // "--> " becoming "→ "
                            _special_char_replace(CtConst::SPECIAL_CHAR_ARROW_RIGHT[0], iter_start, iter_insert);
                        }
                    }
                    else if (iter_start.get_char() == '=' and iter_start.backward_char()) {
                        if (iter_start.get_char() == '<') {
                            // "<=> " becoming "⇔ "
                            _special_char_replace(CtConst::SPECIAL_CHAR_ARROW_DOUBLE2[0], iter_start, iter_insert);
                        }
                        else if (iter_start.get_char() == '=') {
                            // "==> " becoming "⇒ "
                            _special_char_replace(CtConst::SPECIAL_CHAR_ARROW_RIGHT2[0], iter_start, iter_insert);
                        }
                    }
                }
                else if (iter_start.get_char() == '-' and iter_start.backward_char()
                        and iter_start.get_char() == '-' and iter_start.backward_char()
                        and iter_start.get_char() == '<')
                {
                        // "<-- " becoming "← "
                        _special_char_replace(CtConst::SPECIAL_CHAR_ARROW_LEFT[0], iter_start, iter_insert);
                }
                else if (iter_start.get_char() == '=' and iter_start.backward_char()
                        and iter_start.get_char() == '=' and iter_start.backward_char()
                        and iter_start.get_char() == '<')
                {
                        // "<== " becoming "⇐ "
                        _special_char_replace(CtConst::SPECIAL_CHAR_ARROW_LEFT2[0], iter_start, iter_insert);
                }
                else if (iter_start.get_char() == ')' and iter_start.backward_char()) {
                    if (g_unichar_tolower(iter_start.get_char()) == 'c' and iter_start.backward_char()
                       and iter_start.get_char() == '(')
                    {
                        // "(c) " becoming "© "
                        _special_char_replace(CtConst::SPECIAL_CHAR_COPYRIGHT[0], iter_start, iter_insert);
                    }
                    else if (g_unichar_tolower(iter_start.get_char()) == 'r' and iter_start.backward_char()
                            and iter_start.get_char() == '(')
                    {
                        // "(r) " becoming "® "
                        _special_char_replace(CtConst::SPECIAL_CHAR_REGISTERED_TRADEMARK[0], iter_start, iter_insert);
                    }
                    else if (g_unichar_tolower(iter_start.get_char()) == 'm' and iter_start.backward_char()
                            and g_unichar_tolower(iter_start.get_char()) == 't' and iter_start.backward_char()
                            and iter_start.get_char() == '(')
                    {
                        // "(tm) " becoming "™ "
                        _special_char_replace(CtConst::SPECIAL_CHAR_UNREGISTERED_TRADEMARK[0], iter_start, iter_insert);
                    }
                }
                else if (iter_start.get_char() == '*' and iter_start.get_line_offset() == 0) {
                    // "* " becoming "• " at line start
                    _special_char_replace(CtConst::CHARS_LISTBUL_DEFAULT[0], iter_start, iter_insert);
                }
                else if (iter_start.get_char() == ']' and iter_start.backward_char()) {
                    if (iter_start.get_line_offset() == 0 and iter_start.get_char() == '[') {
                        // "[] " becoming "☐ " at line start
                        _special_char_replace(_pCtConfig->charsTodo[0], iter_start, iter_insert);
                    }
                }
                else if (iter_start.get_char() == ':' and iter_start.backward_char()) {
                    if (iter_start.get_line_offset() == 0 and iter_start.get_char() == ':') {
                        // ":: " becoming "▪ " at line start
                        _special_char_replace(CtConst::CHARS_LISTBUL_DEFAULT[2], iter_start, iter_insert);
                    }
                }
            }
        }
    }
#endif
}

// Looks at all tags covering the position (x, y) in the text view
// and if one of them is a link, change the cursor to the HAND2 cursor
void CtTextView::cursor_and_tooltips_handler(int x, int y)
{
    int hovering_link_iter_offset = -1;
    Glib::ustring tooltip;
    Gtk::TextIter text_iter;

    int trailing;
    _pTextView->get_iter_at_position(text_iter, trailing, x, y); // works better than get_iter_at_location though has an issue

    // the issue: get_iter_at_position always gives iter, so we have to check if iter is valid
    Gdk::Rectangle iter_rect;
    _pTextView->get_iter_location(text_iter, iter_rect);
    if ( (iter_rect.get_width() >= 0/*LTR*/ and iter_rect.get_x() <= x and x <= (iter_rect.get_x() + iter_rect.get_width())) or
         (iter_rect.get_width() < 0/*RTL*/ and (iter_rect.get_x() + iter_rect.get_width()) <= x and x <= iter_rect.get_x()) )
    {
        if (CtList{_pCtConfig, get_buffer()}.is_list_todo_beginning(text_iter)) {
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
            _pTextView->get_window(Gtk::TEXT_WINDOW_TEXT)->set_cursor(Gdk::Cursor::create(_pTextView->get_display(), Gdk::HAND2)); // Gdk::X_CURSOR doesn't work on Win
#endif
            _pTextView->set_tooltip_text("");
            return;
        }
        auto tags = text_iter.get_tags();
        bool find_link = false;
        for (auto tag : tags) {
            Glib::ustring tag_name = tag->property_name();
            if (str::startswith(tag_name, CtConst::TAG_LINK)) {
                find_link = true;
                hovering_link_iter_offset = text_iter.get_offset();
                tooltip = _pCtMainWin->sourceview_hovering_link_get_tooltip(tag_name.substr(5));
                break;
            }
        }
        if (not find_link) {
            Gtk::TextIter iter_anchor = text_iter;
            CtTreeIter ct_tree_iter = _pCtMainWin->curr_tree_iter();
            for (int i : {0, 1}) {
                if (i == 1) iter_anchor.backward_char();
                std::list<CtAnchoredWidget*> widgets = ct_tree_iter.get_anchored_widgets(iter_anchor.get_offset(), iter_anchor.get_offset());
                if (not widgets.empty()) {
                    const CtAnchoredWidget* pCtAnchoredWidget = widgets.front();
                    if (auto pImage = dynamic_cast<const CtImagePng*>(pCtAnchoredWidget)) {
                        if (not pImage->get_link().empty()) {
                            hovering_link_iter_offset = text_iter.get_offset();
                            tooltip = _pCtMainWin->sourceview_hovering_link_get_tooltip(pImage->get_link());
                            break;
                        }
                    }
                    else if (auto pImage = dynamic_cast<const CtImageAnchor*>(pCtAnchoredWidget)) {
                        if (0 != CtStrUtil::is_header_anchor_name(pImage->get_anchor_name())) {
                            hovering_link_iter_offset = text_iter.get_offset();
                            tooltip = pImage->get_anchor_name();
                            break;
                        }
                    }
                }
            }
        }
    }

    if (_pCtMainWin->hovering_link_iter_offset() != hovering_link_iter_offset) {
        _pCtMainWin->hovering_link_iter_offset() = hovering_link_iter_offset;
    }
    if (_pCtMainWin->hovering_link_iter_offset() >= 0) {
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        _pTextView->get_window(Gtk::TEXT_WINDOW_TEXT)->set_cursor(Gdk::Cursor::create(_pTextView->get_display(), Gdk::HAND2));
#endif
        if (tooltip.size() > (size_t)CtConst::MAX_TOOLTIP_LINK_CHARS) {
            tooltip = tooltip.substr(0, (size_t)CtConst::MAX_TOOLTIP_LINK_CHARS) + "...";
        }
        _pTextView->set_tooltip_text(tooltip);
    }
    else {
        cursor_and_tooltips_reset();
    }
}

void CtTextView::cursor_and_tooltips_reset()
{
    _pCtMainWin->hovering_link_iter_offset() = -1;
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    auto pWindow = _pTextView->get_window(Gtk::TEXT_WINDOW_TEXT);
    if (pWindow) {
        pWindow->set_cursor(Gdk::Cursor::create(_pTextView->get_display(), Gdk::XTERM));
    }
#endif
    _pTextView->set_tooltip_text("");
}

// Increase or Decrease Text Font
void CtTextView::zoom_text(const std::optional<bool> is_increase, const std::string& syntaxHighlighting)
{
#if GTKMM_MAJOR_VERSION >= 4
    (void)is_increase;
    (void)syntaxHighlighting;
    return;
#else
    // Step in pt per click. 0.5 pt gives finer-grained scaling than the old
    // 1 pt step (smoother proportional zoom, finer match against ceil-rounded
    // cell widths) at the cost of needing 2x clicks per integer pt change.
    constexpr double ZOOM_STEP_PT = 0.5;
    // Floor zoom at 10% of the reset (unzoomed) font size. Below that the
    // text is unreadable and tables/codeboxes degrade visibly (border widths,
    // scrollbar gutters etc. don't scale with zoom).
    constexpr double ZOOM_OUT_MIN_RATIO = 0.10;

    Glib::RefPtr<Gtk::StyleContext> pContext = _pTextView->get_style_context();
    const Pango::FontDescription fontDesc = pContext->get_font(pContext->get_state());
    const double size_pre = (double)fontDesc.get_size() / (double)Pango::SCALE;
    const bool is_rt = syntaxHighlighting == CtConst::RICH_TEXT_ID or syntaxHighlighting == CtConst::TABLE_CELL_TEXT_ID;
    const bool is_rt_ms_dedic = is_rt and _pCtConfig->msDedicatedFont and not _pCtConfig->monospaceFont.empty();
    const bool is_pt = syntaxHighlighting == CtConst::PLAIN_TEXT_ID;
    double size_ms_pre = 0.0;
    if (is_rt_ms_dedic) {
        size_ms_pre = CtFontUtil::get_font_size_d(_pCtConfig->monospaceFont);
    }
    double size_new = 0.0;
    double size_ms_new = 0.0;
    if (is_increase.has_value()) {
        const double step = is_increase.value() ? ZOOM_STEP_PT : -ZOOM_STEP_PT;
        // Pick the reset size that gates this zoom direction so the floor is
        // measured against the correct unzoomed reference for this syntax.
        int resetForFloor = 0;
        if (is_rt) {
            if (0 == _pCtConfig->rtResetFontSize) {
                _pCtConfig->rtResetFontSize = (int)std::round(size_pre);
                spdlog::debug("{} rt set reset to {}", __FUNCTION__, _pCtConfig->rtResetFontSize);
            }
            if (is_rt_ms_dedic) {
                if (0 == _pCtConfig->msResetFontSize) {
                    _pCtConfig->msResetFontSize = (int)std::round(size_ms_pre);
                    spdlog::debug("{} ms set reset to {}", __FUNCTION__, _pCtConfig->msResetFontSize);
                }
                size_ms_new = size_ms_pre + step;
            }
            resetForFloor = _pCtConfig->rtResetFontSize;
        }
        else if (is_pt) {
            if (0 == _pCtConfig->ptResetFontSize) {
                _pCtConfig->ptResetFontSize = (int)std::round(size_pre);
                spdlog::debug("{} pt set reset to {}", __FUNCTION__, _pCtConfig->ptResetFontSize);
            }
            resetForFloor = _pCtConfig->ptResetFontSize;
        }
        else {
            if (0 == _pCtConfig->codeResetFontSize) {
                _pCtConfig->codeResetFontSize = (int)std::round(size_pre);
                spdlog::debug("{} code set reset to {}", __FUNCTION__, _pCtConfig->codeResetFontSize);
            }
            resetForFloor = _pCtConfig->codeResetFontSize;
        }
        size_new = size_pre + step;
        // Zoom-out floor: refuse to drop below ZOOM_OUT_MIN_RATIO of the
        // unzoomed size. Zoom-in is unbounded.
        if (not is_increase.value() and resetForFloor > 0) {
            const double minAllowed = ZOOM_OUT_MIN_RATIO * resetForFloor;
            if (size_new < minAllowed) {
                spdlog::debug("{} zoom-out floor reached ({:.2f} < {:.2f}); ignoring",
                              __FUNCTION__, size_new, minAllowed);
                return;
            }
        }
    }
    else {
        // it's a reset
        if (is_rt) {
            if (0 == _pCtConfig->rtResetFontSize || size_pre == _pCtConfig->rtResetFontSize) {
                spdlog::debug("{} rt reset not necessary", __FUNCTION__);
            }
            else {
                size_new = _pCtConfig->rtResetFontSize;
            }
            if (is_rt_ms_dedic) {
                if (0 == _pCtConfig->msResetFontSize || size_ms_pre == _pCtConfig->msResetFontSize) {
                    spdlog::debug("{} ms reset not necessary", __FUNCTION__);
                }
                else {
                    size_ms_new = _pCtConfig->msResetFontSize;
                }
            }
        }
        else if (is_pt) {
            if (0 == _pCtConfig->ptResetFontSize || size_pre == _pCtConfig->ptResetFontSize) {
                spdlog::debug("{} pt reset not necessary", __FUNCTION__);
            }
            else {
                size_new = _pCtConfig->ptResetFontSize;
            }
        }
        else {
            if (0 == _pCtConfig->codeResetFontSize || size_pre == _pCtConfig->codeResetFontSize) {
                spdlog::debug("{} code reset not necessary", __FUNCTION__);
            }
            else {
                size_new = _pCtConfig->codeResetFontSize;
            }
        }
    }
    if (size_new > 0.0) {
        if (is_rt) {
            _pCtConfig->rtFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(_pCtConfig->rtFont), size_new);
            if (size_ms_new > 0.0) {
                _pCtConfig->monospaceFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(_pCtConfig->monospaceFont), size_ms_new);
                if (auto tag = get_buffer()->get_tag_table()->lookup(CtConst::TAG_ID_MONOSPACE)) {
                    tag->property_font() = _pCtConfig->monospaceFont;
                }
            }
        }
        else if (is_pt) {
            _pCtConfig->ptFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(_pCtConfig->ptFont), size_new);
        }
        else {
            _pCtConfig->codeFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(_pCtConfig->codeFont), size_new);
        }
#if GTKMM_MAJOR_VERSION >= 4
        _pCtMainWin->signal_app_apply_for_each_window->emit([](CtMainWin* win) { win->update_theme(); });
#else
        _pCtMainWin->signal_app_apply_for_each_window([](CtMainWin* win) { win->update_theme(); });
#endif
        if (is_rt) {
            const int resetSize = _pCtConfig->rtResetFontSize;
            const double scaleFactor = (resetSize > 0) ? size_new / resetSize : 1.0;
            for (auto* widget : _pCtMainWin->curr_tree_iter().get_anchored_widgets_fast()) {
                const auto wtype = widget->get_type();
                if (wtype == CtAnchWidgType::ImagePng or wtype == CtAnchWidgType::ImageLatex) {
                    static_cast<CtImage*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::CodeBox) {
                    static_cast<CtCodebox*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::TableHeavy) {
                    static_cast<CtTableHeavy*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::TableLight) {
                    static_cast<CtTableLight*>(widget)->apply_zoom(scaleFactor);
                }
                else if (wtype == CtAnchWidgType::TableRich) {
                    auto* pTable = static_cast<CtTableRich*>(widget);
                    pTable->apply_zoom(scaleFactor);
                    for (size_t r = 0; r < pTable->get_num_rows(); ++r) {
                        for (size_t c = 0; c < pTable->get_num_columns(); ++c) {
                            for (auto* emb : pTable->getRichCell(r, c)->getEmbeddedWidgets()) {
                                const auto embType = emb->get_type();
                                if (embType == CtAnchWidgType::ImagePng or embType == CtAnchWidgType::ImageLatex) {
                                    static_cast<CtImage*>(emb)->apply_zoom(scaleFactor);
                                }
                            }
                        }
                    }
                }
            }
        }
        _pCtMainWin->update_node_zoom_label();
    }
#endif
}

void CtTextView::set_spell_check(bool allow_on)
{
#ifdef HAVE_GSPELL
    auto gtk_view = GTK_TEXT_VIEW(gobj());
    auto gtk_buffer = gtk_text_view_get_buffer(gtk_view);
    auto gspell_buffer = gspell_text_buffer_get_from_gtk_text_buffer(gtk_buffer);

    auto gspell_checker = _get_spell_checker(_pCtConfig->spellCheckLang);
    auto old_gspell_checker = gspell_text_buffer_get_spell_checker(gspell_buffer);
    if (gspell_checker != old_gspell_checker) {
        gspell_text_buffer_set_spell_checker(gspell_buffer, gspell_checker);
        // g_object_unref (gspell_checker); no need to unref because we keep it global
    }
    auto gspell_view = gspell_text_view_get_from_gtk_text_view(gtk_view);
    gspell_text_view_set_inline_spell_checking(gspell_view, allow_on && _pCtConfig->enableSpellCheck);
    gspell_text_view_set_enable_language_menu(gspell_view, false);
#elif defined(HAVE_LIBSPELLING)
    auto gtk_view = GTK_TEXT_VIEW(gobj());
    auto gtk_buffer = gtk_text_view_get_buffer(gtk_view);
    if (not _spellingAdapter and gtk_buffer) {
        _libspelling_rebuild_adapter(gtk_buffer);
    }
    if (not _spellingAdapter) {
        _pCtConfig->enableSpellCheck = false;
        return;
    }
    if (not _pCtConfig->spellCheckLang.empty()) {
        spelling_text_buffer_adapter_set_language(_spellingAdapter, _pCtConfig->spellCheckLang.c_str());
    }
    spelling_text_buffer_adapter_set_enabled(_spellingAdapter, allow_on && _pCtConfig->enableSpellCheck);
#else
    (void)allow_on;
    _pCtConfig->enableSpellCheck = false;
#endif
}

void CtTextView::synch_spell_check_change_from_gspell_right_click_menu()
{
#ifdef HAVE_GSPELL
    auto gtk_view = GTK_TEXT_VIEW(gobj());
    auto gtk_buffer = gtk_text_view_get_buffer(gtk_view);
    if (not _pCtConfig->enableSpellCheck) {
        return;
    }
    auto gspell_buffer = gspell_text_buffer_get_from_gtk_text_buffer(gtk_buffer);
    auto gspell_checker = gspell_text_buffer_get_spell_checker(gspell_buffer);
    const GspellLanguage* pGspellLang = gspell_checker_get_language(gspell_checker);
    if (not pGspellLang) {
        return;
    }
    const std::string currSpellCheckLang = gspell_language_get_code(pGspellLang);
    if (currSpellCheckLang != _pCtConfig->spellCheckLang) {
        _pCtConfig->spellCheckLang = currSpellCheckLang;
    }
#elif defined(HAVE_LIBSPELLING)
    if (not _pCtConfig->enableSpellCheck or not _spellingAdapter) {
        return;
    }
    const char* pCurrSpellCheckLang = spelling_text_buffer_adapter_get_language(_spellingAdapter);
    if (pCurrSpellCheckLang and *pCurrSpellCheckLang and pCurrSpellCheckLang != _pCtConfig->spellCheckLang) {
        _pCtConfig->spellCheckLang = pCurrSpellCheckLang;
    }
#endif
}

// True when this is the text of the rich table cell in use
bool CtTextView::_is_rich_cell_in_use()
{
    auto pBridge = _pCtMainWin->get_command_bridge();
    return pBridge and pBridge->isActive() and pBridge->isTrackingRichCell() and
           pBridge->getActiveRichCellBuffer() == get_buffer();
}

void CtTextView::_apply_link(const Gtk::TextIter& iter_start, const Gtk::TextIter& iter_end, const Glib::ustring& property_value)
{
    if (_is_rich_cell_in_use()) {
        auto pBridge = _pCtMainWin->get_command_bridge();
        pBridge->flushRichCellSession(); // the text typed before is its own undo step
        pBridge->cancelRichCellSession();
    }
    // the text has to be given: without it the link goes to the page, also when this is a cell
    _pCtMainWin->get_ct_actions()->apply_tag(CtConst::TAG_LINK, property_value, iter_start, iter_end, get_buffer());
}

// Try and apply link to previous word (after space or newline)
bool CtTextView::_apply_tag_try_link(Gtk::TextIter iter_end, int offset_cursor)
{
    char dropped_end_char = '\0';
    if (iter_end.backward_char()) {
        switch (iter_end.get_char()) {
            case ',': case ';': case '.': {
                // do not restore/drop latest char
            } break;
            case ')': case '}': {
                // do not restore/drop latest char
                dropped_end_char = iter_end.get_char();
            } break;
            case ']': {
                // we can drop only if not two subsequent ]] which is a special case
                if (iter_end.backward_char()) {
                    if (iter_end.get_char() == ']') {
                        iter_end.forward_chars(2); // restore
                    }
                    else {
                        iter_end.forward_char(); // do not restore/drop latest char
                        dropped_end_char = ']';
                    }
                }
            } break;
            default: {
                iter_end.forward_char(); // restore
            } break;
        }
    }
    // Apply Link to Node Tag if the text is a node name
    auto apply_tag_try_node_name = [this](Gtk::TextIter iter_start, Gtk::TextIter iter_end){
        Glib::ustring node_name = get_buffer()->get_text(iter_start, iter_end);
        CtTreeIter node_dest = _pCtMainWin->get_tree_store().get_node_from_node_name(node_name);
        if (node_dest) {
            get_buffer()->select_range(iter_start, iter_end);
            Glib::ustring property_value = std::string{CtConst::LINK_TYPE_NODE} + CtConst::CHAR_SPACE + std::to_string(node_dest.get_node_id());
            _apply_link(iter_start, iter_end, property_value);
            return true;
        }
        return false;
    };

    bool tag_applied = false;
    Gtk::TextIter iter_start = iter_end;
    if (iter_start.backward_char() and iter_start.get_char() == ']' and
        iter_start.backward_char() and iter_start.get_char() == ']')
    {
        int curr_state = 0;
        while (iter_start.backward_char()) {
            auto curr_char = iter_start.get_char();
            if (curr_char == '\n') {
                break; // fail
            }
            if (curr_char == '[') {
                if (curr_state == 0) {
                    curr_state = 1;
                }
                else {
                    curr_state = 2;
                    break; // success
                }
            }
            else if (1 == curr_state) {
                break; // fail
            }
        }
        if (curr_state == 2) {
            int start_offset = iter_start.get_offset()+2;
            int end_offset = iter_end.get_offset()-2;
            if (not _has_other_link(get_buffer()->get_iter_at_offset(start_offset), get_buffer()->get_iter_at_offset(end_offset)) and
                apply_tag_try_node_name(get_buffer()->get_iter_at_offset(start_offset), get_buffer()->get_iter_at_offset(end_offset)))
            {
                tag_applied = true;
                get_buffer()->erase(get_buffer()->get_iter_at_offset(end_offset), get_buffer()->get_iter_at_offset(end_offset+2));
                get_buffer()->erase(get_buffer()->get_iter_at_offset(start_offset-2), get_buffer()->get_iter_at_offset(start_offset));
                if (offset_cursor != -1) {
                    offset_cursor -= 4;
                }
            }
        }
    }
    else {
        iter_start = iter_end;
        while (iter_start.backward_char()) {
            auto curr_char = iter_start.get_char();
            if (curr_char == ' ' or curr_char == '\n' or curr_char == '\r' or curr_char == '\t') {
                iter_start.forward_char();
                switch (iter_start.get_char()) {
                    case '(': case '{': case '[': {
                        iter_start.forward_char(); // drop first char
                    } break;
                    default: break; // switch
                }
                break; // while
            }
        }
        int num_chars = iter_end.get_offset() - iter_start.get_offset();
        if (_pCtConfig->urlAutoLink and num_chars > 4 and CtTextIterUtil::startswith_any(iter_start, CtConst::WEB_LINK_STARTERS)) {
            if (_has_other_link(iter_start, iter_end)) return false;
            if ('\0' != dropped_end_char) {
                auto f_moreOpenThanClose = [&](const gunichar openChar, const gunichar closeChar)->bool{
                    const Glib::ustring linkStr = get_buffer()->get_text(iter_start, iter_end);
                    int numOpen{0};
                    for (const auto& currChar : linkStr) {
                        if (currChar == openChar) ++numOpen;
                    }
                    if (numOpen > 0) {
                        int numClose{0};
                        for (const auto& currChar : linkStr) {
                            if (currChar == closeChar) ++numClose;
                        }
                        return numOpen > numClose;
                    }
                    return false;
                };
                bool restoreClose{false};
                switch (dropped_end_char) {
                    case ')': restoreClose = f_moreOpenThanClose('(', ')'); break;
                    case ']': restoreClose = f_moreOpenThanClose('[', ']'); break;
                    case '}': restoreClose = f_moreOpenThanClose('{', '}'); break;
                    default: break;
                }
                if (restoreClose) iter_end.forward_char(); // last char was not to be dropped
            }
            get_buffer()->select_range(iter_start, iter_end);
            Glib::ustring link_url = get_buffer()->get_text(iter_start, iter_end);
            if (not str::startswith_url(link_url.c_str())) {
                link_url = "http://" + link_url;
            }
            Glib::ustring property_value = CtConst::LINK_TYPE_WEBS + CtConst::CHAR_SPACE + link_url;
            _apply_link(iter_start, iter_end, property_value);
            tag_applied = true;
        }
        else if (_pCtConfig->camelCaseAutoLink and num_chars > 2 and CtTextIterUtil::get_is_camel_case(iter_start, num_chars)) {
            if (not _has_other_link(iter_start, iter_end) and apply_tag_try_node_name(iter_start, iter_end)) {
                tag_applied = true;
            }
        }
    }
    if (tag_applied and offset_cursor != -1) {
        get_buffer()->place_cursor(get_buffer()->get_iter_at_offset(offset_cursor));
    }
    if (tag_applied and _is_rich_cell_in_use()) {
        _pCtMainWin->get_command_bridge()->commitRichCellFormatChange("Insert link");
    }
    return tag_applied;
}

// A link that goes to something else than its text says keeps its address
bool CtTextView::_has_other_link(Gtk::TextIter iter, const Gtk::TextIter& iter_end) const
{
    while (iter < iter_end) {
        const std::optional<Glib::ustring> link = CtTextIterUtil::iter_get_tag_startingwith(iter, CtConst::TAG_LINK);
        const Gtk::TextIter iter_start = iter;
        while (iter < iter_end and link == CtTextIterUtil::iter_get_tag_startingwith(iter, CtConst::TAG_LINK)) {
            if (not iter.forward_char()) break;
        }
        if (link) {
            const Glib::ustring text = iter_start.get_text(iter);
            const Glib::ustring of_text = CtConst::LINK_TYPE_WEBS + CtConst::CHAR_SPACE + (str::startswith_url(text.c_str()) ? text : "http://" + text);
            if (link->substr(5) != of_text) return true;
        }
        if (iter.is_end()) break;
    }
    return false;
}

// Returns the indentation of the former paragraph or empty string
Glib::ustring CtTextView::_get_former_line_indentation(Gtk::TextIter iter_start)
{
    if (not iter_start.backward_chars(2) or iter_start.get_char() == '\n') return "";
    bool buffer_start = false;
    while (true) {
        if (iter_start.get_char() == '\n') {
            break; // we got the previous paragraph start
        }
        else if (not iter_start.backward_char()) {
            buffer_start = true;
            break; // we reached the buffer start
        }
    }
    if (not buffer_start) {
        iter_start.forward_char();
    }
    if (iter_start.get_char() == ' ') {
        size_t num_spaces = 1;
        while (iter_start.forward_char() and iter_start.get_char() == ' ') {
            num_spaces += 1;
        }
        return Glib::ustring{num_spaces, CtConst::CHAR_SPACE[0]};
    }
    if (iter_start.get_char() == '\t') {
        size_t num_tabs = 1;
        while (iter_start.forward_char() and iter_start.get_char() == '\t') {
            num_tabs += 1;
        }
        return Glib::ustring{num_tabs, CtConst::CHAR_TAB[0]};
    }
    return "";
}

// A special char replacement is triggered
void CtTextView::_special_char_replace(gunichar special_char, Gtk::TextIter iter_start, Gtk::TextIter iter_insert)
{
    get_buffer()->erase(iter_start, iter_insert);
    get_buffer()->insert_at_cursor(Glib::ustring(1, special_char) + CtConst::CHAR_SPACE);
}

void CtTextView::_special_char_replace(Glib::ustring special_char, Gtk::TextIter iter_start, Gtk::TextIter iter_end)
{
    get_buffer()->erase(iter_start, iter_end);
    get_buffer()->insert_at_cursor(special_char + CtConst::CHAR_SPACE);
}

#ifdef HAVE_GSPELL
/*static*/GspellChecker* CtTextView::_get_spell_checker(const std::string& lang)
{
    auto it = _static_spell_checkers.find(lang);
    if (it != _static_spell_checkers.end()) {
        return it->second;
    }
    auto gspell_checker = gspell_checker_new (NULL);
    if (const GspellLanguage * glang = gspell_language_lookup(lang.c_str())) {
        gspell_checker_set_language(gspell_checker, glang);
    }
    _static_spell_checkers[lang] = gspell_checker;
    return gspell_checker;
}
#endif

// GTK3 Drag & Drop implementation
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtTextView::_on_drag_drop(const Glib::RefPtr<Gdk::DragContext>& context, int, int, guint time)
{
    context->drop_finish(true, time);
    return true;
}

void CtTextView::_on_drag_data_received(const Glib::RefPtr<Gdk::DragContext>& pContext,
                                        int x,
                                        int y,
                                        const Gtk::SelectionData& selection_data,
                                        guint /*info*/,
                                        guint time)
{
    if (this == &_pCtMainWin->get_text_view()) _pCtMainWin->get_command_bridge()->recordPage();
    const Gdk::DragAction dragAction = pContext->get_selected_action();
    auto text_buffer = get_buffer();

    int xb, yb;
    _pTextView->window_to_buffer_coords(Gtk::TEXT_WINDOW_WIDGET, x, y, xb, yb);
    Gtk::TextIter drop_iter;
    int trailing;
    _pTextView->get_iter_at_position(drop_iter, trailing, xb, yb);
    if (trailing > 0) {
        drop_iter.forward_char();
    }

    spdlog::debug("targets: {}", str::join(pContext->list_targets(), ", "));

    GtkWidget* const pSourceWidget = gtk_drag_get_source_widget(pContext->gobj());
    const auto itSource = std::find_if(_views.begin(), _views.end(), [pSourceWidget](CtTextView* pView) {
        return pSourceWidget and static_cast<gpointer>(pSourceWidget) == static_cast<gpointer>(pView->gobj());
    });
    if (_views.end() != itSource and (*itSource)->_is_internal_drag and vec::exists(pContext->list_targets(), CtConst::TARGET_GTK_TEXT_BUFFER_CONTENTS)) {
        const bool is_dropped = drop_text(**itSource, drop_iter.get_offset(), dragAction == Gdk::ACTION_MOVE);
        // what has to go from its old place is gone already
        pContext->drag_finish(is_dropped, false, time);
        g_signal_stop_emission_by_name(G_OBJECT(gobj()), "drag-data-received");
    }
    else if (vec::exists(pContext->list_targets(), CtConst::TARGET_URI_LIST)) {
        text_buffer->place_cursor(drop_iter);
        CtClipboard{_pCtMainWin}.on_received_to_uri_list(selection_data, _pTextView, false/*forcePlain*/, true/*fromDragNDrop*/);
        pContext->drag_finish(true, false, time);
        g_signal_stop_emission_by_name(G_OBJECT(gobj()), "drag-data-received");
    }
}

// The selected text of a page or of a cell goes to another place, with its objects, as one step for the undo.
// Nothing goes from its old place before it is in the new one
bool CtTextView::drop_text(CtTextView& source, const int offset, bool is_move)
{
    const int source_start = source._drag_start_offset, source_end = source._drag_end_offset;
    const bool is_here = &source == this;
    if (not _pTextView->get_editable() or source_start >= source_end or (is_here and offset >= source_start and offset <= source_end)) return false;
    if (source._pCtMainWin != _pCtMainWin or not source.mm().get_editable()) is_move = false;

    // the cell that a text belongs to, none for a page or a code box
    const auto f_cell = [](CtTextView& view) -> CtRichCell* {
        const CtTreeIter treeIter = view._pCtMainWin->curr_tree_iter();
        if (not treeIter) return nullptr;
        for (CtAnchoredWidget* pWidget : treeIter.get_anchored_widgets_fast()) {
            auto pTable = dynamic_cast<CtTableRich*>(pWidget);
            if (not pTable) continue;
            for (size_t r = 0; r < pTable->get_num_rows(); ++r) {
                for (size_t c = 0; c < pTable->get_num_columns(); ++c) {
                    CtRichCell* const pCell = pTable->getRichCell(r, c);
                    if (&pCell->get_text_view() == &view) return pCell;
                }
            }
        }
        return nullptr;
    };
    CtRichCell* const pSourceCell = f_cell(source);
    CtRichCell* const pCell = f_cell(*this);
    const bool is_source_rich = pSourceCell or &source == &source._pCtMainWin->get_text_view();
    const bool is_rich = pCell or this == &_pCtMainWin->get_text_view();

    const CtTreeIter source_iter = source._pCtMainWin->curr_tree_iter();
    const auto source_buffer = source.get_buffer(), text_buffer = get_buffer();
    std::list<CtAnchoredWidget*> sourceWidgets;
    if (pSourceCell) sourceWidgets = pSourceCell->getEmbeddedWidgets();
    const auto f_source_iter = [&](const int source_offset) { return source_buffer->get_iter_at_offset(source_offset); };
    bool has_objects{false}, has_table{false}, has_codebox{false};
    if (is_source_rich) {
        for (CtAnchoredWidget* pWidget : pSourceCell ? sourceWidgets : source_iter.get_anchored_widgets(source_start, source_end - 1)) {
            const int widget_offset = source_buffer->get_iter_at_child_anchor(pWidget->getTextChildAnchor()).get_offset();
            if (widget_offset < source_start or widget_offset >= source_end) continue;
            has_objects = true;
            if (dynamic_cast<CtTableCommon*>(pWidget)) has_table = true;
            if (CtAnchWidgType::CodeBox == pWidget->get_type()) has_codebox = true;
        }
    }
    if (pCell and (has_table or has_codebox)) {
        CtDialogs::info_dialog(has_table ? _("Inserting a Table inside a Rich Table Cell is not supported.") :
                                           _("Inserting a CodeBox inside a Rich Table Cell is not supported."), *_pCtMainWin);
        return false;
    }
    if (not is_rich and has_objects) is_move = false; // only the text arrives

    CtClipboard clipboard{_pCtMainWin};
    Glib::ustring rich_text;
    if (is_source_rich and is_rich) {
        rich_text = CtClipboard{source._pCtMainWin}.rich_text_get_from_text_buffer_selection(source_iter, source_buffer, f_source_iter(source_start), f_source_iter(source_end),
                                                                                             'n', false, pSourceCell ? &sourceWidgets : nullptr);
    }
    const Glib::ustring plain_text = source_buffer->get_text(f_source_iter(source_start), f_source_iter(source_end));

    CtCommandBridge* const pBridge = _pCtMainWin->get_command_bridge();
    const gint64 node_id = _pCtMainWin->curr_tree_iter().get_node_id();
    pBridge->recordPage();
    // the page with its cells before and after. This ends the edit of a cell too
    pBridge->beginPaste(node_id, true/*useSnapshotPath*/);
    const auto mark_start = source_buffer->create_mark(f_source_iter(source_start), false/*left_gravity*/);
    const auto mark_end = source_buffer->create_mark(f_source_iter(source_end), true/*left_gravity*/);
    text_buffer->place_cursor(text_buffer->get_iter_at_offset(offset));
    bool is_dropped{true};
    if (rich_text.empty()) {
        text_buffer->insert_at_cursor(plain_text);
    }
    else {
        try {
            std::list<CtAnchoredWidget*> new_widgets;
            clipboard.from_xml_string_to_buffer(text_buffer, rich_text, nullptr, pCell ? &new_widgets : nullptr);
            for (CtAnchoredWidget* pWidget : new_widgets) pCell->addEmbeddedWidget(pWidget);
        }
        catch (const std::exception& e) {
            spdlog::error("{}: {}", __FUNCTION__, e.what());
            is_dropped = false;
        }
    }
    if (is_dropped and is_move) source_buffer->erase(mark_start->get_iter(), mark_end->get_iter());
    source_buffer->delete_mark(mark_start);
    source_buffer->delete_mark(mark_end);
    pBridge->endPaste();
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
    pBridge->beginTextEditSession(node_id);
    return is_dropped;
}

void CtTextView::_on_drag_begin(const Glib::RefPtr<Gdk::DragContext>& /*context*/)
{
    auto text_buffer = get_buffer();
    if (text_buffer and text_buffer->get_has_selection()) {
        Gtk::TextBuffer::iterator drag_start_iter, drag_end_iter;
        text_buffer->get_selection_bounds(drag_start_iter, drag_end_iter);
        _drag_start_offset = drag_start_iter.get_offset();
        _drag_end_offset = drag_end_iter.get_offset();
        _is_internal_drag = true;
    }
}

void CtTextView::_on_drag_end(const Glib::RefPtr<Gdk::DragContext>& /*context*/)
{
    _is_internal_drag = false;
}
#else
// GTK4 preliminary scaffolding for DragSource/DropTarget
void CtTextView::_setup_drag_and_drop_gtk4()
{
    // DragSource: allow moving selected rich text within the buffer
    _dragSource4 = Gtk::DragSource::create();
    _dragSource4->set_actions(Gdk::DragAction::MOVE | Gdk::DragAction::COPY);
    _dragSource4->signal_drag_begin().connect(sigc::mem_fun(*this, &CtTextView::_on_drag_source_prepare_gtk4));
    _pTextView->add_controller(_dragSource4);

    // DropTarget: accept plain text and uri list for external drops, plus internal rich text (string)
    _dropTarget4 = Gtk::DropTarget::create(G_TYPE_STRING, Gdk::DragAction::MOVE | Gdk::DragAction::COPY);
    _pTextView->add_controller(_dropTarget4);
}

void CtTextView::_on_drag_source_prepare_gtk4(const Glib::RefPtr<Gdk::Drag>& /*drag*/)
{
    auto text_buffer = get_buffer();
    if (!(text_buffer && text_buffer->get_has_selection())) {
        _is_internal_drag4 = false;
        return;
    }
    Gtk::TextBuffer::iterator drag_start_iter, drag_end_iter;
    text_buffer->get_selection_bounds(drag_start_iter, drag_end_iter);
    _drag_start_offset4 = drag_start_iter.get_offset();
    _drag_end_offset4 = drag_end_iter.get_offset();
    _is_internal_drag4 = true;
    CtClipboard clipboard_logic_provider{_pCtMainWin};
    _drag_serialized_rich_text4 = clipboard_logic_provider.rich_text_get_from_text_buffer_selection(
        _pCtMainWin->curr_tree_iter(), text_buffer, drag_start_iter, drag_end_iter);
}

bool CtTextView::_on_drop_target_drop_gtk4(const Glib::ValueBase& value, double x, double y)
{
    auto text_buffer = get_buffer();
    if (!text_buffer) return false;

    Gtk::TextIter drop_iter;
    int trailing;
    _pTextView->get_iter_at_position(drop_iter, trailing, (int)x, (int)y);
    if (trailing > 0) drop_iter.forward_char();
    text_buffer->place_cursor(drop_iter);

    // Internal rich text move/copy
    if (_is_internal_drag4 && !_drag_serialized_rich_text4.empty()) {
        const bool is_move = true; // gtk4 path: treat as move for now
        int drop_offset = drop_iter.get_offset();
        if (is_move && drop_offset > _drag_start_offset4) {
            drop_offset -= (_drag_end_offset4 - _drag_start_offset4);
        }
        Gtk::TextIter drag_start_iter = text_buffer->get_iter_at_offset(_drag_start_offset4);
        Gtk::TextIter drag_end_iter = text_buffer->get_iter_at_offset(_drag_end_offset4);
        if (is_move) text_buffer->erase(drag_start_iter, drag_end_iter);
        Gtk::TextIter insert_iter = text_buffer->get_iter_at_offset(drop_offset);
        text_buffer->place_cursor(insert_iter);
        CtClipboard clipboard_logic_provider{_pCtMainWin};
        clipboard_logic_provider.from_xml_string_to_buffer(text_buffer, _drag_serialized_rich_text4, nullptr);
        _is_internal_drag4 = false;
        _drag_serialized_rich_text4.clear();
        return true;
    }

    // External plain text / URI list simplified handling
    if (G_VALUE_HOLDS(value.gobj(), G_TYPE_STRING)) {
        const gchar* p_data = g_value_get_string(value.gobj());
        const Glib::ustring data = p_data ? p_data : "";
        if (data.find("\n") != Glib::ustring::npos && data.find("://") != Glib::ustring::npos) {
            // Treat as uri-list (newline separated)
            CtClipboard{_pCtMainWin}.on_received_to_uri_list_gtk4(data, _pTextView, false, true);
        } else {
            text_buffer->insert_at_cursor(data);
        }
    }
    return true;
}
#endif

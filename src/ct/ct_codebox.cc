/*
 * ct_codebox.cc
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

#include "ct_codebox.h"
#include "ct_list.h"
#include "ct_clipboard.h"
#include "ct_misc_utils.h"
#include "ct_actions.h"
#include "ct_storage_sqlite.h"
#include "ct_logging.h"
#include "ct_command_bridge.h"

const constexpr int MIN_SCROLL_HEIGHT = 47;

CtTextCell::CtTextCell(CtMainWin* pCtMainWin,
                       const Glib::ustring& textContent,
                       const std::string& syntaxHighlighting)
 : _syntaxHighlighting{syntaxHighlighting}
 , _ctTextview{pCtMainWin}
{
    _rTextBuffer = pCtMainWin->get_new_text_buffer(textContent);
    _ctTextview.set_buffer(_rTextBuffer);
    _ctTextview.setup_for_syntax(_syntaxHighlighting);

    _rTextBuffer->signal_insert().connect([pCtMainWin, this](const Gtk::TextIter& pos, const Glib::ustring& text, int /*bytes*/) {
        if (pCtMainWin->user_active() and not _ctTextview.column_edit_get_own_insert_delete_active()) {
            _ctTextview.column_edit_text_inserted(pos, text);
            // Command pattern handles text variation tracking via edit sessions
            pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
        }
    }, false);
    _rTextBuffer->signal_erase().connect([pCtMainWin, this](const Gtk::TextIter& range_start, const Gtk::TextIter& range_end) {
        if (pCtMainWin->user_active() and not _ctTextview.column_edit_get_own_insert_delete_active()) {
            _ctTextview.column_edit_text_removed(range_start, range_end);
            // Command pattern handles text variation tracking via edit sessions
            pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
        }
    }, false);
    _rTextBuffer->signal_mark_set().connect([pCtMainWin, this](const Gtk::TextIter&, const Glib::RefPtr<Gtk::TextMark>& rMark){
        if (pCtMainWin->user_active() and not pCtMainWin->force_exit()) {
            CtTreeIter currTreeIter = pCtMainWin->curr_tree_iter();
            if (currTreeIter) {
                _ctTextview.mm().set_editable(not currTreeIter.get_node_read_only());
                if (rMark->get_name() == "insert") {
                    _ctTextview.column_edit_selection_update();
                }
                if (pCtMainWin->get_ct_config()->wordCountOn and _ctTextview.mm().has_focus()) {
                    pCtMainWin->update_selected_node_statusbar_info();
                }
            }
        }
    }, false);
    // GTK3 legacy event signals
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    _ctTextview.mm().signal_event_after().connect([pCtMainWin, this](GdkEvent* event){
        if (not pCtMainWin->user_active()) return;
        if (event->type == GDK_2BUTTON_PRESS and (1 == event->button.button or 2 == event->button.button))
            _ctTextview.for_event_after_double_click_button12(event);
        else if (event->type == GDK_BUTTON_PRESS)
            _ctTextview.for_event_after_button_press(event);
        else if (event->type == GDK_KEY_PRESS)
            _ctTextview.for_event_after_key_press(event, _syntaxHighlighting);
    });
    _ctTextview.mm().signal_motion_notify_event().connect([pCtMainWin, this](GdkEventMotion* event){
        if (not pCtMainWin->user_active()) return false;
        int x, y;
        _ctTextview.mm().window_to_buffer_coords(Gtk::TEXT_WINDOW_TEXT, int(event->x), int(event->y), x, y);
        _ctTextview.cursor_and_tooltips_handler(x, y);
        return false;
    });
    // Scroll-event zoom handler disabled for cross-version build stability
#endif
}

Glib::ustring CtTextCell::get_text_content() const
{
    Gtk::TextIter start_iter = _rTextBuffer->begin();
    Gtk::TextIter end_iter = _rTextBuffer->end();
    return start_iter.get_text(end_iter);
}

void CtTextCell::applyCellBgColor(const std::string& hexColor)
{
    auto& textView = _ctTextview.mm();
    auto styleCtx = textView.get_style_context();

    if (_rCssProviderCellBg) {
        styleCtx->remove_provider(_rCssProviderCellBg);
        _rCssProviderCellBg.reset();
    }
    if (hexColor.empty()) return;

    _rCssProviderCellBg = Gtk::CssProvider::create();
    const std::string css = "textview text { background-color: " + hexColor + "; }";
    _rCssProviderCellBg->load_from_data(css);
    styleCtx->add_provider(_rCssProviderCellBg, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

void CtTextCell::applyCellBorder(int wTop, int wRight, int wBottom, int wLeft,
                                 const std::string& colorTop, const std::string& colorRight,
                                 const std::string& colorBottom, const std::string& colorLeft,
                                 const std::string& cornerColorTL, const std::string& cornerColorTR,
                                 const std::string& cornerColorBL, const std::string& cornerColorBR)
{
    auto& textView = _ctTextview.mm();
    auto styleCtx = textView.get_style_context();

    if (_rCssProviderCellBorder) {
        styleCtx->remove_provider(_rCssProviderCellBorder);
        _rCssProviderCellBorder.reset();
    }
    _drawConn.disconnect();
    _sizeAllocConn.disconnect();

    _borderWTop    = std::max(0, wTop);
    _borderWRight  = std::max(0, wRight);
    _borderWBottom = std::max(0, wBottom);
    _borderWLeft   = std::max(0, wLeft);

    textView.set_border_window_size(Gtk::TEXT_WINDOW_TOP,    _borderWTop);
    textView.set_border_window_size(Gtk::TEXT_WINDOW_RIGHT,  _borderWRight);
    textView.set_border_window_size(Gtk::TEXT_WINDOW_BOTTOM, _borderWBottom);
    textView.set_border_window_size(Gtk::TEXT_WINDOW_LEFT,   _borderWLeft);

    _cornerColorTL = cornerColorTL;
    _cornerColorTR = cornerColorTR;
    _cornerColorBL = cornerColorBL;
    _cornerColorBR = cornerColorBR;
    _borderColorTop = (wTop > 0) ? colorTop : std::string{};
    _borderColorRight = (wRight > 0) ? colorRight : std::string{};
    _borderColorBottom = (wBottom > 0) ? colorBottom : std::string{};
    _borderColorLeft = (wLeft > 0) ? colorLeft : std::string{};

    if (wTop > 0 || wRight > 0 || wBottom > 0 || wLeft > 0) {
        _rCssProviderCellBorder = Gtk::CssProvider::create();
        std::string css;
        if (wTop > 0)    css += "textview border.top { background-color: " + colorTop + "; } ";
        if (wRight > 0)  css += "textview border.right { background-color: " + colorRight + "; } ";
        if (wBottom > 0) css += "textview border.bottom { background-color: " + colorBottom + "; } ";
        if (wLeft > 0)   css += "textview border.left { background-color: " + colorLeft + "; } ";
        _rCssProviderCellBorder->load_from_data(css);
        styleCtx->add_provider(_rCssProviderCellBorder, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        // GtkSourceView's internal gutter recalculates border window sizes
        // (typically to 0 when no line-number renderers are present).
        // Re-apply our intended sizes after each allocation.
        _sizeAllocConn = textView.signal_size_allocate().connect([this](Gtk::Allocation&) {
            auto& tv = _ctTextview.mm();
            if (tv.get_border_window_size(Gtk::TEXT_WINDOW_TOP)    != _borderWTop ||
                tv.get_border_window_size(Gtk::TEXT_WINDOW_RIGHT)  != _borderWRight ||
                tv.get_border_window_size(Gtk::TEXT_WINDOW_BOTTOM) != _borderWBottom ||
                tv.get_border_window_size(Gtk::TEXT_WINDOW_LEFT)   != _borderWLeft)
            {
                tv.set_border_window_size(Gtk::TEXT_WINDOW_TOP,    _borderWTop);
                tv.set_border_window_size(Gtk::TEXT_WINDOW_RIGHT,  _borderWRight);
                tv.set_border_window_size(Gtk::TEXT_WINDOW_BOTTOM, _borderWBottom);
                tv.set_border_window_size(Gtk::TEXT_WINDOW_LEFT,   _borderWLeft);
            }
        });

        // Paint border stripes and corner rectangles directly via signal_draw.
        // Connected AFTER the class closure so our painting covers any stale
        // or missing CSS background from GtkSourceView's gutter rendering.
        _drawConn = textView.signal_draw().connect(
            [this](const Cairo::RefPtr<Cairo::Context>& cr) -> bool {
                const int totalW = _ctTextview.mm().get_allocated_width();
                const int totalH = _ctTextview.mm().get_allocated_height();
                const int bTop   = _borderWTop;
                const int bBot   = _borderWBottom;
                const int bLeft  = _borderWLeft;
                const int bRight = _borderWRight;
                auto paintRect = [&](const std::string& color, int cx, int cy, int cw, int ch) {
                    if (color.empty() || cw <= 0 || ch <= 0) return;
                    Gdk::RGBA rgba{color};
                    cr->set_source_rgb(rgba.get_red(), rgba.get_green(), rgba.get_blue());
                    cr->rectangle(cx, cy, cw, ch);
                    cr->fill();
                };
                const int innerW = totalW - bLeft - bRight;
                const int innerH = totalH - bTop - bBot;
                if (bTop > 0)    paintRect(_borderColorTop,    bLeft, 0,              innerW, bTop);
                if (bBot > 0)    paintRect(_borderColorBottom, bLeft, totalH - bBot,   innerW, bBot);
                if (bLeft > 0)   paintRect(_borderColorLeft,   0,     bTop,            bLeft,  innerH);
                if (bRight > 0)  paintRect(_borderColorRight,  totalW - bRight, bTop,  bRight, innerH);
                if (bTop > 0 && bLeft > 0)   paintRect(_cornerColorTL, 0, 0, bLeft, bTop);
                if (bTop > 0 && bRight > 0)  paintRect(_cornerColorTR, totalW - bRight, 0, bRight, bTop);
                if (bBot > 0 && bLeft > 0)   paintRect(_cornerColorBL, 0, totalH - bBot, bLeft, bBot);
                if (bBot > 0 && bRight > 0)  paintRect(_cornerColorBR, totalW - bRight, totalH - bBot, bRight, bBot);
                return false;
            }, true/*after*/);
#endif
    }
}

void CtTextCell::set_syntax_highlighting(const std::string& syntaxHighlighting, GtkSourceLanguageManager* pGtkSourceLanguageManager)
{
    _syntaxHighlighting = syntaxHighlighting;
    auto pGtkSourceBuffer = GTK_SOURCE_BUFFER(_rTextBuffer->gobj());
    if (CtConst::TABLE_CELL_TEXT_ID == syntaxHighlighting or
        CtConst::RICH_TEXT_ID == syntaxHighlighting or
        CtConst::PLAIN_TEXT_ID == syntaxHighlighting)
    {
        gtk_source_buffer_set_highlight_syntax(pGtkSourceBuffer, false);
    }
    else {
        GtkSourceLanguage* pGtkSourceLanguage = gtk_source_language_manager_get_language(pGtkSourceLanguageManager, syntaxHighlighting.c_str());
        if (pGtkSourceLanguage) {
            gtk_source_buffer_set_language(pGtkSourceBuffer, pGtkSourceLanguage);
            gtk_source_buffer_set_highlight_syntax(pGtkSourceBuffer, true);
        }
        else {
            spdlog::error("!! {} pGtkSourceLanguage '{}'", __FUNCTION__, syntaxHighlighting);
        }
    }
}

CtCodebox::CtCodebox(CtMainWin* pCtMainWin,
                     const Glib::ustring& textContent,
                     const std::string& syntaxHighlighting,
                     const int frameWidth,
                     const int frameHeight,
                     const int charOffset,
                     const std::string& justification,
                     const bool widthInPixels,
                     const bool highlightBrackets,
                     const bool showLineNumbers)
 : CtAnchoredWidget{pCtMainWin, charOffset, justification}
 , CtTextCell{pCtMainWin, textContent, syntaxHighlighting}
 , _frameWidth{frameWidth}
 , _frameHeight{frameHeight}
{
    _ctTextview.mm().get_style_context()->add_class("ct-codebox");
    // Border width API removed in GTK4; avoid using set_border_width
    _set_scrollbars_policies();
#if GTKMM_MAJOR_VERSION >= 4
    _scrolledwindow.set_child(_ctTextview.mm());
    _hbox.append(_scrolledwindow);
#else
    _scrolledwindow.add(_ctTextview.mm());
    _hbox.pack_start(_scrolledwindow, true/*expand*/, true/*fill*/);
#endif
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    _toolbar.get_style_context()->add_class("ct-cboxtoolbar");
    _toolbar.set_property("orientation", Gtk::ORIENTATION_VERTICAL);
    _toolbar.set_toolbar_style(Gtk::ToolbarStyle::TOOLBAR_ICONS);
    _toolbar.set_icon_size(Gtk::ICON_SIZE_MENU);
    update_toolbar_buttons();
#if GTKMM_MAJOR_VERSION >= 4
    _hbox.append(_toolbar);
#else
    _hbox.pack_start(_toolbar, false/*expand*/, false/*fill*/);
#endif
#endif
#if GTKMM_MAJOR_VERSION >= 4
    _frame.set_child(_hbox);
#else
    _frame.add(_hbox);
    _frame.signal_size_allocate().connect(sigc::mem_fun(*this, &CtCodebox::_on_frame_size_allocate));
    show_all();
#endif

    set_width_in_pixels(widthInPixels);
    set_highlight_brackets(highlightBrackets);
    set_show_line_numbers(showLineNumbers);

    // signals
    // GTK3 legacy event signals
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    _ctTextview.mm().signal_populate_popup().connect([this](Gtk::Menu* menu){
        if (not _pCtMainWin->user_active()) return;
        _pCtMainWin->get_ct_actions()->curr_codebox_anchor = this;
        for (auto child : menu->get_children()) menu->remove(*child);
        _pCtMainWin->get_ct_menu().build_popup_menu(menu, CtMenu::POPUP_MENU_TYPE::Codebox);
    });
    _ctTextview.mm().signal_key_press_event().connect(sigc::mem_fun(*this, &CtCodebox::_on_key_press_event), false);
    _ctTextview.mm().signal_button_press_event().connect([this](GdkEventButton* event){
        if (not _pCtMainWin->user_active()) return false;
        _pCtMainWin->get_ct_actions()->curr_codebox_anchor = this;
        if (event->button == 3 /* right button */) {
            _pCtMainWin->get_ct_actions()->object_set_selection(this);
            gtk_menu_popup_at_pointer(
                _pCtMainWin->get_ct_menu().get_popup_menu(CtMenu::POPUP_MENU_TYPE::Codebox)->gobj(),
                reinterpret_cast<const GdkEvent*>(event));
            return true; // prevent deprecated gtk_menu_popup via signal_populate_popup
        }
        if (event->type != GDK_2BUTTON_PRESS and event->type != GDK_3BUTTON_PRESS) {
            _pCtMainWin->get_ct_actions()->object_set_selection(this);
        }
        return false;
    });
    _ctTextview.mm().signal_focus_in_event().connect([this](GdkEventFocus*) -> bool {
        if (_pCtMainWin->user_active()) {
            auto* bridge = _pCtMainWin->get_command_bridge();
            if (bridge && bridge->isActive()) {
                CtTreeIter currTreeIter = _pCtMainWin->curr_tree_iter();
                if (currTreeIter) {
                    bridge->beginWidgetEdit(currTreeIter.get_node_id(), this);
                }
            }
        }
        return false;
    });
    _ctTextview.mm().signal_focus_out_event().connect([this](GdkEventFocus*) -> bool {
        if (_pCtMainWin->user_active()) {
            auto* bridge = _pCtMainWin->get_command_bridge();
            if (bridge && bridge->isActive()) {
                bridge->endWidgetEdit();
            }
        }
        return false;
    });
#endif
    // Scroll adjustments for auto-resize
#if GTKMM_MAJOR_VERSION >= 4
    auto vAdj = _scrolledwindow.get_vadjustment();
    if (vAdj) {
        vAdj->signal_value_changed().connect([this, vAdj](){
            if (auto_resize_h()) {
                vAdj->set_value(0);
            }
        });
    }
    auto hAdj = _scrolledwindow.get_hadjustment();
    if (hAdj) {
        hAdj->signal_value_changed().connect([this, hAdj](){
            if (auto_resize_w()) {
                hAdj->set_value(0);
            }
        });
    }
#else
    _scrolledwindow.get_vscrollbar()->signal_value_changed().connect([this](){
        if (auto_resize_h()) {
            _scrolledwindow.get_vscrollbar()->set_value(0);
        }
    });
    _scrolledwindow.get_hscrollbar()->signal_value_changed().connect([this](){
        if (auto_resize_w()) {
            _scrolledwindow.get_hscrollbar()->set_value(0);
        }
    });
#endif
    _uCtPairCodeboxMainWin.reset(new CtPairCodeboxMainWin{this, _pCtMainWin});
    g_signal_connect(G_OBJECT(_ctTextview.gobj()), "cut-clipboard", G_CALLBACK(CtClipboard::on_cut_clipboard), _uCtPairCodeboxMainWin.get());
    g_signal_connect(G_OBJECT(_ctTextview.gobj()), "copy-clipboard", G_CALLBACK(CtClipboard::on_copy_clipboard), _uCtPairCodeboxMainWin.get());
    g_signal_connect(G_OBJECT(_ctTextview.gobj()), "paste-clipboard", G_CALLBACK(CtClipboard::on_paste_clipboard), _uCtPairCodeboxMainWin.get());
#if GTKMM_MAJOR_VERSION < 4
    // Intercept middle-click PRIMARY paste before GtkTextView's default handler so the
    // paste goes through our undo-tracked path instead of inserting directly into the buffer.
    g_signal_connect(G_OBJECT(_ctTextview.gobj()), "button-press-event", G_CALLBACK(CtClipboard::on_button_press_event), _uCtPairCodeboxMainWin.get());
#endif
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    _toolButtonPlay.signal_clicked().connect([this](){
        CtActions* pCtActions = _pCtMainWin->get_ct_actions();
        pCtActions->curr_codebox_anchor = this;
        pCtActions->object_set_selection(this);
        pCtActions->exec_code_all();
    });
    _toolButtonCopy.signal_clicked().connect([this](){
        CtActions* pCtActions = _pCtMainWin->get_ct_actions();
        pCtActions->curr_codebox_anchor = this;
        pCtActions->object_set_selection(this);
        pCtActions->codebox_copy_content();
    });
    _toolButtonProp.signal_clicked().connect([this](){
        CtActions* pCtActions = _pCtMainWin->get_ct_actions();
        pCtActions->curr_codebox_anchor = this;
        pCtActions->object_set_selection(this);
        spdlog::debug("codebox_props deferred");
        Glib::signal_idle().connect_once([pCtActions](){
            spdlog::debug("codebox_props_idle enter");
            pCtActions->codebox_change_properties();
            spdlog::debug("codebox_props_idle exit");
        });
    });
#endif
}

void CtCodebox::_set_scrollbars_policies()
{
    // Scroll policies and wrap mode differ between GTK3 and GTK4
#if GTKMM_MAJOR_VERSION >= 4
    const Gtk::PolicyType hscrollbar_policy = auto_resize_w() ? Gtk::PolicyType::NEVER : Gtk::PolicyType::AUTOMATIC;
    const Gtk::PolicyType vscrollbar_policy = auto_resize_h() ? Gtk::PolicyType::NEVER : Gtk::PolicyType::AUTOMATIC;
    _scrolledwindow.set_policy(hscrollbar_policy, vscrollbar_policy);
    const Gtk::WrapMode wrap_mode = (auto_resize_w() || ! _pCtConfig->lineWrapping) ? Gtk::WrapMode::NONE : Gtk::WrapMode::WORD_CHAR;
#else
    const Gtk::PolicyType hscrollbar_policy = auto_resize_w() ? Gtk::POLICY_NEVER : Gtk::POLICY_AUTOMATIC;
    const Gtk::PolicyType vscrollbar_policy = auto_resize_h() ? Gtk::POLICY_NEVER : (_frameHeight < MIN_SCROLL_HEIGHT ? Gtk::POLICY_EXTERNAL : Gtk::POLICY_AUTOMATIC);
    _scrolledwindow.set_policy(hscrollbar_policy, vscrollbar_policy);
    const Gtk::WrapMode wrap_mode = auto_resize_w() or not _pCtConfig->lineWrapping ? Gtk::WrapMode::WRAP_NONE : Gtk::WrapMode::WRAP_WORD_CHAR;
#endif
    _ctTextview.mm().set_wrap_mode(wrap_mode);
}

void CtCodebox::update_toolbar_buttons()
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    _toolbar.foreach([this](Gtk::Widget& widget){ _toolbar.remove(widget); });
    if (_pCtConfig->codeboxWithToolbar) {
        _toolbar.set_tooltip_text(_syntaxHighlighting);
        if (CtConst::PLAIN_TEXT_ID != _syntaxHighlighting) {
            const std::string label_n_tooltip = fmt::format("[{}] - {}", _syntaxHighlighting, _("Execute Code"));
            _toolButtonPlay.set_icon_name("ct_play");
            _toolButtonPlay.set_label(label_n_tooltip);
            _toolButtonPlay.set_tooltip_text(label_n_tooltip);
            _toolbar.insert(_toolButtonPlay, -1);
        }
        _toolButtonCopy.set_icon_name("ct_edit_copy");
        _toolButtonCopy.set_label(_("Copy Code"));
        _toolButtonCopy.set_tooltip_text(_("Copy Code"));
        _toolbar.insert(_toolButtonCopy, -1);
        _toolButtonProp.set_icon_name("ct_codebox_edit");
        _toolButtonProp.set_label(_("Change CodeBox Properties"));
        _toolButtonProp.set_tooltip_text(_("Change CodeBox Properties"));
        _toolbar.insert(_toolButtonProp, -1);
    }
#else
    // No-op for GTK4 build where toolbar API differs
#endif
}

void CtCodebox::apply_width_height(const int parentTextWidth)
{
    int frameWidth = _widthInPixels ? _frameWidth : (parentTextWidth*_frameWidth)/100;
    // a box set to fit its content has no minimum size in that direction
    _scrolledwindow.set_size_request(
        _autoResizeW.value_or(false) ? -1 : static_cast<int>(frameWidth * _zoomFactor),
        _autoResizeH.value_or(false) ? -1 : static_cast<int>(_frameHeight * _zoomFactor));
}

void CtCodebox::set_auto_resize(const std::optional<bool> autoResizeH, const std::optional<bool> autoResizeW)
{
    _autoResizeH = autoResizeH;
    _autoResizeW = autoResizeW;
    _set_scrollbars_policies();
    apply_width_height(_pCtMainWin->get_text_view().mm().get_allocation().get_width());
}

bool CtCodebox::auto_resize_h() const
{
    return _autoResizeH.value_or(_pCtConfig->codeboxAutoResizeH);
}

bool CtCodebox::auto_resize_w() const
{
    return _autoResizeW.value_or(_pCtConfig->codeboxAutoResizeW);
}

/*static*/std::string CtCodebox::auto_resize_to_str(const std::optional<bool> autoResize)
{
    if (not autoResize.has_value()) return "";
    return autoResize.value() ? "1" : "0";
}

/*static*/std::optional<bool> CtCodebox::auto_resize_from_str(const std::string& str)
{
    if ("1" == str or "true" == str) return true;
    if ("0" == str or "false" == str) return false;
    return std::nullopt;
}

void CtCodebox::apply_zoom(const double scaleFactor)
{
    _zoomFactor = scaleFactor;
    apply_width_height(_pCtMainWin->get_text_view().mm().get_allocation().get_width());

    // Scale the codebox text font via a per-widget CSS override
    const std::string& baseFont = (_syntaxHighlighting == CtConst::PLAIN_TEXT_ID)
        ? _pCtConfig->ptFont : _pCtConfig->codeFont;
    const double baseSizeFromConfig = (_syntaxHighlighting == CtConst::PLAIN_TEXT_ID)
        ? (_pCtConfig->ptResetFontSize > 0 ? (double)_pCtConfig->ptResetFontSize : CtFontUtil::get_font_size_d(baseFont))
        : (_pCtConfig->codeResetFontSize > 0 ? (double)_pCtConfig->codeResetFontSize : CtFontUtil::get_font_size_d(baseFont));
    const double scaledSize = std::max(0.1, baseSizeFromConfig * scaleFactor);
    if (not _rCssProviderZoom) {
        _rCssProviderZoom = Gtk::CssProvider::create();
        _ctTextview.mm().get_style_context()->add_provider(
            _rCssProviderZoom, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    }
    const std::string css = fmt::format("* {{ font-size: {:.3f}pt; }}", scaledSize);
#if GTKMM_MAJOR_VERSION >= 4
    gtk_css_provider_load_from_data(_rCssProviderZoom->gobj_copy(), css.c_str(), css.size());
#else
    gtk_css_provider_load_from_data(_rCssProviderZoom->gobj_copy(), css.c_str(), css.size(), nullptr);
#endif

    // Scale the scrollbar gutter so it tracks zoom rather than staying fat at
    // small zoom-out. GTK's default scrollbar slider is ~14 px; ceil keeps the
    // slider draggable even at very small zoom levels.
    constexpr int kScrollbarBaseSize = 14; // matches GTK default theme
    const int scaledScrollbar = std::max(2, (int)std::ceil(kScrollbarBaseSize * scaleFactor));
    if (not _rCssProviderScrollbarZoom) {
        _rCssProviderScrollbarZoom = Gtk::CssProvider::create();
        // Provider on the scrolled window's style context applies to it and
        // its descendants — keeps the override scoped to this codebox so it
        // doesn't change the rest of the app's scrollbars.
        _scrolledwindow.get_style_context()->add_provider(
            _rCssProviderScrollbarZoom, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
        // Scrollbars are toplevel descendants of the scrolled window's
        // window-adapter; in GTK3 they need their own provider hookup so the
        // CSS reaches them even when they're realized in their own subwindow.
        if (auto vbar = _scrolledwindow.get_vscrollbar()) {
            vbar->get_style_context()->add_provider(
                _rCssProviderScrollbarZoom, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
        }
        if (auto hbar = _scrolledwindow.get_hscrollbar()) {
            hbar->get_style_context()->add_provider(
                _rCssProviderScrollbarZoom, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
        }
    }
    // GTK3 scrollbar CSS hierarchy: scrollbar > range > trough > slider.
    // Setting min-width/min-height on slider drives the gutter's cross-axis
    // dimension; the trough has padding-* that we collapse so the slider
    // dimension actually controls the visible gutter width.
    const std::string sbCss = fmt::format(
        "scrollbar.vertical slider {{ min-width: {0}px; }} "
        "scrollbar.horizontal slider {{ min-height: {0}px; }} "
        "scrollbar trough {{ min-width: {0}px; min-height: {0}px; }} "
        "scrollbar {{ -GtkScrollbar-has-backward-stepper: 0; -GtkScrollbar-has-forward-stepper: 0; }} ",
        scaledScrollbar);
#if GTKMM_MAJOR_VERSION >= 4
    gtk_css_provider_load_from_data(_rCssProviderScrollbarZoom->gobj_copy(), sbCss.c_str(), sbCss.size());
#else
    gtk_css_provider_load_from_data(_rCssProviderScrollbarZoom->gobj_copy(), sbCss.c_str(), sbCss.size(), nullptr);
#endif
}

void CtCodebox::apply_syntax_highlighting(const bool forceReApply)
{
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = get_buffer();
    _pCtMainWin->apply_syntax_highlighting(pTextBuffer, _syntaxHighlighting, forceReApply);
    gtk_source_buffer_set_highlight_matching_brackets(GTK_SOURCE_BUFFER(pTextBuffer->gobj()), _highlightBrackets);
}

void CtCodebox::to_xml(xmlpp::Element* p_node_parent, const int offset_adjustment, CtStorageCache*, const std::string&/*multifile_dir*/)
{
    // todo: fix code duplicates in void CtHtml2Xml::_insert_codebox()
    xmlpp::Element* p_codebox_node = p_node_parent->add_child("codebox");
    p_codebox_node->set_attribute("char_offset", std::to_string(_charOffset+offset_adjustment));
    p_codebox_node->set_attribute(CtConst::TAG_JUSTIFICATION, _justification);
    p_codebox_node->set_attribute("frame_width", std::to_string(get_frame_width()));
    p_codebox_node->set_attribute("frame_height", std::to_string(_frameHeight));
    p_codebox_node->set_attribute("width_in_pixels", std::to_string(_widthInPixels));
    p_codebox_node->set_attribute("syntax_highlighting", _syntaxHighlighting);
    p_codebox_node->set_attribute("highlight_brackets", std::to_string(_highlightBrackets));
    p_codebox_node->set_attribute("show_line_numbers", std::to_string(_showLineNumbers));
    if (_tsCreation != 0) p_codebox_node->set_attribute("ts_creation", std::to_string(_tsCreation));
    if (_tsLastSave != 0) p_codebox_node->set_attribute("ts_lastsave", std::to_string(_tsLastSave));
    if (_autoResizeH.has_value()) p_codebox_node->set_attribute("auto_resize_h", auto_resize_to_str(_autoResizeH));
    if (_autoResizeW.has_value()) p_codebox_node->set_attribute("auto_resize_w", auto_resize_to_str(_autoResizeW));
    p_codebox_node->add_child_text(get_text_content());
}

CtWidgetDesc CtCodebox::to_widget_desc(int charOffset)
{
    CtWidgetDesc desc(CtAnchWidgType::CodeBox);
    desc.setProperty("char_offset", std::to_string(charOffset));
    desc.setProperty(CtConst::TAG_JUSTIFICATION, _justification);
    desc.setProperty("frame_width", std::to_string(get_frame_width()));
    desc.setProperty("frame_height", std::to_string(_frameHeight));
    desc.setProperty("width_in_pixels", std::to_string(_widthInPixels));
    desc.setProperty("syntax_highlighting", _syntaxHighlighting);
    desc.setProperty("highlight_brackets", std::to_string(_highlightBrackets));
    desc.setProperty("show_line_numbers", std::to_string(_showLineNumbers));
    desc.setProperty("ts_creation", std::to_string(_tsCreation));
    desc.setProperty("ts_lastsave", std::to_string(_tsLastSave));
    if (_autoResizeH.has_value()) desc.setProperty("auto_resize_h", auto_resize_to_str(_autoResizeH));
    if (_autoResizeW.has_value()) desc.setProperty("auto_resize_w", auto_resize_to_str(_autoResizeW));
    const Glib::ustring textContent = get_text_content();
    desc.contentData = textContent.raw();
    desc.setProperty("_content", desc.contentData);
    return desc;
}

bool CtCodebox::to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache*)
{
    bool retVal{true};
    sqlite3_stmt *p_stmt;
    if (sqlite3_prepare_v2(pDb, CtStorageSqlite::TABLE_CODEBOX_INSERT, -1, &p_stmt, nullptr) != SQLITE_OK) {
        spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_PREPV2, sqlite3_errmsg(pDb));
        retVal = false;
    }
    else {
        const std::string codebox_txt = get_text_content();
        sqlite3_bind_int64(p_stmt, 1, node_id);
        sqlite3_bind_int64(p_stmt, 2, _charOffset+offset_adjustment);
        sqlite3_bind_text(p_stmt, 3, _justification.c_str(), _justification.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 4, codebox_txt.c_str(), codebox_txt.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 5, _syntaxHighlighting.c_str(), _syntaxHighlighting.size(), SQLITE_STATIC);
        sqlite3_bind_int64(p_stmt, 6, get_frame_width());
        sqlite3_bind_int64(p_stmt, 7, _frameHeight);
        sqlite3_bind_int64(p_stmt, 8, _widthInPixels);
        sqlite3_bind_int64(p_stmt, 9, _highlightBrackets);
        sqlite3_bind_int64(p_stmt, 10, _showLineNumbers);
        sqlite3_bind_int64(p_stmt, 11, _tsCreation);
        sqlite3_bind_int64(p_stmt, 12, _tsLastSave);
        sqlite3_bind_int64(p_stmt, 13, _autoResizeH.has_value() ? static_cast<int>(_autoResizeH.value()) : -1);
        sqlite3_bind_int64(p_stmt, 14, _autoResizeW.has_value() ? static_cast<int>(_autoResizeW.value()) : -1);
        if (sqlite3_step(p_stmt) != SQLITE_DONE) {
            spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_STEP, sqlite3_errmsg(pDb));
            retVal = false;
        }
        sqlite3_finalize(p_stmt);
    }
    return retVal;
}

std::shared_ptr<CtAnchoredWidgetState> CtCodebox::get_state()
{
    // Command pattern uses XML snapshots instead of widget state objects
    return nullptr;
}

void CtCodebox::set_show_line_numbers(const bool showLineNumbers)
{
    _showLineNumbers = showLineNumbers;
    gtk_source_view_set_show_line_numbers(GTK_SOURCE_VIEW(_ctTextview.gobj()), _showLineNumbers);
}

void CtCodebox::set_width_height(int newWidth, int newHeight)
{
    if (newWidth) {
        _frameWidth = newWidth;
    }
    if (newHeight) {
        _frameHeight = newHeight;
        if (not auto_resize_h()) {
            _set_scrollbars_policies();
        }
    }
    apply_width_height(_pCtMainWin->get_text_view().mm().get_allocation().get_width());
}

void CtCodebox::set_highlight_brackets(const bool highlightBrackets)
{
    _highlightBrackets = highlightBrackets;
    gtk_source_buffer_set_highlight_matching_brackets(GTK_SOURCE_BUFFER(_rTextBuffer->gobj()), _highlightBrackets);
}

void CtCodebox::apply_cursor_pos(const int cursorPos)
{
    if (cursorPos > 0) {
        _rTextBuffer->place_cursor(_rTextBuffer->get_iter_at_offset(cursorPos));
    }
}

// Catches CodeBox Key Presses
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
bool CtCodebox::_on_key_press_event(GdkEventKey* event)
{
    if (not _pCtMainWin->user_active())
        return false;
    if (event->state & Gdk::CONTROL_MASK) {
        _pCtMainWin->get_ct_actions()->curr_codebox_anchor = this;
        if (not (event->state & Gdk::MOD1_MASK)) {
            if (GDK_KEY_space == event->keyval) {
                Gtk::TextIter text_iter = _pCtMainWin->get_text_view().get_buffer()->get_iter_at_child_anchor(getTextChildAnchor());
                text_iter.forward_char();
                _pCtMainWin->get_text_view().get_buffer()->place_cursor(text_iter);
                _pCtMainWin->get_text_view().mm().grab_focus();
                return true;
            }
            if (GDK_KEY_plus == event->keyval or GDK_KEY_KP_Add == event->keyval or GDK_KEY_equal == event->keyval) {
                _ctTextview.zoom_text(true, get_syntax_highlighting());
                return true;
            }
            if (GDK_KEY_minus == event->keyval or GDK_KEY_KP_Subtract == event->keyval) {
                _ctTextview.zoom_text(false, get_syntax_highlighting());
                return true;
            }
            if (GDK_KEY_0 == event->keyval or GDK_KEY_KP_0 == event->keyval) {
                _ctTextview.zoom_text(std::nullopt, get_syntax_highlighting());
                return true;
            }
        }
    }
    if (GDK_KEY_Tab == event->keyval or GDK_KEY_ISO_Left_Tab == event->keyval) {
        auto text_buffer = _ctTextview.get_buffer();
        if (not text_buffer->get_has_selection()) {
            Gtk::TextIter iter_insert = text_buffer->get_insert()->get_iter();
            CtListInfo list_info = CtList{_pCtConfig, text_buffer}.get_paragraph_list_info(iter_insert);
            bool backward = event->state & Gdk::SHIFT_MASK;
            if (list_info) {
                if (backward and list_info.level) {
                    _ctTextview.list_change_level(iter_insert, list_info, false);
                    return true;
                }
                if (not backward) {
                    _ctTextview.list_change_level(iter_insert, list_info, true);
                    return true;
                }
            }
        }
    }
    return false;
}
#endif

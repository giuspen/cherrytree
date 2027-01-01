/*
 * ct_dialogs_find.cc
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

#include "ct_dialogs.h"
#include "ct_main_win.h"
#include "ct_actions.h"
#include "ct_image.h"

static void s_clear_ocr_highlights(CtMainWin* pCtMainWin)
{
    CtTreeIter tree_iter = pCtMainWin->curr_tree_iter();
    if (not tree_iter) return;
    for (const CtNodeImage& image : tree_iter.get_images_png()) {
        image.pImagePng->clear_ocr_highlight();
    }
}

namespace {

#if GTKMM_MAJOR_VERSION >= 4
int _run_dialog_blocking(Gtk::Dialog& dialog)
{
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
    return response;
}
#endif

}

void CtDialogs::dialog_search(CtMainWin* pCtMainWin,
                              const Glib::ustring& title,
                              CtSearchOptions& s_options,
                              CtSearchState& s_state,
                              bool multiple_nodes)
{
#if GTKMM_MAJOR_VERSION < 4
    auto pDialog = new Gtk::Dialog{title,
                                   *pCtMainWin,
                                   Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    s_state.searchfinddialog.reset(pDialog);

    Gtk::Button* button_cancel = CtMiscUtil::dialog_add_button(pDialog, _("Cancel"), Gtk::RESPONSE_REJECT, "ct_cancel");
    Gtk::Button* button_ok = CtMiscUtil::dialog_add_button(pDialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);

    pDialog->set_position(Gtk::WIN_POS_CENTER_ON_PARENT);
    pDialog->set_default_size(400, -1);

    auto search_combo = Gtk::manage(new Gtk::ComboBoxText{true/*has_entry*/});
    auto search_entry = dynamic_cast<Gtk::Entry*>(search_combo->get_entry());
    search_entry->set_text(s_options.str_find);
    search_entry->set_icon_from_icon_name("ct_clear", Gtk::ENTRY_ICON_SECONDARY);
    search_entry->set_icon_tooltip_text(_("Clear"), Gtk::ENTRY_ICON_SECONDARY);
    search_entry->signal_icon_press().connect([search_entry](Gtk::EntryIconPosition icon_pos, const GdkEventButton* /*event*/){
        if (icon_pos == Gtk::ENTRY_ICON_SECONDARY) {
            search_entry->set_text("");
        }
    });

    // Populate search history dropdown
    auto& latest_searches = pCtMainWin->get_ct_config()->latestSearches;
    if (!latest_searches.empty()) {
        search_combo->append("__ct_reset_search__", "× " + Glib::ustring{_("Reset")});
        for (auto it = latest_searches.rbegin(); it != latest_searches.rend(); ++it) {
            search_combo->prepend(*it); // prepend in reverse to show most recent first
        }
    }

    search_combo->signal_changed().connect([search_combo, search_entry, &latest_searches](){
        if (search_combo->get_active_id() == "__ct_reset_search__") {
            latest_searches.clear();
            search_combo->remove_all();
            search_entry->set_text("");
        }
    });

    button_ok->set_sensitive(s_options.str_find.length() != 0);
    search_entry->signal_changed().connect([button_ok, search_entry](){
        button_ok->set_sensitive(search_entry->get_text().length() != 0);
    });
    auto search_frame = Gtk::manage(new Gtk::Frame{std::string("<b>")+_("Search for")+"</b>"});
    dynamic_cast<Gtk::Label*>(search_frame->get_label_widget())->set_use_markup(true);
    search_frame->set_shadow_type(Gtk::SHADOW_NONE);
    search_frame->add(*search_combo);

    Gtk::Frame* replace_frame{nullptr};
    Gtk::Entry* replace_entry{nullptr};
    Gtk::ComboBoxText* replace_combo{nullptr};
    if (s_state.replace_active) {
        replace_combo = Gtk::manage(new Gtk::ComboBoxText{true/*has_entry*/});
        replace_entry = dynamic_cast<Gtk::Entry*>(replace_combo->get_entry());
        replace_entry->set_text(""); // always start empty so the user is not surprised by a leftover replace from a previous session
        replace_entry->set_icon_from_icon_name("ct_clear", Gtk::ENTRY_ICON_SECONDARY);
        replace_entry->set_icon_tooltip_text(_("Clear"), Gtk::ENTRY_ICON_SECONDARY);
        replace_entry->signal_icon_press().connect([replace_entry](Gtk::EntryIconPosition icon_pos, const GdkEventButton* /*event*/){
            if (icon_pos == Gtk::ENTRY_ICON_SECONDARY) {
                replace_entry->set_text("");
            }
        });

        // Populate replace history dropdown
        auto& latest_replaces = pCtMainWin->get_ct_config()->latestReplaces;
        if (!latest_replaces.empty()) {
            replace_combo->append("__ct_reset_replace__", "× " + Glib::ustring{_("Reset")});
            for (auto it = latest_replaces.rbegin(); it != latest_replaces.rend(); ++it) {
                replace_combo->prepend(*it); // prepend in reverse to show most recent first
            }
        }

        replace_combo->signal_changed().connect([replace_combo, replace_entry, &latest_replaces](){
            if (replace_combo->get_active_id() == "__ct_reset_replace__") {
                latest_replaces.clear();
                replace_combo->remove_all();
                replace_entry->set_text("");
            }
        });

        replace_frame = Gtk::manage(new Gtk::Frame{std::string("<b>")+_("Replace with")+"</b>"});
        dynamic_cast<Gtk::Label*>(replace_frame->get_label_widget())->set_use_markup(true);
        replace_frame->set_shadow_type(Gtk::SHADOW_NONE);
        replace_frame->add(*replace_combo);
    }
    Gtk::Frame* replace_opt_frame{nullptr};
    Gtk::CheckButton* replace_in_link_targets_checkbutton{nullptr};
    if (s_state.replace_active) {
        replace_in_link_targets_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Replace in Link Targets")});
        replace_in_link_targets_checkbutton->set_active(s_options.replace_in_link_targets);
        auto replace_opt_vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL, 1/*spacing*/});
        replace_opt_vbox->pack_start(*replace_in_link_targets_checkbutton);
        replace_opt_frame = Gtk::manage(new Gtk::Frame{Glib::ustring("<b>")+_("Replace options")+"</b>"});
        dynamic_cast<Gtk::Label*>(replace_opt_frame->get_label_widget())->set_use_markup(true);
        replace_opt_frame->set_shadow_type(Gtk::SHADOW_NONE);
        replace_opt_frame->add(*replace_opt_vbox);
    }
    auto opt_vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL, 1/*spacing*/});
    auto reg_exp_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 1/*spacing*/});
    auto four_1_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
    four_1_hbox->set_homogeneous(true);
    auto four_2_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
    four_2_hbox->set_homogeneous(true);
    auto four_3_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
    four_3_hbox->set_homogeneous(true);
    auto bw_fw_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
    bw_fw_hbox->set_homogeneous(true);
    auto three_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
    three_hbox->set_homogeneous(true);
    auto three_vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL});
    auto match_case_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Match Case")});
    match_case_checkbutton->set_active(s_options.match_case);
    auto reg_exp_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Regular Expression")});
    reg_exp_checkbutton->set_active(s_options.reg_exp);
    auto reg_exp_help_button = Gtk::manage(new Gtk::Button{});
    reg_exp_help_button->set_image(*pCtMainWin->new_managed_image_from_stock("ct_help", Gtk::ICON_SIZE_BUTTON));
    reg_exp_help_button->set_tooltip_text(_("Online Manual"));
    reg_exp_hbox->pack_start(*reg_exp_checkbutton);
    reg_exp_hbox->pack_start(*reg_exp_help_button);
    auto accent_insensitive_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Accent Insensitive")});
    accent_insensitive_checkbutton->set_active(s_options.accent_insensitive);
    auto override_exclusions_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Override Exclusions")});
    override_exclusions_checkbutton->set_active(s_options.override_exclusions);
    auto whole_word_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Whole Word")});
    whole_word_checkbutton->set_active(s_options.whole_word);
    auto start_word_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Start Word")});
    start_word_checkbutton->set_active(s_options.start_word);

    auto multiple_words_exact_match_radiobutton = Gtk::manage(new Gtk::RadioButton{_("More Words, Exact Match")});
    auto multiple_words_disregard_order_radiobutton = Gtk::manage(new Gtk::RadioButton{_("More Words, Disregard Order")});
    auto multiple_words_match_any_radiobutton = Gtk::manage(new Gtk::RadioButton{_("More Words, Match Any")});
    multiple_words_disregard_order_radiobutton->join_group(*multiple_words_exact_match_radiobutton);
    multiple_words_match_any_radiobutton->join_group(*multiple_words_exact_match_radiobutton);
    if (0 == *s_options.pMultipleWordsSearchType) multiple_words_exact_match_radiobutton->set_active();
    else if (1 == *s_options.pMultipleWordsSearchType)  multiple_words_disregard_order_radiobutton->set_active();
    else multiple_words_match_any_radiobutton->set_active();

    auto fw_radiobutton = Gtk::manage(new Gtk::RadioButton{_("Forward")});
    auto bw_radiobutton = Gtk::manage(new Gtk::RadioButton{_("Backward")});
    bw_radiobutton->join_group(*fw_radiobutton);
    if (s_options.direction_fw) fw_radiobutton->set_active();
    else bw_radiobutton->set_active();

    auto all_radiobutton = Gtk::manage(new Gtk::RadioButton{_("All, List Matches")});
    auto first_from_radiobutton = Gtk::manage(new Gtk::RadioButton{_("First From Selection")});
    auto first_all_radiobutton = Gtk::manage(new Gtk::RadioButton{_("First in All Range")});
    first_from_radiobutton->join_group(*all_radiobutton);
    first_all_radiobutton->join_group(*all_radiobutton);
    if (0 == s_options.all_firstsel_firstall) all_radiobutton->set_active();
    else if (1 == s_options.all_firstsel_firstall) first_from_radiobutton->set_active();
    else first_all_radiobutton->set_active();

    Gtk::Frame* ts_frame{nullptr};
    Gtk::CheckButton* ts_node_created_after_checkbutton{nullptr};
    Gtk::CheckButton* ts_node_created_before_checkbutton{nullptr};
    Gtk::CheckButton* ts_node_modified_after_checkbutton{nullptr};
    Gtk::CheckButton* ts_node_modified_before_checkbutton{nullptr};
    if (multiple_nodes) {
        std::string ts_format{"%A, %d %B %Y, %H:%M"};
        ts_node_created_after_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Created After")});
        Glib::ustring ts_label = str::time_format(ts_format, s_options.ts_cre_after.time);
        auto ts_node_created_after_button = Gtk::manage(new Gtk::Button{ts_label});
        auto ts_node_created_after_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
        ts_node_created_after_hbox->set_homogeneous(true);
        ts_node_created_after_hbox->pack_start(*ts_node_created_after_checkbutton);
        ts_node_created_after_hbox->pack_start(*ts_node_created_after_button);
        ts_node_created_before_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Created Before")});
        ts_label = str::time_format(ts_format, s_options.ts_cre_before.time);
        auto ts_node_created_before_button = Gtk::manage(new Gtk::Button{ts_label});
        auto ts_node_created_before_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
        ts_node_created_before_hbox->set_homogeneous(true);
        ts_node_created_before_hbox->pack_start(*ts_node_created_before_checkbutton);
        ts_node_created_before_hbox->pack_start(*ts_node_created_before_button);
        ts_node_modified_after_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Modified After")});
        ts_label = str::time_format(ts_format, s_options.ts_mod_after.time);
        auto ts_node_modified_after_button = Gtk::manage(new Gtk::Button{ts_label});
        auto ts_node_modified_after_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
        ts_node_modified_after_hbox->set_homogeneous(true);
        ts_node_modified_after_hbox->pack_start(*ts_node_modified_after_checkbutton);
        ts_node_modified_after_hbox->pack_start(*ts_node_modified_after_button);
        ts_node_modified_before_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Modified Before")});
        ts_label = str::time_format(ts_format, s_options.ts_mod_before.time);
        auto ts_node_modified_before_button = Gtk::manage(new Gtk::Button{ts_label});
        auto ts_node_modified_before_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
        ts_node_modified_before_hbox->set_homogeneous(true);
        ts_node_modified_before_hbox->pack_start(*ts_node_modified_before_checkbutton);
        ts_node_modified_before_hbox->pack_start(*ts_node_modified_before_button);
        ts_node_created_after_checkbutton->set_active(s_options.ts_cre_after.on);
        ts_node_created_before_checkbutton->set_active(s_options.ts_cre_before.on);
        ts_node_modified_after_checkbutton->set_active(s_options.ts_mod_after.on);
        ts_node_modified_before_checkbutton->set_active(s_options.ts_mod_before.on);
        auto ts_node_vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL});
        ts_node_vbox->pack_start(*ts_node_created_after_hbox);
        ts_node_vbox->pack_start(*ts_node_created_before_hbox);
        ts_node_vbox->pack_start(*Gtk::manage(new Gtk::Separator{}));
        ts_node_vbox->pack_start(*ts_node_modified_after_hbox);
        ts_node_vbox->pack_start(*ts_node_modified_before_hbox);

        ts_frame = Gtk::manage(new Gtk::Frame{std::string("<b>")+_("Time filter")+"</b>"});
        dynamic_cast<Gtk::Label*>(ts_frame->get_label_widget())->set_use_markup(true);
        ts_frame->set_shadow_type(Gtk::SHADOW_NONE);
        ts_frame->add(*ts_node_vbox);

        auto on_ts_node_button_clicked = [pDialog, ts_format](Gtk::Button* button, const char* title, std::time_t* ts_value) {
            std::time_t new_time = CtDialogs::date_select_dialog(*pDialog, title, *ts_value);
            if (new_time == 0) return;
            *ts_value = new_time;
            button->set_label(str::time_format(ts_format, new_time));
        };
        ts_node_created_after_button->signal_clicked().connect(
            sigc::bind(on_ts_node_button_clicked,
                       ts_node_created_after_button,
                       _("Node Created After"),
                       &s_options.ts_cre_after.time));
        ts_node_created_before_button->signal_clicked().connect(
            sigc::bind(on_ts_node_button_clicked,
                       ts_node_created_before_button,
                       _("Node Created Before"),
                       &s_options.ts_cre_before.time));
        ts_node_modified_after_button->signal_clicked().connect(
            sigc::bind(on_ts_node_button_clicked,
                       ts_node_modified_after_button,
                       _("Node Modified After"),
                       &s_options.ts_mod_after.time));
        ts_node_modified_before_button->signal_clicked().connect(
            sigc::bind(on_ts_node_button_clicked,
                       ts_node_modified_before_button,
                       _("Node Modified Before"),
                       &s_options.ts_mod_before.time));
    }
    auto node_content_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Content")});
    node_content_checkbutton->set_active(s_options.node_content);
    auto node_name_n_tags_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Name and Tags")});
    node_name_n_tags_checkbutton->set_active(s_options.node_name_n_tags);
    auto drawing_canvases_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Drawing Canvases")});
    drawing_canvases_checkbutton->set_active(s_options.drawing_canvases);
    auto text_in_images_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Text in Images")});
    text_in_images_checkbutton->set_active(s_options.text_in_images);
    auto hbox_node_content_name_n_tags = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 3/*spacing*/});
    hbox_node_content_name_n_tags->pack_start(*node_content_checkbutton);
    hbox_node_content_name_n_tags->pack_start(*node_name_n_tags_checkbutton);
    hbox_node_content_name_n_tags->pack_start(*drawing_canvases_checkbutton);
    hbox_node_content_name_n_tags->pack_start(*text_in_images_checkbutton);
    auto only_sel_n_subnodes_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Only Selected Node and Subnodes")});
    only_sel_n_subnodes_checkbutton->set_active(s_options.only_sel_n_subnodes);
    auto iter_dialog_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Show Iterated Find/Replace Dialog")});
    iter_dialog_checkbutton->set_active(s_options.iterative_dialog);
    four_1_hbox->pack_start(*match_case_checkbutton);
    four_1_hbox->pack_start(*reg_exp_hbox);
    four_2_hbox->pack_start(*whole_word_checkbutton);
    four_2_hbox->pack_start(*start_word_checkbutton);
    four_3_hbox->pack_start(*accent_insensitive_checkbutton);
    four_3_hbox->pack_start(*override_exclusions_checkbutton);
    bw_fw_hbox->pack_start(*fw_radiobutton);
    bw_fw_hbox->pack_start(*bw_radiobutton);
    three_hbox->pack_start(*all_radiobutton);
    three_vbox->pack_start(*first_from_radiobutton);
    three_vbox->pack_start(*first_all_radiobutton);
    three_hbox->pack_start(*three_vbox);
    opt_vbox->pack_start(*four_1_hbox);
    opt_vbox->pack_start(*four_2_hbox);
    opt_vbox->pack_start(*four_3_hbox);
    opt_vbox->pack_start(*Gtk::manage(new Gtk::Separator{}));
    auto multiple_words_hbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL});
    auto multiple_words_vbox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL});
    multiple_words_hbox->set_homogeneous(true);
    multiple_words_hbox->pack_start(*multiple_words_exact_match_radiobutton);
    multiple_words_hbox->pack_start(*multiple_words_vbox);
    multiple_words_vbox->pack_start(*multiple_words_disregard_order_radiobutton);
    multiple_words_vbox->pack_start(*multiple_words_match_any_radiobutton);
    opt_vbox->pack_start(*multiple_words_hbox);
    opt_vbox->pack_start(*Gtk::manage(new Gtk::Separator{}));
    opt_vbox->pack_start(*bw_fw_hbox);
    opt_vbox->pack_start(*Gtk::manage(new Gtk::Separator{}));
    opt_vbox->pack_start(*three_hbox);
    opt_vbox->pack_start(*Gtk::manage(new Gtk::Separator{}));
    if (multiple_nodes) {
        opt_vbox->pack_start(*ts_frame);
        opt_vbox->pack_start(*Gtk::manage(new Gtk::Separator{}));
        opt_vbox->pack_start(*hbox_node_content_name_n_tags);
        opt_vbox->pack_start(*only_sel_n_subnodes_checkbutton);
    }
    opt_vbox->pack_start(*iter_dialog_checkbutton);
    auto opt_frame = Gtk::manage(new Gtk::Frame{Glib::ustring("<b>")+_("Search options")+"</b>"});
    dynamic_cast<Gtk::Label*>(opt_frame->get_label_widget())->set_use_markup(true);
    opt_frame->set_shadow_type(Gtk::SHADOW_NONE);
    opt_frame->add(*opt_vbox);
    auto content_area = pDialog->get_content_area();
    content_area->set_spacing(5);
    content_area->pack_start(*search_frame);
    if (s_state.replace_active) content_area->pack_start(*replace_frame);
    content_area->pack_start(*opt_frame);
    if (s_state.replace_active) content_area->pack_start(*replace_opt_frame);
    content_area->show_all();
    search_entry->grab_focus();

    reg_exp_help_button->signal_clicked().connect([](){
        fs::open_weblink("https://www.geany.org/manual/gtk/glib/glib-regex-syntax.html");
    });

    auto press_enter = [button_ok](GdkEventKey* pEventKey){
        if (GDK_KEY_Return == pEventKey->keyval or GDK_KEY_KP_Enter == pEventKey->keyval) {
            if (button_ok && button_ok->get_sensitive()) {
                button_ok->clicked();
                return true;
            }
        }
        return false;
    };
    pDialog->signal_key_press_event().connect(press_enter);
    search_entry->signal_key_press_event().connect(press_enter, false);
    if (replace_entry) {
        search_entry->signal_key_press_event().connect([replace_entry](GdkEventKey* pEventKey){
            if (GDK_KEY_Tab == pEventKey->keyval or GDK_KEY_ISO_Left_Tab == pEventKey->keyval) {
                replace_entry->grab_focus();
                return true;
            }
            return false;
        }, false);
        replace_entry->signal_key_press_event().connect(press_enter, false);
    }

    button_cancel->signal_clicked().connect([pDialog, &s_state, pCtMainWin](){
        pDialog->get_position(s_state.searchDialogPos[0], s_state.searchDialogPos[1]);
        s_clear_ocr_highlights(pCtMainWin);
        pDialog->hide();
    });

    button_ok->signal_clicked().connect([pDialog,
                                         &s_state,
                                         &s_options,
                                         multiple_nodes,
                                         search_entry,
                                         replace_entry,
                                         match_case_checkbutton,
                                         reg_exp_checkbutton,
                                         accent_insensitive_checkbutton,
                                         override_exclusions_checkbutton,
                                         whole_word_checkbutton,
                                         start_word_checkbutton,
                                         multiple_words_exact_match_radiobutton,
                                         multiple_words_disregard_order_radiobutton,
                                         fw_radiobutton,
                                         all_radiobutton,
                                         first_from_radiobutton,
                                         ts_node_created_after_checkbutton,
                                         ts_node_created_before_checkbutton,
                                         ts_node_modified_after_checkbutton,
                                         ts_node_modified_before_checkbutton,
                                         node_content_checkbutton,
                                         node_name_n_tags_checkbutton,
                                         drawing_canvases_checkbutton,
                                         text_in_images_checkbutton,
                                         only_sel_n_subnodes_checkbutton,
                                         iter_dialog_checkbutton,
                                         replace_in_link_targets_checkbutton,
                                         pCtMainWin](){
        // Protection against accidental empty-replace-all (#2850):
        // warn when replace is active, the replace field is empty, and "All, List Matches" is selected
        if (replace_entry and replace_entry->get_text().empty() and all_radiobutton->get_active()) {
            if (not CtDialogs::question_dialog(
                    _("The Replace field is empty: all found occurrences will be erased.\nDo you want to continue?"),
                    *pDialog)) {
                return;
            }
        }
        pDialog->get_position(s_state.searchDialogPos[0], s_state.searchDialogPos[1]);
        pDialog->hide();

        s_options.str_find = search_entry->get_text();
        if (!s_options.str_find.empty()) {
            pCtMainWin->get_ct_config()->latestSearches.move_or_push_front(s_options.str_find);
        }

        if (replace_entry) {
            s_options.str_replace = replace_entry->get_text();
            if (!s_options.str_replace.empty()) {
                pCtMainWin->get_ct_config()->latestReplaces.move_or_push_front(s_options.str_replace);
            }
        }
        s_options.match_case = match_case_checkbutton->get_active();
        s_options.reg_exp = reg_exp_checkbutton->get_active();
        s_options.accent_insensitive = accent_insensitive_checkbutton->get_active();
        s_options.override_exclusions = override_exclusions_checkbutton->get_active();
        s_options.whole_word = whole_word_checkbutton->get_active();
        s_options.start_word = start_word_checkbutton->get_active();

        if (multiple_words_exact_match_radiobutton->get_active()) *s_options.pMultipleWordsSearchType = 0;
        else if (multiple_words_disregard_order_radiobutton->get_active()) *s_options.pMultipleWordsSearchType = 1;
        else *s_options.pMultipleWordsSearchType = 2;

        s_options.direction_fw = fw_radiobutton->get_active();
        if (all_radiobutton->get_active())              s_options.all_firstsel_firstall = 0;
        else if (first_from_radiobutton->get_active())  s_options.all_firstsel_firstall = 1;
        else                                            s_options.all_firstsel_firstall = 2;
        s_options.ts_cre_after.on = multiple_nodes ? ts_node_created_after_checkbutton->get_active() : false;
        s_options.ts_cre_before.on = multiple_nodes ? ts_node_created_before_checkbutton->get_active() : false;
        s_options.ts_mod_after.on = multiple_nodes ? ts_node_modified_after_checkbutton->get_active() : false;
        s_options.ts_mod_before.on = multiple_nodes ? ts_node_modified_before_checkbutton->get_active() : false;
        s_options.node_content = node_content_checkbutton->get_active();
        s_options.node_name_n_tags = node_name_n_tags_checkbutton->get_active();
        s_options.drawing_canvases = drawing_canvases_checkbutton->get_active();
        s_options.text_in_images = text_in_images_checkbutton->get_active();
        s_options.only_sel_n_subnodes = only_sel_n_subnodes_checkbutton->get_active();
        s_options.iterative_dialog = iter_dialog_checkbutton->get_active();
        s_options.replace_in_link_targets = replace_in_link_targets_checkbutton ? replace_in_link_targets_checkbutton->get_active() : false;
        // special cases (#2190)
        if (s_options.reg_exp and s_options.str_find == ".*" ) {
            s_options.node_content = false;
            s_options.node_name_n_tags = true;
        }

        s_state.curr_find_pattern = s_options.str_find;
        if (multiple_nodes) {
            s_state.curr_find_type = CtCurrFindType::MultipleNodes;
            pCtMainWin->get_ct_actions()->find_in_multiple_nodes_ok_clicked();
        }
        else {
            s_state.curr_find_type = CtCurrFindType::SingleNode;
            pCtMainWin->get_ct_actions()->find_in_selected_node_ok_clicked();
        }
    });
    s_state.searchfinddialog->show();
    if (s_state.searchDialogPos[0] >= 0) {
        s_state.searchfinddialog->move(s_state.searchDialogPos[0], s_state.searchDialogPos[1]);
    }
#else
    auto pDialog = new Gtk::Dialog{title, *pCtMainWin, true/*modal*/, true/*use_header_bar*/};
    s_state.searchfinddialog.reset(pDialog);

    pDialog->add_button(_("Cancel"), Gtk::ResponseType::CANCEL);
    auto button_ok = pDialog->add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    pDialog->set_default_response(Gtk::ResponseType::ACCEPT);
    pDialog->set_default_size(520, -1);

    auto search_entry = Gtk::manage(new Gtk::SearchEntry{});
    search_entry->set_text(s_options.str_find);
    auto search_frame = Gtk::manage(new Gtk::Frame{std::string("<b>")+_("Search for")+"</b>"});
    dynamic_cast<Gtk::Label*>(search_frame->get_label_widget())->set_use_markup(true);
    search_frame->set_child(*search_entry);

    Gtk::Frame* replace_frame{nullptr};
    Gtk::Entry* replace_entry{nullptr};
    if (s_state.replace_active) {
        replace_entry = Gtk::manage(new Gtk::Entry{});
        replace_entry->set_text(s_options.str_replace);
        replace_frame = Gtk::manage(new Gtk::Frame{std::string("<b>")+_("Replace with")+"</b>"});
        dynamic_cast<Gtk::Label*>(replace_frame->get_label_widget())->set_use_markup(true);
        replace_frame->set_child(*replace_entry);
    }

    auto opt_vbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::VERTICAL, 4});
    auto reg_exp_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    auto four_1_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    four_1_hbox->set_homogeneous(true);
    auto four_2_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    four_2_hbox->set_homogeneous(true);
    auto four_3_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    four_3_hbox->set_homogeneous(true);
    auto bw_fw_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    bw_fw_hbox->set_homogeneous(true);
    auto three_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    three_hbox->set_homogeneous(true);
    auto three_vbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::VERTICAL, 4});

    auto match_case_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Match Case")});
    match_case_checkbutton->set_active(s_options.match_case);
    auto reg_exp_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Regular Expression")});
    reg_exp_checkbutton->set_active(s_options.reg_exp);
    auto reg_exp_help_button = Gtk::manage(new Gtk::Button{});
    reg_exp_help_button->set_icon_name("ct_help");
    reg_exp_help_button->set_tooltip_text(_("Online Manual"));
    reg_exp_hbox->append(*reg_exp_checkbutton);
    reg_exp_hbox->append(*reg_exp_help_button);
    auto accent_insensitive_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Accent Insensitive")});
    accent_insensitive_checkbutton->set_active(s_options.accent_insensitive);
    auto override_exclusions_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Override Exclusions")});
    override_exclusions_checkbutton->set_active(s_options.override_exclusions);
    auto whole_word_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Whole Word")});
    whole_word_checkbutton->set_active(s_options.whole_word);
    auto start_word_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Start Word")});
    start_word_checkbutton->set_active(s_options.start_word);

    auto multiple_words_exact_match_radiobutton = Gtk::manage(new Gtk::CheckButton{_("More Words, Exact Match")});
    auto multiple_words_disregard_order_radiobutton = Gtk::manage(new Gtk::CheckButton{_("More Words, Disregard Order")});
    multiple_words_disregard_order_radiobutton->set_group(*multiple_words_exact_match_radiobutton);
    auto multiple_words_match_any_radiobutton = Gtk::manage(new Gtk::CheckButton{_("More Words, Match Any")});
    multiple_words_match_any_radiobutton->set_group(*multiple_words_exact_match_radiobutton);
    if (0 == *s_options.pMultipleWordsSearchType) multiple_words_exact_match_radiobutton->set_active(true);
    else if (1 == *s_options.pMultipleWordsSearchType) multiple_words_disregard_order_radiobutton->set_active(true);
    else multiple_words_match_any_radiobutton->set_active(true);

    auto fw_radiobutton = Gtk::manage(new Gtk::CheckButton{_("Forward")});
    auto bw_radiobutton = Gtk::manage(new Gtk::CheckButton{_("Backward")});
    bw_radiobutton->set_group(*fw_radiobutton);
    if (s_options.direction_fw) fw_radiobutton->set_active(true);
    else bw_radiobutton->set_active(true);

    auto all_radiobutton = Gtk::manage(new Gtk::CheckButton{_("All, List Matches")});
    auto first_from_radiobutton = Gtk::manage(new Gtk::CheckButton{_("First From Selection")});
    first_from_radiobutton->set_group(*all_radiobutton);
    auto first_all_radiobutton = Gtk::manage(new Gtk::CheckButton{_("First in All Range")});
    first_all_radiobutton->set_group(*all_radiobutton);
    if (0 == s_options.all_firstsel_firstall) all_radiobutton->set_active(true);
    else if (1 == s_options.all_firstsel_firstall) first_from_radiobutton->set_active(true);
    else first_all_radiobutton->set_active(true);

    Gtk::Frame* ts_frame{nullptr};
    Gtk::CheckButton* ts_node_created_after_checkbutton{nullptr};
    Gtk::CheckButton* ts_node_created_before_checkbutton{nullptr};
    Gtk::CheckButton* ts_node_modified_after_checkbutton{nullptr};
    Gtk::CheckButton* ts_node_modified_before_checkbutton{nullptr};
    if (multiple_nodes) {
        const std::string ts_format{"%A, %d %B %Y, %H:%M"};
        ts_node_created_after_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Created After")});
        auto ts_node_created_after_button = Gtk::manage(new Gtk::Button{str::time_format(ts_format, s_options.ts_cre_after.time)});
        auto ts_node_created_after_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
        ts_node_created_after_hbox->set_homogeneous(true);
        ts_node_created_after_hbox->append(*ts_node_created_after_checkbutton);
        ts_node_created_after_hbox->append(*ts_node_created_after_button);
        ts_node_created_before_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Created Before")});
        auto ts_node_created_before_button = Gtk::manage(new Gtk::Button{str::time_format(ts_format, s_options.ts_cre_before.time)});
        auto ts_node_created_before_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
        ts_node_created_before_hbox->set_homogeneous(true);
        ts_node_created_before_hbox->append(*ts_node_created_before_checkbutton);
        ts_node_created_before_hbox->append(*ts_node_created_before_button);
        ts_node_modified_after_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Modified After")});
        auto ts_node_modified_after_button = Gtk::manage(new Gtk::Button{str::time_format(ts_format, s_options.ts_mod_after.time)});
        auto ts_node_modified_after_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
        ts_node_modified_after_hbox->set_homogeneous(true);
        ts_node_modified_after_hbox->append(*ts_node_modified_after_checkbutton);
        ts_node_modified_after_hbox->append(*ts_node_modified_after_button);
        ts_node_modified_before_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Modified Before")});
        auto ts_node_modified_before_button = Gtk::manage(new Gtk::Button{str::time_format(ts_format, s_options.ts_mod_before.time)});
        auto ts_node_modified_before_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
        ts_node_modified_before_hbox->set_homogeneous(true);
        ts_node_modified_before_hbox->append(*ts_node_modified_before_checkbutton);
        ts_node_modified_before_hbox->append(*ts_node_modified_before_button);
        ts_node_created_after_checkbutton->set_active(s_options.ts_cre_after.on);
        ts_node_created_before_checkbutton->set_active(s_options.ts_cre_before.on);
        ts_node_modified_after_checkbutton->set_active(s_options.ts_mod_after.on);
        ts_node_modified_before_checkbutton->set_active(s_options.ts_mod_before.on);
        auto ts_node_vbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::VERTICAL, 4});
        ts_node_vbox->append(*ts_node_created_after_hbox);
        ts_node_vbox->append(*ts_node_created_before_hbox);
        ts_node_vbox->append(*Gtk::manage(new Gtk::Separator{}));
        ts_node_vbox->append(*ts_node_modified_after_hbox);
        ts_node_vbox->append(*ts_node_modified_before_hbox);
        ts_frame = Gtk::manage(new Gtk::Frame{std::string("<b>")+_("Time filter")+"</b>"});
        dynamic_cast<Gtk::Label*>(ts_frame->get_label_widget())->set_use_markup(true);
        ts_frame->set_child(*ts_node_vbox);
        auto on_ts_node_button_clicked = [pDialog, ts_format](Gtk::Button* button, const char* sub_title, std::time_t* ts_value) {
            std::time_t new_time = CtDialogs::date_select_dialog(*pDialog, sub_title, *ts_value);
            if (new_time == 0) return;
            *ts_value = new_time;
            button->set_label(str::time_format(ts_format, new_time));
        };
        ts_node_created_after_button->signal_clicked().connect(sigc::bind(on_ts_node_button_clicked, ts_node_created_after_button, _("Node Created After"), &s_options.ts_cre_after.time));
        ts_node_created_before_button->signal_clicked().connect(sigc::bind(on_ts_node_button_clicked, ts_node_created_before_button, _("Node Created Before"), &s_options.ts_cre_before.time));
        ts_node_modified_after_button->signal_clicked().connect(sigc::bind(on_ts_node_button_clicked, ts_node_modified_after_button, _("Node Modified After"), &s_options.ts_mod_after.time));
        ts_node_modified_before_button->signal_clicked().connect(sigc::bind(on_ts_node_button_clicked, ts_node_modified_before_button, _("Node Modified Before"), &s_options.ts_mod_before.time));
    }

    auto node_content_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Content")});
    node_content_checkbutton->set_active(s_options.node_content);
    auto node_name_n_tags_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Node Name and Tags")});
    node_name_n_tags_checkbutton->set_active(s_options.node_name_n_tags);
    auto hbox_node_content_name_n_tags = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    hbox_node_content_name_n_tags->append(*node_content_checkbutton);
    hbox_node_content_name_n_tags->append(*node_name_n_tags_checkbutton);
    auto only_sel_n_subnodes_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Only Selected Node and Subnodes")});
    only_sel_n_subnodes_checkbutton->set_active(s_options.only_sel_n_subnodes);
    auto iter_dialog_checkbutton = Gtk::manage(new Gtk::CheckButton{_("Show Iterated Find/Replace Dialog")});
    iter_dialog_checkbutton->set_active(s_options.iterative_dialog);

    four_1_hbox->append(*match_case_checkbutton);
    four_1_hbox->append(*reg_exp_hbox);
    four_2_hbox->append(*whole_word_checkbutton);
    four_2_hbox->append(*start_word_checkbutton);
    four_3_hbox->append(*accent_insensitive_checkbutton);
    four_3_hbox->append(*override_exclusions_checkbutton);
    bw_fw_hbox->append(*fw_radiobutton);
    bw_fw_hbox->append(*bw_radiobutton);
    three_hbox->append(*all_radiobutton);
    three_vbox->append(*first_from_radiobutton);
    three_vbox->append(*first_all_radiobutton);
    three_hbox->append(*three_vbox);
    opt_vbox->append(*four_1_hbox);
    opt_vbox->append(*four_2_hbox);
    opt_vbox->append(*four_3_hbox);
    opt_vbox->append(*Gtk::manage(new Gtk::Separator{}));
    auto multiple_words_hbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::HORIZONTAL, 4});
    auto multiple_words_vbox = Gtk::manage(new Gtk::Box{Gtk::Orientation::VERTICAL, 4});
    multiple_words_hbox->set_homogeneous(true);
    multiple_words_hbox->append(*multiple_words_exact_match_radiobutton);
    multiple_words_hbox->append(*multiple_words_vbox);
    multiple_words_vbox->append(*multiple_words_disregard_order_radiobutton);
    multiple_words_vbox->append(*multiple_words_match_any_radiobutton);
    opt_vbox->append(*multiple_words_hbox);
    opt_vbox->append(*Gtk::manage(new Gtk::Separator{}));
    opt_vbox->append(*bw_fw_hbox);
    opt_vbox->append(*Gtk::manage(new Gtk::Separator{}));
    opt_vbox->append(*three_hbox);
    if (multiple_nodes) {
        opt_vbox->append(*Gtk::manage(new Gtk::Separator{}));
        opt_vbox->append(*ts_frame);
        opt_vbox->append(*Gtk::manage(new Gtk::Separator{}));
        opt_vbox->append(*hbox_node_content_name_n_tags);
        opt_vbox->append(*only_sel_n_subnodes_checkbutton);
    }
    opt_vbox->append(*Gtk::manage(new Gtk::Separator{}));
    opt_vbox->append(*iter_dialog_checkbutton);
    auto opt_frame = Gtk::manage(new Gtk::Frame{Glib::ustring("<b>")+_("Search options")+"</b>"});
    dynamic_cast<Gtk::Label*>(opt_frame->get_label_widget())->set_use_markup(true);
    opt_frame->set_child(*opt_vbox);

    auto content_area = pDialog->get_content_area();
    content_area->set_spacing(6);
    content_area->append(*search_frame);
    if (replace_frame) content_area->append(*replace_frame);
    content_area->append(*opt_frame);
    search_entry->grab_focus();

    button_ok->set_sensitive(not s_options.str_find.empty());
    search_entry->signal_search_changed().connect([button_ok, search_entry]() {
        button_ok->set_sensitive(not search_entry->get_text().empty());
    });
    search_entry->signal_activate().connect([pDialog, button_ok]() {
        if (button_ok->get_sensitive()) {
            pDialog->response(Gtk::ResponseType::ACCEPT);
        }
    });
    if (replace_entry) {
        replace_entry->signal_activate().connect([pDialog, button_ok]() {
            if (button_ok->get_sensitive()) {
                pDialog->response(Gtk::ResponseType::ACCEPT);
            }
        });
    }
    reg_exp_help_button->signal_clicked().connect([]() {
        fs::open_weblink("https://www.geany.org/manual/gtk/glib/glib-regex-syntax.html");
    });

    pDialog->signal_response().connect([pDialog,
                                        &s_state,
                                        &s_options,
                                        multiple_nodes,
                                        search_entry,
                                        replace_entry,
                                        match_case_checkbutton,
                                        reg_exp_checkbutton,
                                        accent_insensitive_checkbutton,
                                        override_exclusions_checkbutton,
                                        whole_word_checkbutton,
                                        start_word_checkbutton,
                                        multiple_words_exact_match_radiobutton,
                                        multiple_words_disregard_order_radiobutton,
                                        fw_radiobutton,
                                        all_radiobutton,
                                        first_from_radiobutton,
                                        ts_node_created_after_checkbutton,
                                        ts_node_created_before_checkbutton,
                                        ts_node_modified_after_checkbutton,
                                        ts_node_modified_before_checkbutton,
                                        node_content_checkbutton,
                                        node_name_n_tags_checkbutton,
                                        only_sel_n_subnodes_checkbutton,
                                        iter_dialog_checkbutton,
                                        pCtMainWin](int response_id){
        if (response_id == Gtk::ResponseType::ACCEPT) {
            s_options.str_find = search_entry->get_text();
            if (!s_options.str_find.empty()) {
                pCtMainWin->get_ct_config()->latestSearches.move_or_push_front(s_options.str_find);
            }
            if (replace_entry) {
                s_options.str_replace = replace_entry->get_text();
                if (!s_options.str_replace.empty()) {
                    pCtMainWin->get_ct_config()->latestReplaces.move_or_push_front(s_options.str_replace);
                }
            }
            s_options.match_case = match_case_checkbutton->get_active();
            s_options.reg_exp = reg_exp_checkbutton->get_active();
            s_options.accent_insensitive = accent_insensitive_checkbutton->get_active();
            s_options.override_exclusions = override_exclusions_checkbutton->get_active();
            s_options.whole_word = whole_word_checkbutton->get_active();
            s_options.start_word = start_word_checkbutton->get_active();
            if (multiple_words_exact_match_radiobutton->get_active()) *s_options.pMultipleWordsSearchType = 0;
            else if (multiple_words_disregard_order_radiobutton->get_active()) *s_options.pMultipleWordsSearchType = 1;
            else *s_options.pMultipleWordsSearchType = 2;
            s_options.direction_fw = fw_radiobutton->get_active();
            if (all_radiobutton->get_active()) s_options.all_firstsel_firstall = 0;
            else if (first_from_radiobutton->get_active()) s_options.all_firstsel_firstall = 1;
            else s_options.all_firstsel_firstall = 2;
            s_options.ts_cre_after.on = multiple_nodes ? ts_node_created_after_checkbutton->get_active() : false;
            s_options.ts_cre_before.on = multiple_nodes ? ts_node_created_before_checkbutton->get_active() : false;
            s_options.ts_mod_after.on = multiple_nodes ? ts_node_modified_after_checkbutton->get_active() : false;
            s_options.ts_mod_before.on = multiple_nodes ? ts_node_modified_before_checkbutton->get_active() : false;
            s_options.node_content = node_content_checkbutton->get_active();
            s_options.node_name_n_tags = node_name_n_tags_checkbutton->get_active();
            s_options.only_sel_n_subnodes = only_sel_n_subnodes_checkbutton->get_active();
            s_options.iterative_dialog = iter_dialog_checkbutton->get_active();
            if (s_options.reg_exp and s_options.str_find == ".*") {
                s_options.node_content = false;
                s_options.node_name_n_tags = true;
            }
            s_state.curr_find_pattern = s_options.str_find;
            if (multiple_nodes) {
                s_state.curr_find_type = CtCurrFindType::MultipleNodes;
                pCtMainWin->get_ct_actions()->find_in_multiple_nodes_ok_clicked();
            } else {
                s_state.curr_find_type = CtCurrFindType::SingleNode;
                pCtMainWin->get_ct_actions()->find_in_selected_node_ok_clicked();
            }
        }
        s_clear_ocr_highlights(pCtMainWin);
        pDialog->close();
    });

    pDialog->present();
#endif
}

void CtDialogs::no_matches_dialog(CtMainWin* pCtMainWin,
                                  const Glib::ustring& title,
                                  const Glib::ustring& message)
{
#if GTKMM_MAJOR_VERSION < 4
    Gtk::Dialog dialog{title,
                       *pCtMainWin,
                       Gtk::DialogFlags::DIALOG_MODAL | Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};

    (void)CtMiscUtil::dialog_add_button(&dialog, _("OK"), Gtk::RESPONSE_ACCEPT, "ct_done", true/*isDefault*/);

    dialog.set_position(Gtk::WindowPosition::WIN_POS_CENTER_ON_PARENT);
    dialog.set_default_size(300, -1);
    Gtk::Label message_label{message};
    message_label.set_use_markup(true);
    message_label.set_margin_start(3);
    message_label.set_margin_end(3);
    message_label.set_margin_top(5);
    message_label.set_margin_bottom(5);
    Gtk::Box vbox{Gtk::ORIENTATION_VERTICAL, 5/*spacing*/};
    vbox.pack_start(message_label);
    if (CtProtectedAreas::get_hit_locked_area()) {
        auto pHBoxLocked = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 3/*spacing*/});
        Gtk::Image* pImageLocked = pCtMainWin->new_managed_image_from_stock("ct_shield", Gtk::ICON_SIZE_BUTTON);
        pImageLocked->set_margin_start(3);
        pImageLocked->set_margin_end(3);
        pHBoxLocked->pack_start(*pImageLocked, false, false);
        auto pLabelLocked = Gtk::manage(new Gtk::Label{_("At least one password protected area was skipped because it is locked.\nUnlock it and search again to include its content.")});
        pLabelLocked->set_xalign(0.0);
        pHBoxLocked->pack_start(*pLabelLocked, false, false);
        vbox.pack_start(*pHBoxLocked);
    }
    if (CtTreeIter::get_hit_exclusion_from_search()) {
        auto pHBoxExclusions = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 3/*spacing*/});
        Gtk::Image* pImageExclusions = pCtMainWin->new_managed_image_from_stock("ct_ghost", Gtk::ICON_SIZE_BUTTON);
        pImageExclusions->set_margin_start(3);
        pImageExclusions->set_margin_end(3);
        pHBoxExclusions->pack_start(*pImageExclusions, false, false);
        auto pLabelExclusions = Gtk::manage(new Gtk::Label{_("At least one node was skipped because of exclusions set in the node properties.\nIn order to clear all the exclusions, use the menu:\nSearch -> Clear All Exclusions From Search")});
        pLabelExclusions->set_xalign(0.0);
        pHBoxExclusions->pack_start(*pLabelExclusions);
        vbox.pack_start(*pHBoxExclusions, false, false);
    }
    Gtk::Box* pContentArea = dialog.get_content_area();
    pContentArea->pack_start(vbox);
    pContentArea->show_all();
    dialog.run();
#else
    Gtk::Dialog dialog{title, *pCtMainWin, true/*modal*/, true/*use_header_bar*/};
    dialog.add_button(_("OK"), Gtk::ResponseType::ACCEPT);
    dialog.set_default_response(Gtk::ResponseType::ACCEPT);
    dialog.set_default_size(300, -1);
    Gtk::Label message_label{message};
    message_label.set_use_markup(true);
    message_label.set_margin_start(3);
    message_label.set_margin_end(3);
    message_label.set_margin_top(5);
    message_label.set_margin_bottom(5);
    Gtk::Box vbox{Gtk::Orientation::VERTICAL, 5};
    vbox.append(message_label);
    if (CtTreeIter::get_hit_exclusion_from_search()) {
        Gtk::Box exclusions_hbox{Gtk::Orientation::HORIZONTAL, 3};
        Gtk::Image image_exclusions{"ct_ghost"};
        image_exclusions.set_margin_start(3);
        image_exclusions.set_margin_end(3);
        exclusions_hbox.append(image_exclusions);
        Gtk::Label label_exclusions{_("At least one node was skipped because of exclusions set in the node properties.\nIn order to clear all the exclusions, use the menu:\nSearch -> Clear All Exclusions From Search")};
        label_exclusions.set_xalign(0.0);
        exclusions_hbox.append(label_exclusions);
        vbox.append(exclusions_hbox);
    }
    dialog.get_content_area()->append(vbox);
    (void)_run_dialog_blocking(dialog);
#endif
}

/*static*/Glib::RefPtr<CtMatchDialogStore> CtMatchDialogStore::create(const size_t maxMatchesInPage)
{
    Glib::RefPtr<CtMatchDialogStore> rModel{new CtMatchDialogStore{maxMatchesInPage}};
    rModel->set_column_types(rModel->columns);
    return rModel;
}

void CtMatchDialogStore::deep_clear()
{
    clear();
    saved_path.clear();
    _page_idx = 0;
    _all_matches.clear();
}

bool CtMatchDialogStore::remove_rows(const std::function<bool(gint64)>& isGone)
{
    const size_t num_before = _all_matches.size();
    _all_matches.erase(std::remove_if(_all_matches.begin(), _all_matches.end(), [&isGone](const CtMatchRowData& row) {
        return isGone(row.node_id);
    }), _all_matches.end());
    if (_all_matches.size() == num_before) return false;
    clear();
    saved_path.clear();
    _page_idx = 0;
    return true;
}

CtMatchRowData* CtMatchDialogStore::add_row(const gint64 node_id,
                                            const Glib::ustring& node_name,
                                            const Glib::ustring& node_hier_name,
                                            const int start_offset,
                                            const int end_offset,
                                            const int line_num,
                                            const Glib::ustring& line_content,
                                            const CtAnchWidgType anch_type,
                                            const int anch_cell_idx,
                                            const int anch_offs_start,
                                            const int anch_offs_end,
                                            const int anch_cell_img_offs/*= -1*/)
{
    _all_matches.push_back(CtMatchRowData{
        .node_id = node_id,
        .node_name = node_name,
        .node_hier_name = node_hier_name,
        .start_offset = start_offset,
        .end_offset = end_offset,
        .line_num = line_num,
        .line_content = line_content,
        .anch_type = anch_type,
        .anch_cell_idx = anch_cell_idx,
        .anch_offs_start = anch_offs_start,
        .anch_offs_end = anch_offs_end,
        .anch_cell_img_offs = anch_cell_img_offs
    });
    return &_all_matches.back();
}

void CtMatchDialogStore::load_current_page()
{
    if (get_iter("0")) {
        return; // already populated
    }
    const size_t iMax = (_page_idx + 1) * cMaxMatchesInPage;
    for (size_t i = _page_idx * cMaxMatchesInPage; i < iMax; ++i) {
        if (i >= _all_matches.size()) break;
        (void)_add_row(_all_matches.at(i));
    }
}

void CtMatchDialogStore::load_next_page()
{
    if (not has_next_page()) return;
    clear();
    ++_page_idx;
    load_current_page();
}

void CtMatchDialogStore::load_prev_page()
{
    if (not has_prev_page()) return;
    clear();
    --_page_idx;
    load_current_page();
}

size_t CtMatchDialogStore::get_tot_matches()
{
    return _all_matches.size();
}

bool CtMatchDialogStore::is_multipage()
{
    return _all_matches.size() > cMaxMatchesInPage;
}

bool CtMatchDialogStore::has_next_page()
{
    return _all_matches.size() > cMaxMatchesInPage*(_page_idx + 1);
}

bool CtMatchDialogStore::has_prev_page()
{
    return _page_idx > 0;
}

std::string CtMatchDialogStore::get_this_page_range()
{
    const size_t match_idx_start = _page_idx * cMaxMatchesInPage;
    size_t match_idx_end = (_page_idx + 1) * cMaxMatchesInPage - 1;
    if (match_idx_end >= _all_matches.size()) match_idx_end = _all_matches.size() - 1;
    return fmt::format("{}..{}", match_idx_start + 1, match_idx_end + 1);
}

std::string CtMatchDialogStore::get_next_page_range()
{
    if (not has_next_page()) return "";
    const size_t match_idx_start = (_page_idx + 1) * cMaxMatchesInPage;
    size_t match_idx_end = (_page_idx + 2) * cMaxMatchesInPage - 1;
    if (match_idx_end >= _all_matches.size()) match_idx_end = _all_matches.size() - 1;
    return fmt::format("{}..{}", match_idx_start + 1, match_idx_end + 1);
}

std::string CtMatchDialogStore::get_prev_page_range()
{
    if (not has_prev_page()) return "";
    const size_t match_idx_start = (_page_idx - 1) * cMaxMatchesInPage;
    const size_t match_idx_end = _page_idx * cMaxMatchesInPage - 1;
    return fmt::format("{}..{}", match_idx_start + 1, match_idx_end + 1);
}

Gtk::TreeModel::iterator CtMatchDialogStore::_add_row(const CtMatchRowData& row_data) {
    Gtk::TreeModel::iterator retIter = append();
    Gtk::TreeRow row = *retIter;
    row[columns.node_id] = row_data.node_id;
    row[columns.node_name] = row_data.node_name;
    row[columns.node_hier_name] = row_data.node_hier_name;
    row[columns.start_offset] = row_data.start_offset;
    row[columns.end_offset] = row_data.end_offset;
    row[columns.line_num] = row_data.line_num;
    row[columns.line_content] = row_data.line_content;
    row[columns.anch_type] = row_data.anch_type;
    row[columns.anch_cell_idx] = row_data.anch_cell_idx;
    row[columns.anch_offs_start] = row_data.anch_offs_start;
    row[columns.anch_offs_end] = row_data.anch_offs_end;
    row[columns.anch_cell_img_offs] = row_data.anch_cell_img_offs;
    return retIter;
}

void CtDialogs::match_dialog(const std::string& str_find,
                             CtMainWin* pCtMainWin,
                             CtSearchState& s_state)
{
#if GTKMM_MAJOR_VERSION < 4
    auto rModel = s_state.match_store;
    auto pMatchesDialog = new Gtk::Dialog{"",
                                          *pCtMainWin,
                                          Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
    s_state.pMatchStoreDialog = pMatchesDialog;
    pMatchesDialog->set_transient_for(*pCtMainWin);
    if (rModel->dlg_size[0] > 0) {
        pMatchesDialog->set_default_size(rModel->dlg_size[0], rModel->dlg_size[1]);
        pMatchesDialog->move(rModel->dlg_pos[0], rModel->dlg_pos[1]);
    }
    else {
        pMatchesDialog->set_default_size(700, 350);
        pMatchesDialog->set_position(Gtk::WIN_POS_CENTER_ON_PARENT);
    }
    Gtk::Button* pButtonPrev = pMatchesDialog->add_button("", Gtk::RESPONSE_NO);
    Gtk::Button* pButtonNext = pMatchesDialog->add_button("", Gtk::RESPONSE_YES);
    pButtonPrev->set_image_from_icon_name("ct_go-back");
    pButtonPrev->set_always_show_image(true);
    pButtonNext->set_image_from_icon_name("ct_go-forward");
    pButtonNext->set_always_show_image(true);
    pButtonNext->set_image_position(Gtk::PositionType::POS_RIGHT);
    CtMenuAction* pAction = pCtMainWin->get_ct_menu().find_action("toggle_show_allmatches_dlg");
    Glib::ustring label = CtStrUtil::get_accelerator_label(pAction->get_shortcut(pCtMainWin->get_ct_config()));
    Gtk::Button* pButtonHide = pMatchesDialog->add_button(str::format(_("Hide (Restore with '%s')"), label.raw()), Gtk::RESPONSE_CLOSE);
    pButtonHide->set_image_from_icon_name("ct_close", Gtk::ICON_SIZE_BUTTON);
    pButtonHide->set_always_show_image(true);

    rModel->load_current_page();
    auto pTreeview = Gtk::manage(new Gtk::TreeView{rModel});
    pTreeview->append_column(_("Node Name"), rModel->columns.node_name);
    pTreeview->append_column(_("Line"), rModel->columns.line_num);
    pTreeview->append_column(_("Line Content"), rModel->columns.line_content);
    pTreeview->set_tooltip_column(2/*rModel->columns.node_hier_name*/);
    pTreeview->set_margin_bottom(20); // so overlay horiz scroll doesn't hide the last result in the page
    auto pScrolledBox = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_VERTICAL, 3/*spacing*/});
    pScrolledBox->pack_start(*pTreeview);
    if (CtProtectedAreas::get_hit_locked_area()) {
        auto pHBoxLocked = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 3/*spacing*/});
        Gtk::Image* pImageLocked = pCtMainWin->new_managed_image_from_stock("ct_shield", Gtk::ICON_SIZE_BUTTON);
        pImageLocked->set_margin_start(3);
        pImageLocked->set_margin_end(3);
        pHBoxLocked->pack_start(*pImageLocked, false, false);
        auto pLabelLocked = Gtk::manage(new Gtk::Label{_("At least one password protected area was skipped because it is locked.\nUnlock it and search again to include its content.")});
        pLabelLocked->set_xalign(0.0);
        pHBoxLocked->pack_start(*pLabelLocked, false, false);
        pScrolledBox->pack_start(*pHBoxLocked, false, false);
    }
    if (CtTreeIter::get_hit_exclusion_from_search()) {
        auto pHBoxExclusions = Gtk::manage(new Gtk::Box{Gtk::ORIENTATION_HORIZONTAL, 3/*spacing*/});
        Gtk::Image* pImageExclusions = pCtMainWin->new_managed_image_from_stock("ct_ghost", Gtk::ICON_SIZE_BUTTON);
        pImageExclusions->set_margin_start(3);
        pImageExclusions->set_margin_end(3);
        pHBoxExclusions->pack_start(*pImageExclusions, false, false);
        auto pLabelExclusions = Gtk::manage(new Gtk::Label{_("At least one node was skipped because of exclusions set in the node properties.\nIn order to clear all the exclusions, use the menu:\nSearch -> Clear All Exclusions From Search")});
        pLabelExclusions->set_xalign(0.0);
        pHBoxExclusions->pack_start(*pLabelExclusions);
        pScrolledBox->pack_start(*pHBoxExclusions, false, false);
    }
    auto pScrolledwindowAllmatches = Gtk::manage(new Gtk::ScrolledWindow{});
    pScrolledwindowAllmatches->set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    pScrolledwindowAllmatches->add(*pScrolledBox);

    Gtk::Box* pContentArea = pMatchesDialog->get_content_area();
    pContentArea->pack_start(*pScrolledwindowAllmatches);

    auto select_found_line = [pTreeview, &s_state, pCtMainWin](){
        if (s_state.in_loading) {
            //spdlog::debug("in_loading");
            return;
        }
        Gtk::TreeModel::iterator list_iter = pTreeview->get_selection()->get_selected();
        if (not list_iter) {
            //spdlog::debug("!get_selected");
            return;
        }
        gint64 node_id = list_iter->get_value(s_state.match_store->columns.node_id);
        CtTreeIter tree_iter = pCtMainWin->get_tree_store().get_node_from_node_id(node_id);
        if (not tree_iter) {
            CtDialogs::error_dialog(str::format(_("The Link Refers to a Node that Does Not Exist Anymore (Id = %s)"), node_id),
                                    *pCtMainWin);
            s_state.match_store->erase(list_iter);
            return;
        }
        CtTextView& ct_text_view = pCtMainWin->get_text_view();
        // remove previous selection because it can cause freezing in specific cases, see more in issue
        auto rCurrBuffer = ct_text_view.get_buffer();
        rCurrBuffer->place_cursor(rCurrBuffer->begin());

        pCtMainWin->get_tree_view().set_cursor_safe(tree_iter);
        // new text buffer after selected node changed
        rCurrBuffer = ct_text_view.get_buffer();

        const int start_offset = list_iter->get_value(s_state.match_store->columns.start_offset);
        const int end_offset = list_iter->get_value(s_state.match_store->columns.end_offset);
        const CtAnchWidgType anch_type = list_iter->get_value(s_state.match_store->columns.anch_type);
        ct_text_view.set_selection_at_offset_n_delta(start_offset, end_offset - start_offset, rCurrBuffer);
        if (anch_type != CtAnchWidgType::ImagePng) {
            ct_text_view.mm().scroll_to(rCurrBuffer->get_insert(), CtTextView::TEXT_SCROLL_MARGIN);
        }
        //spdlog::debug("anch_type={}", static_cast<int>(anch_type));
        if (CtAnchWidgType::None != anch_type) {
            const size_t anch_cell_idx = list_iter->get_value(s_state.match_store->columns.anch_cell_idx);
            const int anch_offs_start = list_iter->get_value(s_state.match_store->columns.anch_offs_start);
            const int anch_offs_end = list_iter->get_value(s_state.match_store->columns.anch_offs_end);
            CtActions::find_match_in_obj_focus(start_offset,
                                               rCurrBuffer,
                                               pCtMainWin,
                                               tree_iter,
                                               anch_type,
                                               anch_cell_idx,
                                               anch_offs_start,
                                               anch_offs_end,
                                               list_iter->get_value(s_state.match_store->columns.anch_cell_img_offs));
        }

        // pump events so UI's not going to freeze (#835)
        #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        while (gdk_events_pending()) gtk_main_iteration();
        #else
        while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
        #endif
    };

    if (not rModel->saved_path.empty()) {
        auto iter = rModel->get_iter(rModel->saved_path);
        if (iter) {
            pTreeview->set_cursor(rModel->get_path(iter));
            pTreeview->scroll_to_row(rModel->get_path(iter), 0.5);
            select_found_line();
        }
    }

    pTreeview->signal_cursor_changed().connect(select_found_line);

    auto on_allmatchesdialog_delete_event = [pMatchesDialog, rModel, pTreeview, &s_state, pCtMainWin](GdkEventAny* /*any_event*/)->bool{
        pMatchesDialog->get_position(rModel->dlg_pos[0], rModel->dlg_pos[1]);
        pMatchesDialog->get_size(rModel->dlg_size[0], rModel->dlg_size[1]);
        Gtk::TreeModel::iterator list_iter = pTreeview->get_selection()->get_selected();
        rModel->saved_path = list_iter ? pTreeview->get_model()->get_path(list_iter).to_string() : "";

        s_clear_ocr_highlights(pCtMainWin);
        s_state.pMatchStoreDialog = nullptr;
        delete pMatchesDialog; // should delete ourselves
        return false;
    };
    pMatchesDialog->signal_delete_event().connect(on_allmatchesdialog_delete_event);
    pButtonHide->signal_clicked().connect([pMatchesDialog](){
        pMatchesDialog->close();
    });
    auto f_reEval_multipage = [&str_find, rModel, pMatchesDialog, pButtonPrev, pButtonNext](){
        Glib::ustring title = "'" + str_find + "'  -  " + std::to_string(rModel->get_tot_matches()) + CtConst::CHAR_SPACE + _("Matches");
        if (rModel->is_multipage()) {
            title += "  -  " + rModel->get_this_page_range();
        }
        pMatchesDialog->set_title(title);
        if (rModel->has_prev_page()) {
            pButtonPrev->set_label(rModel->get_prev_page_range());
            pButtonPrev->set_visible(true);
        }
        else {
            pButtonPrev->set_visible(false);
        }
        if (rModel->has_next_page()) {
            pButtonNext->set_label(rModel->get_next_page_range());
            pButtonNext->set_visible(true);
        }
        else {
            pButtonNext->set_visible(false);
        }
    };

    pButtonPrev->signal_clicked().connect([&s_state, f_reEval_multipage](){
        s_state.in_loading = true;
        s_state.match_store->load_prev_page();
        s_state.in_loading = false;
        f_reEval_multipage();
    });
    pButtonNext->signal_clicked().connect([&s_state, f_reEval_multipage](){
        s_state.in_loading = true;
        s_state.match_store->load_next_page();
        s_state.in_loading = false;
        f_reEval_multipage();
    });

    pMatchesDialog->show_all();
    f_reEval_multipage();
#else
    auto rModel = s_state.match_store;
    auto pMatchesDialog = new Gtk::Dialog{"", *pCtMainWin, false /*modal*/, true /*use_header_bar*/};
    s_state.pMatchStoreDialog = pMatchesDialog;
    pMatchesDialog->set_default_size(700, 350);

    // Buttons without Gtk::RESPONSE_* enums
    auto pButtonPrev = pMatchesDialog->add_button("", 10);
    auto pButtonNext = pMatchesDialog->add_button("", 11);
    pMatchesDialog->add_button(_("Hide"), 12);

    rModel->load_current_page();
    pMatchesDialog->set_title("'" + str_find + "'  -  " + std::to_string(rModel->get_tot_matches()) + CtConst::CHAR_SPACE + _("Matches"));
    auto pTreeview = Gtk::manage(new Gtk::TreeView{rModel});
    pTreeview->append_column(_("Node Name"), rModel->columns.node_name);
    pTreeview->append_column(_("Line"), rModel->columns.line_num);
    pTreeview->append_column(_("Line Content"), rModel->columns.line_content);
    pTreeview->set_tooltip_column(2/*rModel->columns.node_hier_name*/);

    auto pScrolledwindowAllmatches = Gtk::manage(new Gtk::ScrolledWindow{});
    pScrolledwindowAllmatches->set_policy(Gtk::PolicyType::AUTOMATIC, Gtk::PolicyType::AUTOMATIC);
    pScrolledwindowAllmatches->set_child(*pTreeview);

    auto content = pMatchesDialog->get_content_area();
    content->append(*pScrolledwindowAllmatches);

    auto select_found_line = [pTreeview, &s_state, pCtMainWin](){
        if (s_state.in_loading) return;
        auto list_iter = pTreeview->get_selection()->get_selected();
        if (not list_iter) return;
        gint64 node_id = list_iter->get_value(s_state.match_store->columns.node_id);
        CtTreeIter tree_iter = pCtMainWin->get_tree_store().get_node_from_node_id(node_id);
        if (not tree_iter) {
            CtDialogs::error_dialog(str::format(_("The Link Refers to a Node that Does Not Exist Anymore (Id = %s)"), node_id), *pCtMainWin);
            s_state.match_store->erase(list_iter);
            return;
        }
        CtTextView& ct_text_view = pCtMainWin->get_text_view();
        auto rCurrBuffer = ct_text_view.get_buffer();
        rCurrBuffer->place_cursor(rCurrBuffer->begin());
        pCtMainWin->get_tree_view().set_cursor_safe(tree_iter);
        rCurrBuffer = ct_text_view.get_buffer();
        const int start_offset = list_iter->get_value(s_state.match_store->columns.start_offset);
        const int end_offset = list_iter->get_value(s_state.match_store->columns.end_offset);
        ct_text_view.set_selection_at_offset_n_delta(start_offset, end_offset - start_offset, rCurrBuffer);
        ct_text_view.mm().scroll_to(rCurrBuffer->get_insert(), CtTextView::TEXT_SCROLL_MARGIN);
        while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
    };

    pTreeview->signal_cursor_changed().connect(select_found_line);

    // Response handling
    pMatchesDialog->signal_response().connect([&s_state, rModel, pMatchesDialog, pButtonPrev, pButtonNext, pCtMainWin](int response_id){
        if (response_id == 10) { // prev
            s_state.in_loading = true;
            rModel->load_prev_page();
            s_state.in_loading = false;
        } else if (response_id == 11) { // next
            s_state.in_loading = true;
            rModel->load_next_page();
            s_state.in_loading = false;
        } else if (response_id == 12) { // hide
            s_clear_ocr_highlights(pCtMainWin);
            pMatchesDialog->close();
        }
    });

    pMatchesDialog->present();
#endif
}

// Iterated Find/Replace Dialog
void CtDialogs::iterated_find_dialog(CtMainWin* pCtMainWin, CtSearchState& s_state)
{
#if GTKMM_MAJOR_VERSION < 4
    if (not s_state.iteratedfinddialog) {
        spdlog::debug("+iteratedfinddialog");
        auto pDialog = new Gtk::Dialog{_("Iterate Latest Find/Replace"),
                                       *pCtMainWin,
                                       Gtk::DialogFlags::DIALOG_DESTROY_WITH_PARENT};
        pDialog->set_transient_for(*pCtMainWin);
        auto button_close = pDialog->add_button(_("Close"), 0);
        auto button_find_bw = pDialog->add_button(_("Find Previous"), 4);
        auto button_find_fw = pDialog->add_button(_("Find Next"), 1);
        auto button_replace = pDialog->add_button(_("Replace"), 2);
        auto button_undo = pDialog->add_button(_("Undo"), 3);
        pDialog->set_position(Gtk::WIN_POS_CENTER_ON_PARENT);
        button_close->set_image_from_icon_name("ct_close", Gtk::ICON_SIZE_BUTTON);
        button_find_bw->set_image_from_icon_name("ct_find_back", Gtk::ICON_SIZE_BUTTON);
        button_find_fw->set_image_from_icon_name("ct_find_again", Gtk::ICON_SIZE_BUTTON);
        button_replace->set_image_from_icon_name("ct_find_replace", Gtk::ICON_SIZE_BUTTON);
        button_undo->set_image_from_icon_name("ct_undo", Gtk::ICON_SIZE_BUTTON);
        button_close->set_always_show_image(true);
        button_find_bw->set_always_show_image(true);
        button_find_fw->set_always_show_image(true);
        button_replace->set_always_show_image(true);
        button_undo->set_always_show_image(true);

        button_find_fw->grab_focus();
        button_find_fw->grab_default();

        button_close->signal_clicked().connect([pDialog, &s_state, pCtMainWin](){
            pDialog->get_position(s_state.iterDialogPos[0], s_state.iterDialogPos[1]);
            s_clear_ocr_highlights(pCtMainWin);
            pDialog->hide();
        });
        button_find_fw->signal_clicked().connect([pDialog, &s_state, pCtMainWin](){
            pDialog->get_position(s_state.iterDialogPos[0], s_state.iterDialogPos[1]);
            pDialog->hide();
            s_state.replace_active = false;
            pCtMainWin->get_ct_actions()->find_again_iter(true/*fromIterativeDialog*/);
        });
        button_find_bw->signal_clicked().connect([pDialog, &s_state, pCtMainWin](){
            pDialog->get_position(s_state.iterDialogPos[0], s_state.iterDialogPos[1]);
            pDialog->hide();
            s_state.replace_active = false;
            pCtMainWin->get_ct_actions()->find_back_iter(true/*fromIterativeDialog*/);
        });
        button_replace->signal_clicked().connect([pDialog, &s_state, pCtMainWin](){
            pDialog->get_position(s_state.iterDialogPos[0], s_state.iterDialogPos[1]);
            pDialog->hide();
            s_state.replace_active = true;
            s_state.replace_subsequent = true;
            pCtMainWin->get_ct_actions()->find_again_iter(true/*fromIterativeDialog*/);
            s_state.replace_subsequent = false;
        });
        button_undo->signal_clicked().connect([pCtMainWin](){
            pCtMainWin->get_ct_actions()->requested_step_back();
        });

        s_state.iteratedfinddialog.reset(pDialog);
    }
    s_state.iteratedfinddialog->show();
    if (s_state.iterDialogPos[0] >= 0) {
        s_state.iteratedfinddialog->move(s_state.iterDialogPos[0], s_state.iterDialogPos[1]);
    }
#else
    if (not s_state.iteratedfinddialog) {
        spdlog::debug("+iteratedfinddialog");
        auto pDialog = new Gtk::Dialog{_("Iterate Latest Find/Replace"), *pCtMainWin, false/*modal*/, true/*use_header_bar*/};
        auto button_close = pDialog->add_button(_("Close"), 0);
        auto button_find_bw = pDialog->add_button(_("Find Previous"), 4);
        auto button_find_fw = pDialog->add_button(_("Find Next"), 1);
        auto button_replace = pDialog->add_button(_("Replace"), 2);
        auto button_undo = pDialog->add_button(_("Undo"), 3);
        button_close->set_icon_name("ct_close");
        button_find_bw->set_icon_name("ct_find_back");
        button_find_fw->set_icon_name("ct_find_again");
        button_replace->set_icon_name("ct_find_replace");
        button_undo->set_icon_name("ct_undo");
        button_find_fw->grab_focus();

        pDialog->signal_response().connect([pDialog, &s_state, pCtMainWin](int id){
            if (id == 0) {
                pDialog->hide();
                return;
            }
            pDialog->hide();
            if (id == 1) {
                s_state.replace_active = false;
                pCtMainWin->get_ct_actions()->find_again_iter(true/*fromIterativeDialog*/);
            } else if (id == 4) {
                s_state.replace_active = false;
                pCtMainWin->get_ct_actions()->find_back_iter(true/*fromIterativeDialog*/);
            } else if (id == 2) {
                s_state.replace_active = true;
                s_state.replace_subsequent = true;
                pCtMainWin->get_ct_actions()->find_again_iter(true/*fromIterativeDialog*/);
                s_state.replace_subsequent = false;
            } else if (id == 3) {
                pCtMainWin->get_ct_actions()->requested_step_back();
            } else if (id == 0) {
                s_clear_ocr_highlights(pCtMainWin);
            }
        });
        s_state.iteratedfinddialog.reset(pDialog);
    }
    s_state.iteratedfinddialog->present();
#endif
}

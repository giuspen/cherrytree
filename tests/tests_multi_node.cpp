/*
 * tests_multi_node.cpp
 *
 * Copyright 2009-2026
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "tests_multi_node.h"

#include "ct_main_win.h"
#include "ct_actions.h"
#include "ct_codebox.h"
#include "ct_export2html.h"
#include "ct_export2txt.h"
#include "ct_misc_utils.h"
#include "ct_storage_control.h"
#include "tests_common.h"
#include <functional>
#include <sqlite3.h>
#include <unordered_set>

namespace {

void process_gtk_events()
{
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    while (gtk_events_pending()) gtk_main_iteration();
#else
    while (g_main_context_pending(nullptr)) g_main_context_iteration(nullptr, false);
#endif
}

void grab_focus_and_wait(GtkWidget* widget)
{
    gtk_widget_grab_focus(widget);
    process_gtk_events();
#if GTKMM_MAJOR_VERSION >= 4
    // In GTK4, has-focus requires the toplevel window to be active, which can
    // settle asynchronously on Windows after show().
    const gint64 deadline = g_get_monotonic_time() + 500000;
    while (not gtk_widget_has_focus(widget) and g_get_monotonic_time() < deadline) {
        g_usleep(5000);
        process_gtk_events();
    }
#endif
}

void collect_text_views(GtkWidget* widget, std::vector<GtkWidget*>& text_views)
{
    const bool is_main_text_view = GTK_IS_TEXT_VIEW(widget) and
#if GTKMM_MAJOR_VERSION >= 4
        gtk_widget_has_css_class(widget, "ct-view-panel");
#else
        gtk_style_context_has_class(gtk_widget_get_style_context(widget), "ct-view-panel");
#endif
    if (is_main_text_view) text_views.push_back(widget);

#if GTKMM_MAJOR_VERSION >= 4
    for (GtkWidget* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child)) {
        collect_text_views(child, text_views);
    }
#else
    if (GTK_IS_CONTAINER(widget)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* child = children; child; child = child->next) {
            collect_text_views(GTK_WIDGET(child->data), text_views);
        }
        g_list_free(children);
    }
#endif
}

GtkWidget* find_label_with_prefix(GtkWidget* widget, const char* prefix)
{
    if (GTK_IS_LABEL(widget)) {
        const char* text = gtk_label_get_text(GTK_LABEL(widget));
        if (text and g_str_has_prefix(text, prefix)) return widget;
    }
#if GTKMM_MAJOR_VERSION >= 4
    for (GtkWidget* child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child)) {
        if (GtkWidget* match = find_label_with_prefix(child, prefix)) return match;
    }
#else
    if (GTK_IS_CONTAINER(widget)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* child = children; child; child = child->next) {
            if (GtkWidget* match = find_label_with_prefix(GTK_WIDGET(child->data), prefix)) {
                g_list_free(children);
                return match;
            }
        }
        g_list_free(children);
    }
#endif
    return nullptr;
}

void select_primary_nodes(CtMainWin* pWin,
                          const Gtk::TreeModel::iterator& first,
                          const Gtk::TreeModel::iterator& second)
{
    auto selection = pWin->get_tree_view().get_selection();
    selection->unselect_all();
    pWin->get_tree_view().set_cursor_safe(second);
    selection->select(pWin->get_tree_store().get_path(first));
    pWin->show();
    process_gtk_events();
}

void assert_selection_order_and_shared_deduplication(CtMainWin* pWin,
                                                      const Gtk::TreeModel::iterator& first,
                                                      const Gtk::TreeModel::iterator& second)
{
    const auto selected = pWin->selected_tree_iters();
    ASSERT_EQ(2u, selected.size());
    EXPECT_EQ(pWin->get_tree_store().get_path(first), pWin->get_tree_store().get_path(selected[0]));
    EXPECT_EQ(pWin->get_tree_store().get_path(second), pWin->get_tree_store().get_path(selected[1]));

    CtNodeData shared_data{};
    pWin->get_tree_store().get_node_data(first, shared_data, true);
    shared_data.nodeId = -800;
    shared_data.sharedNodesMasterId = selected[0].get_node_id();
    auto shared_iter = pWin->get_tree_store().append_node(&shared_data);
    auto selection = pWin->get_tree_view().get_selection();
    selection->select(pWin->get_tree_store().get_path(shared_iter));
    process_gtk_events();

    const auto selected_with_alias = pWin->selected_tree_iters();
    ASSERT_EQ(2u, selected_with_alias.size());
    EXPECT_EQ(selected[0].get_node_id_data_holder(), selected_with_alias[0].get_node_id_data_holder());
    EXPECT_EQ(selected[1].get_node_id_data_holder(), selected_with_alias[1].get_node_id_data_holder());

    selection->unselect(pWin->get_tree_store().get_path(shared_iter));
    process_gtk_events();
    pWin->get_tree_store().get_store()->erase(shared_iter);
}

void assert_focused_editor_and_tree_targeting(CtMainWin* pWin,
                                               const Gtk::TreeModel::iterator& second)
{
    std::vector<GtkWidget*> text_views;
    collect_text_views(GTK_WIDGET(pWin->getScrolledwindowText().gobj()), text_views);
    ASSERT_GE(text_views.size(), 2u);

    gtk_widget_grab_focus(text_views.back());
    process_gtk_events();
    EXPECT_EQ(gtk_text_view_get_buffer(GTK_TEXT_VIEW(text_views.back())), pWin->curr_buffer()->gobj());
    EXPECT_EQ(pWin->curr_tree_iter().get_node_text_buffer(), pWin->curr_buffer());
    EXPECT_EQ(pWin->get_tree_store().to_ct_tree_iter(second).get_node_id(), pWin->tree_cursor_iter().get_node_id());

    auto active_buffer = pWin->curr_buffer();
    active_buffer->insert(active_buffer->end(), "x");
    auto erase_from = active_buffer->end();
    erase_from.backward_char();
    active_buffer->erase(erase_from, active_buffer->end());
}

void assert_editor_preferences(CtMainWin* pWin)
{
    std::vector<GtkWidget*> text_views;
    collect_text_views(GTK_WIDGET(pWin->getScrolledwindowText().gobj()), text_views);
    ASSERT_GE(text_views.size(), 2u);
    for (GtkWidget* text_view : text_views) {
        EXPECT_TRUE(gtk_source_view_get_show_line_numbers(GTK_SOURCE_VIEW(text_view)));
    }
    for (size_t i = 0; i < text_views.size(); ++i) {
#if GTKMM_MAJOR_VERSION >= 4
        EXPECT_EQ(i + 1 == text_views.size() ? 400 : 0,
                  gtk_text_view_get_bottom_margin(GTK_TEXT_VIEW(text_views[i])));
#else
        EXPECT_EQ(i + 1 != text_views.size(),
                  gtk_style_context_has_class(gtk_widget_get_style_context(text_views[i]),
                                              "ct-view-no-scroll-beyond"));
#endif
    }

    CtConfig* config = pWin->get_ct_config();
    const int old_tabs_width = config->tabsWidth;
    const int old_wrapping_indent = config->wrappingIndent;
    const int old_space_around_lines = config->spaceAroundLines;
    const bool old_line_wrapping = config->lineWrapping;
    const bool old_show_line_numbers = config->showLineNumbers;
    config->tabsWidth = 7;
    config->wrappingIndent = 9;
    config->spaceAroundLines = 6;
    config->lineWrapping = false;
    config->showLineNumbers = false;
    pWin->config_apply();
    for (GtkWidget* text_view : text_views) {
        EXPECT_EQ(7, gtk_source_view_get_tab_width(GTK_SOURCE_VIEW(text_view)));
        EXPECT_EQ(9, gtk_text_view_get_indent(GTK_TEXT_VIEW(text_view)));
        EXPECT_EQ(6, gtk_text_view_get_pixels_above_lines(GTK_TEXT_VIEW(text_view)));
        EXPECT_FALSE(gtk_source_view_get_show_line_numbers(GTK_SOURCE_VIEW(text_view)));
        EXPECT_EQ(GTK_WRAP_NONE, gtk_text_view_get_wrap_mode(GTK_TEXT_VIEW(text_view)));
    }
    config->tabsWidth = old_tabs_width;
    config->wrappingIndent = old_wrapping_indent;
    config->spaceAroundLines = old_space_around_lines;
    config->lineWrapping = old_line_wrapping;
    config->showLineNumbers = old_show_line_numbers;
    pWin->config_apply();
}

void assert_repeated_focus_rebuild_and_teardown(CtMainWin* pWin,
                                                 const Gtk::TreeModel::iterator& second)
{
    auto selection = pWin->get_tree_view().get_selection();
    const auto second_path = pWin->get_tree_store().get_path(second);
    for (unsigned round = 0; round < 5; ++round) {
        std::vector<GtkWidget*> text_views;
        collect_text_views(GTK_WIDGET(pWin->getScrolledwindowText().gobj()), text_views);
        ASSERT_GE(text_views.size(), 2u);
        for (GtkWidget* text_view : text_views) {
            gtk_widget_grab_focus(text_view);
            process_gtk_events();
        }
        gtk_widget_grab_focus(GTK_WIDGET(pWin->get_tree_view().gobj()));
        process_gtk_events();

        selection->unselect(second_path);
        process_gtk_events();
        ASSERT_EQ(1u, pWin->selected_tree_iters().size());

        selection->select(second_path);
        process_gtk_events();
        ASSERT_EQ(2u, pWin->selected_tree_iters().size());
    }
}

void assert_large_documents_use_inner_scrollers(CtMainWin* pWin)
{
    Glib::ustring large_text;
    for (int i = 0; i < 1500; ++i) large_text += "line\n";

    std::vector<Gtk::TreeModel::iterator> large_nodes;
    for (int i = 0; i < 2; ++i) {
        CtNodeData node_data{};
        node_data.nodeId = -900 - i;
        node_data.name = "multi-node-large-" + std::to_string(i);
        node_data.syntax = CtConst::PLAIN_TEXT_ID;
        node_data.pTextBuffer = pWin->get_new_text_buffer(i == 0 ? large_text : Glib::ustring{"line\n"});
        large_nodes.push_back(pWin->get_tree_store().append_node(&node_data));
    }

    auto selection = pWin->get_tree_view().get_selection();
    selection->unselect_all();
    for (const auto& iter : large_nodes) selection->select(pWin->get_tree_store().get_path(iter));
    process_gtk_events();

    std::vector<GtkWidget*> text_views;
    collect_text_views(GTK_WIDGET(pWin->getScrolledwindowText().gobj()), text_views);
    ASSERT_EQ(2u, text_views.size());
    EXPECT_FALSE(gtk_scrolled_window_get_overlay_scrolling(pWin->getScrolledwindowText().gobj()));
    for (GtkWidget* text_view : text_views) {
        EXPECT_TRUE(GTK_IS_SCROLLED_WINDOW(gtk_widget_get_parent(text_view)));
        EXPECT_FALSE(gtk_scrolled_window_get_overlay_scrolling(
            GTK_SCROLLED_WINDOW(gtk_widget_get_parent(text_view))));
    }

    selection->unselect_all();
    process_gtk_events();
    EXPECT_EQ(static_cast<bool>(pWin->get_ct_config()->overlayScroll),
              gtk_scrolled_window_get_overlay_scrolling(pWin->getScrolledwindowText().gobj()));
    for (auto iter = large_nodes.rbegin(); iter != large_nodes.rend(); ++iter) {
        pWin->get_tree_store().get_store()->erase(*iter);
    }
}

void assert_large_selection_is_paged(CtMainWin* pWin)
{
    std::vector<Gtk::TreeModel::iterator> temporary_nodes;
    std::vector<Gtk::TreeModel::Path> selected_paths;
    for (int i = 0; i < 30; ++i) {
        CtNodeData node_data{};
        node_data.nodeId = -1000 - i;
        node_data.name = "multi-node-stress-" + std::to_string(i);
        node_data.syntax = CtConst::PLAIN_TEXT_ID;
        node_data.pTextBuffer = pWin->get_new_text_buffer("line\n");
        auto iter = pWin->get_tree_store().append_node(&node_data);
        temporary_nodes.push_back(iter);
        selected_paths.push_back(pWin->get_tree_store().get_path(iter));
    }

    auto selection = pWin->get_tree_view().get_selection();
    selection->unselect_all();
    for (const auto& path : selected_paths) selection->select(path);
    process_gtk_events();

    std::vector<GtkWidget*> text_views;
    collect_text_views(GTK_WIDGET(pWin->getScrolledwindowText().gobj()), text_views);
    EXPECT_EQ(25u, text_views.size());
    EXPECT_EQ(selected_paths.size(), pWin->selected_tree_iters().size());
    GtkWidget* page_label = find_label_with_prefix(GTK_WIDGET(pWin->gobj()), "Showing selected nodes");
    ASSERT_NE(nullptr, page_label);
    EXPECT_TRUE(gtk_widget_get_visible(page_label));
    EXPECT_FALSE(gtk_widget_is_ancestor(page_label, GTK_WIDGET(pWin->getScrolledwindowText().gobj())));

    auto outer_adjustment = pWin->getScrolledwindowText().get_vadjustment();
    outer_adjustment->set_value(outer_adjustment->get_upper() - outer_adjustment->get_page_size());
    process_gtk_events();
    EXPECT_TRUE(gtk_widget_get_visible(page_label));

    for (GtkWidget* text_view : text_views) {
        gtk_widget_grab_focus(text_view);
        process_gtk_events();
    }
    gtk_widget_grab_focus(GTK_WIDGET(pWin->get_tree_view().gobj()));
    process_gtk_events();

    selection->unselect_all();
    process_gtk_events();
    for (auto iter = temporary_nodes.rbegin(); iter != temporary_nodes.rend(); ++iter) {
        pWin->get_tree_store().get_store()->erase(*iter);
    }
}

void assert_single_editor_transition(CtMainWin* pWin,
                                     const Gtk::TreeModel::iterator& first,
                                     const Gtk::TreeModel::iterator& second)
{
    for (const bool keep_temporary_view : {true, false}) {
        pWin->get_tree_view().set_cursor_safe(second);
        process_gtk_events();
        GtkWidget* permanent_view = GTK_WIDGET(pWin->get_text_view().mm().gobj());
        auto selection = pWin->get_tree_view().get_selection();
        selection->select(pWin->get_tree_store().get_path(first));
        pWin->show();
        process_gtk_events();
        CtTreeIter remaining = pWin->get_tree_store().to_ct_tree_iter(keep_temporary_view ? first : second);
        auto expected_buffer = remaining.get_node_text_buffer();
        std::vector<GtkWidget*> views;
        collect_text_views(GTK_WIDGET(pWin->getScrolledwindowText().gobj()), views);
        GtkWidget* remaining_view{nullptr};
        for (GtkWidget* view : views) {
            if (gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)) == expected_buffer->gobj()) remaining_view = view;
        }
        ASSERT_NE(nullptr, remaining_view);
        EXPECT_EQ(not keep_temporary_view, remaining_view == permanent_view);
        grab_focus_and_wait(remaining_view);
        ASSERT_EQ(remaining.get_node_id(), pWin->curr_tree_iter().get_node_id());
        selection->unselect(pWin->get_tree_store().get_path(keep_temporary_view ? second : first));
        process_gtk_events();
        ASSERT_EQ(1u, pWin->selected_tree_iters().size());
        EXPECT_EQ(permanent_view, GTK_WIDGET(pWin->get_text_view().mm().gobj()));
        ASSERT_EQ(expected_buffer, pWin->curr_buffer());
        EXPECT_EQ(remaining.get_node_id(), pWin->curr_tree_iter().get_node_id());
        int requested_width, requested_height;
        pWin->get_text_view().mm().get_size_request(requested_width, requested_height);
        EXPECT_EQ(-1, requested_height);
        expected_buffer->set_modified(false);
        expected_buffer->insert(expected_buffer->end(), "x");
        const auto& pending = pWin->get_ct_storage()->get_storage_sync_pending()->nodes_to_write_dict;
        const auto found = pending.find(remaining.get_node_id_data_holder());
        EXPECT_TRUE(found != pending.end() and found->second.buff);
        auto erase_from = expected_buffer->end();
        erase_from.backward_char();
        expected_buffer->erase(erase_from, expected_buffer->end());
    }
}

#if GTKMM_MAJOR_VERSION < 4
void assert_modified_double_click_does_not_expand(CtMainWin* pWin, const CtTreeIter& node)
{
    auto& view = pWin->get_tree_view();
    auto path = pWin->get_tree_store().get_path(node);
    const bool old_click_expand = pWin->get_ct_config()->treeClickExpand;
    auto restore = scope_guard([&](void*) {
        pWin->get_ct_config()->treeClickExpand = old_click_expand;
        view.collapse_row(path);
    });
    view.set_cursor_safe(node);
    view.scroll_to_row(path);
    process_gtk_events();

    GdkRectangle area;
    gtk_tree_view_get_cell_area(view.gobj(), path.gobj(), nullptr, &area);
    auto double_click = [&](GdkModifierType modifiers) {
        GdkEvent* event = gdk_event_new(GDK_2BUTTON_PRESS);
        event->button.window = GDK_WINDOW(g_object_ref(gtk_tree_view_get_bin_window(view.gobj())));
        event->button.send_event = TRUE;
        event->button.time = GDK_CURRENT_TIME;
        event->button.x = area.x + area.width / 2;
        event->button.y = area.y + area.height / 2;
        event->button.state = modifiers;
        event->button.button = 1;
        const bool handled = gtk_widget_event(GTK_WIDGET(view.gobj()), event);
        gdk_event_free(event);
        return handled;
    };

    for (const bool click_expand : {false, true}) {
        pWin->get_ct_config()->treeClickExpand = click_expand;
        for (const auto modifiers : {GDK_CONTROL_MASK, GDK_SHIFT_MASK}) {
            view.collapse_row(path);
            EXPECT_TRUE(double_click(modifiers));
            EXPECT_FALSE(view.row_expanded(path));
            view.expand_row(path, false);
            EXPECT_TRUE(double_click(modifiers));
            EXPECT_TRUE(view.row_expanded(path));
        }
        view.collapse_row(path);
        if (click_expand) {
            double_click(static_cast<GdkModifierType>(0));
        }
        else {
            gtk_tree_view_row_activated(view.gobj(), path.gobj(), gtk_tree_view_get_column(view.gobj(), 0));
        }
        EXPECT_TRUE(view.row_expanded(path));
    }
}
#endif

void assert_multi_node_movement(CtMainWin* pWin, Gtk::TreeModel::iterator original_cursor)
{
    auto& store = pWin->get_tree_store();
    auto& view = pWin->get_tree_view();
    auto& actions = *pWin->get_ct_actions();
    std::vector<gint64> temporary_ids;
    auto cleanup = scope_guard([&](void*) {
        pWin->resetPrevTreeIter();
        view.set_cursor_safe(original_cursor);
        process_gtk_events();
        for (auto id = temporary_ids.rbegin(); id != temporary_ids.rend(); ++id) {
            if (auto iter = store.get_node_from_node_id(*id)) store.get_store()->erase(iter);
        }
        store.pending_rm_db_nodes(temporary_ids);
        store.nodes_sequences_fix({}, true);
    });
    auto add_node = [&](gint64 parent_id = -1, gint64 master_id = 0) {
        CtNodeData data{};
        data.nodeId = store.node_id_get();
        data.name = "movement-test-" + std::to_string(data.nodeId);
        data.syntax = CtConst::PLAIN_TEXT_ID;
        data.pTextBuffer = pWin->get_new_text_buffer("movement\n");
        data.sharedNodesMasterId = master_id;
        Gtk::TreeModel::iterator parent = store.get_node_from_node_id(parent_id);
        data.sequence = (parent ? parent->children().size() : store.get_store()->children().size()) + 1;
        store.append_node(&data, parent ? &parent : nullptr);
        temporary_ids.push_back(data.nodeId);
        return data.nodeId;
    };
    auto children = [&](gint64 parent_id) {
        auto parent = store.get_node_from_node_id(parent_id);
        std::vector<gint64> ids;
        auto rows = parent ? parent->children() : store.get_store()->children();
        for (auto iter = rows.begin(); iter != rows.end(); ++iter) {
            ids.push_back(store.to_ct_tree_iter(iter).get_node_id());
        }
        return ids;
    };
    auto select_nodes = [&](const std::vector<gint64>& ids) {
        pWin->restore_tree_selection(ids, ids.front());
        process_gtk_events();
    };
    const gint64 root = add_node();
    const gint64 a = add_node(root), b = add_node(root), c = add_node(root);
    const gint64 d = add_node(root), e = add_node(root), child = add_node(b);
    const gint64 existing_child = add_node(e);
    const std::vector<gint64> initial{a, b, c, d, e};
    const auto b_buffer = store.get_node_from_node_id(b).get_node_text_buffer();
    store.nodes_sequences_fix({}, true);
    pWin->show();
#if GTKMM_MAJOR_VERSION < 4
    process_gtk_events();
    assert_modified_double_click_does_not_expand(pWin, store.get_node_from_node_id(root));
#endif
    // Disjoint roots move one position without changing their relative order.
    select_nodes({b, d});
    const auto& pending = pWin->get_ct_storage()->get_storage_sync_pending()->nodes_to_write_dict;
    for (const auto id : {b, d}) {
        const auto entry = pending.find(id);
        EXPECT_TRUE(entry == pending.end() or not entry->second.hier);
    }
    actions.node_up();
    ASSERT_NE(pending.end(), pending.find(b));
    ASSERT_NE(pending.end(), pending.find(d));
    EXPECT_TRUE(pending.at(b).hier);
    EXPECT_TRUE(pending.at(d).hier);
    EXPECT_EQ((std::vector<gint64>{b, a, d, c, e}), children(root));
    EXPECT_EQ((std::vector<gint64>{b, d}), pWin->selected_tree_node_ids());
    actions.node_down();
    EXPECT_EQ(initial, children(root));
    select_nodes({b, child, c});
    const auto roots = pWin->selected_tree_root_iters();
    ASSERT_EQ(2u, roots.size());
    EXPECT_EQ(b, roots[0].get_node_id());
    EXPECT_EQ(c, roots[1].get_node_id());
    actions.node_up();
    EXPECT_EQ((std::vector<gint64>{b, c, a, d, e}), children(root));
    actions.node_up(); // Already at the upper boundary: the group stays put.
    EXPECT_EQ((std::vector<gint64>{b, c, a, d, e}), children(root));
    actions.node_down();
    EXPECT_EQ(initial, children(root));
    EXPECT_EQ((std::vector<gint64>{b, child, c}), pWin->selected_tree_node_ids());
    actions.node_right();
    EXPECT_EQ((std::vector<gint64>{a, d, e}), children(root));
    EXPECT_EQ((std::vector<gint64>{b, c}), children(a));
    EXPECT_EQ((std::vector<gint64>{child}), children(b));
    EXPECT_EQ(b_buffer, store.get_node_from_node_id(b).get_node_text_buffer());
    EXPECT_EQ((std::vector<gint64>{b, child, c}), pWin->selected_tree_node_ids());
    ASSERT_NE(pending.end(), pending.find(b));
    ASSERT_NE(pending.end(), pending.find(c));
    EXPECT_TRUE(pending.at(b).hier);
    EXPECT_TRUE(pending.at(c).hier);
    actions.node_left();
    EXPECT_EQ(initial, children(root));
    // The same batch operation is used by drag and drop.
    actions.nodes_move_after({b, c}, store.get_node_from_node_id(e), {}, true);
    EXPECT_EQ((std::vector<gint64>{b, c, existing_child}), children(e));
    actions.nodes_move_after({b, c}, store.get_node_from_node_id(root), store.get_node_from_node_id(a));
    EXPECT_EQ(initial, children(root));
    EXPECT_EQ((std::vector<gint64>{existing_child}), children(e));
    // Inserting at root level must not dereference a missing parent iterator.
    actions.nodes_move_after({b, c}, {}, {}, true);
    const auto top_level = children(-1);
    ASSERT_GE(top_level.size(), 2u);
    EXPECT_EQ(b, top_level[0]);
    EXPECT_EQ(c, top_level[1]);
    actions.nodes_move_after({b, c}, store.get_node_from_node_id(root), store.get_node_from_node_id(a));
    EXPECT_EQ(initial, children(root));
    // Shift leaves a collapsed destination closed and does not relocate the cursor.
    view.set_cursor_safe(store.get_node_from_node_id(d));
    auto selection = view.get_selection();
    selection->select(store.get_path(store.get_node_from_node_id(b)));
    selection->select(store.get_path(store.get_node_from_node_id(c)));
    selection->unselect(store.get_path(store.get_node_from_node_id(d)));
    view.collapse_row(store.get_path(store.get_node_from_node_id(e)));
    ASSERT_EQ(d, pWin->tree_cursor_iter().get_node_id());
    actions.nodes_move_after({b, c}, store.get_node_from_node_id(e), {}, false, true);
    process_gtk_events();
    EXPECT_FALSE(view.row_expanded(store.get_path(store.get_node_from_node_id(e))));
    EXPECT_EQ(d, pWin->tree_cursor_iter().get_node_id());
    EXPECT_EQ((std::vector<gint64>{existing_child, b, c}), children(e));
    select_nodes({b, c});
    actions.nodes_move_after({b, c}, store.get_node_from_node_id(root), store.get_node_from_node_id(a));
    EXPECT_EQ(initial, children(root));
    select_nodes({d, e});
    actions.node_down(); // Lower boundary.
    EXPECT_EQ(initial, children(root));
    const gint64 alias = add_node(root, b);
    select_nodes({b, alias});
    EXPECT_EQ(1u, pWin->selected_tree_iters().size());
    EXPECT_EQ(2u, pWin->selected_tree_root_iters().size());
    actions.node_right();
    EXPECT_EQ((std::vector<gint64>{b, alias}), children(a));
    EXPECT_EQ((std::vector<gint64>{child}), children(b));
}

void assert_move_selection_with_codebox(CtMainWin* pWin, Gtk::TreeModel::iterator original_cursor)
{
    auto& store = pWin->get_tree_store();
    auto& view = pWin->get_tree_view();
    auto& actions = *pWin->get_ct_actions();
    std::vector<gint64> ids;
    auto cleanup = scope_guard([&](void*) {
        pWin->resetPrevTreeIter();
        view.set_cursor_safe(original_cursor);
        process_gtk_events();
        if (auto master = store.get_node_from_node_id(ids.front())) master.remove_all_embedded_widgets();
        for (auto id = ids.rbegin(); id != ids.rend(); ++id) {
            if (auto iter = store.get_node_from_node_id(*id)) store.get_store()->erase(iter);
        }
        store.pending_rm_db_nodes(ids);
        store.nodes_sequences_fix({}, true);
    });
    auto add_node = [&](gint64 parent_id, const std::string& syntax, gint64 master_id = 0) {
        CtNodeData data{};
        data.nodeId = store.node_id_get();
        data.name = "move-codebox-" + std::to_string(data.nodeId);
        data.syntax = syntax;
        data.pTextBuffer = pWin->get_new_text_buffer("content");
        data.sharedNodesMasterId = master_id;
        Gtk::TreeModel::iterator parent = store.get_node_from_node_id(parent_id);
        data.sequence = (parent ? parent->children().size() : store.get_store()->children().size()) + 1;
        store.append_node(&data, parent ? &parent : nullptr);
        ids.push_back(data.nodeId);
        return data.nodeId;
    };

    const gint64 master_id = add_node(-1, CtConst::RICH_TEXT_ID);
    const gint64 source = add_node(-1, CtConst::PLAIN_TEXT_ID);
    const gint64 first = add_node(source, CtConst::PLAIN_TEXT_ID);
    const gint64 second = add_node(source, CtConst::PLAIN_TEXT_ID);
    const gint64 destination = add_node(-1, CtConst::PLAIN_TEXT_ID);
    const gint64 previous = add_node(destination, CtConst::PLAIN_TEXT_ID);
    const gint64 shared = add_node(destination, CtConst::RICH_TEXT_ID, master_id);
    auto master = store.get_node_from_node_id(master_id);
    auto* codebox = new CtCodebox{pWin, "print('test')", "python", 200, 100, 0, "", true, true, false};
    codebox->insertInTextBuffer(master.get_node_text_buffer());
    store.addAnchoredWidgets(master, {codebox}, nullptr);
    int codebox_mark_sets = 0;
    auto mark_connection = codebox->get_buffer()->signal_mark_set().connect(
        [&](const Gtk::TextIter&, const Glib::RefPtr<Gtk::TextMark>&) { ++codebox_mark_sets; });

    pWin->show();
    pWin->restore_tree_selection({first, second}, first);
    actions.nodes_move_after({first, second}, store.get_node_from_node_id(destination),
                             store.get_node_from_node_id(previous));
    process_gtk_events();
    pWin->restore_tree_selection({second}, second);
    process_gtk_events();
    codebox_mark_sets = 0;
    actions.nodes_move_after({second}, store.get_node_from_node_id(destination),
                             store.get_node_from_node_id(previous));
    process_gtk_events();
    EXPECT_GT(codebox_mark_sets, 0);
    EXPECT_EQ(second, pWin->curr_tree_iter().get_node_id());
    EXPECT_EQ(destination, store.get_node_from_node_id(shared).parent().get_node_id());
    mark_connection.disconnect();
}

void assert_multi_node_selected_actions(CtMainWin* pWin,
                                        Gtk::TreeModel::iterator original_cursor)
{
    auto& store = pWin->get_tree_store();
    auto& view = pWin->get_tree_view();
    auto& actions = *pWin->get_ct_actions();
    gint64 root_id{-1};
    auto cleanup = scope_guard([&](void*) {
        pWin->resetPrevTreeIter();
        view.set_cursor_safe(original_cursor);
        process_gtk_events();
        std::vector<gint64> node_ids;
        std::function<void(CtTreeIter)> collect_ids;
        collect_ids = [&](CtTreeIter iter) {
            node_ids.push_back(iter.get_node_id());
            pWin->get_state_machine().delete_states(iter.get_node_id_data_holder());
            for (auto child = iter->children().begin(); child; ++child) {
                collect_ids(store.to_ct_tree_iter(child));
            }
        };
        if (CtTreeIter root = store.get_node_from_node_id(root_id)) {
            collect_ids(root);
            store.get_store()->erase(root);
        }
        store.pending_rm_db_nodes(node_ids);
        store.nodes_sequences_fix({}, true);
    });
    auto add_node = [&](gint64 parent_id, const std::string& name,
                        const std::string& syntax, const std::string& text) {
        CtNodeData data{};
        data.nodeId = store.node_id_get();
        data.name = name;
        data.syntax = syntax;
        data.pTextBuffer = pWin->get_new_text_buffer(text);
        Gtk::TreeModel::iterator parent = store.get_node_from_node_id(parent_id);
        data.sequence = parent ? parent->children().size() + 1
                               : store.get_store()->children().size() + 1;
        return store.append_node(&data, parent ? &parent : nullptr);
    };
    auto child_ids = [&](gint64 parent_id) {
        Gtk::TreeModel::iterator parent = store.get_node_from_node_id(parent_id);
        std::vector<gint64> ids;
        for (auto child = parent->children().begin(); child; ++child) {
            ids.push_back(store.to_ct_tree_iter(child).get_node_id());
        }
        return ids;
    };
    auto new_ids = [](const std::vector<gint64>& before,
                      const std::vector<gint64>& after) {
        const std::unordered_set<gint64> old_ids(before.begin(), before.end());
        std::vector<gint64> added;
        for (const gint64 id : after) {
            if (old_ids.count(id) == 0) added.push_back(id);
        }
        return added;
    };
    auto select_nodes = [&](gint64 first_id, gint64 second_id, gint64 cursor_id) {
        pWin->restore_tree_selection({first_id, second_id}, cursor_id);
        process_gtk_events();
    };

    Gtk::TreeModel::iterator root = add_node(-1, "batch-action-root", CtConst::RICH_TEXT_ID, "");
    root_id = store.to_ct_tree_iter(root).get_node_id();
    const gint64 a = store.to_ct_tree_iter(add_node(root_id, "batch-action-a", CtConst::RICH_TEXT_ID, "a")).get_node_id();
    const gint64 b = store.to_ct_tree_iter(add_node(root_id, "batch-action-b", CtConst::PLAIN_TEXT_ID, "b")).get_node_id();
    const gint64 child_a = store.to_ct_tree_iter(add_node(a, "batch-action-child-a", CtConst::PLAIN_TEXT_ID, "child a")).get_node_id();
    const gint64 child_b = store.to_ct_tree_iter(add_node(b, "batch-action-child-b", CtConst::RICH_TEXT_ID, "child b")).get_node_id();
    add_node(a, "z-child-a", CtConst::PLAIN_TEXT_ID, "z");
    add_node(a, "a-child-a", CtConst::PLAIN_TEXT_ID, "a");
    add_node(b, "z-child-b", CtConst::RICH_TEXT_ID, "z");
    add_node(b, "a-child-b", CtConst::RICH_TEXT_ID, "a");
    store.nodes_sequences_fix({}, true);
    pWin->show();

    select_nodes(a, b, b);
    auto before = child_ids(root_id);
    actions.node_duplicate();
    process_gtk_events();
    auto added = new_ids(before, child_ids(root_id));
    ASSERT_EQ(2u, added.size());

    select_nodes(a, b, b);
    before = child_ids(root_id);
    actions.node_subnodes_duplicate();
    process_gtk_events();
    added = new_ids(before, child_ids(root_id));
    ASSERT_EQ(2u, added.size());
    EXPECT_EQ(child_ids(a).size(), child_ids(added[0]).size());
    EXPECT_EQ(child_ids(b).size(), child_ids(added[1]).size());

    select_nodes(a, b, b);
    before = child_ids(root_id);
    actions.node_make_shared();
    process_gtk_events();
    added = new_ids(before, child_ids(root_id));
    ASSERT_EQ(2u, added.size());
    EXPECT_EQ(store.get_node_from_node_id(a).get_node_id_data_holder(),
              store.get_node_from_node_id(added[0]).get_node_id_data_holder());
    EXPECT_EQ(store.get_node_from_node_id(b).get_node_id_data_holder(),
              store.get_node_from_node_id(added[1]).get_node_id_data_holder());

    store.get_node_from_node_id(a).set_node_read_only(false);
    store.get_node_from_node_id(b).set_node_read_only(true);
    select_nodes(a, b, a);
    actions.node_toggle_read_only();
    EXPECT_TRUE(store.get_node_from_node_id(a).get_node_read_only());
    EXPECT_TRUE(store.get_node_from_node_id(b).get_node_read_only());
    select_nodes(a, b, b);
    actions.node_toggle_read_only();
    EXPECT_FALSE(store.get_node_from_node_id(a).get_node_read_only());
    EXPECT_FALSE(store.get_node_from_node_id(b).get_node_read_only());

    select_nodes(child_a, child_b, child_a);
    actions.node_siblings_sort_ascending();
    EXPECT_EQ("a-child-a", store.get_node_from_node_id(child_ids(a).front()).get_node_name().raw());
    EXPECT_EQ("a-child-b", store.get_node_from_node_id(child_ids(b).front()).get_node_name().raw());

    select_nodes(a, b, b);
    actions.bookmark_curr_node();
    EXPECT_TRUE(store.is_node_bookmarked(a));
    EXPECT_TRUE(store.is_node_bookmarked(b));
    actions.bookmark_curr_node_remove();
    EXPECT_FALSE(store.is_node_bookmarked(a));
    EXPECT_FALSE(store.is_node_bookmarked(b));

    select_nodes(a, b, b);
    actions.node_inherit_syntax();
    EXPECT_EQ(CtConst::RICH_TEXT_ID, store.get_node_from_node_id(child_a).get_node_syntax_highlighting());
    EXPECT_EQ(CtConst::PLAIN_TEXT_ID, store.get_node_from_node_id(child_b).get_node_syntax_highlighting());

    select_nodes(a, b, b);
    const size_t a_child_count = child_ids(a).size();
    const size_t b_child_count = child_ids(b).size();
    actions.node_date_from_sel();
    EXPECT_EQ(a_child_count + 1, child_ids(a).size());
    EXPECT_EQ(b_child_count + 1, child_ids(b).size());

    GError* temp_error{nullptr};
    gchar* temp_dir_raw = g_dir_make_tmp("cherrytree-multi-export-XXXXXX", &temp_error);
    ASSERT_NE(nullptr, temp_dir_raw) << (temp_error ? temp_error->message : "");
    const fs::path temp_dir{temp_dir_raw};
    g_free(temp_dir_raw);
    if (temp_error) g_error_free(temp_error);
    auto remove_temp_dir = scope_guard([&](void*) { fs::remove_all(temp_dir); });
    const fs::path selected_nodes_txt = temp_dir / "selected-nodes.txt";
    const std::vector<CtTreeIter> export_roots{
        store.get_node_from_node_id(a),
        store.get_node_from_node_id(b)
    };
    CtExportOptions export_options{};
    export_options.include_node_name = true;
    export_options.single_file = true;
    CtExport2Txt{pWin}.nodes_all_export_to_txt(
        false, "", selected_nodes_txt, export_options, export_roots, false);
    const Glib::ustring selected_nodes_text = Glib::file_get_contents(selected_nodes_txt.string());
    EXPECT_NE(std::string::npos, selected_nodes_text.find("batch-action-a"));
    EXPECT_NE(std::string::npos, selected_nodes_text.find("batch-action-b"));
    EXPECT_EQ(std::string::npos, selected_nodes_text.find("batch-action-child-a"));

    CtExport2Txt{pWin}.nodes_all_export_to_txt(
        false, "", selected_nodes_txt, export_options, export_roots, true);
    const Glib::ustring selected_subtrees_text = Glib::file_get_contents(selected_nodes_txt.string());
    EXPECT_NE(std::string::npos, selected_subtrees_text.find("batch-action-child-a"));
    EXPECT_NE(std::string::npos, selected_subtrees_text.find("batch-action-child-b"));

    const fs::path selected_nodes_dir = temp_dir / "selected-nodes";
    ASSERT_EQ(0, g_mkdir_with_parents(selected_nodes_dir.c_str(), 0755));
    CtExportOptions separate_files = export_options;
    separate_files.single_file = false;
    CtExport2Txt{pWin}.nodes_all_export_to_txt(
        false, selected_nodes_dir, "", separate_files, export_roots, false/*include_subnodes*/);
    ASSERT_EQ(2u, fs::get_dir_entries(selected_nodes_dir).size());
    Glib::ustring combined_text;
    for (const auto& export_root : export_roots) {
        const fs::path file = selected_nodes_dir / CtMiscUtil::get_node_hierarchical_name(
            export_root, "--", true, true, true, ".txt");
        ASSERT_TRUE(fs::is_regular_file(file));
        const Glib::ustring text = Glib::file_get_contents(file.string());
        EXPECT_NE(std::string::npos, text.find(export_root.get_node_name()));
        combined_text += text;
    }
    EXPECT_EQ(selected_nodes_text, combined_text);

    for (const bool include_names : {true, false}) {
        CtExport2Html html{pWin};
        fs::path output_dir;
        ASSERT_TRUE(html.prepare_html_folder(temp_dir, include_names ? "named" : "unnamed", false, output_dir));
        export_options.include_node_name = include_names;
        html.nodes_all_export_to_single_html(false, export_options, export_roots);
        const std::string page = Glib::file_get_contents((output_dir / "index.html").string());
        EXPECT_EQ(include_names, page.find(">batch-action-a</h1>") != std::string::npos);
        EXPECT_EQ(include_names, page.find(">batch-action-child-b</h1>") != std::string::npos);
        EXPECT_NE(std::string::npos, page.find("child a"));
        EXPECT_NE(std::string::npos, page.find("<a name="));
    }

    {
        CtExport2Html html{pWin};
        fs::path output_dir;
        ASSERT_TRUE(html.prepare_html_folder(temp_dir, "roots-only", false, output_dir));
        export_options.include_node_name = true;
        html.nodes_all_export_to_single_html(false, export_options, export_roots, false/*include_subnodes*/);
        const std::string page = Glib::file_get_contents((output_dir / "index.html").string());
        const auto first = page.find(">batch-action-a</h1>");
        const auto second = page.find(">batch-action-b</h1>");
        EXPECT_NE(std::string::npos, second);
        EXPECT_LT(first, second);
        EXPECT_EQ(std::string::npos, page.find("batch-action-child-"));
        EXPECT_EQ(std::string::npos, page.find("child a"));
        EXPECT_EQ(std::string::npos, page.find("child b"));
    }

    // Selecting an ancestor and its descendant together with Selected Nodes Only
    // must include both nodes across TXT, HTML, and CT storage exports.
    select_nodes(a, child_a, child_a);
    {
        const auto roots = pWin->selected_tree_root_iters_or_cursor();
        ASSERT_EQ(1u, roots.size());
        EXPECT_EQ(a, roots[0].get_node_id());

        const auto selected = pWin->selected_tree_iters_or_cursor();
        ASSERT_EQ(2u, selected.size());
        EXPECT_EQ(a, selected[0].get_node_id());
        EXPECT_EQ(child_a, selected[1].get_node_id());

        const fs::path ancestor_child_txt = temp_dir / "ancestor-child.txt";
        export_options.include_node_name = true;
        export_options.single_file = true;
        CtExport2Txt{pWin}.nodes_all_export_to_txt(
            false, "", ancestor_child_txt, export_options, selected, false/*include_subnodes*/);
        const Glib::ustring txt = Glib::file_get_contents(ancestor_child_txt.string());
        EXPECT_NE(std::string::npos, txt.find("batch-action-a"));
        EXPECT_NE(std::string::npos, txt.find("batch-action-child-a"));
        EXPECT_EQ(std::string::npos, txt.find("batch-action-b"));
        EXPECT_EQ(std::string::npos, txt.find("z-child-a"));

        CtExport2Html html{pWin};
        fs::path output_dir;
        ASSERT_TRUE(html.prepare_html_folder(temp_dir, "ancestor-child", false, output_dir));
        html.nodes_all_export_to_single_html(false, export_options, selected, false/*include_subnodes*/);
        const std::string page = Glib::file_get_contents((output_dir / "index.html").string());
        const auto first = page.find("<h1 class='title level-1'>batch-action-a</h1>");
        const auto second = page.find("<h1 class='title level-2'>batch-action-child-a</h1>");
        EXPECT_NE(std::string::npos, first);
        EXPECT_NE(std::string::npos, second);
        EXPECT_LT(first, second);
        EXPECT_EQ(std::string::npos, page.find("batch-action-b"));
        EXPECT_EQ(std::string::npos, page.find("z-child-a"));

        // Verify multiple-file HTML export generates index.html with nested subtree.
        {
            CtExport2Html multi_html{pWin};
            fs::path multi_dir;
            ASSERT_TRUE(multi_html.prepare_html_folder(temp_dir, "ancestor-child-multi", false, multi_dir));
            CtExportOptions multi_opts = export_options;
            multi_opts.single_file = false;
            multi_opts.index_in_page = false;
            multi_html.nodes_all_export_to_multiple_html(false, multi_opts, selected, false/*include_subnodes*/);
            const fs::path index_path = multi_dir / "index.html";
            ASSERT_TRUE(fs::is_regular_file(index_path));
            EXPECT_TRUE(fs::is_regular_file(multi_dir / "images" / "home.svg"));
            const std::string index_html = Glib::file_get_contents(index_path.string());
            const auto pos_a = index_html.find("batch-action-a</a>");
            const auto pos_subtree = index_html.find("<ul class='subtree'>");
            const auto pos_child_a = index_html.find("batch-action-child-a</a>");
            EXPECT_NE(std::string::npos, pos_a);
            EXPECT_NE(std::string::npos, pos_subtree);
            EXPECT_NE(std::string::npos, pos_child_a);
            EXPECT_LT(pos_a, pos_subtree);
            EXPECT_LT(pos_subtree, pos_child_a);
            EXPECT_EQ(std::string::npos, index_html.find("batch-action-b"));
            EXPECT_EQ(std::string::npos, index_html.find("z-child-a"));
        }

        // Verify XML (.ctd) export of Selected Nodes Only contains both nodes nested properly.
        const fs::path ctd_path = temp_dir / "ancestor-child.ctd";
        Glib::ustring error;
        std::unique_ptr<CtStorageControl> ctd_storage{CtStorageControl::save_as(
            pWin, ctd_path, CtDocType::XML, "", error, CtExporting::CURRENT_NODE, 0, -1)};
        ASSERT_NE(nullptr, ctd_storage) << error.raw();
        ctd_storage.reset();
        const std::string ctd_content = Glib::file_get_contents(ctd_path.string());
        const auto xml_a_pos = ctd_content.find("name=\"batch-action-a\"");
        const auto xml_child_pos = ctd_content.find("name=\"batch-action-child-a\"");
        const auto xml_close_a = ctd_content.rfind("</node>");
        EXPECT_NE(std::string::npos, xml_a_pos);
        EXPECT_NE(std::string::npos, xml_child_pos);
        EXPECT_LT(xml_a_pos, xml_child_pos);
        EXPECT_LT(xml_child_pos, xml_close_a);
        EXPECT_EQ(std::string::npos, ctd_content.find("name=\"batch-action-b\""));
        EXPECT_EQ(std::string::npos, ctd_content.find("name=\"z-child-a\""));

        // Verify SQLite (.ctb) export of Selected Nodes Only nests child_a under a.
        const fs::path ctb_path = temp_dir / "ancestor-child.ctb";
        std::unique_ptr<CtStorageControl> ctb_storage{CtStorageControl::save_as(
            pWin, ctb_path, CtDocType::SQLite, "", error, CtExporting::CURRENT_NODE, 0, -1)};
        ASSERT_NE(nullptr, ctb_storage) << error.raw();
        ctb_storage.reset();
        {
            sqlite3* pDb{nullptr};
            ASSERT_EQ(SQLITE_OK, sqlite3_open_v2(ctb_path.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr));
            auto close_db = scope_guard([&](void*) { if (pDb) sqlite3_close(pDb); });
            sqlite3_stmt* pStmt{nullptr};
            ASSERT_EQ(SQLITE_OK, sqlite3_prepare_v2(pDb, "SELECT node_id, father_id FROM children ORDER BY father_id, sequence", -1, &pStmt, nullptr));
            auto finalize_stmt = scope_guard([&](void*) { if (pStmt) sqlite3_finalize(pStmt); });
            std::vector<std::pair<gint64, gint64>> exported_edges;
            while (sqlite3_step(pStmt) == SQLITE_ROW) {
                exported_edges.emplace_back(sqlite3_column_int64(pStmt, 0), sqlite3_column_int64(pStmt, 1));
            }
            EXPECT_EQ((std::vector<std::pair<gint64, gint64>>{{a, 0}, {child_a, a}}), exported_edges);
        }

        // Verify MultiFile export of Selected Nodes Only nests child_a under a.
        const fs::path mf_path = temp_dir / "ancestor-child-mf";
        std::unique_ptr<CtStorageControl> mf_storage{CtStorageControl::save_as(
            pWin, mf_path, CtDocType::MultiFile, "", error, CtExporting::CURRENT_NODE, 0, -1)};
        ASSERT_NE(nullptr, mf_storage) << error.raw();
        mf_storage.reset();
        EXPECT_TRUE(fs::is_directory(mf_path / std::to_string(a)));
        EXPECT_TRUE(fs::is_directory(mf_path / std::to_string(a) / std::to_string(child_a)));
        EXPECT_FALSE(fs::is_directory(mf_path / std::to_string(child_a)));
        EXPECT_FALSE(fs::is_directory(mf_path / std::to_string(b)));
        EXPECT_EQ(std::to_string(child_a), Glib::file_get_contents((mf_path / std::to_string(a) / "subnodes.lst").string()));
    }

    // Selecting an ancestor and grandchild while skipping the middle node
    // attaches the grandchild directly under the ancestor.
    select_nodes(root_id, child_a, child_a);
    {
        const auto hierarchy = CtSelectedHierarchy::build(pWin->selected_tree_iters_or_cursor());
        ASSERT_EQ(1u, hierarchy.roots.size());
        EXPECT_EQ(root_id, hierarchy.roots[0].get_node_id());
        const auto& children = hierarchy.children_of(root_id);
        ASSERT_EQ(1u, children.size());
        EXPECT_EQ(child_a, children[0].get_node_id());
    }

    view.set_cursor_safe(store.get_node_from_node_id(a));
    before = child_ids(root_id);
    actions.node_subnodes_paste2({a, b}, pWin);
    process_gtk_events();
    added = new_ids(before, child_ids(root_id));
    ASSERT_EQ(2u, added.size());
    EXPECT_EQ(child_ids(a).size(), child_ids(added[0]).size());
    EXPECT_EQ(child_ids(b).size(), child_ids(added[1]).size());
}

}

void assert_multi_node_selection(CtMainWin* pWin)
{
    auto first = pWin->get_tree_store().get_iter_first();
    if (not first) return;
    auto second = first;
    ++second;
    if (not second) return;

    const bool show_line_numbers = pWin->get_ct_config()->showLineNumbers;
    const bool scroll_beyond_last_line = pWin->get_ct_config()->scrollBeyondLastLine;
    pWin->get_ct_config()->showLineNumbers = true;
    pWin->set_show_line_numbers(true);
    pWin->get_ct_config()->scrollBeyondLastLine = true;
    pWin->update_theme();
    pWin->set_scroll_beyond_last_line(true);

    static bool movement_scenarios_done{false};
    if (not movement_scenarios_done) {
        movement_scenarios_done = true;
        assert_multi_node_movement(pWin, first);
        assert_move_selection_with_codebox(pWin, first);
    }
    static bool selected_action_scenarios_done{false};
    if (not selected_action_scenarios_done) {
        selected_action_scenarios_done = true;
        assert_multi_node_selected_actions(pWin, first);
    }
    assert_single_editor_transition(pWin, first, second);
    select_primary_nodes(pWin, first, second);
    assert_selection_order_and_shared_deduplication(pWin, first, second);
    assert_focused_editor_and_tree_targeting(pWin, second);
    assert_editor_preferences(pWin);
    assert_repeated_focus_rebuild_and_teardown(pWin, second);

    static bool large_selection_stress_done{false};
    if (not large_selection_stress_done) {
        large_selection_stress_done = true;
        assert_large_documents_use_inner_scrollers(pWin);
        assert_large_selection_is_paged(pWin);
    }

    pWin->get_tree_view().set_cursor_safe(first);
    process_gtk_events();
    pWin->get_ct_config()->showLineNumbers = show_line_numbers;
    pWin->set_show_line_numbers(show_line_numbers);
    pWin->get_ct_config()->scrollBeyondLastLine = scroll_beyond_last_line;
    pWin->update_theme();
    pWin->set_scroll_beyond_last_line(scroll_beyond_last_line);
    pWin->hide();
}

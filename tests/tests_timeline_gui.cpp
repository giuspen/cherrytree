/*
 * tests_timeline_gui.cpp
 *
 * Integration tests for the timeline panel: entry creation, offset
 * adjustment, grouping, flash, and persistence.
 * Cross-comparison tests: every undo/redo operation produces a matching
 * timeline entry, and clicking that entry triggers a bounding box flash.
 *
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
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

#include "tests_common.h"
#include "ct_app.h"
#include "ct_command_bridge.h"
#include "ct_timeline_panel.h"
#include "ct_text_commands.h"
#include "ct_widget_commands.h"
#include "ct_actions.h"
#include "ct_codebox.h"
#include "ct_table.h"
#include "ct_image.h"
#include "ct_drawing_commands.h"
#include "ct_misc_utils.h"
#include <gtest/gtest.h>
#include <set>
#include <tuple>
#include <functional>

// The path of an action row in the timeline: the actions of all the entries counted
// newest first, as get_all_entries() lists them
static Gtk::TreePath timeline_action_path(CtTimelinePanel* panel, const size_t actionIdx)
{
    auto store = panel->getTreeView().get_model();
    size_t idx{0};
    for (const auto& group : store->children()) {
        for (const auto& row : group.children()) {
            if (idx++ == actionIdx) return store->get_path(row);
        }
    }
    return Gtk::TreePath{};
}

class TestTimelineApp : public CtApp
{
public:
    TestTimelineApp() : CtApp{"_test_timeline", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
    void _run_tests(CtMainWin* pWin);
};

void TestTimelineApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_документ.ctb";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));

    pWin->show_all();
    pWin->hide();
    while (gtk_events_pending()) gtk_main_iteration_do(false);

    _run_tests(pWin);

    pWin->force_exit() = true;
    remove_window(*pWin);
}

void TestTimelineApp::_run_tests(CtMainWin* pWin)
{
    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };

    auto* pBridge = pWin->get_command_bridge();
    ASSERT_TRUE(pBridge);
    ASSERT_TRUE(pBridge->isActive());

    auto* panel = pWin->get_timeline_panel();
    ASSERT_TRUE(panel);

    // Enable the timeline for all tests (disabled by default)
    pWin->get_ct_config()->timelineEnabled = true;

    spdlog::info("=== Timeline Panel Tests ===");

    // Select a node first
    auto ctIter = pWin->get_tree_store().get_node_from_node_name("b");
    ASSERT_TRUE(ctIter);
    pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(ctIter));
    drainEvents();

    // --- TimelineEntry_AddAndRetrieve ---
    {
        spdlog::info("TimelineEntry_AddAndRetrieve");
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        ASSERT_TRUE(treeIter);
        gint64 nodeId = treeIter.get_node_id();

        CtTimelineEntry e;
        e.nodeId = nodeId;
        e.timestamp = 5000;
        e.actionDescription = "Type 'hello'";
        e.actionType = "INS";
        e.regionOffset = 10;
        e.regionLength = 5;
        e.cursorPos = 15;
        e.scrollPos = 0;
        e.useDay = 1;
        panel->add_entry(e);
        drainEvents();

        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].nodeId, nodeId);
        EXPECT_EQ(entries[0].actionType, "INS");
        EXPECT_EQ(entries[0].actionDescription, "Type 'hello'");
        EXPECT_EQ(entries[0].regionOffset, 10);
        EXPECT_EQ(entries[0].regionLength, 5);

        panel->clear();
        drainEvents();
    }

    // --- Chronological_NewestOnTopNodesRepeated ---
    {
        spdlog::info("Chronological_NewestOnTopNodesRepeated");
        panel->clear();
        drainEvents();

        auto f_entry = [](gint64 nodeId, gint64 ts, const char* desc) {
            CtTimelineEntry e;
            e.nodeId = nodeId;
            e.timestamp = ts;
            e.actionDescription = desc;
            e.actionType = "INS";
            e.regionOffset = 0;
            e.regionLength = 1;
            e.useDay = 1;
            return e;
        };
        // node A, then node B, then node A again
        panel->add_entry(f_entry(12345, 1000, "A first"));
        panel->add_entry(f_entry(54321, 2000, "B"));
        panel->add_entry(f_entry(12345, 3000, "A second"));

        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 3u);
        EXPECT_EQ(entries[0].actionDescription, "A second");
        EXPECT_EQ(entries[1].actionDescription, "B");
        EXPECT_EQ(entries[2].actionDescription, "A first");

        // going back to a node starts a new entry: three entries of one action each
        auto store = panel->getTreeView().get_model();
        EXPECT_EQ(store->children().size(), 3u) << "an entry for each run of actions on one node";
        for (const auto& row : store->children()) {
            EXPECT_EQ(row.children().size(), 1u);
        }

        panel->clear();
        drainEvents();
    }

    // --- Chronological_LoadSortsGroupedFile ---
    {
        spdlog::info("Chronological_LoadSortsGroupedFile");
        panel->clear();
        drainEvents();

        // timeline files written when entries were grouped by node
        std::vector<CtTimelineEntry> grouped(3);
        grouped[0].nodeId = 12345; grouped[0].timestamp = 3000; grouped[0].actionDescription = "A second";
        grouped[1].nodeId = 12345; grouped[1].timestamp = 1000; grouped[1].actionDescription = "A first";
        grouped[2].nodeId = 54321; grouped[2].timestamp = 2000; grouped[2].actionDescription = "B";
        for (auto& e : grouped) { e.actionType = "INS"; e.useDay = pWin->get_ct_config()->timelineUseDay; }
        panel->load_entries(grouped);

        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 3u);
        EXPECT_EQ(entries[0].actionDescription, "A second");
        EXPECT_EQ(entries[1].actionDescription, "B");
        EXPECT_EQ(entries[2].actionDescription, "A first");

        panel->clear();
        drainEvents();
    }

    // --- OffsetAdjust_E2E_InsertShiftsOlder ---
    {
        spdlog::info("OffsetAdjust_E2E_InsertShiftsOlder");
        panel->clear();
        drainEvents();

        gint64 testNodeId = 54321;

        CtTimelineEntry e1;
        e1.nodeId = testNodeId;
        e1.timestamp = 1000;
        e1.actionDescription = "Older entry";
        e1.actionType = "INS";
        e1.regionOffset = 20;
        e1.regionLength = 5;
        e1.useDay = 1;
        panel->add_entry(e1);

        // Simulate an insert at offset 5 with length 10 shifting older entries
        std::vector<CtCommand::OffsetShift> shifts = {{5, 10}};
        panel->adjustOffsetsForNode(testNodeId, shifts);

        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].regionOffset, 30)
            << "Insert at 5 (+10) should shift entry at 20 to 30";

        panel->clear();
        drainEvents();
    }

    // --- OffsetAdjust_E2E_DeleteShiftsOlder ---
    {
        spdlog::info("OffsetAdjust_E2E_DeleteShiftsOlder");
        panel->clear();
        drainEvents();

        gint64 testNodeId = 54322;

        CtTimelineEntry e1;
        e1.nodeId = testNodeId;
        e1.timestamp = 1000;
        e1.actionDescription = "Older entry";
        e1.actionType = "INS";
        e1.regionOffset = 20;
        e1.regionLength = 5;
        e1.useDay = 1;
        panel->add_entry(e1);

        std::vector<CtCommand::OffsetShift> shifts = {{0, -5}};
        panel->adjustOffsetsForNode(testNodeId, shifts);

        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].regionOffset, 15)
            << "Delete at 0 (-5) should shift entry at 20 to 15";

        panel->clear();
        drainEvents();
    }

    // --- OffsetAdjust_E2E_ManyActions ---
    {
        spdlog::info("OffsetAdjust_E2E_ManyActions");
        panel->clear();
        drainEvents();

        gint64 testNodeId = 99999;

        for (int i = 0; i < 5; ++i) {
            CtTimelineEntry e;
            e.nodeId = testNodeId;
            e.timestamp = 1000 + i;
            e.actionDescription = "Action " + std::to_string(i);
            e.actionType = "INS";
            e.regionOffset = i * 10;
            e.regionLength = 3;
            e.useDay = 1;
            panel->add_entry(e);
        }

        auto entries = panel->get_all_entries();
        EXPECT_EQ(entries.size(), 5u) << "5 actions in same node should all be stored";

        panel->clear();
        drainEvents();
    }

    // --- LoadEntries_PruneByUseDay ---
    {
        spdlog::info("LoadEntries_PruneByUseDay");

        auto* config = pWin->get_ct_config();
        int savedUseDay = config->timelineUseDay;
        int savedMax = config->timelineMaxUseDays;

        config->timelineUseDay = 50;
        config->timelineMaxUseDays = 10;

        std::vector<CtTimelineEntry> entries;

        CtTimelineEntry old_entry;
        old_entry.nodeId = 1;
        old_entry.timestamp = 1000;
        old_entry.actionDescription = "Old action";
        old_entry.actionType = "INS";
        old_entry.regionOffset = 5;
        old_entry.useDay = 30; // 50 - 30 = 20 > maxUseDays(10) → pruned
        entries.push_back(old_entry);

        CtTimelineEntry recent_entry;
        recent_entry.nodeId = 2;
        recent_entry.timestamp = 2000;
        recent_entry.actionDescription = "Recent action";
        recent_entry.actionType = "DEL";
        recent_entry.regionOffset = 10;
        recent_entry.useDay = 45; // 50 - 45 = 5 <= maxUseDays(10) → kept
        entries.push_back(recent_entry);

        panel->load_entries(entries);
        drainEvents();

        auto loaded = panel->get_all_entries();
        EXPECT_EQ(loaded.size(), 1u) << "Only entries within maxUseDays should survive pruning";
        if (!loaded.empty()) {
            EXPECT_EQ(loaded[0].actionDescription, "Recent action");
        }

        config->timelineUseDay = savedUseDay;
        config->timelineMaxUseDays = savedMax;
        panel->clear();
        drainEvents();
    }

    // --- UpdateCursorScroll ---
    {
        spdlog::info("UpdateCursorScroll");
        panel->clear();
        drainEvents();

        gint64 testNodeId = 77777;

        CtTimelineEntry e1;
        e1.nodeId = testNodeId;
        e1.timestamp = 1000;
        e1.actionDescription = "Test";
        e1.actionType = "INS";
        e1.regionOffset = 5;
        e1.cursorPos = 10;
        e1.scrollPos = 100;
        e1.useDay = 1;
        panel->add_entry(e1);

        panel->updateCursorScroll(testNodeId, 42, 200);

        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].cursorPos, 42);
        EXPECT_EQ(entries[0].scrollPos, 200);

        panel->clear();
        drainEvents();
    }

    // --- RemoveEntriesForNode ---
    {
        spdlog::info("RemoveEntriesForNode");
        panel->clear();
        drainEvents();

        CtTimelineEntry e1;
        e1.nodeId = 111;
        e1.timestamp = 1000;
        e1.actionDescription = "Keep";
        e1.actionType = "INS";
        e1.useDay = 1;
        panel->add_entry(e1);

        CtTimelineEntry e2;
        e2.nodeId = 222;
        e2.timestamp = 2000;
        e2.actionDescription = "Remove";
        e2.actionType = "DEL";
        e2.useDay = 1;
        panel->add_entry(e2);

        panel->remove_entries_for_node(222);
        drainEvents();

        auto entries = panel->get_all_entries();
        EXPECT_EQ(entries.size(), 1u);
        if (!entries.empty()) {
            EXPECT_EQ(entries[0].nodeId, 111);
        }

        panel->clear();
        drainEvents();
    }

    // --- Grouping: the actions in a row on one node are one entry ---
    {
        spdlog::info("Grouping_ConsecutiveActionsOneEntry");
        auto f_entry = [](gint64 nodeId, gint64 ts, const char* desc) {
            CtTimelineEntry e;
            e.nodeId = nodeId;
            e.timestamp = ts;
            e.actionDescription = desc;
            e.actionType = "INS";
            e.useDay = 1;
            return e;
        };
        auto& tv = panel->getTreeView();
        auto store = tv.get_model();
        // the entries newest first: their node, number of actions, and whether unfolded
        auto f_check = [&](const std::vector<std::tuple<gint64, size_t, bool>>& expected) {
            ASSERT_EQ(store->children().size(), expected.size());
            size_t i{0};
            for (const auto& row : store->children()) {
                gint64 nodeId{0};
                row.get_value(4/*the node id column*/, nodeId);
                EXPECT_EQ(nodeId, std::get<0>(expected[i])) << "entry " << i;
                EXPECT_EQ(row.children().size(), std::get<1>(expected[i])) << "entry " << i;
                EXPECT_EQ(tv.row_expanded(store->get_path(row)), std::get<2>(expected[i])) << "entry " << i;
                ++i;
            }
        };

        // A, A, B, A: going back to A starts a new entry, and only the newest is unfolded
        panel->clear();
        panel->add_entry(f_entry(111, 1000, "A1"));
        panel->add_entry(f_entry(111, 1001, "A2"));
        f_check({{111, 2u, true}});
        panel->add_entry(f_entry(222, 2000, "B1"));
        f_check({{222, 1u, true}, {111, 2u, false}});
        panel->add_entry(f_entry(111, 3000, "A3"));
        f_check({{111, 1u, true}, {222, 1u, false}, {111, 2u, false}});
        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 4u);
        EXPECT_EQ(entries[0].actionDescription, "A3");
        EXPECT_EQ(entries[1].actionDescription, "B1");
        EXPECT_EQ(entries[2].actionDescription, "A2");
        EXPECT_EQ(entries[3].actionDescription, "A1");

        // unfolding an older entry folds the others
        tv.expand_row(store->get_path(store->children()[2]), false/*open_all*/);
        f_check({{111, 1u, false}, {222, 1u, false}, {111, 2u, true}});
        tv.expand_row(store->get_path(store->children()[1]), false/*open_all*/);
        f_check({{111, 1u, false}, {222, 1u, true}, {111, 2u, false}});
        // a new entry is unfolded, also when an older one was
        panel->add_entry(f_entry(333, 4000, "C1"));
        f_check({{333, 1u, true}, {111, 1u, false}, {222, 1u, false}, {111, 2u, false}});
        panel->remove_entries_for_node(333);
        entries = panel->get_all_entries();

        // the same entries from a saved timeline
        panel->load_entries(entries);
        f_check({{111, 1u, true}, {222, 1u, false}, {111, 2u, false}});
        EXPECT_EQ(panel->get_all_entries().size(), 4u);

        // without B in between, the two entries of A become one
        panel->remove_entries_for_node(222);
        f_check({{111, 3u, true}});
        entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 3u);
        EXPECT_EQ(entries[0].actionDescription, "A3");
        EXPECT_EQ(entries[2].actionDescription, "A1");

        panel->clear();
        drainEvents();
    }

    // --- The node icons show only when the preferences say so ---
    {
        spdlog::info("ShowIcons_Preference");
        auto* pIconColumn = panel->getTreeView().get_column(0);
        ASSERT_TRUE(pIconColumn);
        const bool showIcons = pWin->get_ct_config()->timelineShowIcons;
        EXPECT_EQ(pIconColumn->get_visible(), showIcons);
        pWin->get_ct_config()->timelineShowIcons = true;
        panel->update_show_icons();
        EXPECT_TRUE(pIconColumn->get_visible());
        pWin->get_ct_config()->timelineShowIcons = false;
        panel->update_show_icons();
        EXPECT_FALSE(pIconColumn->get_visible());
        pWin->get_ct_config()->timelineShowIcons = showIcons;
        panel->update_show_icons();
    }

    // --- Visits: opening a node adds an entry, when the preferences say so ---
    {
        spdlog::info("Visits_OpeningNodesAddsEntries");
        panel->clear();
        drainEvents();
        CtTreeIter iterB = pWin->get_tree_store().get_node_from_node_name("b");
        ASSERT_TRUE(iterB);
        CtTreeIter iterOther = pWin->get_tree_store().get_ct_iter_first();
        ASSERT_TRUE(iterOther);
        ASSERT_NE(iterOther.get_node_id(), iterB.get_node_id());
        auto f_select = [&](CtTreeIter iter) {
            pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(iter));
            drainEvents();
        };
        auto& tv = panel->getTreeView();
        auto store = tv.get_model();
        auto f_operation = [&](size_t idx) {
            Glib::ustring operation;
            store->children()[idx]->get_value(2/*the operation column*/, operation);
            return operation;
        };
        auto f_node_id = [&](size_t idx) {
            gint64 nodeId{0};
            store->children()[idx]->get_value(4/*the node id column*/, nodeId);
            return nodeId;
        };
        CtConfig* pConfig = pWin->get_ct_config();
        const bool showVisits = pConfig->timelineShowVisits;

        pConfig->timelineShowVisits = false;
        f_select(iterOther);
        f_select(iterB);
        EXPECT_EQ(store->children().size(), 0u) << "no visits unless the preferences say so";

        pConfig->timelineShowVisits = true;
        f_select(iterOther);
        f_select(iterB);
        f_select(iterOther);
        ASSERT_EQ(store->children().size(), 3u);
        for (size_t i = 0; i < 3; ++i) EXPECT_EQ(f_operation(i), "Visited") << "entry " << i;
        EXPECT_EQ(f_node_id(0), iterOther.get_node_id());
        EXPECT_EQ(f_node_id(1), iterB.get_node_id());
        EXPECT_EQ(f_node_id(2), iterOther.get_node_id());

        // an action on the node visited joins its entry, which unfolds
        CtTimelineEntry e;
        e.nodeId = iterOther.get_node_id();
        e.timestamp = std::time(nullptr);
        e.actionDescription = "Insert 1 chars";
        e.actionType = "INS";
        e.useDay = pConfig->timelineUseDay;
        panel->add_entry(e);
        ASSERT_EQ(store->children().size(), 3u);
        EXPECT_EQ(f_operation(0), "1 action");
        EXPECT_TRUE(tv.row_expanded(store->get_path(store->children()[0])));

        // saved and loaded again: the same entries
        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 4u);
        EXPECT_EQ(entries[0].actionType, "INS");
        EXPECT_EQ(entries[1].actionType, CtTimelinePanel::VISIT_ACTION_TYPE);
        EXPECT_EQ(entries[1].nodeName, iterOther.get_node_name().raw());
        panel->load_entries(entries);
        ASSERT_EQ(store->children().size(), 3u);
        EXPECT_EQ(f_operation(0), "1 action");
        EXPECT_EQ(f_operation(1), "Visited");
        EXPECT_EQ(f_operation(2), "Visited");
        EXPECT_EQ(panel->get_all_entries().size(), 4u);

        // opening a node from the timeline is not a visit
        tv.row_activated(store->get_path(store->children()[1]), *tv.get_column(0));
        drainEvents();
        drainEvents();
        EXPECT_EQ(pWin->curr_tree_iter().get_node_id(), iterB.get_node_id());
        EXPECT_EQ(store->children().size(), 3u);

        pConfig->timelineShowVisits = showVisits;
        f_select(iterB);
        panel->clear();
        drainEvents();
    }

    // --- Grouping: an entry of a deleted node shows the name stored with its actions ---
    {
        spdlog::info("Grouping_DeletedNodeName");
        panel->clear();
        CtTimelineEntry e;
        e.nodeId = 99999999; // no such node
        e.timestamp = 1000;
        e.actionDescription = "Delete node";
        e.actionType = "NDe";
        e.useDay = 1;
        e.nodeName = "Medical";
        e.nodePath = "Health & Care / Medical";
        panel->add_entry(e);
        auto store = panel->getTreeView().get_model();
        ASSERT_EQ(store->children().size(), 1u);
        Glib::ustring name, tooltip;
        store->children().begin()->get_value(1/*the name column*/, name);
        store->children().begin()->get_value(17/*the tooltip column*/, tooltip);
        EXPECT_EQ(name, "Medical");
        Glib::ustring markup;
        store->children().begin()->get_value(18/*the name markup column*/, markup);
        EXPECT_EQ(markup, "<b>Medical</b> (deleted)");
        EXPECT_EQ(tooltip, "Health &amp; Care / Medical");
        std::string storedName, storedPath;
        ASSERT_TRUE(panel->find_node_name(99999999, storedName, storedPath));
        EXPECT_EQ(storedPath, "Health & Care / Medical");

        // without a stored name
        panel->clear();
        e.nodeName.clear();
        e.nodePath.clear();
        panel->add_entry(e);
        store->children().begin()->get_value(18/*the name markup column*/, name);
        EXPECT_EQ(name, "(deleted)");
        panel->clear();
        drainEvents();
    }

    // --- Grouping: a click on an entry opens its node and unfolds it, without a replay ---
    {
        spdlog::info("Grouping_EntryClickOpensNode");
        panel->clear();
        drainEvents();
        CtTreeIter iterB = pWin->get_tree_store().get_node_from_node_name("b");
        ASSERT_TRUE(iterB);
        CtTreeIter iterOther = pWin->get_tree_store().get_ct_iter_first();
        ASSERT_TRUE(iterOther);
        ASSERT_NE(iterOther.get_node_id(), iterB.get_node_id());
        CtTimelineEntry e;
        e.timestamp = 1000;
        e.actionDescription = "Other";
        e.actionType = "INS";
        e.regionOffset = 0;
        e.regionLength = 1;
        e.useDay = 1;
        e.nodeId = iterOther.get_node_id();
        panel->add_entry(e);
        e.timestamp = 2000;
        e.actionDescription = "B";
        e.nodeId = iterB.get_node_id();
        panel->add_entry(e);
        pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(iterB));
        drainEvents();

        auto& tv = panel->getTreeView();
        auto store = tv.get_model();
        ASSERT_EQ(store->children().size(), 2u);
        const Gtk::TreePath pathOther = store->get_path(store->children()[1]);
        Glib::ustring markup;
        store->children()[1]->get_value(18/*the name markup column*/, markup);
        EXPECT_EQ(markup, "<b>" + str::xml_escape(iterOther.get_node_name()) + "</b>");
        store->children()[1]->children().begin()->get_value(18/*the name markup column*/, markup);
        EXPECT_EQ(markup, "") << "the actions have no name";
        EXPECT_FALSE(tv.row_expanded(pathOther));
        tv.row_activated(pathOther, *tv.get_column(0));
        drainEvents();
        drainEvents();
        EXPECT_EQ(pWin->curr_tree_iter().get_node_id(), iterOther.get_node_id());
        EXPECT_TRUE(tv.row_expanded(pathOther));
        EXPECT_FALSE(tv.row_expanded(store->get_path(store->children()[0]))) << "only one entry unfolded at a time";
        // clicking it again folds it, and the node stays open
        tv.row_activated(pathOther, *tv.get_column(0));
        drainEvents();
        EXPECT_FALSE(tv.row_expanded(pathOther));
        EXPECT_EQ(pWin->curr_tree_iter().get_node_id(), iterOther.get_node_id());
        EXPECT_FALSE(panel->isReplaying());
        EXPECT_FALSE(panel->isReplaying()) << "a click on an entry must not replay";

        pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(iterB));
        panel->clear();
        drainEvents();
    }

    // ═══════════════════════════════════════════════════════════════════════
    // Cross-comparison tests: every undoable operation creates a matching
    // timeline entry with correct actionType/regionOffset, and clicking
    // the entry triggers a bounding box flash.
    // ═══════════════════════════════════════════════════════════════════════

    auto* pActions = pWin->get_ct_actions();

    // Helper: simulate clicking a timeline panel row and drain idle callbacks
    auto activateFirstEntry = [&](CtTimelinePanel* p) {
        auto& tv = p->getTreeView();
        const Gtk::TreePath path = timeline_action_path(p, 0);
        if (path.empty()) return;
        tv.row_activated(path, *tv.get_column(0));
        drainEvents();
        drainEvents();
        drainEvents();
    };

    // --- InsertText creates timeline entry with INS and flashes ---
    {
        spdlog::info("CrossCompare: InsertText");
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        ASSERT_TRUE(treeIter);
        gint64 nodeId = treeIter.get_node_id();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);
        int initialUndoCount = pBridge->getUndoStackDescriptions().size();

        // Type text — this goes through the edit session
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("TEST");
        drainEvents();
        // End the edit session to commit
        pBridge->onCursorMoved();
        drainEvents();

        int newUndoCount = pBridge->getUndoStackDescriptions().size();
        EXPECT_GT(newUndoCount, initialUndoCount) << "Typing should create an undo entry";

        auto entries = panel->get_all_entries();
        ASSERT_GE(entries.size(), 1u) << "Typing should create a timeline entry";

        // Find entry for this node — latest should be INS
        bool foundINS = false;
        for (const auto& e : entries) {
            if (e.nodeId == nodeId && e.actionType == "INS") {
                foundINS = true;
                EXPECT_GE(e.regionOffset, 0) << "INS entry should have valid regionOffset";
                EXPECT_GT(e.regionLength, 0) << "INS entry should have regionLength > 0";
                break;
            }
        }
        EXPECT_TRUE(foundINS) << "Should find an INS entry for the typed text";

        // Test flash: activate the entry and verify flash is active
        activateFirstEntry(panel);
        EXPECT_TRUE(panel->isReplaying()) << "Clicking INS entry should trigger replay";
        panel->clear();

        // Undo the typing
        pActions->requested_step_back();
        drainEvents();
    }

    // --- DeleteText creates timeline entry with DEL and flashes ---
    {
        spdlog::info("CrossCompare: DeleteText");
        panel->clear();
        drainEvents();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);
        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();

        // Insert text first, then delete
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("DELME");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        panel->clear();
        drainEvents();

        // Select and delete "DELME"
        auto iterStart = buffer->begin();
        auto iterEnd = buffer->get_iter_at_offset(5);
        buffer->erase(iterStart, iterEnd);
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool foundDEL = false;
        for (const auto& e : entries) {
            if (e.nodeId == nodeId && e.actionType == "DEL") {
                foundDEL = true;
                EXPECT_GE(e.regionOffset, 0) << "DEL entry should have valid regionOffset";
                break;
            }
        }
        EXPECT_TRUE(foundDEL) << "Deleting text should create a DEL entry";

        activateFirstEntry(panel);
        EXPECT_TRUE(panel->isReplaying()) << "Clicking DEL entry should trigger replay";
        panel->clear();

        // Undo both operations
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
    }

    // --- Format (bold) creates timeline entry with FMT and flashes ---
    {
        spdlog::info("CrossCompare: FormatBold");
        panel->clear();
        drainEvents();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);
        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();

        // Need some text to format
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("BOLDME");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        panel->clear();
        drainEvents();

        // Select text and apply bold
        auto iterStart = buffer->begin();
        auto iterEnd = buffer->get_iter_at_offset(6);
        buffer->select_range(iterStart, iterEnd);
        drainEvents();

        pActions->apply_tag_bold();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool foundFMT = false;
        for (const auto& e : entries) {
            if (e.nodeId == nodeId && (e.actionType == "FMT" || e.actionType == "RFM")) {
                foundFMT = true;
                EXPECT_GE(e.regionOffset, 0) << "FMT entry should have valid regionOffset";
                EXPECT_GT(e.regionLength, 0) << "FMT entry should have regionLength > 0";
                break;
            }
        }
        EXPECT_TRUE(foundFMT) << "Bold formatting should create a FMT/RFM entry";

        activateFirstEntry(panel);
        EXPECT_TRUE(panel->isReplaying()) << "Clicking FMT entry should trigger replay";
        panel->clear();

        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
    }

    // --- Undo creates a timeline entry ---
    {
        spdlog::info("CrossCompare: UndoCreatesEntry");
        panel->clear();
        drainEvents();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);

        // Create an undoable action
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("UNDOME");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        size_t entriesBeforeUndo = panel->get_all_entries().size();

        // Undo
        pActions->requested_step_back();
        drainEvents();

        auto entries = panel->get_all_entries();
        EXPECT_GT(entries.size(), entriesBeforeUndo)
            << "Undo should create a new timeline entry";

        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
    }

    // --- An undo entry records what the undo did, so replaying older entries is right ---
    {
        spdlog::info("CrossCompare: UndoEntryReplaysCorrectly");
        panel->clear();
        drainEvents();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("ABCDEF ");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        // format, then delete a character and undo the deletion
        buffer->select_range(buffer->begin(), buffer->get_iter_at_offset(6));
        pActions->apply_tag_bold();
        drainEvents();
        const Glib::ustring textNow = buffer->get_text();
        buffer->erase(buffer->get_iter_at_offset(1), buffer->get_iter_at_offset(2));
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();
        pActions->requested_step_back();
        drainEvents();
        ASSERT_EQ(buffer->get_text(), textNow);

        auto entries = panel->get_all_entries();
        ASSERT_GE(entries.size(), 3u);
        EXPECT_EQ(entries[0].actionDescription.rfind("Undo: ", 0), 0u) << entries[0].actionDescription;
        int fmtRow{-1};
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].actionType == "FMT") { fmtRow = static_cast<int>(i); break; }
        }
        ASSERT_GE(fmtRow, 1);
        EXPECT_EQ(entries[fmtRow].regionOffset, 0) << "the deletion and its undo must leave the format entry in place";

        // replaying the format must show this text, only bold or not
        auto& tv = panel->getTreeView();
        tv.row_activated(timeline_action_path(panel, fmtRow), *tv.get_column(0));
        bool sawReplay{false};
        int wrongText{0};
        const gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (g_get_monotonic_time() < deadline) {
            gtk_main_iteration_do(false);
            if (panel->isReplaying()) {
                sawReplay = true;
                if (pWin->curr_buffer()->get_text() != textNow) ++wrongText;
            }
            else if (sawReplay) break;
            g_usleep(1000);
        }
        drainEvents();
        EXPECT_TRUE(sawReplay);
        EXPECT_EQ(wrongText, 0) << "the replay showed text the node never had at that point";
        EXPECT_EQ(pWin->curr_buffer()->get_text(), textNow);

        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
    }

    // --- Redo creates a timeline entry ---
    {
        spdlog::info("CrossCompare: RedoCreatesEntry");
        panel->clear();
        drainEvents();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);

        // Create an undoable action, then undo it
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("REDOME");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        pActions->requested_step_back();
        drainEvents();

        size_t entriesBeforeRedo = panel->get_all_entries().size();

        // Redo
        pActions->requested_step_ahead();
        drainEvents();

        auto entries = panel->get_all_entries();
        EXPECT_GT(entries.size(), entriesBeforeRedo)
            << "Redo should create a new timeline entry";

        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
    }

    // --- Undo stack count matches timeline entry count ---
    {
        spdlog::info("CrossCompare: UndoStackMatchesTimeline");
        panel->clear();
        drainEvents();

        // Clear undo stack by undoing everything
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        panel->clear();
        drainEvents();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);

        // Perform 3 distinct operations
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("AAA");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        buffer->insert_at_cursor("BBB");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        buffer->insert_at_cursor("CCC");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        size_t undoCount = pBridge->getUndoStackDescriptions().size();
        size_t timelineCount = panel->get_all_entries().size();

        EXPECT_GE(timelineCount, undoCount)
            << "Timeline should have at least as many entries as the undo stack "
               "(undo/redo also creates entries)";

        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
    }

    // --- Every entry has a non-empty actionType ---
    {
        spdlog::info("CrossCompare: AllEntriesHaveActionType");
        panel->clear();
        drainEvents();

        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        panel->clear();
        drainEvents();

        auto buffer = pWin->curr_buffer();
        ASSERT_TRUE(buffer);

        // Type, delete, format — all through the bridge
        buffer->place_cursor(buffer->begin());
        buffer->insert_at_cursor("TYPED");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        auto iterS = buffer->begin();
        auto iterE = buffer->get_iter_at_offset(2);
        buffer->erase(iterS, iterE);
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        auto entries = panel->get_all_entries();
        for (size_t i = 0; i < entries.size(); ++i) {
            EXPECT_FALSE(entries[i].actionType.empty())
                << "Entry " << i << " ('" << entries[i].actionDescription
                << "') has empty actionType";
        }

        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
    }

    // --- Model replay requires valid deltaData ---
    {
        spdlog::info("CrossCompare: ReplayRequiresDeltaData");
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();

        // Entries without deltaData should trigger fallback highlight (not model-based replay)
        std::vector<std::string> contentTypes = {
            "INS", "DEL", "FMT", "RFM", "TED", "WIns", "WMod", "TCel", "RCel", "CBed"
        };

        for (const auto& aType : contentTypes) {
            panel->clear();
            drainEvents();

            CtTimelineEntry e;
            e.nodeId = nodeId;
            e.timestamp = std::time(nullptr);
            e.actionDescription = "Test " + aType;
            e.actionType = aType;
            e.regionOffset = 0;
            e.regionLength = 1;
            e.useDay = 1;
            panel->add_entry(e);
            drainEvents();

            activateFirstEntry(panel);
            // Fallback highlight fires (timeout connected) but no model replay
            EXPECT_TRUE(panel->isReplaying())
                << "Fallback highlight should fire for " << aType << " without deltaData";
        }
        panel->clear();
        drainEvents();
    }

    // --- Node operations: NPr, NAd, NMv create entries (no crash on click) ---
    {
        spdlog::info("CrossCompare: NodeOpsCreateEntries");

        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();

        std::vector<std::string> nodeOpTypes = {"NPr", "NAd", "NMv"};

        for (const auto& aType : nodeOpTypes) {
            panel->clear();
            drainEvents();

            CtTimelineEntry e;
            e.nodeId = nodeId;
            e.timestamp = std::time(nullptr);
            e.actionDescription = "Test " + aType;
            e.actionType = aType;
            e.regionOffset = -1;
            e.regionLength = 0;
            e.useDay = 1;
            panel->add_entry(e);
            drainEvents();

            // Click should not crash and should trigger tree row flash
            activateFirstEntry(panel);
            EXPECT_TRUE(panel->isReplaying())
                << "Flash should fire for node actionType=" << aType;
        }
        panel->clear();
        drainEvents();
    }

    // --- A deleted node: its entry keeps the node's name and path ---
    {
        spdlog::info("CrossCompare: DeleteNodeKeepsName");
        panel->clear();
        drainEvents();
        // a leaf node other than the one the tests work in
        const gint64 workNodeId = pWin->curr_tree_iter().get_node_id();
        CtTreeIter leafIter;
        std::function<void(CtTreeIter)> f_find_leaf = [&](CtTreeIter iter) {
            for (; iter and not leafIter; ++iter) {
                if (not iter.first_child() and iter.get_node_id() != workNodeId and not iter.get_node_read_only()) {
                    leafIter = iter;
                }
                else f_find_leaf(iter.first_child());
            }
        };
        f_find_leaf(pWin->get_tree_store().get_ct_iter_first());
        ASSERT_TRUE(leafIter);
        const gint64 leafId = leafIter.get_node_id();
        const std::string leafName = leafIter.get_node_name().raw();
        const std::string leafPath = CtMiscUtil::get_node_hierarchical_name(leafIter, " / ", false/*for_filename*/);

        pBridge->pushNodeCommand(pActions->node_delete_build_command(leafIter));
        drainEvents();
        ASSERT_FALSE(pWin->get_tree_store().get_node_from_node_id(leafId)) << "the node should be deleted";
        auto entries = panel->get_all_entries();
        ASSERT_FALSE(entries.empty());
        EXPECT_EQ(entries[0].actionType, "NDe");
        EXPECT_EQ(entries[0].nodeId, leafId);
        EXPECT_EQ(entries[0].nodeName, leafName);
        EXPECT_EQ(entries[0].nodePath, leafPath);
        Glib::ustring shownName;
        panel->getTreeView().get_model()->children().begin()->get_value(1/*the name column*/, shownName);
        EXPECT_EQ(shownName, leafName);
        Glib::ustring shownMarkup;
        panel->getTreeView().get_model()->children().begin()->get_value(18/*the name markup column*/, shownMarkup);
        EXPECT_EQ(shownMarkup, "<b>" + str::xml_escape(leafName) + "</b> (deleted)");

        pActions->requested_step_back(); // the node back
        drainEvents();
        EXPECT_TRUE(pWin->get_tree_store().get_node_from_node_id(leafId));
        pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(
            pWin->get_tree_store().get_node_from_node_id(workNodeId)));
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_PopulatedForINS ---
    {
        spdlog::info("DeltaData_PopulatedForINS");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        drainEvents();

        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        rBuffer->place_cursor(rBuffer->end());
        rBuffer->insert_at_cursor("DELTATEST");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool foundINS = false;
        for (const auto& e : entries) {
            if (e.actionType == "INS" && !e.deltaData.empty()) {
                EXPECT_TRUE(e.deltaData.find("INS|") == 0)
                    << "INS deltaData should start with 'INS|', got: " << e.deltaData.substr(0, 20);
                foundINS = true;
                break;
            }
        }
        EXPECT_TRUE(foundINS) << "Should find an INS entry with deltaData";

        // Undo the typing
        pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_PopulatedForDEL ---
    {
        spdlog::info("DeltaData_PopulatedForDEL");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        drainEvents();

        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        // First insert some text
        rBuffer->place_cursor(rBuffer->end());
        rBuffer->insert_at_cursor("DELME");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        // Now delete it
        int len = rBuffer->get_char_count();
        auto iterS = rBuffer->get_iter_at_offset(len - 5);
        auto iterE = rBuffer->end();
        rBuffer->place_cursor(iterS);
        rBuffer->erase(iterS, iterE);
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool foundDEL = false;
        for (const auto& e : entries) {
            if (e.actionType == "DEL" && !e.deltaData.empty()) {
                EXPECT_TRUE(e.deltaData.find("DEL|") == 0)
                    << "DEL deltaData should start with 'DEL|'";
                foundDEL = true;
                break;
            }
        }
        EXPECT_TRUE(foundDEL) << "Should find a DEL entry with deltaData";

        // Undo the delete and insert
        pActions->requested_step_back();
        pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_LargeDeltas ---
    {
        spdlog::info("DeltaData_LargeDeltas");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        drainEvents();

        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        // Insert a very large string (>64KB) — delta should still be populated
        Glib::ustring bigText(70000, 'X');
        rBuffer->place_cursor(rBuffer->end());
        rBuffer->insert_at_cursor(bigText);
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        auto entries = panel->get_all_entries();
        for (const auto& e : entries) {
            if (e.actionType == "INS") {
                EXPECT_FALSE(e.deltaData.empty())
                    << "Large delta should still be serialized for replay";
            }
        }

        // Undo
        pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- EnableDisable_ControlsTimelineCreation ---
    {
        spdlog::info("EnableDisable_ControlsTimelineCreation");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = false;
        panel->clear();
        drainEvents();

        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        // Edit with the timeline disabled — no entries should be created via bridge
        rBuffer->place_cursor(rBuffer->end());
        rBuffer->insert_at_cursor("disabled");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        auto entries = panel->get_all_entries();
        EXPECT_EQ(entries.size(), 0u) << "No entries should be created when the timeline is disabled";

        // Undo
        pActions->requested_step_back();
        drainEvents();

        // Enable and edit — entries should appear
        config->timelineEnabled = true;
        rBuffer->place_cursor(rBuffer->end());
        rBuffer->insert_at_cursor("enabled");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        entries = panel->get_all_entries();
        EXPECT_GT(entries.size(), 0u) << "Entries should be created when the timeline is enabled";

        // Disable again — no new entries
        size_t countBefore = entries.size();
        config->timelineEnabled = false;
        rBuffer->place_cursor(rBuffer->end());
        rBuffer->insert_at_cursor("disabled2");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();

        entries = panel->get_all_entries();
        EXPECT_EQ(entries.size(), countBefore)
            << "No new entries should appear after disabling";

        // Undo both inserts
        config->timelineEnabled = true;
        pActions->requested_step_back();
        pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_StoredAndRetrievedFromPanel ---
    {
        spdlog::info("DeltaData_StoredAndRetrievedFromPanel");
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        ASSERT_TRUE(treeIter);
        gint64 nodeId = treeIter.get_node_id();

        CtTimelineEntry e;
        e.nodeId = nodeId;
        e.timestamp = 9000;
        e.actionDescription = "Test delta storage";
        e.actionType = "INS";
        e.regionOffset = 0;
        e.regionLength = 4;
        e.deltaData = "INS|0|dGVzdA==|";
        panel->add_entry(e);
        drainEvents();

        auto entries = panel->get_all_entries();
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries[0].deltaData, "INS|0|dGVzdA==|")
            << "deltaData should round-trip through the panel";

        panel->clear();
        drainEvents();
    }

    // ═══════════════════════════════════════════════════════════════════════
    // Section A: Delta serialization completeness — every document model
    // operation produces a timeline entry with correctly-prefixed deltaData.
    // ═══════════════════════════════════════════════════════════════════════

    // --- DeltaData_PopulatedForFMT ---
    {
        spdlog::info("DeltaData_PopulatedForFMT");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        panel->clear();
        drainEvents();

        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        rBuffer->place_cursor(rBuffer->begin());
        rBuffer->insert_at_cursor("FORMAT");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();
        panel->clear();
        drainEvents();

        auto iterS = rBuffer->begin();
        auto iterE = rBuffer->get_iter_at_offset(6);
        rBuffer->select_range(iterS, iterE);
        drainEvents();
        pActions->apply_tag_bold();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool found = false;
        for (const auto& e : entries) {
            if ((e.actionType == "FMT" || e.actionType == "RFM") && !e.deltaData.empty()) {
                EXPECT_TRUE(e.deltaData.find("FMT|") == 0 || e.deltaData.find("RFM|") == 0)
                    << "Format deltaData should start with FMT| or RFM|";
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "Bold format should produce FMT/RFM entry with deltaData";

        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_PopulatedForTED ---
    {
        spdlog::info("DeltaData_PopulatedForTED");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();
        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        pBridge->endTextEditSession();
        pBridge->beginPaste(nodeId);
        rBuffer->place_cursor(rBuffer->begin());
        rBuffer->insert_at_cursor("PASTED");
        drainEvents();
        pBridge->endPaste();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool found = false;
        for (const auto& e : entries) {
            if (e.actionType == "TED" && !e.deltaData.empty()) {
                EXPECT_TRUE(e.deltaData.find("TED|") == 0)
                    << "Paste deltaData should start with 'TED|'";
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "Paste should produce TED entry with deltaData";

        pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_PopulatedForWIns ---
    {
        spdlog::info("DeltaData_PopulatedForWIns");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();
        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        pBridge->endTextEditSession();
        rBuffer->place_cursor(rBuffer->end());
        int cbOffset = rBuffer->get_insert()->get_iter().get_offset();

        CtCodebox* pCtCodebox = new CtCodebox{
            pWin, "test code", "python3", 200, 80,
            cbOffset, "", true, false, true
        };
        pCtCodebox->insertInTextBuffer(rBuffer);
        pWin->get_tree_store().addAnchoredWidgets(
            pWin->curr_tree_iter(), {pCtCodebox}, &pWin->get_text_view().mm());
        auto desc = extractWidgetDesc(pCtCodebox, cbOffset);
        auto cmd = std::make_unique<InsertWidgetDeltaCommand>(
            pBridge->getDocumentModel(), nodeId, cbOffset, desc, "Insert codebox");
        pBridge->addCommandToStack(std::move(cmd));
        auto n = pBridge->getDocumentModel()->getNodeById(nodeId);
        if (n) n->getContent().insertWidget(cbOffset, desc);
        drainEvents();

        auto entries = panel->get_all_entries();
        bool found = false;
        for (const auto& e : entries) {
            if (e.actionType == "WIns" && !e.deltaData.empty()) {
                EXPECT_TRUE(e.deltaData.find("WIns|") == 0)
                    << "Widget insert deltaData should start with 'WIns|'";
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "Insert codebox should produce WIns entry with deltaData";

        pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_PopulatedForCBed ---
    {
        spdlog::info("DeltaData_PopulatedForCBed");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();
        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        pBridge->endTextEditSession();
        rBuffer->place_cursor(rBuffer->end());
        int cbOffset = rBuffer->get_insert()->get_iter().get_offset();

        CtCodebox* pCtCodebox = new CtCodebox{
            pWin, "original code", "python3", 200, 80,
            cbOffset, "", true, false, true
        };
        pCtCodebox->insertInTextBuffer(rBuffer);
        pWin->get_tree_store().addAnchoredWidgets(
            pWin->curr_tree_iter(), {pCtCodebox}, &pWin->get_text_view().mm());
        auto desc = extractWidgetDesc(pCtCodebox, cbOffset);
        auto insertCmd = std::make_unique<InsertWidgetDeltaCommand>(
            pBridge->getDocumentModel(), nodeId, cbOffset, desc, "Insert codebox");
        pBridge->addCommandToStack(std::move(insertCmd));
        auto n = pBridge->getDocumentModel()->getNodeById(nodeId);
        if (n) n->getContent().insertWidget(cbOffset, desc);
        drainEvents();
        panel->clear();
        drainEvents();

        // Edit the codebox content via widget edit tracking
        pBridge->beginWidgetEdit(nodeId, pCtCodebox);
        pCtCodebox->get_buffer()->set_text("modified code");
        drainEvents();
        pBridge->endWidgetEdit();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool found = false;
        for (const auto& e : entries) {
            if (e.actionType == "CBed" && !e.deltaData.empty()) {
                EXPECT_TRUE(e.deltaData.find("CBed|") == 0)
                    << "Codebox edit deltaData should start with 'CBed|'";
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "Codebox edit should produce CBed entry with deltaData";

        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    // --- DeltaData_PopulatedForTCel ---
    {
        spdlog::info("DeltaData_PopulatedForTCel");
        auto* config = pWin->get_ct_config();
        bool savedEnabled = config->timelineEnabled;
        config->timelineEnabled = true;
        panel->clear();
        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        panel->clear();
        drainEvents();

        auto treeIter = pWin->curr_tree_iter();
        gint64 nodeId = treeIter.get_node_id();
        auto rBuffer = pWin->curr_buffer();
        ASSERT_TRUE(rBuffer);

        pBridge->endTextEditSession();
        rBuffer->place_cursor(rBuffer->end());
        int charOffset = rBuffer->get_insert()->get_iter().get_offset();

        CtTableMatrix tbl;
        for (int r = 0; r < 2; r++) {
            tbl.push_back(CtTableRow{});
            for (int c = 0; c < 2; c++) {
                tbl.back().push_back(new Glib::ustring{"c" + std::to_string(r) + std::to_string(c)});
            }
        }
        CtTableLight* pCtTable = new CtTableLight{pWin, tbl, 60, charOffset, "", CtTableColWidths{}};
        pCtTable->insertInTextBuffer(rBuffer);
        pWin->get_tree_store().addAnchoredWidgets(
            pWin->curr_tree_iter(), {pCtTable}, &pWin->get_text_view().mm());
        auto desc = extractWidgetDesc(pCtTable, charOffset);
        auto insertCmd = std::make_unique<InsertWidgetDeltaCommand>(
            pBridge->getDocumentModel(), nodeId, charOffset, desc, "Insert table");
        pBridge->addCommandToStack(std::move(insertCmd));
        auto n = pBridge->getDocumentModel()->getNodeById(nodeId);
        if (n) n->getContent().insertWidget(charOffset, desc);
        drainEvents();
        panel->clear();
        drainEvents();

        // Edit a table cell
        pBridge->beginWidgetEdit(nodeId, pCtTable, 0, 1);
        pCtTable->set_cell_text(0, 1, "edited");
        drainEvents();
        pBridge->endWidgetEdit();
        drainEvents();

        auto entries = panel->get_all_entries();
        bool found = false;
        for (const auto& e : entries) {
            if (e.actionType == "TCel" && !e.deltaData.empty()) {
                EXPECT_TRUE(e.deltaData.find("TCel|") == 0)
                    << "Table cell edit deltaData should start with 'TCel|'";
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "Table cell edit should produce TCel entry with deltaData";

        while (pBridge->canUndo()) pActions->requested_step_back();
        drainEvents();
        config->timelineEnabled = savedEnabled;
        panel->clear();
        drainEvents();
    }

    spdlog::info("=== All Timeline Tests Passed ===");
}

TEST(TimelineGUI, AllTests)
{
    TestTimelineApp app;
    app.run(0, nullptr);
}

// Replay centres the view on the change and keeps it there while the buffer is
// rebuilt on every flash cycle. Needs a mapped window so the text view has a real layout.
class TestTimelineScrollApp : public CtApp
{
public:
    TestTimelineScrollApp() : CtApp{"_test_timeline_scroll", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineScrollApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_документ.ctb";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    pWin->resize(800, 600);
    pWin->show_all();
    drainEvents();

    auto* pBridge = pWin->get_command_bridge();
    auto* pActions = pWin->get_ct_actions();
    auto* panel = pWin->get_timeline_panel();
    pWin->get_ct_config()->timelineEnabled = true;

    auto ctIter = pWin->get_tree_store().get_node_from_node_name("b");
    ASSERT_TRUE(ctIter);
    pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(ctIter));
    drainEvents();

    auto buffer = pWin->curr_buffer();
    ASSERT_TRUE(buffer);
    Glib::ustring lines;
    for (int i = 0; i < 300; ++i) lines += "scroll test line " + std::to_string(i) + "\n";
    buffer->place_cursor(buffer->end());
    buffer->insert_at_cursor(lines);
    drainEvents();
    pBridge->onCursorMoved();
    drainEvents();

    auto vAdj = pWin->getScrolledwindowText().get_vadjustment();
    ASSERT_GT(vAdj->get_upper() - vAdj->get_page_size(), 1000.0) << "node must be long enough to scroll";

    // bold a word far down the node, then scroll back to the top
    Gtk::TextView& textView = pWin->get_text_view().mm();
    auto lineIter = buffer->get_iter_at_line(200);
    auto wordEnd = lineIter;
    wordEnd.forward_chars(6);
    const int changeOffset = lineIter.get_offset();
    panel->clear();
    buffer->select_range(lineIter, wordEnd);
    pActions->apply_tag_bold();
    drainEvents();
    vAdj->set_value(0);
    drainEvents();

    auto entries = panel->get_all_entries();
    ASSERT_FALSE(entries.empty());
    EXPECT_EQ(entries[0].regionOffset, changeOffset);

    auto& tv = panel->getTreeView();
    tv.row_activated(timeline_action_path(panel, 0), *tv.get_column(0));

    // sample the frames GTK would draw (nothing left to process) through the whole replay
    double scrollFirst{-1}, maxScrollMove{0}, maxOffCentre{0};
    int hidden{0};
    bool sawReplay{false};
    const gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < deadline) {
        gtk_main_iteration_do(false);
        if (gtk_events_pending()) continue;
        if (panel->isReplaying()) {
            sawReplay = true;
            if (scrollFirst < 0) scrollFirst = vAdj->get_value();
            maxScrollMove = std::max(maxScrollMove, std::abs(vAdj->get_value() - scrollFirst));
            Gdk::Rectangle visible, change;
            textView.get_visible_rect(visible);
            textView.get_iter_location(textView.get_buffer()->get_iter_at_offset(changeOffset), change);
            const double changeCentre = change.get_y() + change.get_height() / 2.0;
            if (changeCentre < visible.get_y() or changeCentre > visible.get_y() + visible.get_height()) ++hidden;
            maxOffCentre = std::max(maxOffCentre, std::abs(changeCentre - (visible.get_y() + visible.get_height() / 2.0)));
        }
        else if (sawReplay) break;
        g_usleep(1000);
    }
    drainEvents();
    EXPECT_TRUE(sawReplay) << "activating the FMT entry should start a replay";
    EXPECT_FALSE(panel->isReplaying()) << "replay should finish";
    EXPECT_GT(scrollFirst, 1000.0) << "the view should have scrolled down to the change";
    EXPECT_EQ(hidden, 0) << "the change went out of view during the replay";
    EXPECT_LE(maxOffCentre, 30.0) << "the change should be centred in the view";
    EXPECT_LE(maxScrollMove, 1.0) << "scroll moved during replay";
    EXPECT_NEAR(vAdj->get_value(), scrollFirst, 1.0) << "scroll should stay on the change after replay";

    // after the replay the view must scroll freely again
    vAdj->set_value(0);
    drainEvents();
    EXPECT_NEAR(vAdj->get_value(), 0.0, 1.0) << "scroll fixup still pinning the view after replay";

    panel->clear();
    while (pBridge->canUndo()) pActions->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ReplayCentresOnChange)
{
    TestTimelineScrollApp app;
    app.run(0, nullptr);
}

// Activating an entry while another replay is still flashing must not replay
// from an unsynced model: nodes of a loaded document start in the model with
// no content, so the replay would blank the node (text and images).
class TestTimelineNodeSwitchApp : public CtApp
{
public:
    TestTimelineNodeSwitchApp() : CtApp{"_test_timeline_node_switch", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineNodeSwitchApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_документ.ctb";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    // shown, so the text view lays out the buffers it displays
    pWin->resize(1200, 800);
    pWin->show_all();
    drainEvents();

    auto* panel = pWin->get_timeline_panel();
    pWin->get_ct_config()->timelineEnabled = true;

    // start on a node without timeline entries, as after opening the document
    auto& treeStore = pWin->get_tree_store();
    pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(treeStore.get_node_from_node_id(1)));
    drainEvents();

    struct NodeState { int chars; size_t widgets; };
    auto f_state = [&](gint64 nodeId) {
        CtTreeIter it = treeStore.get_node_from_node_id(nodeId);
        return NodeState{it.get_node_text_buffer()->get_char_count(), it.get_anchored_widgets_fast().size()};
    };
    const NodeState bBefore = f_state(2);
    const NodeState eBefore = f_state(5);
    ASSERT_GT(bBefore.widgets, 0u);
    ASSERT_GT(eBefore.widgets, 0u);
    ASSERT_FALSE(pWin->get_file_save_needed());

    // entries as loaded from the timeline file of a previous session
    auto f_entry = [](gint64 nodeId, gint64 ts) {
        CtTimelineEntry e;
        e.nodeId = nodeId;
        e.timestamp = ts;
        e.useDay = 1;
        e.actionType = "FMT";
        e.actionDescription = "Format (bold)";
        e.regionOffset = 0;
        e.regionLength = 3;
        e.deltaData = "FMT|0|3|weight|heavy|0,3,";
        return e;
    };
    panel->load_entries({f_entry(2, 2000), f_entry(5, 1000)});
    drainEvents();

    auto& tv = panel->getTreeView();
    auto store = tv.get_model();
    // load_entries keeps the given order: an entry for node 2, then one for node 5
    ASSERT_EQ(store->children().size(), 2u);
    auto f_activate = [&](int rowIdx) {
        tv.row_activated(timeline_action_path(panel, rowIdx), *tv.get_column(0));
    };

    f_activate(0);
    drainEvents();
    ASSERT_TRUE(panel->isReplaying());
    ASSERT_EQ(pWin->curr_tree_iter().get_node_id(), 2);
    f_activate(1);  // while node 2 is still flashing

    const gint64 deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < deadline) {
        drainEvents();
        if (!panel->isReplaying()) break;
        g_usleep(5000);
    }
    drainEvents();
    ASSERT_FALSE(panel->isReplaying());

    const NodeState bAfter = f_state(2);
    const NodeState eAfter = f_state(5);
    EXPECT_EQ(bAfter.chars, bBefore.chars);
    EXPECT_EQ(bAfter.widgets, bBefore.widgets);
    EXPECT_EQ(eAfter.chars, eBefore.chars) << "replayed node lost its content";
    EXPECT_EQ(eAfter.widgets, eBefore.widgets) << "replayed node lost its images";
    EXPECT_FALSE(pWin->get_file_save_needed()) << "browsing the timeline must not mark the document modified";
}

TEST(TimelineGUI, ReplayAfterNodeSwitchDuringReplayKeepsContent)
{
    TestTimelineNodeSwitchApp app;
    app.run(0, nullptr);
}

// Selecting another node in the tree while an entry replays stops the replay at once,
// with the replayed node back as it was
class TestTimelineStopOnNodeSwitchApp : public CtApp
{
public:
    TestTimelineStopOnNodeSwitchApp() : CtApp{"_test_timeline_stop_on_node_switch", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineStopOnNodeSwitchApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*no_gui*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_документ.ctb";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    pWin->resize(1200, 800);
    pWin->show_all();
    drainEvents();

    auto* panel = pWin->get_timeline_panel();
    auto* pOverlay = pWin->get_drawing_overlay();
    pWin->get_ct_config()->timelineEnabled = true;
    auto& treeStore = pWin->get_tree_store();
    auto f_select = [&](gint64 nodeId) {
        pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(treeStore.get_node_from_node_id(nodeId)));
    };

    // a word of node 2 made bold, then the user moves to node 1
    f_select(2);
    drainEvents();
    panel->clear();
    auto rBuffer2 = pWin->curr_buffer();
    rBuffer2->select_range(rBuffer2->get_iter_at_offset(0), rBuffer2->get_iter_at_offset(4));
    pWin->get_ct_actions()->apply_tag_bold();
    drainEvents();
    ASSERT_FALSE(panel->get_all_entries().empty());
    f_select(1);
    drainEvents();

    auto f_tags_at = [&](int offset) {
        std::vector<Glib::ustring> names;
        for (auto& tag : rBuffer2->get_iter_at_offset(offset).get_tags()) names.push_back(tag->property_name());
        return names;
    };
    const Glib::ustring textBefore = rBuffer2->get_text();
    const auto tagsBefore = f_tags_at(1);
    ASSERT_FALSE(rBuffer2->get_modified());

    auto& tv = panel->getTreeView();
    tv.row_activated(timeline_action_path(panel, 0), *tv.get_column(0));
    const gint64 deadline = g_get_monotonic_time() + 5 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < deadline and (not panel->isReplaying() or pOverlay->getHighlightRegion().empty())) {
        gtk_main_iteration_do(false);
    }
    ASSERT_TRUE(panel->isReplaying());
    ASSERT_FALSE(pOverlay->getHighlightRegion().empty());
    ASSERT_EQ(pWin->curr_tree_iter().get_node_id(), 2);

    // the user selects another node
    f_select(1);
    EXPECT_FALSE(panel->isReplaying()) << "the replay should stop as soon as the node changes";
    EXPECT_TRUE(pOverlay->getHighlightRegion().empty()) << "the highlight should be removed with the replay";
    drainEvents();

    EXPECT_EQ(pWin->curr_tree_iter().get_node_id(), 1);
    EXPECT_EQ(rBuffer2->get_text(), textBefore) << "the replayed node should be back as it was";
    EXPECT_EQ(f_tags_at(1), tagsBefore) << "the replayed node should be back as it was";
    EXPECT_FALSE(rBuffer2->get_modified()) << "a replay stopped by a node change is not an edit";

    panel->clear();
    while (pWin->get_command_bridge()->canUndo()) pWin->get_ct_actions()->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ReplayStopsOnNodeSwitch)
{
    TestTimelineStopOnNodeSwitchApp app;
    app.run(0, nullptr);
}

// Scroll values of the frames actually drawn by the text view (none while it is frozen)
struct DrawnScrollValues
{
    Glib::RefPtr<Gtk::Adjustment> vAdj;
    std::vector<int> values; // a value is added when it differs from the previous frame
    bool recording{false};
    CtDrawingOverlay* pOverlay{nullptr};
    static gboolean on_draw(GtkWidget*, cairo_t*, gpointer data)
    {
        auto* p = static_cast<DrawnScrollValues*>(data);
        // hidden under the picture of the previous frame
        if (p->pOverlay and p->pOverlay->hasSnapshot()) return FALSE;
        const int value = static_cast<int>(p->vAdj->get_value());
        if (p->recording and (p->values.empty() or p->values.back() != value)) p->values.push_back(value);
        return FALSE;
    }
};

// Replay scrolls as little as possible: a change already in view keeps the view where it
// is, and at the bottom of a node a shorter "before" state does not move the view on
// every cycle. Needs a mapped window so the text view has a real layout and draws.
class TestTimelineMinimalScrollApp : public CtApp
{
public:
    TestTimelineMinimalScrollApp() : CtApp{"_test_timeline_minimal_scroll", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineMinimalScrollApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*no_gui*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_документ.ctb";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    pWin->resize(800, 600);
    pWin->show_all();
    drainEvents();

    auto* pBridge = pWin->get_command_bridge();
    auto* pActions = pWin->get_ct_actions();
    auto* panel = pWin->get_timeline_panel();
    pWin->get_ct_config()->timelineEnabled = true;

    auto ctIter = pWin->get_tree_store().get_node_from_node_name("b");
    ASSERT_TRUE(ctIter);
    pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(ctIter));
    drainEvents();

    auto buffer = pWin->curr_buffer();
    ASSERT_TRUE(buffer);
    Glib::ustring lines;
    for (int i = 0; i < 300; ++i) lines += "scroll test line " + std::to_string(i) + "\n";
    buffer->place_cursor(buffer->end());
    buffer->insert_at_cursor(lines);
    drainEvents();
    pBridge->onCursorMoved();
    drainEvents();

    Gtk::TextView& textView = pWin->get_text_view().mm();
    DrawnScrollValues drawn;
    drawn.vAdj = pWin->getScrolledwindowText().get_vadjustment();
    drawn.pOverlay = pWin->get_drawing_overlay();
    g_signal_connect_after(GTK_WIDGET(textView.gobj()), "draw", G_CALLBACK(DrawnScrollValues::on_draw), &drawn);

    auto& tv = panel->getTreeView();
    auto f_replay_top_entry = [&]() {
        drawn.values.clear();
        // activating the row draws the view into the covering picture, which is not a frame on
        // screen: record from here on
        tv.row_activated(timeline_action_path(panel, 0), *tv.get_column(0));
        drawn.recording = true;
        bool sawReplay{false};
        const gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
        while (g_get_monotonic_time() < deadline) {
            gtk_main_iteration_do(false);
            if (panel->isReplaying()) sawReplay = true;
            else if (sawReplay) break;
            g_usleep(1000);
        }
        drainEvents();
        drawn.recording = false;
        EXPECT_TRUE(sawReplay);
    };

    // --- a change in view: no scrolling
    {
        drawn.vAdj->set_value(std::floor((drawn.vAdj->get_upper() - drawn.vAdj->get_page_size()) / 2));
        drainEvents();
        const double scrollBefore = drawn.vAdj->get_value();
        Gdk::Rectangle visible;
        textView.get_visible_rect(visible);
        Gtk::TextIter lineIter;
        int lineTop{0};
        textView.get_line_at_y(lineIter, visible.get_y() + visible.get_height() / 2, lineTop);
        auto wordEnd = lineIter;
        wordEnd.forward_chars(6);
        panel->clear();
        buffer->select_range(lineIter, wordEnd);
        pActions->apply_tag_bold();
        drainEvents();

        f_replay_top_entry();
        ASSERT_FALSE(drawn.values.empty());
        EXPECT_EQ(drawn.values.size(), 1u) << "the view moved during the replay";
        EXPECT_NEAR(drawn.values.front(), scrollBefore, 1.0) << "a change already in view should not scroll";
    }

    // --- lines added at the bottom, view at the bottom: the shorter "before" state
    // must not move the view on every cycle
    {
        panel->clear();
        buffer->place_cursor(buffer->end());
        Glib::ustring added;
        for (int i = 0; i < 30; ++i) added += "added at the bottom " + std::to_string(i) + "\n";
        buffer->insert_at_cursor(added);
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();
        ASSERT_FALSE(panel->get_all_entries().empty());
        drawn.vAdj->set_value(drawn.vAdj->get_upper() - drawn.vAdj->get_page_size());
        drainEvents();

        f_replay_top_entry();
        ASSERT_FALSE(drawn.values.empty());
        EXPECT_EQ(drawn.values.size(), 1u) << "the view moved during the replay";
    }

    panel->clear();
    while (pBridge->canUndo()) pActions->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ReplayScrollsAsLittleAsPossible)
{
    TestTimelineMinimalScrollApp app;
    app.run(0, nullptr);
}

// Positions in the frames actually drawn by the text view while replaying
struct DrawnBelowTable
{
    Gtk::TextView* pTextView{nullptr};
    CtDrawingOverlay* pOverlay{nullptr};
    std::vector<int> endY; // screen y of the buffer end, added when it differs from the previous frame
    std::string frames; // about the frames in endY, to understand a failure
    bool recording{false};
    static gboolean on_draw(GtkWidget*, cairo_t*, gpointer data)
    {
        auto* p = static_cast<DrawnBelowTable*>(data);
        // hidden under the picture of the previous frame
        if (not p->recording or (p->pOverlay and p->pOverlay->hasSnapshot())) return FALSE;
        Gdk::Rectangle visible, end;
        p->pTextView->get_visible_rect(visible);
        p->pTextView->get_iter_location(p->pTextView->get_buffer()->end(), end);
        const int y = end.get_y() - visible.get_y();
        if (p->endY.empty() or p->endY.back() != y) {
            p->endY.push_back(y);
            p->frames += fmt::format("\n{} ms: y {}, view {}x{}, scroll {}, chars {}, widgets", g_get_monotonic_time() / 1000, y,
                                     visible.get_width(), visible.get_height(), visible.get_y(), p->pTextView->get_buffer()->get_char_count());
            p->pTextView->foreach([p](Gtk::Widget& widget) {
                const Gtk::Allocation allocation = widget.get_allocation();
                p->frames += fmt::format(" {}x{} at {}", allocation.get_width(), allocation.get_height(), allocation.get_y());
            });
        }
        return FALSE;
    }
};

// Each replay state rebuilds the node's widgets; a rebuilt rich table takes a few layout
// passes to reach its size and must not be drawn before, or what is below it jumps
class TestTimelineRebuiltTableApp : public CtApp
{
public:
    TestTimelineRebuiltTableApp() : CtApp{"_test_timeline_rebuilt_table", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineRebuiltTableApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*no_gui*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_rich_table.ctdx";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    pWin->resize(800, 1000);
    pWin->show_all();
    drainEvents();

    auto* pBridge = pWin->get_command_bridge();
    auto* pActions = pWin->get_ct_actions();
    auto* panel = pWin->get_timeline_panel();
    pWin->get_ct_config()->timelineEnabled = true;

    auto ctIter = pWin->get_tree_store().get_node_from_node_name("rich_table_test");
    ASSERT_TRUE(ctIter);
    pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(ctIter));
    drainEvents();
    bool hasRichTable{false};
    for (auto* pWidget : ctIter.get_anchored_widgets_fast()) {
        hasRichTable = hasRichTable or pWidget->get_type() == CtAnchWidgType::TableRich;
    }
    ASSERT_TRUE(hasRichTable);

    // underline the text before the table: unlike bold it keeps the width of the text, which
    // could make the table go to the next line in one of the states only
    auto buffer = pWin->curr_buffer();
    panel->clear();
    buffer->select_range(buffer->begin(), buffer->get_iter_at_offset(4));
    pActions->apply_tag_underline();
    drainEvents();
    ASSERT_FALSE(panel->get_all_entries().empty());

    DrawnBelowTable drawn;
    drawn.pTextView = &pWin->get_text_view().mm();
    drawn.pOverlay = pWin->get_drawing_overlay();
    g_signal_connect_after(GTK_WIDGET(drawn.pTextView->gobj()), "draw", G_CALLBACK(DrawnBelowTable::on_draw), &drawn);
    // the window widens to fit the table after it is shown, which moves the text when lines
    // wrap: that is not part of the replay
    const gint64 settled = g_get_monotonic_time() + G_USEC_PER_SEC / 2;
    while (g_get_monotonic_time() < settled) {
        gtk_main_iteration_do(false);
        g_usleep(1000);
    }
    // where the window cannot be this tall, as on a small screen, the replay first scrolls to
    // the change: the position before it does not count then
    auto vAdj = pWin->getScrolledwindowText().get_vadjustment();
    drawn.recording = vAdj->get_upper() <= vAdj->get_page_size();
    auto& tv = panel->getTreeView();
    tv.row_activated(timeline_action_path(panel, 0), *tv.get_column(0));
    bool sawReplay{false};
    const gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < deadline) {
        gtk_main_iteration_do(false);
        if (panel->isReplaying()) sawReplay = drawn.recording = true;
        else if (sawReplay) break;
        g_usleep(1000);
    }
    drainEvents();
    drawn.recording = false;
    EXPECT_TRUE(sawReplay);
    ASSERT_FALSE(drawn.endY.empty());
    EXPECT_EQ(drawn.endY.size(), 1u) << "what is below the rich table moved during the replay" << drawn.frames;

    panel->clear();
    while (pBridge->canUndo()) pActions->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ReplayDrawsRebuiltWidgetsSettled)
{
    TestTimelineRebuiltTableApp app;
    app.run(0, nullptr);
}

// Page coordinates as the timeline highlight uses them: overlay coordinates plus the scroll offsets
static Gdk::Rectangle timeline_page_rect(CtMainWin* pWin, Gtk::TextView& view, const Gdk::Rectangle& bufferRect)
{
    int windowX{0}, windowY{0}, overlayX{0}, overlayY{0};
    view.buffer_to_window_coords(Gtk::TEXT_WINDOW_WIDGET, bufferRect.get_x(), bufferRect.get_y(), windowX, windowY);
    view.translate_coordinates(pWin->get_drawing_overlay()->getDrawingArea(), windowX, windowY, overlayX, overlayY);
    return Gdk::Rectangle(overlayX + static_cast<int>(pWin->getScrolledwindowText().get_hadjustment()->get_value()),
                          overlayY + static_cast<int>(pWin->getScrolledwindowText().get_vadjustment()->get_value()),
                          bufferRect.get_width(), bufferRect.get_height());
}

static bool timeline_rects_contain(const std::vector<Gdk::Rectangle>& rects, int x, int y)
{
    for (const auto& r : rects) {
        if (x >= r.get_x() and x < r.get_x() + r.get_width() and y >= r.get_y() and y < r.get_y() + r.get_height()) return true;
    }
    return false;
}

// Replays a timeline entry (the top one by default), calling f_sample on every settled
// iteration of the replay
static bool timeline_replay_top_entry(CtTimelinePanel* panel, const std::function<void()>& f_sample, size_t rowIdx = 0)
{
    auto& tv = panel->getTreeView();
    tv.row_activated(timeline_action_path(panel, rowIdx), *tv.get_column(0));
    bool sawReplay{false};
    const gint64 deadline = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < deadline) {
        gtk_main_iteration_do(false);
        if (gtk_events_pending()) continue;
        if (panel->isReplaying()) {
            sawReplay = true;
            f_sample();
        }
        else if (sawReplay) break;
        g_usleep(1000);
    }
    while (gtk_events_pending()) gtk_main_iteration_do(false);
    return sawReplay;
}

// While an entry replays, the area it changes is highlighted on the overlay, shaped
// like the change, in the colour of the preferences
class TestTimelineHighlightTextApp : public CtApp
{
public:
    TestTimelineHighlightTextApp() : CtApp{"_test_timeline_highlight_text", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineHighlightTextApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*no_gui*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_документ.ctb";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    pWin->resize(800, 600);
    pWin->show_all();
    drainEvents();

    auto* pBridge = pWin->get_command_bridge();
    auto* pActions = pWin->get_ct_actions();
    auto* panel = pWin->get_timeline_panel();
    auto* pOverlay = pWin->get_drawing_overlay();
    pWin->get_ct_config()->timelineEnabled = true;
    pWin->get_ct_config()->timelineHighlightColor = "#00ff00";

    auto ctIter = pWin->get_tree_store().get_node_from_node_name("b");
    ASSERT_TRUE(ctIter);
    pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(ctIter));
    drainEvents();
    auto buffer = pWin->curr_buffer();
    Gtk::TextView& textView = pWin->get_text_view().mm();

    // --- a word made bold: the highlight covers the word
    {
        panel->clear();
        buffer->select_range(buffer->get_iter_at_offset(0), buffer->get_iter_at_offset(4));
        pActions->apply_tag_bold();
        drainEvents();

        size_t samples{0}, covering{0};
        std::string color;
        ASSERT_TRUE(timeline_replay_top_entry(panel, [&]() {
            const auto& region = pOverlay->getHighlightRegion();
            if (region.empty()) return;
            ++samples;
            color = pOverlay->getHighlightColor();
            Gdk::Rectangle first, last;
            textView.get_iter_location(textView.get_buffer()->get_iter_at_offset(0), first);
            textView.get_iter_location(textView.get_buffer()->get_iter_at_offset(3), last);
            const auto pageFirst = timeline_page_rect(pWin, textView, first);
            const auto pageLast = timeline_page_rect(pWin, textView, last);
            if (timeline_rects_contain(region, pageFirst.get_x() + 1, pageFirst.get_y() + pageFirst.get_height() / 2) and
                timeline_rects_contain(region, pageLast.get_x() + pageLast.get_width() - 1, pageLast.get_y() + pageLast.get_height() / 2))
            {
                ++covering;
            }
        }));
        EXPECT_GT(samples, 0u) << "nothing was highlighted during the replay";
        EXPECT_EQ(covering, samples) << "the highlight does not cover the changed word";
        EXPECT_EQ(color, "#00ff00") << "the highlight should use the colour of the preferences";
        EXPECT_TRUE(pOverlay->getHighlightRegion().empty()) << "the highlight should be removed after the replay";
    }

    // --- lines added: one rectangle per line, shaped like the change
    {
        panel->clear();
        buffer->place_cursor(buffer->end());
        buffer->insert_at_cursor("\nfirst added line\nsecond added line, longer than the first\nthird");
        drainEvents();
        pBridge->onCursorMoved();
        drainEvents();
        ASSERT_FALSE(panel->get_all_entries().empty());

        size_t maxRects{0}, samples{0}, merged{0}, stepped{0};
        ASSERT_TRUE(timeline_replay_top_entry(panel, [&]() {
            const auto& region = pOverlay->getHighlightRegion();
            maxRects = std::max(maxRects, region.size());
            const auto& outlines = pOverlay->getHighlightOutlines();
            if (region.size() < 3u) return;
            ++samples;
            // the lines overlap through their margins and make one shape, with a step
            // where lines of different length meet
            if (outlines.size() < region.size()) ++merged;
            for (const auto& loop : outlines) {
                if (loop.size() > 4u) { ++stepped; break; }
            }
        }));
        EXPECT_GE(maxRects, 3u) << "a change over several lines should be highlighted line by line";
        EXPECT_GT(samples, 0u);
        EXPECT_EQ(merged, samples) << "the lines of the change should make one shape";
        EXPECT_EQ(stepped, samples) << "the shape should follow the lines of the change";
        EXPECT_TRUE(pOverlay->getHighlightOutlines().empty());
        EXPECT_TRUE(pOverlay->getHighlightRegion().empty());
    }

    panel->clear();
    while (pBridge->canUndo()) pActions->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ReplayHighlightsTextChange)
{
    TestTimelineHighlightTextApp app;
    app.run(0, nullptr);
}

// A change inside a rich table cell is highlighted on the changed text of the cell,
// not on the whole table
class TestTimelineHighlightCellApp : public CtApp
{
public:
    TestTimelineHighlightCellApp() : CtApp{"_test_timeline_highlight_cell", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineHighlightCellApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*no_gui*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_rich_table.ctdx";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    pWin->resize(800, 1000);
    pWin->show_all();
    drainEvents();

    auto* pBridge = pWin->get_command_bridge();
    auto* panel = pWin->get_timeline_panel();
    auto* pOverlay = pWin->get_drawing_overlay();
    pWin->get_ct_config()->timelineEnabled = true;

    auto ctIter = pWin->get_tree_store().get_node_from_node_name("rich_table_test");
    ASSERT_TRUE(ctIter);
    pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(ctIter));
    drainEvents();
    CtTableRich* pTable{nullptr};
    for (auto* pWidget : ctIter.get_anchored_widgets_fast()) {
        if (pWidget->get_type() == CtAnchWidgType::TableRich) pTable = static_cast<CtTableRich*>(pWidget);
    }
    ASSERT_TRUE(pTable);
    const int tableOffset = pTable->getOffset();

    // make the first run of text of the first cell bold, as an entry of the timeline
    const CtWidgetDesc tableDesc = pTable->to_widget_desc(tableOffset);
    ASSERT_FALSE(tableDesc.richTableData.empty());
    const CtCellContent oldCell = tableDesc.richTableData[0][0];
    ASSERT_FALSE(oldCell.textSpans.empty());
    CtCellContent newCell = oldCell;
    newCell.textSpans[0].attributes["weight"] = "heavy";
    ASSERT_FALSE(newCell == oldCell);
    pBridge->applyRichCellInPlace(ctIter.get_node_id(), tableOffset, 0, 0, newCell);
    drainEvents();
    CtTimelineEntry entry;
    entry.nodeId = ctIter.get_node_id();
    entry.timestamp = 1000;
    entry.useDay = pWin->get_ct_config()->timelineUseDay;
    entry.actionType = "RCel";
    entry.actionDescription = "Format (bold)";
    entry.regionOffset = tableOffset;
    entry.regionLength = 1;
    entry.deltaData = "RCel|" + std::to_string(tableOffset) + "|0|0|" + Glib::Base64::encode(oldCell.toXml().raw())
                    + "|" + Glib::Base64::encode(newCell.toXml().raw());
    panel->load_entries({entry});
    drainEvents();

    size_t samples{0}, insideTable{0}, smallerThanTable{0};
    ASSERT_TRUE(timeline_replay_top_entry(panel, [&]() {
        const auto& region = pOverlay->getHighlightRegion();
        if (region.empty()) return;
        ++samples;
        // the table being displayed now (each replay state rebuilds it)
        CtTableRich* pShownTable{nullptr};
        for (auto* pWidget : ctIter.get_anchored_widgets_fast()) {
            if (pWidget->get_type() == CtAnchWidgType::TableRich) pShownTable = static_cast<CtTableRich*>(pWidget);
        }
        if (not pShownTable) return;
        int overlayX{0}, overlayY{0};
        pShownTable->translate_coordinates(pWin->get_drawing_overlay()->getDrawingArea(), 0, 0, overlayX, overlayY);
        const int tableX = overlayX + static_cast<int>(pWin->getScrolledwindowText().get_hadjustment()->get_value());
        const int tableY = overlayY + static_cast<int>(pWin->getScrolledwindowText().get_vadjustment()->get_value());
        const int tableW = pShownTable->get_allocated_width();
        const int tableH = pShownTable->get_allocated_height();
        int minX = region.front().get_x(), minY = region.front().get_y(), maxX = minX, maxY = minY;
        for (const auto& r : region) {
            minX = std::min(minX, r.get_x());
            minY = std::min(minY, r.get_y());
            maxX = std::max(maxX, r.get_x() + r.get_width());
            maxY = std::max(maxY, r.get_y() + r.get_height());
        }
        // the margin may stick out a little
        const int slack = 40;
        if (minX >= tableX - slack and minY >= tableY - slack and maxX <= tableX + tableW + slack and maxY <= tableY + tableH + slack) {
            ++insideTable;
        }
        if ((maxX - minX) * (maxY - minY) < tableW * tableH) ++smallerThanTable;
    }));
    EXPECT_GT(samples, 0u) << "nothing was highlighted during the replay";
    EXPECT_EQ(insideTable, samples) << "the highlight should be on the table";
    EXPECT_EQ(smallerThanTable, samples) << "the highlight should cover the changed text, not the whole table";
    EXPECT_TRUE(pOverlay->getHighlightRegion().empty());
    panel->clear();
    drainEvents();
}

TEST(TimelineGUI, ReplayHighlightsRichCellChange)
{
    TestTimelineHighlightCellApp app;
    app.run(0, nullptr);
}

// The window the replay tests below run in: a test document opened in a mapped window,
// so the text view has a real layout and draws
class TestTimelineReplayAppBase : public CtApp
{
public:
    explicit TestTimelineReplayAppBase(const Glib::ustring& appId) : CtApp{appId, Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

protected:
    static void drainEvents() { while (gtk_events_pending()) gtk_main_iteration_do(false); }
    CtMainWin* _open_window(const fs::path& filepath)
    {
        CtMainWin* pWin = _create_window(true/*no_gui*/);
        if (not pWin->file_open(filepath, ""/*node*/, ""/*anchor*/, UT::testPassword)) return nullptr;
        pWin->resize(800, 600);
        pWin->show_all();
        drainEvents();
        pWin->get_ct_config()->timelineEnabled = true;
        return pWin;
    }
    static void _select_node(CtMainWin* pWin, gint64 nodeId)
    {
        pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(pWin->get_tree_store().get_node_from_node_id(nodeId)));
        drainEvents();
    }
};

// A stroke drawn on a canvas: the replay shows the canvas without the stroke and with it,
// highlights the stroke and not the whole canvas, and puts the canvas back at the end.
// An added canvas highlights the whole canvas.
class TestTimelineDrawingReplayApp : public TestTimelineReplayAppBase
{
public:
    TestTimelineDrawingReplayApp() : TestTimelineReplayAppBase{"_test_timeline_drawing_replay"} {}

private:
    void on_activate() final;
};

void TestTimelineDrawingReplayApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _open_window(fs::path(UT::unitTestsDataDir) / "test_документ.ctb");
    ASSERT_TRUE(pWin);
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto* pBridge = pWin->get_command_bridge();
    auto* panel = pWin->get_timeline_panel();
    auto* pOverlay = pWin->get_drawing_overlay();
    _select_node(pWin, 1);
    const gint64 nodeId = 1;
    auto pNode = pBridge->getDocumentModel()->getNodeById(nodeId);
    ASSERT_TRUE(pNode);
    const size_t canvasIdx = pNode->getDrawingCanvases().size();

    panel->clear();
    CtDrawingCanvas canvas;
    canvas.x = 40;
    canvas.y = 40;
    canvas.width = 300;
    canvas.height = 250;
    pBridge->executeCommand(std::make_unique<AddCanvasCommand>(pBridge->getDocumentModel(), nodeId, canvas));
    drainEvents();
    CtDrawingStroke stroke;
    stroke.type = CtDrawingElementType::Line;
    stroke.points = {{50, 50}, {120, 90}};
    pBridge->executeCommand(std::make_unique<DrawStrokeCommand>(pBridge->getDocumentModel(), nodeId, canvasIdx, stroke));
    drainEvents();
    const auto entries = panel->get_all_entries();
    ASSERT_EQ(entries.size(), 2u);
    ASSERT_EQ(entries[0].actionType, "DSt");
    ASSERT_EQ(entries[1].actionType, "ACv");

    const double zoom = pWin->get_rt_zoom_scale_factor();
    const int strokeCentreX = static_cast<int>((canvas.x + 85) * zoom);
    const int strokeCentreY = static_cast<int>((canvas.y + 70) * zoom);
    const int canvasArea = static_cast<int>(canvas.width * zoom * canvas.height * zoom);
    auto f_area = [](const std::vector<Gdk::Rectangle>& rects) {
        int area{0};
        for (const auto& r : rects) area += r.get_width() * r.get_height();
        return area;
    };

    // --- the stroke
    {
        std::set<size_t> strokeCounts;
        size_t samples{0}, onStroke{0}, smallerThanCanvas{0};
        ASSERT_TRUE(timeline_replay_top_entry(panel, [&]() {
            const auto& canvases = pNode->getDrawingCanvases();
            if (canvasIdx < canvases.size()) strokeCounts.insert(canvases[canvasIdx].strokes.size());
            const auto& region = pOverlay->getHighlightRegion();
            if (region.empty()) return;
            ++samples;
            if (timeline_rects_contain(region, strokeCentreX, strokeCentreY)) ++onStroke;
            if (f_area(region) < canvasArea / 2) ++smallerThanCanvas;
        }));
        EXPECT_EQ(strokeCounts, (std::set<size_t>{0u, 1u})) << "the replay should show the canvas without and with the stroke";
        EXPECT_GT(samples, 0u) << "nothing was highlighted during the replay";
        EXPECT_EQ(onStroke, samples) << "the highlight should cover the stroke";
        EXPECT_EQ(smallerThanCanvas, samples) << "the highlight should cover the stroke, not the whole canvas";
        ASSERT_GT(pNode->getDrawingCanvases().size(), canvasIdx);
        EXPECT_EQ(pNode->getDrawingCanvases()[canvasIdx].strokes.size(), 1u) << "the canvas should be back as it was";
        EXPECT_TRUE(pOverlay->getHighlightRegion().empty()) << "the highlight should be removed after the replay";
    }

    // --- the added canvas
    {
        std::set<size_t> canvasCounts;
        size_t samples{0}, wholeCanvas{0};
        ASSERT_TRUE(timeline_replay_top_entry(panel, [&]() {
            canvasCounts.insert(pNode->getDrawingCanvases().size());
            const auto& region = pOverlay->getHighlightRegion();
            if (region.empty()) return;
            ++samples;
            const int left = static_cast<int>(canvas.x * zoom) + 2, top = static_cast<int>(canvas.y * zoom) + 2;
            const int right = static_cast<int>((canvas.x + canvas.width) * zoom) - 2;
            const int bottom = static_cast<int>((canvas.y + canvas.height) * zoom) - 2;
            if (timeline_rects_contain(region, left, top) and timeline_rects_contain(region, right, bottom)) ++wholeCanvas;
        }, 1/*rowIdx*/));
        EXPECT_EQ(canvasCounts, (std::set<size_t>{canvasIdx, canvasIdx + 1})) << "the replay should show the node without and with the canvas";
        EXPECT_GT(samples, 0u);
        EXPECT_EQ(wholeCanvas, samples) << "an added canvas should be highlighted whole";
        EXPECT_EQ(pNode->getDrawingCanvases().size(), canvasIdx + 1) << "the canvas should be back after the replay";
        EXPECT_TRUE(pOverlay->getHighlightRegion().empty());
    }

    panel->clear();
    while (pBridge->canUndo()) pWin->get_ct_actions()->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ReplayDrawingChange)
{
    TestTimelineDrawingReplayApp app;
    app.run(0, nullptr);
}

// An edited image: the replay switches between the old and the new image, with the image
// always there (it was once replaced by nothing), and ends on the new image
class TestTimelineImageReplayApp : public TestTimelineReplayAppBase
{
public:
    TestTimelineImageReplayApp() : TestTimelineReplayAppBase{"_test_timeline_image_replay"} {}

private:
    void on_activate() final;
};

void TestTimelineImageReplayApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _open_window(fs::path(UT::unitTestsDataDir) / "test_документ.ctb");
    ASSERT_TRUE(pWin);
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto* pBridge = pWin->get_command_bridge();
    auto* panel = pWin->get_timeline_panel();
    _select_node(pWin, 1);
    CtTreeIter ctIter = pWin->curr_tree_iter();
    const gint64 nodeId = ctIter.get_node_id();
    auto buffer = pWin->curr_buffer();
    Gtk::TextView& textView = pWin->get_text_view().mm();

    auto f_pixbuf = [](int width, int height, guint32 rgba) {
        auto rPixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false/*alpha*/, 8, width, height);
        rPixbuf->fill(rgba);
        return rPixbuf;
    };
    auto f_images = [&]() {
        std::vector<CtImagePng*> images;
        for (auto* pWidget : ctIter.get_anchored_widgets_fast()) {
            if (pWidget->get_type() == CtAnchWidgType::ImagePng) images.push_back(static_cast<CtImagePng*>(pWidget));
        }
        return images;
    };
    const size_t imagesBefore = f_images().size();

    // an image added at the end of the node, then edited the way the image edit dialog does it
    panel->clear();
    buffer->insert(buffer->end(), "\n");
    pWin->get_ct_actions()->image_insert_png(buffer->end(), f_pixbuf(40, 20, 0xff000000), ""/*link*/, ""/*justification*/);
    drainEvents();
    ASSERT_EQ(f_images().size(), imagesBefore + 1);
    CtImagePng* pOldImage{nullptr};
    for (auto* pImage : f_images()) {
        if (pImage->get_pixbuf()->get_width() == 40) pOldImage = pImage;
    }
    ASSERT_TRUE(pOldImage);
    const int imageOffset = pOldImage->getOffset();
    {
        pBridge->endTextEditSession();
        Gtk::TextIter iterStart = buffer->get_iter_at_child_anchor(pOldImage->getTextChildAnchor());
        Gtk::TextIter iterEnd = iterStart;
        iterEnd.forward_char();
        const CtWidgetDesc oldDesc = pBridge->getDocumentModel()->getNodeById(nodeId)->getContent().getWidgetDescAt(imageOffset);
        buffer->erase(iterStart, iterEnd);
        auto* pNewImage = new CtImagePng{pWin, f_pixbuf(80, 30, 0x0000ff00), ""/*link*/, imageOffset, ""/*justification*/};
        pNewImage->insertInTextBuffer(buffer);
        pWin->get_tree_store().addAnchoredWidgets(ctIter, {pNewImage}, &textView);
        const CtWidgetDesc newDesc = extractWidgetDesc(pNewImage, imageOffset);
        pBridge->commitWidgetModification(nodeId, imageOffset, oldDesc, newDesc, "Edit image");
    }
    drainEvents();
    const auto entries = panel->get_all_entries();
    ASSERT_FALSE(entries.empty());
    ASSERT_EQ(entries[0].actionType, "WMod");

    std::set<int> widthsShown;
    size_t samples{0}, imageMissing{0};
    ASSERT_TRUE(timeline_replay_top_entry(panel, [&]() {
        ++samples;
        CtImagePng* pShown{nullptr};
        for (auto* pImage : f_images()) {
            if (pImage->getOffset() == imageOffset) pShown = pImage;
        }
        if (not pShown or f_images().size() != imagesBefore + 1) {
            ++imageMissing;
            return;
        }
        widthsShown.insert(pShown->get_pixbuf()->get_width());
    }));
    EXPECT_GT(samples, 0u);
    EXPECT_EQ(imageMissing, 0u) << "the edited image should be there in every state of the replay";
    EXPECT_EQ(widthsShown, (std::set<int>{40, 80})) << "the replay should show the old and the new image";
    int widthAfter{0};
    for (auto* pImage : f_images()) {
        if (pImage->getOffset() == imageOffset) widthAfter = pImage->get_pixbuf()->get_width();
    }
    EXPECT_EQ(widthAfter, 80) << "the replay should end on the new image";
    EXPECT_EQ(f_images().size(), imagesBefore + 1);

    panel->clear();
    while (pBridge->canUndo()) pWin->get_ct_actions()->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ReplayImageEdit)
{
    TestTimelineImageReplayApp app;
    app.run(0, nullptr);
}

// An entry without the data to replay it (from an older timeline file) highlights its
// place in the node for a moment, leaving the node as it is
class TestTimelineFallbackHighlightApp : public TestTimelineReplayAppBase
{
public:
    TestTimelineFallbackHighlightApp() : TestTimelineReplayAppBase{"_test_timeline_fallback_highlight"} {}

private:
    void on_activate() final;
};

void TestTimelineFallbackHighlightApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _open_window(fs::path(UT::unitTestsDataDir) / "test_документ.ctb");
    ASSERT_TRUE(pWin);
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto* panel = pWin->get_timeline_panel();
    auto* pOverlay = pWin->get_drawing_overlay();
    pWin->get_ct_config()->timelineHighlightColor = "#00ff00";
    _select_node(pWin, 1);
    _select_node(pWin, 2);
    auto buffer = pWin->curr_buffer();
    Gtk::TextView& textView = pWin->get_text_view().mm();
    ASSERT_GT(buffer->get_char_count(), 4);
    const Glib::ustring textBefore = buffer->get_text();
    ASSERT_FALSE(buffer->get_modified());

    CtTimelineEntry entry;
    entry.nodeId = 2;
    entry.timestamp = 1000;
    entry.useDay = pWin->get_ct_config()->timelineUseDay;
    entry.actionType = "INS";
    entry.actionDescription = "Insert text";
    entry.regionOffset = 0;
    entry.regionLength = 4;
    entry.deltaData = "";
    panel->load_entries({entry});
    drainEvents();

    size_t samples{0}, covering{0}, textChanged{0};
    std::string color;
    const gint64 start = g_get_monotonic_time();
    ASSERT_TRUE(timeline_replay_top_entry(panel, [&]() {
        if (buffer->get_text() != textBefore) ++textChanged;
        const auto& region = pOverlay->getHighlightRegion();
        if (region.empty()) return;
        ++samples;
        color = pOverlay->getHighlightColor();
        Gdk::Rectangle first, last;
        textView.get_iter_location(buffer->get_iter_at_offset(0), first);
        textView.get_iter_location(buffer->get_iter_at_offset(3), last);
        const auto pageFirst = timeline_page_rect(pWin, textView, first);
        const auto pageLast = timeline_page_rect(pWin, textView, last);
        if (timeline_rects_contain(region, pageFirst.get_x() + 1, pageFirst.get_y() + pageFirst.get_height() / 2) and
            timeline_rects_contain(region, pageLast.get_x() + pageLast.get_width() - 1, pageLast.get_y() + pageLast.get_height() / 2))
        {
            ++covering;
        }
    }));
    const double seconds = static_cast<double>(g_get_monotonic_time() - start) / G_USEC_PER_SEC;
    EXPECT_GT(samples, 0u) << "nothing was highlighted";
    EXPECT_EQ(covering, samples) << "the highlight should cover the place of the entry";
    EXPECT_EQ(color, "#00ff00") << "the highlight should use the colour of the preferences";
    EXPECT_GT(seconds, 1.5) << "the highlight should stay for a moment";
    EXPECT_LT(seconds, 5.0);
    EXPECT_TRUE(pOverlay->getHighlightRegion().empty()) << "the highlight should be removed afterwards";
    EXPECT_EQ(textChanged, 0u) << "the node should not change";
    EXPECT_EQ(buffer->get_text(), textBefore);
    EXPECT_FALSE(buffer->get_modified());
    EXPECT_FALSE(pWin->get_file_save_needed());
}

TEST(TimelineGUI, ReplayFallbackHighlight)
{
    TestTimelineFallbackHighlightApp app;
    app.run(0, nullptr);
}

// An autosave due while an entry replays waits for the replay to finish, so that the
// past state on display is not what gets saved
class TestTimelineAutosaveWaitsApp : public TestTimelineReplayAppBase
{
public:
    TestTimelineAutosaveWaitsApp() : TestTimelineReplayAppBase{"_test_timeline_autosave_waits"} {}

private:
    void on_activate() final;
};

void TestTimelineAutosaveWaitsApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    // work on a copy, as the test saves
    fs::path tmpFilepath;
    {
        CtMainWin* pWin = _open_window(fs::path(UT::unitTestsDataDir) / "test_документ.ctb");
        ASSERT_TRUE(pWin);
        tmpFilepath = pWin->get_ct_tmp()->getHiddenDirPath("UT") / "test_timeline_autosave.ctb";
        pWin->file_save_as(tmpFilepath.string(), CtDocType::SQLite, ""/*password*/);
        pWin->force_exit() = true;
        remove_window(*pWin);
    }
    CtMainWin* pWin = _open_window(tmpFilepath);
    ASSERT_TRUE(pWin);
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto* panel = pWin->get_timeline_panel();
    auto f_bold_at = [](Glib::RefPtr<Gtk::TextBuffer> rBuffer, int offset) {
        for (auto& tag : rBuffer->get_iter_at_offset(offset).get_tags()) {
            if (tag->property_name() == "weight_heavy") return true;
        }
        return false;
    };

    // a word of node 2 made bold, not saved yet
    _select_node(pWin, 2);
    panel->clear();
    auto buffer2 = pWin->curr_buffer();
    ASSERT_FALSE(f_bold_at(buffer2, 1));
    buffer2->select_range(buffer2->get_iter_at_offset(0), buffer2->get_iter_at_offset(4));
    pWin->get_ct_actions()->apply_tag_bold();
    drainEvents();
    ASSERT_TRUE(f_bold_at(buffer2, 1));
    ASSERT_TRUE(pWin->get_file_save_needed());

    // the autosave falls due while the "before" state, not bold, is on display
    auto& tv = panel->getTreeView();
    tv.row_activated(timeline_action_path(panel, 0), *tv.get_column(0));
    bool sawNotBold{false}, autosaveDue{false}, savedDuringReplay{false};
    const gint64 deadline = g_get_monotonic_time() + 15 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < deadline) {
        gtk_main_iteration_do(false);
        if (panel->isReplaying()) {
            if (not f_bold_at(buffer2, 1)) sawNotBold = true;
            if (sawNotBold and not autosaveDue) {
                pWin->file_autosave_due();
                autosaveDue = true;
            }
            if (autosaveDue and not pWin->get_file_save_needed()) savedDuringReplay = true;
        }
        else if (autosaveDue and not pWin->get_file_save_needed()) break;
        g_usleep(1000);
    }
    drainEvents();
    ASSERT_TRUE(autosaveDue) << "the replay did not show the state before the change";
    EXPECT_FALSE(savedDuringReplay) << "the autosave should wait for the replay to finish";
    EXPECT_FALSE(pWin->get_file_save_needed()) << "the autosave should happen once the replay has finished";

    // what was saved is the node as edited, not the state the replay showed
    pWin->force_exit() = true;
    remove_window(*pWin);
    on_scope_exit.release();
    CtMainWin* pWin2 = _open_window(tmpFilepath);
    ASSERT_TRUE(pWin2);
    auto on_scope_exit2 = scope_guard([&](void*) {
        pWin2->force_exit() = true;
        remove_window(*pWin2);
    });
    EXPECT_TRUE(f_bold_at(pWin2->get_tree_store().get_node_from_node_id(2).get_node_text_buffer(), 1))
        << "the saved node should have the change, not the replayed state before it";
}

TEST(TimelineGUI, ReplayAutosaveWaits)
{
    TestTimelineAutosaveWaitsApp app;
    app.run(0, nullptr);
}

// A click while a replay is being set up (its nodes laid out, the view frozen) is
// handled inside the replay's own event loop: it must take effect at once, the tree
// one switching node and stopping the replay, the timeline one replaying its entry.
class TestTimelineClickDuringSetupApp : public CtApp
{
public:
    TestTimelineClickDuringSetupApp() : CtApp{"_test_timeline_click_during_setup", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
};

void TestTimelineClickDuringSetupApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*no_gui*/);
    ASSERT_TRUE(pWin->file_open(fs::path(UT::unitTestsDataDir) / "test_документ.ctb", ""/*node*/, ""/*anchor*/, UT::testPassword));
    auto on_scope_exit = scope_guard([&](void*) {
        pWin->force_exit() = true;
        remove_window(*pWin);
    });

    auto drainEvents = [](){
        while (gtk_events_pending()) gtk_main_iteration_do(false);
    };
    auto f_iterate = [](gint64 usec) {
        const gint64 until = g_get_monotonic_time() + usec;
        while (g_get_monotonic_time() < until) {
            gtk_main_iteration_do(false);
            g_usleep(500);
        }
    };
    pWin->resize(1200, 800);
    pWin->show_all();
    drainEvents();

    auto* panel = pWin->get_timeline_panel();
    auto* pOverlay = pWin->get_drawing_overlay();
    pWin->get_ct_config()->timelineEnabled = true;
    pWin->get_ct_config()->timelineShowVisits = true;
    auto& treeStore = pWin->get_tree_store();
    auto f_select = [&](gint64 nodeId) {
        pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(treeStore.get_node_from_node_id(nodeId)));
    };
    auto f_make_bold = [&](gint64 nodeId) {
        f_select(nodeId);
        drainEvents();
        auto rBuffer = pWin->curr_buffer();
        rBuffer->select_range(rBuffer->get_iter_at_offset(0), rBuffer->get_iter_at_offset(4));
        pWin->get_ct_actions()->apply_tag_bold();
        drainEvents();
    };

    // a real mouse click, queued like one from the window system
    auto f_click_row = [](Gtk::TreeView& treeView, const Gtk::TreePath& path) {
        Gdk::Rectangle rect;
        treeView.get_background_area(path, *treeView.get_column(0), rect);
        GdkDevice* pDevice = gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default()));
        for (GdkEventType type : {GDK_BUTTON_PRESS, GDK_BUTTON_RELEASE}) {
            GdkEvent* pEvent = gdk_event_new(type);
            pEvent->button.window = GDK_WINDOW(g_object_ref(treeView.get_bin_window()->gobj()));
            pEvent->button.send_event = TRUE;
            pEvent->button.time = static_cast<guint32>(g_get_monotonic_time() / 1000);
            pEvent->button.x = rect.get_x() + rect.get_width() / 2.0;
            pEvent->button.y = rect.get_y() + rect.get_height() / 2.0;
            pEvent->button.button = 1;
            gdk_event_set_device(pEvent, pDevice);
            gdk_display_put_event(gdk_display_get_default(), pEvent);
            gdk_event_free(pEvent);
        }
    };

    panel->clear();
    f_make_bold(2);
    f_make_bold(5);
    // newest on top: action 0 is on node 5, action 1 on node 2; each entry lists its
    // actions and then the visit that started it
    const auto entries = panel->get_all_entries();
    ASSERT_EQ(entries.size(), 4u);
    EXPECT_EQ(entries.at(0).nodeId, 5);
    EXPECT_EQ(entries.at(1).actionType, CtTimelinePanel::VISIT_ACTION_TYPE);
    ASSERT_EQ(entries.at(2).nodeId, 2);
    EXPECT_NE(entries.at(2).actionType, CtTimelinePanel::VISIT_ACTION_TYPE);
    EXPECT_EQ(entries.at(3).actionType, CtTimelinePanel::VISIT_ACTION_TYPE);
    CtTreeIter iter2 = treeStore.get_node_from_node_id(2);
    const Glib::ustring text2 = iter2.get_node_text_buffer()->get_text();

    auto& timelineView = panel->getTreeView();
    auto& treeView = pWin->get_tree_view();
    const Gtk::TreePath pathNode1 = treeStore.get_path(treeStore.get_node_from_node_id(1)); // a top-level row

    // --- the tree: switch node at once, the replay never cycles ---
    int clicksDuringSetup{0};
    for (int delayMs : {0, 5, 20, 50}) {
        f_select(4);
        f_iterate(300000);
        bool clicked{false}, replayingAtClick{false}, replayedAfterClick{false};
        timelineView.row_activated(timeline_action_path(panel, 1), *timelineView.get_column(0));
        Glib::signal_timeout().connect_once([&]() {
            clicked = true;
            replayingAtClick = panel->isReplaying();
            f_click_row(treeView, pathNode1);
        }, delayMs);
        const gint64 deadline = g_get_monotonic_time() + 1500000;
        while (g_get_monotonic_time() < deadline) {
            gtk_main_iteration_do(false);
            if (clicked and panel->isReplaying()) replayedAfterClick = true;
            g_usleep(500);
        }
        ASSERT_TRUE(clicked);
        EXPECT_EQ(pWin->curr_tree_iter().get_node_id(), 1) << "click " << delayMs << " ms after the timeline click";
        EXPECT_FALSE(panel->isReplaying());
        EXPECT_FALSE(pOverlay->hasSnapshot()) << "the view must not stay frozen on the replayed node";
        if (not replayingAtClick) {
            ++clicksDuringSetup;
            EXPECT_FALSE(replayedAfterClick) << "a click during the set-up must stop the replay before it cycles";
        }
        EXPECT_EQ(iter2.get_node_text_buffer()->get_text(), text2) << "the replayed node should be back as it was";
        EXPECT_FALSE(iter2.get_node_text_buffer()->get_modified());
    }
    EXPECT_GT(clicksDuringSetup, 0) << "no click landed during the set-up of a replay";

    // --- the timeline: another entry clicked during the set-up replays at once ---
    f_select(4);
    f_iterate(300000);
    bool clicked{false};
    timelineView.row_activated(timeline_action_path(panel, 1), *timelineView.get_column(0));
    // activated as GTK does on a click (single-click activation does not react to
    // synthesized events), from a timer so it lands inside the set-up
    Glib::signal_timeout().connect_once([&]() {
        clicked = true;
        timelineView.row_activated(timeline_action_path(panel, 0), *timelineView.get_column(0));
    }, 5);
    bool replayedNode5{false};
    const gint64 deadline = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;
    while (g_get_monotonic_time() < deadline and not replayedNode5) {
        gtk_main_iteration_do(false);
        replayedNode5 = clicked and panel->isReplaying() and pWin->curr_tree_iter().get_node_id() == 5;
        g_usleep(500);
    }
    EXPECT_TRUE(replayedNode5) << "the timeline entry clicked during the set-up should replay";
    f_iterate(6 * G_USEC_PER_SEC);
    EXPECT_FALSE(panel->isReplaying());
    EXPECT_EQ(iter2.get_node_text_buffer()->get_text(), text2);

    panel->clear();
    while (pWin->get_command_bridge()->canUndo()) pWin->get_ct_actions()->requested_step_back();
    drainEvents();
}

TEST(TimelineGUI, ClickDuringReplaySetupTakesEffect)
{
    TestTimelineClickDuringSetupApp app;
    app.run(0, nullptr);
}

// ── what the user does during a replay: it ends first ──────────────────────

class TimelineInterruptedReplayTest : public ::testing::Test
{
protected:
    class App : public TestTimelineReplayAppBase
    {
    public:
        App(TimelineInterruptedReplayTest& rTest, std::function<void()> steps)
         : TestTimelineReplayAppBase{"_test_timeline_interrupted"}, _rTest{rTest}, _steps{std::move(steps)} {}
    private:
        void on_activate() override
        {
            _on_startup();
            auto _quitGuard = scope_guard([this](void*) { quit(); });
            CtMainWin* pWin = _open_window(fs::path(UT::unitTestsDataDir) / "test_документ.ctb");
            ASSERT_TRUE(pWin);
            _rTest.pWin = pWin;
            _select_node(pWin, 1);
            pWin->get_timeline_panel()->clear();
            _rTest.add_text("older_");
            _rTest.add_text("newer_");
            _rTest.now = _rTest.text();
            // messages, such as the one that no text is selected
            sigc::connection answers = Glib::signal_timeout().connect([]() {
                for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                    if (auto pDialog = dynamic_cast<Gtk::MessageDialog*>(pWindow)) pDialog->response(Gtk::RESPONSE_CLOSE);
                }
                return true;
            }, 20);
            _steps();
            answers.disconnect();
            _rTest.iterate(300);
            pWin->force_exit() = true;
            remove_window(*pWin);
        }
        TimelineInterruptedReplayTest& _rTest;
        std::function<void()> _steps;
    };
    void run(std::function<void()> steps)
    {
        App app{*this, std::move(steps)};
        app.run(0, nullptr);
    }
    CtTimelinePanel* panel() { return pWin->get_timeline_panel(); }
    CtCommandBridge* bridge() { return pWin->get_command_bridge(); }
    CtTreeIter node() { return pWin->get_tree_store().get_node_from_node_id(1); }
    std::string text() { return node().get_node_text_buffer()->get_text().raw(); }
    void add_text(const char* added)
    {
        bridge()->beginTextEditSession(1);
        pWin->curr_buffer()->insert(pWin->curr_buffer()->begin(), added);
        bridge()->endTextEditSession();
    }
    static void iterate(const int ms)
    {
        const gint64 until = g_get_monotonic_time() + ms * 1000;
        while (g_get_monotonic_time() < until) {
            while (gtk_events_pending()) gtk_main_iteration_do(false);
            g_usleep(1000);
        }
    }
    bool wait_for(const std::function<bool()>& f_is_done)
    {
        for (int i = 0; i < 1000 and not f_is_done(); ++i) iterate(10);
        return f_is_done();
    }
    void activate(const size_t actionIdx)
    {
        auto& treeView = panel()->getTreeView();
        treeView.row_activated(timeline_action_path(panel(), actionIdx), *treeView.get_column(0));
    }
    // The page has the text of before the first action
    void start_replay()
    {
        size_t numActions{0};
        for (const auto& group : panel()->getTreeView().get_model()->children()) numActions += group.children().size();
        activate(numActions - 1);
        ASSERT_TRUE(wait_for([this]() { return panel()->isReplaying() and std::string::npos == text().find("older_"); }));
    }
    void trigger(const char* command)
    {
        pWin->get_ct_menu().find_action(command)->run_action();
        iterate(50);
    }
    void wait_for_the_end() { EXPECT_TRUE(wait_for([this]() { return not panel()->isReplaying(); })); }
    // Queued like ones from the window system
    void press_key(const guint keyval, const guint state = 0, const bool isModifier = false)
    {
        for (const GdkEventType type : {GDK_KEY_PRESS, GDK_KEY_RELEASE}) {
            GdkEvent* pEvent = gdk_event_new(type);
            pEvent->key.window = GDK_WINDOW(g_object_ref(gtk_widget_get_window(GTK_WIDGET(pWin->gobj()))));
            pEvent->key.send_event = TRUE;
            pEvent->key.time = GDK_CURRENT_TIME;
            pEvent->key.state = state;
            pEvent->key.keyval = keyval;
            pEvent->key.is_modifier = isModifier;
            GdkKeymapKey* pKeys{nullptr};
            gint numKeys{0};
            if (gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), keyval, &pKeys, &numKeys)) {
                pEvent->key.hardware_keycode = static_cast<guint16>(pKeys[0].keycode);
                g_free(pKeys);
            }
            gdk_event_set_device(pEvent, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
            gdk_display_put_event(gdk_display_get_default(), pEvent);
            gdk_event_free(pEvent);
        }
    }
    void mouse(const GdkEventType type, GdkWindow* pGdkWindow, const double x, const double y)
    {
        GdkEvent* pEvent = gdk_event_new(type);
        GdkWindow* const pWindow = GDK_WINDOW(g_object_ref(pGdkWindow));
        if (GDK_MOTION_NOTIFY == type) {
            pEvent->motion.window = pWindow;
            pEvent->motion.x = x;
            pEvent->motion.y = y;
            pEvent->motion.state = GDK_BUTTON1_MASK;
        }
        else {
            pEvent->button.window = pWindow;
            pEvent->button.x = x;
            pEvent->button.y = y;
            pEvent->button.button = 1;
        }
        gdk_event_set_device(pEvent, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
        gdk_display_put_event(gdk_display_get_default(), pEvent);
        gdk_event_free(pEvent);
    }

    CtMainWin*  pWin{nullptr};
    std::string now;
};

TEST_F(TimelineInterruptedReplayTest, TypedText)
{
    run([this]() {
        // also while a state is being laid out, when the replay cannot stop at once
        for (const int delayMs : {0, 30, 150, 400, 650, 690, 700, 710, 730}) {
            SCOPED_TRACE(delayMs);
            start_replay();
            pWin->get_text_view().mm().grab_focus();
            press_key(GDK_KEY_Shift_L, 0, true);
            iterate(1);
            EXPECT_TRUE(panel()->isReplaying()) << "a key that does nothing";
            bool isTyped{false};
            Glib::signal_timeout().connect_once([&]() {
                for (const guint keyval : {GDK_KEY_t, GDK_KEY_y, GDK_KEY_p}) press_key(keyval);
                isTyped = true;
            }, delayMs);
            ASSERT_TRUE(wait_for([&]() { return isTyped; }));
            iterate(200);
            EXPECT_FALSE(panel()->isReplaying());
            std::string typed = text();
#ifdef _WIN32
            // the input method of Windows takes no text from the events of a test
            if (now == typed) continue;
#endif
            const size_t pos = typed.find("typ");
            ASSERT_NE(std::string::npos, pos) << "the typed text is lost";
            EXPECT_EQ(now, typed.erase(pos, 3));
            pWin->get_ct_actions()->requested_step_back();
            iterate(50);
            EXPECT_EQ(now, text());
        }
    });
}

TEST_F(TimelineInterruptedReplayTest, ClickInThePage)
{
    run([this]() {
        start_replay();
        GdkWindow* const pGdkWindow = pWin->get_text_view().mm().get_window(Gtk::TEXT_WINDOW_TEXT)->gobj();
        mouse(GDK_BUTTON_PRESS, pGdkWindow, 30, 30);
        mouse(GDK_BUTTON_RELEASE, pGdkWindow, 30, 30);
        iterate(200);
        EXPECT_FALSE(panel()->isReplaying());
        EXPECT_EQ(now, text());
    });
}

// Scrolling is no work in the page: the replay goes on, and the page stays where the user scrolls to
TEST_F(TimelineInterruptedReplayTest, Scroll)
{
    run([this]() {
        std::string lines;
        for (int i = 0; i < 300; ++i) lines += "line\n";
        bridge()->beginTextEditSession(1);
        pWin->curr_buffer()->insert(pWin->curr_buffer()->end(), lines);
        bridge()->endTextEditSession();
        add_text("later_"); // with the lines in both states of the page
        iterate(200);
        activate(0);
        ASSERT_TRUE(wait_for([this]() { return panel()->isReplaying(); }));
        iterate(200);
        auto vAdj = pWin->getScrolledwindowText().get_vadjustment();
        vAdj->set_value(500);
        iterate(1000);
        EXPECT_TRUE(panel()->isReplaying());
        EXPECT_NEAR(500, vAdj->get_value(), 30);
        wait_for_the_end();
        iterate(200);
        EXPECT_NEAR(500, vAdj->get_value(), 30);
    });
}

TEST_F(TimelineInterruptedReplayTest, Undo)
{
    run([this]() {
        start_replay();
        trigger("act_undo");
        wait_for_the_end();
        EXPECT_NE(std::string::npos, text().find("older_"));
        EXPECT_EQ(std::string::npos, text().find("newer_"));
    });
}

TEST_F(TimelineInterruptedReplayTest, Format)
{
    run([this]() {
        const auto stepsBefore = bridge()->getUndoStackDescriptions();
        start_replay();
        pWin->curr_buffer()->select_range(pWin->curr_buffer()->get_iter_at_offset(0), pWin->curr_buffer()->get_iter_at_offset(3));
        trigger("fmt_bold");
        wait_for_the_end();
        EXPECT_EQ(now, text());
        if (bridge()->getUndoStackDescriptions().size() > stepsBefore.size()) bridge()->undo(1);
        EXPECT_EQ(stepsBefore, bridge()->getUndoStackDescriptions()) << "steps that the user did not make";
        EXPECT_EQ(now, text());
    });
}

TEST_F(TimelineInterruptedReplayTest, DuplicateNode)
{
    run([this]() {
        start_replay();
        trigger("tree_dup_node");
        ASSERT_NE(1, pWin->curr_tree_iter().get_node_id());
        EXPECT_EQ(now, pWin->curr_buffer()->get_text().raw());
    });
}

// A shape drawn on a canvas that the replay shows as it was
TEST_F(TimelineInterruptedReplayTest, DrawnStroke)
{
    run([this]() {
        CtDrawingOverlay* const pOverlay = pWin->get_drawing_overlay();
        const auto pNode = bridge()->getDocumentModel()->getNodeById(1);
        CtDrawingCanvas canvas;
        canvas.x = 40;
        canvas.y = 40;
        canvas.width = 300;
        canvas.height = 250;
        const size_t canvasIdx = pNode->getDrawingCanvases().size();
        bridge()->executeCommand(std::make_unique<AddCanvasCommand>(bridge()->getDocumentModel(), 1, canvas));
        for (const double y : {50.0, 80.0}) {
            CtDrawingStroke stroke;
            stroke.type = CtDrawingElementType::Line;
            stroke.points = {{50, y}, {120, y}};
            bridge()->executeCommand(std::make_unique<DrawStrokeCommand>(bridge()->getDocumentModel(), 1, canvasIdx, stroke));
        }
        const auto f_strokes = [&]() { return pNode->getDrawingCanvases().at(canvasIdx).strokes.size(); };
        pWin->getScrolledwindowText().get_vadjustment()->set_value(0);
        pOverlay->setDrawingMode(true);
        pOverlay->setCurrentTool(CtDrawingTool::Pencil);
        iterate(100);
        activate(0);
        ASSERT_TRUE(wait_for([&]() { return panel()->isReplaying() and 1u == f_strokes(); }));
        GdkWindow* const pGdkWindow = pOverlay->getDrawingArea().get_window()->gobj();
        mouse(GDK_BUTTON_PRESS, pGdkWindow, 100, 180);
        for (int x = 110; x <= 160; x += 10) mouse(GDK_MOTION_NOTIFY, pGdkWindow, x, 180);
        mouse(GDK_BUTTON_RELEASE, pGdkWindow, 160, 180);
        iterate(300);
        EXPECT_FALSE(panel()->isReplaying());
        ASSERT_EQ(3u, f_strokes()) << "the stroke is lost";
        pOverlay->setDrawingMode(false);
        bridge()->undo(1);
        ASSERT_EQ(2u, f_strokes());
        EXPECT_EQ(80.0, pNode->getDrawingCanvases().at(canvasIdx).strokes.at(1).points.at(0).y);
    });
}

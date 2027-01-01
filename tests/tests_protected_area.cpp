/*
 * tests_protected_area.cpp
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

#include "ct_app.h"
#include "ct_command_bridge.h"
#include "ct_misc_utils.h"
#include "ct_protected_area.h"
#include "ct_storage_control.h"
#include "ct_storage_sqlite.h"
#include "ct_storage_xml.h"
#include "ct_command.h"
#include "ct_node_commands.h"
#include "ct_timeline_panel.h"
#include "ct_timeline_storage.h"
#include "ct_menu.h"
#include "ct_const.h"
#include "ct_actions.h"
#include "ct_imports.h"
#include "ct_codebox.h"
#include "ct_table.h"
#include "tests_common.h"

#include "gtest/gtest.h"

#include <sqlite3.h>
#include <fstream>
#include <glib/gstdio.h>
#if defined(_WIN32)
#include <sys/utime.h>
#else
#include <utime.h>
#endif
#include <map>
#include <algorithm>
#include <iterator>
#if !defined(_WIN32)
#include <csignal>
#include <sys/resource.h>
#endif

// ── protecting a node is persisted, and marked in the level bitfield ───────

class ProtectedFlagRoundTripApp : public CtApp
{
public:
    ProtectedFlagRoundTripApp() : CtApp{"_test_protflag_rt", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void ProtectedFlagRoundTripApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin1 = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin1->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDir = pWin1->get_ct_tmp()->getHiddenDirPath("UT_PROTFLAG");
    fs::path tmpDoc = tmpDir / "protflag_test.ctb";
    pWin1->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

    CtTreeIter treeIter = pWin1->get_tree_store().get_node_from_node_name("b");
    ASSERT_TRUE(treeIter);
    const gint64 nodeId = treeIter.get_node_id();
    EXPECT_FALSE(pWin1->get_protected_areas().is_protected_root(nodeId)) << "should default to off";

    Glib::ustring error;
    ASSERT_TRUE(pWin1->get_protected_areas().protect(treeIter, "swordfish", error)) << error.raw();
    ASSERT_TRUE(pWin1->file_save(false/*need_vacuum*/));

    pWin1->force_exit() = true;
    remove_window(*pWin1);

    // Raw file check: the storage marks bit 3 of node.level so that a leftover
    // protected_area row can be recognised as stale, and it leaves the other
    // flags packed in that column alone
    {
        sqlite3* pDb{nullptr};
        ASSERT_EQ(SQLITE_OK, sqlite3_open_v2(tmpDoc.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr));
        sqlite3_stmt* pStmt{nullptr};
        ASSERT_EQ(SQLITE_OK, sqlite3_prepare_v2(pDb, "SELECT level FROM node WHERE name='b'", -1, &pStmt, nullptr));
        ASSERT_EQ(SQLITE_ROW, sqlite3_step(pStmt));
        const gint64 level = sqlite3_column_int64(pStmt, 0);
        EXPECT_EQ(0x08, level & 0x08) << "protected root bit missing from node.level";
        EXPECT_EQ(0, level & 0x07) << "the other level bits were disturbed";
        sqlite3_finalize(pStmt);
        sqlite3_close(pDb);
    }

    // reopening finds the area again, from the protected_area table
    CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin2->file_open(tmpDoc, ""/*node*/, ""/*anchor*/));
    EXPECT_TRUE(pWin2->get_protected_areas().is_protected_root(nodeId)) << "protection not persisted";
    EXPECT_TRUE(pWin2->get_protected_areas().is_locked(nodeId));

    // and it is per node: the neighbours are untouched
    CtTreeIter treeIterD = pWin2->get_tree_store().get_node_from_node_name("d");
    ASSERT_TRUE(treeIterD);
    EXPECT_FALSE(pWin2->get_protected_areas().is_protected_root(treeIterD.get_node_id()));

    pWin2->force_exit() = true;
    remove_window(*pWin2);
}

TEST(ProtectedAreaFlag, SqliteSaveAndReload)
{
    ProtectedFlagRoundTripApp app;
    app.run(0, nullptr);
}

// ── the protected_area table stores and returns an encrypted blob ───────────

class ProtectedAreaTableApp : public CtApp
{
public:
    ProtectedAreaTableApp() : CtApp{"_test_protarea_tbl", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void ProtectedAreaTableApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    const std::string secretXml = "<node name=\"diary\"><rich_text>the treasure is buried under the oak</rich_text></node>";

    CtMainWin* pWin1 = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin1->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));

    fs::path tmpDir = pWin1->get_ct_tmp()->getHiddenDirPath("UT_PROTAREA");
    fs::path tmpDoc = tmpDir / "protarea_test.ctb";
    pWin1->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

    CtTreeIter treeIter = pWin1->get_tree_store().get_node_from_node_name("b");
    ASSERT_TRUE(treeIter);
    const gint64 protectedNodeId = treeIter.get_node_id();

    // seal the payload and hand it to the storage backend
    // the row must belong to a genuinely protected node, otherwise the storage
    // treats it as an orphan and filters it out on read
    Glib::ustring protectError;
    ASSERT_TRUE(pWin1->get_protected_areas().protect(treeIter, "swordfish", protectError)) << protectError.raw();
    ASSERT_TRUE(pWin1->file_save(false/*need_vacuum*/));

    CtProtectedAreaRecord record;
    record.nodeId = protectedNodeId;
    record.tsLastSave = 1234567890;
    ASSERT_TRUE(CtCrypto::seal(secretXml, "swordfish", record.envelope, 1000u/*fast for tests*/));

    auto* pStorage = dynamic_cast<CtStorageSqlite*>(pWin1->get_ct_storage()->get_storage_entity());
    ASSERT_TRUE(pStorage) << "expected the sqlite backend";
    pStorage->write_protected_area(record);

    // read it straight back
    std::vector<CtProtectedAreaRecord> readBack = pStorage->read_protected_areas();
    ASSERT_EQ(1u, readBack.size());
    EXPECT_EQ(protectedNodeId, readBack[0].nodeId);
    EXPECT_EQ(1234567890, readBack[0].tsLastSave);
    EXPECT_EQ(record.envelope.kdfSalt, readBack[0].envelope.kdfSalt);
    EXPECT_EQ(record.envelope.iv, readBack[0].envelope.iv);
    EXPECT_EQ(record.envelope.mac, readBack[0].envelope.mac);
    EXPECT_EQ(record.envelope.payload, readBack[0].envelope.payload);
    EXPECT_EQ(record.envelope.kdfIterations, readBack[0].envelope.kdfIterations);

    // the blob is what it claims to be
    std::string recovered;
    ASSERT_TRUE(CtCrypto::unseal(readBack[0].envelope, "swordfish", recovered));
    EXPECT_EQ(secretXml, recovered);
    EXPECT_FALSE(CtCrypto::unseal(readBack[0].envelope, "wrong", recovered));

    // replacing the row for the same node keeps exactly one record
    CtProtectedAreaRecord second = record;
    ASSERT_TRUE(CtCrypto::seal("<node/>", "swordfish", second.envelope, 1000u));
    pStorage->write_protected_area(second);
    EXPECT_EQ(1u, pStorage->read_protected_areas().size());

    // the plaintext must not be findable anywhere in the raw file
    pStorage->write_protected_area(record);
    {
        std::ifstream rawFile{tmpDoc.string(), std::ios::binary};
        ASSERT_TRUE(rawFile.is_open());
        const std::string rawBytes{std::istreambuf_iterator<char>{rawFile}, std::istreambuf_iterator<char>{}};
        EXPECT_EQ(std::string::npos, rawBytes.find("the treasure is buried under the oak"))
            << "protected content found in clear in the document file";
        EXPECT_NE(std::string::npos, rawBytes.find(record.envelope.payload))
            << "the encrypted payload was not written to the file";
    }

    pStorage->remove_protected_area(protectedNodeId);
    EXPECT_TRUE(pStorage->read_protected_areas().empty());

    pWin1->force_exit() = true;
    remove_window(*pWin1);
}

TEST(ProtectedAreaTable, WriteReadDelete)
{
    ProtectedAreaTableApp app;
    app.run(0, nullptr);
}

// ── the payload serialiser round-trips a whole subtree ──────────────────────

class SubtreeSerialisationApp : public CtApp
{
public:
    SubtreeSerialisationApp() : CtApp{"_test_subtree_serial", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

namespace {

struct NodeSnapshot {
    gint64        nodeId{0};
    Glib::ustring name;
    std::string   syntax;
    Glib::ustring text;
    size_t        numWidgets{0};
    int           depth{0};
};

// depth first walk, the same order both times so the vectors compare directly
void collect_subtree(CtTreeIter iter, std::vector<NodeSnapshot>& rCollected, const int depth)
{
    while (iter) {
        NodeSnapshot snapshot;
        snapshot.nodeId = iter.get_node_id();
        snapshot.name = iter.get_node_name();
        snapshot.syntax = iter.get_node_syntax_highlighting();
        snapshot.depth = depth;
        auto pBuffer = iter.get_node_text_buffer();
        if (pBuffer) snapshot.text = pBuffer->get_text();
        snapshot.numWidgets = iter.get_anchored_widgets_fast().size();
        rCollected.push_back(snapshot);
        CtTreeIter child = iter.first_child();
        collect_subtree(child, rCollected, depth + 1);
        ++iter;
    }
}

} // anonymous namespace

void SubtreeSerialisationApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    CtTreeStore& ctTreeStore = pWin->get_tree_store();

    // node "b" carries an image and a three level subtree beneath it
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);

    std::vector<NodeSnapshot> before;
    collect_subtree(rootIter, before, 0);
    // only the subtree of "b", not its siblings
    before.erase(std::remove_if(before.begin(), before.end(),
                                [&](const NodeSnapshot& s){ return 0 == s.depth and s.nodeId != rootIter.get_node_id(); }),
                 before.end());
    ASSERT_EQ(6u, before.size()) << "expected b + c + sh + html + xml + py";
    EXPECT_LT(0u, before[0].numWidgets) << "node b should carry an image";

    const std::string payloadXml = CtProtectedAreaSerial::subtree_to_xml(pWin, rootIter);
    ASSERT_FALSE(payloadXml.empty());
    // the payload really contains the descendants, this is what gets encrypted
    EXPECT_NE(std::string::npos, payloadXml.find("cherrytree_protected_area"));
    for (const NodeSnapshot& snapshot : before) {
        EXPECT_NE(std::string::npos, payloadXml.find(std::string{"\""} + snapshot.name.raw() + "\""))
            << "node name " << snapshot.name.raw() << " missing from the payload";
    }

    // now drop the descendants, the way locking will
    {
        for (CtTreeIter child = rootIter.first_child(); child; ++child) {
            child.remove_all_embedded_widgets();
        }
        while (not rootIter->children().empty()) {
            ctTreeStore.get_store()->erase(rootIter->children().begin());
        }
    }
    ASSERT_TRUE(rootIter->children().empty());
    rootIter.remove_all_embedded_widgets();
    rootIter.set_node_text_buffer(pWin->get_new_text_buffer(), before[0].syntax);
    EXPECT_TRUE(rootIter.get_node_text_buffer()->get_text().empty());

    // and restore
    ASSERT_TRUE(CtProtectedAreaSerial::subtree_from_xml(pWin, payloadXml, rootIter));

    std::vector<NodeSnapshot> after;
    collect_subtree(rootIter, after, 0);
    after.erase(std::remove_if(after.begin(), after.end(),
                               [&](const NodeSnapshot& s){ return 0 == s.depth and s.nodeId != rootIter.get_node_id(); }),
                after.end());

    ASSERT_EQ(before.size(), after.size()) << "subtree shape changed";
    for (size_t i = 0; i < before.size(); ++i) {
        EXPECT_EQ(before[i].nodeId, after[i].nodeId)   << "node id differs at " << i;
        EXPECT_EQ(before[i].name, after[i].name)       << "name differs at " << i;
        EXPECT_EQ(before[i].syntax, after[i].syntax)   << "syntax differs at " << i;
        EXPECT_EQ(before[i].text, after[i].text)       << "text differs at " << i;
        EXPECT_EQ(before[i].depth, after[i].depth)     << "depth differs at " << i;
        EXPECT_EQ(before[i].numWidgets, after[i].numWidgets) << "widget count differs at " << i;
    }

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaSerial, SubtreeRoundTrip)
{
    SubtreeSerialisationApp app;
    app.run(0, nullptr);
}

// ── widgets and drawing canvases survive the payload round-trip ─────────────

class WidgetPayloadApp : public CtApp
{
public:
    WidgetPayloadApp() : CtApp{"_test_widget_payload", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void WidgetPayloadApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    CtTreeStore& ctTreeStore = pWin->get_tree_store();

    // node id 5 ("e") is the widget rich one: images, a codebox and two tables.
    // by id and not by name, because it also has a shared instance
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_id(5);
    ASSERT_TRUE(rootIter);
    ASSERT_TRUE(rootIter->children().empty()) << "this test wants a leaf node";

    // give it a drawing canvas too, so that path is covered
    auto* pBridge = pWin->get_command_bridge();
    ASSERT_TRUE(pBridge and pBridge->isActive());
    auto pNodeModel = pBridge->getDocumentModel()->getNodeById(5);
    ASSERT_TRUE(pNodeModel);
    {
        CtDrawingCanvas canvas;
        canvas.x = 11.5; canvas.y = 22.5; canvas.width = 130.0; canvas.height = 140.0;
        canvas.name = "sketch";
        CtDrawingStroke stroke;
        stroke.color = "#123456";
        stroke.lineWidth = 2.5;
        stroke.opacity = 0.5;
        stroke.points = {{1.0, 2.0}, {3.0, 4.0}};
        canvas.strokes.push_back(std::move(stroke));
        pNodeModel->getDrawingCanvasesMut().push_back(std::move(canvas));
    }

    auto f_widgetTypeCounts = [](CtTreeIter& iter){
        std::map<CtAnchWidgType, size_t> counts;
        for (CtAnchoredWidget* pWidget : iter.get_anchored_widgets_fast()) {
            ++counts[pWidget->get_type()];
        }
        return counts;
    };
    const std::map<CtAnchWidgType, size_t> countsBefore = f_widgetTypeCounts(rootIter);
    const Glib::ustring textBefore = rootIter.get_node_text_buffer()->get_text();
    const std::string syntaxBefore = rootIter.get_node_syntax_highlighting();
    ASSERT_FALSE(countsBefore.empty()) << "expected widgets on node 5";

    const std::string payloadXml = CtProtectedAreaSerial::subtree_to_xml(pWin, rootIter);
    ASSERT_FALSE(payloadXml.empty());

    // wipe the node content, then bring it back from the payload
    rootIter.remove_all_embedded_widgets();
    rootIter.set_node_text_buffer(pWin->get_new_text_buffer(), syntaxBefore);
    pNodeModel->getDrawingCanvasesMut().clear();
    ASSERT_TRUE(rootIter.get_anchored_widgets_fast().empty());

    ASSERT_TRUE(CtProtectedAreaSerial::subtree_from_xml(pWin, payloadXml, rootIter));

    EXPECT_EQ(textBefore.raw(), rootIter.get_node_text_buffer()->get_text().raw());
    const std::map<CtAnchWidgType, size_t> countsAfter = f_widgetTypeCounts(rootIter);
    EXPECT_EQ(countsBefore, countsAfter) << "widget types or counts changed across the payload";

    const auto& canvasesAfter = pNodeModel->getDrawingCanvases();
    ASSERT_EQ(1u, canvasesAfter.size()) << "drawing canvas lost";
    EXPECT_EQ("sketch", canvasesAfter[0].name);
    EXPECT_DOUBLE_EQ(11.5, canvasesAfter[0].x);
    EXPECT_DOUBLE_EQ(140.0, canvasesAfter[0].height);
    ASSERT_EQ(1u, canvasesAfter[0].strokes.size());
    EXPECT_EQ("#123456", canvasesAfter[0].strokes[0].color);
    EXPECT_EQ(2u, canvasesAfter[0].strokes[0].points.size());

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaSerial, WidgetsAndCanvasesRoundTrip)
{
    WidgetPayloadApp app;
    app.run(0, nullptr);
}

// ── end to end: subtree -> xml -> sealed blob -> sqlite -> back again ───────

class EndToEndPayloadApp : public CtApp
{
public:
    EndToEndPayloadApp() : CtApp{"_test_e2e_payload", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void EndToEndPayloadApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));

    fs::path tmpDir = pWin->get_ct_tmp()->getHiddenDirPath("UT_E2E");
    fs::path tmpDoc = tmpDir / "e2e_test.ctb";
    pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

    // NB: file_save_as goes through CtMainWin::_reset_CtTreestore_CtTreeview(),
    // which destroys and rebuilds the tree store, so the reference must be taken
    // after it and never cached across a document level operation
    CtTreeStore& ctTreeStore = pWin->get_tree_store();

    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootNodeId = rootIter.get_node_id();

    // a recognisable secret, to grep for in the raw file afterwards
    const Glib::ustring secretText = "correct-horse-battery-staple-42";
    CtTreeIter childIter = ctTreeStore.get_node_from_node_name("html");
    ASSERT_TRUE(childIter);
    childIter.get_node_text_buffer()->set_text(secretText);

    std::vector<NodeSnapshot> before;
    collect_subtree(rootIter, before, 0);
    before.erase(std::remove_if(before.begin(), before.end(),
                                [&](const NodeSnapshot& s){ return 0 == s.depth and s.nodeId != rootNodeId; }),
                 before.end());
    ASSERT_EQ(6u, before.size());

    // lock: serialise, seal, store, drop the plaintext nodes
    const std::string payloadXml = CtProtectedAreaSerial::subtree_to_xml(pWin, rootIter);
    ASSERT_FALSE(payloadXml.empty());
    EXPECT_NE(std::string::npos, payloadXml.find(secretText.raw())) << "secret missing from the payload";

    // protect and save first, so the node carries the on disk mark that stops
    // the storage treating the row as an orphan
    Glib::ustring protectError;
    ASSERT_TRUE(pWin->get_protected_areas().protect(rootIter, "hunter2", protectError)) << protectError.raw();
    ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));

    CtProtectedAreaRecord record;
    record.nodeId = rootNodeId;
    ASSERT_TRUE(CtCrypto::seal(payloadXml, "hunter2", record.envelope, 1000u/*fast for tests*/));

    auto* pStorage = dynamic_cast<CtStorageSqlite*>(pWin->get_ct_storage()->get_storage_entity());
    ASSERT_TRUE(pStorage);
    pStorage->write_protected_area(record);

    for (CtTreeIter child = rootIter.first_child(); child; ++child) {
        child.remove_all_embedded_widgets();
    }
    while (not rootIter->children().empty()) {
        ctTreeStore.get_store()->erase(rootIter->children().begin());
    }
    rootIter.remove_all_embedded_widgets();
    rootIter.set_node_text_buffer(pWin->get_new_text_buffer(), before[0].syntax);

    // unlock: read back, unseal, restore
    std::vector<CtProtectedAreaRecord> stored = pStorage->read_protected_areas();
    ASSERT_EQ(1u, stored.size());
    EXPECT_EQ(rootNodeId, stored[0].nodeId);

    std::string wrongPasswordPlaintext;
    EXPECT_FALSE(CtCrypto::unseal(stored[0].envelope, "hunter3", wrongPasswordPlaintext));

    std::string recoveredXml;
    ASSERT_TRUE(CtCrypto::unseal(stored[0].envelope, "hunter2", recoveredXml));
    EXPECT_EQ(payloadXml, recoveredXml);
    ASSERT_TRUE(CtProtectedAreaSerial::subtree_from_xml(pWin, recoveredXml, rootIter));

    std::vector<NodeSnapshot> after;
    collect_subtree(rootIter, after, 0);
    after.erase(std::remove_if(after.begin(), after.end(),
                               [&](const NodeSnapshot& s){ return 0 == s.depth and s.nodeId != rootNodeId; }),
                after.end());
    ASSERT_EQ(before.size(), after.size());
    for (size_t i = 0; i < before.size(); ++i) {
        EXPECT_EQ(before[i].nodeId, after[i].nodeId) << "at " << i;
        EXPECT_EQ(before[i].name, after[i].name)     << "at " << i;
        EXPECT_EQ(before[i].text, after[i].text)     << "at " << i;
        EXPECT_EQ(before[i].numWidgets, after[i].numWidgets) << "at " << i;
    }

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaEndToEnd, SealStoreReadUnsealRestore)
{
    EndToEndPayloadApp app;
    app.run(0, nullptr);
}

// ── protect, save, reopen locked, unlock ───────────────────────────────────

class ProtectLifecycleApp : public CtApp
{
public:
    ProtectLifecycleApp() : CtApp{"_test_protect_lifecycle", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void ProtectLifecycleApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    const Glib::ustring secretText = "correct-horse-battery-staple-42";
    const Glib::ustring rootSecretText = "root-level-secret-zebra-99";
    fs::path tmpDoc;
    std::vector<NodeSnapshot> before;
    gint64 rootNodeId{0};

    // ── phase 1: protect a subtree and save ────────────────────────────────
    {
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
        tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_LIFECYCLE") / "lifecycle.ctb";
        pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

        CtTreeStore& ctTreeStore = pWin->get_tree_store();
        CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
        ASSERT_TRUE(rootIter);
        rootNodeId = rootIter.get_node_id();

        CtTreeIter childIter = ctTreeStore.get_node_from_node_name("html");
        ASSERT_TRUE(childIter);
        childIter.get_node_text_buffer()->set_text(secretText);
        // the protected root's OWN content must be protected too
        rootIter.get_node_text_buffer()->set_text(rootSecretText);

        collect_subtree(rootIter, before, 0);
        before.erase(std::remove_if(before.begin(), before.end(),
                                    [&](const NodeSnapshot& s){ return 0 == s.depth and s.nodeId != rootNodeId; }),
                     before.end());
        ASSERT_EQ(6u, before.size());

        CtProtectedAreas& areas = pWin->get_protected_areas();
        Glib::ustring error;
        ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();
        EXPECT_TRUE(areas.is_protected_root(rootNodeId));
        EXPECT_TRUE(areas.is_unlocked(rootNodeId)) << "the area stays open right after protecting";
        // the subtree is still there to work in
        EXPECT_FALSE(rootIter->children().empty());

        // nesting is refused
        CtTreeIter innerIter = ctTreeStore.get_node_from_node_name("sh");
        ASSERT_TRUE(innerIter);
        EXPECT_FALSE(areas.protect(innerIter, "other", error));
        EXPECT_EQ(rootNodeId, areas.enclosing_area_id(innerIter));

        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        pWin->force_exit() = true;
        remove_window(*pWin);
    }

    // ── phase 2: the saved file must not hold the plaintext ────────────────
    {
        std::ifstream rawFile{tmpDoc.string(), std::ios::binary};
        ASSERT_TRUE(rawFile.is_open());
        const std::string rawBytes{std::istreambuf_iterator<char>{rawFile}, std::istreambuf_iterator<char>{}};
        EXPECT_EQ(std::string::npos, rawBytes.find(secretText.raw()))
            << "protected content found in clear in the saved document";
        EXPECT_EQ(std::string::npos, rawBytes.find(rootSecretText.raw()))
            << "the protected root's own content found in clear in the saved document";
        // content that was already written to this file before protecting must
        // be gone from it too, not merely left behind unreferenced
        EXPECT_EQ(std::string::npos, rawBytes.find("BOLDWORDBOLDWORDBOLDWORD"))
            << "pre-existing plaintext of the protected root survived in the file";
        EXPECT_EQ(std::string::npos, rawBytes.find("html"))
            << "a protected node name found in clear in the saved document";

        sqlite3* pDb{nullptr};
        ASSERT_EQ(SQLITE_OK, sqlite3_open_v2(tmpDoc.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr));
        sqlite3_stmt* pStmt{nullptr};
        // the descendants own no rows at all
        ASSERT_EQ(SQLITE_OK, sqlite3_prepare_v2(pDb,
            "SELECT COUNT(*) FROM children WHERE father_id=(SELECT node_id FROM node WHERE name='b')",
            -1, &pStmt, nullptr));
        ASSERT_EQ(SQLITE_ROW, sqlite3_step(pStmt));
        EXPECT_EQ(0, sqlite3_column_int(pStmt, 0)) << "protected descendants still have children rows";
        sqlite3_finalize(pStmt);
        // and there is exactly one blob
        ASSERT_EQ(SQLITE_OK, sqlite3_prepare_v2(pDb, "SELECT COUNT(*) FROM protected_area", -1, &pStmt, nullptr));
        ASSERT_EQ(SQLITE_ROW, sqlite3_step(pStmt));
        EXPECT_EQ(1, sqlite3_column_int(pStmt, 0));
        sqlite3_finalize(pStmt);
        sqlite3_close(pDb);
    }

    // ── phase 3: reopen, it is locked, then unlock and compare ─────────────
    {
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(tmpDoc, ""/*node*/, ""/*anchor*/));
        CtTreeStore& ctTreeStore = pWin->get_tree_store();
        CtProtectedAreas& areas = pWin->get_protected_areas();

        EXPECT_TRUE(areas.is_protected_root(rootNodeId));
        EXPECT_TRUE(areas.is_locked(rootNodeId)) << "an area must come back locked";

        CtTreeIter rootIter = ctTreeStore.get_node_from_node_id(rootNodeId);
        ASSERT_TRUE(rootIter) << "the protected root itself stays visible";
        EXPECT_EQ("b", rootIter.get_node_name());
        EXPECT_TRUE(rootIter->children().empty()) << "the descendants must not be in the tree while locked";
        EXPECT_FALSE(ctTreeStore.get_node_from_node_id(before[1].nodeId)) << "a locked descendant is reachable";

        Glib::ustring error;
        EXPECT_FALSE(areas.unlock(rootNodeId, "wrong password", error));
        EXPECT_TRUE(areas.is_locked(rootNodeId));
        EXPECT_TRUE(rootIter->children().empty()) << "a failed unlock must not leak anything";

        ASSERT_TRUE(areas.unlock(rootNodeId, "swordfish", error)) << error.raw();
        EXPECT_TRUE(areas.is_unlocked(rootNodeId));

        std::vector<NodeSnapshot> after;
        collect_subtree(rootIter, after, 0);
        after.erase(std::remove_if(after.begin(), after.end(),
                                   [&](const NodeSnapshot& s){ return 0 == s.depth and s.nodeId != rootNodeId; }),
                    after.end());
        ASSERT_EQ(before.size(), after.size()) << "the subtree did not come back whole";
        for (size_t i = 0; i < before.size(); ++i) {
            EXPECT_EQ(before[i].nodeId, after[i].nodeId) << "at " << i;
            EXPECT_EQ(before[i].name, after[i].name)     << "at " << i;
            EXPECT_EQ(before[i].text, after[i].text)     << "at " << i;
            EXPECT_EQ(before[i].numWidgets, after[i].numWidgets) << "at " << i;
        }

        // the restored nodes are in the document model too
        auto* pBridge = pWin->get_command_bridge();
        ASSERT_TRUE(pBridge and pBridge->isActive());
        for (const NodeSnapshot& snapshot : after) {
            EXPECT_TRUE(pBridge->getDocumentModel()->getNodeById(snapshot.nodeId))
                << "node " << snapshot.nodeId << " missing from the document model";
        }

        // locking again puts it away
        ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();
        EXPECT_TRUE(areas.is_locked(rootNodeId));
        EXPECT_TRUE(rootIter->children().empty());

        pWin->force_exit() = true;
        remove_window(*pWin);
    }
}

TEST(ProtectedAreaLifecycle, ProtectSaveReopenUnlock)
{
    ProtectLifecycleApp app;
    app.run(0, nullptr);
}

// ── locking purges the undo history of the nodes that leave the tree ────────

class LockPurgesUndoApp : public CtApp
{
public:
    LockPurgesUndoApp() : CtApp{"_test_lock_purge_undo", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void LockPurgesUndoApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_PURGE") / "purge.ctb";
    pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtProtectedAreas& areas = pWin->get_protected_areas();
    auto* pBridge = pWin->get_command_bridge();
    ASSERT_TRUE(pBridge and pBridge->isActive());
    CtCommandManager& commandManager = pBridge->getCommandManager();

    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootNodeId = rootIter.get_node_id();
    CtTreeIter insideIter = ctTreeStore.get_node_from_node_name("html");
    ASSERT_TRUE(insideIter);
    const gint64 insideNodeId = insideIter.get_node_id();
    CtTreeIter outsideIter = ctTreeStore.get_node_from_node_name("d");
    ASSERT_TRUE(outsideIter);
    const gint64 outsideNodeId = outsideIter.get_node_id();

    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();

    // one edit inside the area, one outside it
    commandManager.clear();
    {
        auto insideCmd = std::make_unique<CompoundCommand>("edit inside");
        insideCmd->setNodeId(insideNodeId);
        commandManager.addCommandToStack(std::move(insideCmd));
        auto outsideCmd = std::make_unique<CompoundCommand>("edit outside");
        outsideCmd->setNodeId(outsideNodeId);
        commandManager.addCommandToStack(std::move(outsideCmd));
    }
    EXPECT_EQ(2u, commandManager.getUndoStackDescriptions().size());

    ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();

    const std::vector<std::string> remaining = commandManager.getUndoStackDescriptions();
    ASSERT_EQ(1u, remaining.size()) << "the entry touching the locked node should be gone";
    // the manager prefixes an index, so match on the description itself
    EXPECT_NE(std::string::npos, remaining[0].find("edit outside")) << "the wrong entry was purged: " << remaining[0];
    EXPECT_EQ(std::string::npos, remaining[0].find("edit inside"));

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaUndo, LockPurgesHistoryOfLockedNodes)
{
    LockPurgesUndoApp app;
    app.run(0, nullptr);
}

// ── changing the password invalidates the old one ───────────────────────────

class ChangePasswordApp : public CtApp
{
public:
    ChangePasswordApp() : CtApp{"_test_change_password", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void ChangePasswordApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_CHGPW") / "chgpw.ctb";
    pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtProtectedAreas& areas = pWin->get_protected_areas();
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootNodeId = rootIter.get_node_id();

    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "first-password", error)) << error.raw();
    ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();
    ASSERT_TRUE(areas.unlock(rootNodeId, "first-password", error)) << error.raw();

    ASSERT_TRUE(areas.change_password(rootNodeId, "second-password", error)) << error.raw();
    ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
    ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();

    // the old password must no longer open it, the new one must
    EXPECT_FALSE(areas.unlock(rootNodeId, "first-password", error));
    EXPECT_TRUE(areas.is_locked(rootNodeId));
    ASSERT_TRUE(areas.unlock(rootNodeId, "second-password", error)) << error.raw();
    EXPECT_FALSE(rootIter->children().empty()) << "the content came back under the new password";

    // Change and remove ask for the password also while the area is unlocked, and
    // only the right one is accepted
    ASSERT_TRUE(areas.is_unlocked(rootNodeId));
    error.clear();
    EXPECT_FALSE(areas.unlock(rootNodeId, "wrong password", error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(areas.unprotect(rootNodeId, "wrong password", error));
    EXPECT_TRUE(areas.is_protected_root(rootNodeId));
    EXPECT_TRUE(areas.is_unlocked(rootNodeId)) << "a wrong password must not lock the area";
    EXPECT_FALSE(rootIter->children().empty());
    EXPECT_TRUE(areas.unlock(rootNodeId, "second-password", error)) << error.raw();
    EXPECT_TRUE(areas.unprotect(rootNodeId, "second-password", error)) << error.raw();
    EXPECT_FALSE(areas.is_protected_root(rootNodeId));

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaPassword, ChangePasswordInvalidatesTheOldOne)
{
    ChangePasswordApp app;
    app.run(0, nullptr);
}

// ── every action referenced by the default menus really exists ──────────────

class MenuActionIdsApp : public CtApp
{
public:
    MenuActionIdsApp() : CtApp{"_test_menu_action_ids", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void MenuActionIdsApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    CtMenu& menu = pWin->get_ct_menu();

    std::set<std::string> knownIds;
    for (const CtMenuAction& action : menu.get_actions()) {
        knownIds.insert(action.id);
    }
    ASSERT_FALSE(knownIds.empty());

    // pull every id out of a menu config string, ignoring separators and the
    // "{SubMenuName," markers
    auto f_checkConfig = [&knownIds](const char* configName, const std::string& configStr){
        for (std::string token : str::split(configStr, ",")) {
            if (not token.empty() and '{' == token[0]) token = token.substr(1);
            if (token.empty() or "separator" == token or "}" == token) continue;
            EXPECT_NE(0u, knownIds.count(token))
                << "menu config " << configName << " refers to the unknown action '" << token << "'";
        }
    };
    f_checkConfig("MENUBAR_TREE_DEFAULT", CtConst::MENUBAR_TREE_DEFAULT);
    f_checkConfig("POPUP_NODE_DEFAULT", CtConst::POPUP_NODE_DEFAULT);

    // and specifically the password protection entries added for this feature
    for (const char* actionId : {"tree_node_protect", "tree_node_unprotect",
                                 "tree_node_change_password", "tree_lock_protected",
                                 "TreeProtectSubMenu"}) {
        EXPECT_NE(0u, knownIds.count(actionId)) << "action '" << actionId << "' is not registered";
    }

    // two actions on the same keys: only one of them ever runs. The comparison is on the
    // parsed keys, where "L" and "l" are the same. The terminal's own shortcuts work
    // only when it has the focus, so they may repeat others.
    std::map<std::pair<guint, guint>, std::string> actionByKeys;
    for (const CtMenuAction& action : menu.get_actions()) {
        if (action.built_in_shortcut.empty() or str::startswith(action.id, "term_")) continue;
        guint key{0};
        GdkModifierType mod{};
        gtk_accelerator_parse(action.built_in_shortcut.c_str(), &key, &mod);
        ASSERT_NE(0u, key) << action.id << " has the invalid shortcut " << action.built_in_shortcut;
        const auto inserted = actionByKeys.insert({{key, static_cast<guint>(mod)}, action.id});
        EXPECT_TRUE(inserted.second) << action.id << " and " << inserted.first->second
                                     << " share the shortcut " << action.built_in_shortcut;
    }

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaMenu, DefaultMenuActionIdsAllResolve)
{
    MenuActionIdsApp app;
    app.run(0, nullptr);
}

// ── formats that cannot hold the blobs must refuse, not drop content ────────

class NonSqliteRefusalApp : public CtApp
{
public:
    NonSqliteRefusalApp() : CtApp{"_test_nonsqlite_refuse", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void NonSqliteRefusalApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDir = pWin->get_ct_tmp()->getHiddenDirPath("UT_NOSQL");
    pWin->file_save_as((tmpDir / "nosql.ctb").string(), CtDocType::SQLite, ""/*password*/);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtProtectedAreas& areas = pWin->get_protected_areas();
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootNodeId = rootIter.get_node_id();

    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();
    ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();

    // with a locked area the XML backend must refuse rather than write a file
    // that silently lacks the protected content
    {
        CtStorageXml xmlStorage{pWin};
        Glib::ustring saveError;
        const fs::path xmlPath = tmpDir / "should_not_exist.ctd";
        EXPECT_FALSE(xmlStorage.save_treestore(xmlPath, CtStorageSyncPending{}, saveError,
                                               CtExporting::NONESAVEAS));
        EXPECT_FALSE(saveError.empty()) << "the refusal must explain itself";
        EXPECT_FALSE(fs::is_regular_file(xmlPath)) << "no file should have been written";
    }

    // once unlocked it is allowed through, that is the confirmed decrypt path
    ASSERT_TRUE(areas.unlock(rootNodeId, "swordfish", error)) << error.raw();
    {
        CtStorageXml xmlStorage{pWin};
        Glib::ustring saveError;
        const fs::path xmlPath = tmpDir / "unlocked_ok.ctd";
        EXPECT_TRUE(xmlStorage.save_treestore(xmlPath, CtStorageSyncPending{}, saveError,
                                              CtExporting::NONESAVEAS)) << saveError.raw();
        EXPECT_TRUE(fs::is_regular_file(xmlPath));
    }

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaFormats, XmlRefusesWhileLockedAndAcceptsWhenUnlocked)
{
    NonSqliteRefusalApp app;
    app.run(0, nullptr);
}

// ── bookmarks inside an area survive a lock/unlock cycle ───────────────────

class BookmarkSurvivalApp : public CtApp
{
public:
    BookmarkSurvivalApp() : CtApp{"_test_bookmark_survival", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void BookmarkSurvivalApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    pWin->file_save_as((pWin->get_ct_tmp()->getHiddenDirPath("UT_BOOKM") / "bookm.ctb").string(),
                       CtDocType::SQLite, ""/*password*/);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtProtectedAreas& areas = pWin->get_protected_areas();
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootNodeId = rootIter.get_node_id();
    CtTreeIter insideIter = ctTreeStore.get_node_from_node_name("html");
    ASSERT_TRUE(insideIter);
    const gint64 insideNodeId = insideIter.get_node_id();

    ctTreeStore.bookmarks_add(insideNodeId);
    ASSERT_TRUE(ctTreeStore.is_node_bookmarked(insideNodeId));

    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();
    ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();
    // while locked the node is gone, so its bookmark is gone from the menu too
    EXPECT_FALSE(ctTreeStore.is_node_bookmarked(insideNodeId));

    ASSERT_TRUE(areas.unlock(rootNodeId, "swordfish", error)) << error.raw();
    EXPECT_TRUE(ctTreeStore.is_node_bookmarked(insideNodeId))
        << "the bookmark should have travelled inside the encrypted payload";

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaBookmarks, SurviveALockUnlockCycle)
{
    BookmarkSurvivalApp app;
    app.run(0, nullptr);
}

// ── locking must stop showing the content that was on screen ───────────────

class LockStopsShowingApp : public CtApp
{
public:
    LockStopsShowingApp() : CtApp{"_test_cursormove", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void LockStopsShowingApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    pWin->file_save_as((pWin->get_ct_tmp()->getHiddenDirPath("UT_CURSOR") / "cursor.ctb").string(),
                       CtDocType::SQLite, ""/*password*/);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtProtectedAreas& areas = pWin->get_protected_areas();
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootNodeId = rootIter.get_node_id();

    // sit on the area's own root, the way someone reading it would
    pWin->get_tree_view().set_cursor_safe(rootIter);
    ASSERT_EQ(rootNodeId, pWin->curr_tree_iter().get_node_id());

    const Glib::ustring secretText = "still-on-screen-armadillo-31";
    rootIter.get_node_text_buffer()->set_text(secretText);
    ctTreeStore.text_view_apply_textbuffer(rootIter, &pWin->get_text_view());
    ASSERT_NE(std::string::npos, pWin->curr_buffer()->get_text().raw().find(secretText.raw()))
        << "the fixture should start with the protected content on screen";

    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();
    ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();

    // the whole point: it must not still be on screen after the area closed
    EXPECT_EQ(std::string::npos, pWin->curr_buffer()->get_text().raw().find(secretText.raw()))
        << "the locked content is still displayed after the area closed";
    EXPECT_TRUE(rootIter->children().empty());
    EXPECT_TRUE(areas.is_locked(rootNodeId));

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaLock, LockStopsShowingTheContent)
{
    LockStopsShowingApp app;
    app.run(0, nullptr);
}

// ── removing the protection must actually stick across a reopen ────────────
// Regression test for the reported bug: unprotect cleared the in memory record
// but left the protected_area row behind, so the area came back on reload.

class UnprotectPersistsApp : public CtApp
{
public:
    UnprotectPersistsApp() : CtApp{"_test_unprotect_persists", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void UnprotectPersistsApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    fs::path tmpDoc;
    gint64 childNodeId{0};
    gint64 parentNodeId{0};
    const Glib::ustring secretText = "unprotect-me-pangolin-77";

    // protect a child node, save
    {
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
        tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_UNPROT") / "unprot.ctb";
        pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

        CtTreeStore& ctTreeStore = pWin->get_tree_store();
        CtTreeIter childIter = ctTreeStore.get_node_from_node_name("sh");
        ASSERT_TRUE(childIter);
        childNodeId = childIter.get_node_id();
        CtTreeIter parentIter = ctTreeStore.get_node_from_node_name("b");
        ASSERT_TRUE(parentIter);
        parentNodeId = parentIter.get_node_id();
        childIter.get_node_text_buffer()->set_text(secretText);

        Glib::ustring error;
        ASSERT_TRUE(pWin->get_protected_areas().protect(childIter, "swordfish", error)) << error.raw();
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        pWin->force_exit() = true;
        remove_window(*pWin);
    }

    // reopen, remove the protection, save, close
    {
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(tmpDoc, ""/*node*/, ""/*anchor*/));
        CtProtectedAreas& areas = pWin->get_protected_areas();
        ASSERT_TRUE(areas.is_protected_root(childNodeId));

        Glib::ustring error;
        ASSERT_TRUE(areas.unprotect(childNodeId, "swordfish", error)) << error.raw();
        EXPECT_FALSE(areas.is_protected_root(childNodeId));
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        pWin->force_exit() = true;
        remove_window(*pWin);
    }

    // reopen again: it must be an ordinary node
    {
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(tmpDoc, ""/*node*/, ""/*anchor*/));
        CtTreeStore& ctTreeStore = pWin->get_tree_store();
        CtProtectedAreas& areas = pWin->get_protected_areas();

        EXPECT_FALSE(areas.is_protected_root(childNodeId)) << "the protection came back from the dead";
        EXPECT_FALSE(areas.is_locked(childNodeId));
        EXPECT_FALSE(areas.has_any()) << "a stale blob was left in the document";

        CtTreeIter childIter = ctTreeStore.get_node_from_node_id(childNodeId);
        ASSERT_TRUE(childIter);
        // its content and its subtree are back in the open
        EXPECT_EQ(secretText, childIter.get_node_text_buffer()->get_text());
        EXPECT_FALSE(childIter->children().empty()) << "the subnodes did not come back";

        // and now the parent can be protected, which was the second symptom
        CtTreeIter parentIter = ctTreeStore.get_node_from_node_id(parentNodeId);
        ASSERT_TRUE(parentIter);
        Glib::ustring error;
        EXPECT_TRUE(areas.protect(parentIter, "newpassword", error)) << error.raw();

        pWin->force_exit() = true;
        remove_window(*pWin);
    }
}

TEST(ProtectedAreaUnprotect, RemovingProtectionSurvivesAReopen)
{
    UnprotectPersistsApp app;
    app.run(0, nullptr);
}

// ── a document already left in the broken state repairs itself ─────────────

class StaleBlobRepairApp : public CtApp
{
public:
    StaleBlobRepairApp() : CtApp{"_test_stale_blob_repair", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void StaleBlobRepairApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    fs::path tmpDoc;
    gint64 nodeId{0};
    {
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
        tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_STALE") / "stale.ctb";
        pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);
        CtTreeIter iter = pWin->get_tree_store().get_node_from_node_name("b");
        ASSERT_TRUE(iter);
        nodeId = iter.get_node_id();

        // fabricate the state the bug produced: a blob whose node is not marked
        // as a protected root
        CtProtectedAreaRecord record;
        record.nodeId = nodeId;
        ASSERT_TRUE(CtCrypto::seal("<cherrytree_protected_area/>", "pw", record.envelope, 1000u));
        auto* pStorage = dynamic_cast<CtStorageSqlite*>(pWin->get_ct_storage()->get_storage_entity());
        ASSERT_TRUE(pStorage);
        pStorage->write_protected_area(record);

        std::vector<gint64> staleIds;
        EXPECT_TRUE(pStorage->read_protected_areas(&staleIds).empty())
            << "an orphaned row must not be returned as a real area";
        ASSERT_EQ(1u, staleIds.size()) << "and it should be reported as stale";
        EXPECT_EQ(nodeId, staleIds[0]);

        pWin->force_exit() = true;
        remove_window(*pWin);
    }

    {
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(tmpDoc, ""/*node*/, ""/*anchor*/));
        EXPECT_FALSE(pWin->get_protected_areas().is_protected_root(nodeId));
        EXPECT_FALSE(pWin->get_protected_areas().is_locked(nodeId));

        // and saving clears it out of the document for good
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        auto* pStorage = dynamic_cast<CtStorageSqlite*>(pWin->get_ct_storage()->get_storage_entity());
        ASSERT_TRUE(pStorage);
        std::vector<gint64> staleIds;
        EXPECT_TRUE(pStorage->read_protected_areas(&staleIds).empty());
        EXPECT_TRUE(staleIds.empty()) << "the stale row should have been deleted from the table";

        pWin->force_exit() = true;
        remove_window(*pWin);
    }
}

TEST(ProtectedAreaUnprotect, StaleBlobIsIgnoredAndCleanedUp)
{
    StaleBlobRepairApp app;
    app.run(0, nullptr);
}

// ── the drawings of a protected root stay inside the blob ───────────────────
// Regression: lock() emptied the root's buffer but left the model node alone.
// The overlay renders the canvases from the model and the storage writes them
// from there, so the drawings stayed on screen and were saved unencrypted.

class LockedRootCanvasApp : public CtApp
{
public:
    LockedRootCanvasApp() : CtApp{"_test_locked_root_canvas", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void LockedRootCanvasApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_ROOTCANVAS") / "root_canvas.ctb";
    pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtProtectedAreas& areas = pWin->get_protected_areas();
    auto* pBridge = pWin->get_command_bridge();
    ASSERT_TRUE(pBridge and pBridge->isActive());

    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootNodeId = rootIter.get_node_id();

    auto pNodeModel = pBridge->getDocumentModel()->getNodeById(rootNodeId);
    ASSERT_TRUE(pNodeModel);
    {
        CtDrawingCanvas canvas;
        canvas.x = 5.0; canvas.y = 6.0; canvas.width = 70.0; canvas.height = 80.0;
        canvas.name = "secret sketch";
        CtDrawingStroke stroke;
        stroke.points = {{1.0, 2.0}, {3.0, 4.0}};
        canvas.strokes.push_back(std::move(stroke));
        pNodeModel->getDrawingCanvasesMut().push_back(std::move(canvas));
    }
    // make the storage rewrite the root's rows, as a real drawing edit would
    rootIter.pending_edit_db_node_buff();
    pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/, &rootIter);
    ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));

    auto f_countCanvasRows = [&tmpDoc](const gint64 nodeId)->int{
        sqlite3* pDb{nullptr};
        if (SQLITE_OK != sqlite3_open_v2(tmpDoc.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr)) return -1;
        sqlite3_stmt* pStmt{nullptr};
        int count{-1};
        if (SQLITE_OK == sqlite3_prepare_v2(pDb, "SELECT COUNT(*) FROM drawing_canvas WHERE node_id=?", -1, &pStmt, nullptr)) {
            sqlite3_bind_int64(pStmt, 1, nodeId);
            if (SQLITE_ROW == sqlite3_step(pStmt)) count = sqlite3_column_int(pStmt, 0);
            sqlite3_finalize(pStmt);
        }
        sqlite3_close(pDb);
        return count;
    };
    ASSERT_EQ(1, f_countCanvasRows(rootNodeId)) << "unprotected: the canvas is stored in its own row";

    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();
    ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
    EXPECT_EQ(0, f_countCanvasRows(rootNodeId)) << "protected: the canvas must live in the blob only";

    ASSERT_TRUE(areas.lock(rootNodeId, error)) << error.raw();
    EXPECT_TRUE(pNodeModel->getDrawingCanvases().empty()) << "locked: the model must not keep the drawings";
    EXPECT_TRUE(pNodeModel->getContent().isEmpty()) << "locked: the model must not keep the text";
    EXPECT_TRUE(ctTreeStore.get_node_from_node_id(rootNodeId).get_drawing_canvases().empty());
    ASSERT_TRUE(pWin->file_save(true/*need_vacuum*/)); // the lock of an area without changes needs no save
    EXPECT_EQ(0, f_countCanvasRows(rootNodeId));

    ASSERT_TRUE(areas.unlock(rootNodeId, "swordfish", error)) << error.raw();
    ASSERT_EQ(1u, pNodeModel->getDrawingCanvases().size()) << "unlock must bring the drawing back";
    EXPECT_EQ("secret sketch", pNodeModel->getDrawingCanvases()[0].name);

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaCanvas, LockedRootKeepsDrawingsInBlobOnly)
{
    LockedRootCanvasApp app;
    app.run(0, nullptr);
}

// ── the timeline, a separate file without encryption, hides what is in areas ─

namespace {

std::string read_whole_file(const fs::path& filepath)
{
    std::ifstream file{filepath.string(), std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

// the entries, newest first, as "node id:action type"
std::vector<std::string> timeline_summary(const std::vector<CtTimelineEntry>& entries)
{
    std::vector<std::string> summary;
    for (const CtTimelineEntry& entry : entries) {
        summary.push_back(std::to_string(entry.nodeId) + ":" + entry.actionType);
    }
    return summary;
}

std::vector<std::string> timeline_summary(CtMainWin* pWin)
{
    return timeline_summary(pWin->get_timeline_panel()->get_all_entries());
}

// an edit of the node, as the timeline sees it
void timeline_edit(CtMainWin* pWin, const gint64 nodeId, const std::string& description)
{
    auto pCommand = std::make_unique<CompoundCommand>(description);
    pCommand->setNodeId(nodeId);
    pWin->get_command_bridge()->addCommandToStack(std::move(pCommand));
}

} // namespace

class TimelineHidesAreasApp : public CtApp
{
public:
    TimelineHidesAreasApp() : CtApp{"_test_timeline_area", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void TimelineHidesAreasApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    CtConfig* pConfig = pWin->get_ct_config();
    pConfig->timelineEnabled = true;
    pConfig->timelineShowVisits = true;
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_TLAREA") / "tlarea.ctbx";
    pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);
    const fs::path timelinePath = CtTimelineStorage::get_timeline_file_path(tmpDoc, CtDocType::SQLite);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtProtectedAreas& areas = pWin->get_protected_areas();
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    CtTreeIter insideIter = ctTreeStore.get_node_from_node_name("html");
    CtTreeIter outsideIter = ctTreeStore.get_node_from_node_name("d");
    ASSERT_TRUE(rootIter and insideIter and outsideIter);
    const gint64 rootId = rootIter.get_node_id();
    const gint64 insideId = insideIter.get_node_id();
    const gint64 outsideId = outsideIter.get_node_id();
    CtTimelinePanel* pPanel = pWin->get_timeline_panel();
    pPanel->clear();
    using Summary = std::vector<std::string>;
    const std::string edit = CompoundCommand{""}.getActionType();
    const std::string rootEdited = std::to_string(rootId) + ":" + edit;
    const std::string insideEdited = std::to_string(insideId) + ":" + edit;
    const std::string outsideEdited = std::to_string(outsideId) + ":" + edit;
    const std::string areaProtected = std::to_string(rootId) + ":" + CtTimelinePanel::PROTECTED_ACTION_TYPE;
    const std::string areaVisited = std::to_string(rootId) + ":" + CtTimelinePanel::VISIT_ACTION_TYPE;

    // edits made before the node is protected reach the timeline file
    timeline_edit(pWin, rootId, "Type \"ocelot-root\"");
    timeline_edit(pWin, insideId, "Type \"ocelot-inside\"");
    timeline_edit(pWin, outsideId, "Type \"heron-outside\"");
    EXPECT_EQ((Summary{outsideEdited, insideEdited, rootEdited}), timeline_summary(pWin));
    pWin->update_window_save_needed();
    ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
    ASSERT_NE(std::string::npos, read_whole_file(timelinePath).find("ocelot-inside"));

    // protecting it leaves one "Protected" entry for them, on the root of the area
    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();
    EXPECT_EQ((Summary{outsideEdited, areaProtected}), timeline_summary(pWin));

    // a visit and the edits in the unlocked area
    pPanel->add_visit(ctTreeStore.get_node_from_node_id(insideId));
    EXPECT_EQ((Summary{areaVisited, outsideEdited, areaProtected}), timeline_summary(pWin));
    timeline_edit(pWin, rootId, "Type \"ocelot-root-unlocked\"");
    timeline_edit(pWin, insideId, "Type \"ocelot-inside-unlocked\"");
    const Summary oneStay{areaProtected, areaVisited, outsideEdited, areaProtected};
    EXPECT_EQ(oneStay, timeline_summary(pWin));
    auto* pBridge = pWin->get_command_bridge();
    pBridge->undo();
    pBridge->redo();
    EXPECT_EQ(oneStay, timeline_summary(pWin));
    {
        const CtTimelineEntry entry = pPanel->get_all_entries().front();
        EXPECT_EQ("b", entry.nodeName);
        EXPECT_EQ(std::string{_("Protected")}, entry.actionDescription);
        EXPECT_TRUE(entry.deltaData.empty());
        EXPECT_EQ(-1, entry.regionOffset);
    }

    // the entries of a node moved into the area are hidden as well
    timeline_edit(pWin, outsideId, "Type \"ocelot-moved-in\"");
    CtTreeIter outsideParent = ctTreeStore.get_node_from_node_id(outsideId).parent();
    const gint64 outsideParentId = outsideParent ? outsideParent.get_node_id() : 0;
    auto pDocModel = pBridge->getDocumentModel();
    pBridge->pushNodeCommand(std::make_unique<MoveNodeCommand>(
        pDocModel.get(), outsideId, outsideParentId, 0/*oldPosition*/, rootId, 0/*newPosition*/));
    ASSERT_EQ(rootId, areas.enclosing_area_id(ctTreeStore.get_node_from_node_id(outsideId)));
    const Summary allInArea{areaProtected, areaVisited};
    EXPECT_EQ(allInArea, timeline_summary(pWin));

    // a node deleted in the area is not in the tree any more when the entry is made
    pBridge->pushNodeCommand(pWin->get_ct_actions()->node_delete_build_command(ctTreeStore.get_node_from_node_id(outsideId)));
    ASSERT_FALSE(ctTreeStore.get_node_from_node_id(outsideId));
    EXPECT_EQ(allInArea, timeline_summary(pWin));
    pBridge->undo();
    ASSERT_TRUE(ctTreeStore.get_node_from_node_id(outsideId));
    pBridge->redo();
    ASSERT_FALSE(ctTreeStore.get_node_from_node_id(outsideId));
    EXPECT_EQ(allInArea, timeline_summary(pWin));

    ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
    pWin->get_tree_view().set_cursor_safe(ctTreeStore.get_node_from_node_id(rootId));
    ASSERT_TRUE(areas.lock(rootId, error)) << error.raw();
    ASSERT_TRUE(pWin->file_save(true/*need_vacuum*/));
    const std::string timelineBytes = read_whole_file(timelinePath);
    EXPECT_NE(std::string::npos, timelineBytes.find(_("Protected")));
    EXPECT_EQ(std::string::npos, timelineBytes.find("ocelot")) << "protected text in the timeline file";
    EXPECT_EQ(std::string::npos, timelineBytes.find("html")) << "protected node name in the timeline file";

    // without the protection the edits are recorded again
    ASSERT_TRUE(areas.unprotect(rootId, "swordfish", error)) << error.raw();
    timeline_edit(pWin, insideId, "Type \"open again\"");
    EXPECT_EQ((Summary{insideEdited, areaProtected, areaVisited}), timeline_summary(pWin));

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaTimeline, ContentOfAnAreaIsNotRecorded)
{
    TimelineHidesAreasApp app;
    app.run(0, nullptr);
}

// ── entries on an area already in a timeline file are hidden when it opens ───

class TimelineFileCleanedApp : public CtApp
{
public:
    explicit TimelineFileCleanedApp(const bool timelineEnabled)
     : CtApp{"_test_timeline_clean", Gio::APPLICATION_NON_UNIQUE}, _timelineEnabled{timelineEnabled} { _no_gui = true; }
private:
    void on_activate() override;
    const bool _timelineEnabled;
};

void TimelineFileCleanedApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin1 = _create_window(true/*start_hidden*/);
    pWin1->get_ct_config()->timelineEnabled = _timelineEnabled;
    ASSERT_TRUE(pWin1->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDoc = pWin1->get_ct_tmp()->getHiddenDirPath("UT_TLCLEAN") / "tlclean.ctbx";
    pWin1->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);
    CtTreeStore& ctTreeStore1 = pWin1->get_tree_store();
    CtTreeIter rootIter = ctTreeStore1.get_node_from_node_name("b");
    CtTreeIter insideIter = ctTreeStore1.get_node_from_node_name("html");
    ASSERT_TRUE(rootIter and insideIter);
    const gint64 rootId = rootIter.get_node_id();
    const gint64 insideId = insideIter.get_node_id();
    const gint64 outsideId = ctTreeStore1.get_node_from_node_name("d").get_node_id();
    const std::string insidePath = CtMiscUtil::get_node_hierarchical_name(insideIter, " / ", false/*for_filename*/);
    Glib::ustring error;
    ASSERT_TRUE(pWin1->get_protected_areas().protect(rootIter, "swordfish", error)) << error.raw();
    ASSERT_TRUE(pWin1->file_save(false/*need_vacuum*/));
    pWin1->force_exit() = true;
    remove_window(*pWin1);

    auto f_entry = [](const gint64 nodeId, const std::string& description, const std::string& path){
        CtTimelineEntry entry;
        entry.nodeId = nodeId;
        entry.timestamp = 1000;
        entry.actionDescription = description;
        entry.actionType = "INS";
        entry.nodeName = path;
        entry.nodePath = path;
        return entry;
    };
    {
        auto pStorage = CtTimelineStorage::open(tmpDoc, CtDocType::SQLite);
        ASSERT_TRUE(pStorage);
        pStorage->writeEntries({f_entry(outsideId, "heron-outside", "d"),
                                f_entry(rootId, "ocelot-root", "b"),
                                f_entry(insideId, "ocelot-inside", insidePath),
                                // written before entries had names
                                f_entry(insideId, "ocelot-nameless", "")});
    }
    const fs::path timelinePath = CtTimelineStorage::get_timeline_file_path(tmpDoc, CtDocType::SQLite);
    ASSERT_NE(std::string::npos, read_whole_file(timelinePath).find("ocelot-inside"));

    CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
    pWin2->get_ct_config()->timelineEnabled = _timelineEnabled;
    pWin2->get_ct_config()->timelineMaxUseDays = 0;
    ASSERT_TRUE(pWin2->file_open(tmpDoc, ""/*node*/, ""/*anchor*/));
    std::string timelineBytes = read_whole_file(timelinePath);
    EXPECT_EQ(std::string::npos, timelineBytes.find("ocelot-root"));
    EXPECT_EQ(std::string::npos, timelineBytes.find("ocelot-inside"));
    EXPECT_NE(std::string::npos, timelineBytes.find("heron-outside")) << "an entry on another node was lost";

    // an entry with no path cannot be told from one on a deleted node until the area opens
    ASSERT_TRUE(pWin2->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw();
    timelineBytes = read_whole_file(timelinePath);
    EXPECT_EQ(std::string::npos, timelineBytes.find("ocelot"));
    EXPECT_NE(std::string::npos, timelineBytes.find("heron-outside"));
    {
        auto pStorage = CtTimelineStorage::open(tmpDoc, CtDocType::SQLite);
        ASSERT_TRUE(pStorage);
        EXPECT_EQ((std::vector<std::string>{std::to_string(outsideId) + ":INS",
                                            std::to_string(rootId) + ":" + CtTimelinePanel::PROTECTED_ACTION_TYPE}),
                  timeline_summary(pStorage->readEntries()));
    }

    pWin2->force_exit() = true;
    remove_window(*pWin2);
}

TEST(ProtectedAreaTimeline, EntriesInAnOldFileAreHidden)
{
    TimelineFileCleanedApp app{true/*timelineEnabled*/};
    app.run(0, nullptr);
}

TEST(ProtectedAreaTimeline, EntriesInAnOldFileAreHiddenWithTheTimelineOff)
{
    TimelineFileCleanedApp app{false/*timelineEnabled*/};
    app.run(0, nullptr);
}

// ── the icon in the tree tells whether the area is locked ───────────────────

class LockIconApp : public CtApp
{
public:
    LockIconApp() : CtApp{"_test_lock_icon", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }
private:
    void on_activate() override;
};

void LockIconApp::on_activate()
{
    _on_startup();
    auto quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
    fs::path tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_LOCKICON") / "lockicon.ctbx";
    pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

    CtTreeStore& ctTreeStore = pWin->get_tree_store();
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_name("b");
    ASSERT_TRUE(rootIter);
    const gint64 rootId = rootIter.get_node_id();
    // the pixels of the icon next to the node name
    auto f_icon = [&]()->std::string{
        const Gtk::TreeModel::iterator iter = ctTreeStore.get_node_from_node_id(rootId);
        const Glib::RefPtr<Gdk::Pixbuf> rPixbuf = iter->get_value(ctTreeStore.get_columns().rColPixbufAux);
        if (not rPixbuf) return "";
        return std::string{reinterpret_cast<const char*>(rPixbuf->get_pixels()), rPixbuf->get_byte_length()};
    };
    CtProtectedAreas& areas = pWin->get_protected_areas();
    Glib::ustring error;
    ASSERT_TRUE(areas.protect(rootIter, "swordfish", error)) << error.raw();
    const std::string iconUnlocked = f_icon();
    EXPECT_FALSE(iconUnlocked.empty());

    ASSERT_TRUE(areas.lock(rootId, error)) << error.raw();
    const std::string iconLocked = f_icon();
    EXPECT_FALSE(iconLocked.empty());
    EXPECT_TRUE(iconUnlocked != iconLocked) << "the icon did not change when the area locked";

    ASSERT_TRUE(areas.unlock(rootId, "swordfish", error)) << error.raw();
    EXPECT_TRUE(iconUnlocked == f_icon()) << "the icon did not change back when the area unlocked";

    pWin->force_exit() = true;
    remove_window(*pWin);
}

TEST(ProtectedAreaLock, IconFollowsLockAndUnlock)
{
    LockIconApp app;
    app.run(0, nullptr);
}

// ── what a lock and a save do to the document ──────────────────────────────

// Opens a copy of the test document, saved with the area "b" in it, and runs the steps
class ProtectedAreaSaves : public ::testing::Test
{
protected:
    class App : public CtApp
    {
    public:
        App(ProtectedAreaSaves& rTest, std::function<void()> steps)
         : CtApp{"_test_area_saves", Gio::APPLICATION_NON_UNIQUE}
         , _rTest{rTest}
         , _steps{std::move(steps)}
        { _no_gui = true; }
    private:
        void on_activate() override
        {
            _on_startup();
            auto quitGuard = scope_guard([this](void*) { quit(); });
            _rTest.f_newWindow = [this]() { return _create_window(true/*start_hidden*/); };
            _rTest.f_newWindowWithDialogs = [this]() { return _create_window(false/*no_gui*/); };
            _rTest.pWin = _create_window(true/*start_hidden*/);
            _rTest.prepare();
            if (not ::testing::Test::HasFatalFailure()) _steps();
            _rTest.pWin->force_exit() = true;
            remove_window(*_rTest.pWin);
        }
        ProtectedAreaSaves& _rTest;
        std::function<void()> _steps;
    };

    void run(std::function<void()> steps)
    {
        App app{*this, std::move(steps)};
        app.run(0, nullptr);
    }

    void prepare()
    {
        pWin->show_all();
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
        tmpDoc = pWin->get_ct_tmp()->getHiddenDirPath("UT_AREA_SAVES") / "saves.ctb";
        pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, ""/*password*/);

        // one object of each kind that is changed inside the page, next to the image of "b"
        const std::vector<std::vector<Glib::ustring>> matrix{{"head", "two"}, {"caf\xC3\xA9", "four"}};
        CtTableMatrix lightMatrix;
        std::vector<std::vector<CtCellContent>> richCells;
        for (const auto& row : matrix) {
            lightMatrix.emplace_back();
            richCells.emplace_back();
            for (const Glib::ustring& text : row) {
                lightMatrix.back().push_back(new Glib::ustring{text});
                CtCellContent cell;
                cell.textSpans.push_back(CtTextSpan{text.raw()});
                richCells.back().push_back(cell);
            }
        }
        CtTreeIter childIter = node("c");
        auto rBuffer = childIter.get_node_text_buffer();
        std::list<CtAnchoredWidget*> widgets{
            new CtTableRich{pWin, richCells, 200, 0, "", CtTableColWidths{}},
            new CtTableLight{pWin, lightMatrix, 200, 1, "", CtTableColWidths{}},
            new CtCodebox{pWin, "int a;", "cpp", 300, 100, 2, "", true, true, false}};
        for (CtAnchoredWidget* pWidget : widgets) pWidget->insertInTextBuffer(rBuffer);
        pWin->get_tree_store().addAnchoredWidgets(childIter, widgets, nullptr/*not on the screen*/);
        pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/, &childIter);

        rootId = node("b").get_node_id();
        CtDrawingCanvas canvas;
        canvas.x = 5.3; canvas.width = 70.0; canvas.height = 80.1;
        CtDrawingStroke stroke;
        stroke.points = {{1.1, 2.0}, {3.0, 4.7}};
        canvas.strokes.push_back(std::move(stroke));
        pWin->get_command_bridge()->getDocumentModel()->getNodeById(rootId)->getDrawingCanvasesMut().push_back(std::move(canvas));

        pWin->get_tree_view().set_cursor_safe(node("b"));
        ASSERT_TRUE(pWin->get_protected_areas().protect(node("b"), "swordfish", error)) << error.raw();
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        pump();
        ASSERT_FALSE(needs_save());
    }

    CtTreeIter node(const Glib::ustring& name) { return pWin->get_tree_store().get_node_from_node_name(name); }
    void pump() { while (gtk_events_pending()) gtk_main_iteration_do(false); }
    bool needs_save() { return pWin->get_file_save_needed() or str::startswith(pWin->get_title(), "*"); }
    void type(const Glib::ustring& name, const Glib::ustring& text)
    {
        pWin->get_tree_view().set_cursor_safe(node(name));
        pWin->curr_buffer()->insert_at_cursor(text);
        pWin->get_command_bridge()->endTextEditSession();
    }
    // all the rows of all the tables; the bytes of the file change also when a save only tests the connection
    std::string rows_in_file()
    {
        sqlite3* pDb{nullptr};
        if (SQLITE_OK != sqlite3_open_v2(tmpDoc.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr)) return "";
        auto f_rows = [pDb](const std::string& sql) {
            std::vector<std::string> rows;
            sqlite3_stmt* pStmt{nullptr};
            if (SQLITE_OK != sqlite3_prepare_v2(pDb, sql.c_str(), -1, &pStmt, nullptr)) return rows;
            while (SQLITE_ROW == sqlite3_step(pStmt)) {
                std::string row;
                for (int col = 0; col < sqlite3_column_count(pStmt); ++col) {
                    const void* pBlob = sqlite3_column_blob(pStmt, col);
                    if (pBlob) row.append(static_cast<const char*>(pBlob), sqlite3_column_bytes(pStmt, col));
                    if (col + 1 < sqlite3_column_count(pStmt)) row += '|';
                }
                rows.push_back(row);
            }
            sqlite3_finalize(pStmt);
            return rows;
        };
        std::string all;
        for (const std::string& table : f_rows("SELECT name FROM sqlite_master WHERE type='table' ORDER BY name")) {
            all += "\n== " + table;
            for (const std::string& row : f_rows("SELECT * FROM " + table)) all += "\n" + row;
        }
        sqlite3_close(pDb);
        return all;
    }
    int num_areas_in_file()
    {
        sqlite3* pDb{nullptr};
        int count{-1};
        sqlite3_stmt* pStmt{nullptr};
        if (SQLITE_OK == sqlite3_open_v2(tmpDoc.c_str(), &pDb, SQLITE_OPEN_READONLY, nullptr) and
            SQLITE_OK == sqlite3_prepare_v2(pDb, "SELECT COUNT(*) FROM protected_area", -1, &pStmt, nullptr) and
            SQLITE_ROW == sqlite3_step(pStmt)) count = sqlite3_column_int(pStmt, 0);
        sqlite3_finalize(pStmt);
        sqlite3_close(pDb);
        return count;
    }

    CtMainWin* pWin{nullptr};
    std::function<CtMainWin*()> f_newWindow, f_newWindowWithDialogs;
    fs::path tmpDoc;
    gint64 rootId{0};
    Glib::ustring error;
};

// Reading an area changes nothing in the document
TEST_F(ProtectedAreaSaves, LockWithoutChangesNeedsNoSave)
{
    run([this]() {
        CtProtectedAreas& areas = pWin->get_protected_areas();
        for (const char* const name : {"b", "c", "html", "d"}) { // the page that is shown when it is locked
            SCOPED_TRACE(name);
            pWin->get_tree_view().set_cursor_safe(node(name));
            pump();
            ASSERT_TRUE(areas.lock(rootId, error)) << error.raw();
            pump();
            EXPECT_FALSE(needs_save());
            EXPECT_TRUE(pWin->get_tree_store().get_node_from_node_id(rootId).get_node_text_buffer()->get_text().empty());
            ASSERT_TRUE(areas.unlock(rootId, "swordfish", error)) << error.raw();
            pump();
            EXPECT_FALSE(needs_save());
        }
    });
}

// With the page of the area on the screen, as when its password is changed while it is locked
TEST_F(ProtectedAreaSaves, UnlockShowsThePageOnTheScreen)
{
    run([this]() {
        CtProtectedAreas& areas = pWin->get_protected_areas();
        const Glib::ustring text = pWin->curr_buffer()->get_text();
        ASSERT_FALSE(text.empty());
        for (int i = 0; i < 2; ++i) {
            ASSERT_TRUE(areas.lock(rootId, error)) << error.raw();
            pump();
            EXPECT_TRUE(pWin->get_text_view().get_buffer()->get_text().empty());
            ASSERT_TRUE(areas.unlock(rootId, "swordfish", error)) << error.raw();
            pump();
            EXPECT_EQ(text, pWin->get_text_view().get_buffer()->get_text());
            pWin->get_tree_view().set_cursor_safe(node("d"));
            pump();
            pWin->get_tree_view().set_cursor_safe(node("b"));
            pump();
        }
    });
}

// each change inside an area is still there after a lock, a save and opening the document again
TEST_F(ProtectedAreaSaves, ChangesAreSavedAfterTheLock)
{
    run([this]() {
        CtProtectedAreas& areas = pWin->get_protected_areas();
        type("html", "typed inside");
        const gint64 childId = node("html").get_node_id();
        ASSERT_TRUE(areas.lock(rootId, error)) << error.raw();
        EXPECT_TRUE(needs_save());
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        EXPECT_FALSE(needs_save());

        // a change that nothing else marks as one is noticed too
        ASSERT_TRUE(areas.unlock(rootId, "swordfish", error)) << error.raw();
        ASSERT_TRUE(pWin->get_tree_store().bookmarks_add(childId));
        pWin->get_tree_view().set_cursor_safe(node("d"));
        ASSERT_TRUE(areas.lock(rootId, error)) << error.raw();
        EXPECT_TRUE(needs_save());
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));

        CtMainWin* pWin2 = f_newWindow();
        pWin2->show_all();
        ASSERT_TRUE(pWin2->file_open(tmpDoc, ""/*node*/, ""/*anchor*/));
        ASSERT_TRUE(pWin2->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw();
        CtTreeStore& ctTreeStore = pWin2->get_tree_store();
        EXPECT_NE(std::string::npos, ctTreeStore.get_node_from_node_id(childId).get_node_text_buffer()->get_text().raw().find("typed inside"));
        EXPECT_TRUE(ctTreeStore.is_node_bookmarked(childId));
        EXPECT_EQ(3u, ctTreeStore.get_node_from_node_name("c").get_anchored_widgets_fast().size());
        pWin2->force_exit() = true;
        pWin2->get_application()->remove_window(*pWin2);
    });
}

// The save stops with an error, and no file changes
TEST_F(ProtectedAreaSaves, AreaThatCannotBeEncryptedStopsTheSave)
{
    run([this]() {
        const fs::path otherDoc = tmpDoc.parent_path() / "other.ctb";
        std::ofstream{otherDoc.string(), std::ios::binary} << "another document";

        // the page of a node of the area that cannot be read
        Gtk::TreeModel::iterator childIter = node("html");
        const auto& columns = pWin->get_tree_store().get_columns();
        const Glib::RefPtr<Gtk::TextBuffer> rBuffer = childIter->get_value(columns.rColTextBuffer);
        type("d", "typed outside");
        childIter->set_value(columns.rColTextBuffer, Glib::RefPtr<Gtk::TextBuffer>{});

        for (const bool backupCopy : {true, false}) {
            SCOPED_TRACE(backupCopy);
            pWin->get_ct_config()->backupCopy = backupCopy;
            const std::string before = rows_in_file();
            ASSERT_NE(std::string::npos, before.find("== protected_area\n"));
            EXPECT_FALSE(pWin->file_save(false/*need_vacuum*/));
            EXPECT_TRUE(needs_save());
            EXPECT_TRUE(before == rows_in_file()) << "the file was changed by a save that stopped";
            pWin->file_autosave_due();
            EXPECT_TRUE(needs_save());
            EXPECT_TRUE(before == rows_in_file()) << "the file was changed by an autosave that stopped";
        }
        for (const CtExporting exporting : {CtExporting::NONESAVEAS, CtExporting::ALL_TREE}) {
            error.clear();
            std::unique_ptr<CtStorageControl> pCopy{CtStorageControl::save_as(pWin, otherDoc, CtDocType::SQLite, "", error, exporting)};
            EXPECT_FALSE(pCopy);
            EXPECT_FALSE(error.empty());
            EXPECT_EQ("another document", read_whole_file(otherDoc));
            const fs::path newDoc = tmpDoc.parent_path() / "new.ctb";
            pCopy.reset(CtStorageControl::save_as(pWin, newDoc, CtDocType::SQLite, "", error, exporting));
            EXPECT_FALSE(pCopy);
            EXPECT_FALSE(fs::exists(newDoc));
        }

        // everything is written once the page can be read again
        childIter->set_value(columns.rColTextBuffer, rBuffer);
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        EXPECT_FALSE(needs_save());
        EXPECT_NE(std::string::npos, rows_in_file().find("typed outside"));
    });
}

// "Save As" and an export write over a file or a folder: it comes back when the new document cannot be written
TEST_F(ProtectedAreaSaves, SaveAsThatFailsKeepsTheOldDocument)
{
    run([this]() {
        const fs::path dir = pWin->get_ct_tmp()->getHiddenDirPath("UT_REPLACED");
        struct Format { CtDocType type; const char* name; const char* password; };
        const std::vector<Format> formats{
            {CtDocType::SQLite, "sqlite.ctb", ""}, {CtDocType::SQLite, "sqlite.ctx", "pass"},
            {CtDocType::XML, "xml.ctd", ""}, {CtDocType::XML, "xml.ctz", "pass"},
            {CtDocType::MultiFile, "folder_CTD", ""}};
        // a save over a file and over a folder with files, that has to fail or to pass
        auto f_save_over = [&](const Format& format, const CtExporting exporting, const bool isFailure) {
            for (const bool overFolder : {false, true}) {
                SCOPED_TRACE(std::string{format.name} + (overFolder ? " over a folder" : " over a file"));
                const fs::path path = dir / format.name;
                const fs::path oldFile = overFolder ? path / "sub" / "old" : path;
                if (overFolder) { ASSERT_EQ(0, g_mkdir_with_parents((path / "sub").c_str(), 0755)); }
                std::ofstream{oldFile.string(), std::ios::binary} << "old document";
                error.clear();
                std::unique_ptr<CtStorageControl> pCopy{CtStorageControl::save_as(pWin, path, format.type, format.password, error, exporting)};
                EXPECT_EQ(isFailure, not pCopy) << error.raw();
                EXPECT_EQ(isFailure, not error.empty()) << error.raw();
                pCopy.reset();
                if (isFailure) { EXPECT_EQ("old document", read_whole_file(oldFile)); }
                else {
                    EXPECT_EQ(CtDocType::MultiFile == format.type, fs::is_directory(path));
                    EXPECT_FALSE(fs::exists(path / "sub"));
                    if (fs::is_regular_file(path)) { EXPECT_NE("old document", read_whole_file(path)); }
                }
                for (const fs::path& entry : fs::get_dir_entries(dir)) { // the old one is not left next to it
                    EXPECT_TRUE(entry == path or str::endswith(entry.string(), ".timeline")) << entry.string();
                }
                (void)fs::remove_all(path);
            }
        };
        #if !defined(_WIN32)
        // the files cannot grow over a size, as if the disk was full; the ones in a folder are small
        {
            auto* const oldHandler = signal(SIGXFSZ, SIG_IGN);
            struct rlimit oldLimit;
            ASSERT_EQ(0, getrlimit(RLIMIT_FSIZE, &oldLimit));
            struct rlimit limit{oldLimit};
            for (const Format& format : formats) {
                limit.rlim_cur = CtDocType::MultiFile == format.type ? 300 : 6000;
                for (const CtExporting exporting : {CtExporting::NONESAVEAS, CtExporting::ALL_TREE}) {
                    std::cout << std::flush;
                    ASSERT_EQ(0, setrlimit(RLIMIT_FSIZE, &limit));
                    f_save_over(format, exporting, true/*isFailure*/);
                    ASSERT_EQ(0, setrlimit(RLIMIT_FSIZE, &oldLimit));
                }
            }
            signal(SIGXFSZ, oldHandler);
        }
        #endif
        for (const Format& format : formats) f_save_over(format, CtExporting::NONESAVEAS, false/*isFailure*/);

        // the formats that cannot store a locked area
        ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
        for (const Format& format : formats) f_save_over(format, CtExporting::ALL_TREE, CtDocType::SQLite != format.type);
    });
}

// It would be in no file: only the encrypted text of a locked area is written
TEST_F(ProtectedAreaSaves, NothingGoesInALockedArea)
{
    run([this]() {
        const gint64 movedId = node("d").get_node_id();
        pWin->get_tree_view().set_cursor_safe(node("d"));
        ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
        auto f_with_id = [this](const gint64 nodeId) { return pWin->get_tree_store().get_node_from_node_id(nodeId); };
        auto f_move = [&]() { pWin->get_ct_actions()->node_move_after(f_with_id(movedId), f_with_id(rootId)); };
        auto f_add = [&]() { (void)pWin->get_ct_actions()->node_child_exist_or_create(f_with_id(rootId), "new"); };
        f_move();
        f_add();
        pWin->get_ct_actions()->move_to_parent("b");
        EXPECT_FALSE(f_with_id(rootId).first_child());
        EXPECT_EQ(0, pWin->get_ct_actions()->node_duplicate_cli(rootId, nullptr)) << "the copy would be empty";
        ASSERT_TRUE(f_with_id(movedId));

        // with somebody that answers the question, or cancels it
        ASSERT_TRUE(pWin->file_save(true/*need_vacuum*/));
        const fs::path otherDoc = tmpDoc.parent_path() / "other.ctbx"; // the document of a window opens in no other one
        ASSERT_TRUE(fs::copy_file(tmpDoc, otherDoc));
        pWin->force_exit() = true;
        pWin->hide();
        pWin = f_newWindowWithDialogs();
        pWin->show_all();
        int numQuestions{0};
        std::string password;
        auto f_answer = [&]() {
            for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                auto pDialog = dynamic_cast<Gtk::Dialog*>(pWindow);
                if (not pDialog or not pDialog->get_visible()) continue;
                if (dynamic_cast<Gtk::MessageDialog*>(pDialog)) { // the copy is not encrypted
                    pDialog->response(Gtk::RESPONSE_YES);
                    continue;
                }
                Gtk::Entry* pEntry{nullptr};
                std::function<void(Gtk::Widget*)> f_find_entry = [&](Gtk::Widget* pWidget) {
                    if (auto pFound = dynamic_cast<Gtk::Entry*>(pWidget)) pEntry = pFound;
                    else if (auto pContainer = dynamic_cast<Gtk::Container*>(pWidget)) for (Gtk::Widget* pChild : pContainer->get_children()) f_find_entry(pChild);
                };
                f_find_entry(pDialog);
                if (not pEntry) { // the import asks where to
                    ASSERT_EQ("Who is the Parent?", pDialog->get_title().raw());
                    for (Gtk::Widget* pWidget : pDialog->get_content_area()->get_children()) {
                        auto pRadio = dynamic_cast<Gtk::RadioButton*>(pWidget);
                        if (pRadio and "The Selected Node" == pRadio->get_label().raw()) pRadio->set_active(true);
                    }
                    pDialog->response(Gtk::RESPONSE_ACCEPT);
                    continue;
                }
                ++numQuestions;
                pEntry->set_text(password);
                pDialog->response(password.empty() ? Gtk::RESPONSE_REJECT : Gtk::RESPONSE_OK);
            }
        };
        sigc::connection answers = Glib::signal_timeout().connect([&f_answer]() { f_answer(); return true; }, 50);
        ASSERT_TRUE(pWin->file_open(otherDoc, "e", ""));
        pump();
        ASSERT_TRUE(pWin->get_protected_areas().is_locked(rootId));
        numQuestions = 0;
        f_move();
        EXPECT_EQ(1, numQuestions);
        f_add();
        EXPECT_EQ(2, numQuestions);
        EXPECT_FALSE(f_with_id(rootId).first_child());
        password = "swordfish";
        f_move();
        EXPECT_EQ(3, numQuestions);
        EXPECT_EQ(rootId, f_with_id(movedId).parent().get_node_id());
        EXPECT_TRUE(node("c")) << "the ones that were in the area";
        ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
        f_add();
        EXPECT_EQ(4, numQuestions);
        // an import below the selected page, that was locked meanwhile
        pWin->get_tree_view().set_cursor_safe(node("b"));
        for (const char* const typed : {"", "swordfish"}) {
            ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
            pump();
            password = typed;
            CtImportedNode imported{"imported.txt", "imported"};
            imported.xml_content->create_root_node("root");
            pWin->get_ct_actions()->_create_imported_nodes(&imported);
            EXPECT_EQ(not password.empty(), static_cast<bool>(node("imported")));
        }
        EXPECT_EQ(6, numQuestions);
        // a copy of the area
        for (const char* const typed : {"", "swordfish"}) {
            ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
            password = typed;
            pWin->get_tree_view().set_cursor_safe(node("e"));
            CtTreeIter source = f_with_id(rootId);
            pWin->get_ct_actions()->node_subnodes_paste2(source, pWin);
            pump();
            if (password.empty()) { EXPECT_EQ("e", pWin->curr_tree_iter().get_node_name().raw()); }
        }
        EXPECT_EQ(8, numQuestions);
        const CtTreeIter copyIter = pWin->curr_tree_iter();
        EXPECT_NE(rootId, copyIter.get_node_id());
        EXPECT_EQ(f_with_id(rootId).get_node_text_buffer()->get_text(), copyIter.get_node_text_buffer()->get_text());
        EXPECT_FALSE(copyIter.get_node_text_buffer()->get_text().empty());
        EXPECT_EQ(f_with_id(rootId)->children().size(), copyIter->children().size());
        pWin->get_command_bridge()->pushNodeCommand(pWin->get_ct_actions()->node_delete_build_command(copyIter));
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
        ASSERT_TRUE(pWin->file_open(otherDoc, "e", "", "", true/*is_reload*/));
        ASSERT_TRUE(pWin->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw();
        for (const char* const name : {"c", "html", "d", "new", "imported"}) {
            EXPECT_TRUE(node(name)) << name;
            EXPECT_EQ(rootId, pWin->get_protected_areas().enclosing_area_id(node(name))) << name;
        }
        answers.disconnect();
    });
}

// Another program writes the file of the open document
TEST_F(ProtectedAreaSaves, FileChangedOutside)
{
    run([this]() {
        const fs::path doc = tmpDoc.parent_path() / "outside.ctbx";
        ASSERT_TRUE(fs::copy_file(tmpDoc, doc));
        pWin->force_exit() = true;
        pWin->hide();
        pWin = f_newWindowWithDialogs();
        pWin->show_all();
        auto f_change_outside = [&doc](const std::string& name, const int seconds) {
            sqlite3* pDb{nullptr};
            ASSERT_EQ(SQLITE_OK, sqlite3_open(doc.c_str(), &pDb));
            EXPECT_EQ(SQLITE_OK, sqlite3_exec(pDb, ("UPDATE node SET name='" + name + "' WHERE node_id=(SELECT MAX(node_id) FROM node WHERE name<>'e')").c_str(), nullptr, nullptr, nullptr));
            sqlite3_close(pDb);
            struct utimbuf times;
            times.actime = times.modtime = std::time(nullptr) + seconds;
            ASSERT_EQ(0, g_utime(doc.c_str(), &times));
        };
        // the number of questions, all of them answered in this way
        auto f_check = [this](const int response) {
            int numQuestions{0};
            sigc::connection answers = Glib::signal_timeout().connect([&]() {
                for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                    auto pDialog = dynamic_cast<Gtk::Dialog*>(pWindow);
                    if (not pDialog or not pDialog->get_visible()) continue;
                    ++numQuestions;
                    pDialog->response(response);
                }
                return true;
            }, 50);
            pWin->mod_time_check();
            pump();
            answers.disconnect();
            return numQuestions;
        };
        ASSERT_TRUE(pWin->file_open(doc, "e", ""));
        pump();
        EXPECT_EQ(0, f_check(Gtk::RESPONSE_CANCEL));
        // without changes here
        f_change_outside("theirs_1", 10);
        EXPECT_EQ(0, f_check(Gtk::RESPONSE_CANCEL));
        EXPECT_TRUE(node("theirs_1"));
        // with changes here: the question comes once for each change of the file
        type("e", "mine");
        f_change_outside("theirs_2", 20);
        EXPECT_EQ(1, f_check(Gtk::RESPONSE_CANCEL));
        EXPECT_EQ(0, f_check(Gtk::RESPONSE_CANCEL));
        EXPECT_FALSE(node("theirs_2"));
        EXPECT_NE(std::string::npos, node("e").get_node_text_buffer()->get_text().raw().find("mine"));
        EXPECT_TRUE(needs_save());
        // the file is loaded
        f_change_outside("theirs_3", 30);
        EXPECT_EQ(1, f_check(Gtk::RESPONSE_NO));
        EXPECT_TRUE(node("theirs_3"));
        EXPECT_EQ(std::string::npos, node("e").get_node_text_buffer()->get_text().raw().find("mine"));
        EXPECT_FALSE(needs_save());
        // the changes are saved
        type("e", "mine");
        f_change_outside("theirs_4", 40);
        EXPECT_EQ(1, f_check(Gtk::RESPONSE_YES));
        EXPECT_FALSE(needs_save());
        EXPECT_EQ(0, f_check(Gtk::RESPONSE_CANCEL));
        tmpDoc = doc;
        EXPECT_NE(std::string::npos, rows_in_file().find("mine"));
    });
}

// A folder document is saved again while the backups of the save before are still made
TEST_F(ProtectedAreaSaves, FolderDocumentSavedManyTimes)
{
    run([this]() {
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, ""/*node*/, ""/*anchor*/));
        const fs::path dir = tmpDoc.parent_path() / "folder";
        pWin->file_save_as(dir.string(), CtDocType::MultiFile, ""/*password*/);
        ASSERT_TRUE(fs::is_directory(dir));
        // the names and sizes of the attached files in the folder of the document
        auto f_attached = [&dir]() {
            std::set<std::string> found;
            std::function<void(const fs::path&)> f_walk = [&](const fs::path& parent) {
                for (const fs::path& entry : fs::get_dir_entries(parent)) {
                    const std::string name = entry.filename().string();
                    if (str::startswith(name, ".")) continue;
                    if (fs::is_directory(entry)) f_walk(entry);
                    else if (entry.extension() != ".xml" and entry.extension() != ".lst") found.insert(name + " " + std::to_string(fs::file_size(entry)));
                }
            };
            f_walk(dir);
            return found;
        };
        const std::set<std::string> attached = f_attached();
        EXPECT_FALSE(attached.empty());
        for (int i = 0; i < 40; ++i) {
            pWin->get_tree_store().get_store()->foreach_iter([this](const Gtk::TreeModel::iterator& iter) {
                CtTreeIter treeIter = pWin->get_tree_store().to_ct_tree_iter(iter);
                pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/, &treeIter);
                return false;
            });
            ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/)) << i;
        }
        EXPECT_EQ(attached, f_attached());
    });
}

// What was in a locked area cannot come back with undo or redo
class ProtectedAreaHistory : public ProtectedAreaSaves
{
protected:
    void delete_node(const Glib::ustring& name) { pWin->get_command_bridge()->pushNodeCommand(pWin->get_ct_actions()->node_delete_build_command(node(name))); }
    // from a page that can be changed
    void undo_all() { pWin->get_tree_view().set_cursor_safe(node("e")); for (int i = 0; i < 20; ++i) { pump(); pWin->get_ct_actions()->requested_step_back(); } pump(); }
    void redo_all() { pWin->get_tree_view().set_cursor_safe(node("e")); for (int i = 0; i < 20; ++i) { pump(); pWin->get_ct_actions()->requested_step_ahead(); } pump(); }
    CtTreeIter root() { return pWin->get_tree_store().get_node_from_node_id(rootId); }
};

TEST_F(ProtectedAreaHistory, NodesThatLeftTheArea)
{
    run([this]() {
        auto* pBridge = pWin->get_command_bridge();
        type("e", "outside");
        type("c", "secret");
        const gint64 outId = pWin->get_tree_store().to_ct_tree_iter(pWin->get_ct_actions()->node_child_exist_or_create(root(), "out")).get_node_id();
        (void)pWin->get_ct_actions()->node_child_exist_or_create(node("c"), "below");
        type("below", "secret");
        delete_node("below"); // its parent is deleted too
        delete_node("c");
        pBridge->pushNodeCommand(std::make_unique<MoveNodeCommand>(pBridge->getDocumentModel().get(), outId, rootId, 2, 0, 0));
        type("out", "after the move");
        // without the lock all of it comes back
        undo_all();
        EXPECT_TRUE(node("c"));
        redo_all();
        ASSERT_FALSE(node("c"));
        ASSERT_TRUE(node("out"));
        EXPECT_FALSE(node("out").parent());

        pWin->get_protected_areas().lock_all();
        ASSERT_TRUE(pWin->get_protected_areas().is_locked(rootId));
        undo_all();
        EXPECT_FALSE(root().first_child());
        EXPECT_FALSE(node("c"));
        EXPECT_FALSE(node("below"));
        ASSERT_TRUE(node("out"));
        EXPECT_FALSE(node("out").parent());
        // what was done outside can still be undone
        EXPECT_EQ(std::string::npos, node("out").get_node_text_buffer()->get_text().raw().find("after the move"));
        EXPECT_EQ(std::string::npos, node("e").get_node_text_buffer()->get_text().raw().find("outside"));
        redo_all();
        EXPECT_FALSE(root().first_child());
        EXPECT_NE(std::string::npos, node("e").get_node_text_buffer()->get_text().raw().find("outside"));
    });
}

TEST_F(ProtectedAreaHistory, NodeThatWasNotAddedInTheEnd)
{
    run([this]() {
        (void)pWin->get_ct_actions()->node_child_exist_or_create(root(), "new");
        undo_all();
        ASSERT_FALSE(node("new"));
        pWin->get_protected_areas().lock_all();
        redo_all();
        EXPECT_FALSE(root().first_child());
    });
}

TEST_F(ProtectedAreaHistory, DeletedAreaLocks)
{
    run([this]() {
        CtProtectedAreas& areas = pWin->get_protected_areas();
        type("e", "outside");
        type("c", "secret");
        delete_node("b");
        ASSERT_FALSE(root());
        EXPECT_TRUE(areas.is_unlocked(rootId));
        areas.lock_all();
        EXPECT_FALSE(areas.is_unlocked(rootId));
        undo_all();
        ASSERT_TRUE(root());
        EXPECT_TRUE(areas.is_locked(rootId)) << "it comes back as it was locked";
        EXPECT_TRUE(root().get_node_text_buffer()->get_text().empty());
        EXPECT_FALSE(node("c"));
        EXPECT_EQ(std::string::npos, node("e").get_node_text_buffer()->get_text().raw().find("outside"));
        redo_all();
        EXPECT_FALSE(root());
        pWin->update_window_save_needed(CtSaveNeededUpdType::book);
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        EXPECT_EQ(0, num_areas_in_file());
    });
}

TEST_F(ProtectedAreaSaves, DeletedAreaDoesNotStopTheSave)
{
    run([this]() {
        ASSERT_EQ(1, num_areas_in_file());
        auto* pBridge = pWin->get_command_bridge();
        pBridge->pushNodeCommand(pWin->get_ct_actions()->node_delete_build_command(node("b")));
        ASSERT_FALSE(node("b"));
        pWin->update_window_save_needed(CtSaveNeededUpdType::book);
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        EXPECT_EQ(0, num_areas_in_file());

        pWin->get_ct_actions()->requested_step_back();
        ASSERT_TRUE(node("b"));
        pWin->update_window_save_needed(CtSaveNeededUpdType::book);
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        EXPECT_EQ(1, num_areas_in_file());
        ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
        ASSERT_TRUE(pWin->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw();
        EXPECT_TRUE(node("html"));
    });
}

// ── nodes that go in or out of an area, and what is then in the file ───────

class ProtectedAreaMoves : public ProtectedAreaSaves
{
protected:
    void run_moves(std::function<void()> steps)
    {
        run([this, steps]() {
            // an error that is shown would wait for ever
            sigc::connection dialogs = Glib::signal_timeout().connect([]() {
                for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                    auto pDialog = dynamic_cast<Gtk::MessageDialog*>(pWindow);
                    if (not pDialog or not pDialog->get_visible()) continue;
                    auto pLabel = dynamic_cast<Gtk::Label*>(pDialog->get_message_area()->get_children().front());
                    ADD_FAILURE() << "dialog: " << (pLabel ? pLabel->get_text().raw() : "");
                    pDialog->response(Gtk::RESPONSE_CLOSE);
                }
                return true;
            }, 50);
            auto dialogsGuard = scope_guard([&dialogs](void*) { dialogs.disconnect(); });
            // a second area with a page below another one, saved without protection
            topId = add(0, "top", "toptext");
            rootId2 = add(topId, "area", "areatext");
            insideId = add(rootId2, "inside", "puma");
            belowId = add(insideId, "below", "puma below");
            outsideId = add(0, "outside", "outsidetext");
            set_up_more();
            ASSERT_TRUE(save());
            if (not ::testing::Test::HasFatalFailure()) steps();
        });
    }
    virtual void set_up_more() {}
    CtTreeIter with_id(const gint64 nodeId) { return pWin->get_tree_store().get_node_from_node_id(nodeId); }
    CtActions* actions() { return pWin->get_ct_actions(); }
    gint64 add(const gint64 parentId, const char* name, const char* text)
    {
        const Gtk::TreeModel::iterator parentIter = 0 != parentId ? Gtk::TreeModel::iterator{with_id(parentId)} : Gtk::TreeModel::iterator{};
        const gint64 nodeId = pWin->get_tree_store().to_ct_tree_iter(actions()->node_child_exist_or_create(parentIter, name)).get_node_id();
        type(name, text);
        return nodeId;
    }
    void protect() { ASSERT_TRUE(pWin->get_protected_areas().protect(with_id(rootId2), "swordfish", error)) << error.raw(); }
    void lock() { ASSERT_TRUE(pWin->get_protected_areas().lock(rootId2, error)) << error.raw(); }
    void unlock() { ASSERT_TRUE(pWin->get_protected_areas().unlock(rootId2, "swordfish", error)) << error.raw(); }
    bool save()
    {
        pWin->update_window_save_needed(CtSaveNeededUpdType::book);
        return pWin->file_save(false/*need_vacuum*/);
    }
    void reopen() { ASSERT_TRUE(pWin->file_open(tmpDoc, "", "", "", true/*is_reload*/)) << "the document does not open"; }
    std::string text(const gint64 nodeId)
    {
        const CtTreeIter treeIter = with_id(nodeId);
        return treeIter ? treeIter.get_node_text_buffer()->get_text().raw() : "no node";
    }
    gint64 parent_of(const gint64 nodeId)
    {
        const CtTreeIter parentIter = with_id(nodeId).parent();
        return parentIter ? parentIter.get_node_id() : 0;
    }
    void move(const gint64 nodeId, const gint64 newParentId)
    {
        auto pModel = pWin->get_command_bridge()->getDocumentModel();
        const gint64 oldParentId = parent_of(nodeId);
        const auto& oldSiblings = pModel->getNodeById(oldParentId)->getChildren();
        const auto it = std::find_if(oldSiblings.begin(), oldSiblings.end(), [nodeId](const auto& pNode) { return pNode->getNodeId() == nodeId; });
        ASSERT_TRUE(oldSiblings.end() != it);
        const int oldPos = static_cast<int>(std::distance(oldSiblings.begin(), it));
        pWin->get_command_bridge()->pushNodeCommand(std::make_unique<MoveNodeCommand>(pModel.get(), nodeId, oldParentId, oldPos, newParentId, 0));
        ASSERT_EQ(newParentId, parent_of(nodeId));
    }
    void delete_node(const gint64 nodeId)
    {
        pWin->get_command_bridge()->pushNodeCommand(actions()->node_delete_build_command(with_id(nodeId)));
        ASSERT_FALSE(with_id(nodeId));
    }
    std::string sql(const std::string& query)
    {
        sqlite3* pDb{nullptr};
        EXPECT_EQ(SQLITE_OK, sqlite3_open_v2(tmpDoc.c_str(), &pDb, SQLITE_OPEN_READWRITE, nullptr));
        std::string ret;
        auto f_add = [](void* pRet, int, char** values, char**) {
            *static_cast<std::string*>(pRet) += std::string{values[0] ? values[0] : "NULL"} + "|";
            return 0;
        };
        EXPECT_EQ(SQLITE_OK, sqlite3_exec(pDb, query.c_str(), f_add, &ret, nullptr)) << sqlite3_errmsg(pDb);
        sqlite3_close(pDb);
        return ret;
    }
    // The pages below the root have no rows, and come back once with the password
    void expect_encrypted_in_file()
    {
        EXPECT_EQ("", sql("SELECT name FROM node WHERE name IN ('inside', 'below') OR txt LIKE '%puma%'"));
        EXPECT_EQ("0|", sql("SELECT count(*) FROM children WHERE father_id IN (" + std::to_string(rootId2) + "," + std::to_string(insideId) + ")"));
        reopen();
        EXPECT_FALSE(with_id(rootId2).first_child());
        unlock();
        EXPECT_EQ(1u, with_id(rootId2)->children().size());
        EXPECT_EQ(1u, with_id(insideId)->children().size());
        EXPECT_EQ("puma", text(insideId));
        EXPECT_EQ("puma below", text(belowId));
    }
    gint64 topId{0}, rootId2{0}, insideId{0}, belowId{0}, outsideId{0};
};

TEST_F(ProtectedAreaMoves, ANodeLeaves)
{
    run_moves([this]() {
        protect();
        ASSERT_TRUE(save());
        move(insideId, 0);
        ASSERT_TRUE(save());
        reopen();
        ASSERT_TRUE(with_id(insideId));
        EXPECT_EQ(0, parent_of(insideId));
        EXPECT_EQ("puma", text(insideId));
        EXPECT_EQ(insideId, parent_of(belowId));
        EXPECT_EQ("puma below", text(belowId));
        unlock();
        EXPECT_FALSE(with_id(rootId2).first_child());
    });
}

TEST_F(ProtectedAreaMoves, ANodeLeavesBeforeTheFirstSaveOfTheArea)
{
    run_moves([this]() {
        protect();
        move(belowId, 0);
        ASSERT_TRUE(save());
        reopen();
        EXPECT_EQ("puma below", text(belowId));
        EXPECT_FALSE(with_id(insideId));
        unlock();
        EXPECT_EQ("puma", text(insideId));
    });
}

TEST_F(ProtectedAreaMoves, ANodeGoesInAndUndo)
{
    run_moves([this]() {
        protect();
        ASSERT_TRUE(save());
        for (const bool isSavedInside : {false, true}) {
            SCOPED_TRACE(isSavedInside);
            move(outsideId, rootId2);
            if (isSavedInside) {
                ASSERT_TRUE(save());
                EXPECT_EQ("", sql("SELECT name FROM node WHERE name = 'outside'"));
            }
            actions()->requested_step_back();
            ASSERT_EQ(0, parent_of(outsideId));
            ASSERT_TRUE(save());
            reopen();
            ASSERT_TRUE(with_id(outsideId));
            EXPECT_EQ(0, parent_of(outsideId));
            EXPECT_EQ("outsidetext", text(outsideId));
            unlock();
        }
    });
}

TEST_F(ProtectedAreaMoves, TheAreaMovesBeforeItsFirstSave)
{
    run_moves([this]() {
        protect();
        move(rootId2, outsideId);
        ASSERT_TRUE(save());
        expect_encrypted_in_file();
        EXPECT_EQ(outsideId, parent_of(rootId2));
    });
}

TEST_F(ProtectedAreaMoves, TheParentOfTheAreaMovesBeforeItsFirstSave)
{
    run_moves([this]() {
        protect();
        move(topId, outsideId);
        ASSERT_TRUE(save());
        expect_encrypted_in_file();
        EXPECT_EQ("toptext", text(topId));
    });
}

TEST_F(ProtectedAreaMoves, TheAreaIsDeletedAndBackBeforeItsFirstSave)
{
    run_moves([this]() {
        protect();
        delete_node(rootId2);
        actions()->requested_step_back();
        ASSERT_TRUE(with_id(rootId2));
        ASSERT_TRUE(save());
        expect_encrypted_in_file();
    });
}

// ── the drawings in the page of the root, after it was locked and unlocked ──

class ProtectedAreaRootDrawing : public ProtectedAreaMoves
{
protected:
    void set_up_more() override
    {
        CtDrawingCanvas canvas;
        canvas.width = 70.0;
        canvas.height = 80.0;
        canvas.name = "sketch";
        CtDrawingStroke stroke;
        stroke.points = {{1.0, 2.0}, {3.0, 4.0}};
        canvas.strokes.push_back(stroke);
        const auto pModel = pWin->get_command_bridge()->getDocumentModel();
        pModel->getNodeById(rootId2)->getDrawingCanvasesMut().push_back(canvas);
        pModel->notifyNodeDrawingChanged(rootId2);
        protect();
        ASSERT_TRUE(save());
        lock();
        unlock();
    }
    static std::string names(const std::vector<CtDrawingCanvas>& canvases)
    {
        std::string ret;
        for (const CtDrawingCanvas& canvas : canvases) ret += canvas.name + ":" + std::to_string(canvas.strokes.size()) + "|";
        return ret;
    }
    // in the document, and in the tree, where the exports, the copies and the AI agents read them
    void expect_drawing(const gint64 nodeId, const std::string& expected)
    {
        EXPECT_EQ(expected, names(pWin->get_command_bridge()->getDocumentModel()->getNodeById(nodeId)->getDrawingCanvases()));
        EXPECT_EQ(expected, names(with_id(nodeId).get_drawing_canvases()));
    }
};

TEST_F(ProtectedAreaRootDrawing, IsInTheTreeAndInACopy)
{
    run_moves([this]() {
        expect_drawing(rootId2, "sketch:1|");
        const gint64 copyId = actions()->node_duplicate_cli(rootId2, nullptr);
        ASSERT_GT(copyId, 0);
        expect_drawing(copyId, "sketch:1|");
    });
}

TEST_F(ProtectedAreaRootDrawing, SurvivesADeletionThatIsUndone)
{
    run_moves([this]() {
        delete_node(rootId2);
        actions()->requested_step_back();
        ASSERT_TRUE(with_id(rootId2));
        expect_drawing(rootId2, "sketch:1|");
        ASSERT_TRUE(save());
        reopen();
        expect_drawing(rootId2, "");
        unlock();
        expect_drawing(rootId2, "sketch:1|");
    });
}

// ── the numbers of the nodes in a locked area ──────────────────────────────

class ProtectedAreaNumbers : public ProtectedAreaMoves
{
protected:
    void set_up_more() override
    {
        // the highest numbers of the document: a page, and another one that shares its content
        sharedId = add(rootId2, "last", "lasttext");
        pWin->get_tree_view().set_cursor_safe(with_id(sharedId));
        actions()->node_make_shared();
        lastId = pWin->curr_tree_iter().get_node_id();
        ASSERT_EQ(sharedId, pWin->curr_tree_iter().get_node_shared_master_id());
        ASSERT_EQ(sharedId + 1, lastId);
        ASSERT_EQ(lastId + 1, pWin->get_tree_store().node_id_get());
        // with links to it from inside and from outside
        const std::string link{"node " + std::to_string(sharedId)};
        add_link(insideId, link);
        add_link(belowId, link + " the anchor");
        add_link(outsideId, link);
        pWin->get_tree_store().bookmarks_add(sharedId);
        protect();
        ASSERT_TRUE(save());
    }
    void add_link(const gint64 nodeId, const std::string& link)
    {
        pWin->get_tree_view().set_cursor_safe(node("e"));
        CtTreeIter treeIter = with_id(nodeId);
        auto rBuffer = treeIter.get_node_text_buffer();
        rBuffer->insert_with_tag(rBuffer->end(), "link", pWin->get_text_tag_name_exist_or_create(CtConst::TAG_LINK, link));
        auto* pImage = new CtImagePng{pWin, Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 4, 4), link, static_cast<int>(rBuffer->end().get_offset()), ""};
        std::list<CtAnchoredWidget*> widgets{pImage};
        pImage->insertInTextBuffer(rBuffer);
        pWin->get_tree_store().addAnchoredWidgets(treeIter, widgets, nullptr/*not on the screen*/);
        pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/, &treeIter);
    }
    std::string links(const gint64 nodeId)
    {
        std::string ret;
        CtTreeIter treeIter = with_id(nodeId);
        const CtNodeContent content = buildContentFromBuffer(treeIter.get_node_text_buffer(), treeIter.get_anchored_widgets());
        for (const CtContentElement& element : content.getElements()) {
            if (element.isWidget()) ret += "picture " + element.widget.getLink() + "|";
            else if (element.textSpan.attributes.count(CtConst::TAG_LINK)) ret += element.textSpan.attributes.at(CtConst::TAG_LINK) + "|";
        }
        return ret;
    }
    int num_with_id(const gint64 nodeId)
    {
        int num{0};
        pWin->get_tree_store().get_store()->foreach_iter([&](const Gtk::TreeModel::iterator& iter) {
            num += pWin->get_tree_store().to_ct_tree_iter(iter).get_node_id() == nodeId;
            return false;
        });
        return num;
    }
    gint64 sharedId{0}, lastId{0};
};

TEST_F(ProtectedAreaNumbers, AreNotUsedAgain)
{
    run_moves([this]() {
        auto f_next = [this]() { return pWin->get_tree_store().node_id_get(); };
        lock();
        EXPECT_EQ(lastId + 1, f_next()) << "locked";
        ASSERT_TRUE(save());
        EXPECT_EQ(lastId + 1, f_next()) << "locked and saved";
        reopen();
        EXPECT_EQ(lastId + 1, f_next()) << "opened";
        const gint64 newId = add(0, "new", "newtext");
        ASSERT_TRUE(save());
        unlock();
        EXPECT_EQ("lasttext", text(lastId));
        EXPECT_EQ("newtext", text(newId));
        EXPECT_FALSE(needs_save());
        lock();
        ASSERT_TRUE(save());
        reopen();
        EXPECT_EQ("newtext", text(newId));
        // a new file has the number too
        delete_node(newId);
        tmpDoc = tmpDoc.parent_path() / "copy_numbers.ctbx";
        pWin->file_save_as(tmpDoc.string(), CtDocType::SQLite, "");
        EXPECT_EQ(lastId + 1, f_next()) << "saved as";
        EXPECT_EQ(std::to_string(lastId) + "|", sql("SELECT node_id FROM protected_max_id"));
    });
}

TEST_F(ProtectedAreaNumbers, AreInTheFileOnlyWithAnArea)
{
    run_moves([this]() {
        const char* const NUM_TABLES = "SELECT count(*) FROM sqlite_master WHERE name = 'protected_max_id'";
        ASSERT_EQ("1|", sql(NUM_TABLES));
        EXPECT_EQ(std::to_string(lastId) + "|", sql("SELECT node_id FROM protected_max_id"));
        ASSERT_TRUE(pWin->get_protected_areas().unprotect(rootId2, "swordfish", error)) << error.raw();
        ASSERT_TRUE(save());
        EXPECT_EQ("1|", sql(NUM_TABLES)) << "there is another area";
        ASSERT_TRUE(pWin->get_protected_areas().unprotect(rootId, "swordfish", error)) << error.raw();
        ASSERT_TRUE(save());
        EXPECT_EQ("0|", sql(NUM_TABLES));
        reopen();
        EXPECT_EQ("lasttext", text(lastId));
    });
}

// A document of an older version gets the number with the first save after the area was unlocked
TEST_F(ProtectedAreaNumbers, OlderDocument)
{
    run_moves([this]() {
        (void)sql("DROP TABLE IF EXISTS protected_max_id");
        reopen();
        EXPECT_FALSE(needs_save());
        unlock();
        EXPECT_FALSE(needs_save());
        lock();
        EXPECT_EQ(lastId + 1, pWin->get_tree_store().node_id_get());
        ASSERT_TRUE(save());
        EXPECT_EQ(std::to_string(lastId) + "|", sql("SELECT node_id FROM protected_max_id"));
    });
}

// In a document of an older version a new node may have the number of one in the area.
// The parameters: whether the new node is saved before the area is unlocked, and whether it is deleted
class ProtectedAreaTakenNumber : public ProtectedAreaNumbers, public ::testing::WithParamInterface<std::tuple<bool, bool>> {};

TEST_P(ProtectedAreaTakenNumber, TheNodeOfTheAreaGetsAnother)
{
    run_moves([this]() {
        const bool isSaved = std::get<0>(GetParam()), isDeleted = std::get<1>(GetParam());
        (void)sql("DROP TABLE IF EXISTS protected_max_id");
        reopen();
        const gint64 newId = add(0, "new", "newtext");
        ASSERT_EQ(sharedId, newId) << "the number is not taken: nothing is tested";
        if (isSaved) { ASSERT_TRUE(save()); }
        if (isDeleted) delete_node(newId);
        unlock();
        EXPECT_TRUE(needs_save()) << "the area has other numbers now";
        if (isDeleted) actions()->requested_step_back();

        gint64 movedId{0}, copyId{0};
        for (CtTreeIter child = with_id(rootId2).first_child(); child; ++child) {
            if (child.get_node_name() != "last") continue;
            (child.get_node_shared_master_id() > 0 ? copyId : movedId) = child.get_node_id();
        }
        const std::string link = "node " + std::to_string(movedId), oldLink = "node " + std::to_string(sharedId);
        auto f_expect = [&](const char* when) {
            SCOPED_TRACE(when);
            EXPECT_NE(newId, movedId);
            EXPECT_EQ(1, num_with_id(newId));
            EXPECT_EQ(1, num_with_id(movedId));
            EXPECT_EQ(1, num_with_id(copyId));
            EXPECT_EQ("newtext", text(newId));
            EXPECT_EQ("lasttext", text(movedId));
            EXPECT_EQ("lasttext", text(copyId));
            EXPECT_EQ(movedId, with_id(copyId).get_node_shared_master_id());
            EXPECT_EQ(link + "|picture " + link + "|", links(insideId));
            EXPECT_EQ(link + " the anchor|picture " + link + " the anchor|", links(belowId));
            EXPECT_EQ(oldLink + "|picture " + oldLink + "|", links(outsideId)) << "a page outside of the area is not changed";
            EXPECT_TRUE(pWin->get_tree_store().is_node_bookmarked(movedId));
        };
        ASSERT_NE(0, movedId);
        ASSERT_NE(0, copyId);
        f_expect("unlocked");
        ASSERT_TRUE(save());
        reopen();
        EXPECT_EQ("newtext", text(newId));
        EXPECT_FALSE(with_id(movedId));
        unlock();
        EXPECT_FALSE(needs_save());
        f_expect("opened and unlocked");
        lock();
        EXPECT_EQ("newtext", text(newId)) << "it left with the area";
        ASSERT_TRUE(save());
        reopen();
        EXPECT_EQ("newtext", text(newId));
    });
}

INSTANTIATE_TEST_SUITE_P(SavedAndDeleted, ProtectedAreaTakenNumber, ::testing::Combine(::testing::Bool(), ::testing::Bool()));

// ── exports to another SQLite document ─────────────────────────────────────

class ProtectedAreaExport : public ProtectedAreaMoves
{
protected:
    // The document, with its area unlocked and changes that are not saved
    void start()
    {
        ASSERT_TRUE(pWin->file_open(original, "", "", "", true/*is_reload*/));
        unlock();
        type("area", "ocelot ");
        type("inside", "lynx ");
    }
    // Opens the new file
    void export_node(const gint64 nodeId, const CtExporting exporting, const int end = -1)
    {
        pWin->get_tree_view().set_cursor_safe(with_id(nodeId));
        exported = original.parent_path() / "exported.ctbx";
        const std::unique_ptr<CtStorageControl> pStorage{CtStorageControl::save_as(pWin, exported, CtDocType::SQLite, "", error, exporting, 0, end)};
        ASSERT_TRUE(pStorage) << error.raw();
        ASSERT_TRUE(pWin->file_open(exported, "", "", "", true/*is_reload*/));
    }
    size_t num_children(const gint64 nodeId) { return with_id(nodeId)->children().size(); }
    // Only the password shows the content
    void expect_encrypted()
    {
        const std::string content = Glib::file_get_contents(exported.string());
        for (const char* secret : {"ocelot", "lynx", "puma"}) EXPECT_EQ(std::string::npos, content.find(secret)) << secret;
        ASSERT_TRUE(with_id(rootId2));
        EXPECT_EQ("", text(rootId2));
        EXPECT_EQ(0u, num_children(rootId2));
        ASSERT_TRUE(pWin->get_protected_areas().is_locked(rootId2));
        unlock();
        EXPECT_EQ("ocelot areatext", text(rootId2));
        EXPECT_EQ("lynx puma", text(insideId));
        EXPECT_EQ("puma below", text(belowId));
    }
    void expect_not_encrypted(const gint64 nodeId, const std::string& expectedText, const size_t numNodes)
    {
        ASSERT_TRUE(with_id(nodeId));
        EXPECT_FALSE(pWin->get_protected_areas().has_any());
        EXPECT_EQ(expectedText, text(nodeId));
        EXPECT_EQ(numNodes, num_children(nodeId));
    }
    void run_exports(std::function<void()> steps)
    {
        run_moves([this, steps]() {
            original = tmpDoc;
            protect();
            ASSERT_TRUE(save());
            steps();
        });
    }

    fs::path original, exported;
};

TEST_F(ProtectedAreaExport, WithTheSubnodesItStaysEncrypted)
{
    run_exports([this]() {
        for (const bool isLocked : {false, true}) {
            for (const auto& [nodeId, exporting] : {std::make_pair(rootId2, CtExporting::CURRENT_NODE_AND_SUBNODES),
                                                    std::make_pair(topId, CtExporting::CURRENT_NODE_AND_SUBNODES),
                                                    std::make_pair(rootId2, CtExporting::ALL_TREE)}) {
                SCOPED_TRACE(std::to_string(isLocked) + " " + std::to_string(nodeId) + " " + std::to_string(static_cast<int>(exporting)));
                start();
                if (isLocked) lock();
                export_node(nodeId, exporting);
                expect_encrypted();
                if (topId == nodeId) { EXPECT_EQ("toptext", text(topId)); }
            }
        }
    });
}

TEST_F(ProtectedAreaExport, PartOfAnUnlockedArea)
{
    run_exports([this]() {
        const auto f_export = [this](const gint64 nodeId, const CtExporting exporting, const std::string& expectedText, const size_t numNodes, const int end = -1) {
            SCOPED_TRACE(std::to_string(nodeId) + " " + std::to_string(static_cast<int>(exporting)));
            start();
            export_node(nodeId, exporting, end);
            expect_not_encrypted(nodeId, expectedText, numNodes);
        };
        f_export(rootId2, CtExporting::CURRENT_NODE, "ocelot areatext", 0u);
        f_export(rootId2, CtExporting::SELECTED_TEXT, "ocelot", 0u, 6);
        f_export(insideId, CtExporting::CURRENT_NODE, "lynx puma", 0u);
        f_export(insideId, CtExporting::SELECTED_TEXT, "lynx", 0u, 4);
        f_export(insideId, CtExporting::CURRENT_NODE_AND_SUBNODES, "lynx puma", 1u);
        EXPECT_EQ("puma below", text(belowId));
        // the areas of other nodes stay where they are
        f_export(outsideId, CtExporting::CURRENT_NODE_AND_SUBNODES, "outsidetext", 0u);
    });
}

#if !defined(_WIN32) && !defined(__APPLE__) // there the dialog to choose the file is not of GTK
// The warning comes only when something is left out
TEST_F(ProtectedAreaExport, Warning)
{
    run([this]() {
        const fs::path document = tmpDoc;
        CtMainWin* const pFirst = pWin;
        pWin = f_newWindowWithDialogs();
        auto windowGuard = scope_guard([this, pFirst](void*) {
            pWin->force_exit() = true;
            pWin->get_application()->remove_window(*pWin);
            pWin = pFirst;
        });
        pWin->show_all();
        // Chooses what to export, answers no to the warning, and cancels the choice of the file
        std::string choice, seen;
        std::function<void(Gtk::Widget*)> f_choose = [&](Gtk::Widget* pWidget) {
            if (auto pRadio = dynamic_cast<Gtk::RadioButton*>(pWidget)) {
                if (choice == pRadio->get_label().raw()) pRadio->set_active(true);
            }
            else if (auto pContainer = dynamic_cast<Gtk::Container*>(pWidget)) {
                for (Gtk::Widget* pChild : pContainer->get_children()) f_choose(pChild);
            }
        };
        sigc::connection answers = Glib::signal_timeout().connect([&]() {
            for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                auto pDialog = dynamic_cast<Gtk::Dialog*>(pWindow);
                if (not pDialog or not pDialog->get_visible()) continue;
                if (dynamic_cast<Gtk::MessageDialog*>(pDialog)) {
                    seen += "warning ";
                    pDialog->response(Gtk::RESPONSE_NO);
                }
                else if (dynamic_cast<Gtk::FileChooserDialog*>(pDialog)) {
                    seen += "file ";
                    pDialog->response(Gtk::RESPONSE_CANCEL);
                }
                else {
                    f_choose(pDialog->get_content_area());
                    pDialog->response(Gtk::RESPONSE_ACCEPT);
                }
            }
            return true;
        }, 50);
        auto answersGuard = scope_guard([&answers](void*) { answers.disconnect(); });
        const auto f_export = [&](const char* what) {
            choice = what;
            seen.clear();
            pWin->get_ct_actions()->export_to_ct();
            return seen;
        };
        ASSERT_TRUE(pWin->file_open(document, "d", ""));
        const char NODE[]{"Selected Node Only"}, NODE_AND_SUBNODES[]{"Selected Node and Subnodes"}, ALL_TREE[]{"All the Tree"};
        ASSERT_TRUE(pWin->get_protected_areas().is_locked(rootId));
        for (const char* what : {NODE, NODE_AND_SUBNODES, ALL_TREE}) EXPECT_EQ("file ", f_export(what)) << "a node outside of the area, " << what;
        ASSERT_TRUE(pWin->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw();
        pWin->get_tree_view().set_cursor_safe(node("b"));
        EXPECT_EQ("warning ", f_export(NODE)) << "unlocked, and the page alone is not encrypted";
        for (const char* what : {NODE_AND_SUBNODES, ALL_TREE}) EXPECT_EQ("file ", f_export(what)) << "unlocked, " << what;
        ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
        ASSERT_EQ(rootId, pWin->curr_tree_iter().get_node_id());
        EXPECT_EQ("warning ", f_export(NODE));
        for (const char* what : {NODE_AND_SUBNODES, ALL_TREE}) EXPECT_EQ("file ", f_export(what)) << "locked, " << what;
    });
}
// The locked node is the selected one after a lock: a click on it asks for the password
TEST_F(ProtectedAreaExport, ClickOnTheSelectedLockedNode)
{
    run([this]() {
        const fs::path document = tmpDoc;
        CtMainWin* const pFirst = pWin;
        pWin = f_newWindowWithDialogs();
        auto windowGuard = scope_guard([this, pFirst](void*) {
            pWin->force_exit() = true;
            pWin->get_application()->remove_window(*pWin);
            pWin = pFirst;
        });
        pWin->show_all();
        int numDialogs{0};
        sigc::connection answers = Glib::signal_timeout().connect([&]() {
            for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                auto pDialog = dynamic_cast<Gtk::Dialog*>(pWindow);
                if (not pDialog or not pDialog->get_visible()) continue;
                ++numDialogs;
                pDialog->response(Gtk::RESPONSE_CANCEL);
            }
            return true;
        }, 50);
        auto answersGuard = scope_guard([&answers](void*) { answers.disconnect(); });
        ASSERT_TRUE(pWin->file_open(document, "d", ""));
        const auto f_click = [&](const char* name) {
            CtTreeView& treeView = pWin->get_tree_view();
            const Gtk::TreePath treePath = pWin->get_tree_store().get_path(node(name));
            treeView.expand_to_path(treePath);
            treeView.scroll_to_row(treePath);
            pump();
            Gdk::Rectangle area;
            treeView.get_cell_area(treePath, *treeView.get_column(0), area);
            numDialogs = 0;
            for (const GdkEventType type : {GDK_BUTTON_PRESS, GDK_BUTTON_RELEASE}) {
                GdkEvent* const pEvent = gdk_event_new(type);
                pEvent->button.window = GDK_WINDOW(g_object_ref(treeView.get_bin_window()->gobj()));
                pEvent->button.button = 1;
                pEvent->button.x = area.get_x() + area.get_width() / 2;
                pEvent->button.y = area.get_y() + area.get_height() / 2;
                gdk_event_set_device(pEvent, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
                gtk_widget_event(GTK_WIDGET(treeView.gobj()), pEvent);
                gdk_event_free(pEvent);
            }
            pump();
            g_usleep(100000);
            pump();
            return numDialogs;
        };
        ASSERT_TRUE(pWin->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw();
        pWin->get_tree_view().set_cursor_safe(node("b"));
        EXPECT_EQ(0, f_click("b"));
        ASSERT_TRUE(pWin->get_protected_areas().lock(rootId, error)) << error.raw();
        ASSERT_EQ(rootId, pWin->curr_tree_iter().get_node_id());
        EXPECT_EQ(1, f_click("b"));
        EXPECT_EQ(rootId, pWin->curr_tree_iter().get_node_id());
    });
}

// A page can have characters that other pages are read with, and the area too
TEST_F(ProtectedAreaExport, ContentThatIsNotWellFormed)
{
    run([this]() {
        if (pWin->get_protected_areas().is_locked(rootId)) { ASSERT_TRUE(pWin->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw(); }
        CtTreeIter rootIter = pWin->get_tree_store().get_node_from_node_id(rootId);
        std::string xml = CtProtectedAreaSerial::subtree_to_xml(pWin, rootIter);
        const size_t text = xml.find("<rich_text>");
        ASSERT_NE(std::string::npos, text) << xml;
        xml.insert(text + 11u, "R&D ");
        while (CtTreeIter child = rootIter.first_child()) pWin->get_tree_store().get_store()->erase(child);
        ASSERT_TRUE(CtProtectedAreaSerial::subtree_from_xml(pWin, xml, rootIter));
        EXPECT_NE(std::string::npos, pWin->get_tree_store().get_node_from_node_id(rootId).get_node_text_buffer()->get_text().find("R&D "));
    });
}
#endif // !_WIN32 && !__APPLE__

class ProtectedAreaIdle : public ProtectedAreaMoves
{
protected:
    void set_up_more() override
    {
        protect();
        pWin->get_ct_config()->protectedAreaLockMinutes = 1;
        pWin->get_protected_areas().msPerMinute = 400;
    }
    void wait(const int milliseconds)
    {
        const gint64 end = g_get_monotonic_time() + milliseconds * 1000;
        while (g_get_monotonic_time() < end) {
            pump();
            g_usleep(5000);
        }
    }
    bool is_locked() { return pWin->get_protected_areas().is_locked(rootId2); }
};

// Activity and an open window put the lock off
TEST_F(ProtectedAreaIdle, Lock)
{
    run_moves([this]() {
        CtProtectedAreas& areas = pWin->get_protected_areas();
        lock();
        unlock();
        for (int i = 0; i < 8; ++i) {
            wait(100);
            areas.note_activity();
        }
        EXPECT_FALSE(is_locked());
        {
            Gtk::Dialog dialog{"test", *pWin, true/*modal*/};
            bool isLocked{true};
            Glib::signal_timeout().connect_once([&]() {
                isLocked = is_locked();
                dialog.response(Gtk::RESPONSE_OK);
            }, 1200);
            dialog.run();
            EXPECT_FALSE(isLocked);
        }
        EXPECT_FALSE(is_locked());
        wait(1700);
        EXPECT_TRUE(is_locked());
    });
}

// The undo of a move would put an area in another one
TEST_F(ProtectedAreaMoves, UndoPutsNoAreaInAnother)
{
    run([this]() {
        sigc::connection dialogs = Glib::signal_timeout().connect([]() {
            for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                if (auto pDialog = dynamic_cast<Gtk::MessageDialog*>(pWindow)) pDialog->response(Gtk::RESPONSE_CLOSE);
            }
            return true;
        }, 50);
        auto dialogsGuard = scope_guard([&dialogs](void*) { dialogs.disconnect(); });
        topId = add(0, "top", "toptext");
        insideId = add(topId, "inside", "puma");
        outsideId = add(0, "outside", "outsidetext");
        CtProtectedAreas& areas = pWin->get_protected_areas();
        CtCommandBridge* const pBridge = pWin->get_command_bridge();
        pBridge->pushNodeCommand(std::make_unique<MoveNodeCommand>(pBridge->getDocumentModel().get(), insideId, topId, 0, 0, 0));
        ASSERT_FALSE(with_id(insideId).parent());
        ASSERT_TRUE(areas.protect(with_id(insideId), "swordfish", error)) << error.raw();
        ASSERT_TRUE(areas.protect(with_id(topId), "swordfish", error)) << error.raw();
        for (int i = 0; i < 4; ++i) pBridge->undo();
        ASSERT_TRUE(with_id(insideId));
        ASSERT_TRUE(with_id(topId));
        EXPECT_FALSE(areas.is_protected_root(insideId) and areas.is_protected_root(topId) and topId == areas.enclosing_area_id(with_id(insideId).parent()));
        ASSERT_TRUE(save());
        reopen();
        EXPECT_TRUE(with_id(topId));
    });
}

// A file that is open in another program belongs to its page, wherever that is
TEST_F(ProtectedAreaMoves, ChangeOfAnAttachedFile)
{
    run_moves([this]() {
        const auto f_file = [this](const gint64 nodeId) -> CtImageEmbFile* {
            for (CtAnchoredWidget* const pWidget : with_id(nodeId).get_anchored_widgets()) {
                if (auto pFile = dynamic_cast<CtImageEmbFile*>(pWidget)) return pFile;
            }
            return nullptr;
        };
        const auto f_set = [this](const gint64 nodeId, const CtNodeContent& content) {
            CtCommandBridge* const pBridge = pWin->get_command_bridge();
            const auto model = pBridge->getDocumentModel();
            pWin->get_tree_view().set_cursor_safe(with_id(nodeId));
            pBridge->setPendingCursorPos(0);
            pBridge->pushNodeCommand(std::make_unique<TextEditCommand>(model, nodeId, model->getNodeById(nodeId)->getContent(), content, 0, 0));
        };
        CtWidgetDesc desc{CtAnchWidgType::ImageEmbFile, {{"filename", "plan.txt"}, {"time", "1"}, {"justification", "left"}, {"ts_creation", "77"}}};
        desc.contentData = Glib::Base64::encode("old");
        CtNodeContent withFile;
        withFile.insertWidget(0, desc);
        f_set(outsideId, withFile);
        actions()->curr_file_anchor = f_file(outsideId);
        ASSERT_TRUE(actions()->curr_file_anchor);
        actions()->embfile_open();
        const std::string copy = pWin->get_ct_tmp()->getHiddenFilePath(std::to_string(outsideId) + "-1-" + std::to_string(getpid()) + "-plan.txt").string();
        ASSERT_TRUE(fs::is_regular_file(copy)) << copy;
        // moved to another page, and then changed
        f_set(topId, withFile);
        f_set(outsideId, CtNodeContent{});
        Glib::file_set_contents(copy, "changed");
        g_usleep(20000);
        EXPECT_TRUE(actions()->embfiles_take_changes_or_ask());
        pump();
        ASSERT_TRUE(f_file(topId));
        EXPECT_EQ("changed", f_file(topId)->get_raw_blob());
        pWin->get_command_bridge()->undo();
        EXPECT_EQ("old", f_file(topId)->get_raw_blob());
    });
}

// The backups of before the protection have the text without encryption
TEST_F(ProtectedAreaExport, BackupsOfBeforeTheProtection)
{
    run([this]() {
        const fs::path document = tmpDoc;
        CtMainWin* const pFirst = pWin;
        pWin = f_newWindowWithDialogs();
        auto windowGuard = scope_guard([this, pFirst](void*) {
            pWin->force_exit() = true;
            pWin->get_application()->remove_window(*pWin);
            pWin = pFirst;
        });
        pWin->show_all();
        pWin->get_ct_config()->backupCopy = true;
        pWin->get_ct_config()->customBackupDirOn = false;
        std::string questions;
        int answer{Gtk::RESPONSE_NO};
        sigc::connection answers = Glib::signal_timeout().connect([&]() {
            for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                auto pDialog = dynamic_cast<Gtk::MessageDialog*>(pWindow);
                if (not pDialog or not pDialog->get_visible()) continue;
                if (auto pLabel = dynamic_cast<Gtk::Label*>(pDialog->get_message_area()->get_children().front())) questions += pLabel->get_text().raw() + "\n";
                pDialog->response(pDialog->get_widget_for_response(Gtk::RESPONSE_YES) ? answer : Gtk::RESPONSE_CLOSE);
            }
            return true;
        }, 50);
        auto answersGuard = scope_guard([&answers](void*) { answers.disconnect(); });
        ASSERT_TRUE(pWin->file_open(document, "", ""));
        const auto f_plain_files = [&](const std::string& secret) {
            size_t num{0};
            for (const fs::path& file : fs::get_dir_entries(document.parent_path())) {
                if (fs::is_regular_file(file) and std::string::npos != Glib::file_get_contents(file.string()).find(secret)) ++num;
            }
            return num;
        };
        for (const bool isYes : {false, true}) {
            SCOPED_TRACE(isYes);
            const std::string secret = isYes ? "jaguar secret" : "margay secret";
            const gint64 nodeId = add(0, isYes ? "yes" : "no", secret.c_str());
            for (int i = 0; i < 2; ++i) {
                type(isYes ? "yes" : "no", "x");
                ASSERT_TRUE(save());
            }
            pWin->get_ct_storage()->wait_backups_done();
            ASSERT_GT(f_plain_files(secret), 1u);
            ASSERT_TRUE(pWin->get_protected_areas().protect(with_id(nodeId), "swordfish", error)) << error.raw();
            questions.clear();
            answer = isYes ? Gtk::RESPONSE_YES : Gtk::RESPONSE_NO;
            pWin->update_window_save_needed(CtSaveNeededUpdType::book);
            actions()->file_save();
            pump();
            EXPECT_NE(std::string::npos, questions.find("Delete the Backups without Encryption?")) << questions;
            EXPECT_EQ(isYes, 0u == f_plain_files(secret));
            // asked once
            questions.clear();
            pWin->update_window_save_needed(CtSaveNeededUpdType::book);
            actions()->file_save();
            EXPECT_EQ("", questions);
        }
    });
}

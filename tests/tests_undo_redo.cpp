/*
 * tests_undo_redo.cpp
 *
 * Copyright 2009-2027
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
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

#include "tests_undo_redo.h"
#include "tests_common.h"
#include "ct_main_win.h"
#include "ct_state_machine.h"
#include "ct_storage_control.h"
#include "ct_actions.h"
#include "ct_image.h"
#include "ct_codebox.h"
#include "ct_table.h"
#include <gtest/gtest.h>

namespace {

void pump_events()
{
    while (g_main_context_pending(nullptr)) {
        g_main_context_iteration(nullptr, false);
    }
}

CtTreeIter add_rich_node(CtMainWin* pWin, const Glib::ustring& name)
{
    CtNodeData data{};
    data.nodeId = pWin->get_tree_store().node_id_get();
    data.name = name;
    data.syntax = CtConst::RICH_TEXT_ID;
    data.pTextBuffer = pWin->get_new_text_buffer();
    auto iter = pWin->get_tree_store().append_node(&data);
    pWin->get_tree_view().set_cursor_safe(iter);
    pump_events();
    return pWin->get_tree_store().to_ct_tree_iter(iter);
}

#ifndef HAVE_LIBSPELLING
Glib::RefPtr<Gdk::Pixbuf> make_test_pixbuf(int w, int h, guint32 rgba)
{
#if GTKMM_MAJOR_VERSION >= 4
    auto pb = Gdk::Pixbuf::create(Gdk::Colorspace::RGB, true, 8, w, h);
#else
    auto pb = Gdk::Pixbuf::create(Gdk::Colorspace::COLORSPACE_RGB, true, 8, w, h);
#endif
    pb->fill(rgba);
    return pb;
}

template <typename T>
T* find_widget_of_type(CtTreeIter iter)
{
    for (CtAnchoredWidget* w : iter.get_anchored_widgets()) {
        if (auto* typed = dynamic_cast<T*>(w)) {
            return typed;
        }
    }
    return nullptr;
}
#endif // !HAVE_LIBSPELLING

void assert_text_and_formatting_undo_redo(CtMainWin* pWin)
{
    CtTreeIter iter = add_rich_node(pWin, "undo-text-fmt");
    auto buf = iter.get_node_text_buffer();
    auto& sm = pWin->get_state_machine();
    const gint64 id = iter.get_node_id_data_holder();

    buf->set_text("hello world");
    auto boldTag = pWin->get_text_tag_name_exist_or_create(CtConst::TAG_WEIGHT, CtConst::TAG_PROP_VAL_HEAVY);
    buf->apply_tag_by_name(boldTag, buf->get_iter_at_offset(6), buf->get_iter_at_offset(11));
    sm.update_state(iter);

    // Replace middle with plain UTF-8 text inside bold region
    buf->erase(buf->get_iter_at_offset(6), buf->get_iter_at_offset(11));
    buf->insert(buf->get_iter_at_offset(6), "日本語");
    sm.update_state(iter);

    // Undo should restore "hello world" WITH bold on "world"
    auto prev = sm.requested_state_previous(id);
    ASSERT_TRUE(prev);
    pWin->load_buffer_from_state(prev, iter);
    EXPECT_EQ(Glib::ustring{"hello world"}, buf->get_text());
    auto tag = pWin->get_text_tag_table()->lookup(boldTag);
    ASSERT_TRUE(tag);
    EXPECT_FALSE(buf->get_iter_at_offset(0).has_tag(tag));
    EXPECT_TRUE(buf->get_iter_at_offset(6).has_tag(tag));

    // Redo should restore "hello 日本語"
    auto next = sm.requested_state_subsequent(id);
    ASSERT_TRUE(next);
    pWin->load_buffer_from_state(next, iter);
    EXPECT_EQ(Glib::ustring{"hello 日本語"}, buf->get_text());
    EXPECT_FALSE(buf->get_iter_at_offset(6).has_tag(tag));
}

#ifndef HAVE_LIBSPELLING
void assert_in_place_widget_preservation_and_payload_sharing(CtMainWin* pWin)
{
    CtTreeIter iter = add_rich_node(pWin, "undo-inplace-share");
    auto buf = iter.get_node_text_buffer();
    auto& sm = pWin->get_state_machine();
    const gint64 id = iter.get_node_id_data_holder();

    buf->insert(buf->end(), "before ");
    auto* pImg = new CtImagePng{pWin, make_test_pixbuf(16, 16, 0xff0000ff), "webs https://example.com", buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT};
    pImg->insertInTextBuffer(buf);

    buf->insert(buf->end(), " middle ");
    auto* pEmb = new CtImageEmbFile{pWin, "sample.txt", std::string(4096, 'A'), 1700000000, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, CtImageEmbFile::get_next_unique_id(), fs::path{}};
    pEmb->insertInTextBuffer(buf);

    buf->insert(buf->end(), " ");
    auto* pCbox = new CtCodebox{pWin, "int x = 42;", "cpp", 200, 80, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, true, false, false};
    pCbox->insertInTextBuffer(buf);

    buf->insert(buf->end(), " ");
    CtTableMatrix tblMatrix;
    tblMatrix.push_back({new Glib::ustring{"H1"}, new Glib::ustring{"H2"}});
    tblMatrix.push_back({new Glib::ustring{"v1"}, new Glib::ustring{"v2"}});
    auto* pTblLight = new CtTableLight{pWin, tblMatrix, 60, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, {}};
    pTblLight->insertInTextBuffer(buf);

    buf->insert(buf->end(), " after");
    pWin->get_tree_store().addAnchoredWidgets(iter, {pImg, pEmb, pCbox, pTblLight}, &pWin->get_text_view().mm());
    sm.update_state(iter);

    auto state1 = sm.requested_state_current(id);
    ASSERT_TRUE(state1);

    // Edit text in the middle (between pImg and pEmb)
    const int imgOff = pImg->getOffset();
    buf->insert(buf->get_iter_at_offset(imgOff + 2), "EXTRA ");
    sm.update_state(iter);

    auto state2 = sm.requested_state_current(id);
    ASSERT_TRUE(state2);

    // Verify immutable payloads are SHARED across state1 and state2
    ASSERT_EQ(state1->widgetStates.size(), state2->widgetStates.size());
    auto it1 = state1->widgetStates.begin();
    auto it2 = state2->widgetStates.begin();
    // ImagePng: exact same shared_ptr (offset didn't change) AND same pixbuf pointer
    EXPECT_EQ(it1->get(), it2->get());
    ++it1; ++it2;
    // EmbFile: offset shifted, rawBlob shared_ptr MUST be reused!
    auto* e1 = dynamic_cast<CtAnchoredWidgetState_EmbFile*>(it1->get());
    auto* e2 = dynamic_cast<CtAnchoredWidgetState_EmbFile*>(it2->get());
    ASSERT_TRUE(e1 and e2);
    EXPECT_EQ(e1->rawBlob.get(), e2->rawBlob.get());
    ++it1; ++it2;
    // Codebox: content shared_ptr MUST be reused!
    auto* c1 = dynamic_cast<CtAnchoredWidgetState_Codebox*>(it1->get());
    auto* c2 = dynamic_cast<CtAnchoredWidgetState_Codebox*>(it2->get());
    ASSERT_TRUE(c1 and c2);
    EXPECT_EQ(c1->content.get(), c2->content.get());
    ++it1; ++it2;
    // TableLight: rows shared_ptr MUST be reused!
    auto* t1 = dynamic_cast<CtAnchoredWidgetState_TableLight*>(it1->get());
    auto* t2 = dynamic_cast<CtAnchoredWidgetState_TableLight*>(it2->get());
    ASSERT_TRUE(t1 and t2);
    EXPECT_EQ(t1->rows.get(), t2->rows.get());

    // Undo text edit: ALL 4 live anchored widget pointers MUST remain identical (never destroyed/recreated!)
    auto prev = sm.requested_state_previous(id);
    ASSERT_EQ(state1.get(), prev.get());
    pWin->load_buffer_from_state(prev, iter);
    EXPECT_EQ(pImg, find_widget_of_type<CtImagePng>(iter));
    EXPECT_EQ(pEmb, find_widget_of_type<CtImageEmbFile>(iter));
    EXPECT_EQ(pCbox, find_widget_of_type<CtCodebox>(iter));
    EXPECT_EQ(pTblLight, find_widget_of_type<CtTableLight>(iter));

    // Redo text edit: ALL 4 live anchored widget pointers MUST still remain identical!
    auto next = sm.requested_state_subsequent(id);
    ASSERT_EQ(state2.get(), next.get());
    pWin->load_buffer_from_state(next, iter);
    EXPECT_EQ(pImg, find_widget_of_type<CtImagePng>(iter));
    EXPECT_EQ(pEmb, find_widget_of_type<CtImageEmbFile>(iter));
    EXPECT_EQ(pCbox, find_widget_of_type<CtCodebox>(iter));
    EXPECT_EQ(pTblLight, find_widget_of_type<CtTableLight>(iter));
}

void assert_all_anchored_widget_types_undo_redo(CtMainWin* pWin)
{
    CtTreeIter iter = add_rich_node(pWin, "undo-all-widgets");
    auto buf = iter.get_node_text_buffer();
    auto& sm = pWin->get_state_machine();
    const gint64 id = iter.get_node_id_data_holder();

    buf->set_text("start ");
    sm.update_state(iter);

    // 1. CtImagePng insert + link edit + undo/redo
    auto* pImg = new CtImagePng{pWin, make_test_pixbuf(12, 12, 0x00ff00ff), "webs https://a.example", buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT};
    pImg->insertInTextBuffer(buf);
    pWin->get_tree_store().addAnchoredWidgets(iter, {pImg}, &pWin->get_text_view().mm());
    sm.update_state(iter);
    pImg->set_link("webs https://b.example");
    sm.update_state(iter);
    pWin->load_buffer_from_state(sm.requested_state_previous(id), iter);
    ASSERT_TRUE(find_widget_of_type<CtImagePng>(iter));
    EXPECT_EQ(Glib::ustring{"webs https://a.example"}, find_widget_of_type<CtImagePng>(iter)->get_link());
    pWin->load_buffer_from_state(sm.requested_state_subsequent(id), iter);
    EXPECT_EQ(Glib::ustring{"webs https://b.example"}, find_widget_of_type<CtImagePng>(iter)->get_link());

    // 2. CtImageAnchor insert + undo/redo
    auto* pAnchor = new CtImageAnchor{pWin, "my_anchor", CtAnchorExpCollState::None, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT};
    pAnchor->insertInTextBuffer(buf);
    pWin->get_tree_store().addAnchoredWidgets(iter, {pAnchor}, &pWin->get_text_view().mm());
    sm.update_state(iter);
    pWin->load_buffer_from_state(sm.requested_state_previous(id), iter);
    EXPECT_FALSE(find_widget_of_type<CtImageAnchor>(iter));
    pWin->load_buffer_from_state(sm.requested_state_subsequent(id), iter);
    ASSERT_TRUE(find_widget_of_type<CtImageAnchor>(iter));
    EXPECT_EQ(Glib::ustring{"my_anchor"}, find_widget_of_type<CtImageAnchor>(iter)->get_anchor_name());

    // 3. CtImageLatex insert + undo/redo
    auto* pLatex = new CtImageLatex{pWin, "$x^2+y^2$", buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, CtImageEmbFile::get_next_unique_id()};
    pLatex->insertInTextBuffer(buf);
    pWin->get_tree_store().addAnchoredWidgets(iter, {pLatex}, &pWin->get_text_view().mm());
    sm.update_state(iter);
    pWin->load_buffer_from_state(sm.requested_state_previous(id), iter);
    EXPECT_FALSE(find_widget_of_type<CtImageLatex>(iter));
    pWin->load_buffer_from_state(sm.requested_state_subsequent(id), iter);
    ASSERT_TRUE(find_widget_of_type<CtImageLatex>(iter));
    EXPECT_EQ(Glib::ustring{"$x^2+y^2$"}, find_widget_of_type<CtImageLatex>(iter)->get_latex_text());

    // 4. CtImageEmbFile insert + undo/redo
    auto* pEmb = new CtImageEmbFile{pWin, "note.bin", std::string("payload123"), 1700000001, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, CtImageEmbFile::get_next_unique_id(), fs::path{}};
    pEmb->insertInTextBuffer(buf);
    pWin->get_tree_store().addAnchoredWidgets(iter, {pEmb}, &pWin->get_text_view().mm());
    sm.update_state(iter);
    pWin->load_buffer_from_state(sm.requested_state_previous(id), iter);
    EXPECT_FALSE(find_widget_of_type<CtImageEmbFile>(iter));
    pWin->load_buffer_from_state(sm.requested_state_subsequent(id), iter);
    ASSERT_TRUE(find_widget_of_type<CtImageEmbFile>(iter));
    EXPECT_EQ(std::string("payload123"), find_widget_of_type<CtImageEmbFile>(iter)->get_raw_blob());

    // 5. CtCodebox insert + edit + undo/redo
    auto* pCbox = new CtCodebox{pWin, "code v1", "python", 180, 60, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, true, false, true};
    pCbox->insertInTextBuffer(buf);
    pWin->get_tree_store().addAnchoredWidgets(iter, {pCbox}, &pWin->get_text_view().mm());
    sm.update_state(iter);
    pCbox->get_buffer()->set_text("code v2");
    sm.update_state(iter);
    pWin->load_buffer_from_state(sm.requested_state_previous(id), iter);
    ASSERT_TRUE(find_widget_of_type<CtCodebox>(iter));
    EXPECT_EQ(Glib::ustring{"code v1"}, find_widget_of_type<CtCodebox>(iter)->get_text_content());
    pWin->load_buffer_from_state(sm.requested_state_subsequent(id), iter);
    EXPECT_EQ(Glib::ustring{"code v2"}, find_widget_of_type<CtCodebox>(iter)->get_text_content());

    // 6. CtTableLight insert + edit + undo/redo
    CtTableMatrix lm;
    lm.push_back({new Glib::ustring{"A1"}, new Glib::ustring{"B1"}});
    auto* pLight = new CtTableLight{pWin, lm, 60, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, {}};
    pLight->insertInTextBuffer(buf);
    pWin->get_tree_store().addAnchoredWidgets(iter, {pLight}, &pWin->get_text_view().mm());
    sm.update_state(iter);
    pLight->set_cell_text(0, 0, "A2");
    sm.update_state(iter);
    pWin->load_buffer_from_state(sm.requested_state_previous(id), iter);
    ASSERT_TRUE(find_widget_of_type<CtTableLight>(iter));
    EXPECT_EQ(Glib::ustring{"A1"}, find_widget_of_type<CtTableLight>(iter)->get_cell_text(0, 0));
    pWin->load_buffer_from_state(sm.requested_state_subsequent(id), iter);
    EXPECT_EQ(Glib::ustring{"A2"}, find_widget_of_type<CtTableLight>(iter)->get_cell_text(0, 0));

    // 7. CtTableHeavy insert + edit + undo/redo
    CtTableMatrix hm;
    hm.push_back({new CtTextCell{pWin, "H1", CtConst::TABLE_CELL_TEXT_ID}});
    auto* pHeavy = new CtTableHeavy{pWin, hm, 60, buf->get_char_count(), CtConst::TAG_PROP_VAL_LEFT, {}};
    pHeavy->insertInTextBuffer(buf);
    pWin->get_tree_store().addAnchoredWidgets(iter, {pHeavy}, &pWin->get_text_view().mm());
    sm.update_state(iter);
    pHeavy->get_buffer(0, 0)->set_text("H2");
    sm.update_state(iter);
    pWin->load_buffer_from_state(sm.requested_state_previous(id), iter);
    ASSERT_TRUE(find_widget_of_type<CtTableHeavy>(iter));
    EXPECT_EQ(Glib::ustring{"H1"}, find_widget_of_type<CtTableHeavy>(iter)->get_buffer(0, 0)->get_text());
    pWin->load_buffer_from_state(sm.requested_state_subsequent(id), iter);
    EXPECT_EQ(Glib::ustring{"H2"}, find_widget_of_type<CtTableHeavy>(iter)->get_buffer(0, 0)->get_text());

    // Duplicate into a new empty node via load_buffer_from_state
    auto dupState = sm.requested_state_current(id);
    CtTreeIter dupIter = add_rich_node(pWin, "undo-dup-target");
    pWin->load_buffer_from_state(dupState, dupIter, false/*update_view*/);
    EXPECT_TRUE(find_widget_of_type<CtImagePng>(dupIter));
    EXPECT_TRUE(find_widget_of_type<CtImageAnchor>(dupIter));
    EXPECT_TRUE(find_widget_of_type<CtImageLatex>(dupIter));
    EXPECT_TRUE(find_widget_of_type<CtImageEmbFile>(dupIter));
    EXPECT_TRUE(find_widget_of_type<CtCodebox>(dupIter));
    EXPECT_TRUE(find_widget_of_type<CtTableLight>(dupIter));
    EXPECT_TRUE(find_widget_of_type<CtTableHeavy>(dupIter));
}
#endif // !HAVE_LIBSPELLING

void assert_dedup_and_limit_and_shared_node(CtMainWin* pWin)
{
    const int savedLimit = pWin->get_ct_config()->limitUndoableSteps;
    pWin->get_ct_config()->limitUndoableSteps = 3;

    CtTreeIter iter = add_rich_node(pWin, "undo-limit");
    auto buf = iter.get_node_text_buffer();
    auto& sm = pWin->get_state_machine();
    const gint64 id = iter.get_node_id_data_holder();

    buf->set_text("s1");
    sm.update_state(iter);
    const auto s1 = sm.requested_state_current(id);
    // Repeated no-op update_state must not push duplicate state
    sm.update_state(iter);
    EXPECT_EQ(s1.get(), sm.requested_state_current(id).get());

    buf->set_text("s2"); sm.update_state(iter);
    buf->set_text("s3"); sm.update_state(iter);
    buf->set_text("s4"); sm.update_state(iter);

    // With limit=3, only 2 undo steps back (s4 -> s3 -> s2) should succeed
    EXPECT_TRUE(sm.requested_state_previous(id) != nullptr);
    EXPECT_TRUE(sm.requested_state_previous(id) != nullptr);
    EXPECT_TRUE(sm.requested_state_previous(id) == nullptr);

    // Shared node shares undo history with master via data holder id
    CtNodeData sharedData{};
    pWin->get_tree_store().get_node_data(iter, sharedData, true);
    sharedData.nodeId = pWin->get_tree_store().node_id_get();
    sharedData.sharedNodesMasterId = id;
    auto sharedGtkIter = pWin->get_tree_store().append_node(&sharedData);
    CtTreeIter sharedIter = pWin->get_tree_store().to_ct_tree_iter(sharedGtkIter);
    EXPECT_EQ(id, sharedIter.get_node_id_data_holder());
    auto redone = sm.requested_state_subsequent(sharedIter.get_node_id_data_holder());
    ASSERT_TRUE(redone);
    pWin->load_buffer_from_state(redone, sharedIter);
    EXPECT_EQ(Glib::ustring{"s3"}, iter.get_node_text_buffer()->get_text());

    // Redo back to s3
    pWin->get_ct_config()->limitUndoableSteps = savedLimit;
}

void assert_save_needed_tracks_undo_redo(CtMainWin* pWin)
{
    // Save to a temporary document so storage sync pending maps start completely clean
    const fs::path tmpPath = pWin->get_ct_tmp()->getHiddenDirPath("UT_UNDO_CLEAN") / "clean_check.ctb";
    pWin->file_save_as(tmpPath.string(), CtDocType::SQLite, "");

    CtTreeIter iter = pWin->get_tree_store().to_ct_tree_iter(pWin->get_tree_store().get_iter_first());
    while (iter and not iter.get_node_is_rich_text()) {
        ++iter;
    }
    ASSERT_TRUE(iter and iter.get_node_is_rich_text());
    pWin->get_tree_view().set_cursor_safe(iter);
    pump_events();

    auto buf = iter.get_node_text_buffer();
    const Glib::ustring origText = buf->get_text();
    ASSERT_FALSE(pWin->get_file_save_needed());

    // 1. Apply a change -> dirty
    buf->insert(buf->end(), " edited");
    pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/, &iter);
    EXPECT_TRUE(pWin->get_file_save_needed());

    // 2. Undo back to saved state -> clean (no asterisk, nothing to save)
    pWin->get_ct_actions()->requested_step_back();
    EXPECT_EQ(origText, buf->get_text());
    EXPECT_FALSE(pWin->get_file_save_needed());
    EXPECT_TRUE(pWin->get_ct_storage()->get_storage_sync_pending()->nodes_to_write_dict.empty());

    // 3. Redo away from saved state -> dirty again
    pWin->get_ct_actions()->requested_step_ahead();
    EXPECT_TRUE(pWin->get_file_save_needed());

    // 4. Save current ("edited") state, then undo to origText -> dirty!
    pWin->update_window_save_not_needed();
    EXPECT_FALSE(pWin->get_file_save_needed());
    pWin->get_ct_actions()->requested_step_back();
    EXPECT_TRUE(pWin->get_file_save_needed());

    // 5. Redo back to the saved ("edited") state -> clean again!
    pWin->get_ct_actions()->requested_step_ahead();
    EXPECT_FALSE(pWin->get_file_save_needed());

    // Restore original text and clean state
    pWin->get_ct_actions()->requested_step_back();
    pWin->update_window_save_not_needed();
}

} // namespace

#ifdef HAVE_LIBSPELLING
void assert_undo_redo_and_anchored_widgets(CtMainWin* pWin)
{
    // libspelling 0.4.11 asserts in _cjh_text_region_insert when a GtkTextChildAnchor
    // is inserted into a buffer that has an attached SpellingTextBufferAdapter.
    // Exercise the full state machine and in-place patching without keeping the adapter attached.
    assert_text_and_formatting_undo_redo(pWin);
    assert_dedup_and_limit_and_shared_node(pWin);
    assert_save_needed_tracks_undo_redo(pWin);
}
#else
void assert_undo_redo_and_anchored_widgets(CtMainWin* pWin)
{
    assert_text_and_formatting_undo_redo(pWin);
    assert_in_place_widget_preservation_and_payload_sharing(pWin);
    assert_all_anchored_widget_types_undo_redo(pWin);
    assert_dedup_and_limit_and_shared_node(pWin);
    assert_save_needed_tracks_undo_redo(pWin);
}
#endif

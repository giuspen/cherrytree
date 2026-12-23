/*
 * tests_read_write.cpp
 *
 * Copyright 2009-2026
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

#include "ct_app.h"
#include "ct_misc_utils.h"
#include "ct_storage_control.h"
#include "tests_common.h"
#include "tests_export_txt_folders.h"
#include "tests_multi_node.h"

namespace
{

// Different libpng / GdkPixbuf versions can emit different PNG byte streams for the same pixels.
bool pngs_have_same_pixels(const std::string& left_raw_png, const std::string& right_raw_png)
{
    auto decode_png = [](const std::string& raw_png) {
        Glib::RefPtr<Gdk::PixbufLoader> pLoader = Gdk::PixbufLoader::create("image/png", true);
        pLoader->write(reinterpret_cast<const guint8*>(raw_png.data()), raw_png.size());
        pLoader->close();
        return pLoader->get_pixbuf();
    };

    const auto left_pixbuf = decode_png(left_raw_png);
    const auto right_pixbuf = decode_png(right_raw_png);
    if (!left_pixbuf || !right_pixbuf) {
        return false;
    }
    if (left_pixbuf->get_width() != right_pixbuf->get_width()
        || left_pixbuf->get_height() != right_pixbuf->get_height()
        || left_pixbuf->get_n_channels() != right_pixbuf->get_n_channels()
        || left_pixbuf->get_bits_per_sample() != right_pixbuf->get_bits_per_sample()) {
        return false;
    }

    const int row_stride = left_pixbuf->get_rowstride();
    const int channel_count = left_pixbuf->get_n_channels();
    const gsize bytes_per_row = static_cast<gsize>(left_pixbuf->get_width()) * static_cast<gsize>(channel_count);
    for (int y = 0; y < left_pixbuf->get_height(); ++y) {
        const auto* left_row = left_pixbuf->get_pixels() + y * row_stride;
        const auto* right_row = right_pixbuf->get_pixels() + y * right_pixbuf->get_rowstride();
        if (std::memcmp(left_row, right_row, bytes_per_row) != 0) {
            return false;
        }
    }
    return true;
}

#if GTKMM_MAJOR_VERSION < 4
void assert_smart_quotes(CtMainWin* pWin)
{
    pWin->get_ct_config()->autoSmartQuotes = true;
    pWin->get_tree_view().set_cursor_safe(pWin->get_tree_store().get_node_from_node_name("e"));
    CtTextView& text_view = pWin->get_text_view();
    auto pTextBuffer = text_view.get_buffer();

    // append a line with the text found by event-after following the press of a quote key
    auto after_key_press = [&](const guint keyval, const Glib::ustring& text) {
        pTextBuffer->insert(pTextBuffer->end(), _NL);
        const int offset = pTextBuffer->end().get_offset();
        pTextBuffer->insert(pTextBuffer->end(), text);
        pTextBuffer->place_cursor(pTextBuffer->end());
        GdkEvent* pEvent = gdk_event_new(GDK_KEY_PRESS);
        pEvent->key.keyval = keyval;
        text_view.for_event_after_key_press(pEvent, CtConst::RICH_TEXT_ID);
        gdk_event_free(pEvent);
        return std::string{pTextBuffer->get_iter_at_offset(offset).get_text(pTextBuffer->end())};
    };
    EXPECT_EQ("say “hello”", after_key_press(GDK_KEY_quotedbl, "say \"hello\""));
    EXPECT_EQ("‘hello’", after_key_press(GDK_KEY_apostrophe, "'hello'"));
    EXPECT_EQ("don't", after_key_press(GDK_KEY_apostrophe, "don't"));
    // closing quote not in the text (#471)
    EXPECT_EQ("say \"hello", after_key_press(GDK_KEY_quotedbl, "say \"hello"));
    EXPECT_EQ("'hello", after_key_press(GDK_KEY_apostrophe, "'hello"));

    // the text insertions queued idle callbacks that must run before the window is removed
    while (gtk_events_pending()) gtk_main_iteration();
}
#endif

} // namespace

class TestCtApp : public CtApp
{
public:
    TestCtApp(const std::vector<std::string>& vec_args,
              const bool test_save,
              const bool multi_node_only = false)
     : CtApp{"_test_read_write"}
     , _vec_args{vec_args}
     , _test_save{test_save}
     , _multi_node_only{multi_node_only}
    {
        _no_gui = true;
    }

    struct ExpectedTag {
        Glib::ustring text_slot;
        CtCurrAttributesMap attr_map;
        bool found{false};
    };

private:
    void on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& hint) final;
    void on_activate() final;

    void _run_test(const fs::path doc_filepath_from, const fs::path doc_filepath_to);
    void _assert_tree_data(CtMainWin* pWin, const bool after_mods);
    void _assert_node_text(CtTreeIter& ctTreeIter, const Glib::ustring& expectedText);
    void _process_rich_text_buffer(CtMainWin* pWin, std::list<ExpectedTag>& expectedTags, Glib::RefPtr<Gtk::TextBuffer> pTextBuffer);
    const std::vector<std::string>& _vec_args;
    const bool _test_save;
    const bool _multi_node_only;
};

void TestCtApp::on_activate()
{
    _on_startup();
    ASSERT_EQ(4, _vec_args.size());
    // NOTE: on windows/msys2 unit tests the passed arguments do not work so we end up here
    _run_test(_vec_args.at(1), _vec_args.at(3));
}

void TestCtApp::on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/)
{
    _on_startup();
    ASSERT_EQ(1, files.size());
    // NOTE: we use the trick of the [-t export_to_txt_dir] argument to pass the target file type
    _run_test(files.front()->get_path(), _export_to_txt_dir);
}

void TestCtApp::_run_test(const fs::path doc_filepath_from, const fs::path doc_filepath_to)
{
    const CtDocEncrypt docEncrypt_from = fs::get_doc_encrypt_from_file_ext(doc_filepath_from);
    const CtDocEncrypt docEncrypt_to = fs::get_doc_encrypt_from_file_ext(doc_filepath_to);

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    // tree empty
    ASSERT_FALSE(pWin->get_tree_store().get_iter_first());
    // load file
    ASSERT_TRUE(pWin->file_open(doc_filepath_from, ""/*node_to_focus*/, ""/*anchor_to_focus*/, docEncrypt_from != CtDocEncrypt::True ? "" : UT::testPassword));
    if (_multi_node_only) {
        assert_multi_node_selection(pWin);
        assert_txt_export_to_subfolders(pWin);
#if GTKMM_MAJOR_VERSION < 4
        assert_smart_quotes(pWin);
#endif
        pWin->force_exit() = true;
        remove_window(*pWin);
        return;
    }
    // do not check/walk the tree before calling the save_as to test that
    // even without visiting each node we save it all

    // save to temporary filepath
    fs::path tmp_dirpath = pWin->get_ct_tmp()->getHiddenDirPath("UT");
    fs::path tmp_filepath = tmp_dirpath / doc_filepath_to.filename();
    CtDocType doc_type = CtDocEncrypt::None == docEncrypt_to ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(tmp_filepath);
    pWin->file_save_as(tmp_filepath.string(),
                       doc_type,
                       docEncrypt_to != CtDocEncrypt::True ? "" : UT::testPasswordBis);

    // close this window/tree
    pWin->force_exit() = true;
    remove_window(*pWin);

    // new empty window/tree
    CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
    // tree empty
    ASSERT_FALSE(pWin2->get_tree_store().get_iter_first());
    // load file previously saved
    ASSERT_TRUE(pWin2->file_open(tmp_filepath, ""/*file*/, ""/*anchor*/, docEncrypt_to != CtDocEncrypt::True ? "" : UT::testPasswordBis));
    // check tree
    _assert_tree_data(pWin2, false/*after_mods*/);

    const CtStorageSyncPending* pCtStorageSyncPending = pWin2->get_ct_storage()->get_storage_sync_pending();
    {
        // edit node "e", buff
        CtTreeIter ctTreeIter = pWin2->get_tree_store().get_node_from_node_name("e");
        auto pTextBuffer = ctTreeIter.get_node_text_buffer();
        pTextBuffer->insert(pTextBuffer->end(), "after_mods");
        pWin2->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/, &ctTreeIter);
        const auto node_data_holder_id = ctTreeIter.get_node_id_data_holder();
        ASSERT_TRUE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data_holder_id).buff);
        ASSERT_TRUE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data_holder_id).is_update_of_existing);
        ASSERT_FALSE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data_holder_id).prop);
        ASSERT_FALSE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data_holder_id).hier);
    }
    {
        // edit node "d", prop
        CtTreeIter ctTreeIter = pWin2->get_tree_store().get_node_from_node_name("d");
        ctTreeIter.set_node_read_only(false);
        ctTreeIter.set_node_is_italic(true);
        ctTreeIter.set_node_is_underline(true);
        ctTreeIter.set_node_is_strikethrough(true);
        pWin2->update_window_save_needed(CtSaveNeededUpdType::npro, false/*new_machine_state*/, &ctTreeIter);
        const auto node_id = ctTreeIter.get_node_id();
        ASSERT_TRUE(pCtStorageSyncPending->nodes_to_write_dict.at(node_id).prop);
        ASSERT_TRUE(pCtStorageSyncPending->nodes_to_write_dict.at(node_id).is_update_of_existing);
        ASSERT_FALSE(pCtStorageSyncPending->nodes_to_write_dict.at(node_id).buff);
        ASSERT_FALSE(pCtStorageSyncPending->nodes_to_write_dict.at(node_id).hier);
    }
    {
        // move node "py" under "e"
        CtTreeIter ctTreeIter = pWin2->get_tree_store().get_node_from_node_name("py");
        CtTreeIter ctTreeIterNewParent = pWin2->get_tree_store().get_node_from_node_name("e");
        Gtk::TreeModel::iterator new_node_iter = pWin2->get_tree_store().get_store()->append(ctTreeIterNewParent->children());
        CtNodeData node_data;
        pWin2->get_tree_store().get_node_data(ctTreeIter, node_data, true/*loadTextBuffer*/);
        pWin2->get_tree_store().update_node_data(new_node_iter, node_data);
        pWin2->get_tree_store().get_store()->erase(ctTreeIter);
        CtTreeIter newCtTreeIter = pWin2->get_tree_store().to_ct_tree_iter(new_node_iter);
        newCtTreeIter.pending_edit_db_node_hier();
        ASSERT_TRUE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data.nodeId).hier);
        ASSERT_TRUE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data.nodeId).is_update_of_existing);
        ASSERT_FALSE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data.nodeId).prop);
        ASSERT_FALSE(pCtStorageSyncPending->nodes_to_write_dict.at(node_data.nodeId).buff);
    }
    {
        // remove node "html"
        CtTreeIter ctTreeIter = pWin2->get_tree_store().get_node_from_node_name("html");
        const auto node_id = ctTreeIter.get_node_id();
        pWin2->update_window_save_needed(CtSaveNeededUpdType::ndel, false/*new_machine_state*/, &ctTreeIter);
        pWin2->get_tree_store().get_store()->erase(ctTreeIter);
        ASSERT_TRUE(pCtStorageSyncPending->nodes_to_rm_set.count(node_id) > 0u);
    }
    // check tree
    _assert_tree_data(pWin2, true/*after_mods*/);

    // save
    ASSERT_TRUE(pWin2->file_save(false/*need_vacuum*/));

    // close this window/tree
    pWin2->force_exit() = true;
    remove_window(*pWin2);

    // new empty window/tree
    CtMainWin* pWin3 = _create_window(true/*start_hidden*/);
    // tree empty
    ASSERT_FALSE(pWin3->get_tree_store().get_iter_first());
    // load file previously saved
    ASSERT_TRUE(pWin3->file_open(tmp_filepath, ""/*file*/, ""/*anchor*/, docEncrypt_to != CtDocEncrypt::True ? "" : UT::testPasswordBis));
    // check tree
    _assert_tree_data(pWin3, true/*after_mods*/);

    // close this window/tree
    pWin3->force_exit() = true;
    remove_window(*pWin3);
}

void TestCtApp::_process_rich_text_buffer(CtMainWin* pWin, std::list<ExpectedTag>& expectedTags, Glib::RefPtr<Gtk::TextBuffer> pTextBuffer)
{
    CtTextIterUtil::SerializeFunc test_slot = [&expectedTags](Gtk::TextIter& start_iter,
                                                              Gtk::TextIter& end_iter,
                                                              CtCurrAttributesMap& curr_attributes,
                                                              CtListInfo*/*pCurrListInfo*/)
    {
        const Glib::ustring slot_text = start_iter.get_text(end_iter);
        for (auto& expTag : expectedTags) {
            if (slot_text.find(expTag.text_slot) != std::string::npos) {
                expTag.found = true;
                for (const auto& currPair : curr_attributes) {
                    if (expTag.attr_map.count(currPair.first) != 0) {
                        // we defined it
                        ASSERT_STREQ(expTag.attr_map[currPair.first].c_str(), currPair.second.c_str());
                    }
                    else {
                        // we haven't defined, expect empty!
                        ASSERT_STREQ("", currPair.second.c_str());
                    }
                }
                break;
            }
        }
    };
    CtTextIterUtil::generic_process_slot(pWin->get_ct_config(), 0, -1, pTextBuffer, test_slot);
}

void TestCtApp::_assert_node_text(CtTreeIter& ctTreeIter, const Glib::ustring& expectedText)
{
    const Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ctTreeIter.get_node_text_buffer();
    ASSERT_TRUE(static_cast<bool>(pTextBuffer));
    ASSERT_STREQ(expectedText.c_str(), pTextBuffer->get_text().c_str());
}

void TestCtApp::_assert_tree_data(CtMainWin* pWin, const bool after_mods)
{
    CtSummaryInfo summaryInfo{};
    pWin->get_tree_store().populate_summary_info(summaryInfo);
    ASSERT_EQ(4, summaryInfo.nodes_rich_text_num);
    ASSERT_EQ(1, summaryInfo.nodes_plain_text_num);
    if (after_mods) ASSERT_EQ(4, summaryInfo.nodes_code_num);
    else ASSERT_EQ(5, summaryInfo.nodes_code_num);
    ASSERT_EQ(1, summaryInfo.images_num);
    ASSERT_EQ(1, summaryInfo.embfile_num);
    ASSERT_EQ(1, summaryInfo.heavytables_num);
    ASSERT_EQ(1, summaryInfo.lighttables_num);
    ASSERT_EQ(1, summaryInfo.codeboxes_num);
    ASSERT_EQ(1, summaryInfo.anchors_num);
    ASSERT_EQ(1, summaryInfo.latexes_num);
    ASSERT_EQ(2, summaryInfo.nodes_shared_tot);
    ASSERT_EQ(1, summaryInfo.nodes_shared_groups);
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("йцукенгшщз");
        ASSERT_TRUE(ctTreeIter);
        ASSERT_STREQ("0", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_FALSE(ctTreeIter.get_node_is_bold());
        ASSERT_FALSE(ctTreeIter.get_node_read_only());
        ASSERT_FALSE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_FALSE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("йцукенгшщз", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("plain-text", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_TRUE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        const Glib::ustring expectedText{
            "ciao plain" _NL
            "йцукенгшщз"
        };
        _assert_node_text(ctTreeIter, expectedText);
    }
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("b");
        ASSERT_TRUE(ctTreeIter);
        // assert node properties
        ASSERT_STREQ("1", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_FALSE(ctTreeIter.get_node_is_bold());
        ASSERT_FALSE(ctTreeIter.get_node_read_only());
        ASSERT_FALSE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_FALSE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("custom-colors", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_TRUE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        // assert text
        const Glib::ustring expectedText{
            "ciao rich" _NL
            "fore" _NL
            "back" _NL
            "bold" _NL
            "italic" _NL
            "under" _NL
            "strike" _NL
            "h1" _NL
            "h2" _NL
            "h3" _NL
            "h4" _NL
            "h5" _NL
            "h6" _NL
            "small" _NL
            "asuper" _NL
            "asub" _NL
            "mono" _NL
        };
        _assert_node_text(ctTreeIter, expectedText);
        // assert rich text tags
        std::list<ExpectedTag> expectedTags = {
            ExpectedTag{
                .text_slot="ciao rich",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_JUSTIFICATION, CtConst::TAG_PROP_VAL_FILL}}},
            ExpectedTag{
                .text_slot="fore",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_FOREGROUND, "#ffff00000000"}}},
            ExpectedTag{
                .text_slot="back",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_BACKGROUND, "#e6e6e6e6fafa"}}},
            ExpectedTag{
                .text_slot="bold",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_WEIGHT, CtConst::TAG_PROP_VAL_HEAVY},
                                              {CtConst::TAG_JUSTIFICATION, CtConst::TAG_PROP_VAL_CENTER}}},
            ExpectedTag{
                .text_slot="italic",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_STYLE, CtConst::TAG_PROP_VAL_ITALIC}}},
            ExpectedTag{
                .text_slot="under",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_UNDERLINE, CtConst::TAG_PROP_VAL_SINGLE},
                                              {CtConst::TAG_JUSTIFICATION, CtConst::TAG_PROP_VAL_RIGHT}}},
            ExpectedTag{
                .text_slot="strike",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_STRIKETHROUGH, CtConst::TAG_PROP_VAL_TRUE}}},
            ExpectedTag{
                .text_slot="h1",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_H1}}},
            ExpectedTag{
                .text_slot="h2",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_H2}}},
            ExpectedTag{
                .text_slot="h3",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_H3}}},
            ExpectedTag{
                .text_slot="h4",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_H4}}},
            ExpectedTag{
                .text_slot="h5",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_H5}}},
            ExpectedTag{
                .text_slot="h6",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_H6}}},
            ExpectedTag{
                .text_slot="small",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_SMALL}}},
            ExpectedTag{
                .text_slot="super",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_SUP},
                                              {CtConst::TAG_INDENT, "1"}}},
            ExpectedTag{
                .text_slot="sub",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_SCALE, CtConst::TAG_PROP_VAL_SUB},
                                              {CtConst::TAG_INDENT, "2"}}},
            ExpectedTag{
                .text_slot="mono",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_FAMILY, CtConst::TAG_PROP_VAL_MONOSPACE}}},
        };
        _process_rich_text_buffer(pWin, expectedTags, ctTreeIter.get_node_text_buffer());
        for (auto& expTag : expectedTags) {
            ASSERT_TRUE(expTag.found);
        }
    }
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("c");
        ASSERT_TRUE(ctTreeIter);
        ASSERT_STREQ("1:0", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_FALSE(ctTreeIter.get_node_is_bold());
        ASSERT_FALSE(ctTreeIter.get_node_read_only());
        ASSERT_FALSE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_FALSE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("c", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_FALSE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        const Glib::ustring expectedText{
            "int main(int argc, char *argv[])" _NL
            "{" _NL
            "    return 0;" _NL
            "}" _NL
        };
        _assert_node_text(ctTreeIter, expectedText);
    }
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("sh");
        ASSERT_TRUE(ctTreeIter);
        ASSERT_STREQ("1:1", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_FALSE(ctTreeIter.get_node_is_bold());
        ASSERT_FALSE(ctTreeIter.get_node_read_only());
        ASSERT_TRUE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_TRUE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("sh", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_FALSE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        const Glib::ustring expectedText{
            "echo \"ciao!\""
        };
        _assert_node_text(ctTreeIter, expectedText);
    }
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("html");
        if (after_mods) {
            ASSERT_FALSE(ctTreeIter);
        }
        else {
            ASSERT_TRUE(ctTreeIter);
            ASSERT_STREQ("1:1:0", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
            ASSERT_FALSE(ctTreeIter.get_node_is_bold());
            ASSERT_FALSE(ctTreeIter.get_node_read_only());
            ASSERT_TRUE(ctTreeIter.get_node_is_excluded_from_search());
            ASSERT_FALSE(ctTreeIter.get_node_children_are_excluded_from_search());
            ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
            ASSERT_STREQ("", ctTreeIter.get_node_tags().c_str());
            ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
            ASSERT_STREQ("html", ctTreeIter.get_node_syntax_highlighting().c_str());
            ASSERT_FALSE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
            const Glib::ustring expectedText{
                "<head>" _NL
                "<title>NO</title>" _NL
                "</head>"
            };
            _assert_node_text(ctTreeIter, expectedText);
        }
    }
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("xml");
        ASSERT_TRUE(ctTreeIter);
        if (after_mods) ASSERT_STREQ("1:1:0", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        else ASSERT_STREQ("1:1:1", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_FALSE(ctTreeIter.get_node_is_bold());
        ASSERT_FALSE(ctTreeIter.get_node_read_only());
        ASSERT_FALSE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_TRUE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("xml", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_FALSE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        const Glib::ustring expectedText{
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
        };
        _assert_node_text(ctTreeIter, expectedText);
    }
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("py");
        ASSERT_TRUE(ctTreeIter);
        if (after_mods) ASSERT_STREQ("3:0", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        else ASSERT_STREQ("1:2", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_FALSE(ctTreeIter.get_node_is_bold());
        ASSERT_FALSE(ctTreeIter.get_node_read_only());
        ASSERT_FALSE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_FALSE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("python3", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_FALSE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        const Glib::ustring expectedText{
            "print(\"ciao!\")"
        };
        _assert_node_text(ctTreeIter, expectedText);
    }
    gint64 node_d_id{0};
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("d");
        ASSERT_TRUE(ctTreeIter);
        node_d_id = ctTreeIter.get_node_id();
        ASSERT_TRUE(node_d_id > 0);
        ASSERT_STREQ("2", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_TRUE(ctTreeIter.get_node_is_bold());
        if (after_mods) {
            ASSERT_TRUE(ctTreeIter.get_node_is_italic());
            ASSERT_TRUE(ctTreeIter.get_node_is_underline());
            ASSERT_TRUE(ctTreeIter.get_node_is_strikethrough());
        }
        else {
            ASSERT_FALSE(ctTreeIter.get_node_is_italic());
            ASSERT_FALSE(ctTreeIter.get_node_is_underline());
            ASSERT_FALSE(ctTreeIter.get_node_is_strikethrough());
        }
        if (after_mods) ASSERT_FALSE(ctTreeIter.get_node_read_only());
        else ASSERT_TRUE(ctTreeIter.get_node_read_only());
        ASSERT_FALSE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_FALSE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(45, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("ciao", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("#ff0000", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("custom-colors", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_FALSE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        const Glib::ustring expectedText{
            "second rich" _NL
        };
        _assert_node_text(ctTreeIter, expectedText);
    }
    {
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("e");
        ASSERT_TRUE(ctTreeIter);
        // assert node properties
        const gint64 node_e_id = ctTreeIter.get_node_id();
        ASSERT_TRUE(node_e_id > 0);
        const gint64 node_e_master_id = ctTreeIter.get_node_shared_master_id();
        ASSERT_TRUE(node_e_master_id > 0); // the first in the tree is the non master
        ASSERT_STREQ("3", pWin->get_tree_store().get_path(ctTreeIter).to_string().c_str());
        ASSERT_FALSE(ctTreeIter.get_node_is_bold());
        ASSERT_FALSE(ctTreeIter.get_node_read_only());
        ASSERT_FALSE(ctTreeIter.get_node_is_excluded_from_search());
        ASSERT_FALSE(ctTreeIter.get_node_children_are_excluded_from_search());
        ASSERT_EQ(0, ctTreeIter.get_node_custom_icon_id());
        ASSERT_STREQ("", ctTreeIter.get_node_tags().c_str());
        ASSERT_STREQ("", ctTreeIter.get_node_foreground().c_str());
        ASSERT_STREQ("custom-colors", ctTreeIter.get_node_syntax_highlighting().c_str());
        ASSERT_FALSE(pWin->get_tree_store().is_node_bookmarked(ctTreeIter.get_node_id()));
        // assert text
        Glib::ustring expectedText{
            "anchored widgets:" _NL
            _NL
            "codebox:" _NL
            _NL
            _NL
            "anchor:" _NL
            _NL
            _NL
            "table:" _NL
            " " _NL
            _NL
            "image:" _NL
            _NL
            _NL
            "embedded file:" _NL
            _NL
            _NL
            "latex equation:" _NL
            _NL
            _NL
            "link to web ansa.it" _NL
            "link to node ‘d’" _NL
            "link to node ‘e’ + anchor" _NL
            "link to folder /etc" _NL
            "link to file /etc/fstab" _NL
        };
        if (after_mods) {
            expectedText += "after_mods";
        }
        _assert_node_text(ctTreeIter, expectedText);
        // assert rich text tags
        std::list<ExpectedTag> expectedTags = {
            ExpectedTag{
                .text_slot="link to web ansa.it",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_LINK, "webs http://www.ansa.it"}}},
            ExpectedTag{
                .text_slot="link to node ‘d’",
                .attr_map=CtCurrAttributesMap{{
                    CtConst::TAG_LINK,
                    std::string{"node "} + std::to_string(node_d_id)
                }}},
            ExpectedTag{
                .text_slot="link to node ‘e’ + anchor",
                .attr_map=CtCurrAttributesMap{{
                    CtConst::TAG_LINK,
                    std::string{"node "} + std::to_string(node_e_master_id) + " йцукенгшщз"
                }}},
            ExpectedTag{
                .text_slot="link to folder /etc",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_LINK, "fold L2V0Yw=="}}},
            ExpectedTag{
                .text_slot="link to file /etc/fstab",
                .attr_map=CtCurrAttributesMap{{CtConst::TAG_LINK, "file L2V0Yy9mc3RhYg=="}}},
        };
        _process_rich_text_buffer(pWin, expectedTags, ctTreeIter.get_node_text_buffer());
        for (auto& expTag : expectedTags) {
            ASSERT_TRUE(expTag.found);
        }
        // assert anchored widgets
        std::list<CtAnchoredWidget*> anchoredWidgets = ctTreeIter.get_anchored_widgets();
        ASSERT_EQ(7, anchoredWidgets.size());
        for (CtAnchoredWidget* pAnchWidget : anchoredWidgets) {
            switch (pAnchWidget->get_type()) {
                case CtAnchWidgType::CodeBox: {
                    ASSERT_EQ(28, pAnchWidget->getOffset());
                    ASSERT_STREQ(CtConst::TAG_PROP_VAL_LEFT, pAnchWidget->getJustification().c_str());
                    auto pCodebox = dynamic_cast<CtCodebox*>(pAnchWidget);
                    ASSERT_TRUE(pCodebox);
                    ASSERT_STREQ(
                        "def test_function:" _NL
                        "    print \"hi there йцукенгшщз\"",
                        pCodebox->get_text_content().c_str());
                    ASSERT_STREQ("python", pCodebox->get_syntax_highlighting().c_str());
                    ASSERT_TRUE(pCodebox->get_width_in_pixels());
                    ASSERT_EQ(297,  pCodebox->get_frame_width());
                    ASSERT_EQ(50,  pCodebox->get_frame_height());
                    ASSERT_TRUE(pCodebox->get_highlight_brackets());
                    ASSERT_FALSE(pCodebox->get_show_line_numbers());
                } break;
                case CtAnchWidgType::TableHeavy: {
                    ASSERT_EQ(49, pAnchWidget->getOffset());
                    ASSERT_STREQ(CtConst::TAG_PROP_VAL_LEFT, pAnchWidget->getJustification().c_str());
                    auto pTable = dynamic_cast<CtTableHeavy*>(pAnchWidget);
                    ASSERT_TRUE(pTable);
                    ASSERT_EQ(60, pTable->get_col_width_default());
                    const CtTableColWidths expected_column_widths{105, 75};
                    const CtTableColWidths actual_column_widths = pTable->get_col_widths();
                    ASSERT_EQ(expected_column_widths.size(), actual_column_widths.size());
                    for (size_t i = 0; i < expected_column_widths.size(); ++i) {
                        ASSERT_EQ(expected_column_widths.at(i), actual_column_widths.at(i));
                    }
                    std::vector<std::vector<Glib::ustring>> rows;
                    pTable->write_strings_matrix(rows);
                    // three rows
                    ASSERT_EQ(3, rows.size());
                    // two columns
                    ASSERT_EQ(2, rows.at(0).size());
                    ASSERT_STREQ("h1", rows.at(0).at(0).c_str());
                    ASSERT_STREQ("h2", rows.at(0).at(1).c_str());
                    ASSERT_STREQ("йцукенгшщз", rows.at(1).at(0).c_str());
                    ASSERT_STREQ("2", rows.at(1).at(1).c_str());
                    ASSERT_STREQ("3", rows.at(2).at(0).c_str());
                    ASSERT_STREQ("4", rows.at(2).at(1).c_str());
                } break;
                case CtAnchWidgType::TableLight: {
                    ASSERT_EQ(51, pAnchWidget->getOffset());
                    ASSERT_STREQ(CtConst::TAG_PROP_VAL_LEFT, pAnchWidget->getJustification().c_str());
                    auto pTable = dynamic_cast<CtTableLight*>(pAnchWidget);
                    ASSERT_TRUE(pTable);
                    ASSERT_EQ(60, pTable->get_col_width_default());
                    const CtTableColWidths expected_column_widths{105, 75};
                    const CtTableColWidths actual_column_widths = pTable->get_col_widths();
                    ASSERT_EQ(expected_column_widths.size(), actual_column_widths.size());
                    for (size_t i = 0; i < expected_column_widths.size(); ++i) {
                        ASSERT_EQ(expected_column_widths.at(i), actual_column_widths.at(i));
                    }
                    std::vector<std::vector<Glib::ustring>> rows;
                    pTable->write_strings_matrix(rows);
                    // three rows
                    ASSERT_EQ(3, rows.size());
                    // two columns
                    ASSERT_EQ(2, rows.at(0).size());
                    ASSERT_STREQ("h1", rows.at(0).at(0).c_str());
                    ASSERT_STREQ("h2", rows.at(0).at(1).c_str());
                    ASSERT_STREQ("йцукенгшщз", rows.at(1).at(0).c_str());
                    ASSERT_STREQ("2", rows.at(1).at(1).c_str());
                    ASSERT_STREQ("3", rows.at(2).at(0).c_str());
                    ASSERT_STREQ("4", rows.at(2).at(1).c_str());
                } break;
                case CtAnchWidgType::ImagePng: {
                    ASSERT_EQ(61, pAnchWidget->getOffset());
                    ASSERT_STREQ(CtConst::TAG_PROP_VAL_LEFT, pAnchWidget->getJustification().c_str());
                    auto pImagePng = dynamic_cast<CtImagePng*>(pAnchWidget);
                    ASSERT_TRUE(pImagePng);
                    ASSERT_STREQ("webs http://www.ansa.it", pImagePng->get_link().c_str());
                    static const std::string embedded_png = Glib::Base64::decode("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");
                    const auto actual_png = pImagePng->get_raw_blob();
                    const bool matches_expected_png = pngs_have_same_pixels(embedded_png, actual_png);
                    if (!matches_expected_png) {
                        static const std::string embedded_png_new_enc = Glib::Base64::decode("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");
                        ASSERT_TRUE(pngs_have_same_pixels(embedded_png_new_enc, actual_png));
                    }
                } break;
                case CtAnchWidgType::ImageAnchor: {
                    ASSERT_EQ(39, pAnchWidget->getOffset());
                    ASSERT_STREQ(CtConst::TAG_PROP_VAL_LEFT, pAnchWidget->getJustification().c_str());
                    auto pImageAnchor = dynamic_cast<CtImageAnchor*>(pAnchWidget);
                    ASSERT_TRUE(pImageAnchor);
                    ASSERT_STREQ("йцукенгшщз", pImageAnchor->get_anchor_name().c_str());
                } break;
                case CtAnchWidgType::ImageEmbFile: {
                    ASSERT_EQ(79, pAnchWidget->getOffset());
                    ASSERT_STREQ(CtConst::TAG_PROP_VAL_LEFT, pAnchWidget->getJustification().c_str());
                    auto pImageEmbFile = dynamic_cast<CtImageEmbFile*>(pAnchWidget);
                    ASSERT_TRUE(pImageEmbFile);
                    ASSERT_STREQ("йцукенгшщз.txt", pImageEmbFile->get_file_name().c_str());
                    static const std::string embedded_file = Glib::Base64::decode("0LnRhtGD0LrQtdC90LPRiNGJ0LcK");
                    const auto rawBlobSize = pImageEmbFile->get_raw_blob().size();
                    if (0 == rawBlobSize) {
                        const fs::path& embFilePath = pImageEmbFile->get_pathLastMultiFile();
                        ASSERT_TRUE(fs::is_regular_file(embFilePath));
                        std::string embFileContent = Glib::file_get_contents(embFilePath.string());
                        ASSERT_EQ(embedded_file.size(), embFileContent.size());
                        ASSERT_EQ(embedded_file, embFileContent);
                    }
                    else {
                        ASSERT_EQ(embedded_file.size(), pImageEmbFile->get_raw_blob().size());
                        ASSERT_EQ(embedded_file, pImageEmbFile->get_raw_blob());
                        ASSERT_EQ(1565442560, pImageEmbFile->get_time());
                    }
                } break;
                case CtAnchWidgType::ImageLatex: {
                    ASSERT_EQ(98, pAnchWidget->getOffset());
                    ASSERT_STREQ(CtConst::TAG_PROP_VAL_LEFT, pAnchWidget->getJustification().c_str());
                    auto pImageLatex = dynamic_cast<CtImageLatex*>(pAnchWidget);
                    ASSERT_TRUE(pImageLatex);
                    ASSERT_STREQ("\\documentclass{article}\n"
                                 "\\pagestyle{empty}\n"
                                 "\\begin{document}\n"
                                 "$a^2+b^2=c^2$\n"
                                 "\\end{document}", pImageLatex->get_latex_text().c_str());
                } break;
                default: break;
            }
        }
    }
}

class ReadWriteMultipleParametersTests : public ::testing::TestWithParam<std::tuple<std::string, std::string, bool>>
{
};

TEST_P(ReadWriteMultipleParametersTests, ChecksReadWrite)
{
    const std::string in_doc_path = std::get<0>(GetParam());
    const std::string out_doc_path = std::get<1>(GetParam());
    const bool test_save = std::get<2>(GetParam());
    const std::vector<std::string> vec_args{"cherrytree", in_doc_path, "-t", out_doc_path};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtApp testCtApp{vec_args, test_save};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);
}

INSTANTIATE_TEST_CASE_P(
        ReadWriteTests,
        ReadWriteMultipleParametersTests,
        ::testing::Values(
                std::make_tuple(UT::testCtbDocPath, UT::testCtdDocPath, true/*test_save*/),
                std::make_tuple(UT::testCtbDocPath, UT::testCtxDocPath, true/*test_save*/),
                std::make_tuple(UT::testCtbDocPath, UT::testCtzDocPath, true/*test_save*/),
                std::make_tuple(UT::testCtbDocPath, UT::testMultiFilePath, true/*test_save*/),
                //
                std::make_tuple(UT::testCtdDocPath, UT::testCtbDocPath, true/*test_save*/),
                std::make_tuple(UT::testCtdDocPath, UT::testCtxDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtdDocPath, UT::testCtzDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtdDocPath, UT::testMultiFilePath, false/*test_save*/),
                //
                std::make_tuple(UT::testMultiFilePath, UT::testCtbDocPath, false/*test_save*/),
                std::make_tuple(UT::testMultiFilePath, UT::testCtdDocPath, false/*test_save*/),
                std::make_tuple(UT::testMultiFilePath, UT::testCtxDocPath, false/*test_save*/),
                std::make_tuple(UT::testMultiFilePath, UT::testCtzDocPath, false/*test_save*/),
                //
                std::make_tuple(UT::testCtxDocPath, UT::testCtbDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtxDocPath, UT::testCtdDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtxDocPath, UT::testCtzDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtxDocPath, UT::testMultiFilePath, false/*test_save*/),
                //
                std::make_tuple(UT::testCtzDocPath, UT::testCtbDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtzDocPath, UT::testCtdDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtzDocPath, UT::testCtxDocPath, false/*test_save*/),
                std::make_tuple(UT::testCtzDocPath, UT::testMultiFilePath, false/*test_save*/))
);

TEST(ReadWriteTests, MultiNodeSelectionAndMovement)
{
    const std::vector<std::string> vec_args{"cherrytree", UT::testCtbDocPath, "-t", UT::testCtbDocPath};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtApp testCtApp{vec_args, false/*test_save*/, true/*multi_node_only*/};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);
}

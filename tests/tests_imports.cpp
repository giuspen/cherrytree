/*
 * tests_imports.cpp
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

#include "ct_imports.h"
#include "ct_parser.h"
#include "ct_config.h"
#include "ct_filesystem.h"
#include "tests_common.h"

#include <glibmm.h>
#include <functional>
#include <map>
#include <stdexcept>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace {

const std::string tomboyEmptyTagNote{R"(<?xml version="1.0" encoding="utf-8"?>
<note version="0.3">
  <title>Harmless Meeting Note</title>
  <tags>
    <tag></tag>
  </tags>
  <text>
    <note-content version="0.1">This is a normal looking note.</note-content>
  </text>
</note>
)"};

struct ScopedFileCleanup
{
  explicit ScopedFileCleanup(const fs::path& path) : filePath{path} {}

    ~ScopedFileCleanup() {
        if (fs::exists(filePath)) {
            fs::remove(filePath);
        }
    }

    fs::path filePath;
};

} // namespace

TEST(ImportsGroup, TomboyEmptyTagDoesNotCrash)
{
    Glib::init();

    fs::path notePath = fs::path{UT::unitTestsDataDir} / "crash_empty_tag.note";
    ScopedFileCleanup scopedCleanup{notePath};

    Glib::file_set_contents(notePath.string(), tomboyEmptyTagNote);

    CtTomboyImport importer{CtConfig::GetCtConfig()};
    std::unique_ptr<CtImportedNode> importedNode;
    ASSERT_NO_FATAL_FAILURE(importedNode = importer.import_file(notePath));

    if (importedNode) {
      ASSERT_STREQ("Harmless Meeting Note", importedNode->node_name.c_str());
    }
}

TEST(ImportsGroup, HtmlImageFileProtocolAndTraversalBlocked)
{
    Glib::init();

    // 1. Test clipboard paste scenario (_local_dir is empty)
    // Local files (file:// or plain local paths) must NOT be embedded.
    CtHtml2Xml parserClipboard{CtConfig::GetCtConfig()};
    const std::string htmlClipboard = "<html><body>"
                                      "<img src=\"file:///" + UT::testImagePng + "\">"
                                      "<img src=\"" + UT::testImagePng + "\">"
                                      "</body></html>";
    parserClipboard.feed(htmlClipboard);
    EXPECT_EQ(parserClipboard.to_string().find("encoded_png"), std::string::npos);

    // 2. Test import scenario with path traversal outside _local_dir
    const fs::path subDir = fs::path{UT::unitTestsDataDir} / "sub_test_dir";
    CtHtml2Xml parserTraversal{CtConfig::GetCtConfig()};
    parserTraversal.set_local_dir(subDir.string());
    // ../testimage.png traverses outside _local_dir, absolute path is also rejected
    const std::string htmlTraversal = "<html><body>"
                                      "<img src=\"../testimage.png\">"
                                      "<img src=\"" + UT::testImagePng + "\">"
                                      "</body></html>";
    parserTraversal.feed(htmlTraversal);
    EXPECT_EQ(parserTraversal.to_string().find("encoded_png"), std::string::npos);
}

namespace {

// A folder of its own, deleted at the end
class ImportsFolderTest : public ::testing::Test
{
protected:
    void SetUp() override {
        Glib::init();
        g_autofree gchar* pDir = g_dir_make_tmp("ct_imports_XXXXXX", nullptr);
        ASSERT_TRUE(pDir);
        _folder = pDir;
    }
    void TearDown() override { fs::remove_all(_folder); }
    void write(const std::string& name, const std::string& text) {
        const fs::path path = _folder / name;
        g_mkdir_with_parents(path.parent_path().c_str(), 0755);
        Glib::file_set_contents(path.string(), text);
    }
    fs::path _folder;
};

} // namespace

TEST_F(ImportsFolderTest, HtmlWithTooLargeFontSize)
{
    write("pages/good.html", "<html><body><p>good</p></body></html>");
    write("pages/large.html", "<html><body><p style=\"font-size: 99999999999px\">large</p></body></html>");
    CtHtmlImport importer{CtConfig::GetCtConfig()};
    std::unique_ptr<CtImportedNode> pNode;
    ASSERT_NO_THROW(pNode = CtImports::traverse_dir(_folder / "pages", &importer));
    ASSERT_TRUE(pNode);
    EXPECT_EQ(2u, pNode->children.size());
}

#if !defined(_WIN32)
TEST_F(ImportsFolderTest, FolderWithLinks)
{
    write("links/one.md", "one");
    write("links/sub/two.md", "two");
    write("other/three.md", "three");
    const auto f_link = [&](const char* target, const char* link) {
        return 0 == symlink((_folder / target).c_str(), (_folder / link).c_str());
    };
    if (not f_link("links", "links/sub/loop1")) GTEST_SKIP() << "no links to folders here";
    ASSERT_TRUE(f_link("links", "links/sub/loop2"));
    ASSERT_TRUE(f_link("links/sub", "links/sub/loop3"));
    ASSERT_TRUE(f_link("other", "links/other1"));
    ASSERT_TRUE(f_link("other", "links/other2"));

    // Without an end the number of files doubles in each folder: this stops it
    struct Importer : public CtMDImport {
        using CtMDImport::CtMDImport;
        std::unique_ptr<CtImportedNode> import_file(const fs::path& file) override {
            if (++files[file.filename().string()] > 100) throw std::runtime_error("no end");
            return CtMDImport::import_file(file);
        }
        std::map<std::string, int> files;
    } importer{CtConfig::GetCtConfig()};
    std::unique_ptr<CtImportedNode> pNode;
    ASSERT_NO_THROW(pNode = CtImports::traverse_dir(_folder / "links", &importer));
    ASSERT_TRUE(pNode);
    // The links to a folder that is not a parent work
    EXPECT_EQ((std::map<std::string, int>{{"one.md", 1}, {"two.md", 1}, {"three.md", 2}}), importer.files);
}
#endif

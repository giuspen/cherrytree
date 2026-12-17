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

TEST(ImportsGroup, PlainTextExplicitEncoding)
{
    g_autoptr(GError) error = nullptr;
    g_autofree gchar* tempDir = g_dir_make_tmp("cherrytree-encoding-XXXXXX", &error);
    ASSERT_NE(tempDir, nullptr) << (error ? error->message : "");
    const fs::path filePath = fs::path{tempDir} / "input.txt";
    Glib::file_set_contents(filePath.string(), std::string{"caf\xE9", 4});

    CtPlainTextImport importer{CtConfig::GetCtConfig()};
    importer.set_encoding("WINDOWS-1252");
    auto node = importer.import_file(filePath);
    ASSERT_NE(node, nullptr);
    const std::string xml = CT_XML_STRING(node->xml_content->write_to_string());
    EXPECT_NE(xml.find("caf\xC3\xA9"), std::string::npos);

    importer.set_encoding("UTF-8");
    EXPECT_THROW(importer.import_file(filePath), std::runtime_error);
    Glib::file_set_contents(filePath.string(), std::string{"caf\xC3\xA9"});
    auto utf8Node = importer.import_file(filePath);
    ASSERT_NE(utf8Node, nullptr);
    const std::string utf8Xml = CT_XML_STRING(utf8Node->xml_content->write_to_string());
    EXPECT_NE(utf8Xml.find("caf\xC3\xA9"), std::string::npos);
    importer.set_encoding("WINDOWS-1252");
    auto overriddenNode = importer.import_file(filePath);
    ASSERT_NE(overriddenNode, nullptr);
    const std::string overriddenXml = CT_XML_STRING(overriddenNode->xml_content->write_to_string());
    EXPECT_NE(overriddenXml.find("caf\xC3\x83\xC2\xA9"), std::string::npos);
    EXPECT_TRUE(fs::remove(filePath));
    EXPECT_EQ(0, g_rmdir(tempDir));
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

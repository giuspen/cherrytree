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


TEST(ImportsGroup, HtmlWhitespaceCollapsing)
{
    Glib::init();

    auto parse_html = [](const std::string& html) {
        CtHtml2Xml parser{CtConfig::GetCtConfig()};
        parser.feed(html);
        return parser.to_string().raw();
    };

    // Multiple spaces, tabs, and newlines inside/across inline tags collapse to a single space
    const std::string inlineXml = parse_html(
        "<html><body>"
        "<p>\n  <span>A</span>  <span>B</span>\t\t<b>C </b><i> D</i>\n  E   F\n</p>"
        "</body></html>");
    EXPECT_EQ(inlineXml.find("  "), std::string::npos) << inlineXml;
    EXPECT_NE(inlineXml.find(">A B <"), std::string::npos) << inlineXml;
    EXPECT_NE(inlineXml.find(">C <"), std::string::npos) << inlineXml;
    EXPECT_NE(inlineXml.find(">D<"), std::string::npos) << inlineXml;
    EXPECT_NE(inlineXml.find("> E F\n<"), std::string::npos) << inlineXml;

    // Indented lists must not emit spaces before bullets or extra spaces between wrapped words
    const std::string listXml = parse_html(
        "<html><body>"
        "<ul>\n"
        "  <li><span>First</span>\n    <span>item</span></li>\n"
        "  <li>  Second   item  </li>\n"
        "</ul>"
        "</body></html>");
    EXPECT_EQ(listXml.find("  "), std::string::npos);
    EXPECT_NE(listXml.find("First item\n"), std::string::npos);
    EXPECT_NE(listXml.find("Second item\n"), std::string::npos);

    // Non-breaking spaces (&nbsp;) are preserved as multiple spaces
    const std::string nbspXml = parse_html("<html><body><p>A&nbsp;&nbsp;B</p></body></html>");
    EXPECT_NE(nbspXml.find(">A  B\n<"), std::string::npos);

    // <pre> and CSS white-space: pre preserve indentation and whitespace verbatim
    const std::string preXml = parse_html("<html><body><pre>  a   b\n  c</pre></body></html>");
    EXPECT_NE(preXml.find(">  a   b\n  c<"), std::string::npos);

    const std::string vscodeXml = parse_html(
        "<html><body>"
        "<div style=\"white-space: pre;\">"
        "<div><span>    </span><span>if (x) {</span></div>"
        "<div><span>        </span><span>return 1;</span></div>"
        "</div>"
        "</body></html>");
    EXPECT_NE(vscodeXml.find(">    if (x) {\n        return 1;\n\n<"), std::string::npos) << vscodeXml;

    // Space before <a> must not be absorbed into the link slot
    const std::string linkXml = parse_html("<html><body><p>Hello <a href=\"https://example.com\">link</a> world</p></body></html>");
    EXPECT_NE(linkXml.find(">Hello <"), std::string::npos);
    EXPECT_NE(linkXml.find(">link<"), std::string::npos);
    EXPECT_NE(linkXml.find("> world\n<"), std::string::npos);

    // Table cells collapse HTML whitespace and preserve &nbsp;
    const std::string tableXml = parse_html(
        "<html><body><table><tr>"
        "<td>\n  <p>Cell   one\n    text</p>\n</td>"
        "<td>A&nbsp;&nbsp;B</td>"
        "</tr></table></body></html>");
    EXPECT_NE(tableXml.find(">Cell one text<"), std::string::npos) << tableXml;
    EXPECT_NE(tableXml.find(">A  B<"), std::string::npos) << tableXml;
}

namespace {

/// One line for every element of the imported document: "attributes|text"
std::string import_markdown(const std::string& markdown)
{
    CtMDParser parser{CtConfig::GetCtConfig()};
    parser.feed(markdown);
    std::string result;
    for (xmlpp::Node* pNode : parser.doc().root_node()->get_first_child("slot")->get_children()) {
        auto pElement = static_cast<xmlpp::Element*>(pNode);
        const xmlpp::TextNode* pText = CT_XML_GET_CHILD_TEXT(pElement);
        if (pElement->get_name() == "rich_text") {
            if (not pText) continue;
            for (const char* pName : {"scale", "weight", "style", "strikethrough", "family", "link"}) {
                const std::string value = pElement->get_attribute_value(pName);
                if (not value.empty()) result += value + "|";
            }
            result += pText->get_content();
        }
        else {
            result += "<" + std::string(pElement->get_name()) + " " + std::string(pElement->get_attribute_value("char_offset"));
            for (xmlpp::Node* pRow : pElement->get_children("row")) {
                result += " /";
                for (xmlpp::Node* pCell : pRow->get_children("cell")) {
                    const xmlpp::TextNode* pCellText = CT_XML_GET_CHILD_TEXT(static_cast<xmlpp::Element*>(pCell));
                    result += " " + (pCellText ? std::string(pCellText->get_content()) : "");
                }
            }
            if (pElement->get_name() == "codebox") {
                result += " " + std::string(pElement->get_attribute_value("syntax_highlighting"));
                result += ":" + (pText ? std::string(pText->get_content()) : "");
            }
            result += ">";
        }
    }
    return result;
}

} // namespace

TEST(ImportsGroup, MarkdownKeepsTheText)
{
    Glib::init();

    for (const std::string text : {
        "It's an all-consuming sensation, destroying every coherent thought.\n\nIt is a long-overgrown pathway.\n",
        "And vice-versa, the text goes on",
        "A * that is alone, 2*3 and 4 * 5",
        "One - two - three",
        "The snake_case_name and __init",
        "[ ] and [note] and [text] (more)",
        "a < b and c > d",
        "`not closed",
        "**not closed\n\nNext paragraph",
        "a | b",
        "C:\\Users\\name",
        "",
    }) {
        EXPECT_EQ(text, import_markdown(text));
    }
}

TEST(ImportsGroup, MarkdownStyles)
{
    Glib::init();

    EXPECT_EQ("a italic|b c", import_markdown("a *b* c"));
    EXPECT_EQ("(italic|like this)", import_markdown("(*like this*)"));
    EXPECT_EQ("heavy|a heavy|italic|bheavy| c", import_markdown("**a *b* c**"));
    EXPECT_EQ("heavy|italic|a", import_markdown("***a***"));
    EXPECT_EQ("heavy|a true|b", import_markdown("__a__ ~~b~~"));
    EXPECT_EQ("heavy|two\nlines", import_markdown("**two\nlines**"));
    EXPECT_EQ("monospace|a*b* *c*", import_markdown("`a*b*` \\*c\\*"));
    EXPECT_EQ("h1|One\nh4|Four\nh2|Two\n", import_markdown("# One #\n#### Four\nTwo\n---\n"));
    EXPECT_EQ("heavy|webs https://a.b/c_(d)|x", import_markdown("**[x](https://a.b/c_(d) \"title\")**"));
    EXPECT_EQ("webs https://a.b|https://a.b", import_markdown("<https://a.b>"));
    EXPECT_EQ("photo (missing.png) end", import_markdown("![photo](missing.png) end"));
}

TEST(ImportsGroup, MarkdownLists)
{
    Glib::init();

    const CtConfig* const pCtConfig = CtConfig::GetCtConfig();
    const std::string bullet0 = pCtConfig->charsListbul[0];
    const std::string bullet1 = pCtConfig->charsListbul[1];
    EXPECT_EQ(bullet0 + " one\n   " + bullet1 + " two\n     more\n" + bullet0 + " heavy|three\n\nend",
              import_markdown("* one\n  * two\n    more\n* **three**\n\nend"));
    EXPECT_EQ("1. one\n   " + bullet1 + " two\n2. three", import_markdown("1. one\n   - two\n2. three"));
    EXPECT_EQ(std::string(pCtConfig->charsTodo[0]) + " one\n" + std::string(pCtConfig->charsTodo[1]) + " two",
              import_markdown("- [ ] one\n- [x] two"));
    // only 1. / 1) may interrupt a paragraph
    EXPECT_EQ("in year\n1984. was great", import_markdown("in year\n1984. was great"));
    EXPECT_EQ("3. third\n4. fourth", import_markdown("3. third\n4. fourth"));
}

TEST(ImportsGroup, MarkdownWidgets)
{
    Glib::init();

    const CtConfig* const pCtConfig = CtConfig::GetCtConfig();
    const std::string bullet0 = pCtConfig->charsListbul[0];

    // the offsets are in characters, not in bytes
    EXPECT_EQ("però\n<codebox 5 cpp:int a;\n\n  int b;>\nend", import_markdown("però\n```cpp\nint a;\n\n  int b;\n```\nend"));
    // leading blank lines inside fenced code blocks are preserved
    EXPECT_EQ("<codebox 0 py:\nprint(1)>\nend", import_markdown("```py\n\nprint(1)\n```\nend"));
    // unclosed fenced code block does not gain a trailing newline from the final document newline
    EXPECT_EQ("<codebox 0 :not closed>", import_markdown("~~~\nnot closed"));
    EXPECT_EQ("<codebox 0 :not closed>\n", import_markdown("~~~\nnot closed\n"));
    // indented code starting with fence characters stays indented monospace code
    EXPECT_EQ("monospace|    ```sh\nmonospace|    echo hi", import_markdown("    ```sh\n    echo hi"));
    // fenced code block starting on a list item line strips the marker indentation
    EXPECT_EQ(bullet0 + " <codebox 2 cpp:int x;>\n" + bullet0 + " after",
              import_markdown("- ```cpp\n  int x;\n  ```\n- after"));
    // the header is the last row
    EXPECT_EQ("<table 0 / 1 2|3 / 4  / a b>\n\nend",
              import_markdown("| a | b |\n|---|:-:|\n| 1 | 2\\|3 |\n| 4 |\n\nend"));
    // table offset after multi-byte UTF-8 text is counted in characters
    EXPECT_EQ("caffè\n<table 6 / 1 / a>", import_markdown("caffè\n| a |\n|---|\n| 1 |"));
}

TEST(ImportsGroup, DocBuilderClosesTagBeforeTable)
{
    Glib::init();

    CtDocumentBuilder builder{CtConfig::GetCtConfig()};
    builder.add_weight_tag(CtConst::TAG_PROP_VAL_HEAVY, "head");
    builder.add_table({{"H"}, {"C"}});
    builder.add_text("tail");

    std::vector<std::string> childNames;
    std::string tableOffset;
    for (xmlpp::Node* pNode : builder.root_node()->get_first_child("slot")->get_children()) {
        auto pElement = static_cast<xmlpp::Element*>(pNode);
        if (pElement->get_name() == "rich_text" and not CT_XML_GET_CHILD_TEXT(pElement)) continue;
        childNames.push_back(pElement->get_name());
        if (pElement->get_name() == "table") tableOffset = pElement->get_attribute_value("char_offset");
    }
    EXPECT_EQ((std::vector<std::string>{"rich_text", "table", "rich_text"}), childNames);
    EXPECT_EQ("4", tableOffset);
}

TEST(ImportsGroup, HtmlNestedLists)
{
    Glib::init();

    const CtConfig* const pCtConfig = CtConfig::GetCtConfig();
    const std::string bullet0 = pCtConfig->charsListbul[0];
    const std::string bullet1 = pCtConfig->charsListbul[1];
    const std::string bullet2 = pCtConfig->charsListbul[2];
    auto parse_html = [](const std::string& html) {
        xmlpp::Document doc;
        CtHtml2Xml parser{CtConfig::GetCtConfig()};
        parser.set_outter_xml_doc(&doc);
        parser.feed("<html><body>" + html + "</body></html>");
        std::string text;
        for (xmlpp::Node* pNode : doc.get_root_node()->get_first_child("slot")->get_children()) {
            auto pElement = static_cast<xmlpp::Element*>(pNode);
            for (xmlpp::Node* pRow : pElement->get_children("row")) {
                for (xmlpp::Node* pCell : pRow->get_children("cell")) {
                    if (auto pText = CT_XML_GET_CHILD_TEXT(static_cast<xmlpp::Element*>(pCell))) text += "|" + pText->get_content();
                }
            }
            if (auto pText = CT_XML_GET_CHILD_TEXT(pElement)) text += pText->get_content();
        }
        return text;
    };

    EXPECT_EQ(bullet0 + " item 1\n" +
              bullet0 + " item 2\n" +
              "   " + bullet1 + " nested 1\n" +
              "      " + bullet2 + " deep\n" +
              "   " + bullet1 + " nested 2\n" +
              bullet0 + " item 3\n\nend\n",
              parse_html("<ul>\n<li>item 1</li>\n<li>item 2<ul>\n<li>nested 1<ul><li>deep</li></ul></li>\n<li>nested 2</li>\n</ul></li>\n"
                         "<li>item 3</li>\n</ul>\n<p>end</p>"));
    // every list has its own type and numbers
    EXPECT_EQ("1. one\n   1. a\n   2. b\n2. two\n   " + bullet1 + " c\n3. three\n",
              parse_html("<ol><li>one<ol><li>a</li><li>b</li></ol></li><li>two<ul><li>c</li></ul></li><li>three</li></ol>"));
    EXPECT_EQ("3. three\n4. four\n", parse_html("<ol start=\"3\"><li>three</li><li>four</li></ol>"));
    EXPECT_EQ("1. one\n2. two\n", parse_html("<ol start><li>one</li><li>two</li></ol>"));
    EXPECT_EQ("1. one\n2. two\n", parse_html("<ol start=\"abc\"><li>one</li><li>two</li></ol>"));
    EXPECT_EQ("-1. neg\n0. zero\n", parse_html("<ol start=\"-1\"><li>neg</li><li>zero</li></ol>"));
    // mismatched closing tag does not pop the wrong list type
    EXPECT_EQ("1. one\n2. two\n", parse_html("<ol><li>one</li></ul><li>two</li></ol>"));
    // no empty lines between the items
    EXPECT_EQ("text\n1. one\n2. two\n", parse_html("text<ol><li><p>one</p></li><li><p>two</p></li></ol>"));
    // in a table cell
    EXPECT_EQ("|a|1. one\n   " + bullet1 + " two\n2. three\n",
              parse_html("<table><tr><td>a</td><td><ol><li>one<ul><li>two</li></ul></li><li>three</li></ol></td></tr></table>"));
    // unclosed cell list inside a table does not leak into the outer list
    EXPECT_EQ("1. one|a|" + bullet0 + " cell\n2. two\n",
              parse_html("<ol><li>one<table><tr><td>a</td><td><ul><li>cell</table></li><li>two</li></ol>"));
}

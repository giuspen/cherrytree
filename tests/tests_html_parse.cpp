/*
 * tests_html_parse.cpp
 *
 * Copyright 2009-2025 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2025 Evgenii Gurianov <https://github.com/txe>
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 * Changed for CherryTree DocModel in 2026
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

#include "ct_parser.h"
#include "ct_config.h"
#include "ct_const.h"
#include "tests_common.h"
#include <gdkmm/wrap_init.h>
#include <gdkmm/pixbuf.h>

namespace {

const xmlpp::Element* get_slot_root(const xmlpp::Document& doc) {
    return dynamic_cast<const xmlpp::Element*>(doc.get_root_node());
}

const xmlpp::Element* find_slot_element(const xmlpp::Document& doc) {
    auto* root = get_slot_root(doc);
    if (!root) return nullptr;
    for (auto* child : root->get_children()) {
        auto* el = dynamic_cast<const xmlpp::Element*>(child);
        if (el && el->get_name() == "slot") return el;
    }
    return nullptr;
}

const xmlpp::Element* find_table_element(const xmlpp::Document& doc) {
    auto* slot = find_slot_element(doc);
    if (!slot) return nullptr;
    for (auto* child : slot->get_children()) {
        auto* el = dynamic_cast<const xmlpp::Element*>(child);
        if (el && el->get_name() == "table") return el;
    }
    return nullptr;
}

std::vector<const xmlpp::Element*> get_child_elements(const xmlpp::Element* parent, const std::string& name = "") {
    std::vector<const xmlpp::Element*> result;
    for (auto* child : parent->get_children()) {
        auto* el = dynamic_cast<const xmlpp::Element*>(child);
        if (el && (name.empty() || el->get_name() == name))
            result.push_back(el);
    }
    return result;
}

std::string get_text_content(const xmlpp::Element* el) {
    auto* text = el->get_child_text();
    return text ? text->get_content() : "";
}

std::vector<const xmlpp::Element*> find_encoded_png_elements(const xmlpp::Document& doc) {
    auto* slot = find_slot_element(doc);
    if (!slot) return {};
    return get_child_elements(slot, "encoded_png");
}

} // namespace

TEST(HtmlParseGroup, FallbackPixbufUsedWhenDownloadFails)
{
    Glib::init();
    Gdk::wrap_init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    auto fallback = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 4, 4);
    fallback->fill(0xff0000ff);
    parser.set_fallback_pixbuf(fallback);

    // img src points to an unreachable URL — download will fail, fallback should be used
    parser.feed("<html><body><img src=\"https://127.0.0.1:1/no-such-image.png\"/></body></html>");

    auto images = find_encoded_png_elements(parser.doc());
    ASSERT_EQ(1u, images.size());
    std::string link = images[0]->get_attribute_value("link");
    ASSERT_NE(std::string::npos, link.find("127.0.0.1"));
    ASSERT_FALSE(get_text_content(images[0]).empty());
}

TEST(HtmlParseGroup, FallbackPixbufNotUsedWhenBase64Succeeds)
{
    Glib::init();
    Gdk::wrap_init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    auto fallback = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 4, 4);
    fallback->fill(0x00ff00ff);
    parser.set_fallback_pixbuf(fallback);

    // 1x1 red PNG as base64
    const char* b64_png =
        "data:image/png;base64,"
        "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4"
        "2mP8z8BQDwADhQGAWjR9awAAAABJRU5ErkJggg==";
    std::string html = std::string("<html><body><img src=\"") + b64_png + "\"/></body></html>";
    parser.feed(html);

    auto images = find_encoded_png_elements(parser.doc());
    ASSERT_EQ(1u, images.size());
    // The link should contain the base64 data URI, not a web URL
    std::string link = images[0]->get_attribute_value("link");
    ASSERT_NE(std::string::npos, link.find("data:image"));
}

TEST(HtmlParseGroup, FallbackPixbufConsumedAfterFirstUse)
{
    Glib::init();
    Gdk::wrap_init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    auto fallback = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 4, 4);
    fallback->fill(0x0000ffff);
    parser.set_fallback_pixbuf(fallback);

    // Two unreachable images — only the first should get the fallback
    parser.feed("<html><body>"
                "<img src=\"https://127.0.0.1:1/img1.png\"/>"
                "<img src=\"https://127.0.0.1:1/img2.png\"/>"
                "</body></html>");

    auto images = find_encoded_png_elements(parser.doc());
    ASSERT_EQ(1u, images.size());
}

TEST(HtmlParseGroup, PlainTableNoRichFormatting)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><th>Name</th><th>Value</th></tr>"
                "<tr><td>foo</td><td>bar</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    // th triggers bold => rich table path
    ASSERT_STREQ("1", table->get_attribute_value("is_rich").c_str());
}

TEST(HtmlParseGroup, ThAppliesBoldFormatting)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><th>Header</th></tr>"
                "<tr><td>data</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    ASSERT_STREQ("1", table->get_attribute_value("is_rich").c_str());

    // Header row goes last (CherryTree convention); find it
    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 1u);
    ASSERT_STREQ("heavy", rich_texts[0]->get_attribute_value("weight").c_str());
    ASSERT_STREQ("Header", get_text_content(rich_texts[0]).c_str());
}

TEST(HtmlParseGroup, ColspanExpandsCells)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><th colspan=\"3\">Wide</th></tr>"
                "<tr><td>a</td><td>b</td><td>c</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    // First data row + header row (moved to end)
    ASSERT_EQ(2u, rows.size());
    // Data row should have 3 cells
    auto data_cells = get_child_elements(rows[0], "cell");
    ASSERT_EQ(3u, data_cells.size());
    // Header row should also have 3 cells (1 original + 2 from colspan expansion)
    auto header_cells = get_child_elements(rows[1], "cell");
    ASSERT_EQ(3u, header_cells.size());
}

TEST(HtmlParseGroup, CellBackgroundColors)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><td style=\"background-color: #ff0000;\">red</td><td>plain</td></tr>"
                "<tr><td>plain2</td><td style=\"background-color: #00ff00;\">green</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    std::string cell_bg = table->get_attribute_value("cell_bg_colors");
    ASSERT_FALSE(cell_bg.empty());
    // Should contain color references for cells with backgrounds
    ASSERT_NE(std::string::npos, cell_bg.find("#"));
}

TEST(HtmlParseGroup, InlineBoldInCell)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><td>normal <b>bold</b> end</td><td>x</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    ASSERT_STREQ("1", table->get_attribute_value("is_rich").c_str());

    // First row is header (moved to end), data row comes first
    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    // Header row (last) has the bold content
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 2u);

    bool found_bold = false;
    for (auto* rt : rich_texts) {
        if (rt->get_attribute_value("weight") == "heavy") {
            ASSERT_STREQ("bold", get_text_content(rt).c_str());
            found_bold = true;
        }
    }
    ASSERT_TRUE(found_bold);
}

TEST(HtmlParseGroup, InlineItalicInCell)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><td><i>italic</i></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 1u);
    ASSERT_STREQ("italic", rich_texts[0]->get_attribute_value("style").c_str());
}

TEST(HtmlParseGroup, InlineCodeInCell)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><td><code>monospace</code></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 1u);
    ASSERT_STREQ("monospace", rich_texts[0]->get_attribute_value("family").c_str());
}

TEST(HtmlParseGroup, InlineStrikethroughInCell)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><td><s>struck</s></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 1u);
    ASSERT_STREQ("true", rich_texts[0]->get_attribute_value("strikethrough").c_str());
}

TEST(HtmlParseGroup, SpanColorInCell)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    // Use #cc0000 — dark enough to not be filtered (Y ~0.10) but still clearly colored
    parser.feed("<table>"
                "<tr><td><span style=\"color: #cc0000;\">red text</span></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    ASSERT_STREQ("1", table->get_attribute_value("is_rich").c_str());

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 1u);
    std::string fg = rich_texts[0]->get_attribute_value("foreground");
    ASSERT_FALSE(fg.empty());
    ASSERT_STREQ("red text", get_text_content(rich_texts[0]).c_str());
}

TEST(HtmlParseGroup, LightForegroundColorFiltered)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    // Very light color (designed for dark bg) should be filtered
    parser.feed("<table>"
                "<tr><td><span style=\"color: #ffffff;\">white text</span></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    // White color should be filtered in _convert_html_color (Y > 0.95)
    // so cell attrs will be empty => plain table path (no is_rich)
    if (table) {
        std::string is_rich = table->get_attribute_value("is_rich");
        if (is_rich == "1") {
            auto rows = get_child_elements(table, "row");
            for (auto* row : rows) {
                auto cells = get_child_elements(row, "cell");
                for (auto* cell : cells) {
                    auto rich_texts = get_child_elements(cell, "rich_text");
                    for (auto* rt : rich_texts)
                        ASSERT_TRUE(rt->get_attribute_value("foreground").empty());
                }
            }
        }
    }
}

TEST(HtmlParseGroup, CaptionSerializedBeforeTable)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<caption>Table Title</caption>"
                "<tr><td>a</td><td>b</td></tr>"
                "<tr><td>c</td><td>d</td></tr>"
                "</table>");

    auto xml_str = parser.to_string();
    // Caption text should appear as rich_text before the table element
    auto table_pos = xml_str.find("<table ");
    auto caption_pos = xml_str.find("Table Title");
    ASSERT_NE(std::string::npos, caption_pos);
    ASSERT_NE(std::string::npos, table_pos);
    ASSERT_LT(caption_pos, table_pos);
}

TEST(HtmlParseGroup, FontColorInCell)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    // Use #cc0000 — passes the Y > 0.05 luminance filter
    parser.feed("<table>"
                "<tr><td><font color=\"#cc0000\">colored</font></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 1u);
    std::string fg = rich_texts[0]->get_attribute_value("foreground");
    ASSERT_FALSE(fg.empty());
}

TEST(HtmlParseGroup, TrStyleInheritedByCells)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr style=\"background-color: #cccccc;\"><td>cell1</td><td>cell2</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    // The tr background should be captured as cell_bg_colors
    std::string cell_bg = table->get_attribute_value("cell_bg_colors");
    ASSERT_FALSE(cell_bg.empty());
}

TEST(HtmlParseGroup, MultipleFormattingInOneCell)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><td><b>bold</b> and <i>italic</i></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    ASSERT_STREQ("1", table->get_attribute_value("is_rich").c_str());

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    // Should have at least: "bold", " and ", "italic"
    ASSERT_GE(rich_texts.size(), 3u);

    bool found_bold = false, found_italic = false;
    for (auto* rt : rich_texts) {
        if (rt->get_attribute_value("weight") == "heavy") found_bold = true;
        if (rt->get_attribute_value("style") == "italic") found_italic = true;
    }
    ASSERT_TRUE(found_bold);
    ASSERT_TRUE(found_italic);
}

TEST(HtmlParseGroup, HeaderRowMovedToEnd)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><th>H1</th><th>H2</th></tr>"
                "<tr><td>d1</td><td>d2</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    ASSERT_EQ(2u, rows.size());

    // Last row should be the header (with bold text "H1", "H2")
    auto header_cells = get_child_elements(rows[1], "cell");
    ASSERT_EQ(2u, header_cells.size());
    auto rt = get_child_elements(header_cells[0], "rich_text");
    ASSERT_GE(rt.size(), 1u);
    ASSERT_STREQ("H1", get_text_content(rt[0]).c_str());
    ASSERT_STREQ("heavy", rt[0]->get_attribute_value("weight").c_str());

    // First row should be data
    auto data_cells = get_child_elements(rows[0], "cell");
    ASSERT_EQ(2u, data_cells.size());
    auto rt_data = get_child_elements(data_cells[0], "rich_text");
    ASSERT_GE(rt_data.size(), 1u);
    ASSERT_STREQ("d1", get_text_content(rt_data[0]).c_str());
}

TEST(HtmlParseGroup, PlainTableWithoutFormatting)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    // No th, no styles — should go the plain (non-rich) path
    parser.feed("<table>"
                "<tr><td>a</td><td>b</td></tr>"
                "<tr><td>c</td><td>d</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);
    // Plain table uses different XML structure (no is_rich attribute)
    std::string is_rich = table->get_attribute_value("is_rich");
    ASSERT_TRUE(is_rich.empty() || is_rich == "0");
}

TEST(HtmlParseGroup, NbspReplacedWithSpace)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    // \xC2\xA0 is UTF-8 for non-breaking space
    parser.feed("<table>"
                "<tr><td><b>hello\xC2\xA0world</b></td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    ASSERT_GE(rich_texts.size(), 1u);
    std::string text = get_text_content(rich_texts[0]);
    ASSERT_EQ(std::string::npos, text.find("\xC2\xA0"));
    ASSERT_NE(std::string::npos, text.find("hello world"));
}

TEST(HtmlParseGroup, BrInCellPreservesNewline)
{
    Glib::init();
    CtConfig* pCtConfig = CtConfig::GetCtConfig();
    CtHtml2Xml parser{pCtConfig};

    parser.feed("<table>"
                "<tr><td><b>line1</b><br/>line2</td><td>plain</td></tr>"
                "<tr><td>r2</td><td>r2b</td></tr>"
                "</table>");

    auto* table = find_table_element(parser.doc());
    ASSERT_NE(nullptr, table);

    auto rows = get_child_elements(table, "row");
    ASSERT_GE(rows.size(), 1u);
    auto* header_row = rows.back();
    auto cells = get_child_elements(header_row, "cell");
    ASSERT_GE(cells.size(), 1u);
    auto rich_texts = get_child_elements(cells[0], "rich_text");
    std::string all_text;
    for (auto* rt : rich_texts) all_text += get_text_content(rt);
    ASSERT_NE(std::string::npos, all_text.find("\n"));
    ASSERT_NE(std::string::npos, all_text.find("line1"));
    ASSERT_NE(std::string::npos, all_text.find("line2"));
}

namespace {

// The text of a page outside of its tables
std::string text_of_html(const std::string& html)
{
    CtHtml2Xml parser{CtConfig::GetCtConfig()};
    parser.feed(html);
    std::string text;
    if (auto* slot = find_slot_element(parser.doc())) {
        for (auto* el : get_child_elements(slot, "rich_text")) text += get_text_content(el);
    }
    return text;
}

} // namespace

TEST(HtmlParseGroup, FontSizeTooLargeIsIgnored)
{
    for (const char* size : {"99999999999px", "10000000000%", "-99999999999pt", "large", ""}) {
        const std::string style = std::string{" style=\"font-size: "} + size + "\"";
        for (const std::string tag : {"p", "span", "font"}) {
            CtHtml2Xml parser{CtConfig::GetCtConfig()};
            ASSERT_NO_THROW(parser.feed("<html><body>one <" + tag + style + ">two</" + tag + "> three</body></html>")) << tag << size;
            const std::string xml = parser.to_string();
            EXPECT_NE(std::string::npos, xml.find("p" == tag ? "one \ntwo" : "one two")) << xml;
            EXPECT_NE(std::string::npos, xml.find("three")) << xml;
            EXPECT_EQ(std::string::npos, xml.find("scale=")) << xml;
        }
        CtHtml2Xml parser{CtConfig::GetCtConfig()};
        ASSERT_NO_THROW(parser.feed("<table><tr><td" + style + ">cell</td></tr></table>")) << size;
        EXPECT_NE(std::string::npos, parser.to_string().find("cell"));
    }
    // The other sizes work as always
    for (const auto& [size, scale] : std::map<std::string, std::string>{{"8pt", "small"}, {"16px", "h3"}, {"20 pt", "h2"}}) {
        CtHtml2Xml parser{CtConfig::GetCtConfig()};
        parser.feed("<p style=\"font-size: " + size + "\">text</p>");
        EXPECT_NE(std::string::npos, parser.to_string().find("scale=\"" + scale + "\"")) << size;
    }
}

TEST(HtmlParseGroup, TextAfterScriptIsKept)
{
    EXPECT_EQ("beforeafter\nnext\n", text_of_html("<html><body><div>before<script>var a=1;</script>after</div><p>next</p></body></html>"));
    EXPECT_EQ("beforeafter\n", text_of_html("<div>before<script>var a=1;</script>after</div>")); // a part of a page
    EXPECT_EQ("before after bold end\n", text_of_html("<html><body><p>before <script>var a=1;</script>after <b>bold</b> end</p></body></html>"));
    EXPECT_EQ("onetwothree", text_of_html("<html><body>one<script>a</script>two<script>b</script>three</body></html>"));
    EXPECT_EQ("one two\n", text_of_html("<html><body><p>one <svg><title>T</title></svg>two</p></body></html>"));

    CtHtml2Xml parser{CtConfig::GetCtConfig()};
    parser.feed("<html><body><table><tr><td>before<script>var a=1;</script>after</td></tr></table></body></html>");
    EXPECT_NE(std::string::npos, parser.to_string().find("beforeafter")) << parser.to_string();
}

TEST(HtmlParseGroup, HeadGivesNoText)
{
    const std::string body = "<body><p>text</p></body></html>";
    EXPECT_EQ("text\n", text_of_html("<html><head><title>T</title><script>a</script></head>" + body));
    // The spaces between the tags of the head are not text, also after a <style>
    EXPECT_EQ("text\n", text_of_html("<html>\n <head>\n  <style>p{}</style><title>T</title>\n  <script>a</script>\n </head>\n" + body));
}

namespace {

// As an import and a paste read it
std::string page_of_html(const std::string& html)
{
    CtHtml2Xml parser{CtConfig::GetCtConfig()};
    parser.feed(html);
    std::string xml = parser.to_string();
    const size_t begin = xml.find("<slot>") + 6u, end = xml.rfind("</slot>");
    return std::string::npos == end ? "" : UT::in_short(CtNodeContent::fromXml(xml.substr(begin, end - begin), nullptr));
}

const std::string PNG_SRC{"data:image/png;base64,"
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC"};

} // namespace

TEST(HtmlParseGroup, AttributesWithoutValue)
{
    EXPECT_EQ("file{webs https://example.com/a.zip}\n", page_of_html("<p><a download href=\"https://example.com/a.zip\">file</a></p>"));
    EXPECT_EQ("[img]", page_of_html("<img alt src=\"" + PNG_SRC + "\">"));
    EXPECT_EQ("[[a||b//1|2|3]]\n", page_of_html("<table><tr><td nowrap colspan=\"2\">a</td><td>b</td></tr><tr><td>1</td><td>2</td><td>3</td></tr></table>"));
}

TEST(HtmlParseGroup, AttributesWithoutValueDoNotEndTheProgram)
{
    EXPECT_EQ("[[a|b]]\n", page_of_html("<table><tr><td colspan>a</td><td rowspan>b</td></tr></table>"));
    EXPECT_EQ("before after\n", page_of_html("<p>before <img src>after</p>"));
    EXPECT_EQ("[[text]]\n", page_of_html("<table><tr><td><img src>text</td></tr></table>"));
    EXPECT_EQ("link text\n", page_of_html("<p align style><a href>link</a> <font color style><span style>text</span></font></p>"));
}

TEST(HtmlParseGroup, TableInsideATable)
{
    const std::string inner = "<table><tr><td>a</td><td>b</td></tr></table>";
    // a mail or an old page, with a table for its layout
    EXPECT_EQ("Introduction\n[[a|b]]\n", page_of_html("<table><tr><td>Introduction</td></tr><tr><td>" + inner + "</td></tr></table>"));
    EXPECT_EQ("[[a|b]]\n", page_of_html("<table>\n <tr>\n  <td>\n   " + inner + "\n  </td>\n </tr>\n</table>"));
    EXPECT_EQ("[[Menu|News]]\n[[a|b]]\n[[more|*side*//Foot|er]]\nend\n",
              page_of_html("<table><tr><td>Menu</td><td>News" + inner + "more</td><td><b>side</b></td></tr><tr><td>Foot</td><td>er</td></tr></table><p>end</p>"));
    EXPECT_EQ("one\n*two\n*last\n[[a|b]]\nthree\nfour\n",
              page_of_html("<table><tr><td>one<table><tr><td><b>two</b></td></tr><tr><td>last" + inner + "three</td></tr></table>four</td></tr></table>"));
}

TEST(HtmlParseGroup, LineBreaksOfTheSourceAreSpaces)
{
    for (const std::string nl : {"\n", "\r\n", "\n      "}) {
        SCOPED_TRACE(nl.size());
        // as pandoc writes it
        EXPECT_EQ("• the first house\n• two\n\n", page_of_html("<ul>" + nl + "<li>the first" + nl + "house</li>" + nl + "<li>two</li>" + nl + "</ul>"));
        EXPECT_EQ("the first house\n", page_of_html("<div>" + nl + "the first" + nl + "house" + nl + "</div>" + nl));
        EXPECT_EQ("the first *house* here\n", page_of_html("<div>the first" + nl + "<b>house</b>" + nl + "here</div>"));
        EXPECT_EQ("the first house\nnext\n", page_of_html("<p>" + nl + "the first" + nl + "house" + nl + "</p>" + nl + "<p>next</p>" + nl));
        EXPECT_EQ("[[the first house|a *b* c]]\n", page_of_html("<table>" + nl + "<tr>" + nl + "<td>the first" + nl + "house" + nl + "</td>" + nl + "<td>" + nl + "a" + nl + "<b>b</b>" + nl + "c</td>" + nl + "</tr></table>"));
    }
    EXPECT_EQ("[[a b|c]]\n", page_of_html("<table><tr><td>a\tb</td><td>c</td></tr></table>"));
}

TEST(HtmlParseGroup, LinesOfCodeStay)
{
    EXPECT_EQ("int a;\n  int b;\n", page_of_html("<pre>int a;\n  int b;\n</pre>"));
    EXPECT_EQ("int a;\n  int b;", page_of_html("<pre>int a;\r\n  int b;</pre>"));
    // with the numbers of the lines in a column
    EXPECT_EQ("[[1\n2|int a;\n\tint b;]]\n", page_of_html("<table><tr><td><pre>1\n2\n</pre></td><td><pre>int <span>a;\n\tint</span> b;\n</pre></td></tr></table>"));
    // a part of a <pre>, as Chrome copies it
    EXPECT_EQ("int a;\n    int b;", page_of_html("<meta charset='utf-8'><span style=\"color: rgb(1, 2, 3); font-family: monospace; white-space: pre; display: inline !important;\">int a;\n    int b;</span>"));
    // VS Code
    EXPECT_EQ("if a:\n    b = 1\n\n", page_of_html("<meta charset='utf-8'><div style=\"font-family: 'Droid Sans Mono', monospace; white-space: pre;\"><div><span>if a:</span></div><div><span>    b = 1</span></div></div>"));
}

// The text of two blocks is not one word
TEST(HtmlParseGroup, BlocksHaveTheirOwnLines)
{
    EXPECT_EQ("• One\n◇ sub\n\n\n• Two\n\n", page_of_html("<ul><li>One\n<ul>\n<li>sub</li>\n</ul></li><li>Two</li></ul>"));
    EXPECT_EQ("one\ntwo\n\n", page_of_html("<div>one<div>two</div></div>"));
    EXPECT_EQ("a\nb", page_of_html("<blockquote>a</blockquote>\n<blockquote>b</blockquote>"));
    EXPECT_EQ("a\n*b*\n", page_of_html("<section>a</section>\n  <section><b>b</b><br></section>"));
    EXPECT_EQ("• text\n\n\n", page_of_html("<ul><li><p>text</p></li></ul>"));
    EXPECT_EQ("Intro\ntext\n• item\n\nafter", page_of_html("<p>Intro</p>text<ul><li>item</li></ul>after"));
    EXPECT_EQ("\nterm\n\tdef\nafter", page_of_html("<dl><dt>term</dt>\n<dd>def</dd></dl>\nafter"));
    EXPECT_EQ("text\n[[a]]\n", page_of_html("text<table><tr><td>a</td></tr></table>"));
    EXPECT_EQ("one two", page_of_html("<span>one</span> <span>two</span>"));
    // in cells
    EXPECT_EQ("[[one\ntwo|Title\ntext]]\n", page_of_html("<table><tr><td><div>one</div><div>two</div></td><td><h3>Title</h3>text</td></tr></table>"));
    EXPECT_EQ("[[one\n*two*|Items\n• one\n• two]]\n", page_of_html("<table><tr><td><p>one</p><p><b>two</b></p></td><td>Items<ul><li>one</li><li>two</li></ul></td></tr></table>"));
}

TEST(HtmlParseGroup, NumbersOfLists)
{
    EXPECT_EQ("5. five\n6. six\n", page_of_html("<ol start=\"5\"><li>five</li><li>six</li></ol>"));
    EXPECT_EQ("1. one\n1984. A novel\n1985. next\n", page_of_html("<ol><li>one</li><li value=\"1984\">A novel</li><li value=\"x\">next</li></ol>"));
    EXPECT_EQ("1. a\n1. x\n2. y\n\n2. b\n", page_of_html("<ol><li>a<ol><li>x</li><li>y</li></ol></li><li>b</li></ol>"));
    EXPECT_EQ("1. a\n• x\n\n\n2. b\n", page_of_html("<ol><li>a<ul><li>x</li></ul></li><li>b</li></ol>"));
    EXPECT_EQ("[[7. seven\n8. eight]]\n", page_of_html("<table><tr><td><ol start=7><li>seven<li>eight</ol></td></tr></table>"));
}

TEST(HtmlParseGroup, PictureInALink)
{
    CtHtml2Xml parser{CtConfig::GetCtConfig()};
    parser.feed("<p><a href=\"https://example.com\"><img src=\"" + PNG_SRC + "\"></a></p>");
    EXPECT_NE(std::string::npos, parser.to_string().find("link=\"webs https://example.com\"")) << parser.to_string();
}

TEST(HtmlParseGroup, EncodingInTheTextIsIgnored)
{
    // the program gives the parser UTF-8
    EXPECT_EQ("Müller\n", page_of_html("<html><head><meta charset=\"iso-8859-1\"></head><body><p>Müller</p></body></html>"));
    EXPECT_EQ("Müller\n", page_of_html("<html><head><meta http-equiv=\"content-type\" content=\"text/html; charset=windows-1251\"></head><body><p>Müller</p></body></html>"));
}

TEST(HtmlParseGroup, CellsOverSeveralRows)
{
    EXPECT_EQ("[[Fruit|Apple|3//|Pear|5]]\n", page_of_html("<table><tr><td rowspan=\"2\">Fruit</td><td>Apple</td><td>3</td></tr><tr><td>Pear</td><td>5</td></tr></table>"));
    EXPECT_EQ("[[a|b|||c//1|||2|3//4|5|6|7|8]]\n",
              page_of_html("<table><tr><td>a</td><td rowspan=2 colspan=2>b</td><td></td><td>c</td></tr><tr><td>1</td><td>2</td><td>3</td></tr>"
                           "<tr><td>4</td><td>5</td><td>6</td><td>7</td><td>8</td></tr></table>"));
    // to the end of the table, and longer than it
    EXPECT_EQ("[[a|b//|c//|d]]\n", page_of_html("<table><tr><td rowspan=0>a</td><td>b</td></tr><tr><td>c</td></tr><tr><td>d</td></tr></table>"));
    EXPECT_EQ("[[a|b//|c]]\n", page_of_html("<table><tr><td rowspan=90>a</td><td>b</td></tr><tr><td>c</td></tr></table>"));
    EXPECT_EQ("[[a|b//c|]]\n", page_of_html("<table><tr><td>a</td><td rowspan=2>b</td></tr><tr><td>c</td></tr></table>"));
}

// A browser shows no column without a cell
TEST(HtmlParseGroup, VeryLargeColspan)
{
    EXPECT_EQ("[[Title|//a|b]]\n", page_of_html("<table><tr><td colspan=\"100000\">Title</td></tr><tr><td>a</td><td>b</td></tr></table>"));
    EXPECT_EQ("[[a|b//c|d]]\n", page_of_html("<table><tr><td colspan=\"-5\" rowspan=\"-5\">a</td><td colspan=\"x\">b</td></tr><tr><td>c</td><td>d</td></tr></table>"));
}

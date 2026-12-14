/*
 * tests_clipboard.cpp
 *
 * Copyright 2009-2021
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

#include "ct_clipboard.h"
#include "tests_common.h"

TEST(ClipboardGroup, ms_clip_encode_html_body)
{
    const std::string fragment = "<p>Example &amp; caf\xc3\xa9</p>";
    const std::string document = "<!doctype html><html><head></head><body>" + fragment + "</body></html>";
    const auto encoded = Win32HtmlFormat{}.encode(document);
    const auto start = encoded.find("<!--StartFragment-->");
    const auto end = encoded.find("<!--EndFragment-->");
    ASSERT_NE(std::string::npos, start);
    ASSERT_NE(std::string::npos, end);
    const auto fragment_start = start + std::string{"<!--StartFragment-->"}.size();
    ASSERT_GE(end, fragment_start);
    EXPECT_EQ(fragment, encoded.substr(fragment_start, end - fragment_start));
    const auto offset = [&encoded](const std::string& field) {
        const auto pos = encoded.find(field);
        return pos == std::string::npos ? std::string::npos : std::stoul(encoded.substr(pos + field.size(), 9));
    };
    EXPECT_EQ(fragment_start, offset("StartFragment:"));
    EXPECT_EQ(end, offset("EndFragment:"));
    EXPECT_EQ(encoded.find("<BODY>"), encoded.rfind("<BODY>"));
    EXPECT_EQ(std::string::npos, encoded.find("<body>"));
    EXPECT_EQ(std::string::npos, encoded.find("</body>"));

    const auto encoded_fragment = Win32HtmlFormat{}.encode(fragment);
    EXPECT_NE(std::string::npos, encoded_fragment.find("<!--StartFragment-->" + fragment + "<!--EndFragment-->"));
}

TEST(ClipboardGroup, ms_clip_convert)
{
// this test is for WIN32 and doesn't work on TRAVIS
#if (defined(_WIN32) && !defined(_TRAVIS))
    std::string inputClip_path{Glib::build_filename(UT::unitTestsDataDir, "clipboard_ms_input.txt")};
    std::string resultClip_path{Glib::build_filename(UT::unitTestsDataDir, "clipboard_ms_result.txt")};
    std::string inputClip = Glib::file_get_contents(inputClip_path);
    std::string resultClip = Glib::file_get_contents(resultClip_path);
    std::string converted = Win32HtmlFormat().convert_from_ms_clipboard(inputClip);

    ASSERT_FALSE(inputClip.empty());
    ASSERT_FALSE(resultClip.empty());
    ASSERT_STREQ(resultClip.c_str(), converted.c_str());

    std::string html = "<html></html>";
    std::string converted_2 = Win32HtmlFormat().convert_from_ms_clipboard(html);
    ASSERT_STREQ(html.c_str(), converted_2.c_str());

    const std::string clipboard_with_source =
        "Version:1.0\r\nStartHTML:-1\r\nEndHTML:-1\r\n"
        "SourceURL:https://www.gndown.com/7358.html\r\n"
        "<html></html>";
    std::string source_url;
    Win32HtmlFormat().convert_from_ms_clipboard(clipboard_with_source, &source_url);
    ASSERT_STREQ("https://www.gndown.com/7358.html", source_url.c_str());
#endif
}

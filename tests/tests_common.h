/*
 * tests_common.h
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

#pragma once

#include "gtest/gtest.h"
#include "gmock/gmock.h"
#include "config.h"

#include <string>
#include <list>
#include <glib/gstdio.h>
#include <glibmm/miscutils.h>
#include "ct_node_content.h"

#define _NL "\n"

namespace UT {

const std::string unitTestsDataDir{Glib::build_filename(_CMAKE_SOURCE_DIR, "tests", "data_данные")};
const std::string ctzInputPath{Glib::build_filename(unitTestsDataDir, "7zr.ctz")};
const std::string ctxInputPath{Glib::build_filename(unitTestsDataDir, "7zr.ctx")};
const std::string testCtbDocPath{Glib::build_filename(unitTestsDataDir, "test_документ.ctb")};
const std::string testCtdDocPath{Glib::build_filename(unitTestsDataDir, "test_документ.ctd")};
const std::string testRichTableDocPath{Glib::build_filename(unitTestsDataDir, "test_rich_table.ctdx")};
const std::string testCtxDocPath{Glib::build_filename(unitTestsDataDir, "test_документ.ctx")};
const std::string testCtzDocPath{Glib::build_filename(unitTestsDataDir, "test_документ.ctz")};
const std::string testMultiFilePath{Glib::build_filename(unitTestsDataDir, "test_папка")};
const std::string testMultiFileSourCherry{Glib::build_filename(unitTestsDataDir, "SourCherry")};
const std::string testBomUtf8Path{Glib::build_filename(unitTestsDataDir, "bom_utf8.txt")};
const std::string testBomUtf32BEPath{Glib::build_filename(unitTestsDataDir, "bom_utf32be.txt")};
const std::string testBomUtf32LEPath{Glib::build_filename(unitTestsDataDir, "bom_utf32le.txt")};
const std::string testBomUtf16BEPath{Glib::build_filename(unitTestsDataDir, "bom_utf16be.txt")};
const std::string testBomUtf16LEPath{Glib::build_filename(unitTestsDataDir, "bom_utf16le.txt")};
const gchar testPassword[]{"7zr"};
const gchar testPasswordBis[]{"7zr2"};
const std::string testImagePng{Glib::build_filename(unitTestsDataDir, "testimage.png")};
const std::string testImageJpg{Glib::build_filename(unitTestsDataDir, "testimage.jpg")};
const std::string testImageBmp{Glib::build_filename(unitTestsDataDir, "testimage.bmp")};
const std::string testImageGif{Glib::build_filename(unitTestsDataDir, "testimage.gif")};
const std::string testImageWebp{Glib::build_filename(unitTestsDataDir, "testimage.webp")};
const std::string testImageSvg{Glib::build_filename(_CMAKE_SOURCE_DIR, "icons", "cherrytree-docmodel.svg")};

// A page in short: *bold*, `code`, {link}, a table as [[a|b//c|d]], also of one cell with code, a picture as [img]
inline std::string in_short(const CtTextSpan& span)
{
    std::string text = span.text.raw();
    if (span.hasAttribute("family")) text = "`" + text + "`";
    if (span.hasAttribute("weight")) text = "*" + text + "*";
    if (span.hasAttribute("link")) text += "{" + span.getAttribute("link") + "}";
    return text;
}
inline std::string in_short(const CtWidgetDesc& desc)
{
    if (CtAnchWidgType::ImagePng == desc.type) return "[img]";
    if (CtAnchWidgType::CodeBox == desc.type) return "[[" + desc.getContent() + "]]";
    std::string ret;
    const auto f_next = [&ret](const size_t row, const size_t col) { ret += col > 0 ? "|" : (row > 0 ? "//" : ""); };
    for (size_t row = 0; row < desc.tableData.size(); ++row) {
        for (size_t col = 0; col < desc.tableData[row].size(); ++col) {
            f_next(row, col);
            ret += desc.tableData[row][col].raw();
        }
    }
    for (size_t row = 0; row < desc.richTableData.size(); ++row) {
        for (size_t col = 0; col < desc.richTableData[row].size(); ++col) {
            f_next(row, col);
            // an object is one position of the cell, and its offset can be inside of a span
            const CtCellContent& cell = desc.richTableData[row][col];
            int pos{0};
            size_t object{0};
            const auto f_objects = [&](const int end) {
                for (; object < cell.embeddedWidgets.size() and cell.embeddedWidgets[object].getCharOffset() <= end; ++object, ++pos) ret += in_short(cell.embeddedWidgets[object]);
            };
            f_objects(0);
            for (const CtTextSpan& span : cell.textSpans) {
                ret += in_short(span);
                pos += static_cast<int>(span.length());
                f_objects(pos);
            }
        }
    }
    return "[[" + ret + "]]";
}
inline std::string in_short(const CtNodeContent& content)
{
    std::string ret;
    for (const CtContentElement& element : content.getElements()) ret += element.isTextSpan() ? in_short(element.textSpan) : in_short(element.widget);
    return ret;
}

} // namespace UT

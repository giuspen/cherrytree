/*
 * ct_buffer_converter.cc
 *
 * Buffer <-> Content conversion functions
 * Handles the circular dependency between CtNodeContent and CtMainWin
 *
 * Copyright 2009-2025 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2025 Evgenii Gurianov <https://github.com/txe>
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 * Changed for CherryTree DocModel in 2026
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

#include "ct_node_content.h"
#include "ct_main_win.h"
#include <type_traits>
#include "ct_const.h"
#include "ct_storage_xml.h"
#include "ct_widgets.h"
#include "ct_codebox.h"
#include "ct_table.h"
#include "ct_image.h"
#include "ct_misc_utils.h"
#include "ct_logging.h"

// Extract a CtWidgetDesc from a live anchored widget.
// Delegates directly to the widget's to_widget_desc() virtual method.
CtWidgetDesc extractWidgetDesc(CtAnchoredWidget* widget, int charOffset)
{
    if (!widget) return CtWidgetDesc();
    return widget->to_widget_desc(charOffset);
}

// Build a GTK TextBuffer from CtNodeContent
// Returns the list of created widget objects so caller can register them with the tree store
std::list<CtAnchoredWidget*> buildBufferFromContent(
    const CtNodeContent& content,
    const Glib::RefPtr<Gtk::TextBuffer>& buffer,
    CtMainWin* pCtMainWin)
{
    std::list<CtAnchoredWidget*> createdWidgets;

    if (!buffer) {
        return createdWidgets;
    }

    // Clear buffer
    buffer->erase(buffer->begin(), buffer->end());

    if (content.isEmpty()) {
        return createdWidgets;
    }

    // If no CtMainWin provided, fall back to plain text insertion
    if (!pCtMainWin) {
        for (const auto& elem : content.getElements()) {
            if (elem.isTextSpan()) {
                buffer->insert(buffer->end(), elem.textSpan.text);
            }
            else if (elem.isWidget()) {
                buffer->insert(buffer->end(), "\uFFFC");  // Object replacement character
            }
        }
        return createdWidgets;
    }

    // Full implementation with formatting and widget reconstruction
    for (const auto& elem : content.getElements()) {
        if (elem.isTextSpan()) {
            const auto& span = elem.textSpan;
            auto insert_iter = buffer->end();

            if (span.attributes.empty()) {
                buffer->insert(insert_iter, span.text);
            }
            else {
                std::vector<Glib::ustring> tag_names;
                for (const auto& tag_prop : CtConst::TAG_PROPERTIES) {
                    auto it = span.attributes.find(std::string(tag_prop));
                    if (it != span.attributes.end() && !it->second.empty()) {
                        tag_names.push_back(pCtMainWin->get_text_tag_name_exist_or_create(
                            it->first, it->second));
                    }
                }
                if (!tag_names.empty()) {
                    buffer->insert_with_tags_by_name(insert_iter, span.text, tag_names);
                }
                else {
                    buffer->insert(insert_iter, span.text);
                }
            }
        }
        else if (elem.isWidget()) {
            const auto& widgetDesc = elem.widget;

            // Create widget directly from CtWidgetDesc without going through XML
            CtAnchoredWidget* widget = nullptr;
            // Use current buffer end position as the correct offset, NOT the stored
            // char_offset from the descriptor. After model mutations (deleteRange,
            // reinsertContent) the stored char_offset may be stale.
            const int charOffset = buffer->end().get_offset();
            const std::string justification = widgetDesc.getJustification();

            try {
                if (widgetDesc.type == CtAnchWidgType::CodeBox) {
                    // Create codebox from properties
                    const std::string textContent = widgetDesc.getContent();
                    const std::string syntaxHighlighting = widgetDesc.getSyntaxHighlighting();
                    const int frameWidth = widgetDesc.getFrameWidth();
                    const int frameHeight = widgetDesc.getFrameHeight();
                    const bool widthInPixels = widgetDesc.isWidthInPixels();
                    const bool highlightBrackets = widgetDesc.isHighlightBrackets();
                    const bool showLineNumbers = widgetDesc.isShowLineNumbers();

                    auto pCodebox = new CtCodebox{pCtMainWin, textContent, syntaxHighlighting,
                                                  frameWidth, frameHeight, charOffset, justification,
                                                  widthInPixels, highlightBrackets, showLineNumbers};
                    const std::optional<bool> autoResizeH = CtCodebox::auto_resize_from_str(widgetDesc.getProperty("auto_resize_h"));
                    const std::optional<bool> autoResizeW = CtCodebox::auto_resize_from_str(widgetDesc.getProperty("auto_resize_w"));
                    if (autoResizeH.has_value() or autoResizeW.has_value()) pCodebox->set_auto_resize(autoResizeH, autoResizeW);
                    widget = pCodebox;
                }
                else if (widgetDesc.type == CtAnchWidgType::TableLight ||
                         widgetDesc.type == CtAnchWidgType::TableHeavy ||
                         widgetDesc.type == CtAnchWidgType::TableRich) {
                    const int colWidthDefault = widgetDesc.getColWidthDefault();
                    const std::string colWidthsStr = widgetDesc.getColWidthsStr();
                    CtTableColWidths colWidths;
                    if (!colWidthsStr.empty()) {
                        colWidths = CtStrUtil::gstring_split_to_int(colWidthsStr.c_str(), ",");
                    }

                    CtTableMatrix tableMatrix;

                    if (widgetDesc.type == CtAnchWidgType::TableRich) {
                        widget = new CtTableRich{pCtMainWin, widgetDesc.richTableData,
                                                 colWidthDefault, charOffset, justification, colWidths};
                    } else {
                        const bool is_light = (widgetDesc.type == CtAnchWidgType::TableLight);
                        for (const auto& row : widgetDesc.tableData) {
                            tableMatrix.push_back(CtTableRow{});
                            for (const auto& cell : row) {
                                if (is_light) {
                                    tableMatrix.back().push_back(new Glib::ustring{cell});
                                } else {
                                    tableMatrix.back().push_back(new CtTextCell{pCtMainWin, cell, CtConst::TABLE_CELL_TEXT_ID});
                                }
                            }
                        }
                        if (is_light) {
                            widget = new CtTableLight{pCtMainWin, tableMatrix, colWidthDefault, charOffset, justification, colWidths};
                        } else {
                            widget = new CtTableHeavy{pCtMainWin, tableMatrix, colWidthDefault, charOffset, justification, colWidths};
                        }
                    }
                    // Restore full table style from widget descriptor properties.
                    if (widget) {
                        CtTableStyle style;
                        const std::string bw = widgetDesc.getProperty("border_width");
                        if (!bw.empty()) style.borderWidth = CtStrUtil::size_or_default(bw);
                        const std::string bc = widgetDesc.getProperty("border_color");
                        if (!bc.empty()) style.borderColor = bc;
                        const std::string tbg = widgetDesc.getProperty("table_bg_color");
                        if (!tbg.empty()) style.tableBgColor = tbg;
                        const std::string rhd = widgetDesc.getProperty("row_height_default");
                        if (!rhd.empty()) style.rowMinHeightDefault = CtStrUtil::size_or_default(rhd);
                        const std::string had = widgetDesc.getProperty("halign_default");
                        if (!had.empty()) style.tableHAlignDefault = had;
                        const std::string vad = widgetDesc.getProperty("valign_default");
                        if (!vad.empty()) style.tableVAlignDefault = vad;
                        const std::string wd = widgetDesc.getProperty("wrap_default");
                        if (!wd.empty()) { style.tableWrapDefaultSet = true; style.tableWrapDefault = (wd != "0"); }
                        const std::string bsc = widgetDesc.getProperty("border_seq_counter");
                        if (!bsc.empty()) style.borderSeqCounter = static_cast<size_t>(std::stoul(bsc));
                        // Parse "row,col:value;..." format for per-cell maps
                        auto parseCellMapStr = [](const std::string& s, auto& targetMap) {
                            if (s.empty()) return;
                            for (const auto& entry : str::split(s, ";")) {
                                const auto colon = entry.find(':');
                                if (colon == std::string::npos) continue;
                                const std::string coords = entry.substr(0, colon);
                                const std::string value = entry.substr(colon + 1);
                                const auto comma = coords.find(',');
                                if (comma == std::string::npos) continue;
                                size_t row = static_cast<size_t>(std::stoul(coords.substr(0, comma)));
                                size_t col = static_cast<size_t>(std::stoul(coords.substr(comma + 1)));
                                if constexpr (std::is_same_v<typename std::decay_t<decltype(targetMap)>::mapped_type, int>) {
                                    targetMap[{row, col}] = CtStrUtil::size_or_default(value);
                                } else if constexpr (std::is_same_v<typename std::decay_t<decltype(targetMap)>::mapped_type, size_t>) {
                                    targetMap[{row, col}] = static_cast<size_t>(std::stoul(value));
                                } else if constexpr (std::is_same_v<typename std::decay_t<decltype(targetMap)>::mapped_type, bool>) {
                                    targetMap[{row, col}] = (value != "0");
                                } else {
                                    targetMap[{row, col}] = value;
                                }
                            }
                        };
                        // Parse "row:value;..." format for row-keyed maps
                        auto parseRowMapStr = [](const std::string& s, std::map<size_t, int>& targetMap) {
                            if (s.empty()) return;
                            for (const auto& entry : str::split(s, ";")) {
                                const auto colon = entry.find(':');
                                if (colon == std::string::npos) continue;
                                targetMap[static_cast<size_t>(std::stoul(entry.substr(0, colon)))] =
                                    CtStrUtil::size_or_default(entry.substr(colon + 1));
                            }
                        };
                        parseCellMapStr(widgetDesc.getProperty("cell_bg_colors"),     style.cellBgColors);
                        parseCellMapStr(widgetDesc.getProperty("cell_border_widths"),  style.cellBorderWidths);
                        parseCellMapStr(widgetDesc.getProperty("cell_border_colors"),  style.cellBorderColors);
                        parseCellMapStr(widgetDesc.getProperty("cell_border_seq"),     style.cellBorderSeq);
                        parseCellMapStr(widgetDesc.getProperty("cell_halign"),         style.cellHAlign);
                        parseCellMapStr(widgetDesc.getProperty("cell_valign"),         style.cellVAlign);
                        parseCellMapStr(widgetDesc.getProperty("cell_wrap"),           style.cellWrap);
                        parseRowMapStr(widgetDesc.getProperty("row_heights"),          style.rowMinHeights);
                        static_cast<CtTableCommon*>(widget)->setTableStyle(style);
                    }
                }
                else if (widgetDesc.type == CtAnchWidgType::ImageAnchor) {
                    // Create anchor image
                    const std::string anchorName = widgetDesc.getAnchorName();
                    CtAnchorExpCollState expCollState{CtAnchorExpCollState::None};
                    if (0 != CtStrUtil::is_header_anchor_name(anchorName)) {
                        const std::string state = widgetDesc.getAnchorState();
                        if (state == "coll") expCollState = CtAnchorExpCollState::Collapsed;
                        else expCollState = CtAnchorExpCollState::Expanded;
                    }
                    widget = new CtImageAnchor{pCtMainWin, anchorName, expCollState, charOffset, justification};
                }
                else if (widgetDesc.type == CtAnchWidgType::ImageLatex) {
                    // Create latex image
                    const std::string encodedBlob = widgetDesc.getContent();
                    widget = new CtImageLatex{pCtMainWin, encodedBlob, charOffset, justification, CtImageEmbFile::get_next_unique_id()};
                }
                else if (widgetDesc.type == CtAnchWidgType::ImageEmbFile) {
                    // Create embedded file image
                    const std::string fileName = widgetDesc.getFileName();
                    const std::string encodedBlob = widgetDesc.getContent();
                    std::string rawBlob;
                    if (!encodedBlob.empty()) {
                        rawBlob = Glib::Base64::decode(encodedBlob);
                    }
                    const time_t timeInt = static_cast<time_t>(widgetDesc.getFileTime());
                    widget = new CtImageEmbFile{pCtMainWin, fileName, rawBlob, timeInt, charOffset, justification,
                                               CtImageEmbFile::get_next_unique_id(), fs::path{fileName}};
                }
                else if (widgetDesc.type == CtAnchWidgType::ImagePng) {
                    // Create PNG image
                    const std::string encodedBlob = widgetDesc.getContent();
                    if (encodedBlob.empty()) {
                        spdlog::warn("buildBufferFromContent: ImagePng has no content, skipping");
                    } else {
                        const std::string rawBlob = Glib::Base64::decode(encodedBlob);
                        const std::string link = widgetDesc.getLink();
                        auto* pImage = new CtImagePng{pCtMainWin, rawBlob, link, charOffset, justification};
                        const std::string dispW = widgetDesc.getProperty("display_width");
                        const std::string dispH = widgetDesc.getProperty("display_height");
                        if (!dispW.empty() && !dispH.empty()) {
                            const int dw = CtStrUtil::size_or_default(dispW);
                            const int dh = CtStrUtil::size_or_default(dispH);
                            if (dw > 0 && dh > 0) pImage->set_display_size(dw, dh);
                        }
                        const std::string ocrText = widgetDesc.getProperty("ocr_text");
                        if (!ocrText.empty()) pImage->set_ocr_text(ocrText);
                        const std::string ocrBoxes = widgetDesc.getProperty("ocr_boxes");
                        if (!ocrBoxes.empty()) pImage->set_ocr_boxes(ocrBoxes);
                        widget = pImage;
                    }
                }
                else if (widgetDesc.type == CtAnchWidgType::HorizLine) {
                    widget = new CtHorizLine{pCtMainWin, charOffset, justification};
                }
                else {
                    spdlog::warn("buildBufferFromContent: unknown widget type {}, skipping",
                                static_cast<int>(widgetDesc.type));
                }

                if (widget) {
                    widget->setTsCreation(widgetDesc.getTsCreation());
                    widget->setTsLastSave(widgetDesc.getTsLastSave());
                    // Insert widget anchor into buffer
                    widget->insertInTextBuffer(buffer);
                    createdWidgets.push_back(widget);
                } else {
                    buffer->insert(buffer->end(), "\uFFFC");
                }
            }
            catch (const std::exception& e) {
                spdlog::error("buildBufferFromContent: exception creating widget: {}", e.what());
                buffer->insert(buffer->end(), "\uFFFC");
            }
        }
    }

    return createdWidgets;
}

// Convert a GTK TextBuffer to CtNodeContent
// Extracts all text spans with their formatting attributes and widgets
CtNodeContent buildContentFromBuffer(
    const Glib::RefPtr<Gtk::TextBuffer>& buffer,
    const std::list<CtAnchoredWidget*>& widgets)
{
    CtNodeContent content;

    if (!buffer) {
        return content;
    }

    // Build a map of child-anchor pointer → widget pointer.
    // Keying by the actual Gtk::TextChildAnchor* is immune to stale _charOffset
    // values, which drift whenever text is inserted/deleted before a widget.
    std::map<Gtk::TextChildAnchor*, CtAnchoredWidget*> anchorMap;
    for (CtAnchoredWidget* w : widgets) {
        auto ca = w->getTextChildAnchor();
        if (ca) anchorMap[ca.get()] = w;
    }

    Gtk::TextIter startIter = buffer->begin();
    Gtk::TextIter endIter = buffer->end();

    if (startIter == endIter) {
        return content;
    }

    std::map<std::string, std::string> currentAttrs = extractAttributesFromIter(startIter);
    Glib::ustring currentText;

    auto finalizeSpan = [&]() {
        if (!currentText.empty()) {
            content.insertText(content.length(), currentText, currentAttrs);
            currentText.clear();
        }
    };

    Gtk::TextIter iter = startIter;
    while (iter != endIter) {
        int currentOffset = iter.get_offset();

        // Check if there's a widget anchor at this position
        auto anchor = iter.get_child_anchor();
        if (anchor) {
            finalizeSpan();

            // Find widget by child-anchor pointer (offset-independent)
            auto mapIt = anchorMap.find(anchor.get());
            if (mapIt != anchorMap.end()) {
                CtAnchoredWidget* widget = mapIt->second;

                // Get widget descriptor directly via virtual method (no XML round-trip)
                CtWidgetDesc widgetDesc = widget->to_widget_desc(currentOffset);
                // Overwrite char_offset with actual structured-model position
                widgetDesc.setProperty("char_offset", std::to_string(content.length()));
                content.insertWidget(content.length(), widgetDesc);
            }
            else {
                spdlog::warn("buildContentFromBuffer: anchor at offset {} not in widget map, skipping", currentOffset);
            }

            if (not iter.forward_char()) break; // the end of the text
            currentAttrs = extractAttributesFromIter(iter);
            continue;
        }

        // Regular character — check if attributes changed
        auto iterAttrs = extractAttributesFromIter(iter);
        if (currentAttrs != iterAttrs) {
            finalizeSpan();
            currentAttrs = iterAttrs;
        }

        currentText += iter.get_char();
        if (not iter.forward_char()) break; // the end of the text
    }

    finalizeSpan();
    return content;
}

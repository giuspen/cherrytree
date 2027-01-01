/*
 * ct_node_content.cc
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

#include "ct_node_content.h"
#include "ct_const.h"
#include <algorithm>
#include <stdexcept>
#include <gtkmm.h>
#include "ct_xml_compat.h"
#include "ct_logging.h"
#include "ct_filesystem.h"
#include "ct_misc_utils.h"

// Forward declarations to avoid including heavy headers
class CtMainWin;
class CtAnchoredWidget;

namespace str {
    // Forward declare str::xml_escape to avoid including ct_misc_utils.h which pulls in ct_types.h
    // This avoids fs::path template instantiation issues
    std::string xml_escape(const Glib::ustring& text);
    bool startswith(const std::string& str, const std::string& prefix);
}

namespace {

bool is_entity_at(const std::string& xml, size_t pos)
{
    size_t i = pos + 1;
    if (i < xml.size() and xml[i] == '#') {
        ++i;
        const bool isHex = i < xml.size() and xml[i] == 'x';
        if (isHex) ++i;
        const size_t digitsStart = i;
        while (i < xml.size() and (isHex ? std::isxdigit(static_cast<unsigned char>(xml[i]))
                                         : std::isdigit(static_cast<unsigned char>(xml[i])))) ++i;
        return i > digitsStart and i < xml.size() and xml[i] == ';';
    }
    const size_t nameStart = i;
    while (i < xml.size() and std::isalnum(static_cast<unsigned char>(xml[i]))) ++i;
    return i > nameStart and std::isalpha(static_cast<unsigned char>(xml[nameStart])) and i < xml.size() and xml[i] == ';';
}

// Escape the bare '&' anywhere, and '<' inside attribute values and formulas, which older
// timeline entries stored unescaped
std::string repair_unescaped_xml(const std::string& xml)
{
    std::string out;
    out.reserve(xml.size() + 64);
    bool inTag{false}, isObjectTag{false}, isInObject{false};
    char quote{0};
    for (size_t i = 0; i < xml.size(); ++i) {
        const char ch = xml[i];
        if (quote) {
            if (ch == quote) quote = 0;
            else if (ch == '<') { out += "&lt;"; continue; }
        }
        else if (inTag) {
            if (ch == '"' or ch == '\'') quote = ch;
            else if (ch == '>') {
                inTag = false;
                isInObject = isObjectTag and '/' != xml[i - 1];
            }
        }
        else if (ch == '<') {
            // the content of this element is never markup
            if (isInObject and 0 != xml.compare(i, 14, "</encoded_png>")) { out += "&lt;"; continue; }
            inTag = true;
            isInObject = false;
            isObjectTag = 0 == xml.compare(i, 12, "<encoded_png");
        }
        if (ch == '&' and not is_entity_at(xml, i)) { out += "&amp;"; continue; }
        out += ch;
    }
    return out;
}

} // namespace

// Parse, retrying once on a repaired copy if the XML is not well formed
void parse_memory_lenient(xmlpp::DomParser& parser, const Glib::ustring& xml)
{
    try {
        parser.parse_memory(xml);
    }
    catch (const xmlpp::exception&) {
        spdlog::debug("parse_memory_lenient: retrying on repaired XML");
        parser.parse_memory(Glib::ustring{repair_unescaped_xml(xml.raw())});
    }
}

namespace {

// <encoded_png> or <codebox>
CtWidgetDesc object_from_element(const xmlpp::Element* pElement)
{
    CtWidgetDesc object;
    if (pElement->get_name() == "codebox") {
        object.type = CtAnchWidgType::CodeBox;
    } else if (not pElement->get_attribute_value("anchor").empty()) {
        object.type = CtAnchWidgType::ImageAnchor;
    } else if (pElement->get_attribute_value("filename") == "__ct_special.tex"/*CtImageLatex::LatexSpecialFilename*/) {
        object.type = CtAnchWidgType::ImageLatex;
    } else if (not pElement->get_attribute_value("filename").empty()) {
        object.type = CtAnchWidgType::ImageEmbFile;
    } else {
        object.type = CtAnchWidgType::ImagePng;
    }
    for (const xmlpp::Attribute* pAttribute : pElement->get_attributes()) {
        object.setProperty(pAttribute->get_name(), pAttribute->get_value());
    }
    const xmlpp::TextNode* pText = pElement->get_child_text();
    if (pText and not pText->get_content().empty()) {
        object.contentData = CT_XML_STRING(pText->get_content());
        object.setProperty("_content", object.contentData);
    }
    return object;
}

// The text and the objects of a <cell>
CtCellContent cell_from_element(const xmlpp::Element* pCell)
{
    CtCellContent cell;
    for (const xmlpp::Node* pNode : pCell->get_children()) {
        const auto pElement = dynamic_cast<const xmlpp::Element*>(pNode);
        if (not pElement) continue;
        const std::string name = pElement->get_name();
        if (name == "rich_text") {
            std::map<std::string, std::string> attributes;
            for (const xmlpp::Attribute* pAttribute : pElement->get_attributes()) attributes[pAttribute->get_name()] = pAttribute->get_value();
            const xmlpp::TextNode* pText = pElement->get_child_text();
            cell.textSpans.emplace_back(pText ? Glib::ustring{pText->get_content()} : Glib::ustring{}, attributes);
        }
        else if (name == "encoded_png" or name == "codebox") {
            cell.embeddedWidgets.push_back(object_from_element(pElement));
        }
    }
    if (cell.textSpans.empty() and cell.embeddedWidgets.empty()) {
        const xmlpp::TextNode* pText = pCell->get_child_text();
        cell.textSpans.emplace_back(pText ? Glib::ustring{pText->get_content()} : Glib::ustring{});
    }
    return cell;
}

} // namespace

// ============================================================================
// CtCellContent
// ============================================================================

Glib::ustring CtCellContent::getPlainText() const
{
    Glib::ustring result;
    for (const auto& span : textSpans) {
        result += span.text;
    }
    return result;
}

bool CtCellContent::isPlainText() const
{
    if (!embeddedWidgets.empty()) return false;
    for (const auto& span : textSpans) {
        if (!span.attributes.empty()) return false;
    }
    return true;
}

bool CtCellContent::operator==(const CtCellContent& other) const
{
    return textSpans == other.textSpans && embeddedWidgets == other.embeddedWidgets;
}

static bool setImageOcrInDesc(CtWidgetDesc& desc, const std::string& encodedImage, const std::string& ocrText, const std::string& ocrBoxes)
{
    if (desc.type != CtAnchWidgType::ImagePng || desc.getContent() != encodedImage) return false;
    // as in CtImagePng::to_widget_desc()
    if (ocrText.empty()) desc.properties.erase("ocr_text");
    else desc.setProperty("ocr_text", ocrText);
    if (ocrBoxes.empty()) desc.properties.erase("ocr_boxes");
    else desc.setProperty("ocr_boxes", ocrBoxes);
    return true;
}

bool CtCellContent::setImageOcr(const std::string& encodedImage, const std::string& ocrText, const std::string& ocrBoxes)
{
    bool found{false};
    for (auto& desc : embeddedWidgets) {
        if (setImageOcrInDesc(desc, encodedImage, ocrText, ocrBoxes)) found = true;
    }
    return found;
}

void CtCellContent::keepOcrOf(const CtCellContent& other)
{
    for (auto& desc : embeddedWidgets) {
        if (desc.type != CtAnchWidgType::ImagePng || !desc.getProperty("ocr_boxes").empty()) continue;
        for (const auto& otherDesc : other.embeddedWidgets) {
            if (otherDesc.type == CtAnchWidgType::ImagePng && !otherDesc.getProperty("ocr_boxes").empty() &&
                setImageOcrInDesc(desc, otherDesc.getContent(), otherDesc.getProperty("ocr_text"), otherDesc.getProperty("ocr_boxes"))) {
                break;
            }
        }
    }
}

// Get total character count
size_t CtNodeContent::length() const
{
    size_t total = 0;
    for (const auto& elem : _elements) {
        total += elem.length();
    }
    return total;
}

// Get plain text without formatting
Glib::ustring CtNodeContent::getText() const
{
    Glib::ustring result;
    for (const auto& elem : _elements) {
        if (elem.isTextSpan()) {
            result += elem.textSpan.text;
        } else {
            // Widgets are represented as special character (object replacement character)
            result += Glib::ustring(1, static_cast<gunichar>(0xFFFC));
        }
    }
    return result;
}

Glib::ustring CtNodeContent::getText(const int start, const int end) const
{
    Glib::ustring result;
    int elemStart = 0;
    for (const auto& elem : _elements) {
        if (elemStart >= end) break;
        const int elemEnd = elemStart + static_cast<int>(elem.length());
        const int from = std::max(start, elemStart);
        const int to = std::min(end, elemEnd);
        if (from < to) {
            if (elem.isTextSpan()) result += elem.textSpan.text.substr(static_cast<size_t>(from - elemStart), static_cast<size_t>(to - from));
            else result += Glib::ustring(1, static_cast<char32_t>(0xFFFC));
        }
        elemStart = elemEnd;
    }
    return result;
}

// Find element at given offset
CtNodeContent::ElementAtOffset CtNodeContent::getElementAtOffset(int offset) const
{
    if (offset < 0 || _elements.empty()) {
        return ElementAtOffset();
    }

    int currentOffset = 0;
    for (size_t i = 0; i < _elements.size(); ++i) {
        const auto& elem = _elements[i];
        int elemLen = static_cast<int>(elem.length());

        if (offset < currentOffset + elemLen) {
            return ElementAtOffset(i, offset - currentOffset);
        }
        currentOffset += elemLen;
    }

    // Offset is at or past the end
    if (offset == currentOffset) {
        // Valid position at end - can insert here
        return ElementAtOffset(_elements.size(), 0);
    }

    return ElementAtOffset();
}

// Insert text at offset
int CtNodeContent::insertText(int offset, const Glib::ustring& text, const std::map<std::string, std::string>& attributes)
{
    if (text.empty()) {
        return offset;
    }

    auto location = getElementAtOffset(offset);

    if (!location.valid) {
        // Offset out of bounds
        if (_elements.empty() && offset == 0) {
            // Empty content, insert at start
            _elements.push_back(CtContentElement(CtTextSpan(text, attributes)));
            return static_cast<int>(text.length());
        }
        spdlog::error("insertText: offset {} out of bounds (elements={}, length={})",
                      offset, _elements.size(), length());
        throw std::out_of_range("Insert offset out of bounds");
    }

    if (location.elementIndex >= _elements.size()) {
        // Inserting at end
        if (!_elements.empty()) {
            auto& lastElem = _elements.back();
            if (lastElem.isTextSpan() && _spansHaveSameAttributes(lastElem.textSpan, CtTextSpan("", attributes))) {
                // Append to last span
                lastElem.textSpan.text += text;
                return offset + static_cast<int>(text.length());
            }
        }
        // Add new span at end
        _elements.push_back(CtContentElement(CtTextSpan(text, attributes)));
        return offset + static_cast<int>(text.length());
    }

    auto& elem = _elements[location.elementIndex];

    if (elem.isWidget()) {
        // Inserting adjacent to widget - insert new span
        if (location.offsetInElement == 0) {
            // Insert before widget
            _elements.insert(_elements.begin() + location.elementIndex, CtContentElement(CtTextSpan(text, attributes)));
        } else {
            // Insert after widget
            _elements.insert(_elements.begin() + location.elementIndex + 1, CtContentElement(CtTextSpan(text, attributes)));
        }
        _mergeAdjacentSpans(location.elementIndex);
        return offset + static_cast<int>(text.length());
    }

    // Inserting into text span
    auto& span = elem.textSpan;

    if (_spansHaveSameAttributes(span, CtTextSpan("", attributes))) {
        // Same attributes - insert directly
        span.text.insert(location.offsetInElement, text);
        return offset + static_cast<int>(text.length());
    }

    // Different attributes - split the span
    if (location.offsetInElement == 0) {
        // Insert at start of span
        _elements.insert(_elements.begin() + location.elementIndex, CtContentElement(CtTextSpan(text, attributes)));
        _mergeAdjacentSpans(location.elementIndex);
    } else if (location.offsetInElement == span.text.length()) {
        // Insert at end of span
        _elements.insert(_elements.begin() + location.elementIndex + 1, CtContentElement(CtTextSpan(text, attributes)));
        _mergeAdjacentSpans(location.elementIndex);
    } else {
        // Split in middle.  Copy attributes by value before any insert() — the
        // first insert can reallocate _elements and invalidate `span`/`elem`.
        Glib::ustring afterText = span.text.substr(location.offsetInElement);
        auto afterAttributes = span.attributes;
        span.text = span.text.substr(0, location.offsetInElement);

        _elements.insert(_elements.begin() + location.elementIndex + 1, CtContentElement(CtTextSpan(text, attributes)));
        _elements.insert(_elements.begin() + location.elementIndex + 2, CtContentElement(CtTextSpan(afterText, afterAttributes)));

        _mergeAdjacentSpans(location.elementIndex);
    }

    return offset + static_cast<int>(text.length());
}

// Delete range
CtDeletedContent CtNodeContent::deleteRange(int start, int length)
{
    CtDeletedContent deleted(start);

    if (length <= 0 || _elements.empty()) {
        return deleted;
    }

    auto startLoc = getElementAtOffset(start);
    if (!startLoc.valid) {
        return deleted;
    }

    int remaining = length;
    size_t currentIndex = startLoc.elementIndex;

    // Handle partial deletion at start if we're in the middle of a text span
    if (startLoc.elementIndex < _elements.size() && startLoc.offsetInElement > 0) {
        auto& elem = _elements[currentIndex];

        if (elem.isTextSpan()) {
            // Partial deletion within a text span
            auto& span = elem.textSpan;
            int elemLen = static_cast<int>(span.length());
            int availableInElem = elemLen - static_cast<int>(startLoc.offsetInElement);
            int toDelete = std::min(remaining, availableInElem);

            Glib::ustring deletedText = span.text.substr(startLoc.offsetInElement, toDelete);
            deleted.elements.push_back(CtContentElement(CtTextSpan(deletedText, span.attributes)));

            span.text.erase(startLoc.offsetInElement, toDelete);
            remaining -= toDelete;

            if (span.text.empty()) {
                _elements.erase(_elements.begin() + currentIndex);
                // currentIndex stays the same - next element is now at this index
            } else {
                ++currentIndex;  // Move to next element
            }
        } else {
            // Widget at offset 0 - will be handled in main loop
        }
    }

    // Delete whole elements or parts from their start
    while (remaining > 0 && currentIndex < _elements.size()) {
        auto& elem = _elements[currentIndex];
        int elemLen = static_cast<int>(elem.length());

        if (remaining >= elemLen) {
            // Delete entire element
            deleted.elements.push_back(elem);
            _elements.erase(_elements.begin() + currentIndex);
            remaining -= elemLen;
            // currentIndex stays the same - next element is now at this index
        } else {
            // Partial deletion at end (only possible for text spans)
            if (elem.isTextSpan()) {
                auto& span = elem.textSpan;
                Glib::ustring deletedText = span.text.substr(0, remaining);
                deleted.elements.push_back(CtContentElement(CtTextSpan(deletedText, span.attributes)));
                span.text.erase(0, remaining);
                remaining = 0;
            } else {
                // Widget - can't partially delete, shouldn't reach here
                break;
            }
        }
    }

    // Merge adjacent spans with same attributes at deletion point
    if (startLoc.elementIndex > 0) {
        size_t mergeIndex = std::min(startLoc.elementIndex - 1, _elements.size() - 1);
        if (mergeIndex < _elements.size()) {
            _mergeAdjacentSpans(mergeIndex);
        }
    } else if (!_elements.empty()) {
        _mergeAdjacentSpans(0);
    }

    return deleted;
}

// Extract range without modifying content (for capturing deleted content before buffer deletion)
CtDeletedContent CtNodeContent::extractRange(int start, int length) const
{
    CtDeletedContent extracted(start);

    if (length <= 0 || _elements.empty()) {
        return extracted;
    }

    auto startLoc = getElementAtOffset(start);
    if (!startLoc.valid) {
        return extracted;
    }

    int remaining = length;
    size_t currentIndex = startLoc.elementIndex;

    // Handle partial extraction at start if we're in the middle of a text span
    if (startLoc.elementIndex < _elements.size() && startLoc.offsetInElement > 0) {
        const auto& elem = _elements[currentIndex];

        if (elem.isTextSpan()) {
            const auto& span = elem.textSpan;
            int elemLen = static_cast<int>(span.length());
            int availableInElem = elemLen - static_cast<int>(startLoc.offsetInElement);
            int toExtract = std::min(remaining, availableInElem);

            Glib::ustring extractedText = span.text.substr(startLoc.offsetInElement, toExtract);
            extracted.elements.push_back(CtContentElement(CtTextSpan(extractedText, span.attributes)));

            remaining -= toExtract;
            ++currentIndex;
        }
    }

    // Extract whole elements or parts from their start
    while (remaining > 0 && currentIndex < _elements.size()) {
        const auto& elem = _elements[currentIndex];
        int elemLen = static_cast<int>(elem.length());

        if (remaining >= elemLen) {
            // Extract entire element
            extracted.elements.push_back(elem);
            remaining -= elemLen;
            ++currentIndex;
        } else {
            // Partial extraction at end (only possible for text spans)
            if (elem.isTextSpan()) {
                const auto& span = elem.textSpan;
                Glib::ustring extractedText = span.text.substr(0, remaining);
                extracted.elements.push_back(CtContentElement(CtTextSpan(extractedText, span.attributes)));
                remaining = 0;
            } else {
                // Widget - can't partially extract
                break;
            }
        }
    }

    return extracted;
}

// The alignment is the only format of a line that an object has too, as a property
static bool isFormatOfObjects(const std::string& attribute)
{
    return attribute == CtConst::TAG_JUSTIFICATION;
}

static CtFormatChange::SpanChange objectFormat(const CtWidgetDesc& widget, const int offset, const std::string& attribute)
{
    return {offset, 1, widget.getProperty(attribute), widget.properties.count(attribute) > 0};
}

// Apply formatting to range
CtFormatChange CtNodeContent::applyFormat(int start, int length, const std::string& attribute, const std::string& value)
{
    CtFormatChange change;

    if (length <= 0 || _elements.empty()) {
        return change;
    }

    auto startLoc = getElementAtOffset(start);
    if (!startLoc.valid) {
        return change;
    }

    int remaining = length;
    size_t currentIndex = startLoc.elementIndex;

    // Split at start if needed
    if (startLoc.elementIndex < _elements.size() && startLoc.offsetInElement > 0) {
        auto& elem = _elements[currentIndex];
        if (elem.isTextSpan()) {
            _splitSpanAtOffset(currentIndex, startLoc.offsetInElement);
            ++currentIndex;
        }
    }

    // Split at end if needed
    auto endLoc = getElementAtOffset(start + length);
    if (endLoc.valid && endLoc.elementIndex < _elements.size() && endLoc.offsetInElement > 0) {
        auto& elem = _elements[endLoc.elementIndex];
        if (elem.isTextSpan()) {
            _splitSpanAtOffset(endLoc.elementIndex, endLoc.offsetInElement);
        }
    }

    // Apply format to spans in range, tracking text offsets for undo
    currentIndex = getElementAtOffset(start).elementIndex;
    int textOffset = start;

    while (remaining > 0 && currentIndex < _elements.size()) {
        auto& elem = _elements[currentIndex];
        int elemLen = static_cast<int>(elem.length());

        if (elem.isTextSpan()) {
            auto& span = elem.textSpan;
            bool hadAttribute = span.hasAttribute(attribute);
            std::string oldValue = span.getAttribute(attribute);

            change.changes.emplace_back(textOffset, elemLen, oldValue, hadAttribute);
            span.setAttribute(attribute, value);
        }
        else if (isFormatOfObjects(attribute)) {
            change.changes.push_back(objectFormat(elem.widget, textOffset, attribute));
            elem.widget.setProperty(attribute, value);
        }

        textOffset += elemLen;
        remaining -= elemLen;
        ++currentIndex;
    }

    // Merge adjacent spans with same attributes across the whole touched range
    {
        const size_t firstIndex = startLoc.elementIndex > 0 ? startLoc.elementIndex - 1 : 0;
        _mergeAdjacentSpans(firstIndex, currentIndex - firstIndex + 1);
    }

    return change;
}

// Remove formatting from range
CtFormatChange CtNodeContent::removeFormat(int start, int length, const std::string& attribute)
{
    CtFormatChange change;

    if (length <= 0 || _elements.empty()) {
        return change;
    }

    auto startLoc = getElementAtOffset(start);
    if (!startLoc.valid) {
        return change;
    }

    int remaining = length;
    size_t currentIndex = startLoc.elementIndex;

    // Split at start if needed
    if (startLoc.elementIndex < _elements.size() && startLoc.offsetInElement > 0) {
        auto& elem = _elements[currentIndex];
        if (elem.isTextSpan()) {
            _splitSpanAtOffset(currentIndex, startLoc.offsetInElement);
            ++currentIndex;
        }
    }

    // Split at end if needed
    auto endLoc = getElementAtOffset(start + length);
    if (endLoc.valid && endLoc.elementIndex < _elements.size() && endLoc.offsetInElement > 0) {
        auto& elem = _elements[endLoc.elementIndex];
        if (elem.isTextSpan()) {
            _splitSpanAtOffset(endLoc.elementIndex, endLoc.offsetInElement);
        }
    }

    // Remove format from spans in range, tracking text offsets for undo
    currentIndex = getElementAtOffset(start).elementIndex;
    int textOffset = start;

    while (remaining > 0 && currentIndex < _elements.size()) {
        auto& elem = _elements[currentIndex];
        int elemLen = static_cast<int>(elem.length());

        if (elem.isTextSpan()) {
            auto& span = elem.textSpan;
            bool hadAttribute = span.hasAttribute(attribute);
            std::string oldValue = span.getAttribute(attribute);

            change.changes.emplace_back(textOffset, elemLen, oldValue, hadAttribute);
            span.removeAttribute(attribute);
        }
        else if (isFormatOfObjects(attribute)) {
            change.changes.push_back(objectFormat(elem.widget, textOffset, attribute));
            // as in the page: every object has an alignment
            if (!change.changes.back().oldValue.empty()) elem.widget.setProperty(attribute, CtConst::TAG_PROP_VAL_LEFT);
        }

        textOffset += elemLen;
        remaining -= elemLen;
        ++currentIndex;
    }

    // Merge adjacent spans with same attributes across the whole touched range
    {
        const size_t firstIndex = startLoc.elementIndex > 0 ? startLoc.elementIndex - 1 : 0;
        _mergeAdjacentSpans(firstIndex, currentIndex - firstIndex + 1);
    }

    return change;
}

CtFormatChange CtNodeContent::captureFormatState(int start, int length, const std::string& attribute) const
{
    CtFormatChange change;
    if (length <= 0 || _elements.empty()) return change;

    int pos = 0;
    for (const auto& elem : _elements) {
        int elemLen = static_cast<int>(elem.length());
        if (pos + elemLen > start && pos < start + length) {
            if (elem.isTextSpan()) {
                int overlapStart = std::max(pos, start);
                int overlapEnd = std::min(pos + elemLen, start + length);
                int overlapLen = overlapEnd - overlapStart;
                bool had = elem.textSpan.hasAttribute(attribute);
                std::string oldVal = elem.textSpan.getAttribute(attribute);
                change.changes.emplace_back(overlapStart, overlapLen, oldVal, had);
            }
            else if (isFormatOfObjects(attribute)) {
                change.changes.push_back(objectFormat(elem.widget, pos, attribute));
            }
        }
        pos += elemLen;
        if (pos >= start + length) break;
    }
    return change;
}

// Returns true if any text span in [start, start+length) has the given attribute set
bool CtNodeContent::hasAttributeInRange(int start, int length, const std::string& attribute) const
{
    if (length <= 0 || _elements.empty()) return false;

    int pos = 0;
    for (const auto& elem : _elements) {
        int elemLen = static_cast<int>(elem.length());
        if (pos + elemLen > start && pos < start + length) {
            if (elem.isTextSpan() && elem.textSpan.hasAttribute(attribute)) {
                return true;
            }
        }
        pos += elemLen;
        if (pos >= start + length) break;
    }
    return false;
}

// Returns true if any text span in [start, start+length) has the attribute set to value
bool CtNodeContent::hasAttributeValueInRange(int start, int length, const std::string& attribute, const std::string& value) const
{
    if (length <= 0 || _elements.empty()) return false;

    int pos = 0;
    for (const auto& elem : _elements) {
        int elemLen = static_cast<int>(elem.length());
        if (pos + elemLen > start && pos < start + length) {
            if (elem.isTextSpan() && elem.textSpan.getAttribute(attribute) == value) {
                return true;
            }
        }
        pos += elemLen;
        if (pos >= start + length) break;
    }
    return false;
}

// Helper: widget element whose anchor sits exactly at charOffset.
// Resolved by position, not by the desc's "char_offset" property — that
// property is only refreshed by buildContentFromBuffer and goes stale as soon
// as delta commands insert or delete text before the widget.
CtWidgetDesc* CtNodeContent::_widgetAt(int charOffset)
{
    auto loc = getElementAtOffset(charOffset);
    if (!loc.valid || loc.elementIndex >= _elements.size() || loc.offsetInElement != 0) {
        return nullptr;
    }
    auto& elem = _elements[loc.elementIndex];
    return elem.isWidget() ? &elem.widget : nullptr;
}

const CtWidgetDesc* CtNodeContent::_widgetAt(int charOffset) const
{
    return const_cast<CtNodeContent*>(this)->_widgetAt(charOffset);
}

bool CtNodeContent::setWidgetContentData(int charOffset, const std::string& newContent)
{
    CtWidgetDesc* w = _widgetAt(charOffset);
    if (!w) return false;
    w->contentData = newContent;
    return true;
}

bool CtNodeContent::setWidgetTableCell(int charOffset, size_t row, size_t col, const Glib::ustring& newText)
{
    CtWidgetDesc* w = _widgetAt(charOffset);
    if (!w || !w->hasTableData() ||
        row >= w->tableData.size() || col >= w->tableData[row].size()) {
        return false;
    }
    w->tableData[row][col] = newText;
    return true;
}

bool CtNodeContent::setWidgetRichTableCell(int charOffset, size_t row, size_t col, const CtCellContent& newContent)
{
    CtWidgetDesc* w = _widgetAt(charOffset);
    if (!w || !w->hasRichTableData() ||
        row >= w->richTableData.size() || col >= w->richTableData[row].size()) {
        return false;
    }
    w->richTableData[row][col] = newContent;
    return true;
}

CtWidgetDesc CtNodeContent::replaceWidget(int charOffset, const CtWidgetDesc& newWidget)
{
    CtWidgetDesc* w = _widgetAt(charOffset);
    if (!w) return CtWidgetDesc(); // not found — type==None
    CtWidgetDesc old = *w;
    *w = newWidget;
    return old;
}

bool CtNodeContent::setImageOcr(const std::string& encodedImage, const std::string& ocrText, const std::string& ocrBoxes)
{
    bool found{false};
    for (auto& elem : _elements) {
        if (!elem.isWidget()) continue;
        if (setImageOcrInDesc(elem.widget, encodedImage, ocrText, ocrBoxes)) found = true;
        for (auto& row : elem.widget.richTableData) {
            for (auto& cell : row) {
                if (cell.setImageOcr(encodedImage, ocrText, ocrBoxes)) found = true;
            }
        }
    }
    return found;
}

gint64 CtNodeContent::setWidgetTsLastSave(int charOffset, gint64 ts)
{
    CtWidgetDesc* w = _widgetAt(charOffset);
    if (!w) return 0;
    gint64 old = w->getTsLastSave();
    w->setProperty("ts_lastsave", std::to_string(ts));
    return old;
}

CtWidgetDesc CtNodeContent::getWidgetDescAt(int charOffset) const
{
    const CtWidgetDesc* w = _widgetAt(charOffset);
    return w ? *w : CtWidgetDesc(); // not found — type==None
}

// Insert widget
int CtNodeContent::insertWidget(int offset, const CtWidgetDesc& widget)
{
    auto location = getElementAtOffset(offset);

    if (!location.valid) {
        if (_elements.empty() && offset == 0) {
            _elements.push_back(CtContentElement(widget));
            return 0;
        }
        throw std::out_of_range("Insert widget offset out of bounds");
    }

    if (location.elementIndex >= _elements.size()) {
        _elements.push_back(CtContentElement(widget));
        return offset;
    }

    auto& elem = _elements[location.elementIndex];

    if (elem.isWidget() || location.offsetInElement == 0) {
        _elements.insert(_elements.begin() + location.elementIndex, CtContentElement(widget));
    } else if (elem.isTextSpan() && location.offsetInElement == elem.textSpan.text.length()) {
        _elements.insert(_elements.begin() + location.elementIndex + 1, CtContentElement(widget));
    } else {
        // Split text span
        _splitSpanAtOffset(location.elementIndex, location.offsetInElement);
        _elements.insert(_elements.begin() + location.elementIndex + 1, CtContentElement(widget));
    }

    return offset;
}

// Remove widget
CtWidgetDesc CtNodeContent::removeWidget(int offset)
{
    auto location = getElementAtOffset(offset);

    if (!location.valid || location.elementIndex >= _elements.size()) {
        return CtWidgetDesc();
    }

    auto& elem = _elements[location.elementIndex];
    if (!elem.isWidget()) {
        return CtWidgetDesc();
    }

    CtWidgetDesc widget = elem.widget;
    _elements.erase(_elements.begin() + location.elementIndex);

    // Merge adjacent text spans
    if (location.elementIndex > 0 && location.elementIndex < _elements.size()) {
        _mergeAdjacentSpans(location.elementIndex - 1);
    }

    return widget;
}

// Re-insert deleted content
void CtNodeContent::reinsertContent(const CtDeletedContent& deleted)
{
    if (deleted.isEmpty()) {
        return;
    }

    // Split any existing span at the insertion point so element-level
    // insertion lands at the correct character offset
    auto splitLoc = getElementAtOffset(deleted.startOffset);
    if (splitLoc.valid && splitLoc.offsetInElement > 0 &&
        splitLoc.elementIndex < _elements.size() &&
        _elements[splitLoc.elementIndex].isTextSpan()) {
        _splitSpanAtOffset(splitLoc.elementIndex, splitLoc.offsetInElement);
    }

    int offset = deleted.startOffset;
    for (const auto& elem : deleted.elements) {
        auto location = getElementAtOffset(offset);
        if (!location.valid) {
            _elements.push_back(elem);
        } else if (location.elementIndex >= _elements.size()) {
            _elements.push_back(elem);
        } else {
            _elements.insert(_elements.begin() + location.elementIndex, elem);
        }
        offset += static_cast<int>(elem.length());
    }

    // Merge adjacent spans across the whole reinserted range
    const size_t maxPairs = deleted.elements.size() + 1;
    if (deleted.startOffset > 0) {
        auto loc = getElementAtOffset(deleted.startOffset - 1);
        if (loc.valid) {
            _mergeAdjacentSpans(loc.elementIndex, maxPairs);
        }
    } else {
        _mergeAdjacentSpans(0, maxPairs);
    }
}

// Restore previous format state using offset-based span lookup
void CtNodeContent::restoreFormat(int start, int /*length*/, const std::string& attribute, const CtFormatChange& change)
{
    for (const auto& spanChange : change.changes) {
        // Split at span boundaries so we can restore the exact sub-range
        auto loc = getElementAtOffset(spanChange.spanOffset);
        if (!loc.valid) continue;

        // Split at start if mid-span
        if (loc.offsetInElement > 0 && _elements[loc.elementIndex].isTextSpan()) {
            _splitSpanAtOffset(loc.elementIndex, loc.offsetInElement);
            loc = getElementAtOffset(spanChange.spanOffset);
            if (!loc.valid) continue;
        }

        // Split at end if mid-span
        auto endLoc = getElementAtOffset(spanChange.spanOffset + spanChange.spanLength);
        if (endLoc.valid && endLoc.offsetInElement > 0 &&
            endLoc.elementIndex < _elements.size() &&
            _elements[endLoc.elementIndex].isTextSpan()) {
            _splitSpanAtOffset(endLoc.elementIndex, endLoc.offsetInElement);
        }

        // Now restore the attribute on all text spans and objects in [spanOffset, spanOffset+spanLength)
        size_t idx = loc.elementIndex;
        int remaining = spanChange.spanLength;
        while (remaining > 0 && idx < _elements.size()) {
            auto& elem = _elements[idx];
            int elemLen = static_cast<int>(elem.length());
            if (elem.isTextSpan()) {
                if (spanChange.hadAttribute) {
                    elem.textSpan.setAttribute(attribute, spanChange.oldValue);
                } else {
                    elem.textSpan.removeAttribute(attribute);
                }
            }
            else if (isFormatOfObjects(attribute)) {
                if (spanChange.hadAttribute) elem.widget.setProperty(attribute, spanChange.oldValue);
                else elem.widget.properties.erase(attribute);
            }
            remaining -= elemLen;
            ++idx;
        }
    }

    // Merge adjacent spans across the whole restored range
    auto loc = getElementAtOffset(start);
    if (loc.valid) {
        const size_t firstIndex = loc.elementIndex > 0 ? loc.elementIndex - 1 : 0;
        _mergeAdjacentSpans(firstIndex, change.changes.size() * 2 + 2);
    }
}

// Helper: Merge adjacent text spans with same attributes around an edit.
// Only maxPairs non-merging boundaries are inspected from startIndex on;
// walking to the end of the document would make every keystroke O(spans).
void CtNodeContent::_mergeAdjacentSpans(size_t startIndex, size_t maxPairs)
{
    for (size_t pairsLeft = maxPairs; pairsLeft > 0 && startIndex + 1 < _elements.size(); ) {
        auto& current = _elements[startIndex];
        auto& next = _elements[startIndex + 1];

        if (current.isTextSpan() && next.isTextSpan() &&
            _spansHaveSameAttributes(current.textSpan, next.textSpan)) {
            current.textSpan.text += next.textSpan.text;
            _elements.erase(_elements.begin() + startIndex + 1);
        } else {
            ++startIndex;
            --pairsLeft;
        }
    }
}

// Helper: Split text span at offset
void CtNodeContent::_splitSpanAtOffset(size_t elementIndex, size_t offsetInElement)
{
    if (elementIndex >= _elements.size()) {
        return;
    }

    auto& elem = _elements[elementIndex];
    if (!elem.isTextSpan()) {
        return;
    }

    auto& span = elem.textSpan;
    if (offsetInElement == 0 || offsetInElement >= span.text.length()) {
        return;
    }

    Glib::ustring afterText = span.text.substr(offsetInElement);
    span.text = span.text.substr(0, offsetInElement);

    _elements.insert(_elements.begin() + elementIndex + 1,
                     CtContentElement(CtTextSpan(afterText, span.attributes)));
}

// Helper: Check if two spans have same attributes
bool CtNodeContent::_spansHaveSameAttributes(const CtTextSpan& a, const CtTextSpan& b) const
{
    return a.attributes == b.attributes;
}

// Parse XML to create content model
CtNodeContent CtNodeContent::fromXml(const Glib::ustring& xml, CtMainWin* /*pCtMainWin*/)
{
    CtNodeContent content;

    if (xml.empty()) {
        return content;
    }

    try {
        // Remove XML declaration if present (causes issues when wrapping)
        Glib::ustring cleanXml = xml;
        size_t declPos = cleanXml.find("<?xml");
        if (declPos != Glib::ustring::npos) {
            size_t declEnd = cleanXml.find("?>", declPos);
            if (declEnd != Glib::ustring::npos) {
                cleanXml.erase(declPos, declEnd - declPos + 2);
            }
        }

        // Trim whitespace
        size_t startPos = cleanXml.find_first_not_of(" \t\n\r");
        if (startPos != Glib::ustring::npos) {
            cleanXml = cleanXml.substr(startPos);
        }

        // Check if XML already has <node> root - if so, use it directly
        // Otherwise wrap in <node> for parsing
        Glib::ustring wrappedXml;
        if (cleanXml.find("<node>") == 0 || cleanXml.find("<node ") == 0) {
            // Already has <node> root, use as-is
            wrappedXml = cleanXml;
        } else {
            // Wrap in <node> root
            wrappedXml = "<node>" + cleanXml + "</node>";
        }

        // Parse XML
        xmlpp::DomParser parser;
        parse_memory_lenient(parser, wrappedXml);

        if (!parser) {
            spdlog::error("CtNodeContent::fromXml: XML parsing failed");
            return content;
        }

        const xmlpp::Element* root = parser.get_document()->get_root_node();
        if (!root) {
            spdlog::error("CtNodeContent::fromXml: no root element");
            return content;
        }

        // Iterate through child nodes
        for (const xmlpp::Node* node : root->get_children()) {
            const xmlpp::Element* element = dynamic_cast<const xmlpp::Element*>(node);
            if (!element) {
                continue;
            }

            Glib::ustring nodeName = element->get_name();

            if (nodeName == "rich_text") {
                // Parse text span
                std::map<std::string, std::string> attributes;

                // Extract attributes
                for (const auto& attr : element->get_attributes()) {
                    attributes[attr->get_name()] = attr->get_value();
                }

                // Extract text content (unescaping is handled by libxml++)
                Glib::ustring text;
                const xmlpp::TextNode* textNode = element->get_child_text();
                if (textNode) {
                    text = textNode->get_content();
                }

                // Insert text span into content
                content.insertText(content.length(), text, attributes);
            }
            else if (nodeName == "encoded_png" || nodeName == "codebox" ||
                     nodeName == "table") {
                // Parse widget
                CtWidgetDesc widget;

                // Determine widget type
                if (nodeName == "encoded_png") {
                    widget.type = CtAnchWidgType::ImagePng;
                } else if (nodeName == "codebox") {
                    widget.type = CtAnchWidgType::CodeBox;
                } else if (nodeName == "table") {
                    const Glib::ustring isRichStr  = element->get_attribute_value("is_rich");
                    const Glib::ustring isLightStr = element->get_attribute_value("is_light");
                    if (!isRichStr.empty() && isRichStr == "1") {
                        widget.type = CtAnchWidgType::TableRich;
                    } else if (!isLightStr.empty() && isLightStr == "1") {
                        widget.type = CtAnchWidgType::TableLight;
                    } else {
                        widget.type = CtAnchWidgType::TableHeavy;
                    }
                }

                // Extract properties from XML attributes
                for (const auto& attr : element->get_attributes()) {
                    widget.setProperty(attr->get_name(), attr->get_value());
                }
                // anchors, LaTeX and embedded files are written as encoded_png too
                if (widget.type == CtAnchWidgType::ImagePng) {
                    if (!widget.getProperty("anchor").empty()) {
                        widget.type = CtAnchWidgType::ImageAnchor;
                    } else if (widget.getProperty("filename") == "__ct_special.tex") { // CtImageLatex::LatexSpecialFilename
                        widget.type = CtAnchWidgType::ImageLatex;
                    } else if (widget.getProperty("filename") == "__ct_horiz_line") { // CtHorizLine::SpecialFilename
                        widget.type = CtAnchWidgType::HorizLine;
                    } else if (!widget.getProperty("filename").empty()) {
                        widget.type = CtAnchWidgType::ImageEmbFile;
                    }
                }

                // Extract content based on widget type
                if (nodeName == "table") {
                    if (widget.type == CtAnchWidgType::TableRich) {
                        // Rich table: each <cell> contains <rich_text> and widget children
                        for (const xmlpp::Node* pNodeRow : element->get_children("row")) {
                            std::vector<CtCellContent> row;
                            for (const xmlpp::Node* pNodeCell : static_cast<const xmlpp::Element*>(pNodeRow)->get_children("cell")) {
                                const xmlpp::Element* cellElem = dynamic_cast<const xmlpp::Element*>(pNodeCell);
                                if (cellElem) row.push_back(cell_from_element(cellElem));
                            }
                            if (!row.empty()) {
                                widget.richTableData.push_back(std::move(row));
                            }
                        }
                        // Move header row from last to first
                        if (!widget.richTableData.empty()) {
                            widget.richTableData.insert(widget.richTableData.begin(), widget.richTableData.back());
                            widget.richTableData.pop_back();
                        }
                    } else {
                        // Plain table: each <cell> has a text node
                        for (const xmlpp::Node* pNodeRow : element->get_children("row")) {
                            std::vector<Glib::ustring> row;
                            for (const xmlpp::Node* pNodeCell : pNodeRow->get_children("cell")) {
                                const xmlpp::Element* cellElem = dynamic_cast<const xmlpp::Element*>(pNodeCell);
                                if (cellElem) {
                                    const xmlpp::TextNode* pTextNode = cellElem->get_child_text();
                                    const Glib::ustring cellContent = pTextNode ? pTextNode->get_content() : "";
                                    row.push_back(cellContent);
                                }
                            }
                            if (!row.empty()) {
                                widget.tableData.push_back(row);
                            }
                        }
                        // Move header row from last to first
                        if (!widget.tableData.empty()) {
                            widget.tableData.insert(widget.tableData.begin(), widget.tableData.back());
                            widget.tableData.pop_back();
                        }
                    }
                } else {
                    // Extract text content for other widgets (images, codeboxes)
                    const xmlpp::TextNode* textNode = element->get_child_text();
                    if (textNode) {
                        Glib::ustring textContent = textNode->get_content();
                        if (!textContent.empty()) {
                            widget.contentData = textContent.raw();
                            // Keep in properties for backward compatibility during transition
                            widget.setProperty("_content", textContent.raw());
                        }
                    }
                }

                // Insert widget at its char_offset position so the model
                // is correct regardless of whether the XML has text and
                // widgets interleaved or all text first.
                {
                    const int charOff = std::min(widget.getCharOffset(), static_cast<int>(content.length()));
                    content.insertWidget(charOff, widget);
                }
            }
        }

        spdlog::debug("CtNodeContent::fromXml: parsed {} elements", content.getElements().size());
        return content;
    }
    catch (const std::exception& e) {
        // a part of a page must not look like the page
        spdlog::error("CtNodeContent::fromXmlElement: exception: {}", e.what());
        throw;
    }
}

Glib::ustring CtCellContent::toXml() const
{
    Glib::ustring xml;
    for (const auto& span : textSpans) {
        xml += "<rich_text";
        for (const auto& attr : span.attributes) {
            if (!attr.second.empty()) {
                xml += " " + attr.first + "=\"" + str::xml_escape(attr.second) + "\"";
            }
        }
        xml += ">";
        xml += str::xml_escape(span.text);
        xml += "</rich_text>";
    }
    for (const auto& wd : embeddedWidgets) {
        xml += wd.toXml();
    }
    return xml;
}

CtCellContent CtCellContent::fromXml(const Glib::ustring& xml)
{
    CtCellContent cell;
    if (xml.empty()) return cell;

    try {
        Glib::ustring wrapped = "<cell>" + xml + "</cell>";
        xmlpp::DomParser parser;
        parse_memory_lenient(parser, wrapped);
        if (!parser) return cell;

        const xmlpp::Element* root = parser.get_document()->get_root_node();
        if (!root) return cell;

        cell = cell_from_element(root);
    }
    catch (const std::exception& e) {
        spdlog::error("CtCellContent::fromXml: {}", e.what());
    }
    return cell;
}

int CtWidgetDesc::_intProperty(const char* key, int defaultValue) const
{
    return CtStrUtil::stoi_or_default(getProperty(key), defaultValue);
}

gint64 CtWidgetDesc::_int64Property(const char* key) const
{
    return CtStrUtil::stoll_or_default(getProperty(key), 0);
}

Glib::ustring CtWidgetDesc::toXml(int charOffset) const
{
    Glib::ustring xml;
    const std::string offsetStr = (charOffset >= 0) ? std::to_string(charOffset) : "";

    auto emitProp = [&](const std::pair<std::string, std::string>& prop) {
        if (prop.first == "char_offset" && !offsetStr.empty()) {
            xml += " char_offset=\"" + offsetStr + "\"";
        } else {
            xml += " " + prop.first + "=\"" + str::xml_escape(prop.second) + "\"";
        }
    };

    if (type == CtAnchWidgType::ImagePng ||
        type == CtAnchWidgType::ImageAnchor ||
        type == CtAnchWidgType::ImageLatex ||
        type == CtAnchWidgType::ImageEmbFile ||
        type == CtAnchWidgType::HorizLine) {
        xml += "<encoded_png";
        for (const auto& prop : properties) {
            if (prop.first != "_content") emitProp(prop);
        }
        const std::string content = getContent();
        if (!content.empty()) {
            xml += ">";
            xml += CtAnchWidgType::ImageLatex == type ? str::xml_escape(content) : content; // the others are base64
            xml += "</encoded_png>";
        } else {
            xml += "/>";
        }
    }
    else if (type == CtAnchWidgType::CodeBox) {
        xml += "<codebox";
        for (const auto& prop : properties) {
            if (prop.first != "_content") emitProp(prop);
        }
        const std::string content = getContent();
        if (!content.empty()) {
            xml += ">";
            xml += str::xml_escape(content);
            xml += "</codebox>";
        } else {
            xml += "/>";
        }
    }
    else if (type == CtAnchWidgType::TableLight ||
             type == CtAnchWidgType::TableHeavy ||
             type == CtAnchWidgType::TableRich) {
        xml += "<table";
        for (const auto& prop : properties) {
            if (prop.first != "_content" && prop.first != "is_rich") emitProp(prop);
        }

        if (type == CtAnchWidgType::TableRich && hasRichTableData()) {
            xml += " is_rich=\"1\">";
            // Data rows first (skip header at index 0), then header last
            for (size_t rowIdx = 1; rowIdx < richTableData.size(); ++rowIdx) {
                xml += "<row>";
                for (const auto& cell : richTableData[rowIdx]) {
                    xml += "<cell>";
                    xml += cell.toXml();
                    xml += "</cell>";
                }
                xml += "</row>";
            }
            if (!richTableData.empty()) {
                xml += "<row>";
                for (const auto& cell : richTableData[0]) {
                    xml += "<cell>";
                    xml += cell.toXml();
                    xml += "</cell>";
                }
                xml += "</row>";
            }
            xml += "</table>";
        } else if (!tableData.empty()) {
            xml += ">";
            for (size_t rowIdx = 1; rowIdx < tableData.size(); ++rowIdx) {
                xml += "<row>";
                for (const auto& cell : tableData[rowIdx]) {
                    xml += "<cell>";
                    xml += str::xml_escape(cell);
                    xml += "</cell>";
                }
                xml += "</row>";
            }
            if (!tableData.empty()) {
                xml += "<row>";
                for (const auto& cell : tableData[0]) {
                    xml += "<cell>";
                    xml += str::xml_escape(cell);
                    xml += "</cell>";
                }
                xml += "</row>";
            }
            xml += "</table>";
        } else {
            xml += "/>";
        }
    }
    return xml;
}

CtWidgetDesc CtWidgetDesc::fromXml(const Glib::ustring& xml)
{
    CtWidgetDesc widget;
    if (xml.empty()) return widget;

    try {
        Glib::ustring wrapped = "<root>" + xml + "</root>";
        xmlpp::DomParser parser;
        parse_memory_lenient(parser, wrapped);
        if (!parser) return widget;

        xmlpp::Element* root = parser.get_document()->get_root_node();
        if (!root) return widget;

        xmlpp::Element* element = nullptr;
        for (xmlpp::Node* node : root->get_children()) {
            element = dynamic_cast<xmlpp::Element*>(node);
            if (element) break;
        }
        if (!element) return widget;

        const std::string nodeName = element->get_name();

        if (nodeName == "encoded_png" || nodeName == "codebox") {
            return object_from_element(element);
        } else if (nodeName == "table") {
            const Glib::ustring isRichStr = element->get_attribute_value("is_rich");
            const Glib::ustring isLightStr = element->get_attribute_value("is_light");
            if (!isRichStr.empty() && isRichStr == "1") {
                widget.type = CtAnchWidgType::TableRich;
            } else if (!isLightStr.empty() && isLightStr == "1") {
                widget.type = CtAnchWidgType::TableLight;
            } else {
                widget.type = CtAnchWidgType::TableHeavy;
            }
        }

        for (const auto& attr : element->get_attributes()) {
            widget.setProperty(attr->get_name(), attr->get_value());
        }

        if (nodeName == "table") {
            if (widget.type == CtAnchWidgType::TableRich) {
                for (xmlpp::Node* pNodeRow : element->get_children("row")) {
                    std::vector<CtCellContent> row;
                    for (xmlpp::Node* pNodeCell : static_cast<xmlpp::Element*>(pNodeRow)->get_children("cell")) {
                        const auto pCell = static_cast<xmlpp::Element*>(pNodeCell);
                        row.push_back(cell_from_element(pCell));
                    }
                    if (!row.empty()) widget.richTableData.push_back(std::move(row));
                }
                if (!widget.richTableData.empty()) {
                    widget.richTableData.insert(widget.richTableData.begin(), widget.richTableData.back());
                    widget.richTableData.pop_back();
                }
            } else {
                for (const xmlpp::Node* pNodeRow : element->get_children("row")) {
                    std::vector<Glib::ustring> row;
                    for (const xmlpp::Node* pNodeCell : pNodeRow->get_children("cell")) {
                        const xmlpp::Element* cellElem = dynamic_cast<const xmlpp::Element*>(pNodeCell);
                        if (cellElem) {
                            const xmlpp::TextNode* tn = cellElem->get_child_text();
                            row.push_back(tn ? Glib::ustring(tn->get_content()) : Glib::ustring(""));
                        }
                    }
                    if (!row.empty()) widget.tableData.push_back(row);
                }
                if (!widget.tableData.empty()) {
                    widget.tableData.insert(widget.tableData.begin(), widget.tableData.back());
                    widget.tableData.pop_back();
                }
            }
        }
    }
    catch (const std::exception& e) {
        spdlog::error("CtWidgetDesc::fromXml: {}", e.what());
    }
    return widget;
}

// Serialize content model to XML
Glib::ustring CtNodeContent::toXml() const
{
    if (_elements.empty()) {
        return "";
    }

    Glib::ustring xml;
    int runningOffset = 0;

    for (const auto& elem : _elements) {
        if (elem.isTextSpan()) {
            const auto& span = elem.textSpan;

            // Build <rich_text> element
            xml += "<rich_text";

            // Add attributes in TAG_PROPERTIES order for consistent output
            for (const auto& tag_prop : CtConst::TAG_PROPERTIES) {
                auto it = span.attributes.find(std::string(tag_prop));
                if (it != span.attributes.end() && !it->second.empty()) {
                    xml += " " + it->first + "=\"" + str::xml_escape(it->second) + "\"";
                }
            }

            xml += ">";

            // Add text content (XML-escaped)
            xml += str::xml_escape(span.text);
            xml += "</rich_text>";
            runningOffset += span.text.size();
        }
        else {
            xml += elem.widget.toXml(runningOffset);
            runningOffset += 1;
        }
    }

    return xml;
}

// Extract formatting attributes from a GTK TextIter
// Uses the same logic as CtTextIterUtil::rich_text_attributes_update
// Made non-static so it can be used from ct_text_commands.cc for signal capture
std::map<std::string, std::string> extractAttributesFromIter(const Gtk::TextIter& iter)
{
    std::map<std::string, std::string> attributes;

    // Get all tags at this position
    auto tags = iter.get_tags();

    for (const auto& tag : tags) {
        Glib::ustring tag_name = tag->property_name();

        if (tag_name.empty() || tag_name == CtConst::GTKSPELLCHECK_TAG_NAME) {
            continue;
        }

        // Extract attribute name and value based on tag name prefix
        // Pattern: "prefix_value", extract the value after the prefix
        if (str::startswith(tag_name, CtConst::TAG_WEIGHT_PREFIX)) {
            attributes[CtConst::TAG_WEIGHT] = tag_name.substr(7); // "weight_" = 7 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_FOREGROUND_PREFIX)) {
            attributes[CtConst::TAG_FOREGROUND] = tag_name.substr(11); // "foreground_" = 11 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_BACKGROUND_PREFIX)) {
            attributes[CtConst::TAG_BACKGROUND] = tag_name.substr(11); // "background_" = 11 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_SCALE_PREFIX)) {
            attributes[CtConst::TAG_SCALE] = tag_name.substr(6); // "scale_" = 6 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_INVISIBLE_PREFIX)) {
            attributes[CtConst::TAG_INVISIBLE] = tag_name.substr(10); // "invisible_" = 10 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_JUSTIFICATION_PREFIX)) {
            attributes[CtConst::TAG_JUSTIFICATION] = tag_name.substr(14); // "justification_" = 14 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_STYLE_PREFIX)) {
            attributes[CtConst::TAG_STYLE] = tag_name.substr(6); // "style_" = 6 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_UNDERLINE_PREFIX)) {
            attributes[CtConst::TAG_UNDERLINE] = tag_name.substr(10); // "underline_" = 10 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_STRIKETHROUGH_PREFIX)) {
            attributes[CtConst::TAG_STRIKETHROUGH] = tag_name.substr(14); // "strikethrough_" = 14 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_INDENT_PREFIX)) {
            attributes[CtConst::TAG_INDENT] = tag_name.substr(7); // "indent_" = 7 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_LINK_PREFIX)) {
            attributes[CtConst::TAG_LINK] = tag_name.substr(5); // "link_" = 5 chars
        }
        else if (str::startswith(tag_name, CtConst::TAG_FAMILY_PREFIX)) {
            attributes[CtConst::TAG_FAMILY] = tag_name.substr(7); // "family_" = 7 chars
        }
    }

    return attributes;
}

// buildContentFromBuffer() is implemented in ct_buffer_converter.cc
// (needs access to CtAnchoredWidget methods, solved via ct_main_win.h inclusion there)


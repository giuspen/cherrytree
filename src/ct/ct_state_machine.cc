/*
 * ct_state_machine.cc
 *
 * Copyright 2009-2027
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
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

#include "ct_state_machine.h"
#include "ct_main_win.h"
#include "ct_misc_utils.h"
#include <algorithm>
#include <cstring>

namespace {

bool pixbufs_equal(const Glib::RefPtr<Gdk::Pixbuf>& lhs, const Glib::RefPtr<Gdk::Pixbuf>& rhs)
{
    if (lhs.get() == rhs.get()) return true;
    if (not lhs or not rhs) return false;
    const gsize len = lhs->get_byte_length();
    return len == rhs->get_byte_length() and
           0 == std::memcmp(lhs->get_pixels(), rhs->get_pixels(), len * sizeof(guint8));
}

int utf8_common_prefix_chars(const Glib::ustring& a, const Glib::ustring& b, int maxChars)
{
    const char* pa = a.data();
    const char* pb = b.data();
    const char* aEnd = pa + a.bytes();
    const char* bEnd = pb + b.bytes();
    int matched = 0;
    while (matched < maxChars and pa < aEnd and pb < bEnd) {
        if (g_utf8_get_char(pa) != g_utf8_get_char(pb)) break;
        pa = g_utf8_next_char(pa);
        pb = g_utf8_next_char(pb);
        ++matched;
    }
    return matched;
}

int utf8_common_suffix_chars(const Glib::ustring& a, const Glib::ustring& b, int maxChars)
{
    const char* aStart = a.data();
    const char* bStart = b.data();
    const char* pa = aStart + a.bytes();
    const char* pb = bStart + b.bytes();
    int matched = 0;
    while (matched < maxChars and pa > aStart and pb > bStart) {
        pa = g_utf8_prev_char(pa);
        pb = g_utf8_prev_char(pb);
        if (g_utf8_get_char(pa) != g_utf8_get_char(pb)) break;
        ++matched;
    }
    return matched;
}

std::vector<std::pair<std::string, std::string>> attrs_map_to_sorted_vec(const CtCurrAttributesMap& attrMap)
{
    std::vector<std::pair<std::string, std::string>> out;
    out.reserve(attrMap.size());
    for (const auto& kv : attrMap) {
        if (not kv.second.empty()) {
            out.emplace_back(std::string{kv.first}, kv.second);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool elements_equal(const std::vector<CtUndoBufferElement>& lhs, const std::vector<CtUndoBufferElement>& rhs)
{
    if (lhs.size() != rhs.size()) return false;
    for (size_t i = 0; i < lhs.size(); ++i) {
        const auto& a = lhs[i];
        const auto& b = rhs[i];
        if (a.is_widget() != b.is_widget()) return false;
        if (a.is_widget()) {
            if (not a.widgetState->equal(b.widgetState)) return false;
        }
        else {
            if (a.textSpan.get() != b.textSpan.get()) {
                if (not a.textSpan or not b.textSpan or *a.textSpan != *b.textSpan) return false;
            }
        }
    }
    return true;
}

void share_widget_payload(CtAnchoredWidgetState& target, const CtAnchoredWidgetState& source)
{
    if (auto* t = dynamic_cast<CtAnchoredWidgetState_ImagePng*>(&target)) {
        if (auto* s = dynamic_cast<const CtAnchoredWidgetState_ImagePng*>(&source)) {
            t->pixbuf = s->pixbuf;
        }
    }
    else if (auto* t = dynamic_cast<CtAnchoredWidgetState_EmbFile*>(&target)) {
        if (auto* s = dynamic_cast<const CtAnchoredWidgetState_EmbFile*>(&source)) {
            t->rawBlob = s->rawBlob;
        }
    }
    else if (auto* t = dynamic_cast<CtAnchoredWidgetState_Codebox*>(&target)) {
        if (auto* s = dynamic_cast<const CtAnchoredWidgetState_Codebox*>(&source)) {
            t->content = s->content;
        }
    }
    else if (auto* t = dynamic_cast<CtAnchoredWidgetState_TableCommon*>(&target)) {
        if (auto* s = dynamic_cast<const CtAnchoredWidgetState_TableCommon*>(&source)) {
            t->rows = s->rows;
        }
    }
}

std::shared_ptr<CtAnchoredWidgetState> capture_and_reuse_widget_state(
    CtAnchoredWidget* widget,
    const std::list<std::shared_ptr<CtAnchoredWidgetState>>* pPrevStates)
{
    // Avoid copying ImagePng pixbuf when an identical state already exists in prevState.
    if (pPrevStates) {
        if (auto* pImage = dynamic_cast<CtImagePng*>(widget)) {
            const int offset = pImage->getOffset();
            const std::string& just = pImage->getJustification();
            const Glib::ustring& link = pImage->get_link();
            const auto livePixbuf = pImage->get_pixbuf();
            for (const auto& prev : *pPrevStates) {
                auto* prevImg = dynamic_cast<CtAnchoredWidgetState_ImagePng*>(prev.get());
                if (prevImg and prevImg->link == link and prevImg->justification == just and
                    pixbufs_equal(livePixbuf, prevImg->pixbuf))
                {
                    if (prevImg->charOffset == offset) {
                        return prev;
                    }
                    return std::make_shared<CtAnchoredWidgetState_ImagePng>(offset, just, link, prevImg->pixbuf);
                }
            }
        }
    }

    auto newState = widget->get_state();
    if (pPrevStates and newState) {
        for (const auto& prev : *pPrevStates) {
            if (newState->equal(prev)) {
                return prev;
            }
            if (newState->same_payload(*prev)) {
                share_widget_payload(*newState, *prev);
                break;
            }
        }
    }
    return newState;
}

void share_unchanged_text_spans(std::vector<CtUndoBufferElement>& newElements,
                                const std::vector<CtUndoBufferElement>& prevElements)
{
    const size_t minSize = std::min(newElements.size(), prevElements.size());
    size_t prefix = 0;
    while (prefix < minSize) {
        if (newElements[prefix].is_widget() or prevElements[prefix].is_widget()) {
            if (newElements[prefix].is_widget() and prevElements[prefix].is_widget() and
                newElements[prefix].widgetState->same_payload(*prevElements[prefix].widgetState))
            {
                ++prefix;
                continue;
            }
            break;
        }
        if (*newElements[prefix].textSpan == *prevElements[prefix].textSpan) {
            newElements[prefix].textSpan = prevElements[prefix].textSpan;
            ++prefix;
        }
        else {
            break;
        }
    }
    size_t suffix = 0;
    while (prefix + suffix < minSize) {
        const size_t ni = newElements.size() - 1 - suffix;
        const size_t pi = prevElements.size() - 1 - suffix;
        if (newElements[ni].is_widget() or prevElements[pi].is_widget()) {
            if (newElements[ni].is_widget() and prevElements[pi].is_widget() and
                newElements[ni].widgetState->same_payload(*prevElements[pi].widgetState))
            {
                ++suffix;
                continue;
            }
            break;
        }
        if (*newElements[ni].textSpan == *prevElements[pi].textSpan) {
            newElements[ni].textSpan = prevElements[pi].textSpan;
            ++suffix;
        }
        else {
            break;
        }
    }
}

} // namespace

CtUndoBufferDiff ct_compute_undo_diff(const std::vector<CtUndoBufferElement>& oldElements,
                                      const std::vector<CtUndoBufferElement>& newElements)
{
    CtUndoBufferDiff diff;
    for (const auto& e : oldElements) diff.oldTotalLen += e.char_length();
    for (const auto& e : newElements) diff.newTotalLen += e.char_length();

    // Forward prefix walk
    int prefixLen = 0;
    size_t oi = 0, ni = 0;
    int oOff = 0, nOff = 0;
    while (oi < oldElements.size() and ni < newElements.size()) {
        const auto& oe = oldElements[oi];
        const auto& ne = newElements[ni];
        if (oe.is_widget() != ne.is_widget()) break;
        if (oe.is_widget()) {
            if (not oe.widgetState->same_payload(*ne.widgetState)) break;
            ++prefixLen;
            ++oi;
            ++ni;
            oOff = 0;
            nOff = 0;
            continue;
        }
        if (not oe.textSpan or not ne.textSpan) break;
        if (not oe.textSpan->same_attributes(*ne.textSpan)) break;
        const int oRem = oe.textSpan->charLength - oOff;
        const int nRem = ne.textSpan->charLength - nOff;
        const int maxCmp = std::min(oRem, nRem);
        const Glib::ustring oSub = (oOff == 0 and oRem == oe.textSpan->charLength) ? oe.textSpan->text : oe.textSpan->text.substr(oOff);
        const Glib::ustring nSub = (nOff == 0 and nRem == ne.textSpan->charLength) ? ne.textSpan->text : ne.textSpan->text.substr(nOff);
        const int matched = utf8_common_prefix_chars(oSub, nSub, maxCmp);
        prefixLen += matched;
        if (matched < maxCmp) break;
        oOff += matched;
        nOff += matched;
        if (oOff >= oe.textSpan->charLength) { ++oi; oOff = 0; }
        if (nOff >= ne.textSpan->charLength) { ++ni; nOff = 0; }
    }

    // Backward suffix walk (never crossing prefixLen)
    const int maxSuffix = std::min(diff.oldTotalLen, diff.newTotalLen) - prefixLen;
    int suffixLen = 0;
    size_t oEndIdx = oldElements.size();
    size_t nEndIdx = newElements.size();
    int oBackOff = 0; // chars already consumed from end of element [oEndIdx - 1]
    int nBackOff = 0;
    while (suffixLen < maxSuffix and oEndIdx > 0 and nEndIdx > 0) {
        const auto& oe = oldElements[oEndIdx - 1];
        const auto& ne = newElements[nEndIdx - 1];
        if (oe.is_widget() != ne.is_widget()) break;
        if (oe.is_widget()) {
            if (not oe.widgetState->same_payload(*ne.widgetState)) break;
            ++suffixLen;
            --oEndIdx;
            --nEndIdx;
            oBackOff = 0;
            nBackOff = 0;
            continue;
        }
        if (not oe.textSpan or not ne.textSpan) break;
        if (not oe.textSpan->same_attributes(*ne.textSpan)) break;
        const int oRem = oe.textSpan->charLength - oBackOff;
        const int nRem = ne.textSpan->charLength - nBackOff;
        const int maxCmp = std::min({oRem, nRem, maxSuffix - suffixLen});
        const Glib::ustring oSub = (oBackOff == 0) ? oe.textSpan->text : oe.textSpan->text.substr(0, oRem);
        const Glib::ustring nSub = (nBackOff == 0) ? ne.textSpan->text : ne.textSpan->text.substr(0, nRem);
        const int matched = utf8_common_suffix_chars(oSub, nSub, maxCmp);
        suffixLen += matched;
        if (matched < maxCmp) break;
        oBackOff += matched;
        nBackOff += matched;
        if (oBackOff >= oe.textSpan->charLength) { --oEndIdx; oBackOff = 0; }
        if (nBackOff >= ne.textSpan->charLength) { --nEndIdx; nBackOff = 0; }
    }

    diff.oldStart = prefixLen;
    diff.oldEnd = diff.oldTotalLen - suffixLen;
    diff.newStart = prefixLen;
    diff.newEnd = diff.newTotalLen - suffixLen;
    return diff;
}

bool CtNodeState::has_same_content(const CtNodeState& other) const
{
    if (total_char_count != other.total_char_count) return false;
    if (widgetStates.size() != other.widgetStates.size()) return false;
    const bool widgetsEqual = std::equal(
        widgetStates.begin(), widgetStates.end(),
        other.widgetStates.begin(), other.widgetStates.end(),
        [](const std::shared_ptr<CtAnchoredWidgetState>& lhs, const std::shared_ptr<CtAnchoredWidgetState>& rhs) {
            return lhs.get() == rhs.get() or (lhs and rhs and lhs->equal(rhs));
        });
    if (not widgetsEqual) return false;
    if (elements.get() == other.elements.get()) return true;
    if (not elements or not other.elements) return false;
    return elements_equal(*elements, *other.elements);
}

// ImagePng
CtAnchoredWidgetState_ImagePng::CtAnchoredWidgetState_ImagePng(CtImagePng* image)
 : CtAnchoredWidgetState{image->getOffset(), image->getJustification()}
 , link{image->get_link()}
 , pixbuf{image->get_pixbuf()}
{
}

CtAnchoredWidgetState_ImagePng::CtAnchoredWidgetState_ImagePng(int charOffset,
                                                               const std::string& justification,
                                                               const Glib::ustring& link,
                                                               Glib::RefPtr<Gdk::Pixbuf> sharedPixbuf)
 : CtAnchoredWidgetState{charOffset, justification}
 , link{link}
 , pixbuf{std::move(sharedPixbuf)}
{
}

bool CtAnchoredWidgetState_ImagePng::same_payload(const CtAnchoredWidgetState& other) const
{
    const auto* other_state = dynamic_cast<const CtAnchoredWidgetState_ImagePng*>(&other);
    return other_state and
           justification == other_state->justification and
           link == other_state->link and
           pixbufs_equal(pixbuf, other_state->pixbuf);
}

bool CtAnchoredWidgetState_ImagePng::equal(std::shared_ptr<CtAnchoredWidgetState> state)
{
    return state and charOffset == state->charOffset and same_payload(*state);
}

bool CtAnchoredWidgetState_ImagePng::try_apply_in_place(CtAnchoredWidget* pWidget) const
{
    auto* pImage = dynamic_cast<CtImagePng*>(pWidget);
    if (not pImage or pImage->getJustification() != justification or not pixbufs_equal(pixbuf, pImage->get_pixbuf())) {
        return false;
    }
    if (pImage->get_link() != link) {
        pImage->set_link(link);
        pImage->update_label_widget();
    }
    return true;
}

CtAnchoredWidget* CtAnchoredWidgetState_ImagePng::to_widget(CtMainWin* pCtMainWin)
{
    return new CtImagePng{pCtMainWin, pixbuf->copy(), link, charOffset, justification};
}

// ImageAnchor
CtAnchoredWidgetState_Anchor::CtAnchoredWidgetState_Anchor(CtImageAnchor* anchor)
 : CtAnchoredWidgetState{anchor->getOffset(), anchor->getJustification()}
 , name{anchor->get_anchor_name()}
 , expCollState{anchor->get_exp_coll_state()}
{
}

bool CtAnchoredWidgetState_Anchor::same_payload(const CtAnchoredWidgetState& other) const
{
    const auto* other_state = dynamic_cast<const CtAnchoredWidgetState_Anchor*>(&other);
    return other_state and
           justification == other_state->justification and
           name == other_state->name and
           expCollState == other_state->expCollState;
}

bool CtAnchoredWidgetState_Anchor::equal(std::shared_ptr<CtAnchoredWidgetState> state)
{
    return state and charOffset == state->charOffset and same_payload(*state);
}

CtAnchoredWidget* CtAnchoredWidgetState_Anchor::to_widget(CtMainWin* pCtMainWin)
{
    return new CtImageAnchor{pCtMainWin, name, expCollState, charOffset, justification};
}

// ImageLatex
CtAnchoredWidgetState_Latex::CtAnchoredWidgetState_Latex(CtImageLatex* latex)
 : CtAnchoredWidgetState{latex->getOffset(), latex->getJustification()}
 , text{latex->get_latex_text()}
 , uniqueId{latex->get_unique_id()}
{
}

bool CtAnchoredWidgetState_Latex::same_payload(const CtAnchoredWidgetState& other) const
{
    const auto* other_state = dynamic_cast<const CtAnchoredWidgetState_Latex*>(&other);
    return other_state and
           justification == other_state->justification and
           text == other_state->text and
           uniqueId == other_state->uniqueId;
}

bool CtAnchoredWidgetState_Latex::equal(std::shared_ptr<CtAnchoredWidgetState> state)
{
    return state and charOffset == state->charOffset and same_payload(*state);
}

CtAnchoredWidget* CtAnchoredWidgetState_Latex::to_widget(CtMainWin* pCtMainWin)
{
    return new CtImageLatex{pCtMainWin, text, charOffset, justification, uniqueId};
}

// ImageEmbFile
CtAnchoredWidgetState_EmbFile::CtAnchoredWidgetState_EmbFile(CtImageEmbFile* embFile)
 : CtAnchoredWidgetState{embFile->getOffset(), embFile->getJustification()}
 , fileName{embFile->get_file_name()}
 , rawBlob{std::make_shared<std::string>(embFile->get_raw_blob())}
 , timeSeconds{embFile->get_time()}
 , uniqueId{embFile->get_unique_id()}
 , pathLastMultiFile{embFile->get_pathLastMultiFile()}
{
}

bool CtAnchoredWidgetState_EmbFile::same_payload(const CtAnchoredWidgetState& other) const
{
    const auto* other_state = dynamic_cast<const CtAnchoredWidgetState_EmbFile*>(&other);
    if (not other_state) return false;
    const bool blobEq = (rawBlob.get() == other_state->rawBlob.get()) or
                        (rawBlob and other_state->rawBlob and *rawBlob == *other_state->rawBlob);
    return justification == other_state->justification and
           fileName == other_state->fileName and
           blobEq and
           timeSeconds == other_state->timeSeconds and
           uniqueId == other_state->uniqueId and
           pathLastMultiFile == other_state->pathLastMultiFile;
}

bool CtAnchoredWidgetState_EmbFile::equal(std::shared_ptr<CtAnchoredWidgetState> state)
{
    return state and charOffset == state->charOffset and same_payload(*state);
}

CtAnchoredWidget* CtAnchoredWidgetState_EmbFile::to_widget(CtMainWin* pCtMainWin)
{
    return new CtImageEmbFile{pCtMainWin, fileName, rawBlob ? *rawBlob : std::string{}, timeSeconds, charOffset, justification, uniqueId, pathLastMultiFile};
}

// Codebox
CtAnchoredWidgetState_Codebox::CtAnchoredWidgetState_Codebox(CtCodebox* codebox)
 : CtAnchoredWidgetState{codebox->getOffset(), codebox->getJustification()}
 , content{std::make_shared<Glib::ustring>(codebox->get_text_content())}
 , syntax{codebox->get_syntax_highlighting()}
 , width{codebox->get_frame_width()}
 , height{codebox->get_frame_height()}
 , widthInPixels{codebox->get_width_in_pixels()}
 , brackets{codebox->get_highlight_brackets()}
 , showNum{codebox->get_show_line_numbers()}
{
}

bool CtAnchoredWidgetState_Codebox::same_payload(const CtAnchoredWidgetState& other) const
{
    const auto* other_state = dynamic_cast<const CtAnchoredWidgetState_Codebox*>(&other);
    if (not other_state) return false;
    const bool contentEq = (content.get() == other_state->content.get()) or
                           (content and other_state->content and *content == *other_state->content);
    return justification == other_state->justification and
           syntax == other_state->syntax and
           width == other_state->width and
           height == other_state->height and
           widthInPixels == other_state->widthInPixels and
           brackets == other_state->brackets and
           showNum == other_state->showNum and
           contentEq;
}

bool CtAnchoredWidgetState_Codebox::equal(std::shared_ptr<CtAnchoredWidgetState> state)
{
    return state and charOffset == state->charOffset and same_payload(*state);
}

bool CtAnchoredWidgetState_Codebox::try_apply_in_place(CtAnchoredWidget* pWidget) const
{
    auto* pCodebox = dynamic_cast<CtCodebox*>(pWidget);
    if (not pCodebox or
        pCodebox->getJustification() != justification or
        pCodebox->get_syntax_highlighting() != syntax or
        pCodebox->get_frame_width() != width or
        pCodebox->get_frame_height() != height or
        pCodebox->get_width_in_pixels() != widthInPixels or
        pCodebox->get_highlight_brackets() != brackets or
        pCodebox->get_show_line_numbers() != showNum)
    {
        return false;
    }
    const Glib::ustring newContent = content ? *content : Glib::ustring{};
    if (pCodebox->get_text_content() != newContent) {
        auto buf = pCodebox->get_buffer();
        if (not buf) return false;
        buf->set_text(newContent);
    }
    return true;
}

CtAnchoredWidget* CtAnchoredWidgetState_Codebox::to_widget(CtMainWin* pCtMainWin)
{
    return new CtCodebox{pCtMainWin,
                         content ? *content : Glib::ustring{},
                         syntax,
                         width,
                         height,
                         charOffset,
                         justification,
                         widthInPixels,
                         brackets,
                         showNum};
}

// Table
CtAnchoredWidgetState_TableCommon::CtAnchoredWidgetState_TableCommon(const CtTableCommon* table)
 : CtAnchoredWidgetState{table->getOffset(), table->getJustification()}
 , colWidthDefault{table->get_col_width_default()}
 , colWidths{table->get_col_widths_raw()}
 , currRow{table->current_row()}
 , currCol{table->current_column()}
{
    auto matrix = std::make_shared<std::vector<std::vector<Glib::ustring>>>();
    table->write_strings_matrix(*matrix);
    rows = std::move(matrix);
}

bool CtAnchoredWidgetState_TableCommon::same_payload(const CtAnchoredWidgetState& other) const
{
    const auto* other_state = dynamic_cast<const CtAnchoredWidgetState_TableCommon*>(&other);
    if (not other_state) return false;
    const bool rowsEq = (rows.get() == other_state->rows.get()) or
                        (rows and other_state->rows and *rows == *other_state->rows);
    return justification == other_state->justification and
           colWidthDefault == other_state->colWidthDefault and
           colWidths == other_state->colWidths and
           currRow == other_state->currRow and
           currCol == other_state->currCol and
           rowsEq;
}

bool CtAnchoredWidgetState_TableCommon::equal(std::shared_ptr<CtAnchoredWidgetState> state)
{
    return state and charOffset == state->charOffset and same_payload(*state);
}

bool CtAnchoredWidgetState_TableLight::same_payload(const CtAnchoredWidgetState& other) const
{
    return dynamic_cast<const CtAnchoredWidgetState_TableLight*>(&other) and
           CtAnchoredWidgetState_TableCommon::same_payload(other);
}

bool CtAnchoredWidgetState_TableLight::try_apply_in_place(CtAnchoredWidget* pWidget) const
{
    auto* pTable = dynamic_cast<CtTableLight*>(pWidget);
    if (not pTable or not rows or rows->empty() or rows->front().empty() or
        pTable->getJustification() != justification or
        pTable->get_col_width_default() != colWidthDefault or
        pTable->get_col_widths_raw() != colWidths or
        pTable->get_num_rows() != rows->size() or
        pTable->get_num_columns() != rows->front().size())
    {
        return false;
    }
    for (size_t r = 0; r < rows->size(); ++r) {
        for (size_t c = 0; c < (*rows)[r].size(); ++c) {
            if (pTable->get_cell_text(r, c) != (*rows)[r][c]) {
                pTable->set_cell_text(r, c, (*rows)[r][c]);
            }
        }
    }
    return true;
}

bool CtAnchoredWidgetState_TableHeavy::same_payload(const CtAnchoredWidgetState& other) const
{
    return dynamic_cast<const CtAnchoredWidgetState_TableHeavy*>(&other) and
           CtAnchoredWidgetState_TableCommon::same_payload(other);
}

bool CtAnchoredWidgetState_TableHeavy::try_apply_in_place(CtAnchoredWidget* pWidget) const
{
    auto* pTable = dynamic_cast<CtTableHeavy*>(pWidget);
    if (not pTable or not rows or rows->empty() or rows->front().empty() or
        pTable->getJustification() != justification or
        pTable->get_col_width_default() != colWidthDefault or
        pTable->get_col_widths_raw() != colWidths or
        pTable->get_num_rows() != rows->size() or
        pTable->get_num_columns() != rows->front().size())
    {
        return false;
    }
    for (size_t r = 0; r < rows->size(); ++r) {
        for (size_t c = 0; c < (*rows)[r].size(); ++c) {
            if (not pTable->get_buffer(r, c)) return false;
        }
    }
    for (size_t r = 0; r < rows->size(); ++r) {
        for (size_t c = 0; c < (*rows)[r].size(); ++c) {
            auto buf = pTable->get_buffer(r, c);
            if (buf->get_text() != (*rows)[r][c]) {
                buf->set_text((*rows)[r][c]);
            }
        }
    }
    return true;
}

CtTableLight* CtAnchoredWidgetState_TableCommon::to_widget_light(CtMainWin* pCtMainWin) const
{
    CtTableMatrix tableMatrix;
    if (rows) {
        tableMatrix.reserve(rows->size());
        for (const auto& row : *rows) {
            tableMatrix.push_back(CtTableRow{});
            tableMatrix.back().reserve(row.size());
            for (const auto& cell : row) {
                tableMatrix.back().push_back(new Glib::ustring{cell});
            }
        }
    }
    return new CtTableLight{pCtMainWin,
                            tableMatrix,
                            colWidthDefault,
                            charOffset,
                            justification,
                            colWidths,
                            currRow,
                            currCol};
}

CtTableHeavy* CtAnchoredWidgetState_TableCommon::to_widget_heavy(CtMainWin* pCtMainWin) const
{
    CtTableMatrix tableMatrix;
    if (rows) {
        tableMatrix.reserve(rows->size());
        for (const auto& row : *rows) {
            tableMatrix.push_back(CtTableRow{});
            tableMatrix.back().reserve(row.size());
            for (const auto& cell : row) {
                tableMatrix.back().push_back(new CtTextCell{pCtMainWin, cell, CtConst::TABLE_CELL_TEXT_ID});
            }
        }
    }
    return new CtTableHeavy{pCtMainWin,
                            tableMatrix,
                            colWidthDefault,
                            charOffset,
                            justification,
                            colWidths,
                            currRow,
                            currCol};
}

/*static*/ std::vector<CtUndoBufferElement> CtStateMachine::extract_buffer_elements(
    const CtConfig* pCtConfig,
    const Glib::RefPtr<Gtk::TextBuffer>& pTextBuffer,
    const std::list<CtAnchoredWidget*>& sortedWidgets,
    const std::list<std::shared_ptr<CtAnchoredWidgetState>>& widgetStates)
{
    std::vector<CtUndoBufferElement> elements;
    auto collectGap = [&](int gapStart, int gapEnd) {
        if (gapStart >= gapEnd) return;
        CtTextIterUtil::SerializeFunc f_collect = [&](Gtk::TextIter& start_iter,
                                                      Gtk::TextIter& end_iter,
                                                      CtCurrAttributesMap& curr_attributes,
                                                      CtListInfo* /*pCurrListInfo*/)
        {
            Glib::ustring text = start_iter.get_text(end_iter);
            if (text.empty()) return;
            auto attrs = attrs_map_to_sorted_vec(curr_attributes);
            if (not elements.empty() and not elements.back().is_widget() and
                elements.back().textSpan->attributes == attrs)
            {
                auto merged = std::make_shared<CtUndoTextSpan>(
                    elements.back().textSpan->text + text, std::move(attrs));
                elements.back().textSpan = std::move(merged);
            }
            else {
                elements.push_back(CtUndoBufferElement::make_text(
                    std::make_shared<CtUndoTextSpan>(text, std::move(attrs))));
            }
        };
        CtTextIterUtil::generic_process_slot(pCtConfig, gapStart, gapEnd, pTextBuffer, f_collect);
    };

    int prevEnd = 0;
    auto wsIter = widgetStates.begin();
    for (CtAnchoredWidget* pWidget : sortedWidgets) {
        const int wOff = pWidget->getOffset();
        collectGap(prevEnd, wOff);
        if (wsIter != widgetStates.end()) {
            elements.push_back(CtUndoBufferElement::make_widget(*wsIter));
            ++wsIter;
        }
        prevEnd = wOff + 1;
    }
    const int bufLen = pTextBuffer->get_char_count();
    collectGap(prevEnd, bufLen);
    return elements;
}

std::shared_ptr<CtNodeState> CtStateMachine::capture_node_state(CtTreeIter node,
                                                                const CtNodeState* pPrevState) const
{
    auto state = std::make_shared<CtNodeState>();
    const auto pTextBuffer = node.get_node_text_buffer();
    const auto sortedWidgets = node.get_anchored_widgets();
    const auto* pPrevWidgets = pPrevState ? &pPrevState->widgetStates : nullptr;

    for (CtAnchoredWidget* pWidget : sortedWidgets) {
        state->widgetStates.push_back(capture_and_reuse_widget_state(pWidget, pPrevWidgets));
    }

    auto elems = extract_buffer_elements(_pCtMainWin->get_ct_config(), pTextBuffer, sortedWidgets, state->widgetStates);
    for (const auto& e : elems) state->total_char_count += e.char_length();

    if (pPrevState and pPrevState->elements) {
        if (elements_equal(elems, *pPrevState->elements)) {
            state->elements = pPrevState->elements;
        }
        else {
            share_unchanged_text_spans(elems, *pPrevState->elements);
            state->elements = std::make_shared<const std::vector<CtUndoBufferElement>>(std::move(elems));
        }
    }
    else {
        state->elements = std::make_shared<const std::vector<CtUndoBufferElement>>(std::move(elems));
    }
    return state;
}

CtStateMachine::CtStateMachine(CtMainWin *pCtMainWin)
 : _pCtMainWin{pCtMainWin}
{
    _word_regex = Glib::Regex::create("\\w");
    _go_bk_fw_active = false;
    _not_undoable_timeslot = false;
    _visited_nodes_idx = -1;
}

// State Machine Reset
void CtStateMachine::reset()
{
    _visited_nodes_list.clear();
    _visited_nodes_idx = -1;
    _node_states.clear();
}

// Requested the Previous Visited Node
gint64 CtStateMachine::requested_visited_previous()
{
    if (_visited_nodes_idx <= 0) {
        return -1;
    }
    _visited_nodes_idx -= 1;
    return _visited_nodes_list[_visited_nodes_idx];
}

// Requested the Next Visited Node
gint64 CtStateMachine::requested_visited_next()
{
    if (_visited_nodes_idx != -1 and _visited_nodes_idx < (int)_visited_nodes_list.size() - 1) {
        _visited_nodes_idx += 1;
        return _visited_nodes_list[_visited_nodes_idx];
    }
    return -1;
}

// When a New Node is Selected
void CtStateMachine::node_selected_changed(const gint64 node_id_data_holder)
{
    if (node_id_data_holder <= 0) {
        return;
    }
    if (_pCtMainWin->user_active() and not _go_bk_fw_active) {
        int last_index = (int)_visited_nodes_list.size() - 1;
        if (_visited_nodes_idx != last_index) {
            _visited_nodes_list.erase(_visited_nodes_list.begin() + (_visited_nodes_idx + 1), _visited_nodes_list.begin() + (last_index+1));
        }
        vec::remove(_visited_nodes_list, node_id_data_holder);
        _visited_nodes_list.push_back(node_id_data_holder);
        _visited_nodes_idx = _visited_nodes_list.size() - 1;
    }
    if (not map::exists(_node_states, node_id_data_holder)) {
        CtTreeIter node = _pCtMainWin->curr_tree_iter();
        auto state = capture_node_state(node, nullptr);

        CtNodeStates states;
        states.states.push_back(state);
        states.saved_state = state;
        states.index = 0;     // first state
        states.indicator = 0; // the current buffer state is saved
        _node_states.insert(std::make_pair(node_id_data_holder, states));
    }
}

// Insertion or Removal of text in the given node_id
void CtStateMachine::text_variation(const gint64 node_id_data_holder, const Glib::ustring& varied_text)
{
    // we need to add state if current state is not last one otherwise second undo stop working
    if (not curr_index_is_last_index(node_id_data_holder)) {
        bool saved_not_undoable_timeslot = not_undoable_timeslot_get(); // if comes from paste html
        auto on_scope_exit = scope_guard([&](void*){
            not_undoable_timeslot_set(saved_not_undoable_timeslot);
        });
        not_undoable_timeslot_set(false);
        update_state();
        return;
    }

    if (varied_text.find(CtConst::CHAR_NEWLINE) != Glib::ustring::npos) {
        update_state();
        return;
    }

    bool is_alphanum = _word_regex->match(varied_text); // we search for an alphanumeric character
    if (_node_states[node_id_data_holder].indicator < 2) {
        if (is_alphanum) _node_states[node_id_data_holder].indicator = 2; // alphanumeric transition
        else             _node_states[node_id_data_holder].indicator = 1; // non alphanumeric transition
    }
    else if (not is_alphanum) { // _nodes_indicators[node_id] == 2 and non alphanumeric transition
        update_state();
    }
}

// A Previous State, if Existing, is Requested
std::shared_ptr<CtNodeState> CtStateMachine::requested_state_previous(const gint64 node_id_data_holder)
{
    if (curr_index_is_last_index(node_id_data_holder)) {
        update_state();
    }
    if (_node_states[node_id_data_holder].index > 0) {
        _node_states[node_id_data_holder].index -= 1;
        return _node_states[node_id_data_holder].get_state();
    }
    return nullptr;
}

// The current state is requested
std::shared_ptr<CtNodeState> CtStateMachine::requested_state_current(const gint64 node_id_data_holder)
{
    const auto it = _node_states.find(node_id_data_holder);
    if (it == _node_states.end() or it->second.states.empty()) {
        return nullptr;
    }
    return it->second.get_state();
}

// A Subsequent State, if Existing, is Requested
std::shared_ptr<CtNodeState> CtStateMachine::requested_state_subsequent(const gint64 node_id_data_holder)
{
    if (_node_states[node_id_data_holder].index < (int)_node_states[node_id_data_holder].states.size()-1) {
        _node_states[node_id_data_holder].index += 1;
        return _node_states[node_id_data_holder].get_state();
    }
    return nullptr;
}

// Delete the states for the given node_id
void CtStateMachine::delete_states(const gint64 node_id_data_holder)
{
    _node_states.erase(node_id_data_holder);
    if (vec::exists(_visited_nodes_list, node_id_data_holder)) {
        vec::remove(_visited_nodes_list, node_id_data_holder);
        _visited_nodes_idx = _visited_nodes_list.size()-1;
    }
}

// Are we in the last state?
bool CtStateMachine::curr_index_is_last_index(const gint64 node_id_data_holder)
{
    const auto it = _node_states.find(node_id_data_holder);
    if (it == _node_states.end() or it->second.states.empty()) {
        return true;
    }
    int curr_index = it->second.index;
    int last_index = static_cast<int>(it->second.states.size()) - 1;
    return curr_index == last_index;
}

void CtStateMachine::not_undoable_timeslot_set(bool not_undoable_val)
{
    _not_undoable_timeslot = not_undoable_val;
}

bool CtStateMachine::not_undoable_timeslot_get()
{
    return _not_undoable_timeslot;
}

// Update the state
void CtStateMachine::update_state()
{
    update_state(_pCtMainWin->curr_tree_iter());
}

// Update the state for the given node_id
void CtStateMachine::update_state(CtTreeIter tree_iter)
{
    if (not_undoable_timeslot_get()) return;
    if (not tree_iter) return;
    if (not tree_iter.get_node_is_rich_text()) return;

    const gint64 node_id_data_holder = tree_iter.get_node_id_data_holder();
    auto& node_states = _node_states[node_id_data_holder];
    if (not node_states.states.empty() and not curr_index_is_last_index(node_id_data_holder)) {
        node_states.states.erase(node_states.states.begin() + node_states.index + 1, node_states.states.end());
    }

    const CtNodeState* pPrevState = node_states.states.empty() ? nullptr : node_states.states.back().get();
    auto new_state = capture_node_state(tree_iter, pPrevState);

    if (pPrevState and new_state->has_same_content(*pPrevState)) {
        return; // update_state not needed
    }

    new_state->cursor_pos = _pCtMainWin->curr_buffer()->property_cursor_position();
    new_state->v_adj_val = round(_pCtMainWin->getScrolledwindowText().get_vadjustment()->get_value());

    node_states.states.push_back(new_state);
    while ((int)node_states.states.size() > _pCtMainWin->get_ct_config()->limitUndoableSteps) {
        node_states.states.erase(node_states.states.begin());
    }
    node_states.index = node_states.states.size() - 1;
    node_states.indicator = 0; // the current buffer state is saved
}

void CtStateMachine::update_curr_state_cursor_pos(const gint64 node_id_data_holder)
{
    if (not_undoable_timeslot_get()) return;
    if (not _pCtMainWin->user_active()) return;
    const auto iterStates = _node_states.find(node_id_data_holder);
    if (iterStates == _node_states.end() or iterStates->second.states.empty()) return;
    if (0 == iterStates->second.indicator) {
        const int cursor_pos = _pCtMainWin->curr_buffer()->property_cursor_position();
        iterStates->second.get_state()->cursor_pos = cursor_pos;
    }
}

void CtStateMachine::update_curr_state_v_adj_val(const gint64 node_id_data_holder)
{
    if (not_undoable_timeslot_get()) return;
    if (not _pCtMainWin->user_active()) return;
    const auto iterStates = _node_states.find(node_id_data_holder);
    if (iterStates == _node_states.end() or iterStates->second.states.empty()) return;
    if (0 == iterStates->second.indicator) {
        const int v_adj_val = round(_pCtMainWin->getScrolledwindowText().get_vadjustment()->get_value());
        iterStates->second.get_state()->v_adj_val = v_adj_val;
    }
}

void CtStateMachine::mark_all_saved(CtTreeIter curr_tree_iter)
{
    if (curr_tree_iter and curr_tree_iter.get_node_is_rich_text()) {
        const bool savedNotUndoable = _not_undoable_timeslot;
        _not_undoable_timeslot = false;
        update_state(curr_tree_iter);
        _not_undoable_timeslot = savedNotUndoable;
    }
    for (auto& kv : _node_states) {
        if (not kv.second.states.empty() and
            kv.second.index >= 0 and
            kv.second.index < static_cast<int>(kv.second.states.size()))
        {
            kv.second.saved_state = kv.second.states[kv.second.index];
        }
    }
}

bool CtStateMachine::is_at_saved_state(const gint64 node_id_data_holder) const
{
    const auto it = _node_states.find(node_id_data_holder);
    if (it == _node_states.end() or not it->second.saved_state or it->second.states.empty()) {
        return false;
    }
    if (it->second.index < 0 or it->second.index >= static_cast<int>(it->second.states.size())) {
        return false;
    }
    const auto& currState = it->second.states[it->second.index];
    if (not currState) {
        return false;
    }
    return currState.get() == it->second.saved_state.get() or
           currState->has_same_content(*it->second.saved_state);
}

bool CtStateMachine::all_tracked_nodes_clean() const
{
    for (const auto& kv : _node_states) {
        if (not kv.second.saved_state) {
            return false;
        }
        if (kv.second.states.empty() or
            kv.second.index < 0 or
            kv.second.index >= static_cast<int>(kv.second.states.size()))
        {
            continue;
        }
        const auto& currState = kv.second.states[kv.second.index];
        if (currState and currState.get() != kv.second.saved_state.get() and
            not currState->has_same_content(*kv.second.saved_state))
        {
            return false;
        }
    }
    return true;
}

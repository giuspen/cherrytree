/*
 * ct_parser_md.cc
 *
 * Copyright 2009-2026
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

#include "ct_parser.h"
#include "ct_const.h"
#include "ct_misc_utils.h"
#include "ct_logging.h"
#include "ct_config.h"

#include <algorithm>
#include <map>
#include <tuple>

namespace {

struct MdSpan
{
    std::string text;
    std::string link;
    std::string image; // when not empty, text is the alternative text
    bool bold{false};
    bool italic{false};
    bool strike{false};
    bool code{false};
    // only for the runs of '*', '_' and '~' that may still open or close a style
    char delimiter{0};
    bool canOpen{false};
    bool canClose{false};
};

/// Parser of the text inside a block. What is not valid markdown stays in the output as it is
class MdInlineParser
{
public:
    explicit MdInlineParser(const std::string& text)
     : _text{text}
     , _matchingBracket(text.size(), 0)
     , _codeSpanEnd(text.size(), 0)
    {
        _find_code_spans_and_brackets();
    }

    std::vector<MdSpan> parse() { return _parse(0, _text.size(), false/*inLink*/); }

private:
    const std::string& _text;
    std::vector<size_t> _matchingBracket; // offset of the ']' for every matched '['
    std::vector<size_t> _codeSpanEnd;     // offset past the closing backticks for every opening run

    size_t _run_length(const size_t pos, const size_t end) const
    {
        size_t last{pos};
        while (last < end and _text[last] == _text[pos]) ++last;
        return last - pos;
    }

    bool _is_escape(const size_t pos, const size_t end) const
    {
        return '\\' == _text[pos] and pos + 1 < end and g_ascii_ispunct(_text[pos + 1]);
    }

    void _find_code_spans_and_brackets()
    {
        std::map<size_t, std::vector<size_t>> backticks; // positions by length of the run
        for (size_t i = 0; i < _text.size(); ++i) {
            if ('`' == _text[i]) {
                const size_t len = _run_length(i, _text.size());
                backticks[len].push_back(i);
                i += len - 1;
            }
        }
        std::vector<size_t> openBrackets;
        for (size_t i = 0; i < _text.size(); ++i) {
            if (_is_escape(i, _text.size())) {
                ++i;
            }
            else if ('`' == _text[i]) {
                const size_t len = _run_length(i, _text.size());
                const std::vector<size_t>& sameLen = backticks[len];
                const auto it = std::upper_bound(sameLen.begin(), sameLen.end(), i);
                if (it != sameLen.end()) {
                    _codeSpanEnd[i] = *it + len;
                    i = _codeSpanEnd[i] - 1;
                }
                else {
                    i += len - 1;
                }
            }
            else if ('[' == _text[i]) {
                openBrackets.push_back(i);
            }
            else if (']' == _text[i] and not openBrackets.empty()) {
                _matchingBracket[openBrackets.back()] = i;
                openBrackets.pop_back();
            }
        }
    }

    /// Parse "(destination "title")" from pos, return the offset past it or 0
    size_t _parse_link_destination(size_t pos, const size_t end, std::string& destination) const
    {
        const auto skip_spaces = [&]{ while (pos < end and g_ascii_isspace(_text[pos])) ++pos; };
        if (pos >= end or '(' != _text[pos]) return 0;
        ++pos;
        skip_spaces();
        if (pos < end and '<' == _text[pos]) {
            for (++pos; pos < end and '>' != _text[pos]; ++pos) {
                if ('\n' == _text[pos]) return 0;
                if (_is_escape(pos, end)) ++pos;
                destination += _text[pos];
            }
            if (pos >= end) return 0;
            ++pos;
        }
        else {
            int depth{0};
            for (; pos < end and not g_ascii_isspace(_text[pos]); ++pos) {
                if (_is_escape(pos, end)) ++pos;
                else if ('(' == _text[pos] and ++depth > 32) return 0;
                else if (')' == _text[pos] and --depth < 0) break;
                destination += _text[pos];
            }
        }
        skip_spaces();
        if (pos < end and ('"' == _text[pos] or '\'' == _text[pos])) {
            const char quote = _text[pos];
            for (++pos; pos < end and quote != _text[pos]; ++pos) {
                if (_is_escape(pos, end)) ++pos;
            }
            ++pos;
            skip_spaces();
        }
        return pos < end and ')' == _text[pos] ? pos + 1 : 0;
    }

    MdSpan _delimiter_run(const size_t pos, const size_t len) const
    {
        const char* const pStart = _text.c_str();
        const gunichar before = 0 == pos ? '\n' : g_utf8_get_char(g_utf8_prev_char(pStart + pos));
        const gunichar after = pos + len >= _text.size() ? '\n' : g_utf8_get_char(pStart + pos + len);
        const auto is_punct = [](const gunichar c) {
            return g_unichar_ispunct(c) or (c < 128 and g_ascii_ispunct(static_cast<gchar>(c)));
        };
        const bool leftFlanking = not g_unichar_isspace(after) and
            (not is_punct(after) or g_unichar_isspace(before) or is_punct(before));
        const bool rightFlanking = not g_unichar_isspace(before) and
            (not is_punct(before) or g_unichar_isspace(after) or is_punct(after));
        MdSpan span;
        span.text = _text.substr(pos, len);
        span.delimiter = _text[pos];
        span.canOpen = leftFlanking;
        span.canClose = rightFlanking;
        if ('_' == span.delimiter) {
            // not inside of a word, as in snake_case
            span.canOpen = leftFlanking and (not rightFlanking or is_punct(before));
            span.canClose = rightFlanking and (not leftFlanking or is_punct(after));
        }
        else if ('~' == span.delimiter and 2 != len) {
            span.canOpen = span.canClose = false;
        }
        return span;
    }

    static void _apply_styles(std::vector<MdSpan>& spans)
    {
        // where to stop looking for an opener, so that many unmatched delimiters are not slow
        std::map<std::tuple<char, bool, size_t>, size_t> bottoms;
        for (size_t closer = 0; closer < spans.size(); ++closer) {
            while (spans[closer].canClose and not spans[closer].text.empty()) {
                const char delimiter = spans[closer].delimiter;
                const size_t closerLen = spans[closer].text.size();
                size_t& bottom = bottoms[{delimiter, spans[closer].canOpen, closerLen % 3}];
                size_t opener{closer};
                bool found{false};
                while (not found and opener > bottom) {
                    const MdSpan& curr = spans[--opener];
                    found = curr.canOpen and curr.delimiter == delimiter and not curr.text.empty() and
                        ('~' == delimiter or
                         not (curr.canClose or spans[closer].canOpen) or
                         0 != (curr.text.size() + closerLen) % 3 or
                         (0 == curr.text.size() % 3 and 0 == closerLen % 3));
                }
                if (not found) {
                    bottom = closer;
                    break;
                }
                const size_t used = spans[opener].text.size() >= 2 and closerLen >= 2 ? 2 : 1;
                for (size_t i = opener + 1; i < closer; ++i) {
                    if ('~' == delimiter) spans[i].strike = true;
                    else if (2 == used)   spans[i].bold = true;
                    else                  spans[i].italic = true;
                    // what is inside of a style cannot match with what is outside
                    spans[i].canOpen = spans[i].canClose = false;
                }
                spans[opener].text.resize(spans[opener].text.size() - used);
                spans[closer].text.resize(closerLen - used);
            }
        }
    }

    std::vector<MdSpan> _parse(const size_t begin, const size_t end, const bool inLink) const
    {
        std::vector<MdSpan> spans;
        std::string plain;
        const auto flush_plain = [&]{
            if (plain.empty()) return;
            spans.emplace_back();
            spans.back().text.swap(plain);
        };
        size_t i{begin};
        while (i < end) {
            const char ch = _text[i];
            if ('\\' == ch and i + 1 < end and '\n' == _text[i + 1]) {
                ++i; // hard line break
            }
            else if (_is_escape(i, end)) {
                plain += _text[i + 1];
                i += 2;
            }
            else if ('`' == ch) {
                const size_t len = _run_length(i, end);
                const size_t codeEnd = _codeSpanEnd[i];
                if (0 == codeEnd or codeEnd > end) {
                    plain.append(len, ch);
                    i += len;
                    continue;
                }
                std::string code = _text.substr(i + len, codeEnd - i - 2*len);
                std::replace(code.begin(), code.end(), '\n', ' ');
                if (code.size() > 2 and ' ' == code.front() and ' ' == code.back() and
                    code.find_first_not_of(' ') != std::string::npos)
                {
                    code = code.substr(1, code.size() - 2);
                }
                flush_plain();
                spans.emplace_back();
                spans.back().text.swap(code);
                spans.back().code = true;
                i = codeEnd;
            }
            else if ('*' == ch or '_' == ch or '~' == ch) {
                const size_t len = _run_length(i, end);
                flush_plain();
                spans.push_back(_delimiter_run(i, len));
                i += len;
            }
            else if ('[' == ch or ('!' == ch and i + 1 < end and '[' == _text[i + 1])) {
                const bool isImage = '!' == ch;
                const size_t textBegin = i + (isImage ? 2 : 1);
                const size_t textEnd = _matchingBracket[textBegin - 1];
                std::string destination;
                const size_t linkEnd = 0 == textEnd or (inLink and not isImage) ?
                    0 : _parse_link_destination(textEnd + 1, end, destination);
                if (0 == linkEnd or destination.empty()) {
                    plain += ch;
                    ++i;
                    continue;
                }
                flush_plain();
                std::vector<MdSpan> inner = _parse(textBegin, textEnd, true/*inLink*/);
                if (isImage) {
                    MdSpan image;
                    for (const MdSpan& span : inner) image.text += span.text;
                    if (not inLink) image.image = destination;
                    else if (image.text.empty()) image.text = destination;
                    inner = {image};
                }
                else {
                    if (inner.empty()) {
                        inner.emplace_back();
                        inner.back().text = destination;
                    }
                    for (MdSpan& span : inner) span.link = destination;
                }
                for (MdSpan& span : inner) {
                    span.canOpen = span.canClose = false;
                    spans.push_back(std::move(span));
                }
                i = linkEnd;
            }
            else if ('<' == ch and not inLink) {
                const size_t closePos = _text.find_first_of("<> \t\n", i + 1);
                const std::string url = closePos < end and '>' == _text[closePos] ? _text.substr(i + 1, closePos - i - 1) : "";
                if (url.find("://") == std::string::npos or not str::startswith_url(url.c_str())) {
                    plain += ch;
                    ++i;
                    continue;
                }
                flush_plain();
                spans.emplace_back();
                spans.back().text = spans.back().link = url;
                i = closePos + 1;
            }
            else {
                plain += ch;
                ++i;
            }
        }
        flush_plain();
        _apply_styles(spans);
        return spans;
    }
};

/// Width of the indentation of a line, tabs advance to the next multiple of 4
size_t md_indentation(const std::string& line, size_t* pTextPos = nullptr)
{
    size_t width{0};
    size_t pos{0};
    for (; pos < line.size() and (' ' == line[pos] or '\t' == line[pos]); ++pos) {
        width += '\t' == line[pos] ? 4 - width % 4 : 1;
    }
    if (pTextPos) *pTextPos = pos;
    return width;
}

bool md_is_blank(const std::string& line)
{
    return line.find_first_not_of(" \t") == std::string::npos;
}

std::string md_strip(const std::string& text)
{
    const size_t first = text.find_first_not_of(" \t");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

/// Remove up to width columns of indentation
std::string md_unindent(const std::string& line, const size_t width)
{
    size_t textPos;
    const size_t indentation = md_indentation(line, &textPos);
    return std::string(indentation > width ? indentation - width : 0, ' ') + line.substr(textPos);
}

int md_heading_level(const std::string& line, std::string& text)
{
    const std::string stripped = md_strip(line);
    const size_t level = std::min(stripped.find_first_not_of('#'), stripped.size());
    if (md_indentation(line) > 3 or level < 1 or level > 6 or
        (level < stripped.size() and ' ' != stripped[level] and '\t' != stripped[level]))
    {
        return 0;
    }
    text = md_strip(stripped.substr(level));
    // optional closing sequence
    const size_t last = text.find_last_not_of('#');
    if (last == std::string::npos) text.clear();
    else if (last + 1 < text.size() and (' ' == text[last] or '\t' == text[last])) text = md_strip(text.substr(0, last));
    return static_cast<int>(level);
}

/// Level of the heading that has this line as underline
int md_underline_level(const std::string& line)
{
    const std::string stripped = md_strip(line);
    if (md_indentation(line) > 3 or stripped.size() < 2) return 0;
    if (stripped.find_first_not_of('=') == std::string::npos) return 1;
    if (stripped.find_first_not_of('-') == std::string::npos) return 2;
    return 0;
}

bool md_is_horizontal_rule(const std::string& line)
{
    if (md_indentation(line) > 3) return false;
    std::string marks;
    for (const char ch : line) if (' ' != ch and '\t' != ch) marks += ch;
    return marks.size() >= 3 and std::string{"-*_"}.find(marks[0]) != std::string::npos and
        marks.find_first_not_of(marks[0]) == std::string::npos;
}

struct MdFence
{
    char mark{0};
    size_t len{0};
    std::string language;
    explicit operator bool() const { return 0 != len; }
};

MdFence md_fence(const std::string& line)
{
    MdFence fence;
    const std::string stripped = md_strip(line);
    if (stripped.empty() or ('`' != stripped[0] and '~' != stripped[0])) return fence;
    const size_t len = std::min(stripped.find_first_not_of(stripped[0]), stripped.size());
    const std::string info = md_strip(stripped.substr(len));
    if (len < 3 or ('`' == stripped[0] and info.find('`') != std::string::npos)) return fence;
    fence.mark = stripped[0];
    fence.len = len;
    fence.language = info.substr(0, info.find_first_of(" \t"));
    return fence;
}

struct MdListItem
{
    size_t markerLen{0};
    std::string number; // empty for a bullet
    std::string text;
    explicit operator bool() const { return 0 != markerLen; }
};

MdListItem md_list_item(const std::string& line)
{
    MdListItem item;
    size_t pos;
    md_indentation(line, &pos);
    size_t end{pos};
    while (end < line.size() and g_ascii_isdigit(line[end])) ++end;
    const bool isNumbered = end > pos and end - pos < 10;
    if (end >= line.size() or
        (end > pos and not isNumbered) or
        std::string{isNumbered ? ".)" : "-*+"}.find(line[end]) == std::string::npos)
    {
        return item;
    }
    ++end;
    if (end < line.size() and ' ' != line[end] and '\t' != line[end]) return item;
    item.markerLen = end - pos;
    if (isNumbered) item.number = line.substr(pos, end - pos);
    item.text = md_strip(line.substr(end));
    return item;
}

std::vector<Glib::ustring> md_table_row(const std::string& line)
{
    std::string row = md_strip(line);
    if (not row.empty() and '|' == row.front()) row.erase(0, 1);
    std::vector<Glib::ustring> cells;
    std::string cell;
    for (size_t i = 0; i < row.size(); ++i) {
        if ('\\' == row[i] and i + 1 < row.size() and '|' == row[i + 1]) {
            cell += row[++i];
        }
        else if ('|' == row[i]) {
            cells.emplace_back(md_strip(cell));
            cell.clear();
            if (i + 1 == row.size()) return cells;
        }
        else {
            cell += row[i];
        }
    }
    cells.emplace_back(md_strip(cell));
    return cells;
}

bool md_is_table_start(const std::string& header, const std::string& delimiters)
{
    if (header.find('|') == std::string::npos or
        delimiters.find('|') == std::string::npos or
        delimiters.find('-') == std::string::npos or
        delimiters.find_first_not_of("|-: \t") != std::string::npos)
    {
        return false;
    }
    return md_table_row(header).size() == md_table_row(delimiters).size();
}

} // namespace

CtMDParser::CtMDParser(CtConfig* config)
 : CtDocBuildingParser{config}
 , _pCtConfig{config}
#ifdef MD_AUTO_REPLACEMENT
 , _text_parser{std::make_shared<CtTextParser>(std::vector<CtTextParser::token_schema>{
    {"**",  true, true,  nullptr},
    {"__",  true, true,  nullptr},
    {"*",   true, true,  nullptr},
    {"_",   true, true,  nullptr},
    {"~~",  true, true,  nullptr},
    {"`",   true, true,  nullptr, "`", true},
    {"***", true, true,  nullptr},
    {"```", true, true,  nullptr, "```", true},
    {"~~~", true, true,  nullptr, "~~~", true},
    {"[",   true, false, nullptr, ")", true},
    {"![",  true, false, nullptr, ")", true},
    {"<",   true, false, nullptr, ">", true},
    {"* ",  true, false, nullptr, "\n", true},
    {"- ",  true, false, nullptr, "\n", true},
    {"# ",  true, false, nullptr, "\n"},
    {"## ", true, false, nullptr, "\n"},
    {"### ", true, false, nullptr, "\n"},
   })}
#endif // MD_AUTO_REPLACEMENT
{
}

void CtMDParser::_add_plain(const std::string& text)
{
    doc_builder().close_current_tag();
    doc_builder().add_text(text);
}

void CtMDParser::_add_codebox(const std::string& language, const std::string& text)
{
    spdlog::debug("CODEBOX: {}, lang: {}", text, language);
    doc_builder().add_codebox(language, text);
}

void CtMDParser::_add_inline(const std::string& text, int headingLevel/*= 0*/)
{
    for (const MdSpan& span : MdInlineParser{text}.parse()) {
        if (not span.text.empty()) {
            doc_builder().close_current_tag();
            if (headingLevel > 0)      doc_builder().add_scale_tag(headingLevel, std::nullopt);
            if (span.bold)             doc_builder().add_weight_tag(CtConst::TAG_PROP_VAL_HEAVY, std::nullopt);
            if (span.italic)           doc_builder().add_italic_tag(std::nullopt);
            if (span.strike)           doc_builder().add_strikethrough_tag(std::nullopt);
            if (span.code)             doc_builder().add_monospace_tag(std::nullopt);
            if (not span.link.empty()) doc_builder().add_link(span.link);
            doc_builder().add_text(span.text);
        }
        if (not span.image.empty() and not doc_builder().add_image(span.image)) {
            _add_plain((span.text.empty() ? "(" : " (") + span.image + ")");
        }
    }
}

void CtMDParser::feed(const Glib::ustring& buffer)
{
    std::vector<std::string> lines;
    {
        std::string line;
        for (const char ch : buffer.raw()) {
            if ('\n' == ch) {
                if (not line.empty() and '\r' == line.back()) line.pop_back();
                lines.push_back(line);
                line.clear();
            }
            else {
                line += ch;
            }
        }
        lines.push_back(line); // empty if the text ends with a newline
    }
    if (str::startswith(lines[0], "\xEF\xBB\xBF")) lines[0].erase(0, 3);

    std::vector<size_t> listIndents; // indentation of the marker for every level of the current list
    std::string itemIndent;          // aligns with the text of the current list item
    const auto is_block_start = [&listIndents](const std::string& line) {
        std::string unused;
        const MdListItem item = md_list_item(line);
        const bool starts_list_item = item and (not listIndents.empty() or item.number.empty() or "1." == item.number or "1)" == item.number);
        return md_is_blank(line) or md_heading_level(line, unused) > 0 or md_is_horizontal_rule(line) or
            md_fence(line) or starts_list_item;
    };
    const auto end_line = [&](const size_t nextLine) {
        if (nextLine < lines.size()) _add_plain(CtConst::CHAR_NEWLINE);
    };
    // the first line of a fenced code block may follow the marker of a list item
    const auto add_fenced_code = [&](const MdFence& fence, size_t i, const size_t contentIndent) {
        std::string code;
        bool firstLine{true};
        for (++i; i < lines.size(); ++i) {
            const MdFence closing = md_fence(lines[i]);
            if (closing and closing.mark == fence.mark and closing.len >= fence.len and
                md_strip(lines[i]).size() == closing.len)
            {
                ++i;
                break;
            }
            if (i + 1 == lines.size() and lines[i].empty()) {
                // trailing empty element from the final newline of the document
                break;
            }
            if (not firstLine) code += CtConst::CHAR_NEWLINE;
            firstLine = false;
            code += md_unindent(lines[i], contentIndent);
        }
        _add_codebox(fence.language, code);
        end_line(i);
        return i;
    };

    bool afterBlank{true};
    size_t i{0};
    while (i < lines.size()) {
        const std::string& line = lines[i];
        const bool wasAfterBlank{afterBlank};
        afterBlank = md_is_blank(line);
        if (afterBlank) {
            end_line(++i);
            continue;
        }
        if (0 == md_indentation(line) and wasAfterBlank and not md_list_item(line)) {
            listIndents.clear();
        }
        if (listIndents.empty() and wasAfterBlank and md_indentation(line) >= 4) {
            // indented code (takes precedence over fenced code blocks at top level)
            doc_builder().close_current_tag();
            doc_builder().add_monospace_tag(std::nullopt);
            doc_builder().add_text(line);
            end_line(++i);
            afterBlank = true; // the next line may be code too
            continue;
        }
        if (const MdFence fence = md_fence(line)) {
            i = add_fenced_code(fence, i, md_indentation(line));
            continue;
        }
        std::string headingText;
        if (const int level = md_heading_level(line, headingText)) {
            listIndents.clear();
            _add_inline(headingText, level);
            end_line(++i);
            continue;
        }
        if (md_is_horizontal_rule(line)) {
            listIndents.clear();
            _add_plain(_pCtConfig->hRule.raw());
            end_line(++i);
            continue;
        }
        if (i + 1 < lines.size() and md_is_table_start(line, lines[i + 1])) {
            std::vector<std::vector<Glib::ustring>> table{md_table_row(line)};
            size_t numColumns{table[0].size()};
            for (i += 2; i < lines.size() and lines[i].find('|') != std::string::npos; ++i) {
                table.push_back(md_table_row(lines[i]));
                numColumns = std::max(numColumns, table.back().size());
            }
            for (auto& row : table) row.resize(numColumns);
            doc_builder().add_table(table);
            end_line(i);
            continue;
        }

        std::string paragraph;
        if (const MdListItem item = md_list_item(line)) {
            const size_t indentation = md_indentation(line);
            while (not listIndents.empty() and indentation <= listIndents.back() + 1) listIndents.pop_back();
            const size_t level = listIndents.size();
            listIndents.push_back(indentation);

            std::string marker = item.number;
            std::string text = item.text;
            if (marker.empty()) {
                const bool isTodo = text.size() >= 3 and '[' == text[0] and ']' == text[2] and
                    (3 == text.size() or ' ' == text[3]) and std::string{" xX"}.find(text[1]) != std::string::npos;
                if (isTodo) {
                    marker = _pCtConfig->charsTodo[' ' == text[1] ? 0 : 1].raw();
                    text = md_strip(text.substr(3));
                }
                else {
                    marker = _pCtConfig->charsListbul[level % _pCtConfig->charsListbul.size()].raw();
                }
            }
            const std::string levelIndent(3 * level, ' ');
            itemIndent = levelIndent + std::string(g_utf8_strlen(marker.c_str(), -1) + 1, ' ');
            _add_plain(levelIndent + marker + CtConst::CHAR_SPACE);
            if (const MdFence fence = md_fence(text)) {
                i = add_fenced_code(fence, i, md_indentation(line) + item.markerLen + 1);
                continue;
            }
            paragraph = text;
        }
        else {
            paragraph = listIndents.empty() ? line : itemIndent + md_strip(line);
            const int level = i + 1 < lines.size() ? md_underline_level(lines[i + 1]) : 0;
            if (level > 0 and listIndents.empty()) {
                _add_inline(md_strip(line), level);
                i += 2;
                end_line(i);
                continue;
            }
        }
        // the styles may continue in the next lines
        for (++i; i < lines.size() and not is_block_start(lines[i]); ++i) {
            if (i + 1 < lines.size() and
                (md_is_table_start(lines[i], lines[i + 1]) or
                 (listIndents.empty() and md_underline_level(lines[i + 1]) > 0)))
            {
                break;
            }
            paragraph += CtConst::CHAR_NEWLINE + (listIndents.empty() ? lines[i] : itemIndent + md_strip(lines[i]));
        }
        _add_inline(paragraph);
        end_line(i);
    }
}

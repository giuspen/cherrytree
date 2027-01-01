/*
 * ct_list.cc
 *
 * Copyright 2009-2026 Giuseppe Penone <giuspen@gmail.com>
 * Copyright 2009-2026 Evgenii Gurianov <https://github.com/txe>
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

#include "ct_main_win.h"
#include "ct_list.h"
#include "ct_const.h"
#include <gtkmm/textbuffer.h>
#include <set>

namespace {

// Of the number of a list item. The next number is an int too
constexpr size_t MAX_DIGITS{9};

} // namespace

void CtList::list_handler(CtListType target_list_num_id)
{
    struct LevelCount {
        int level;
        int count;
    };

    CtTextRange range;
    int end_offset;
    int new_par_offset{-1};
    std::list<LevelCount> leading_num_count;

    if (_curr_buffer->get_has_selection()) {
        Gtk::TextIter sel_end;
        _curr_buffer->get_selection_bounds(range.iter_start, sel_end);
        end_offset = sel_end.get_offset() - 2;
    }
    else {
        end_offset = 0;
        range.iter_start = _curr_buffer->get_insert()->get_iter();
    }
    while (new_par_offset < end_offset) {
        // std::cout << new_par_offset << " " << end_offset;
        range = get_paragraph_iters(&range.iter_start);
        if (!range.iter_start) {
            // empty line
            if (leading_num_count.empty()) {
                // this is the first iteration
                range.iter_start = _curr_buffer->get_insert()->get_iter();
                if (target_list_num_id == CtListType::Todo)        _curr_buffer->insert(range.iter_start, _pCtConfig->charsTodo[0] + CtConst::CHAR_SPACE);
                else if (target_list_num_id == CtListType::Bullet) _curr_buffer->insert(range.iter_start, _pCtConfig->charsListbul[0] + CtConst::CHAR_SPACE);
                else                                                          _curr_buffer->insert(range.iter_start, "1. ");
            }
            break;
        }
        CtListInfo list_info = get_paragraph_list_info(range.iter_start);
        // print list_info
        if (list_info and range.iter_start.get_offset() != list_info.startoffs)
            new_par_offset = range.iter_end.get_offset();
        else {
            range = list_check_n_remove_old_list_type_leading(range.iter_start, range.iter_end);
            end_offset -= range.leading_chars_num;
            if (!list_info or list_info.type != target_list_num_id) {
                // the target list type differs from this paragraph list type
                while (CtTextIterUtil::startswith(range.iter_start, Glib::ustring(3, CtConst::CHAR_SPACE[0]).c_str()))
                    range.iter_start.forward_chars(3);
                if (target_list_num_id == CtListType::Todo) {
                    new_par_offset = range.iter_end.get_offset() + 2;
                    end_offset += 2;
                    _curr_buffer->insert(range.iter_start, _pCtConfig->charsTodo[0] + CtConst::CHAR_SPACE);
                }
                else if (target_list_num_id == CtListType::Bullet) {
                    new_par_offset = range.iter_end.get_offset() + 2;
                    end_offset += 2;
                    int bull_idx = (!list_info) ? 0 : (list_info.level % (int)_pCtConfig->charsListbul.size());
                    _curr_buffer->insert(range.iter_start, _pCtConfig->charsListbul[bull_idx] + CtConst::CHAR_SPACE);
                }
                else {
                    int index;
                    if (!list_info) {
                        index = 0;
                        if (leading_num_count.empty()) leading_num_count = {LevelCount{0, 1}};
                        else                           leading_num_count = {LevelCount{0, leading_num_count.front().count+1}};
                    }
                    else {
                        int level = list_info.level;
                        index = level % CtConst::CHARS_LISTNUM.size();
                        if (leading_num_count.empty())
                            leading_num_count = {LevelCount{level, 1}};
                        else {
                            while (true) {
                                if (level == leading_num_count.back().level) {
                                    leading_num_count.back().count += 1;
                                    break;
                                }
                                if (level > leading_num_count.back().level) {
                                    leading_num_count.push_back(LevelCount{level, 1});
                                    break;
                                }
                                if (leading_num_count.size() == 1) {
                                    leading_num_count = {LevelCount{level, 1}};
                                    break;
                                }
                                leading_num_count.pop_back();
                            }
                        }
                    }
                    Glib::ustring leading_str = std::to_string(leading_num_count.back().count) + Glib::ustring(1, CtConst::CHARS_LISTNUM[index]) + CtConst::CHAR_SPACE;
                    new_par_offset = range.iter_end.get_offset() + (int)leading_str.size();
                    end_offset += leading_str.size();
                    _curr_buffer->insert(range.iter_start, leading_str);
                }
            }
            else
                new_par_offset = range.iter_end.get_offset();
        }
        range.iter_start = _curr_buffer->get_iter_at_offset(new_par_offset+1);
        if (!range.iter_start) break;
    }
}

CtTextRange CtList::list_check_n_remove_old_list_type_leading(Gtk::TextIter iter_start, Gtk::TextIter iter_end)
{
    int start_offset = iter_start.get_offset();
    int end_offset = iter_end.get_offset();
    int leading_chars_num = 0;
    CtListInfo list_info = get_paragraph_list_info(iter_start);
    if (list_info) {
        leading_chars_num = get_leading_chars_num(list_info.type, list_info.num_seq);
        start_offset += 3 * list_info.level;
        iter_start = _curr_buffer->get_iter_at_offset(start_offset);
        iter_end = iter_start;
        iter_end.forward_chars(leading_chars_num);
        _curr_buffer->erase(iter_start, iter_end);
        end_offset -= leading_chars_num;
    }
    iter_start = _curr_buffer->get_iter_at_offset(start_offset);
    iter_end = _curr_buffer->get_iter_at_offset(end_offset);
    return CtTextRange{iter_start, iter_end, leading_chars_num};
}

/*static*/int CtList::get_leading_chars_num(CtListType type, int list_info_num)
{
    if (CtListType::Number == type)
        return static_cast<int>(std::to_string(list_info_num).size()) + 2; // '1. '
    return 2;
}

CtListInfo CtList::list_get_number_n_level(const Gtk::TextIter iter_first_paragraph)
{
    Gtk::TextIter iter_start{iter_first_paragraph};
    int level{0};
    while (iter_start) {
        auto ch = iter_start.get_char();
        const auto& bulls_list = _pCtConfig->charsListbul.item();
        if (str::indexOf(bulls_list, ch) != -1) {
            if (iter_start.forward_char() and iter_start.get_char() == ' ') {
                const int aux = str::indexOf(bulls_list, ch);
                return CtListInfo{CtListType::Bullet, -1, level, aux, -1};
            }
            break;
        }
        if (str::indexOf(_pCtConfig->charsTodo.item(), ch) != -1) {
            if (iter_start.forward_char() and iter_start.get_char() == ' ') {
                return CtListInfo{CtListType::Todo, -1, level, -1, -1};
            }
            break;
        }
        if (ch == ' ') {
            if (CtTextIterUtil::startswith(iter_start, Glib::ustring(3, CtConst::CHAR_SPACE[0]).c_str())) {
                iter_start.forward_chars(3);
                ++level;
            }
            else {
                break;
            }
        }
        else {
            if (not (ch >= '1' and ch <= '9')) {
                break;
            }
            Glib::ustring number_str(1, ch);
            while (iter_start.forward_char() and iter_start.get_char() >= '0' and iter_start.get_char() <= '9') {
                number_str += iter_start.get_char();
            }
            ch = iter_start.get_char();
            if (number_str.size() > MAX_DIGITS) {
                break; // a telephone number or an ISBN
            }
            if (str::indexOf(CtConst::CHARS_LISTNUM, ch) != -1 and iter_start.forward_char() and iter_start.get_char() == ' ') {
                const int num_seq = std::stoi(number_str);
                const auto aux = str::indexOf(CtConst::CHARS_LISTNUM, ch);
                return CtListInfo{CtListType::Number, num_seq, level, aux, -1};
            }
            break;
        }
    }
    return CtListInfo{CtListType::None, -1, level, -1, -1};
}

int CtList::get_multiline_list_element_end_offset(Gtk::TextIter curr_iter, CtListInfo list_info)
{
    Gtk::TextIter iter_start = curr_iter;
    if (iter_start.get_char() == '\n') {
        if (!iter_start.forward_char()) {
            // the end of buffer is also the list end
            return iter_start.get_offset();
        }
    }
    else {
        if (!char_iter_forward_to_newline(iter_start) or !iter_start.forward_char()) {
            // the end of buffer is also the list end
            return iter_start.get_offset();
        }
    }
    CtListInfo number_n_level = list_get_number_n_level(iter_start);
    // print number_n_level
    if (number_n_level.type == CtListType::None and number_n_level.level == list_info.level+1) {
        // multiline indentation
        return get_multiline_list_element_end_offset(iter_start, list_info);
    }
    return iter_start.get_offset()-1;
}

CtListInfo CtList::get_prev_list_info_on_level(Gtk::TextIter iter_start, int level)
{
    CtListInfo ret_val;
    while (iter_start) {
        if (!char_iter_backward_to_newline(iter_start))
            break;
        CtListInfo list_info = get_paragraph_list_info(iter_start);
        if (!list_info)
            break;
        if (list_info.level < level)
            break;
        if (list_info.level == level) {
            ret_val = list_info;
            break;
        }
    }
    return ret_val;
}

CtListInfo CtList::get_next_list_info_on_level(Gtk::TextIter iter_start, int level)
{
    CtListInfo ret_val;
    while (iter_start) {
        (void)char_iter_forward_to_newline(iter_start);
        CtListInfo list_info = get_paragraph_list_info(iter_start);
        if (!list_info)
            break;
        if (list_info.level < level)
            break;
        if (list_info.level == level) {
            ret_val = list_info;
            break;
        }
    }
    return ret_val;
}

CtListInfo CtList::get_paragraph_list_info(const Gtk::TextIter iter_start_orig, const int count_nl/*= 0*/)
{
    bool buffer_start{false};
    Gtk::TextIter iter_start{iter_start_orig};
    // let's search for the paragraph start
    if (iter_start.get_char() == '\n') {
        if (not iter_start.backward_char()) {
            buffer_start = true; // if we are exactly on the paragraph end
        }
    }
    if (not buffer_start) {
        while (true) {
            if (iter_start.get_char() == '\n') {
                break; // we got the previous paragraph start
            }
            else if (not iter_start.backward_char()) {
                buffer_start = true;
                break; // we reached the buffer start
            }
        }
    }
    if (not buffer_start) {
        iter_start.forward_char();
    }
    // get the number of the paragraph starting with iter_start
    const CtListInfo number_n_level = list_get_number_n_level(iter_start);
    int curr_level = number_n_level.level;
    if (number_n_level) {
        return CtListInfo{number_n_level.type,
                          number_n_level.num_seq,
                          curr_level,
                          number_n_level.aux,
                          iter_start.get_offset(),
                          count_nl};
    }
    if (not buffer_start and curr_level > 0) {
        // may be a list paragraph but after a shift+return
        iter_start.backward_char();
        const CtListInfo list_info = get_paragraph_list_info(iter_start, count_nl+1);
        if (list_info) {
            if ((list_info and list_info.level == (curr_level-1)) or
                (not list_info and list_info.level == curr_level) /* it's used for shift+return */)
            {
                return list_info;
            }
        }
    }
    return CtListInfo{}; // this paragraph is not a list
}

CtTextRange CtList::get_paragraph_iters(Gtk::TextIter* force_iter/*= nullptr*/)
{
    Gtk::TextIter iter_start, iter_end;
    bool is_start_found{false};
    if (!force_iter and _curr_buffer->get_has_selection()) {
        _curr_buffer->get_selection_bounds(iter_start, iter_end); // there's a selection
        // nothing of the line where it ends is selected
        if (iter_end.starts_line()) iter_end.backward_char();
        is_start_found = iter_start == iter_end or iter_start.starts_line();
        if (is_start_found) iter_start.set_line_offset(0);
    }
    else {
        // there's not a selection/iter forced
        if (!force_iter) iter_start = _curr_buffer->get_insert()->get_iter();
        else             iter_start = *force_iter;
        iter_end = iter_start;
        if (iter_start.get_char() == '\n') {
            // we're upon a row end
            if ( not iter_start.backward_char() or  // empty very first line
                 iter_start.get_char() == '\n' ) // empty line
            {
                return CtTextRange{iter_end, iter_end};
            }
        }
    }
    while (iter_end) {
        auto ch = iter_end.get_char();
        if (ch == '\n') break; // we got it
        else if (!iter_end.forward_char())  break; // we reached the buffer end
    }
    while (not is_start_found and (iter_start or iter_start == _curr_buffer->end())) {
        auto ch = iter_start.get_char();
        if (ch == '\n') { // we got it
            iter_start.forward_char();        // step forward to the beginning of the new line
            break;
        }
        else if (!iter_start.backward_char())
            break; // we reached the buffer start
    }
    return CtTextRange{iter_start, iter_end};
}

// Check if ☐ or ☑ or ☒
bool CtList::is_list_todo_beginning(Gtk::TextIter square_bracket_open_iter)
{
    if (_pCtConfig->charsTodo.contains(Glib::ustring(1, square_bracket_open_iter.get_char()))) {
        CtListInfo list_info = get_paragraph_list_info(square_bracket_open_iter);
        if (list_info.type == CtListType::Todo)
            return true;
    }
    return false;
}

// Rotate status between ☐ and ☑ and ☒
void CtList::todo_list_rotate_status(Gtk::TextIter todo_char_iter)
{
    const gunichar todo_char_val = todo_char_iter.get_char();
    auto pConfig = _pCtConfig;
    for (size_t i = 0; i < 3; ++i) {
        if (todo_char_val != pConfig->charsTodo.item()[i]) continue;
        _replace_text(todo_char_iter.get_offset(), 1, pConfig->charsTodo[(i + 1) % 3]);
        return;
    }
}

void CtList::_replace_text(const int start_offset, const int length, const Glib::ustring& text)
{
    // Between two characters the new text takes what both have. The alignment, the indent and the heading
    // of a line are those of its first character
    Gtk::TextIter iter_first_end = _curr_buffer->get_iter_at_offset(start_offset);
    (void)iter_first_end.forward_char();
    const int first_length = iter_first_end.get_offset() - start_offset;
    const int end_offset = _curr_buffer->insert(iter_first_end, text).get_offset();
    _curr_buffer->erase(_curr_buffer->get_iter_at_offset(end_offset), _curr_buffer->get_iter_at_offset(end_offset + length - first_length));
    _curr_buffer->erase(_curr_buffer->get_iter_at_offset(start_offset), _curr_buffer->get_iter_at_offset(start_offset + first_length));
}

bool CtList::char_iter_forward_to_newline(Gtk::TextIter& char_iter)
{
    if (!char_iter.forward_char()) return false;
    while (char_iter.get_char() != '\n')
        if (!char_iter.forward_char())
            return false;
    return true;
}

bool CtList::char_iter_backward_to_newline(Gtk::TextIter& char_iter)
{
    if (!char_iter.backward_char()) return false;
    while (char_iter.get_char() != '\n')
        if (!char_iter.backward_char()) return false;
    return true;
}

void CtList::renumber_following_numbered_items(Gtk::TextIter iter_from, int start_num, int old_num, int level)
{
    CtListInfo list_info = get_next_list_info_on_level(iter_from, level);
    int curr_num = start_num;
    while (list_info and list_info.type == CtListType::Number and list_info.num_seq == old_num) {
        Gtk::TextIter iter_start = _curr_buffer->get_iter_at_offset(list_info.startoffs);
        int end_offset = get_multiline_list_element_end_offset(iter_start, list_info);
        const int num_digits = get_leading_chars_num(list_info.type, list_info.num_seq) - 2;
        const Glib::ustring number = std::to_string(curr_num);
        _replace_text(list_info.startoffs + 3 * list_info.level, num_digits, number);
        end_offset += static_cast<int>(number.size()) - num_digits;
        iter_start = _curr_buffer->get_iter_at_offset(end_offset);
        curr_num += 1;
        old_num += 1;
        list_info = get_next_list_info_on_level(iter_start, level);
    }
}

void CtList::list_change_level(Gtk::TextIter iter_insert, const CtListInfo& list_info, bool level_increase)
{
    int curr_offset = list_info.startoffs;
    int end_offset = get_multiline_list_element_end_offset(iter_insert, list_info);
    int curr_level = list_info.level;
    int next_level = level_increase ? curr_level + 1 : curr_level - 1;
    int original_num = list_info.num_seq;
    Gtk::TextIter iter_start = _curr_buffer->get_iter_at_offset(curr_offset);
    CtListInfo prev_list_info = get_prev_list_info_on_level(iter_start, next_level);
    if (list_info.type != CtListType::Todo) {
        int bull_offset = curr_offset + 3 * list_info.level;
        if (list_info.type == CtListType::Bullet) {
            int bull_idx;
            if (prev_list_info and prev_list_info.type == CtListType::Bullet) {
                bull_idx = prev_list_info.aux;
            }
            else {
                int idx_old = list_info.aux;
                int idx_offset = idx_old - curr_level % (int)_pCtConfig->charsListbul.size();
                bull_idx = (next_level + idx_offset) % (int)_pCtConfig->charsListbul.size();
                if (bull_idx < 0) bull_idx += _pCtConfig->charsListbul.size();
            }
            _replace_text(bull_offset, 1, _pCtConfig->charsListbul[(size_t)bull_idx]);
        }
        else if (list_info.type == CtListType::Number) {
            int this_num, index;
            if (prev_list_info and prev_list_info.type == CtListType::Number) {
                this_num = prev_list_info.num_seq + 1;
                index = prev_list_info.aux;
            }
            else {
                this_num = 1;
                int idx_old = list_info.aux;
                int idx_offset = idx_old - curr_level % CtConst::CHARS_LISTNUM.size();
                index = (next_level + idx_offset) % CtConst::CHARS_LISTNUM.size();
            }
            Glib::ustring text_to = std::to_string(this_num) + Glib::ustring(1, CtConst::CHARS_LISTNUM[(size_t)index]) + CtConst::CHAR_SPACE;
            int lead_num = get_leading_chars_num(list_info.type, list_info.num_seq);
            _replace_text(bull_offset, lead_num, text_to);
        }
    }
    iter_start = _curr_buffer->get_iter_at_offset(curr_offset);
    while (curr_offset < end_offset) {
        if (level_increase) {
            const Glib::ustring first_char(1, iter_start.get_char());
            _replace_text(curr_offset, static_cast<int>(first_char.size()), Glib::ustring(3, CtConst::CHAR_SPACE[0]) + first_char);
            end_offset += 3;
            iter_start = _curr_buffer->get_iter_at_offset(curr_offset + 3);
        }
        else {
            _curr_buffer->erase(iter_start, _curr_buffer->get_iter_at_offset(curr_offset + 3));
            end_offset -= 3;
            iter_start = _curr_buffer->get_iter_at_offset(curr_offset + 1);
        }
        if (not char_iter_forward_to_newline(iter_start) or not iter_start.forward_char()) {
            break;
        }
        curr_offset = iter_start.get_offset();
    }
    if (list_info.type == CtListType::Number) {
        Gtk::TextIter iter_changed = _curr_buffer->get_iter_at_offset(list_info.startoffs);
        CtListInfo changed_info = get_paragraph_list_info(iter_changed);

        if (changed_info and changed_info.type == CtListType::Number) {
            const int after_offset = get_multiline_list_element_end_offset(iter_changed, changed_info);

            // Renumber items remaining at the original indentation level.
            renumber_following_numbered_items(_curr_buffer->get_iter_at_offset(after_offset), original_num, original_num + 1, curr_level);

            // Renumber items at the new indentation level. The items below this one may begin with 1, and go on with its number now.
            const Gtk::TextIter iter_after = _curr_buffer->get_iter_at_offset(after_offset);
            const bool is_joined = level_increase and 1 == get_next_list_info_on_level(iter_after, next_level).num_seq;
            renumber_following_numbered_items(iter_after, changed_info.num_seq + 1, is_joined ? 1 : changed_info.num_seq, next_level);
        }
    }
}

bool CtList::selection_indent(Gtk::TextIter iter_sel_start, Gtk::TextIter iter_sel_end, bool level_increase)
{
    std::vector<std::pair<Gtk::TextIter, CtListInfo>> list_items;
    std::set<int> seen_startoffs;
    std::vector<int> non_list_lines;
    // nothing of the line where it ends is selected
    if (iter_sel_end > iter_sel_start and iter_sel_end.starts_line()) iter_sel_end.backward_char();
    Gtk::TextIter iter_scan = iter_sel_end;
    const int sel_start_line = iter_sel_start.get_line();
    while (true) {
        Gtk::TextIter line_iter = iter_scan;
        line_iter.set_line_offset(0);
        const bool is_first_line = (line_iter.get_line() <= sel_start_line);
        Gtk::TextIter anchor = is_first_line ? iter_sel_start : line_iter;
        CtListInfo list_info = get_paragraph_list_info(anchor);
        if (list_info) {
            if ((level_increase or list_info.level > 0) and seen_startoffs.insert(list_info.startoffs).second) {
                list_items.emplace_back(anchor, list_info);
            }
        }
        else {
            non_list_lines.push_back(line_iter.get_line());
        }
        if (is_first_line or line_iter.get_line() == 0) break;
        iter_scan = _curr_buffer->get_iter_at_line(line_iter.get_line() - 1);
    }
    if (list_items.empty() and non_list_lines.empty()) {
        return false;
    }
    for (auto& item : list_items) {
        auto iter_insert = _curr_buffer->get_iter_at_offset(item.second.startoffs);
        CtListInfo refreshed_info = get_paragraph_list_info(iter_insert);
        if (refreshed_info and (level_increase or refreshed_info.level > 0)) {
            list_change_level(iter_insert, refreshed_info, level_increase);
        }
    }
    const Glib::ustring indent_str = _pCtConfig->spacesInsteadTabs
        ? Glib::ustring(_pCtConfig->tabsWidth, ' ')
        : Glib::ustring("\t");
    for (int line_num : non_list_lines) {
        auto iter_line_start = _curr_buffer->get_iter_at_line(line_num);
        if (not iter_line_start) continue;
        if (level_increase) {
            _curr_buffer->insert(iter_line_start, indent_str);
        }
        else {
            const int start_off = iter_line_start.get_offset();
            Gtk::TextIter iter_end = _curr_buffer->get_iter_at_offset(start_off + (int)indent_str.size());
            if (_curr_buffer->get_text(iter_line_start, iter_end) == indent_str) {
                _curr_buffer->erase(iter_line_start, iter_end);
            }
        }
    }
    return true;
}


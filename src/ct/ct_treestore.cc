/*
 * ct_treestore.cc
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
#include <algorithm>
#include "ct_treestore.h"
#include "ct_misc_utils.h"
#include "ct_storage_control.h"
#include "ct_actions.h"
#include "ct_command_bridge.h"
#include "ct_logging.h"

#if GTKMM_MAJOR_VERSION >= 4
namespace {
void gtk4_refresh_anchored_widgets(Gtk::TextView& textView,
                                   const std::list<CtAnchoredWidget*>& anchoredWidgets,
                                   const char* reason,
                                   const bool doWrapToggle)
{
    (void)reason;
    const int width = textView.get_allocation().get_width();
    if (width <= 0) {
        return;
    }

    for (CtAnchoredWidget* pCtAnchoredWidget : anchoredWidgets) {
        Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor = pCtAnchoredWidget->getTextChildAnchor();
        if (pChildAnchor) {
            const auto anchorWidgets = pChildAnchor->get_widgets();
            const bool hasAnyWidget = not anchorWidgets.empty();
            const bool hasThisWidget = std::find(anchorWidgets.begin(), anchorWidgets.end(), pCtAnchoredWidget) != anchorWidgets.end();
            if (not hasAnyWidget or not hasThisWidget) {
                textView.add_child_at_anchor(*pCtAnchoredWidget, pChildAnchor);
            }
        }
        pCtAnchoredWidget->apply_width_height(width);
        if (not pCtAnchoredWidget->get_hidden()) {
            pCtAnchoredWidget->show();
        }
        pCtAnchoredWidget->queue_draw();
        if (doWrapToggle) {
            pCtAnchoredWidget->queue_allocate();
        }
    }

    if (doWrapToggle) {
        const auto current_wrap_mode = textView.get_wrap_mode();
        const auto alternate_wrap_mode = current_wrap_mode == Gtk::WrapMode::NONE ? Gtk::WrapMode::WORD_CHAR : Gtk::WrapMode::NONE;
        textView.set_wrap_mode(alternate_wrap_mode);
        textView.set_wrap_mode(current_wrap_mode);
    }
    textView.queue_draw();

}
}
#endif

/*static*/bool CtTreeIter::_hitExclusionFromSearch{false};

CtTreeIter::CtTreeIter(Gtk::TreeModel::iterator iter, const CtTreeModelColumns* pColumns, CtMainWin* pCtMainWin)
 : Gtk::TreeModel::iterator{iter}
 , _pColumns{pColumns}
 , _pCtMainWin{pCtMainWin}
{
}

CtTreeIter CtTreeIter::parent() const
{
    if (*this) {
        return CtTreeIter{(*this)->parent(), _pColumns, _pCtMainWin};
    }
    spdlog::error("!! {}", __FUNCTION__);
    return CtTreeIter{};
}

CtTreeIter CtTreeIter::first_child() const
{
    if (*this) {
        return CtTreeIter{(*this)->children().begin(), _pColumns, _pCtMainWin};
    }
    spdlog::error("!! {}", __FUNCTION__);
    return CtTreeIter{};
}

bool CtTreeIter::get_node_read_only() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_read_only();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colNodeIsReadOnly);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

void CtTreeIter::set_node_read_only(const bool val)
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.set_node_read_only(val);
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (*this)->set_value(_pColumns->colNodeIsReadOnly, val);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

gint64 CtTreeIter::get_node_id() const
{
    if (*this) {
        return (*this)->get_value(_pColumns->colNodeUniqueId);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return -1;
}

void CtTreeIter::set_node_id(const gint64 new_id)
{
    if (*this) {
        (*this)->set_value(_pColumns->colNodeUniqueId, new_id);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

gint64 CtTreeIter::get_node_shared_master_id() const
{
    if (*this) {
        return (*this)->get_value(_pColumns->colSharedNodesMasterId);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return -1;
}

void CtTreeIter::set_node_shared_master_id(const gint64 new_master_id)
{
    if (*this) {
        (*this)->set_value(_pColumns->colSharedNodesMasterId, new_master_id);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

gint64 CtTreeIter::get_node_id_data_holder() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            return masterId;
        }
        return (*this)->get_value(_pColumns->colNodeUniqueId);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return -1;
}

std::vector<gint64> CtTreeIter::get_children_node_ids() const
{
    std::vector<gint64> retVec;
    CtTreeIter iterChild = first_child();
    while (iterChild) {
        retVec.push_back(iterChild.get_node_id());
        std::vector<gint64> children_node_ids = iterChild.get_children_node_ids();
        if (not children_node_ids.empty()) {
            vec::vector_extend(retVec, children_node_ids);
        }
        iterChild++;
    }
    return retVec;
}

gint64 CtTreeIter::get_node_sequence() const
{
    if (*this) {
        return (*this)->get_value(_pColumns->colNodeSequence);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return -1;
}

bool CtTreeIter::get_node_is_bold() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_is_bold();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return get_is_bold_from_pango_weight((*this)->get_value(_pColumns->colWeight));
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

bool CtTreeIter::get_node_is_italic() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) return masterIter.get_node_is_italic();
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
        }
        return (*this)->get_value(_pColumns->colStyle) == Pango::Style::STYLE_ITALIC;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

bool CtTreeIter::get_node_is_underline() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) return masterIter.get_node_is_underline();
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
        }
        return (*this)->get_value(_pColumns->colUnderline) != Pango::Underline::UNDERLINE_NONE;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

bool CtTreeIter::get_node_is_strikethrough() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) return masterIter.get_node_is_strikethrough();
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
        }
        return (*this)->get_value(_pColumns->colStrikethrough);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

void CtTreeIter::set_node_is_bold(const bool val)
{
    if (*this) (*this)->set_value(_pColumns->colWeight, get_pango_weight_from_is_bold(val));
    else spdlog::error("!! {}", __FUNCTION__);
}

void CtTreeIter::set_node_is_italic(const bool val)
{
    if (*this) (*this)->set_value(_pColumns->colStyle, val ? Pango::Style::STYLE_ITALIC : Pango::Style::STYLE_NORMAL);
    else spdlog::error("!! {}", __FUNCTION__);
}

void CtTreeIter::set_node_is_underline(const bool val)
{
    if (*this) (*this)->set_value(_pColumns->colUnderline, val ? Pango::Underline::UNDERLINE_SINGLE : Pango::Underline::UNDERLINE_NONE);
    else spdlog::error("!! {}", __FUNCTION__);
}

void CtTreeIter::set_node_is_strikethrough(const bool val)
{
    if (*this) (*this)->set_value(_pColumns->colStrikethrough, val);
    else spdlog::error("!! {}", __FUNCTION__);
}

bool CtTreeIter::get_node_is_excluded_from_search() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_is_excluded_from_search();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        const bool exclude = (*this)->get_value(_pColumns->colNodeIsExcludedFromSearch);
        if (exclude and not _hitExclusionFromSearch) {
            _hitExclusionFromSearch = true;
        }
        return exclude;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

void CtTreeIter::set_node_is_excluded_from_search(const bool val)
{
    if (*this) {
        (*this)->set_value(_pColumns->colNodeIsExcludedFromSearch, val);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

bool CtTreeIter::get_node_children_are_excluded_from_search() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_children_are_excluded_from_search();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        const bool exclude = (*this)->get_value(_pColumns->colNodeChildrenAreExcludedFromSearch);
        if (exclude and not _hitExclusionFromSearch) {
            _hitExclusionFromSearch = true;
        }
        return exclude;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

void CtTreeIter::set_node_children_are_excluded_from_search(const bool val)
{
    if (*this) {
        (*this)->set_value(_pColumns->colNodeChildrenAreExcludedFromSearch, val);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

bool CtTreeIter::get_node_line_wrap() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_line_wrap();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colNodeLineWrap);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

void CtTreeIter::set_node_line_wrap(const bool val)
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.set_node_line_wrap(val);
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (*this)->set_value(_pColumns->colNodeLineWrap, val);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

bool CtTreeIter::get_node_is_hidden_from_agent() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_is_hidden_from_agent();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colNodeIsHiddenFromAgent);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

void CtTreeIter::set_node_is_hidden_from_agent(const bool val)
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.set_node_is_hidden_from_agent(val);
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (*this)->set_value(_pColumns->colNodeIsHiddenFromAgent, val);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

bool CtTreeIter::get_node_children_are_hidden_from_agent() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_children_are_hidden_from_agent();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colNodeChildrenAreHiddenFromAgent);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

void CtTreeIter::set_node_children_are_hidden_from_agent(const bool val)
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.set_node_children_are_hidden_from_agent(val);
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (*this)->set_value(_pColumns->colNodeChildrenAreHiddenFromAgent, val);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

Glib::RefPtr<Gdk::Pixbuf> CtTreeIter::get_node_icon() const
{
    if (*this) {
        return (*this)->get_value(_pColumns->rColPixbuf);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return Glib::RefPtr<Gdk::Pixbuf>{};
}

guint16 CtTreeIter::get_node_custom_icon_id() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_custom_icon_id();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colCustomIconId);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return 0u;
}

Glib::ustring CtTreeIter::get_node_name() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_name();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colNodeName);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return "";
}

void CtTreeIter::set_node_name(const Glib::ustring& node_name)
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.set_node_name(node_name);
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (*this)->set_value(_pColumns->colNodeName, node_name);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

Glib::ustring CtTreeIter::get_node_tags() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_tags();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colNodeTags);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return "";
}

std::string CtTreeIter::get_node_foreground() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_foreground();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colForeground);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return "";
}

std::string CtTreeIter::get_node_syntax_highlighting() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_syntax_highlighting();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colSyntaxHighlighting);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return "";
}

bool CtTreeIter::get_node_is_rich_text() const
{
    return CtConst::RICH_TEXT_ID == get_node_syntax_highlighting();
}

bool CtTreeIter::get_node_is_plain_text() const
{
    return CtConst::PLAIN_TEXT_ID == get_node_syntax_highlighting();
}

bool CtTreeIter::get_node_is_text() const
{
    const std::string syntaxHighl = get_node_syntax_highlighting();
    return CtConst::PLAIN_TEXT_ID == syntaxHighl or CtConst::RICH_TEXT_ID == syntaxHighl;
}

gint64 CtTreeIter::get_node_creating_time() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_creating_time();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colTsCreation);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return 0;
}

gint64 CtTreeIter::get_node_modification_time() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_modification_time();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return (*this)->get_value(_pColumns->colTsLastSave);
    }
    spdlog::error("!! {}", __FUNCTION__);
    return 0;
}

void CtTreeIter::set_node_modification_time(const gint64 modification_time)
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.set_node_modification_time(modification_time);
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (*this)->set_value(_pColumns->colTsLastSave, modification_time);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

void CtTreeIter::set_node_sequence(gint64 num)
{
    if (*this) {
        (*this)->set_value(_pColumns->colNodeSequence, num);
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

std::vector<CtDrawingCanvas> CtTreeIter::get_drawing_canvases() const
{
    return (*this)->get_value(_pColumns->colDrawingCanvases);
}

void CtTreeIter::set_drawing_canvases(const std::vector<CtDrawingCanvas>& canvases)
{
    if (*this) {
        (*this)->set_value(_pColumns->colDrawingCanvases, canvases);
    }
}

void CtTreeIter::set_node_text_buffer(Glib::RefPtr<Gtk::TextBuffer> new_buffer, const std::string& new_syntax_highlighting)
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.set_node_text_buffer(new_buffer, new_syntax_highlighting);
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        remove_all_embedded_widgets();
        (*this)->set_value(_pColumns->rColTextBuffer, new_buffer);
        (*this)->set_value(_pColumns->colSyntaxHighlighting, new_syntax_highlighting);
        pending_edit_db_node_buff();
        pending_edit_db_node_prop();
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

Glib::RefPtr<Gtk::TextBuffer> CtTreeIter::get_node_text_buffer() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_text_buffer();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        Glib::RefPtr<Gtk::TextBuffer> rRetTextBuffer;
        const Gtk::TreeModel::iterator& self = *this;
        if (static_cast<bool>(self)) {
            Gtk::TreeRow row = *self;
            rRetTextBuffer = row.get_value(_pColumns->rColTextBuffer);
            if (not rRetTextBuffer) {
                // text buffer not yet populated
                std::list<CtAnchoredWidget*> anchoredWidgetList{};
                const gint64 nodeId = get_node_id();
                const std::string nodeSyntaxHighl = get_node_syntax_highlighting();
                CtStorageControl* pCtStorageControl = _pCtMainWin->get_ct_storage();
                rRetTextBuffer = pCtStorageControl->get_delayed_text_buffer(nodeId,
                                                                            nodeSyntaxHighl,
                                                                            anchoredWidgetList);
                if (not rRetTextBuffer) {
                    Glib::ustring error;
                    if (not pCtStorageControl->try_reopen(error)) {
                        CtDialogs::error_dialog(str::xml_escape(error), *_pCtMainWin);
                        (void)pCtStorageControl->try_reopen(error);
                    }
                    rRetTextBuffer = pCtStorageControl->get_delayed_text_buffer(nodeId,
                                                                                nodeSyntaxHighl,
                                                                                anchoredWidgetList);
                }
                row.set_value(_pColumns->colAnchoredWidgets, anchoredWidgetList);
                row.set_value(_pColumns->rColTextBuffer, rRetTextBuffer);
            }
        }
        return rRetTextBuffer;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return Glib::RefPtr<Gtk::TextBuffer>{};
}

bool CtTreeIter::get_node_buffer_already_loaded() const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_node_buffer_already_loaded();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        return static_cast<bool>((*this)->get_value(_pColumns->rColTextBuffer));
    }
    spdlog::error("!! {}", __FUNCTION__);
    return false;
}

/*static*/int CtTreeIter::get_pango_weight_from_is_bold(const bool isBold)
{
    return isBold ? PANGO_WEIGHT_HEAVY : PANGO_WEIGHT_NORMAL;
}

/*static*/bool CtTreeIter::get_is_bold_from_pango_weight(const int pangoWeight)
{
    return PANGO_WEIGHT_HEAVY == pangoWeight;
}

void CtTreeIter::remove_all_embedded_widgets()
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                masterIter.remove_all_embedded_widgets();
                return;
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (void)get_node_text_buffer(); // ensure buffer/widgets loaded
        for (CtAnchoredWidget* pWidget : (*this)->get_value(_pColumns->colAnchoredWidgets)) {
            delete pWidget;
        }
        (*this)->set_value(_pColumns->colAnchoredWidgets, std::list<CtAnchoredWidget*>{});
    }
    else {
        spdlog::error("!! {}", __FUNCTION__);
    }
}

// All the PNG images of the node, also the ones in the cells of rich tables
std::vector<CtNodeImage> CtTreeIter::get_images_png() const
{
    std::vector<CtNodeImage> images;
    for (CtAnchoredWidget* pWidget : get_anchored_widgets_fast()) {
        if (auto pImagePng = dynamic_cast<CtImagePng*>(pWidget)) {
            images.push_back(CtNodeImage{pImagePng});
        }
        else if (auto pTable = dynamic_cast<CtTableRich*>(pWidget)) {
            const size_t numCols = pTable->get_num_columns();
            for (size_t cellIdx = 0; cellIdx < pTable->get_num_rows() * numCols; ++cellIdx) {
                for (CtAnchoredWidget* pInCell : pTable->getRichCell(cellIdx / numCols, cellIdx % numCols)->getEmbeddedWidgets()) {
                    if (auto pImagePng = dynamic_cast<CtImagePng*>(pInCell)) {
                        images.push_back(CtNodeImage{pImagePng, pTable, cellIdx});
                    }
                }
            }
        }
    }
    return images;
}

std::list<CtAnchoredWidget*> CtTreeIter::get_anchored_widgets_fast(const char doSort) const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_anchored_widgets_fast();
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        (void)get_node_text_buffer(); // ensure buffer/widgets loaded
        // remove invalid widgets (deleted from buffer)
        std::list<CtAnchoredWidget*> retAnchoredWidgetsList;
        bool resave_widgets{false};
        for (CtAnchoredWidget* pCtAnchoredWidget : (*this)->get_value(_pColumns->colAnchoredWidgets)) {
            Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor = pCtAnchoredWidget->getTextChildAnchor();
            if (pChildAnchor and not pChildAnchor->get_deleted()) {
                retAnchoredWidgetsList.push_back(pCtAnchoredWidget);
            }
            else {
                delete pCtAnchoredWidget;
                resave_widgets = true;
            }
        }
        if (resave_widgets) {
            (*this)->set_value(_pColumns->colAnchoredWidgets, retAnchoredWidgetsList);
        }
        if ('n' != doSort) {
            if ('d' == doSort) {
                // desc
                struct {
                    bool operator()(CtAnchoredWidget* a, CtAnchoredWidget* b) const {
                        return *a > *b;
                    }
                } customCompare;
                retAnchoredWidgetsList.sort(customCompare);
            }
            else {
                // asc
                struct {
                    bool operator()(CtAnchoredWidget* a, CtAnchoredWidget* b) const {
                        return *a < *b;
                    }
                } customCompare;
                retAnchoredWidgetsList.sort(customCompare);
            }
        }
        return retAnchoredWidgetsList;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return std::list<CtAnchoredWidget*>{};
}

std::list<CtAnchoredWidget*> CtTreeIter::get_anchored_widgets(const int start_offset/*= -1*/,
                                                              const int end_offset/*= -1*/,
                                                              const bool also_links/*= false*/) const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_anchored_widgets(start_offset, end_offset);
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = get_node_text_buffer(); // ensure buffer/widgets loaded
        std::list<CtAnchoredWidget*> retAnchoredWidgetsList;
        if ((*this)->get_value(_pColumns->colAnchoredWidgets).size() > 0 or also_links) {
            Gtk::TextIter curr_iter = start_offset >= 0 ? pTextBuffer->get_iter_at_offset(start_offset) : pTextBuffer->begin();
            Glib::ustring lastLinkTagName;
            do {
                if (end_offset >= 0 and curr_iter.get_offset() > end_offset) {
                    break;
                }
                Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor = curr_iter.get_child_anchor();
                if (pChildAnchor) {
                    CtAnchoredWidget* pCtAnchoredWidget = get_anchored_widget(pChildAnchor);
                    if (pCtAnchoredWidget) {
                        pCtAnchoredWidget->updateOffset(curr_iter.get_offset());
                        pCtAnchoredWidget->updateJustification(curr_iter);
                        retAnchoredWidgetsList.push_back(pCtAnchoredWidget);
                    }
                }
                else if (also_links) {
                    // CAREFUL, also_links OPTION NEEDS MANUAL CLEANUP!
                    std::optional<Glib::ustring> tag_name = CtTextIterUtil::iter_get_tag_startingwith(curr_iter, CtConst::TAG_LINK_PREFIX);
                    if (tag_name.has_value() and tag_name.value() != lastLinkTagName) {
                        lastLinkTagName = tag_name.value();
                        CtLinkEntry link_entry = CtMiscUtil::get_link_entry_from_property(lastLinkTagName.substr(5));
                        if (CtLinkType::None != link_entry.type) {
                            Glib::RefPtr<Gtk::TextTag> pTextTag = _pCtMainWin->get_text_tag_table()->lookup(lastLinkTagName);
                            (void)curr_iter.forward_to_tag_toggle(pTextTag);
                            (void)curr_iter.backward_char();
                            auto pCtAnchoredWidget = new CtAnchWidgLink{_pCtMainWin, curr_iter.get_offset(), link_entry,
                                                                        CtTextIterUtil::get_text_iter_alignment(curr_iter, _pCtMainWin)};
                            retAnchoredWidgetsList.push_back(pCtAnchoredWidget);
                                                }
                    }
                }
            }
            while (curr_iter.forward_char());
        }
        return retAnchoredWidgetsList;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return std::list<CtAnchoredWidget*>{};
}

CtAnchoredWidget* CtTreeIter::get_anchored_widget(Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor) const
{
    if (*this) {
        const gint64 masterId = (*this)->get_value(_pColumns->colSharedNodesMasterId);
        if (masterId > 0) {
            CtTreeIter masterIter = _pCtMainWin->get_tree_store().get_node_from_node_id(masterId);
            if (masterIter) {
                return masterIter.get_anchored_widget(pChildAnchor);
            }
            spdlog::error("!! {} master {}", __FUNCTION__, masterId);
            (*this)->set_value(_pColumns->colSharedNodesMasterId, static_cast<gint64>(0));
        }
        for (CtAnchoredWidget* pCtAnchoredWidget : (*this)->get_value(_pColumns->colAnchoredWidgets)) {
            if (pChildAnchor == pCtAnchoredWidget->getTextChildAnchor()) {
                return pCtAnchoredWidget;
            }
        }
        return nullptr;
    }
    spdlog::error("!! {}", __FUNCTION__);
    return nullptr;
}

void CtTreeIter::pending_edit_db_node_prop()
{
    _pCtMainWin->get_ct_storage()->pending_edit_db_node_prop(get_node_id_data_holder());
}

void CtTreeIter::pending_edit_db_node_buff()
{
    _pCtMainWin->get_ct_storage()->pending_edit_db_node_buff(get_node_id_data_holder());
}

void CtTreeIter::pending_edit_db_node_hier()
{
    _pCtMainWin->get_ct_storage()->pending_edit_db_node_hier(get_node_id());
}

void CtTreeIter::pending_new_db_node()
{
    _pCtMainWin->get_ct_storage()->pending_new_db_node(get_node_id());
}

const char* CtTreeIter::get_cherrytree_filepath() const
{
    CtStorageControl* pCtStorageControl = _pCtMainWin->get_ct_storage();
    return pCtStorageControl ? pCtStorageControl->get_file_path().c_str() : "";
}

CtTreeStore::CtTreeStore(CtMainWin* pCtMainWin)
 : _pCtMainWin{pCtMainWin}
{
    _rTreeStore = Gtk::TreeStore::create(_columns);
}

CtTreeStore::~CtTreeStore()
{
    _iter_delete_anchored_widgets(_rTreeStore->children());
    for (sigc::connection& sigc_conn : _curr_node_sigc_conn) {
        sigc_conn.disconnect();
    }
}

void CtTreeStore::pending_rm_db_nodes(const std::vector<gint64>& node_ids)
{
    _pCtMainWin->get_ct_storage()->pending_rm_db_nodes(node_ids);
}

void CtTreeStore::pending_edit_db_bookmarks()
{
    _pCtMainWin->get_ct_storage()->pending_edit_db_bookmarks();
}

void CtTreeStore::_iter_delete_anchored_widgets(const Gtk::TreeModel::Children& children)
{
    for (auto const_iter = children.begin(); const_iter != children.end(); ++const_iter) {
        Gtk::TreeModel::iterator treeIter = _rTreeStore->get_iter(_rTreeStore->get_path(const_iter));
        if (not treeIter) {
            continue;
        }
        Gtk::TreeRow row = *treeIter;
        // only the master deletes the widgets
        if (row.get_value(_columns.colSharedNodesMasterId) <= 0) {
            for (CtAnchoredWidget* pCtAnchoredWidget : row.get_value(_columns.colAnchoredWidgets)) {
                delete pCtAnchoredWidget;
                //printf("~pCtAnchoredWidget\n");
            }
        }
        row.get_value(_columns.colAnchoredWidgets).clear();

        _iter_delete_anchored_widgets(row.children());
    }
}

void CtTreeStore::erase_appended_nodes(const Gtk::TreeModel::iterator& parentIter, const size_t numKept)
{
    Gtk::TreeModel::iterator treeIter = (parentIter ? parentIter->children() : _rTreeStore->children()).begin();
    for (size_t i = 0u; treeIter and i < numKept; ++i) ++treeIter;
    while (treeIter) {
        Gtk::TreeRow row = *treeIter;
        // only the master deletes the widgets
        if (row.get_value(_columns.colSharedNodesMasterId) <= 0) {
            for (CtAnchoredWidget* pCtAnchoredWidget : row.get_value(_columns.colAnchoredWidgets)) delete pCtAnchoredWidget;
        }
        _iter_delete_anchored_widgets(row.children());
        treeIter = _rTreeStore->erase(treeIter);
    }
}

void CtTreeStore::treeview_set_tree_path_n_text_cursor(CtTreeView* pTreeView,
                                                       const std::string& node_path,
                                                       const int cursor_pos,
                                                       const int v_adj_val)
{
    bool treeSelFromConfig{false};
    if (not node_path.empty()) {
        Gtk::TreeModel::iterator treeIter = _rTreeStore->get_iter(node_path);
        if (static_cast<bool>(treeIter)) {
            pTreeView->set_cursor_safe(treeIter);
            treeSelFromConfig = true;
            if (_pCtMainWin->get_ct_config()->treeClickExpand) {
                pTreeView->expand_row(_rTreeStore->get_path(treeIter), false/*open_all*/);
            }
            CtTreeIter ctTreeIter = to_ct_tree_iter(treeIter);
            _pCtMainWin->text_view_apply_cursor_position(ctTreeIter, cursor_pos, v_adj_val);
        }
    }
    if (not treeSelFromConfig) {
        const Gtk::TreeModel::iterator treeIter = get_iter_first();
        if (static_cast<bool>(treeIter)) {
            pTreeView->set_cursor(_rTreeStore->get_path(treeIter));
        }
    }
}

std::string CtTreeStore::treeview_get_tree_expanded_collapsed_string(Gtk::TreeView& treeView)
{
    std::vector<std::string> expanded_collapsed_vec;
    _rTreeStore->foreach(
        [this, &treeView, &expanded_collapsed_vec](const Gtk::TreePath& path, const Gtk::TreeModel::iterator& iter)->bool{
            expanded_collapsed_vec.push_back(std::to_string(iter->get_value(_columns.colNodeUniqueId))
                                             + ","
                                             + (treeView.row_expanded(path) ? "True" : "False"));
            return false; /* false for continue */
        }
    );
    return str::join(expanded_collapsed_vec, "_");
}

void CtTreeStore::treeview_set_tree_expanded_collapsed_string(const std::string& expanded_collapsed_string, Gtk::TreeView& treeView, bool nodes_bookm_exp)
{
    std::map<gint64, bool> expanded_collapsed_dict;
    auto expand_collapsed_vec = str::split(expanded_collapsed_string, "_");
    for (const std::string& element: expand_collapsed_vec) {
        auto couple = str::split(element, ",");
        if (couple.size() == 2) {
            expanded_collapsed_dict[std::stoll(couple[0])] = CtStrUtil::is_str_true(couple[1]);
        }
    }
    treeView.collapse_all();
    _rTreeStore->foreach(
        [this, &treeView, &expanded_collapsed_dict, &nodes_bookm_exp](const Gtk::TreePath& path, const Gtk::TreeModel::iterator& iter)->bool{
            gint64 node_id = iter->get_value(_columns.colNodeUniqueId);
            if (map::exists(expanded_collapsed_dict, node_id) and expanded_collapsed_dict.at(node_id)) {
                treeView.expand_row(path, false);
            }
            else if (nodes_bookm_exp and vec::exists(_bookmarks, node_id) and iter->parent()) {
                treeView.expand_to_path(_rTreeStore->get_path(iter->parent()));
            }
            return false; /* false for continue */
        }
    );
}

void CtTreeStore::tree_view_connect(Gtk::TreeView* pTreeView)
{
    pTreeView->set_model(_rTreeStore);

    // if change column num, then change CtTreeView::TITLE_COL_NUM
    Gtk::TreeView::Column* pColumns = Gtk::manage(new Gtk::TreeView::Column(""));
    pColumns->pack_start(_columns.rColPixbuf, /*expand=*/false);
    pColumns->pack_start(_columns.rColPixbufAux, /*expand=*/false);
    pColumns->pack_start(_columns.colNodeName);
    pColumns->set_spacing(2);
    pColumns->set_expand(true);
    pTreeView->append_column(*pColumns);

    Gtk::TreeViewColumn* pTVCol0 = pTreeView->get_column(CtTreeView::TITLE_COL_NUM);
    std::vector<Gtk::CellRenderer*> cellRenderers0 = pTVCol0->get_cells();
    if (cellRenderers0.size() > 1) {
        Gtk::CellRendererPixbuf* pCellRendererAux = dynamic_cast<Gtk::CellRendererPixbuf*>(cellRenderers0[1]);
        if (nullptr != pCellRendererAux) {
            pTVCol0->set_cell_data_func(
                *pCellRendererAux,
                [this](Gtk::CellRenderer* pCell, const Gtk::TreeModel::iterator& treeIter){
                    pCell->property_visible() = not _pCtMainWin->get_ct_config()->auxIconHide
                                                and bool(treeIter->get_value(_columns.rColPixbufAux));
                }
            );
        }
        if (cellRenderers0.size() > 2) {
            Gtk::CellRendererText *pCellRendererText = dynamic_cast<Gtk::CellRendererText*>(cellRenderers0[2]);
            if (nullptr != pCellRendererText) {
                pTVCol0->add_attribute(pCellRendererText->property_weight(), _columns.colWeight);
                pTVCol0->add_attribute(pCellRendererText->property_style(), _columns.colStyle);
                pTVCol0->add_attribute(pCellRendererText->property_underline(), _columns.colUnderline);
                pTVCol0->add_attribute(pCellRendererText->property_strikethrough(), _columns.colStrikethrough);
                pTVCol0->set_cell_data_func(
                    *pCellRendererText,
                    [this](Gtk::CellRenderer* pCell, const Gtk::TreeModel::iterator& treeIter){
                        Gtk::TreeRow row = *treeIter;
                        if (row.get_value(_columns.colForeground).empty()) {
                            dynamic_cast<Gtk::CellRendererText*>(pCell)->property_foreground() = _pCtMainWin->get_ct_config()->ttDefFg;
                        }
                        else {
                            dynamic_cast<Gtk::CellRendererText*>(pCell)->property_foreground() = row.get_value(_columns.colForeground);
                        }
                    }
                );
            }
        }
    }
}

void CtTreeStore::text_view_apply_textbuffer(CtTreeIter& treeIter, CtTextView* pCtTextView)
{
    auto& textView = pCtTextView->mm();
    if (not static_cast<bool>(treeIter)) {
        pCtTextView->set_buffer(Glib::RefPtr<Gtk::TextBuffer>{});
        pCtTextView->set_spell_check(false);
        textView.set_sensitive(false);
        return;
    }

    // disconnect signals connected to prev node
    for (sigc::connection& sigc_conn : _curr_node_sigc_conn) {
        sigc_conn.disconnect();
    }
    _curr_node_sigc_conn.clear();

    const gint64 nodeMasterId = treeIter.get_node_shared_master_id();
    const gint64 nodeId = treeIter.get_node_id();
    const Glib::ustring nodeName = treeIter.get_node_name();
    if (nodeMasterId <= 0) spdlog::debug("Node {} > {}", nodeId, nodeName.raw());
    else spdlog::debug("Node {}[{}] > {}", nodeId, nodeMasterId, nodeName.raw());

    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = treeIter.get_node_text_buffer();
    _pCtMainWin->apply_syntax_highlighting(pTextBuffer, treeIter.get_node_syntax_highlighting(), false/*forceReApply*/);
    pCtTextView->setup_for_syntax(treeIter.get_node_syntax_highlighting());
    pCtTextView->set_buffer(pTextBuffer);
    pCtTextView->set_spell_check(treeIter.get_node_is_text());
    textView.set_sensitive(true);
    textView.set_editable(not treeIter.get_node_read_only());
    #if GTKMM_MAJOR_VERSION >= 4
    textView.set_wrap_mode(treeIter.get_node_line_wrap() ? Gtk::WrapMode::WORD_CHAR : Gtk::WrapMode::NONE);
    #else
    textView.set_wrap_mode(treeIter.get_node_line_wrap() ? Gtk::WrapMode::WRAP_WORD_CHAR : Gtk::WrapMode::WRAP_NONE);
    #endif
    pCtTextView->cursor_and_tooltips_reset();

    std::list<CtAnchoredWidget*> anchored_widgets_to_hide;
#if GTKMM_MAJOR_VERSION >= 4
    std::list<CtAnchoredWidget*> anchored_widgets_to_relayout;
#endif
    for (CtAnchoredWidget* pCtAnchoredWidget : treeIter.get_anchored_widgets_fast()) {
        Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor = pCtAnchoredWidget->getTextChildAnchor();
        if (pChildAnchor) {
            const auto anchorWidgets = pChildAnchor->get_widgets();
            const bool hasThisWidget = std::find(anchorWidgets.begin(), anchorWidgets.end(), pCtAnchoredWidget) != anchorWidgets.end();
            if (not hasThisWidget) {
                // Gtk::TextIter textIter = pTextBuffer->get_iter_at_child_anchor(pChildAnchor);
                textView.add_child_at_anchor(*pCtAnchoredWidget, pChildAnchor);
                pCtAnchoredWidget->apply_width_height(textView.get_allocation().get_width());
                pCtAnchoredWidget->apply_syntax_highlighting(false/*forceReApply*/);
    #if GTKMM_MAJOR_VERSION >= 4
                // GTK4: widgets don't auto-show after add_child_at_anchor
                pCtAnchoredWidget->show();
                anchored_widgets_to_relayout.push_back(pCtAnchoredWidget);
    #endif
            }
            else {
                // this happens if we click on a node that is already selected, not an issue
                // we simply must not add the same widget to the anchor again
            }
            if (pCtAnchoredWidget->get_hidden()) {
                anchored_widgets_to_hide.push_back(pCtAnchoredWidget);
            }
        }
        else {
            spdlog::error("!! {} pChildAnchor", __FUNCTION__);
        }
    }

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    textView.show_all();
#else
    Glib::signal_idle().connect([pCtTextView, anchored_widgets_to_relayout]() {
        gtk4_refresh_anchored_widgets(pCtTextView->mm(), anchored_widgets_to_relayout, "post-load-idle", true/*doWrapToggle*/);
        return false;
    });
    // GTK4: queue_draw to ensure proper rendering of text and anchored widgets
    textView.queue_draw();
#endif
    // we shouldn't lose focus from TREE because TREE shortcuts/arrays movement stop working
    // pTextView->grab_focus();

    // Apply current zoom level to images if font is currently zoomed
    if (treeIter.get_node_is_rich_text()) {
        const int resetSize = _pCtMainWin->get_ct_config()->rtResetFontSize;
        if (resetSize > 0) {
            const Pango::FontDescription fontDesc(_pCtMainWin->get_ct_config()->rtFont);
            const int currSize = fontDesc.get_size() / Pango::SCALE;
            if (currSize != resetSize) {
                const double scaleFactor = (double)currSize / resetSize;
                for (auto* widget : treeIter.get_anchored_widgets_fast()) {
                    const auto wtype = widget->get_type();
                    if (wtype == CtAnchWidgType::ImagePng or wtype == CtAnchWidgType::ImageLatex) {
                        static_cast<CtImage*>(widget)->apply_zoom(scaleFactor);
                    }
                    else if (wtype == CtAnchWidgType::CodeBox) {
                        static_cast<CtCodebox*>(widget)->apply_zoom(scaleFactor);
                    }
                    else if (wtype == CtAnchWidgType::TableHeavy) {
                        static_cast<CtTableHeavy*>(widget)->apply_zoom(scaleFactor);
                    }
                    else if (wtype == CtAnchWidgType::TableLight) {
                        static_cast<CtTableLight*>(widget)->apply_zoom(scaleFactor);
                    }
                    else if (wtype == CtAnchWidgType::TableRich) {
                        auto* pTable = static_cast<CtTableRich*>(widget);
                        pTable->apply_zoom(scaleFactor);
                        for (size_t r = 0; r < pTable->get_num_rows(); ++r) {
                            for (size_t c = 0; c < pTable->get_num_columns(); ++c) {
                                for (auto* emb : pTable->getRichCell(r, c)->getEmbeddedWidgets()) {
                                    const auto embType = emb->get_type();
                                    if (embType == CtAnchWidgType::ImagePng or embType == CtAnchWidgType::ImageLatex) {
                                        static_cast<CtImage*>(emb)->apply_zoom(scaleFactor);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    for (CtAnchoredWidget* pCtAnchoredWidget : anchored_widgets_to_hide) {
        pCtAnchoredWidget->hide();
    }

    // connect signals
    _curr_node_sigc_conn.push_back(
        pTextBuffer->signal_modified_changed().connect(sigc::bind(
            sigc::mem_fun(*this, &CtTreeStore::_on_textbuffer_modified_changed), pTextBuffer
        ))
    );
    // Each change, and not only the first one: the page may have had others before it was shown
    _curr_node_sigc_conn.push_back(
        pTextBuffer->signal_changed().connect([this]() {
            if (_pCtMainWin->user_active()) _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
        })
    );
    _curr_node_sigc_conn.push_back(
        pTextBuffer->signal_insert().connect(sigc::mem_fun(*this, &CtTreeStore::_on_textbuffer_insert), false)
    );
    _curr_node_sigc_conn.push_back(
        pTextBuffer->signal_erase().connect(sigc::mem_fun(*this, &CtTreeStore::_on_textbuffer_erase), false)
    );
    _curr_node_sigc_conn.push_back(
        pTextBuffer->signal_mark_set().connect(sigc::mem_fun(*this, &CtTreeStore::_on_textbuffer_mark_set), false)
    );
    if (treeIter.get_node_is_rich_text()) {
        const auto nodeIdDataHolder = treeIter.get_node_id_data_holder();
        // Command pattern handles scroll position tracking via edit sessions
        _curr_node_sigc_conn.push_back(
            _pCtMainWin->getScrolledwindowText().get_vadjustment()->signal_value_changed().connect([this, nodeIdDataHolder](){
                // Scroll position tracking removed with state machine
            })
        );
    }
}

int CtTreeStore::get_tree_icon_size() const
{
    const Glib::ustring& currentFont = _pCtMainWin->get_ct_config()->treeFont;
    if (_cached_icon_size > 0 && currentFont == _cached_tree_font) {
        return _cached_icon_size;
    }

    Pango::FontDescription fontDesc(currentFont);
    const int fontSize = fontDesc.get_size() / Pango::SCALE;
    _cached_icon_size = fontSize <= 0 ? 16 : std::max(8, (fontSize * 16) / 10);
    _cached_tree_font = currentFont;
    return _cached_icon_size;
}

Glib::RefPtr<Gdk::Pixbuf> CtTreeStore::_get_node_icon(int nodeDepth, const std::string &syntax, guint32 customIconId)
{
    const char* stock_id = get_node_icon(nodeDepth, syntax, customIconId);
    const int icon_size = get_tree_icon_size();
    #if GTKMM_MAJOR_VERSION < 4
    return _pCtMainWin->get_icon_theme()->load_icon(stock_id, icon_size);
    #else
    try {
        return Gdk::Pixbuf::create_from_resource(std::string{"/icons/"} + stock_id + ".svg",
                                                icon_size, icon_size, false);
    } catch (...) {}
    return Glib::RefPtr<Gdk::Pixbuf>{};
    #endif
}

const char* CtTreeStore::get_node_icon(int nodeDepth, const std::string &syntax, guint32 customIconId)
{
    if (0 != customIconId) {
        // customIconId
        return CtStockIcon::at(customIconId);
    }
    if (CtConst::NODE_ICON_TYPE_NONE == _pCtMainWin->get_ct_config()->nodesIcons) {
        // NODE_ICON_TYPE_NONE
        return CtStockIcon::at(CtConst::NODE_ICON_NO_ICON_ID);
    }
    if (CtStrUtil::contains(std::array<const gchar*, 2>{CtConst::RICH_TEXT_ID, CtConst::PLAIN_TEXT_ID}, syntax.c_str())) {
        // text node
        if (CtConst::NODE_ICON_TYPE_CHERRY == _pCtMainWin->get_ct_config()->nodesIcons) {
            if (nodeDepth >= static_cast<int>(CtConst::NODE_CHERRY_ICONS.size())) {
                nodeDepth %= CtConst::NODE_CHERRY_ICONS.size();
            }
            return CtConst::NODE_CHERRY_ICONS.at(nodeDepth);
        }
        // NODE_ICON_TYPE_CUSTOM
        return CtStockIcon::at(_pCtMainWin->get_ct_config()->defaultIconText);
    }
    // code node
    return _pCtMainWin->get_code_icon_name(syntax);
}

void CtTreeStore::get_node_data(const Gtk::TreeModel::iterator& treeIter, CtNodeData& nodeData, const bool loadTextBuffer)
{
    Gtk::TreeRow row = *treeIter;

    nodeData.nodeId = row[_columns.colNodeUniqueId];
    nodeData.sharedNodesMasterId = row[_columns.colSharedNodesMasterId];
    nodeData.sequence = row[_columns.colNodeSequence];

    CtTreeIter ctTreeIter;
    if (nodeData.sharedNodesMasterId > 0) {
        ctTreeIter = get_node_from_node_id(nodeData.sharedNodesMasterId);
        if (ctTreeIter) {
            row = *ctTreeIter;
        }
        else {
            spdlog::error("!! {}", __FUNCTION__);
            ctTreeIter = to_ct_tree_iter(treeIter);
        }
    }
    else {
        ctTreeIter = to_ct_tree_iter(treeIter);
    }

    if (loadTextBuffer) {
        nodeData.pTextBuffer = ctTreeIter.get_node_text_buffer(); // ensure buffer/widgets loaded
        nodeData.anchoredWidgets = row[_columns.colAnchoredWidgets];
    }
    nodeData.name =  row[_columns.colNodeName];
    nodeData.syntax = row[_columns.colSyntaxHighlighting];
    nodeData.tags = row[_columns.colNodeTags];
    nodeData.isReadOnly = row[_columns.colNodeIsReadOnly];
    nodeData.excludeMeFromSearch = row[_columns.colNodeIsExcludedFromSearch];
    nodeData.excludeChildrenFromSearch = row[_columns.colNodeChildrenAreExcludedFromSearch];
    nodeData.lineWrap = row[_columns.colNodeLineWrap];
    nodeData.hideMeFromAgent = row[_columns.colNodeIsHiddenFromAgent];
    nodeData.hideChildrenFromAgent = row[_columns.colNodeChildrenAreHiddenFromAgent];
    nodeData.customIconId = row[_columns.colCustomIconId];
    nodeData.isBold = CtTreeIter::get_is_bold_from_pango_weight(row[_columns.colWeight]);
    nodeData.isItalic = row[_columns.colStyle] == Pango::Style::STYLE_ITALIC;
    nodeData.isUnderline = row[_columns.colUnderline] != Pango::Underline::UNDERLINE_NONE;
    nodeData.isStrikethrough = row[_columns.colStrikethrough];
    nodeData.foregroundRgb24 = row[_columns.colForeground];
    nodeData.tsCreation = row[_columns.colTsCreation];
    nodeData.tsLastSave = row[_columns.colTsLastSave];
    nodeData.drawingCanvases = row[_columns.colDrawingCanvases];
}

void CtTreeStore::update_node_data(const Gtk::TreeModel::iterator& treeIter, const CtNodeData& nodeData)
{
    Gtk::TreeRow row = *treeIter;

    row[_columns.colNodeUniqueId] = nodeData.nodeId;
    row[_columns.colSharedNodesMasterId] = nodeData.sharedNodesMasterId;
    row[_columns.colNodeSequence] = nodeData.sequence;

    row[_columns.rColPixbuf] = _get_node_icon(_rTreeStore->iter_depth(treeIter), nodeData.syntax, nodeData.customIconId);
    row[_columns.colNodeName] = nodeData.name;
    row[_columns.rColTextBuffer] = nodeData.pTextBuffer;
    row[_columns.colSyntaxHighlighting] = nodeData.syntax;
    row[_columns.colNodeTags] = nodeData.tags;
    row[_columns.colNodeIsReadOnly] = nodeData.isReadOnly;
    row[_columns.colNodeIsExcludedFromSearch] = nodeData.excludeMeFromSearch;
    row[_columns.colNodeChildrenAreExcludedFromSearch] = nodeData.excludeChildrenFromSearch;
    row[_columns.colNodeLineWrap] = nodeData.lineWrap;
    row[_columns.colNodeIsHiddenFromAgent] = nodeData.hideMeFromAgent;
    row[_columns.colNodeChildrenAreHiddenFromAgent] = nodeData.hideChildrenFromAgent;
    row[_columns.colCustomIconId] = (guint16)nodeData.customIconId;
    row[_columns.colWeight] = CtTreeIter::get_pango_weight_from_is_bold(nodeData.isBold);
    row[_columns.colStyle] = nodeData.isItalic ? Pango::Style::STYLE_ITALIC : Pango::Style::STYLE_NORMAL;
    row[_columns.colUnderline] = nodeData.isUnderline ? Pango::Underline::UNDERLINE_SINGLE : Pango::Underline::UNDERLINE_NONE;
    row[_columns.colStrikethrough] = nodeData.isStrikethrough;
    row[_columns.colForeground] = nodeData.foregroundRgb24;
    row[_columns.colTsCreation] = nodeData.tsCreation;
    row[_columns.colTsLastSave] = nodeData.tsLastSave;
    row[_columns.colAnchoredWidgets] = nodeData.anchoredWidgets;
    row[_columns.colDrawingCanvases] = nodeData.drawingCanvases;

    update_node_aux_icon(treeIter);
    add_used_tags(nodeData.tags);
    _nodes_names_dict[nodeData.nodeId] = nodeData.name;
}

void CtTreeStore::update_node_icon(const Gtk::TreeModel::iterator& treeIter)
{
    CtTreeIter ctTreeIter = to_ct_tree_iter(treeIter);
    auto icon = _get_node_icon(_rTreeStore->iter_depth(treeIter),
                               ctTreeIter.get_node_syntax_highlighting(),
                               ctTreeIter.get_node_custom_icon_id());
    treeIter->set_value(_columns.rColPixbuf, icon);
}

void CtTreeStore::update_nodes_icon(Gtk::TreeModel::iterator father_iter, bool cherry_only)
{
    if (cherry_only and
        CtConst::NODE_ICON_TYPE_CHERRY != _pCtMainWin->get_ct_config()->nodesIcons)
    {
        return;
    }
    if (father_iter) {
        update_node_icon(father_iter);
        update_node_aux_icon(father_iter);
    }
    auto children = father_iter ? father_iter->children() : _rTreeStore->children();
    for (auto child_const_iter = children.begin(); child_const_iter != children.end(); ++child_const_iter)
    {
        Gtk::TreeModel::iterator child_iter = _rTreeStore->get_iter(_rTreeStore->get_path(child_const_iter));
        if (child_iter) {
            update_nodes_icon(child_iter, cherry_only);
        }
    }
}

void CtTreeStore::update_node_aux_icon(const Gtk::TreeModel::iterator& treeIter)
{
    // use low level treeIter here, only data local to the id
    // no magic to try and fetch the master as this data is anyway
    // replicated for rendering ans this method is also called
    // when loading the tree and the master may not be loaded yet
    const bool is_ro = treeIter->get_value(_columns.colNodeIsReadOnly);
    const bool is_bookmark = vec::exists(_bookmarks, treeIter->get_value(_columns.colNodeUniqueId));
    const bool is_excl_search = treeIter->get_value(_columns.colNodeIsExcludedFromSearch) or
                                treeIter->get_value(_columns.colNodeChildrenAreExcludedFromSearch);
    // CtProtectedAreas is the only source of truth for this; the areas are
    // registered after the tree is built, which is why load_records() refreshes
    // the icons of the roots it takes on
    const gint64 aux_node_id = treeIter->get_value(_columns.colNodeUniqueId);
    const bool is_protected_root = _pCtMainWin->get_protected_areas().is_protected_root(aux_node_id);
    const bool is_area_unlocked = is_protected_root and
        _pCtMainWin->get_protected_areas().is_unlocked(aux_node_id);
    auto f_getAuxStock = [is_ro, is_bookmark, is_excl_search, is_protected_root, is_area_unlocked]()->std::string{
        // whether an area is open or shut matters more than the other badges
        if (is_protected_root) {
            return is_area_unlocked ? "ct_keys" : "ct_shield";
        }
        if (is_ro) {
            if (is_bookmark) {
                if (is_excl_search) {
                    return "ct_ghostlockpin";
                }
                return "ct_lockpin";
            }
            if (is_excl_search) {
                return "ct_ghostlock";
            }
            return "ct_locked";
        }
        if (is_bookmark) {
            if (is_excl_search) {
                return "ct_ghostpin";
            }
            return "ct_pin";
        }
        if (is_excl_search) {
            return "ct_ghost";
        }
        return "";
    };

    auto stock_id = f_getAuxStock();
    if (stock_id.empty()) {
        treeIter->set_value(_columns.rColPixbufAux, Glib::RefPtr<Gdk::Pixbuf>{});
    }
    else {
        const int icon_size = get_tree_icon_size();
        #if GTKMM_MAJOR_VERSION < 4
        treeIter->set_value(_columns.rColPixbufAux, _pCtMainWin->get_icon_theme()->load_icon(stock_id, icon_size));
        #else
        try {
            treeIter->set_value(_columns.rColPixbufAux, Gdk::Pixbuf::create_from_resource(
                std::string{"/icons/"} + stock_id + ".svg", icon_size, icon_size, false));
        } catch (...) {
            treeIter->set_value(_columns.rColPixbufAux, Glib::RefPtr<Gdk::Pixbuf>{});
        }
        #endif
    }
}

Gtk::TreeModel::iterator CtTreeStore::append_node(CtNodeData* pNodeData, const Gtk::TreeModel::iterator* pParentIter)
{
    Gtk::TreeModel::iterator newIter;
    //std::cout << pNodeData->name << std::endl;

    if (nullptr == pParentIter) {
        newIter = _rTreeStore->append();
    }
    else {
        newIter = _rTreeStore->append(static_cast<Gtk::TreeRow>(**pParentIter).children());
    }
    update_node_data(newIter, *pNodeData);
    return newIter;
}

Gtk::TreeModel::iterator CtTreeStore::insert_node(CtNodeData* pNodeData, const Gtk::TreeModel::iterator& afterIter)
{
    Gtk::TreeModel::iterator newIter = _rTreeStore->insert_after(afterIter);
    update_node_data(newIter, *pNodeData);
    return newIter;
}

void CtTreeStore::_on_textbuffer_modified_changed(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer)
{
    if (_pCtMainWin->user_active() and pTextBuffer->get_modified()) {
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);
    }
}

void CtTreeStore::_on_textbuffer_insert(const Gtk::TextBuffer::iterator& pos, const Glib::ustring& text, int /*bytes*/)
{
    if (_pCtMainWin->user_active() and not _pCtMainWin->get_text_view().column_edit_get_own_insert_delete_active()) {
        _pCtMainWin->get_text_view().column_edit_text_inserted(pos, text);
        CtTreeIter currTreeIter = _pCtMainWin->curr_tree_iter();
        if (currTreeIter and currTreeIter.get_node_is_rich_text()) {
            // Command pattern handles text variation tracking via edit sessions
        }
    }
}

void CtTreeStore::_on_textbuffer_erase(const Gtk::TextBuffer::iterator& range_start, const Gtk::TextBuffer::iterator& range_end)
{
    if (_pCtMainWin->user_active() and not _pCtMainWin->get_text_view().column_edit_get_own_insert_delete_active()) {
       _pCtMainWin->get_text_view().column_edit_text_removed(range_start, range_end);
        CtTreeIter currTreeIter = _pCtMainWin->curr_tree_iter();
        if (currTreeIter and currTreeIter.get_node_is_rich_text()) {
            // Command pattern handles text variation tracking via edit sessions
        }
    }
}

void CtTreeStore::_on_textbuffer_mark_set(const Gtk::TextIter& /*iter*/, const Glib::RefPtr<Gtk::TextMark>& rMark)
{
    if (_pCtMainWin->user_active()) {
        if (rMark->get_name() == "insert") {
            auto pBridge = _pCtMainWin->get_command_bridge();
            if (pBridge && pBridge->isActive()) {
                pBridge->onCursorMoved();
            }
            _pCtMainWin->get_text_view().column_edit_selection_update();
        }
    }
}

void CtTreeStore::addAnchoredWidgets(CtTreeIter ctTreeIter,
                                     std::list<CtAnchoredWidget*> anchoredWidgetList,
                                     Gtk::TextView* pTextView)
{
    const gint64 masterId = ctTreeIter.get_node_shared_master_id();
    CtTreeIter ctMasterIter;
    if (masterId > 0) {
        ctMasterIter = get_node_from_node_id(masterId);
    }
    std::list<CtAnchoredWidget*> widgets = (masterId > 0 and ctMasterIter) ?
        ctMasterIter->get_value(_columns.colAnchoredWidgets) : ctTreeIter->get_value(_columns.colAnchoredWidgets);
    for (CtAnchoredWidget* new_widget : anchoredWidgetList) {
        widgets.push_back(new_widget);
    }
    if (masterId > 0 and ctMasterIter) {
        ctMasterIter->set_value(_columns.colAnchoredWidgets, widgets);
    }
    else {
        ctTreeIter->set_value(_columns.colAnchoredWidgets, widgets);
    }

    // The node data can be duplicated without attaching widgets to a visible text view.
    if (not pTextView) return;
    for (CtAnchoredWidget* pCtAnchoredWidget : anchoredWidgetList) {
        Glib::RefPtr<Gtk::TextChildAnchor> pChildAnchor = pCtAnchoredWidget->getTextChildAnchor();
        if (pChildAnchor) {
            const auto anchorWidgets = pChildAnchor->get_widgets();
            const bool hasThisWidget = std::find(anchorWidgets.begin(), anchorWidgets.end(), pCtAnchoredWidget) != anchorWidgets.end();
            if (pTextView && not hasThisWidget) {
                pTextView->add_child_at_anchor(*pCtAnchoredWidget, pChildAnchor);
                pCtAnchoredWidget->apply_width_height(pTextView->get_allocation().get_width());
                pCtAnchoredWidget->apply_syntax_highlighting(false/*forceReApply*/);
    #if GTKMM_MAJOR_VERSION >= 4
                // GTK4: widgets don't auto-show after add_child_at_anchor
                pCtAnchoredWidget->show();
    #endif
            }
            if (pCtAnchoredWidget->get_hidden()) {
                spdlog::debug("{} hide", __FUNCTION__);
                pCtAnchoredWidget->hide();
            }
        }
        else {
            spdlog::error("!! {} pChildAnchor", __FUNCTION__);
        }
    }
#if GTKMM_MAJOR_VERSION >= 4
    Glib::signal_idle().connect([pTextView, anchoredWidgetList]() {
        gtk4_refresh_anchored_widgets(*pTextView, anchoredWidgetList, "addAnchoredWidgets-idle", true/*doWrapToggle*/);
        return false;
    });
#endif
}

gint64 CtTreeStore::node_id_get(gint64 original_id/*=-1*/,
                                std::unordered_map<gint64,gint64> remapping_ids/*={}*/)
{
    // check if remapping was set
    if (original_id > 0 and 1 == remapping_ids.count(original_id)) {
        return remapping_ids[original_id];
    }

    // prepare sets of ids not to be used
    std::set<gint64> allocated_for_remapping_ids;
    for (const auto& curr_pair : remapping_ids) {
        allocated_for_remapping_ids.insert(curr_pair.second);
    }
    const CtStorageSyncPending* pCtStorageSyncPending = _pCtMainWin->get_ct_storage()->get_storage_sync_pending();

    // (@txe) this function works differently from python code
    // it's easer to find max than check every id is not used through all tree
    // the nodes of a locked area are not in the tree
    gint64 max_node_id = _pCtMainWin->get_protected_areas().max_node_id();
    // nor a deleted area, or another node that undo and redo can bring back
    for (const gint64 area_id : _pCtMainWin->get_protected_areas().area_ids()) max_node_id = std::max(max_node_id, area_id);
    if (CtCommandBridge* const pBridge = _pCtMainWin->get_command_bridge()) max_node_id = std::max(max_node_id, pBridge->getCommandManager().maxNodeId());
    _rTreeStore->foreach_iter([&max_node_id, this](const Gtk::TreeModel::iterator& iter){
        if (iter->get_value(_columns.colNodeUniqueId) > max_node_id) {
            max_node_id = iter->get_value(_columns.colNodeUniqueId);
        }
        return false; /* continue */
    });
    for (const gint64 curr_id : allocated_for_remapping_ids) {
        if (curr_id > max_node_id) {
            max_node_id = curr_id;
        }
    }
    for (const gint64 curr_id : pCtStorageSyncPending->nodes_to_rm_set) {
        if (curr_id > max_node_id) {
            max_node_id = curr_id;
        }
    }
    // the minimum possible node id is 1. 0 is never a valid node id
    const gint64 new_node_id = max_node_id+1;

    // remapping set up
    if (original_id > 0) {
        remapping_ids[original_id] = new_node_id;
    }

    return new_node_id;
}

void CtTreeStore::add_used_tags(const Glib::ustring& tags)
{
    std::vector<Glib::ustring> tagVec = str::split(tags, " ");
    for (auto& tag : tagVec) {
        tag = str::trim(tag);
        if (not tag.empty()) {
            _usedTags.insert(tag);
        }
    }
}

bool CtTreeStore::is_node_bookmarked(const gint64 node_id)
{
    return vec::exists(_bookmarks, node_id);
}

std::string CtTreeStore::get_node_name_from_node_id(const gint64 node_id)
{
    auto iter = _nodes_names_dict.find(node_id); // node_id from link can be invalid
    if (iter != _nodes_names_dict.end()) return iter->second;
    return "";
}

CtTreeIter CtTreeStore::get_node_from_node_id(const gint64 node_id)
{
    Gtk::TreeModel::iterator find_iter;
    _rTreeStore->foreach_iter([&node_id, &find_iter, this](const Gtk::TreeModel::iterator& iter) {
        if (iter->get_value(_columns.colNodeUniqueId) != node_id) return false; /* continue */
        find_iter = iter;
        return true;
    });
    return to_ct_tree_iter(find_iter);
}

CtTreeIter CtTreeStore::get_node_from_node_name(const Glib::ustring& node_name)
{
    Gtk::TreeModel::iterator find_iter;
    _rTreeStore->foreach_iter([&node_name, &find_iter, this](const Gtk::TreeModel::iterator& iter) {
        if (iter->get_value(_columns.colNodeName) != node_name) return false; /* continue */
        find_iter = iter;
        return true;
    });
    return to_ct_tree_iter(find_iter);
}

bool CtTreeStore::bookmarks_add(gint64 nodeId)
{
    if (vec::exists(_bookmarks, nodeId)) {
        return false;
    }
    _bookmarks.push_back(nodeId);
    return true;
}

bool CtTreeStore::bookmarks_remove(gint64 nodeId)
{
    if (not vec::exists(_bookmarks, nodeId)) {
        return false;
    }
    vec::remove(_bookmarks, nodeId);
    return true;
}

const std::list<gint64>& CtTreeStore::bookmarks_get()
{
    return _bookmarks;
}

void CtTreeStore::bookmarks_set(const std::list<gint64>& bookmarks)
{
    _bookmarks = bookmarks;
}

Gtk::TreeModel::iterator CtTreeStore::get_iter_first()
{
    return _rTreeStore->get_iter("0");
}

CtTreeIter CtTreeStore::get_ct_iter_first()
{
    return to_ct_tree_iter(get_iter_first());
}

Gtk::TreeModel::iterator CtTreeStore::get_tree_iter_last_sibling(const Gtk::TreeNodeChildren& children)
{
    if (children.empty()) {
        return Gtk::TreeModel::iterator{};
    }
    auto const_iter = children.end();
    --const_iter;
    return _rTreeStore->get_iter(_rTreeStore->get_path(const_iter));
}

Gtk::TreePath CtTreeStore::get_path(Gtk::TreeModel::iterator tree_iter)
{
    return _rTreeStore->get_path(tree_iter);
}

CtTreeIter CtTreeStore::get_iter(Gtk::TreePath& path)
{
    return to_ct_tree_iter(_rTreeStore->get_iter(path));
}

CtTreeIter CtTreeStore::to_ct_tree_iter(Gtk::TreeModel::iterator tree_iter) const
{
    return CtTreeIter{tree_iter, &get_columns(), _pCtMainWin};
}

void CtTreeStore::nodes_sequences_fix(Gtk::TreeModel::iterator father_iter,  bool process_children)
{
    auto children = father_iter ? father_iter->children() : _rTreeStore->children();
    gint64 node_sequence = 0;
    for (auto const_iter = children.begin(); const_iter != children.end(); ++const_iter) {
        Gtk::TreeModel::iterator child = _rTreeStore->get_iter(_rTreeStore->get_path(const_iter));
        if (not child) {
            continue;
        }
        ++node_sequence;
        auto ct_child = to_ct_tree_iter(child);
        if (ct_child.get_node_sequence() != node_sequence) {
            ct_child.set_node_sequence(node_sequence);
            ct_child.pending_edit_db_node_hier();
        }
        if (process_children) {
            nodes_sequences_fix(child, process_children);
        }
    }
}

unsigned CtTreeStore::tree_clear_property_exclude_from_search()
{
    unsigned nodes_properties_changed{0u};
    _rTreeStore->foreach(
        [&](const Gtk::TreePath&/*treePath*/, const Gtk::TreeModel::iterator& treeIter)->bool{
            CtTreeIter ctTreeIter = to_ct_tree_iter(treeIter);
            if (ctTreeIter.get_node_is_excluded_from_search() or
                ctTreeIter.get_node_children_are_excluded_from_search())
            {
                ctTreeIter.set_node_is_excluded_from_search(false);
                ctTreeIter.set_node_children_are_excluded_from_search(false);
                update_node_aux_icon(ctTreeIter);
                _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::npro, false/*new_machine_state*/, &ctTreeIter);
                ++nodes_properties_changed;
            }
            return false; /* false for continue */
        }
    );
    return nodes_properties_changed;
}

unsigned CtTreeStore::populate_shared_nodes_map(CtSharedNodesMap& sharedNodesMap) const
{
    unsigned count_shared_nodes{0u};
    _rTreeStore->foreach(
        [&](const Gtk::TreePath&/*treePath*/, const Gtk::TreeModel::iterator& treeIter)->bool{
            CtTreeIter ctTreeIter = to_ct_tree_iter(treeIter);
            const gint64 shared_master_id = ctTreeIter.get_node_shared_master_id();
            if (shared_master_id > 0) {
                ++count_shared_nodes;
                sharedNodesMap[shared_master_id].insert(ctTreeIter.get_node_id());
            }
            return false; /* false for continue */
        }
    );
    return count_shared_nodes;
}

bool CtTreeStore::populate_summary_info(CtSummaryInfo& summaryInfo)
{
    std::string error;
    CtSharedNodesMap sharedNodesMap;
    _rTreeStore->foreach(
        [&](const Gtk::TreePath&/*treePath*/, const Gtk::TreeModel::iterator& treeIter)->bool{
            auto ctTreeIter = to_ct_tree_iter(treeIter);
            const auto nodeSyntax = ctTreeIter.get_node_syntax_highlighting();
            if (nodeSyntax == CtConst::RICH_TEXT_ID) {
                ++summaryInfo.nodes_rich_text_num;
            }
            else if (nodeSyntax == CtConst::PLAIN_TEXT_ID) {
                ++summaryInfo.nodes_plain_text_num;
            }
            else {
                ++summaryInfo.nodes_code_num;
            }
            // ensure the node content is populated
            Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ctTreeIter.get_node_text_buffer();
            if (not pTextBuffer) {
                error = str::format(_("Failed to retrieve the content of the node '%s'"), ctTreeIter.get_node_name().raw());
                return true; /* true for stop */
            }
            const gint64 shared_master_id = ctTreeIter.get_node_shared_master_id();
            if (shared_master_id > 0) {
                // shared non master
                ++summaryInfo.nodes_shared_tot;
                const auto it = sharedNodesMap.find(shared_master_id);
                if (sharedNodesMap.end() == it) {
                    ++summaryInfo.nodes_shared_groups;
                    ++summaryInfo.nodes_shared_tot; // add the new master to the count
                }
                sharedNodesMap[shared_master_id].insert(ctTreeIter.get_node_id());
            }
            else {
                // non shared or shared master (data holder)
                for (CtAnchoredWidget* pAnchoredWidget : ctTreeIter.get_anchored_widgets_fast()) {
                    switch (pAnchoredWidget->get_type()) {
                        case CtAnchWidgType::CodeBox: ++summaryInfo.codeboxes_num; break;
                        case CtAnchWidgType::ImageAnchor: ++summaryInfo.anchors_num; break;
                        case CtAnchWidgType::ImageLatex: ++summaryInfo.latexes_num; break;
                        case CtAnchWidgType::ImageEmbFile: ++summaryInfo.embfile_num; break;
                        case CtAnchWidgType::ImagePng: ++summaryInfo.images_num; break;
                        case CtAnchWidgType::TableHeavy: ++summaryInfo.heavytables_num; break;
                        case CtAnchWidgType::TableLight: ++summaryInfo.lighttables_num; break;
                        default: break;
                    }
                }
            }
            return false; /* false for continue */
        }
    );
    if (error.empty()) {
        return true;
    }
    CtDialogs::error_dialog(error, *_pCtMainWin);
    return false;
}

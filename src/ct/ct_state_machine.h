/*
 * ct_state_machine.h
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

#pragma once

#include "ct_treestore.h"
#include "ct_image.h"
#include "ct_codebox.h"
#include "ct_table.h"
#include <vector>
#include <map>
#include <list>
#include <utility>
#include <glibmm/regex.h>
#include <memory>

class CtMainWin;

struct CtUndoTextSpan
{
    Glib::ustring text;
    std::vector<std::pair<std::string, std::string>> attributes; // sorted by key, non-empty values only
    int charLength{0};

    CtUndoTextSpan() = default;
    CtUndoTextSpan(const Glib::ustring& t, std::vector<std::pair<std::string, std::string>> attrs = {})
     : text{t}
     , attributes{std::move(attrs)}
     , charLength{static_cast<int>(text.length())}
    {}

    bool same_attributes(const CtUndoTextSpan& other) const { return attributes == other.attributes; }
    bool operator==(const CtUndoTextSpan& other) const {
        return charLength == other.charLength and text == other.text and attributes == other.attributes;
    }
    bool operator!=(const CtUndoTextSpan& other) const { return not (*this == other); }
};

class CtAnchoredWidgetState
{
public:
    CtAnchoredWidgetState(int charOffset, const std::string& justification)
     : charOffset(charOffset)
     , justification(justification)
    {}
    virtual ~CtAnchoredWidgetState() {}

    virtual bool equal(std::shared_ptr<CtAnchoredWidgetState> state) = 0;
    // Compares justification and payload, ignoring charOffset (used for suffix matching and payload sharing).
    virtual bool same_payload(const CtAnchoredWidgetState& other) const = 0;
    // Attempts to update an existing live widget in place without destroying/recreating it.
    virtual bool try_apply_in_place(CtAnchoredWidget* /*pWidget*/) const { return false; }
    virtual CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) = 0;

public:
    int charOffset;
    std::string justification;
};

struct CtUndoBufferElement
{
    std::shared_ptr<const CtUndoTextSpan> textSpan;
    std::shared_ptr<CtAnchoredWidgetState> widgetState; // non-null for widget slot (occupies 1 char)

    bool is_widget() const { return static_cast<bool>(widgetState); }
    int char_length() const { return widgetState ? 1 : (textSpan ? textSpan->charLength : 0); }

    static CtUndoBufferElement make_text(std::shared_ptr<const CtUndoTextSpan> span) {
        CtUndoBufferElement e;
        e.textSpan = std::move(span);
        return e;
    }
    static CtUndoBufferElement make_widget(std::shared_ptr<CtAnchoredWidgetState> ws) {
        CtUndoBufferElement e;
        e.widgetState = std::move(ws);
        return e;
    }
};

struct CtUndoBufferDiff
{
    int oldStart{0};
    int oldEnd{0};
    int newStart{0};
    int newEnd{0};
    int oldTotalLen{0};
    int newTotalLen{0};

    bool is_empty() const { return oldStart == oldEnd and newStart == newEnd; }
};

// Computes the minimal character range that differs between oldElements and newElements.
// Unchanged text spans and widgets in the common prefix/suffix are left untouched.
CtUndoBufferDiff ct_compute_undo_diff(const std::vector<CtUndoBufferElement>& oldElements,
                                      const std::vector<CtUndoBufferElement>& newElements);

class CtAnchoredWidgetState_ImagePng : public CtAnchoredWidgetState
{
public:
    CtAnchoredWidgetState_ImagePng(CtImagePng* image);
    CtAnchoredWidgetState_ImagePng(int charOffset,
                                   const std::string& justification,
                                   const Glib::ustring& link,
                                   Glib::RefPtr<Gdk::Pixbuf> sharedPixbuf);

    bool equal(std::shared_ptr<CtAnchoredWidgetState> state) override;
    bool same_payload(const CtAnchoredWidgetState& other) const override;
    bool try_apply_in_place(CtAnchoredWidget* pWidget) const override;
    CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) override;

public:
    Glib::ustring link;
    Glib::RefPtr<Gdk::Pixbuf> pixbuf;
};

class CtAnchoredWidgetState_Anchor : public CtAnchoredWidgetState
{
public:
    CtAnchoredWidgetState_Anchor(CtImageAnchor* anchor);

    bool equal(std::shared_ptr<CtAnchoredWidgetState> state) override;
    bool same_payload(const CtAnchoredWidgetState& other) const override;
    CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) override;

public:
    Glib::ustring name;
    CtAnchorExpCollState expCollState;
};

class CtAnchoredWidgetState_Latex : public CtAnchoredWidgetState
{
public:
    CtAnchoredWidgetState_Latex(CtImageLatex* latex);

    bool equal(std::shared_ptr<CtAnchoredWidgetState> state) override;
    bool same_payload(const CtAnchoredWidgetState& other) const override;
    CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) override;

public:
    Glib::ustring text;
    const size_t  uniqueId;
};

class CtAnchoredWidgetState_EmbFile : public CtAnchoredWidgetState
{
public:
    CtAnchoredWidgetState_EmbFile(CtImageEmbFile* embFile);

    bool equal(std::shared_ptr<CtAnchoredWidgetState> state) override;
    bool same_payload(const CtAnchoredWidgetState& other) const override;
    CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) override;

public:
    fs::path                               fileName;
    std::shared_ptr<const std::string>     rawBlob;      // immutable shared blob data
    time_t                                 timeSeconds;
    const size_t                           uniqueId;
    fs::path                               pathLastMultiFile;
};

class CtAnchoredWidgetState_Codebox : public CtAnchoredWidgetState
{
public:
    CtAnchoredWidgetState_Codebox(CtCodebox* codebox);

    bool equal(std::shared_ptr<CtAnchoredWidgetState> state) override;
    bool same_payload(const CtAnchoredWidgetState& other) const override;
    bool try_apply_in_place(CtAnchoredWidget* pWidget) const override;
    CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) override;

public:
    std::shared_ptr<const Glib::ustring> content;
    Glib::ustring syntax;
    int width, height;
    bool widthInPixels, brackets, showNum;
};

class CtAnchoredWidgetState_TableCommon : public CtAnchoredWidgetState
{
public:
    CtAnchoredWidgetState_TableCommon(const CtTableCommon* table);

    bool equal(std::shared_ptr<CtAnchoredWidgetState> state) override;
    bool same_payload(const CtAnchoredWidgetState& other) const override;

    CtAnchoredWidget* to_widget(CtMainWin* /*pCtMainWin*/) override { return nullptr; }
    CtTableLight* to_widget_light(CtMainWin* pCtMainWin) const;
    CtTableHeavy* to_widget_heavy(CtMainWin* pCtMainWin) const;

    int colWidthDefault;
    CtTableColWidths colWidths;
    std::shared_ptr<const std::vector<std::vector<Glib::ustring>>> rows;
    size_t currRow;
    size_t currCol;
};
class CtAnchoredWidgetState_TableLight : public CtAnchoredWidgetState_TableCommon
{
public:
    CtAnchoredWidgetState_TableLight(const CtTableLight* table)
     : CtAnchoredWidgetState_TableCommon{table}
    {}
    bool same_payload(const CtAnchoredWidgetState& other) const override;
    bool try_apply_in_place(CtAnchoredWidget* pWidget) const override;
    CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) override {
        return to_widget_light(pCtMainWin);
    }
};
class CtAnchoredWidgetState_TableHeavy : public CtAnchoredWidgetState_TableCommon
{
public:
    CtAnchoredWidgetState_TableHeavy(const CtTableHeavy* table)
     : CtAnchoredWidgetState_TableCommon{table}
    {}
    bool same_payload(const CtAnchoredWidgetState& other) const override;
    bool try_apply_in_place(CtAnchoredWidget* pWidget) const override;
    CtAnchoredWidget* to_widget(CtMainWin* pCtMainWin) override {
        return to_widget_heavy(pCtMainWin);
    }
};

struct CtNodeState
{
    std::shared_ptr<const std::vector<CtUndoBufferElement>> elements;
    std::list<std::shared_ptr<CtAnchoredWidgetState>>       widgetStates;
    int total_char_count{0};
    int cursor_pos{0};
    int v_adj_val{0};

    bool has_same_content(const CtNodeState& other) const;
};

struct CtNodeStates
{
    std::vector<std::shared_ptr<CtNodeState>> states;
    std::shared_ptr<CtNodeState> saved_state;
    int index{0};
    int indicator{0};

    std::shared_ptr<CtNodeState> get_state() { return states[index]; }
};

class CtStateMachine
{
public:
    CtStateMachine(CtMainWin* pCtMainWin);

    void reset();
    gint64 requested_visited_previous();
    gint64 requested_visited_next();
    void node_selected_changed(const gint64 node_id_data_holder);
    void text_variation(const gint64 node_id_data_holder, const Glib::ustring& varied_text);
    std::shared_ptr<CtNodeState> requested_state_previous(const gint64 node_id_data_holder);
    std::shared_ptr<CtNodeState> requested_state_current(const gint64 node_id_data_holder);
    std::shared_ptr<CtNodeState> requested_state_subsequent(const gint64 node_id_data_holder);
    void delete_states(const gint64 node_id_data_holder);
    bool curr_index_is_last_index(const gint64 node_id_data_holder);
    void not_undoable_timeslot_set(bool not_undoable_val);
    bool not_undoable_timeslot_get();
    void update_state();
    void update_state(CtTreeIter tree_iter);
    void update_curr_state_cursor_pos(const gint64 node_id_data_holder);
    void update_curr_state_v_adj_val(const gint64 node_id_data_holder);
    void mark_all_saved(CtTreeIter curr_tree_iter);
    bool is_at_saved_state(const gint64 node_id_data_holder) const;
    bool all_tracked_nodes_clean() const;

    void set_go_bk_fw_active(bool val) { _go_bk_fw_active = val; }

    const std::vector<gint64>& get_visited_nodes_list() { return _visited_nodes_list; }
    void set_visited_nodes_list(const std::vector<gint64>& list) {
        _visited_nodes_list = list;
        _visited_nodes_idx = _visited_nodes_list.size() - 1;
    }

    // Builds the structured element list from a live buffer and its anchored widgets,
    // optionally reusing unchanged text spans and widget states/payloads from prevState.
    std::shared_ptr<CtNodeState> capture_node_state(CtTreeIter node,
                                                    const CtNodeState* pPrevState = nullptr) const;
    static std::vector<CtUndoBufferElement> extract_buffer_elements(
        const CtConfig* pCtConfig,
        const Glib::RefPtr<Gtk::TextBuffer>& pTextBuffer,
        const std::list<CtAnchoredWidget*>& sortedWidgets,
        const std::list<std::shared_ptr<CtAnchoredWidgetState>>& widgetStates);

private:
    CtMainWin*                  _pCtMainWin;
    Glib::RefPtr<Glib::Regex>   _word_regex;
    bool                        _go_bk_fw_active;
    bool                        _not_undoable_timeslot;

    std::vector<gint64>         _visited_nodes_list;
    int                         _visited_nodes_idx;

    std::map<gint64, CtNodeStates> _node_states;
};

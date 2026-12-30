/*
 * ct_table.h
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

#pragma once

#include "ct_codebox.h"
#include "ct_widgets.h"
#include "ct_node_content.h"
#include <optional>
#include <map>
#include <memory>
#include <set>
#include <functional>

struct CtTableStyle {
    int borderWidth{1};
    std::string borderColor{"#000000"};
    std::string tableBgColor;
    // sparse map: (row,col) -> hex color string. Missing key = use tableBgColor/default.
    std::map<std::pair<size_t,size_t>, std::string> cellBgColors;
    // sparse maps: per-cell border overrides. Missing key = use table-level borderWidth/borderColor.
    std::map<std::pair<size_t,size_t>, int> cellBorderWidths;
    std::map<std::pair<size_t,size_t>, std::string> cellBorderColors;
    // Per-cell sequence numbers for border override ordering.
    // Higher sequence = more recent operation; used to resolve shared-edge priority.
    std::map<std::pair<size_t,size_t>, size_t> cellBorderSeq;
    size_t borderSeqCounter{0};

    // Row minimum height (unzoomed). 0 means no minimum.
    int rowMinHeightDefault{0};
    std::map<size_t, int> rowMinHeights;

    // Horizontal / vertical text alignment (empty = "left" / "top").
    std::string tableHAlignDefault;
    std::string tableVAlignDefault;
    std::map<std::pair<size_t,size_t>, std::string> cellHAlign;
    std::map<std::pair<size_t,size_t>, std::string> cellVAlign;

    // Word-wrap per cell. tableWrapDefaultSet == false means "use global lineWrapping".
    bool tableWrapDefault{false};
    bool tableWrapDefaultSet{false};
    std::map<std::pair<size_t,size_t>, bool> cellWrap;

    // Transient pending column-width change from the properties dialog (not serialized).
    int  pendingColWidthVal{-1};
    bool pendingColWidthTable{false};
    size_t pendingColWidthIdx{0};

    void remapAfterRowDelete(size_t row);
    void remapAfterRowInsert(size_t afterRow);
    void remapAfterColDelete(size_t col);
    void remapAfterColInsert(size_t afterCol);

    // Copy per-cell style from srcRow into dstRow (for all columns < numCols).
    // Used after row insert so a new row inherits the format of the source row.
    void cloneRowStyle(size_t srcRow, size_t dstRow, size_t numCols);
    // Copy per-cell style from srcCol into dstCol (for all rows < numRows).
    void cloneColStyle(size_t srcCol, size_t dstCol, size_t numRows);
};

class CtAnchoredWidgetState_TableCommon;
class CtTableCommon : public CtAnchoredWidget
{
public:
    CtTableCommon(CtMainWin* pCtMainWin,
                  const int colWidthDefault,
                  const int charOffset,
                  const std::string& justification,
                  const CtTableColWidths& colWidths,
                  const size_t currRow,
                  const size_t currCol);

    std::shared_ptr<CtAnchoredWidgetState_TableCommon> get_state_common() const;

    void apply_width_height(const int /*parentTextWidth*/) override {}

    const CtTableColWidths& get_col_widths_raw() const { return _colWidths; }
    int get_col_width_default() const { return _colWidthDefault; }
    bool get_is_light() const;
    int get_col_width(const std::optional<size_t> optColIdx = std::nullopt) const {
        const size_t colIdx = optColIdx.value_or(_currentColumn);
        return _colWidths.at(colIdx) != 0 ? _colWidths.at(colIdx) : _colWidthDefault;
    }
    int get_row_min_height(const size_t rowIdx) const {
        const auto it = _tableStyle.rowMinHeights.find(rowIdx);
        return (it != _tableStyle.rowMinHeights.end()) ? it->second : _tableStyle.rowMinHeightDefault;
    }
    CtTableColWidths get_col_widths() const {
        CtTableColWidths colWidths;
        for (size_t colIdx = 0; colIdx < _colWidths.size(); ++colIdx) {
            colWidths.push_back(get_col_width(colIdx));
        }
        return colWidths;
    }
    void to_xml(xmlpp::Element* p_node_parent, const int offset_adjustment, CtStorageCache* cache, const std::string& multifile_dir) override;
    bool to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache* cache) override;
    CtWidgetDesc to_widget_desc(int charOffset) override;

    // Build a table from csv; The input csv should be compatable with the excel csv format
    static void populate_table_matrix_from_csv(const std::string& filepath,
                                               CtMainWin* main_win,
                                               const bool is_light,
                                               CtTableMatrix& tbl_matrix);

    // Serialise to csv format; The output CSV excel csv with double quotes around cells and newlines for each record
    virtual std::string to_csv() const = 0;

    virtual Glib::ustring get_line_content(const size_t rowIdx, const size_t colIdx, const int match_end_offset) const = 0;

    virtual void write_strings_matrix(std::vector<std::vector<Glib::ustring>>& rows) const = 0;
    virtual size_t get_num_rows() const = 0;
    virtual size_t get_num_columns() const = 0;

    size_t current_row() const { return _currentRow < get_num_rows() ? _currentRow : 0; }
    size_t current_column() const { return _currentColumn < get_num_columns() ? _currentColumn : 0; }
    bool row_sort_asc() { return _row_sort(true/*sortAsc*/); }
    bool row_sort_desc() { return _row_sort(false/*sortAsc*/); }
    void row_move_down(const size_t rowIdx);
    void set_current_row_column(const size_t rowIdx, const size_t colIdx);
    std::pair<size_t, size_t> get_row_idx_col_idx(const size_t cell_idx) const;

    virtual void column_add(const size_t afterColIdx, const std::vector<Glib::ustring>* pNewColumn = nullptr) = 0;
    virtual void column_delete(const size_t colIdx) = 0;
    virtual void column_move_left(const size_t colIdx, const bool from_move_right) = 0;
    virtual void column_move_right(const size_t colIdx) = 0;
    virtual void row_add(const size_t afterRowIdx, const std::vector<Glib::ustring>* pNewRow = nullptr) = 0;
    virtual void row_delete(const size_t rowIdx) = 0;
    virtual void row_move_up(const size_t rowIdx, const bool from_move_down) = 0;

    virtual void apply_zoom(const double scaleFactor) = 0;

    virtual void set_col_width_default(const int colWidthDefault, bool clearOverrides = false) = 0;
    virtual void set_col_width(const int colWidth, std::optional<size_t> optColIdx = std::nullopt) = 0;

    virtual void grab_focus() const = 0;
    virtual void exit_cell_edit() const = 0;
    virtual void set_selection_at_offset_n_delta(const int offset, const int delta) const = 0;
    // Middle of the line of the cell with the character at the offset, or with the last one if
    // the offset is negative, from the top of the table. None when not laid out yet
    virtual std::optional<int> get_cell_text_y(const size_t rowIdx, const size_t colIdx, const int offset);

    virtual int get_curr_cell_curr_line_num() const = 0;
    virtual int get_curr_cell_max_line_num() const = 0;
    virtual int get_curr_cell_curr_offset() const = 0;
    virtual int get_curr_cell_max_offset() const = 0;

    const CtTableStyle& getTableStyle() const { return _tableStyle; }
    void setTableStyle(const CtTableStyle& style);

    // Returns the CtTextCell* at (row, col). Light tables return nullptr.
    virtual CtTextCell* getCellAt(size_t /*row*/, size_t /*col*/) { return nullptr; }

    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    bool on_table_button_press_event(GdkEventButton* event);
    void on_cell_populate_popup(Gtk::Menu* menu);
    bool on_cell_key_press_event(GdkEventKey* event);
    bool on_rich_cell_key_release_event(GdkEventKey* event);
    #endif

protected:
    virtual void _populate_xml_rows_cells(xmlpp::Element* p_table_node) const = 0;
    virtual bool _row_sort(const bool sortAsc) = 0;
    virtual bool _on_cell_key_press_alt_or_ctrl_enter() { return false; /* propagate signal */ }
    virtual void _applyTableStyle() {}

    void _serializeStyleAttrs(xmlpp::Element* p_table_node) const;

    int              _colWidthDefault;
    CtTableColWidths _colWidths;
    double           _zoomFactor{1.0};
    size_t           _currentRow{0u};
    size_t           _currentColumn{0u};
    CtTableStyle     _tableStyle;
    bool             _popupMenuActive{false};
};

struct CtTableLightColumns : public Gtk::TreeModelColumnRecord
{
    CtTableLightColumns(const size_t numColumns) {
        columnsText.resize(numColumns);
        for (size_t i = 0u; i < numColumns; ++i) {
            add(columnsText.at(i));
        }
        add(columnWeight);
    }
    std::vector<Gtk::TreeModelColumn<Glib::ustring>> columnsText;
    Gtk::TreeModelColumn<int>                        columnWeight;
};

class CtTableLight : public CtTableCommon
{
public:
    CtTableLight(CtMainWin* pCtMainWin,
                 CtTableMatrix& tableMatrix,
                 const int colWidthDefault,
                 const int charOffset,
                 const std::string& justification,
                 const CtTableColWidths& colWidths,
                 const size_t currRow = 0,
                 const size_t currCol = 0);

    const CtTableLightColumns& get_columns() const { return *_pColumns; }

    Glib::ustring get_cell_text(const size_t rowIdx, const size_t colIdx) const;
    Glib::ustring get_curr_cell_text() const;
    bool has_focus_or_active_edit() const;
    void set_cell_text(const size_t rowIdx, const size_t colIdx, const Glib::ustring& cell_text);

    void apply_syntax_highlighting(const bool /*forceReApply*/) override {}
    std::string to_csv() const override;
    Glib::ustring get_line_content(const size_t rowIdx, const size_t colIdx, const int match_end_offset) const override;
    void set_modified_false() override {}
    CtAnchWidgType get_type() const override { return CtAnchWidgType::TableLight; }
    std::shared_ptr<CtAnchoredWidgetState> get_state() override;

    void write_strings_matrix(std::vector<std::vector<Glib::ustring>>& rows) const override;
    size_t get_num_rows() const override { return _pListStore->children().size(); }
    size_t get_num_columns() const override { return _pColumns->columnsText.size(); }

    void column_add(const size_t afterColIdx, const std::vector<Glib::ustring>* pNewColumn = nullptr) override;
    void column_delete(const size_t colIdx) override;
    void column_move_left(const size_t colIdx, const bool from_move_right) override;
    void column_move_right(const size_t colIdx) override;
    void row_add(const size_t afterRowIdx, const std::vector<Glib::ustring>* pNewRow = nullptr) override;
    void row_delete(const size_t rowIdx) override;
    void row_move_up(const size_t rowIdx, const bool from_move_down) override;

    void apply_zoom(const double scaleFactor) override;

    void set_col_width_default(const int colWidthDefault, bool clearOverrides = false) override;
    void set_col_width(const int colWidth, std::optional<size_t> optColIdx = std::nullopt) override;

    void grab_focus() const override;
    void exit_cell_edit() const override;
    void set_selection_at_offset_n_delta(const int offset, const int delta) const override;
    std::optional<int> get_cell_text_y(const size_t rowIdx, const size_t colIdx, const int offset) override;

    int get_curr_cell_curr_line_num() const override;
    int get_curr_cell_max_line_num() const override;
    int get_curr_cell_curr_offset() const override;
    int get_curr_cell_max_offset() const override;

protected:
    void _reset(CtTableMatrix& tableMatrix);
    static void _free_matrix(CtTableMatrix& tableMatrix);

    void _populate_xml_rows_cells(xmlpp::Element* p_table_node) const override;
    bool _row_sort(const bool sortAsc) override;
    bool _on_cell_key_press_alt_or_ctrl_enter() override;

    #if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    void _on_treeview_event_after(GdkEvent* event);
    bool _on_entry_focus_out_event(GdkEventFocus* gdk_event, Gtk::Entry* pEntry, const Glib::ustring& path, const size_t column);
    #endif
    void _on_cell_renderer_text_edited(const Glib::ustring& path, const Glib::ustring& new_text, const size_t column);
    void _on_cell_renderer_editing_started(Gtk::CellEditable* editable, const Glib::ustring& path, const size_t column);

    std::unique_ptr<CtTableLightColumns> _pColumns;
    Gtk::TreeView* _pManagedTreeView{nullptr};
    Glib::RefPtr<Gtk::ListStore> _pListStore;
    Gtk::Entry* _pEditingCellEntry{nullptr};
};

class CtTableHeavy : public CtTableCommon
{
public:
    CtTableHeavy(CtMainWin* pCtMainWin,
            CtTableMatrix& tableMatrix,
            const int colWidthDefault,
            const int charOffset,
            const std::string& justification,
            const CtTableColWidths& colWidths,
            const size_t currRow = 0,
            const size_t currCol = 0);
    ~CtTableHeavy() override;

    void apply_syntax_highlighting(const bool forceReApply) override;
    std::string to_csv() const override;
    Glib::ustring get_line_content(const size_t rowIdx, const size_t colIdx, const int match_end_offset) const override;
    void set_modified_false() override;
    CtAnchWidgType get_type() const override { return CtAnchWidgType::TableHeavy; }
    std::shared_ptr<CtAnchoredWidgetState> get_state() override;

    CtTextView& curr_cell_text_view() const;
    Glib::RefPtr<Gtk::TextBuffer> get_buffer(const size_t rowIdx, const size_t colIdx) const;
    CtTextCell* getCellAt(size_t row, size_t col) override {
        return static_cast<CtTextCell*>(_tableMatrix.at(row).at(col));
    }

    void write_strings_matrix(std::vector<std::vector<Glib::ustring>>& rows) const override;
    size_t get_num_rows() const override { return _tableMatrix.size(); }
    size_t get_num_columns() const override { return _tableMatrix.front().size(); }

    void column_add(const size_t afterColIdx, const std::vector<Glib::ustring>* pNewColumn = nullptr) override;
    void column_delete(const size_t colIdx) override;
    void column_move_left(const size_t colIdx, const bool from_move_right) override;
    void column_move_right(const size_t colIdx) override;
    void row_add(const size_t afterRowIdx, const std::vector<Glib::ustring>* pNewRow = nullptr) override;
    void row_delete(const size_t rowIdx) override;
    void row_move_up(const size_t rowIdx, const bool from_move_down) override;

    void apply_zoom(const double scaleFactor) override;

    void set_col_width_default(const int colWidthDefault, bool clearOverrides = false) override;
    void set_col_width(const int colWidth, std::optional<size_t> optColIdx = std::nullopt) override;

    void grab_focus() const override;
    void exit_cell_edit() const override {}
    void set_selection_at_offset_n_delta(const int offset, const int delta) const override;

    int get_curr_cell_curr_line_num() const override;
    int get_curr_cell_max_line_num() const override;
    int get_curr_cell_curr_offset() const override;
    int get_curr_cell_max_offset() const override;

protected:
    void _apply_styles_to_cells(const bool forceReApply);
    void _new_text_cell_attach(const size_t rowIdx, const size_t colIdx, CtTextCell* pTextCell);
    void _apply_remove_header_style(const bool isApply, CtTextView& textView);

    bool _row_sort(const bool sortAsc) override;
    void _populate_xml_rows_cells(xmlpp::Element* p_table_node) const override;

    void _on_grid_set_focus_child(Gtk::Widget* pWidget);

protected:
    CtTableMatrix    _tableMatrix;
    Gtk::Grid        _grid;
};

// Rich text cell for CtTableRich.
// Behaves like CtTextCell but uses RICH_TEXT_ID so formatting tags (bold, italic,
// colours, …) are active in the cell buffer.
class CtRichCell : public CtTextCell {
public:
    CtRichCell(CtMainWin* pCtMainWin, const CtCellContent& content);
    ~CtRichCell() override;

    // Rebuild buffer from structured content (called by observer on undo/redo).
    void populateFromContent(const CtCellContent& content);

    // Snapshot current buffer state as structured content (text spans + embedded widgets).
    CtCellContent extractContent() const;

    // Register a widget (already inserted into the cell buffer) for display in this cell.
    void addEmbeddedWidget(CtAnchoredWidget* pWidget);

    // Remove a widget from the embedded list without deleting it (caller is responsible for deletion).
    void removeEmbeddedWidget(CtAnchoredWidget* pWidget);

    const std::list<CtAnchoredWidget*>& getEmbeddedWidgets() const { return _embeddedWidgets; }

    // Hook invoked after the cell's structural content changes (e.g. an
    // embedded widget is added). Used by CtTableRich to re-evaluate v-align
    // margins once the new widget's size is reflected in the layout, before
    // GTK measures the textview for size negotiation.
    void setOnContentChanged(std::function<void()> cb) { _onContentChanged = std::move(cb); }

private:
    // Create a GTK widget from a stored descriptor (images only; codeboxes/tables deferred).
    CtAnchoredWidget* _createWidgetFromDesc(const CtWidgetDesc& desc, int charOffset) const;

    CtMainWin* _pCtMainWin;
    std::list<CtAnchoredWidget*> _embeddedWidgets;
    std::unique_ptr<CtPairCodeboxMainWin> _uClipboardPair;
    std::function<void()> _onContentChanged;
};

// Rich-text table: same grid layout as CtTableHeavy but cells carry formatting.
class CtTableRich : public CtTableCommon {
public:
    CtTableRich(CtMainWin* pCtMainWin,
                const std::vector<std::vector<CtCellContent>>& richData,
                const int colWidthDefault,
                const int charOffset,
                const std::string& justification,
                const CtTableColWidths& colWidths,
                const size_t currRow = 0,
                const size_t currCol = 0);
    ~CtTableRich() override;

    void apply_syntax_highlighting(const bool forceReApply) override;
    void to_xml(xmlpp::Element* p_node_parent, const int offset_adjustment,
                CtStorageCache* cache, const std::string& multifile_dir) override;
    CtWidgetDesc to_widget_desc(int charOffset) override;
    std::string to_csv() const override;
    Glib::ustring get_line_content(const size_t rowIdx, const size_t colIdx,
                                   const int match_end_offset) const override;
    void set_modified_false() override;
    CtAnchWidgType get_type() const override { return CtAnchWidgType::TableRich; }
    std::shared_ptr<CtAnchoredWidgetState> get_state() override { return nullptr; }

    CtTextView& curr_cell_text_view() const;
    Glib::RefPtr<Gtk::TextBuffer> get_buffer(const size_t rowIdx, const size_t colIdx) const;
    // The cells of a CSV file, with as many columns as its first row has
    static std::vector<std::vector<CtCellContent>> cells_from_csv(const std::string& filepath);

    CtRichCell* getRichCell(size_t row, size_t col) const;
    CtTextCell* getCellAt(size_t row, size_t col) override {
        return static_cast<CtTextCell*>(_tableMatrix.at(row).at(col));
    }

    void write_strings_matrix(std::vector<std::vector<Glib::ustring>>& rows) const override;
    size_t get_num_rows() const override { return _tableMatrix.size(); }
    size_t get_num_columns() const override { return _tableMatrix.front().size(); }

    void column_add(const size_t afterColIdx, const std::vector<Glib::ustring>* pNewColumn = nullptr) override;
    void column_delete(const size_t colIdx) override;
    void column_move_left(const size_t colIdx, const bool from_move_right) override;
    void column_move_right(const size_t colIdx) override;
    void row_add(const size_t afterRowIdx, const std::vector<Glib::ustring>* pNewRow = nullptr) override;
    void row_delete(const size_t rowIdx) override;
    void row_move_up(const size_t rowIdx, const bool from_move_down) override;

    void apply_zoom(const double scaleFactor) override;
    void refreshCellBorders() { _applyCellBordersScaled(); }

    void set_col_width_default(const int colWidthDefault, bool clearOverrides = false) override;
    void set_col_width(const int colWidth, std::optional<size_t> optColIdx = std::nullopt) override;
    void set_row_min_height(int h, std::optional<size_t> optRowIdx = std::nullopt);

    void grab_focus() const override;
    void exit_cell_edit() const override {}
    void set_selection_at_offset_n_delta(const int offset, const int delta) const override;

    int get_curr_cell_curr_line_num() const override;
    int get_curr_cell_max_line_num() const override;
    int get_curr_cell_curr_offset() const override;
    int get_curr_cell_max_offset() const override;

    // Apply a zoom-dependent Pango/cairo hint style to the cell textview.
    // At small effective font sizes Pango's pixel-snapping causes glyph widths
    // to drift away from a strictly proportional 1:zoom relationship, which
    // makes a wrap-enabled cell re-flow on zoom-out (a square table becomes
    // taller). Disabling hinting at small sizes keeps glyph widths metric-exact
    // so the wrap point tracks scale rigidly. At readable sizes hinting stays
    // on for crisp rendering.
    static void _apply_hint_style_for_zoom(Gtk::TextView& tv);

protected:
    void _new_rich_cell_attach(const size_t rowIdx, const size_t colIdx, CtRichCell* pCell);
    void _apply_remove_header_style(const bool isApply, CtTextView& textView);
    void _apply_wrap_for_cell(size_t r, size_t c, Gtk::TextView& tv);
    void _force_wrap_reflow(Gtk::TextView& tv, int targetW);
    void _applyTableStyle() override;
    // Resolve and apply the per-cell border widths and colors, scaled by
    // _zoomFactor. Extracted from _applyTableStyle so apply_zoom can re-run
    // it without rebuilding the whole table style (which would also reset
    // v-align connections, wrap mode, size requests).
    void _applyCellBordersScaled();

    bool _row_sort(const bool sortAsc) override;
    void _populate_xml_rows_cells(xmlpp::Element* p_table_node) const override;

    void _on_grid_set_focus_child(Gtk::Widget* pWidget);

    CtTableMatrix _tableMatrix;
    Gtk::Grid     _grid;
    Glib::RefPtr<Gtk::CssProvider> _rCssProviderTableStyle;
    std::vector<sigc::connection> _vAlignConnections;
    // Alive sentinels: one shared_ptr per middle/bottom cell created each _applyTableStyle.
    // Cleared first in destruction order; weak_ptrs in closures check expiry before
    // using pRichCell, preventing use-after-free when idle/signal callbacks outlive the table.
    std::vector<std::shared_ptr<bool>> _vAlignGuards;
};

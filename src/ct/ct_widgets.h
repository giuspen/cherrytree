/*
 * ct_widgets.h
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

#include <map>
#include "ct_filesystem.h"
#include "ct_node_content.h"

#include <gtkmm.h>
#include <libxml++/libxml++.h>
#include <sqlite3.h>

#include <unordered_map>
#include <memory>
#include <optional>

class CtMDParser;
class CtClipboard;
class CtTmp
{
public:
    CtTmp() {}
    virtual ~CtTmp();
    fs::path getHiddenDirPath(const fs::path& visiblePath);
    fs::path getHiddenFilePath(const fs::path& visiblePath);

protected:
    std::unordered_map<std::string, gchar*> _mapHiddenDirs;
    std::unordered_map<std::string, gchar*> _mapHiddenFiles;
};

class CtMainWin;
class CtAnchoredWidgetState;
class CtStorageCache;

#if GTKMM_MAJOR_VERSION >= 4
class CtAnchoredWidget : public Gtk::Frame
#else
class CtAnchoredWidget : public Gtk::EventBox
#endif
{
public:
    CtAnchoredWidget(CtMainWin* pCtMainWin, const int charOffset, const std::string& justification);
    ~CtAnchoredWidget() override;

    void insertInTextBuffer(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer);
    Glib::RefPtr<Gtk::TextChildAnchor> getTextChildAnchor() { return _rTextChildAnchor; }

    virtual void apply_width_height(const int parentTextWidth) = 0;
    virtual void apply_syntax_highlighting(const bool forceReApply) = 0;
    virtual void to_xml(xmlpp::Element* p_node_parent, const int offset_adjustment, CtStorageCache* cache, const std::string& multifile_dir) = 0;
    virtual bool to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache* cache) = 0;
    virtual void set_modified_false() = 0;
    virtual CtAnchWidgType get_type() const = 0;
    virtual std::shared_ptr<CtAnchoredWidgetState> get_state() = 0;
    virtual CtWidgetDesc to_widget_desc(int charOffset) = 0;

    void updateOffset(int charOffset) { _charOffset = charOffset; }
    void updateJustification(const std::string& justification) { _justification = justification; }
    void updateJustification(const Gtk::TextIter& textIter);

    int getOffset() const { return _charOffset; }
    const std::string& getJustification() const { return _justification; }

    bool get_hidden() const { return _hidden; }
    void set_hidden(const bool hidden);

    gint64 getTsCreation() const { return _tsCreation; }
    gint64 getTsLastSave() const { return _tsLastSave; }
    void setTsCreation(gint64 ts) { _tsCreation = ts; }
    void setTsLastSave(gint64 ts) { _tsLastSave = ts; }

    bool operator<(const CtAnchoredWidget &other) { return getOffset() < other.getOffset(); }
    bool operator>(const CtAnchoredWidget &other) { return getOffset() > other.getOffset(); }

    void setFlashHighlight(bool on, const Glib::ustring& color = "");

protected:
    void _on_frame_size_allocate(Gtk::Allocation& allocation);

protected:
    CtMainWin* _pCtMainWin;
    CtConfig* _pCtConfig;
    int _charOffset;
    std::string _justification;
    gint64 _tsCreation{0};
    gint64 _tsLastSave{0};
    Gtk::Frame _frame;
    Gtk::Label _labelWidget;
    Glib::RefPtr<Gtk::TextChildAnchor> _rTextChildAnchor;
    Glib::RefPtr<Gtk::TextBuffer> _rParentBuffer; // buffer that owns _rTextChildAnchor
    Gtk::Allocation _lastAllocation;
    bool _hidden{false};
    sigc::connection _idleWrapModeConnection;
    Glib::RefPtr<Gtk::CssProvider> _flashCssProvider;
};

class CtAnchWidgLink : public CtAnchoredWidget
{
public:
    CtAnchWidgLink(CtMainWin* pCtMainWin,
                   const int charOffset,
                   CtLinkEntry& ctLinkEntry,
                   const std::string& justification)
     : CtAnchoredWidget{pCtMainWin, charOffset, justification}
     , _ctLinkEntry{ctLinkEntry}
    {}

    void apply_width_height(const int/*parentTextWidth*/) override {
        spdlog::warn("!! {} UNEXP", __FUNCTION__);
    }
    void apply_syntax_highlighting(const bool/*forceReApply*/) override {
        spdlog::warn("!! {} UNEXP", __FUNCTION__);
    }
    void to_xml(xmlpp::Element*/*p_node_parent*/, const int/*offset_adjustment*/, CtStorageCache*/*cache*/, const std::string&/*multifile_dir*/) override {
        spdlog::warn("!! {} UNEXP", __FUNCTION__);
    }
    bool to_sqlite(sqlite3*/*pDb*/, const gint64/*node_id*/, const int/*offset_adjustment*/, CtStorageCache*/*cache*/) override {
        spdlog::warn("!! {} UNEXP", __FUNCTION__);
        return false;
    }
    void set_modified_false() override {
        spdlog::warn("!! {} UNEXP", __FUNCTION__);
    }
    CtAnchWidgType get_type() const override { return CtAnchWidgType::Link; }
    std::shared_ptr<CtAnchoredWidgetState> get_state() override {
        spdlog::warn("!! {} UNEXP", __FUNCTION__);
        return std::shared_ptr<CtAnchoredWidgetState>{};
    }
    CtWidgetDesc to_widget_desc(int/*charOffset*/) override {
        spdlog::warn("!! {} UNEXP", __FUNCTION__);
        return CtWidgetDesc{};
    }

    const Glib::ustring& get_target_searchable() const {
        return _ctLinkEntry.get_target_searchable();
    }

protected:
    CtLinkEntry _ctLinkEntry;
};

class CtTreeView : public Gtk::TreeView
{
public:
    const inline static int TITLE_COL_NUM = 0;

    CtTreeView(CtConfig* pCtConfig);
    virtual ~CtTreeView() {}

    void set_cursor_safe(const Gtk::TreeModel::iterator& iter);
    void set_tree_node_name_wrap_width(const bool wrap_enabled, const int wrap_width);
    void set_tooltips_enable(const bool on);

private:
    bool _on_query_tooltip(int x, int y, bool keyboard_tooltip, const Glib::RefPtr<Gtk::Tooltip>& tooltip);

    CtConfig* const _pCtConfig;
};

class CtApp;

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
class CtStatusIcon
{
public:
    CtStatusIcon(CtApp& ctApp, CtConfig* pCtConfig);

    Gtk::StatusIcon* get();
    void ensure_menu_hidden();

private:
    CtApp& _ctApp;
    CtConfig* const _pCtConfig;
    Glib::RefPtr<Gtk::StatusIcon> _rStatusIcon;
    std::unique_ptr<Gtk::Menu> _uStatusIconMenu;
};
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

class CtTreeIter;
class CtStorageEntity
{
public:
    CtStorageEntity() = default;
    virtual ~CtStorageEntity() = default;

    virtual void close_connect() = 0;
    virtual void reopen_connect() = 0;
    virtual void test_connection() = 0;
    virtual void try_reopen() = 0;

    virtual bool populate_treestore(const fs::path& file_path, Glib::ustring& error) = 0;
    virtual bool save_treestore(const fs::path& file_path,
                                const CtStorageSyncPending& syncPending,
                                Glib::ustring& error,
                                const CtExporting exporting,
                                const std::map<gint64, gint64>* pExpoMasterReassign = nullptr,
                                const int start_offset = 0,
                                const int end_offset = -1) = 0;
    virtual void vacuum() = 0;
    virtual void import_nodes(const fs::path& path, const Gtk::TreeModel::iterator& parent_iter) = 0;

    virtual Glib::RefPtr<Gtk::TextBuffer> get_delayed_text_buffer(const gint64 node_id,
                                                                  const std::string& syntax,
                                                                  std::list<CtAnchoredWidget*>& widgets) const = 0;
    virtual fs::path get_embedded_filepath(const CtTreeIter& ct_tree_iter, const std::string& filename) const = 0;

    // Nodes holding PNG images without OCR data, or nullopt if the storage
    // cannot tell without loading the nodes
    virtual std::optional<std::vector<gint64>> get_nodes_with_images_missing_ocr() const { return std::nullopt; }

    void set_is_dry_run() { _isDryRun = true; }

    // After import_nodes(): the numbers in the other document, and the new ones here
    const std::map<gint64, gint64>& get_imported_ids() const { return _importedIds; }

protected:
    bool _isDryRun{false};
    std::map<gint64, gint64> _importedIds;
};

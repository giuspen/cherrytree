/*
 * ct_dialogs.h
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

#include "ct_misc_utils.h"
#include "ct_filesystem.h"
#include "ct_types.h"
#include <glibconfig.h>
#include <gtkmm.h>
#include <array>
#include <set>
#include <functional>

class CtMainWin;
class CtTreeStore;
class CtImagePng;
struct CtNodeData;

class CtDialogTextEntry : public Gtk::Dialog
{
public:
    CtDialogTextEntry(const Glib::ustring& title,
                      const bool forPassword,
                      Gtk::Window* pParentWin);
    Glib::ustring get_entry_text() { return _entry.get_text(); }

protected:
    bool _on_entry_key_press_event(GdkEventKey* pEventKey);
    void _on_entry_icon_press(Gtk::EntryIconPosition /*iconPosition*/, const GdkEventButton* /*pEvent*/) { _entry.set_text(""); }
    Gtk::Entry _entry;
    // only added for a password entry, lets the user check what they typed
    Gtk::CheckButton _checkbuttonShow;
};

template<class GtkStoreBase> class CtChooseDialogStore : public GtkStoreBase
{
public:
    struct CtChooseDialogModelColumns : public Gtk::TreeModelColumnRecord 
    {
        Gtk::TreeModelColumn<std::string>   stock_id;
        Gtk::TreeModelColumn<Glib::ustring> key;
        Gtk::TreeModelColumn<Glib::ustring> desc;
        Gtk::TreeModelColumn<gint64>        node_id;
        CtChooseDialogModelColumns() {
            add(stock_id);
            add(key);
            add(desc);
            add(node_id);
        }
    } columns;

public:
    static Glib::RefPtr<CtChooseDialogStore<GtkStoreBase>> create()
    {
        Glib::RefPtr<CtChooseDialogStore<GtkStoreBase>> rModel{new CtChooseDialogStore<GtkStoreBase>()};
        rModel->set_column_types(rModel->columns);
        return rModel;
    }
    void add_row(const std::string& stock_id,
                 const std::string& key,
                 const std::string& desc,
                 gint64 node_id = 0)
    {
        Gtk::TreeRow row = *GtkStoreBase::append();
        row[columns.stock_id] = stock_id;
        row[columns.key] = key;
        row[columns.desc] = desc;
        row[columns.node_id] = node_id;
    }
};

typedef CtChooseDialogStore<Gtk::ListStore> CtChooseDialogListStore;
typedef CtChooseDialogStore<Gtk::TreeStore> CtChooseDialogTreeStore;

struct CtTableStyle; // defined in ct_table.h

namespace CtDialogs {

enum class CtStartDialogAction { None, NewDoc, OpenFile, OpenFolder, OpenRecent };

CtStartDialogAction start_dialog(CtMainWin* pCtMainWin,
                                 const CtRecentDocsFilepaths& recent_docs,
                                 bool remember_recent_docs,
                                 std::string& recent_filepath,
                                 bool& dont_show_again);

Gtk::TreeModel::iterator choose_item_dialog(Gtk::Window& parent,
                                 const Glib::ustring& title,
                                 Glib::RefPtr<CtChooseDialogListStore> model,
                                 const gchar* single_column_name = nullptr,
                                 const std::string& pathToSelect = "0",
                                 std::optional<std::pair<int,int>> use_size = std::nullopt,
                                 const bool column_is_colour = false);

// Dialog to select between the Selected Node/Selected Node + Subnodes/All Tree
CtExporting selnode_selnodeandsub_alltree_dialog(Gtk::Window& parent,
                                                 bool also_selection,
                                                 bool* last_include_node_name,
                                                 bool* last_new_node_page,
                                                 bool* last_index_in_page,
                                                 bool* last_single_file);

// Dialog to select a color, featuring a palette
enum class CtPickDlgState {SELECTED, CANCEL, REMOVE_COLOR, CALL_AGAIN };
CtPickDlgState colour_pick_dialog(CtMainWin* pCtMainWin, const Glib::ustring& title,
                                  Glib::ustring& colour, bool allow_remove_colour);

// The Question dialog, returns True if the user presses OK
// Ask for the password of an existing protected area. Empty means cancelled.
Glib::ustring ask_area_password_dialog(const Glib::ustring& nodeName, Gtk::Window& parent);

// Ask twice for a new protected area password, with the warning that losing it
// loses the content. Empty means cancelled.
Glib::ustring new_area_password_dialog(const Glib::ustring& nodeName, Gtk::Window& parent, const bool isNewArea = true);

bool question_dialog(const Glib::ustring& message,
                     Gtk::Window& parent,
                     const bool isNoDefault = false);

// The Info dialog
void info_dialog(const Glib::ustring& message,
                 Gtk::Window& parent);

// The Info dialog with lines of text to copy between the message and the message after:
// each item is a label and its text, shown selectable with a Copy button
inline constexpr char INFO_WITH_COPY[]{"info_with_copy"}; // the name of its window
void info_dialog_with_copy(const Glib::ustring& message,
                           const std::vector<std::pair<Glib::ustring, Glib::ustring>>& itemsToCopy,
                           const Glib::ustring& messageAfter,
                           Gtk::Window& parent);

// Asks the user whether an AI agent may make a change; details are shown one per line
// and preview, when set, is a picture of what goes. offerTimed adds a button that allows
// such changes for the next minutes, without asking.
enum class CtAgentConfirm { Deny, Allow, AllowTimed };
CtAgentConfirm agent_confirm_dialog(Gtk::Window& parent,
                                    const Glib::ustring& summary,
                                    const std::vector<Glib::ustring>& details,
                                    Glib::RefPtr<Gdk::Pixbuf> preview,
                                    const bool offerTimed);

// The Warning dialog
void warning_dialog(const Glib::ustring& message,
                    Gtk::Window& parent);

// The Error dialog
void error_dialog(const Glib::ustring& message,
                  Gtk::Window& parent);

// Dialog to Select a Node
Gtk::TreeModel::iterator choose_node_dialog(CtMainWin* pCtMainWin,
                                 Gtk::TreeView& parentTreeView,
                                 const Glib::ustring& title,
                                 CtTreeStore* treestore,
                                 Gtk::TreeModel::iterator sel_tree_iter);

// Handle the Bookmarks List
void bookmarks_handle_dialog(CtMainWin* pCtMainWin);

// Dialog to select a Date
std::time_t date_select_dialog(Gtk::Window& parent,
                               const Glib::ustring& title,
                               const std::time_t& curr_time);

void no_matches_dialog(CtMainWin* pCtMainWin,
                       const Glib::ustring& title,
                       const Glib::ustring& message);

// the All Matches Dialog
void match_dialog(const std::string& str_find,
                  CtMainWin* ctMainWin,
                  CtSearchState& s_state);

void iterated_find_dialog(CtMainWin* pCtMainWin,
                          CtSearchState& s_state);

void dialog_search(CtMainWin* pCtMainWin,
                   const Glib::ustring& title,
                   CtSearchOptions& s_options,
                   CtSearchState& s_state,
                   bool multiple_nodes);

// Insert/Edit Anchor Name
Glib::ustring img_n_entry_dialog(Gtk::Window& parent,
                                 const Glib::ustring& title,
                                 const Glib::ustring& entry_content,
                                 const char* img_stock,
                                 const Glib::ustring& timestampFormat = "",
                                 gint64 tsCreation = 0,
                                 gint64 tsLastSave = 0);

// Dialog to Insert/Edit Links
bool link_handle_dialog(CtMainWin& ctMainWin,
                        const Glib::ustring& title,
                        Gtk::TreeModel::iterator sel_tree_iter,
                        CtLinkEntry& link_entry);

struct CtFileSelectArgs
{
    fs::path                    curr_folder;
    fs::path                    curr_file_name;
    Glib::ustring               filter_name;
    std::vector<Glib::ustring>  filter_pattern;
    std::vector<Glib::ustring>  filter_mime;
    bool                        overwrite_confirmation{true};
};

std::string file_select_dialog(Gtk::Window* pParentWin, const CtFileSelectArgs& args);

std::string folder_select_dialog(Gtk::Window* pParentWin, const std::string& curr_folder);

std::string file_save_as_dialog(Gtk::Window* pParentWin, const CtFileSelectArgs& args);

std::string folder_save_as_dialog(Gtk::Window* pParentWin, const CtFileSelectArgs& args);

// Insert/Edit Image (non-modal; calls onAccept with the resulting pixbuf on OK)
// onAccept gets the image in the size to show, and the full image with the same changes when there is one
void image_handle_dialog(Gtk::Window& parent_win,
                         Glib::RefPtr<Gdk::Pixbuf> rOriginalPixbuf,
                         std::function<void(Glib::RefPtr<Gdk::Pixbuf>, Glib::RefPtr<Gdk::Pixbuf>)> onAccept,
                         Glib::RefPtr<Gdk::Pixbuf> rHighResPixbuf = {},
                         const Glib::ustring& timestampFormat = "",
                         gint64 tsCreation = 0,
                         gint64 tsLastSave = 0,
                         CtImagePng* pImagePng = nullptr);
// Insert/Edit Latex
Glib::ustring latex_handle_dialog(CtMainWin* pCtMainWin,
                                  const Glib::ustring& latex_text,
                                  gint64 tsCreation = 0,
                                  gint64 tsLastSave = 0);

// Append "Created" / "Modified" read-only labels to a dialog content area.
void append_widget_timestamps(Gtk::Box& vbox, gint64 tsCreation, gint64 tsLastSave, const Glib::ustring& timestampFormat);

// Opens the CodeBox Handle Dialog
bool codeboxhandle_dialog(CtMainWin* pCtMainWin,
                          const Glib::ustring& title,
                          gint64 tsCreation = 0,
                          gint64 tsLastSave = 0);

struct CtCanvasPropsDialogData {
    std::string name;
    std::string bgColor;
    double bgOpacity;
    double cornerRadius;
    bool showBorderWhenInactive;
    gint64 tsCreation{0};
    gint64 tsLastSave{0};
};

bool canvas_properties_dialog(CtMainWin* pCtMainWin,
                              CtCanvasPropsDialogData& data);

struct CtStorageSelectArgs
{
    CtDocType     ctDocType{CtDocType::None};
    CtDocEncrypt  ctDocEncrypt{CtDocEncrypt::None};
    Glib::ustring password;
    bool          showAutosaveOptions{false};
};

// Choose the CherryTree data storage type and protection
bool choose_data_storage_dialog(CtMainWin* pCtMainWin, CtStorageSelectArgs& args);

bool node_prop_dialog(const Glib::ustring &title,
                      CtMainWin* pCtMainWin,
                      CtNodeData& nodeData,
                      const std::set<Glib::ustring>& tags_set);

CtYesNoCancel exit_save_dialog(CtMainWin& ct_main_win);

// Another program has changed the file, and there are changes that are not saved. Yes: save them, No: load the file
CtYesNoCancel changed_outside_dialog(CtMainWin& ct_main_win);

bool exec_code_confirm_dialog(CtMainWin& ct_main_win,
                              const std::string& syntax_highl,
                              const Glib::ustring& code_txt);

// Application About Dialog
#if GTKMM_MAJOR_VERSION >= 4
void dialog_about(Gtk::Window& parent, Glib::RefPtr<Gtk::IconPaintable> icon);
#else
void dialog_about(Gtk::Window& parent, Glib::RefPtr<Gdk::Pixbuf> icon);
#endif

std::string dialog_palette(CtMainWin* pCtMainWin);
gint64 dialog_selnode(CtMainWin* pCtMainWin, const Glib::ustring& entryStr);

void summary_info_dialog(CtMainWin* pCtMainWin, const CtSummaryInfo& summaryInfo);

enum class TableHandleResp { Cancel, Ok, OkFromFile };
TableHandleResp table_handle_dialog(CtMainWin* pCtMainWin,
                                    const Glib::ustring& title,
                                    const bool is_insert,
                                    bool& is_light,
                                    bool& is_rich,
                                    CtTableStyle* pTableStyle = nullptr,
                                    size_t currentRow = 0,
                                    size_t currentCol = 0,
                                    size_t numRows = 0,
                                    size_t numCols = 0,
                                    int currentColWidth = 0,
                                    gint64 tsCreation = 0,
                                    gint64 tsLastSave = 0);

} // namespace CtDialogs

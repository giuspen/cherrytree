/*
 * ct_misc_utils.h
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

#include "ct_types.h"
#include "ct_logging.h"
#include <algorithm>
#include <gtkmm.h>
#include <gtksourceview/gtksource.h>
#include <numeric>

// Ensure GTK_SOURCE_CHECK_VERSION is available
#include <gtksourceview/gtksourceversion.h>

/*
 * Compatibility shim: gtkmm4 removed the BuiltinIconSize enum that existed in
 * gtkmm3. Multiple places in the codebase use Gtk::BuiltinIconSize. To allow
 * building the same source against gtkmm4 while keeping gtkmm3 support, we
 * declare a minimal enum with the same names under the Gtk namespace when
 * compiling against gtkmm4.
 */
#if GTKMM_MAJOR_VERSION >= 4
namespace Gtk {
    enum BuiltinIconSize {
        ICON_SIZE_MENU,
        ICON_SIZE_SMALL_TOOLBAR,
        ICON_SIZE_LARGE_TOOLBAR,
        ICON_SIZE_DND,
        ICON_SIZE_DIALOG
    };
}

/*
 * Compatibility shim: gtkmm4 removed Gdk::Point. Some code uses this for
 * storing x,y coordinates. We provide a simple struct replacement.
 */
namespace Gdk {
    struct Point {
        int x;
        int y;
        Point() : x(0), y(0) {}
        Point(int x_, int y_) : x(x_), y(y_) {}
        bool operator==(const Point& other) const { return x == other.x && y == other.y; }
        bool operator!=(const Point& other) const { return !(*this == other); }
    };
}

/*
 * Compatibility shim: gtkmm4 changed Gtk::ORIENTATION_HORIZONTAL from an enum
 * value to Gtk::Orientation::HORIZONTAL. For code compatibility, we provide
 * global constants with the old-style enum value names.
 */
namespace Gtk {
    // In gtkmm4, use Gtk::Orientation::HORIZONTAL directly.
    // These inline constants help with porting code that uses Gtk::ORIENTATION_HORIZONTAL syntax.
    inline constexpr Gtk::Orientation ORIENTATION_HORIZONTAL = Gtk::Orientation::HORIZONTAL;
    inline constexpr Gtk::Orientation ORIENTATION_VERTICAL = Gtk::Orientation::VERTICAL;
}

/*
 * Compatibility shim: gtkmm4 removed Gtk::EventBox. EventBox was used to
 * catch events for widgets that couldn't normally do so. In gtkmm4, we use
 * a regular Gtk::Widget or Gtk::Box with an event controller instead.
 * For header file declarations, we create a type alias.
 */
namespace Gtk {
    using EventBox = Gtk::Box;
}

/*
 * Compatibility shim: gtkmm4 removed Gtk::ButtonBox. ButtonBox was a
 * convenience container for arranging buttons. In gtkmm4, use Gtk::Box with
 * Gtk::Box::set_spacing() and manual layout instead. For compatibility, alias it.
 */
namespace Gtk {
    using ButtonBox = Gtk::Box;
}

/*
 * Compatibility shim: gtkmm4 changed Glib::FILE_TEST_* enum values to
 * Glib::FileTest::* scoped enum values. Provide compatibility aliases.
 */
namespace Glib {
    inline constexpr Glib::FileTest FILE_TEST_EXISTS = Glib::FileTest::EXISTS;
    inline constexpr Glib::FileTest FILE_TEST_IS_REGULAR = Glib::FileTest::IS_REGULAR;
    inline constexpr Glib::FileTest FILE_TEST_IS_SYMLINK = Glib::FileTest::IS_SYMLINK;
    inline constexpr Glib::FileTest FILE_TEST_IS_DIR = Glib::FileTest::IS_DIR;
    inline constexpr Glib::FileTest FILE_TEST_IS_EXECUTABLE = Glib::FileTest::IS_EXECUTABLE;
}

/*
 * Compatibility shim: gtkmm4 changed Gtk::POLICY_* enum values to
 * Gtk::PolicyType::* scoped enum values. Provide compatibility aliases.
 */
namespace Gtk {
    inline constexpr Gtk::PolicyType POLICY_ALWAYS = Gtk::PolicyType::ALWAYS;
    inline constexpr Gtk::PolicyType POLICY_AUTOMATIC = Gtk::PolicyType::AUTOMATIC;
    inline constexpr Gtk::PolicyType POLICY_NEVER = Gtk::PolicyType::NEVER;
    inline constexpr Gtk::PolicyType POLICY_EXTERNAL = Gtk::PolicyType::EXTERNAL;
}

/*
 * Compatibility shim: gtkmm4 replaced C-style GdkEvent* union types with
 * proper C++ event classes in the Gdk namespace. We provide typedef aliases
 * for the old C-style event types.
 * 
 * IMPORTANT: In gtkmm4, event handlers receive events by const reference,
 * not by pointer. This means function signatures using these types need to be
 * adjusted for gtkmm4. The typedefs below are for declaration purposes only.
 * Actual implementations will need conditional compilation for proper event handling.
 */
#if GTKMM_MAJOR_VERSION >= 4
// Forward declare as opaque types for gtkmm4 compatibility
struct GdkEventButton;
struct GdkEventKey;
struct GdkEventFocus;
struct GdkEventConfigure;
struct GdkEventScroll;
#endif

/*
 * Compatibility shim: gtkmm4 moved EntryIconPosition from Gtk namespace.
 */
#if GTKMM_MAJOR_VERSION >= 4
namespace Gtk {
    using EntryIconPosition = Gtk::Entry::IconPosition;
}

/*
 * Compatibility shim: gtkmm4 changed Glib regex flags from global enums to
 * scoped enums within the Regex class. Provide compatibility type aliases.
 */
namespace Glib {
    using RegexCompileFlags = Glib::Regex::CompileFlags;
    using RegexMatchFlags = Glib::Regex::MatchFlags;
}
#endif
#endif /*GTKMM_MAJOR_VERSION >= 4*/

class CtConfig;
class CtTreeIter;

namespace CtCSV {

using CtStringTable = std::vector<std::vector<std::string>>;

CtStringTable table_from_csv(const std::string& filepath);

std::string table_to_csv(const CtStringTable& table);

} // namespace CtCSV

namespace CtMiscUtil {

bool system_cmd(const char* shell_cmd, const char* cwd);

std::string get_ct_language();

// The log has no content of the document: without the name of the node that an error can have
std::string error_for_log(const std::string& error);

std::string get_doc_extension(const CtDocType ctDocType, const CtDocEncrypt ctDocEncrypt);

void filepath_extension_fix(const CtDocType ctDocType, const CtDocEncrypt ctDocEncrypt, std::string& filepath);

template<class TreeOrListStore>
bool node_siblings_sort(Glib::RefPtr<TreeOrListStore> model,
                        const Gtk::TreeNodeChildren& children,
                        std::function<bool(Gtk::TreeModel::iterator&, Gtk::TreeModel::iterator&)> f_need_swap,
                        const size_t start_offset = 0u)
{
    const size_t children_count = children.size();
    if (children_count <= start_offset + 1u) {
        return false;
    }

    std::vector<Gtk::TreeModel::iterator> initial_iters;
    initial_iters.reserve(children_count);
    for (auto iter = children.begin(); iter != children.end(); ++iter) {
        #if GTKMM_MAJOR_VERSION >= 4
        initial_iters.push_back(model->get_iter(model->get_path(iter)));
        #else
        initial_iters.push_back(iter);
        #endif
    }

    std::vector<size_t> current_order(children_count);
    std::iota(current_order.begin(), current_order.end(), 0u);
    std::vector<size_t> target_order = current_order;

    auto less_than = [&f_need_swap, &initial_iters](const size_t left_idx, const size_t right_idx)->bool {
        Gtk::TreeModel::iterator left_iter = initial_iters.at(left_idx);
        Gtk::TreeModel::iterator right_iter = initial_iters.at(right_idx);
        return f_need_swap(right_iter, left_iter);
    };

    std::stable_sort(target_order.begin() + start_offset,
                     target_order.end(),
                     less_than);

    auto get_iter_by_pos = [&children, &model](size_t pos)->Gtk::TreeModel::iterator {
        auto iter = children.begin();
        while (pos-- > 0u && iter) {
            ++iter;
        }
        #if GTKMM_MAJOR_VERSION >= 4
        if (!iter) {
            return Gtk::TreeModel::iterator{};
        }
        return model->get_iter(model->get_path(iter));
        #else
        return iter;
        #endif
    };

    bool swap_executed{false};
    for (size_t pos = start_offset; pos < children_count; ++pos) {
        if (current_order[pos] == target_order[pos]) {
            continue;
        }

        size_t swap_pos = pos + 1u;
        while (swap_pos < children_count && current_order[swap_pos] != target_order[pos]) {
            ++swap_pos;
        }
        if (swap_pos >= children_count) {
            spdlog::error("node_siblings_sort: cannot resolve reorder permutation");
            return swap_executed;
        }

        Gtk::TreeModel::iterator left_iter = get_iter_by_pos(pos);
        Gtk::TreeModel::iterator right_iter = get_iter_by_pos(swap_pos);
        if (left_iter && right_iter) {
            model->iter_swap(left_iter, right_iter);
            std::swap(current_order[pos], current_order[swap_pos]);
            swap_executed = true;
        }
    }

    return swap_executed;
}

std::string get_node_hierarchical_name(const CtTreeIter tree_iter, const char* separator="--",
                                       const bool for_filename=true, const bool root_to_leaf=true,
                                       const bool trail_node_id=false, const char* trailer="");

std::string clean_from_chars_not_for_filename(std::string filename);

Gtk::BuiltinIconSize getIconSize(int size);
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
// Part of the screen scale that GTK applies to the text but not to the icons, e.g. 1.5 on Windows at 150%
double get_icons_missing_scale();
Gtk::IconSize getIconSizeScaled(int size, const double scale);
#endif

void set_widget_margins(Gtk::Widget& widget, int top, int bottom, int left, int right);
Gtk::Button* dialog_add_button(Gtk::Dialog* pDialog, const char* text, Gtk::ResponseType response, const char* stock_id, const bool isDefault = false);

CtLinkEntry get_link_entry_from_property(const Glib::ustring& link);
Glib::ustring get_link_property_from_entry(const CtLinkEntry& link_entry);
Glib::ustring link_check_around_cursor(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer, std::optional<Gtk::TextIter> optTextIter = std::nullopt);

/**
 * @brief Check if the the mime for a file contains a given string
 * @return
 */
bool mime_type_contains(const std::string& filepath, const char* type);

enum class URI_TYPE { LOCAL_FILEPATH, WEB_URL, UNKNOWN };
URI_TYPE get_uri_type(const std::string& uri);

void parallel_for(size_t first, size_t last, std::function<void(size_t)> f);

bool text_file_set_contents_add_cr_on_win(const std::string& filepath, const std::string& text_content);

// Pixels of a screen capture for each unit of the size of a widget: a capture of N pixels has to be shown
// N / scale wide to be as big as it was on the screen
double get_screen_capture_scale(Gtk::Widget& widget);

// The same from the answer of GNOME on Wayland to GetCurrentState of org.gnome.Mutter.DisplayConfig.
// gtkScale: the whole number that GTK uses, returned when the answer does not tell the scale.
// x11Monitor, x11Size: only for a program shown through X11, the name of its monitor and the size of it in GTK units
double get_screen_capture_scale_gnome(GVariant* pState,
                                      const double gtkScale,
                                      const std::string& x11Monitor = "",
                                      const Gdk::Rectangle& x11Size = Gdk::Rectangle{});

} // namespace CtMiscUtil

namespace CtTextIterUtil {

bool extend_selection_if_collapsed_text(Gtk::TextIter& iter_sel_end, const CtTreeIter& ctTreeIter, CtMainWin* pCtMainWin);

std::optional<Glib::ustring> iter_get_tag_startingwith(const Gtk::TextIter& iter, const Glib::ustring& tag_startwith);

bool get_is_camel_case(Gtk::TextIter iter_start, int num_chars);

bool startswith(Gtk::TextIter text_iter, const gchar* pChar);

bool startswith_url(Gtk::TextIter text_iter);

Glib::ustring get_selected_text(Glib::RefPtr<Gtk::TextBuffer> pTextBuffer);

template<class type>
const gchar* get_str_pointer(const type& str)
{
    return str;
}

template<>
inline const gchar* get_str_pointer<std::string_view>(const std::string_view& str)
{
    return str.data();
}

template<class container>
bool startswith_any(Gtk::TextIter text_iter, const container& str_list)
{
    for (auto it = std::begin(str_list); it != std::end(str_list); ++it)
        if (startswith(text_iter, get_str_pointer(*it)))
            return true;
    return false;
}

bool rich_text_attributes_update(const Gtk::TextIter& text_iter, const CtCurrAttributesMap& curr_attributes, CtCurrAttributesMap& delta_attributes);

using SerializeFunc = std::function<void(Gtk::TextIter& start_iter,
                                         Gtk::TextIter& end_iter,
                                         CtCurrAttributesMap& curr_attributes,
                                         CtListInfo* pCurrListInfo)>;
void generic_process_slot(const CtConfig* const pCtConfig,
                          const int start_offset,
                          const int end_offset,
                          const Glib::RefPtr<Gtk::TextBuffer>& pTextBuffer,
                          SerializeFunc serialize_func,
                          const bool list_info = false);

const gchar* get_text_iter_alignment(const Gtk::TextIter& textIter, CtMainWin* pCtMainWin);

PangoDirection get_pango_direction(const Gtk::TextIter& textIter);

int get_words_count(const Glib::RefPtr<Gtk::TextBuffer>& text_buffer);
int get_words_count(const Glib::ustring& text);

const inline static size_t LINE_CONTENT_LIMIT{100u};
Glib::ustring get_line_content(Glib::RefPtr<Gtk::TextBuffer> text_buffer, const int match_end_offset);
Glib::ustring get_line_content(const Glib::ustring& text_multiline, const int match_end_offset);
Glib::ustring get_first_line_content(Glib::RefPtr<Gtk::TextBuffer> text_buffer);

} // namespace CtTextIterUtil

namespace CtStrUtil {

// copied from https://gitlab.gnome.org/GNOME/gtk.git  origin/gtk-3-24  gtkpango.c  _gtk_pango_unichar_direction
PangoDirection gtk_pango_unichar_direction(gunichar ch);
// copied from https://gitlab.gnome.org/GNOME/gtk.git  origin/gtk-3-24  gtkpango.c  _gtk_pango_find_base_dir
PangoDirection gtk_pango_find_base_dir(const gchar *text, gint length);

int gtk_pango_find_start_of_dir(const gchar* text, const PangoDirection dir);

std::vector<bool> get_rtl_for_lines(const Glib::ustring& text);

bool is_str_true(const Glib::ustring& inStr);

int is_header_anchor_name(const Glib::ustring& anchorName);

bool is_256sum(const Glib::ustring& in_string);

gint64 gint64_from_gstring(const gchar* inGstring, bool hexPrefix=false);

int stoi_or_default(const std::string& inStr, int defaultVal = 0);
// A width, a height or a border in a file: a damaged one would need more memory than there is
int size_or_default(const std::string& inStr, int defaultVal = 0);
gint64 stoll_or_default(const std::string& inStr, gint64 defaultVal = 0);

guint32 guint32_from_hex_chars(const char* hexChars, guint8 numChars);

std::vector<int> gstring_split_to_int(const gchar* inStr, const gchar* delimiter, gint max_tokens=-1);
std::vector<gint64> gstring_split_to_int64(const gchar* inStr, const gchar* delimiter, gint max_tokens=-1);

// The numbers of the first DocModel version in the text, as {major, minor, patch, docmodel}:
// "1.7.4+docmodel23" (the program) or "v1.7.4-docmodel.23" (a release tag); empty if none
std::vector<gint64> docmodel_version_split(const std::string& text);

// returned pointer must be freed with g_strfreev()
gchar** vector_to_array(const std::vector<std::string>& inVec);

template<class type>
int custom_compare(const type& str, const gchar* el)
{
    return g_strcmp0(str, el);
}

template<>
inline int custom_compare<std::string_view>(const std::string_view& str, const gchar* el)
{
    return g_strcmp0(str.data(), el);
}

template<class container>
bool contains(const container& array, const gchar* el)
{
    for (auto it = std::begin(array); it != std::end(array); ++it)
        if (0 == custom_compare(*it, el))
            return true;
    return false;
}

template<class String>
bool contains_words(const String& text, const std::vector<String>& words, bool require_all = true)
{
    for (auto& word : words) {
        if (text.find(word) != String::npos) {
            if (not require_all) {
                return true;
            }
        }
        else if (require_all) {
            return false;
        }
    }
    return require_all;
}

// https://stackoverflow.com/questions/642213/how-to-implement-a-natural-sort-algorithm-in-c
int natural_compare(const Glib::ustring& left, const Glib::ustring& right);

// Returns a version of text in which all occurrences of words
// are highlighted using Pango markup
Glib::ustring highlight_words(const Glib::ustring& text,
                              std::vector<Glib::ustring> words,
                              const Glib::ustring& markup_tag = "b");

Glib::ustring get_accelerator_label(const std::string& accelerator);

std::string get_internal_link_from_http_url(std::string link_url);

std::string get_encoding(const char* const pData, const size_t dataLen);

bool is_codeset_not_utf8(const std::string& codeset);

void convert_if_not_utf8(std::string& inOutText, const bool sanitise);

bool string_any_encoding_load_into_source_buffer(const char* pChar, GtkSourceBuffer* pGtkSourceBuffer);
bool string_any_encoding_to_utf8(const char* pChar, Glib::ustring& utf8_text);

bool file_any_encoding_load_into_source_buffer(const std::string& filepath, GtkSourceBuffer* pGtkSourceBuffer);
bool file_any_encoding_to_utf8(const std::string& filepath, Glib::ustring& utf8_text);

// The text of a file with HTML or Markdown, in the encoding that it has or that an HTML page says.
// Without the characters that XML does not allow
Glib::ustring markup_to_text(const std::string& bytes);

// For nodes that got other numbers: a link "node 12", or "node 12 name of the anchor", with the new number.
// Any other link stays. Empty when newIds does not have the node
std::string link_with_new_node_id(const std::string& link, const std::map<gint64, gint64>& newIds);

} // namespace CtStrUtil

namespace CtFontUtil {

Glib::ustring get_font_family(const Glib::ustring& fontStr);

int get_font_size(const Glib::ustring& fontStr);

// Read font size as fractional pt (preserves precision through PANGO_SCALE).
double get_font_size_d(const Glib::ustring& fontStr);

Glib::ustring get_font_str(const Glib::ustring& fontFamily, const int fontSize);

// Fractional-pt overload: emits decimal pt when size has a fractional part
// (e.g. "Sans 11.5"). Pango parses decimal sizes natively, so the resulting
// string round-trips through Pango::FontDescription.
Glib::ustring get_font_str(const Glib::ustring& fontFamily, const double fontSize);

} // namespace CtFontUtil

namespace CtRgbUtil {

// todo: normalized color function, better use RGBA as inner presentation instead of strings

void set_rgb24str_from_rgb24int(guint32 rgb24Int, char* rgb24StrOut);

guint32 get_rgb24int_from_rgb24str(const char* rgb24Str);

char* set_rgb24str_from_str_any(const char* rgbStrAny, char* rgb24StrOut);

Glib::ustring rgb_to_no_white(Glib::ustring in_rgb);

std::string get_rgb24str_from_str_any(const std::string& rgbStrAny);

guint32 get_rgb24int_from_str_any(const char* rgbStrAny);

std::string rgb_to_string_48(const Gdk::RGBA& color);

std::string rgb_to_string_24(const Gdk::RGBA& color);

double get_relative_luminance(const Gdk::RGBA& rgba);

double get_contrast_ratio(const Gdk::RGBA& c1, const Gdk::RGBA& c2);

Gdk::RGBA ensure_contrast(const Gdk::RGBA& fg, const Gdk::RGBA& bg, double min_contrast = 3.5);

} // namespace CtRgbUtil

namespace str {

bool startswith(const std::string& str, const std::string& starting);

bool startswith_url(const gchar* pChar);

template<class container>
bool startswith_any(const Glib::ustring& text, const container& chars_list)
{
    for (auto it = std::begin(chars_list); it != std::end(chars_list); ++it)
        if (str::startswith(text, CtTextIterUtil::get_str_pointer(*it)))
            return true;
    return false;
}

bool endswith(const std::string& str, const std::string& ending);

int indexOf(const Glib::ustring& str, const Glib::ustring& lookup_str);

int indexOf(const Glib::ustring& str, const gunichar& uc);

template <typename T, size_t size>
int indexOf(const std::array<T, size>& array, const T& uc)
{
    for (size_t i = 0; i < size; ++i)
        if (array[i] == uc)
            return (int)i;
    return -1;
}

std::string xml_escape(const Glib::ustring& text);

Glib::ustring sanitize_bad_symbols(const Glib::ustring& xml_content);

Glib::ustring diacritical_to_ascii(const Glib::ustring& in_text);

Glib::ustring re_escape(const Glib::ustring& text);

Glib::ustring time_format(const std::string& format, const time_t& time);

int symb_pos_to_byte_pos(const Glib::ustring& text, int symb_pos);
int byte_pos_to_symb_pos(const Glib::ustring& text, int byte_pos);

Glib::ustring swapcase(const Glib::ustring& text);

template<class STRING>
inline STRING replace(const /* keep const to make sure source is not changed */ STRING& subjectStr, const std::string& searchStr, const std::string& replaceStr)
{
    STRING text = subjectStr; // Glib::ustring works with unicode
    size_t pos = 0;
    while ((pos = text.find(searchStr, pos)) != std::string::npos)
    {
        text.replace(pos, searchStr.size(), replaceStr);
        pos += replaceStr.size();
    }
    return text;
}

inline Glib::ustring trim(Glib::ustring s)
{
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), [](gunichar ch) { return !g_unichar_isspace(ch); }));
    s.erase(std::find_if(s.rbegin(), s.rend(), [](gunichar ch) { return !g_unichar_isspace(ch); }).base(), s.end());
    return s;
}

template<typename ...Args>
std::string format(const std::string& in_str, const Args&... args)
{
    // Use FMT_RUNTIME to indicate the format string is not a compile-time constant.
    // This avoids fmt's consteval/constexpr format-string checks which fail when
    // passing a non-constexpr c_str() from a temporary std::string.
    return fmt::format(CT_FMT_RUNTIME(str::replace(in_str, "%s", "{}")), args...);
}

template<class STRING>
std::vector<STRING> split(const STRING& strToSplit, const char* delimiter, const bool compress = false)
{
    // maybe replace by Glib::Regex::split_simple
    std::vector<STRING> vecOfStrings;
    gchar** arrayOfStrings = g_strsplit(strToSplit.c_str(), delimiter, -1);
    for (gchar** ptr = arrayOfStrings; *ptr; ptr++) {
        STRING curr_str = *ptr;
        if (not compress or not curr_str.empty()) {
            vecOfStrings.push_back(curr_str);
        }
    }
    g_strfreev(arrayOfStrings);
    return vecOfStrings;
}

template<class STRLIST>
std::string join(const STRLIST& cnt, const std::string& delim)
{
    std::string retStr;
    bool firstTime{true};
    for (auto& v : cnt) {
        if (not firstTime) retStr += delim;
        else firstTime = false;
        retStr += v;
    }
    return retStr;
}

template<class Vector>
std::string join_numbers(const Vector& in_numbers_vec, const gchar* delimiter=" ")
{
    std::string outString;
    bool firstIteration{true};
    for(const auto& element : in_numbers_vec)
    {
        if (not firstIteration) outString += delimiter;
        else firstIteration = false;
        outString += std::to_string(element);
    }
    return outString;
}

Glib::ustring replace_xml_body(const Glib::ustring& xml_content, const std::string& replacement_text);

Glib::ustring repeat(const Glib::ustring& input, int num);

} // namespace str

namespace vec {

template<class VEC, class VAL>
void remove(VEC& v, const VAL& val)
{
    auto it = std::find(v.begin(), v.end(), val);
    if (it != v.end())
    {
        v.erase(it);
    }
}

template<class VEC, class VAL>
bool exists(const VEC& v, const VAL& val)
{
    return std::find(v.begin(), v.end(), val) != v.end();
}

/**
 * Extend a vector with elements, without destroying source one.
 */
template<typename VEC, typename CONTAINER>
void vector_extend(std::vector<VEC>& v, const CONTAINER& ext)
{
    v.reserve(v.size() + ext.size());
    v.insert(std::end(v), std::begin(ext), std::end(ext));
}

/**
 * Extend a vector with elements with move semantics.
 */
template<typename VEC>
void vector_extend(std::vector<VEC>& v, std::vector<VEC>&& ext)
{
    if (v.empty())
    {
        v = std::move(ext);
    }
    else
    {
        v.reserve(v.size() + ext.size());
        std::move(std::begin(ext), std::end(ext), std::back_inserter(v));
        ext.clear();
    }
}

} // namespace vec

namespace set {

template<class SET, class VAL>
bool remove(SET& s, const VAL& val)
{
    auto it = s.find(val);
    if (it != s.end())
    {
        s.erase(it);
        return true;
    }
    return false;
}

} // namespace set

namespace map {

template<class MAP, class KEY>
bool exists(const MAP& m, const KEY& key)
{
    return m.find(key) != m.end();
}

} // namespace map

/*
 * ct_image.cc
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

#include "ct_main_win.h"
#include "ct_image.h"
#include "ct_actions.h"
#include "ct_storage_sqlite.h"
#include "ct_logging.h"
#include "ct_storage_control.h"
#include "ct_storage_multifile.h"
#include <regex>

CtImage::CtImage(CtMainWin* pCtMainWin,
                 const std::string& rawBlob,
                 const char* mimeType,
                 const int charOffset,
                 const std::string& justification)
 : CtAnchoredWidget{pCtMainWin, charOffset, justification}
{
    Glib::RefPtr<Gdk::PixbufLoader> rPixbufLoader = Gdk::PixbufLoader::create(mimeType, true);
    rPixbufLoader->write(reinterpret_cast<const guint8*>(rawBlob.c_str()), rawBlob.size());
    rPixbufLoader->close();
    _rPixbuf = rPixbufLoader->get_pixbuf();

    _image.set(_rPixbuf);
#if GTKMM_MAJOR_VERSION >= 4
    _frame.set_child(_image);
#else
    _frame.add(_image);
    show_all();
#endif
}

CtImage::CtImage(CtMainWin* pCtMainWin,
                 const char* stockImage,
                 const int size,
                 const int charOffset,
                 const std::string& justification)
 : CtAnchoredWidget{pCtMainWin, charOffset, justification}
{
    #if GTKMM_MAJOR_VERSION < 4
    _rPixbuf = _pCtMainWin->get_icon_theme()->load_icon(stockImage, size);
    #else
    try {
        _rPixbuf = Gdk::Pixbuf::create_from_resource(std::string{"/icons/"} + stockImage + ".svg", size, size, false);
    } catch (...) {
        _rPixbuf.reset();
    }
    #endif

    _image.set(_rPixbuf);
#if GTKMM_MAJOR_VERSION >= 4
    _frame.set_child(_image);
#else
    _frame.add(_image);
    show_all();
#endif
}

CtImage::CtImage(CtMainWin* pCtMainWin,
                 Glib::RefPtr<Gdk::Pixbuf> pixBuf,
                 const int charOffset,
                 const std::string& justification)
 : CtAnchoredWidget{pCtMainWin, charOffset, justification}
{
    _rPixbuf = pixBuf;

    _image.set(_rPixbuf);
#if GTKMM_MAJOR_VERSION >= 4
    _frame.set_child(_image);
#else
    _frame.add(_image);
    show_all();
#endif
}

void CtImage::save(const fs::path& file_name, const Glib::ustring& type)
{
    _rPixbuf->save(file_name.string(), type);
}

CtImagePng::CtImagePng(CtMainWin* pCtMainWin,
                       const std::string& rawBlob,
                       const Glib::ustring& link,
                       const int charOffset,
                       const std::string& justification)
 : CtImage{pCtMainWin, rawBlob, "image/png", charOffset, justification}
 , _link{link}
{
#if GTKMM_MAJOR_VERSION < 4
    signal_button_press_event().connect(sigc::mem_fun(*this, &CtImagePng::_on_button_press_event), false);
#endif
    update_label_widget();
}

CtImagePng::CtImagePng(CtMainWin* pCtMainWin,
                       Glib::RefPtr<Gdk::Pixbuf> pixBuf,
                       const Glib::ustring& link,
                       const int charOffset,
                       const std::string& justification)
 : CtImage{pCtMainWin, pixBuf, charOffset, justification}
 , _link{link}
{
#if GTKMM_MAJOR_VERSION < 4
    signal_button_press_event().connect(sigc::mem_fun(*this, &CtImagePng::_on_button_press_event), false);
#endif
    update_label_widget();
}

const std::string CtImagePng::get_raw_blob()
{
    g_autofree gchar* pBuffer{NULL};
    gsize buffer_size;
    _rPixbuf->save_to_buffer(pBuffer, buffer_size, "png");
    const std::string rawBlob = std::string(pBuffer, buffer_size);
    return rawBlob;
}

void CtImagePng::to_xml(xmlpp::Element* p_node_parent,
                        const int offset_adjustment,
                        CtStorageCache* storage_cache,
                        const std::string& multifile_dir)
{
    xmlpp::Element* p_image_node = p_node_parent->add_child("encoded_png");
    p_image_node->set_attribute("char_offset", std::to_string(_charOffset+offset_adjustment));
    p_image_node->set_attribute(CtConst::TAG_JUSTIFICATION, _justification);
    p_image_node->set_attribute("link", _link);
    if (multifile_dir.empty()) {
        std::string encodedBlob;
        if (not storage_cache or not storage_cache->get_cached_image(this, encodedBlob)) {
            encodedBlob = Glib::Base64::encode(get_raw_blob());
        }
        p_image_node->add_child_text(encodedBlob);
    }
    else {
        std::string rawBlob;
        if (not storage_cache or not storage_cache->get_cached_image(this, rawBlob)) {
            rawBlob = get_raw_blob();
        }
        const std::string sha256sum = CtStorageMultiFile::save_blob(rawBlob, multifile_dir, ".png");
        p_image_node->set_attribute("sha256sum", sha256sum);
    }
}

bool CtImagePng::to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache* storage_cache)
{
    bool retVal{true};
    sqlite3_stmt *p_stmt;
    if (sqlite3_prepare_v2(pDb, CtStorageSqlite::TABLE_IMAGE_INSERT, -1, &p_stmt, nullptr) != SQLITE_OK) {
        spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_PREPV2, sqlite3_errmsg(pDb));
        retVal = false;
    }
    else {
        std::string rawBlob;
        if (not storage_cache or not storage_cache->get_cached_image(this, rawBlob)) {
            rawBlob = get_raw_blob();
        }
        const std::string link = _link;

        sqlite3_bind_int64(p_stmt, 1, node_id);
        sqlite3_bind_int64(p_stmt, 2, _charOffset+offset_adjustment);
        sqlite3_bind_text(p_stmt, 3, _justification.c_str(), _justification.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 4, "", -1, SQLITE_STATIC); // anchor name
        sqlite3_bind_blob(p_stmt, 5, rawBlob.c_str(), rawBlob.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 6, "", -1, SQLITE_STATIC); // filename
        sqlite3_bind_text(p_stmt, 7, link.c_str(), link.size(), SQLITE_STATIC);
        sqlite3_bind_int64(p_stmt, 8, 0); // time
        if (sqlite3_step(p_stmt) != SQLITE_DONE) {
            spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_STEP, sqlite3_errmsg(pDb));
            retVal = false;
        }
        sqlite3_finalize(p_stmt);
    }
    return retVal;
}

std::shared_ptr<CtAnchoredWidgetState> CtImagePng::get_state()
{
    return std::shared_ptr<CtAnchoredWidgetState>(new CtAnchoredWidgetState_ImagePng{this});
}

void CtImagePng::update_label_widget()
{
    if (!_link.empty()) {
        _labelWidget.set_markup("<b><small>▲</small></b>");
        _labelWidget.show();
        _frame.set_label_widget(_labelWidget);
    }
    else {
        _labelWidget.hide();
    }
}

#if GTKMM_MAJOR_VERSION < 4
bool CtImagePng::_on_button_press_event(GdkEventButton* event)
{
    _pCtMainWin->get_ct_actions()->curr_image_anchor = this;
    _pCtMainWin->get_ct_actions()->object_set_selection(this);
    if (1 == event->button || 2 == event->button) {
        if (event->type == GDK_2BUTTON_PRESS) {
            if (_pCtConfig->doubleClickLink and not _link.empty()) {
                _pCtMainWin->get_ct_actions()->link_clicked(_link, event->button == 2);
            }
            else {
                _pCtMainWin->get_ct_actions()->image_edit();
            }
        }
        else if (not _pCtConfig->doubleClickLink and not _link.empty()) {
            _pCtMainWin->get_ct_actions()->link_clicked(_link, event->button == 2);
        }
    }
    else if (3 == event->button) {
        _pCtMainWin->get_ct_menu().find_action("img_link_dismiss")->signal_set_visible->emit(!_link.empty());
        _pCtMainWin->get_ct_menu().get_popup_menu(CtMenu::POPUP_MENU_TYPE::Image)->popup_at_pointer((GdkEvent*)event);
    }
    return true; // do not propagate the event
}
#endif

CtImageAnchor::CtImageAnchor(CtMainWin* pCtMainWin,
                             const Glib::ustring& anchorName,
                             const CtAnchorExpCollState expCollState,
                             const int charOffset,
                             const std::string& justification)
 : CtImage{pCtMainWin,
           _get_stock_id_for_exp_coll_state(expCollState),
           pCtMainWin->get_ct_config()->anchorSize,
           charOffset,
           justification}
 , _anchorName{anchorName}
 , _expCollState{expCollState}
{
#if GTKMM_MAJOR_VERSION < 4
    signal_button_press_event().connect(sigc::mem_fun(*this, &CtImageAnchor::_on_button_press_event), false);
#endif
}

/*static*/const char* CtImageAnchor::_get_stock_id_for_exp_coll_state(const CtAnchorExpCollState expCollState)
{
    if (CtAnchorExpCollState::None == expCollState) return "ct_anchor";
    if (CtAnchorExpCollState::Collapsed == expCollState) return "ct_arrow-left";
    return "ct_arrow-down";
}

void CtImageAnchor::_set_exp_coll_state(const CtAnchorExpCollState expCollState)
{
    if (expCollState != _expCollState) {
        _expCollState = expCollState;
        const char* stockImage = _get_stock_id_for_exp_coll_state(expCollState);
        #if GTKMM_MAJOR_VERSION < 4
        _rPixbuf = _pCtMainWin->get_icon_theme()->load_icon(stockImage, _pCtMainWin->get_ct_config()->anchorSize);
        #else
        try {
            _rPixbuf = Gdk::Pixbuf::create_from_resource(std::string{"/icons/"} + stockImage + ".svg",
                _pCtMainWin->get_ct_config()->anchorSize, _pCtMainWin->get_ct_config()->anchorSize, false);
        } catch (...) {
            _rPixbuf.reset();
        }
        #endif
        _image.set(_rPixbuf);
    }
}

void CtImageAnchor::to_xml(xmlpp::Element* p_node_parent, const int offset_adjustment, CtStorageCache*, const std::string&/*multifile_dir*/)
{
    xmlpp::Element* p_image_node = p_node_parent->add_child("encoded_png");
    p_image_node->set_attribute("char_offset", std::to_string(_charOffset+offset_adjustment));
    p_image_node->set_attribute(CtConst::TAG_JUSTIFICATION, _justification);
    p_image_node->set_attribute("anchor", _anchorName);
    if (CtAnchorExpCollState::Collapsed == _expCollState) {
        p_image_node->set_attribute("state", "coll");
    }
}

bool CtImageAnchor::to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache*)
{
    bool retVal{true};
    sqlite3_stmt *p_stmt;
    if (sqlite3_prepare_v2(pDb, CtStorageSqlite::TABLE_IMAGE_INSERT, -1, &p_stmt, nullptr) != SQLITE_OK) {
        spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_PREPV2, sqlite3_errmsg(pDb));
        retVal = false;
    }
    else {
        const std::string anchor_name = _anchorName;
        sqlite3_bind_int64(p_stmt, 1, node_id);
        sqlite3_bind_int64(p_stmt, 2, _charOffset+offset_adjustment);
        sqlite3_bind_text(p_stmt, 3, _justification.c_str(), _justification.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 4, anchor_name.c_str(), anchor_name.size(), SQLITE_STATIC);
        sqlite3_bind_blob(p_stmt, 5, nullptr, 0, SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 6, "", -1, SQLITE_STATIC); // filename
        if (CtAnchorExpCollState::Collapsed == _expCollState) {
            sqlite3_bind_text(p_stmt, 7, "state:coll", 10, SQLITE_STATIC); // link field used in anchors for else
        }
        else {
            sqlite3_bind_text(p_stmt, 7, "", -1, SQLITE_STATIC); // link
        }
        sqlite3_bind_int64(p_stmt, 8, 0); // time
        if (sqlite3_step(p_stmt) != SQLITE_DONE) {
            spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_STEP, sqlite3_errmsg(pDb));
            retVal = false;
        }
        sqlite3_finalize(p_stmt);
    }
    return retVal;
}

std::shared_ptr<CtAnchoredWidgetState> CtImageAnchor::get_state()
{
    return std::shared_ptr<CtAnchoredWidgetState>(new CtAnchoredWidgetState_Anchor{this});
}

void CtImageAnchor::toggle_exp_coll_state()
{
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = _pCtMainWin->curr_buffer();
    Gtk::TextIter textIterAnchor = pTextBuffer->get_iter_at_child_anchor(getTextChildAnchor());
    const Glib::ustring& anchorName = get_anchor_name();
    const int headerNum = CtStrUtil::is_header_anchor_name(anchorName);
    if (0 == headerNum) {
        spdlog::warn("!! unexp {} expCollState {}", anchorName.c_str(), CtAnchorExpCollState::Collapsed == _expCollState ? "coll" : "exp");
    }
    else {
        const std::string tagPropVal{"h" + std::to_string(headerNum)};
        const std::string tagNameH = _pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_SCALE, tagPropVal);
        const std::string tagNameInvis = _pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_INVISIBLE, tagPropVal);
        Glib::RefPtr<Gtk::TextTag> pTextTagH = _pCtMainWin->get_text_tag_table()->lookup(tagNameH);
        if (CtAnchorExpCollState::Expanded == _expCollState) {
            spdlog::debug("exp2coll {}", headerNum);
            (void)textIterAnchor.forward_to_line_end();
            (void)textIterAnchor.forward_char();
            Gtk::TextIter textIterEnd{textIterAnchor};
            (void)textIterEnd.forward_to_tag_toggle(pTextTagH);
            // we need to check if a lower header type is in the way / we don't want to include that in the collapsing section
            for (int hTmp = headerNum - 1; hTmp > 0; --hTmp) {
                const std::string tagPropValTmp{"h" + std::to_string(hTmp)};
                const std::string tagNameHTmp = _pCtMainWin->get_text_tag_name_exist_or_create(CtConst::TAG_SCALE, tagPropValTmp);
                Glib::RefPtr<Gtk::TextTag> pTextTagHTmp = _pCtMainWin->get_text_tag_table()->lookup(tagNameHTmp);
                Gtk::TextIter textIterEndTmp{textIterAnchor};
                (void)textIterEndTmp.forward_to_tag_toggle(pTextTagHTmp);
                if (textIterEndTmp.get_offset() < textIterEnd.get_offset()) {
                    textIterEnd = textIterEndTmp;
                }
            }
            //(void)textIterEnd.backward_char();
            //spdlog::debug("'{}'", pTextBuffer->get_text(textIterAnchor, textIterEnd).c_str());
            pTextBuffer->apply_tag_by_name(tagNameInvis, textIterAnchor, textIterEnd);
            _set_exp_coll_state(CtAnchorExpCollState::Collapsed);
            std::list<CtAnchoredWidget*> anchoredWidgets = _pCtMainWin->curr_tree_iter().get_anchored_widgets(
                textIterAnchor.get_offset(), textIterEnd.get_offset());
            for (CtAnchoredWidget* pCtAnchoredWidget : anchoredWidgets) {
                pCtAnchoredWidget->set_hidden(true);
            }
        }
        else {
            spdlog::debug("coll2exp {}", headerNum);
            Glib::RefPtr<Gtk::TextTag> pTextTagInvis = _pCtMainWin->get_text_tag_table()->lookup(tagNameInvis);
            (void)textIterAnchor.forward_to_tag_toggle(pTextTagInvis);
            Gtk::TextIter textIterEnd{textIterAnchor};
            (void)textIterEnd.forward_to_tag_toggle(pTextTagInvis);
            pTextBuffer->remove_tag_by_name(tagNameInvis, textIterAnchor, textIterEnd);
            _set_exp_coll_state(CtAnchorExpCollState::Expanded);
            std::list<CtAnchoredWidget*> anchoredWidgets = _pCtMainWin->curr_tree_iter().get_anchored_widgets(
                textIterAnchor.get_offset(), textIterEnd.get_offset());
            for (CtAnchoredWidget* pCtAnchoredWidget : anchoredWidgets) {
                pCtAnchoredWidget->set_hidden(false);
            }
        }
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, true/*new_machine_state*/);
    }
}

#if GTKMM_MAJOR_VERSION < 4
bool CtImageAnchor::_on_button_press_event(GdkEventButton* event)
{
    _pCtMainWin->get_ct_actions()->curr_anchor_anchor = this;
    _pCtMainWin->get_ct_actions()->object_set_selection(this);
    if (3 == event->button) {
        _pCtMainWin->get_ct_menu().get_popup_menu(CtMenu::POPUP_MENU_TYPE::Anchor)->popup_at_pointer((GdkEvent*)event);
    }
    else if (1 == event->button) {
        if (event->type == GDK_2BUTTON_PRESS) {
            _pCtMainWin->get_ct_actions()->anchor_edit();
        }
        else if (CtAnchorExpCollState::None != _expCollState) {
            toggle_exp_coll_state();
        }
    }
    return true; // do not propagate the event
}
#endif

/*static*/const int CtImageLatex::PrintZoom{4};
/*static*/const std::string CtImageLatex::LatexSpecialFilename{"__ct_special.tex"};
/*static*/const Glib::ustring CtImageLatex::LatexTextDefault{"\\documentclass{article}\n"
                                                             "\\pagestyle{empty}\n"
                                                             "\\usepackage{amsmath}\n"
                                                             "\\begin{document}\n"
                                                             "\\begin{align*}\n"
                                                             "f(x) &= x^2\\\\\n"
                                                             "g(x) &= \\frac{1}{x}\\\\\n"
                                                             "F(x) &= \\int^a_b \\frac{1}{3}x^3\n"
                                                             "\\end{align*}\n"
                                                             "\\end{document}"};
/*static*/bool CtImageLatex::_renderingBinariesTested{false};
/*static*/bool CtImageLatex::_renderingBinariesLatexOk{true};
/*static*/bool CtImageLatex::_renderingBinariesDviPngOk{true};

CtImageLatex::CtImageLatex(CtMainWin* pCtMainWin,
                           const Glib::ustring& latexText,
                           const int charOffset,
                           const std::string& justification,
                           const size_t uniqueId)
 : CtImage{pCtMainWin, _get_latex_image(pCtMainWin, latexText, uniqueId), charOffset, justification}
 , _latexText{latexText}
 , _uniqueId{uniqueId}
{
#if GTKMM_MAJOR_VERSION < 4
    signal_button_press_event().connect(sigc::mem_fun(*this, &CtImageLatex::_on_button_press_event), false);
#endif
    update_tooltip();
}

void CtImageLatex::to_xml(xmlpp::Element* p_node_parent, const int offset_adjustment, CtStorageCache*, const std::string&/*multifile_dir*/)
{
    xmlpp::Element* p_image_node = p_node_parent->add_child("encoded_png");
    p_image_node->set_attribute("char_offset", std::to_string(_charOffset+offset_adjustment));
    p_image_node->set_attribute(CtConst::TAG_JUSTIFICATION, _justification);
    p_image_node->set_attribute("filename", CtImageLatex::LatexSpecialFilename);
    p_image_node->add_child_text(_latexText);
}

bool CtImageLatex::to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache*)
{
    bool retVal{true};
    sqlite3_stmt *p_stmt;
    if (sqlite3_prepare_v2(pDb, CtStorageSqlite::TABLE_IMAGE_INSERT, -1, &p_stmt, nullptr) != SQLITE_OK) {
        spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_PREPV2, sqlite3_errmsg(pDb));
        retVal = false;
    }
    else {
        sqlite3_bind_int64(p_stmt, 1, node_id);
        sqlite3_bind_int64(p_stmt, 2, _charOffset+offset_adjustment);
        sqlite3_bind_text(p_stmt, 3, _justification.c_str(), _justification.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 4, "", -1, SQLITE_STATIC); // anchor
        sqlite3_bind_blob(p_stmt, 5, _latexText.c_str(), static_cast<int>(_latexText.bytes()), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 6, CtImageLatex::LatexSpecialFilename.c_str(), CtImageLatex::LatexSpecialFilename.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 7, "", -1, SQLITE_STATIC); // link
        sqlite3_bind_int64(p_stmt, 8, 0); // time
        if (sqlite3_step(p_stmt) != SQLITE_DONE) {
            spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_STEP, sqlite3_errmsg(pDb));
            retVal = false;
        }
        sqlite3_finalize(p_stmt);
    }
    return retVal;
}

std::shared_ptr<CtAnchoredWidgetState> CtImageLatex::get_state()
{
    return std::shared_ptr<CtAnchoredWidgetState>(new CtAnchoredWidgetState_Latex{this});
}

void CtImageLatex::update_tooltip()
{
    set_tooltip_text(_latexText);
}

#if defined(_WIN32)
#define CONSOLE_SILENCE_OUTPUT  " > nul"
#define CONSOLE_BIN_PREFIX      fs::get_latex_dvipng_console_bin_prefix()
#else // !_WIN32
#define CONSOLE_SILENCE_OUTPUT  " > /dev/null"
#if defined(_FLATPAK_BUILD)
#define CONSOLE_BIN_PREFIX      "cd /app/bin/.TinyTeX/bin/x86_64-linux && ./"
#elif defined(_SNAP_BUILD)
#define CONSOLE_BIN_PREFIX      "cd /snap/cherrytree/current/TinyTeX/bin/x86_64-linux && ./"
#else // !_FLATPAK_BUILD && !_SNAP_BUILD
#define CONSOLE_BIN_PREFIX      fs::get_latex_dvipng_console_bin_prefix()
#endif // !_FLATPAK_BUILD
#endif // !_WIN32

static const char* get_latex_bin_cmd()
{
    auto _get_latex_bin_cmd = []()->const char*{
#if defined(_WIN32)
        const std::string latexBin = CONSOLE_BIN_PREFIX[0]
                                   ? (fs::path{CONSOLE_BIN_PREFIX} / "latex.exe").string()
                                   : "latex.exe";
        return g_strdup_printf("\"%s\"", latexBin.c_str());
#else /* !_WIN32 */
        return g_strdup_printf("%slatex", CONSOLE_BIN_PREFIX);
#endif /* !_WIN32 */
    };
    static const char* latex_bin_cmd = _get_latex_bin_cmd();
    return latex_bin_cmd;
}

static const char* get_dvipng_bin_cmd()
{
    auto _get_dvipng_bin_cmd = []()->const char*{
#if defined(_WIN32)
        return CONSOLE_BIN_PREFIX[0] ? g_strdup(".\\dvipng.exe") : g_strdup("dvipng.exe");
#else /* !_WIN32 */
        return g_strdup_printf("%sdvipng", CONSOLE_BIN_PREFIX);
#endif /* !_WIN32 */
    };
    static const char* dvipng_bin_cmd = _get_dvipng_bin_cmd();
    return dvipng_bin_cmd;
}

/*static*/bool CtImageLatex::isLatexTextSafe(const Glib::ustring& latexText)
{
    // https://github.com/giuspen/cherrytree/issues/2846
    // Block LaTeX commands that allow arbitrary file-system reads/writes.
    // The -safer flag passed to latex is not reliable across all TeX distributions;
    // this in-process check is also not a substitute for an OS-level sandbox.
    // Macro expansion can construct blocked commands, so expansion primitives and
    // file-I/O primitives must be rejected as well as their literal command names.

    // Commands that are always dangerous in this context:
    //   \verbatiminput  - reads a file verbatim (verbatim package)
    //   \VerbatimInput  - reads a file verbatim (fancyvrb package)
    //   \lstinputlisting - reads a file (listings package)
    //   \CatchFileDef   - reads a file into a macro (catchfile package)
    //   \openin         - TeX primitive: opens a file handle for reading
    //   \openout        - TeX primitive: opens a file handle for writing
    static const std::regex re_blocked{
        R"(\\(?:verbatiminput|VerbatimInput|BVerbatimInput|LVerbatimInput|lstinputlisting|CatchFileDef|openin|openout|closein|closeout|newread|newwrite|read|readline|write|immediate|csname|endcsname|expandafter|noexpand|lowercase|uppercase|catcode|makeatletter|makeatother|let|def|gdef|xdef|edef|meaning|scantokens|ExplSyntaxOn|ProvidesExplFile|ProvidesExplPackage|ProvidesExplClass|file_input|import|subimport|inputfrom|subinputfrom|includefrom|subincludefrom|pdffiledump|directlua|@@input|@@include)(?![A-Za-z]))"
    };

    // \input and \include accept both braced and unbraced filenames.
    static const std::regex re_input_blocked{
        R"(\\(?:input|include|InputIfFileExists)(?![A-Za-z]))"
    };

    // \begin{input}{...} invokes \input without a literal \input token.
    static const std::regex re_env_blocked{
        R"(\\begin\s*\{\s*(?:input|include|InputIfFileExists|verbatiminput|VerbatimInput|BVerbatimInput|LVerbatimInput|lstinputlisting|import|subimport|inputfrom|subinputfrom|includefrom|subincludefrom)\s*\})"
    };

    const std::string text{latexText};
    if (text.find("^^") != std::string::npos) {
        spdlog::warn("LaTeX content blocked: contains TeX character notation");
        return false;
    }
    if (std::regex_search(text, re_blocked)) {
        spdlog::warn("LaTeX content blocked: contains dangerous file I/O command");
        return false;
    }
    if (std::regex_search(text, re_input_blocked)) {
        spdlog::warn("LaTeX content blocked: file input/include command");
        return false;
    }
    if (std::regex_search(text, re_env_blocked)) {
        spdlog::warn("LaTeX content blocked: file input/include environment");
        return false;
    }
    return true;
}

static Glib::RefPtr<Gdk::Pixbuf> _load_stock_pixbuf(CtMainWin* pCtMainWin, const char* stockIcon, int size)
{
#if GTKMM_MAJOR_VERSION < 4
    return pCtMainWin->get_icon_theme()->load_icon(stockIcon, size);
#else
    (void)pCtMainWin;
    try {
        return Gdk::Pixbuf::create_from_resource(std::string{"/icons/"} + stockIcon + ".svg", size, size, false);
    }
    catch (...) {
        return Glib::RefPtr<Gdk::Pixbuf>{};
    }
#endif
}

/*static*/Glib::RefPtr<Gdk::Pixbuf> CtImageLatex::_get_latex_image(CtMainWin* pCtMainWin, const Glib::ustring& latexText, const size_t uniqueId, const int zoom)
{
    CtImageLatex::ensureRenderingBinariesTested();
    if (not _renderingBinariesLatexOk or not _renderingBinariesDviPngOk) {
        // fallback
        return _load_stock_pixbuf(pCtMainWin, "ct_warning", 48);
    }
    if (not isLatexTextSafe(latexText)) {
        // blocked: dangerous file I/O commands detected
        return _load_stock_pixbuf(pCtMainWin, "ct_warning", 48);
    }
    const fs::path filename = std::to_string(uniqueId) +
                              CtConst::CHAR_MINUS + std::to_string(getpid()) +
                              CtConst::CHAR_MINUS + std::to_string(zoom) +
                              CtConst::CHAR_MINUS + CtImageLatex::LatexSpecialFilename;
    const fs::path tmp_filepath_tex = pCtMainWin->get_ct_tmp()->getHiddenFilePath(filename);
    Glib::file_set_contents(tmp_filepath_tex.string(), latexText);
    const fs::path tmp_dirpath = tmp_filepath_tex.parent_path();
    const fs::path tex_basename = tmp_filepath_tex.filename();
    // https://github.com/giuspen/cherrytree/issues/2846
    // Enforce TeX-level file access restrictions even if macro-based regex filtering is bypassed.
    // openin_any/openout_any are set to paranoid mode and shell escape is disabled.
    std::string cmd;
    bool success = false;
#ifdef _WIN32
    const fs::path latexBinDir{CONSOLE_BIN_PREFIX};
    const std::string texFormatsArg = CONSOLE_BIN_PREFIX[0]
                                    ? fmt::format(" --cnf-line=TEXFORMATS=\"{}\"", latexBinDir.string())
                                    : "";
    cmd = fmt::format("{} --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p{} -output-directory=. {}"
                      , get_latex_bin_cmd(), texFormatsArg, tex_basename.c_str());
    success = CtMiscUtil::system_cmd(cmd.c_str(), tmp_dirpath.c_str());
#else /* !_WIN32 */
    const std::string latex_bin_cmd = get_latex_bin_cmd();
    if (latex_bin_cmd.find("&&") == std::string::npos) {
        g_autofree gchar* quoted_tmp_dir = g_shell_quote(tmp_dirpath.c_str());
        g_autofree gchar* quoted_tex_basename = g_shell_quote(tex_basename.c_str());
        cmd = fmt::format("cd {} && {} --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. {}"
                          CONSOLE_SILENCE_OUTPUT
                          , quoted_tmp_dir, latex_bin_cmd.c_str(), quoted_tex_basename);
        success = CtMiscUtil::system_cmd(cmd.c_str(), "");
    }
    else {
        // Package builds with bundled TinyTeX need explicit execution from the tmp dir,
        // otherwise openin/openout paranoid mode denies access to the source file in /tmp.
    #if defined(_FLATPAK_BUILD)
        const fs::path latex_exe{ "/app/bin/.TinyTeX/bin/x86_64-linux/latex" };
        g_autofree gchar* quoted_tmp_dir = g_shell_quote(tmp_dirpath.c_str());
        g_autofree gchar* quoted_tex_basename = g_shell_quote(tex_basename.c_str());
        g_autofree gchar* quoted_latex_exe = g_shell_quote(latex_exe.c_str());
        cmd = fmt::format("cd {} && {} --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. {}"
                          CONSOLE_SILENCE_OUTPUT
                          , quoted_tmp_dir, quoted_latex_exe, quoted_tex_basename);
        success = CtMiscUtil::system_cmd(cmd.c_str(), "");
    #elif defined(_SNAP_BUILD)
        const fs::path latex_exe{ "/snap/cherrytree/current/TinyTeX/bin/x86_64-linux/latex" };
        g_autofree gchar* quoted_tmp_dir = g_shell_quote(tmp_dirpath.c_str());
        g_autofree gchar* quoted_tex_basename = g_shell_quote(tex_basename.c_str());
        g_autofree gchar* quoted_latex_exe = g_shell_quote(latex_exe.c_str());
        cmd = fmt::format("cd {} && {} --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. {}"
                          CONSOLE_SILENCE_OUTPUT
                          , quoted_tmp_dir, quoted_latex_exe, quoted_tex_basename);
        success = CtMiscUtil::system_cmd(cmd.c_str(), "");
    #else
        // Portable/package builds may prepend a command chain (for example AppImage: "cd ... && ./latex").
        // Extract the bundled latex executable path and run it from the temp directory.
        static const std::string chain_prefix{"cd "};
        static const std::string chain_suffix{" && ./latex"};
        if (str::startswith(latex_bin_cmd, chain_prefix) and str::endswith(latex_bin_cmd, chain_suffix)) {
            const std::string bin_dir = latex_bin_cmd.substr(chain_prefix.size(), latex_bin_cmd.size() - chain_prefix.size() - chain_suffix.size());
            const fs::path latex_exe = fs::path{bin_dir} / "latex";
            g_autofree gchar* quoted_tmp_dir = g_shell_quote(tmp_dirpath.c_str());
            g_autofree gchar* quoted_tex_basename = g_shell_quote(tex_basename.c_str());
            g_autofree gchar* quoted_latex_exe = g_shell_quote(latex_exe.c_str());
            cmd = fmt::format("cd {} && {} --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. {}"
                              CONSOLE_SILENCE_OUTPUT
                              , quoted_tmp_dir, quoted_latex_exe, quoted_tex_basename);
            success = CtMiscUtil::system_cmd(cmd.c_str(), "");
        }
        else {
            // Fallback for unexpected command formats.
            cmd = fmt::format("{} --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory={} {}"
                              CONSOLE_SILENCE_OUTPUT
                              , latex_bin_cmd.c_str(), tmp_dirpath.c_str(), tmp_filepath_tex.c_str());
            success = CtMiscUtil::system_cmd(cmd.c_str(), CONSOLE_BIN_PREFIX);
        }
#endif
    }
#endif /* _WIN32 */
    std::string tmp_filepath_noext = tmp_filepath_tex.string();
    tmp_filepath_noext = tmp_filepath_noext.substr(0, tmp_filepath_noext.size() - 3);
    const fs::path tmp_filepath_dvi = tmp_filepath_noext + "dvi";
    if (not success or not fs::is_regular_file(tmp_filepath_dvi)) {
        if (success) spdlog::debug("!! cmd '{}' ok but missing {}", cmd, tmp_filepath_dvi.c_str());
        // fallback
        return _load_stock_pixbuf(pCtMainWin, "ct_bug", 48);
    }
    const fs::path tmp_filepath_png = tmp_filepath_noext + "png";
    const int latexSizeDpi = zoom * pCtMainWin->get_ct_config()->latexSizeDpi;
    cmd = fmt::format("{} -q -T tight -D {} {} -o {}"
#ifndef _WIN32
                      CONSOLE_SILENCE_OUTPUT
#endif /* !_WIN32 */
                      , get_dvipng_bin_cmd(), latexSizeDpi, tmp_filepath_dvi.c_str(), tmp_filepath_png.c_str());
    success = CtMiscUtil::system_cmd(cmd.c_str(), CONSOLE_BIN_PREFIX);
    if (not success or not fs::is_regular_file(tmp_filepath_png)) {
        if (success) spdlog::debug("!! cmd '{}' ok but missing {}", cmd, tmp_filepath_png.c_str());
        _renderingBinariesDviPngOk = false;
        // fallback
        return _load_stock_pixbuf(pCtMainWin, "ct_warning", 48);
    }
    Glib::RefPtr<Gdk::Pixbuf> rPixbuf;
    try {
        rPixbuf = Gdk::Pixbuf::create_from_file(tmp_filepath_png.c_str());
        return rPixbuf;
    }
    catch (Glib::Error& error) {
        spdlog::error("{} {}", __FUNCTION__, std::string(error.what()));
    }
    // fallback
    return _load_stock_pixbuf(pCtMainWin, "ct_warning", 48);
}

/*static*/void CtImageLatex::ensureRenderingBinariesTested()
{
    if (_renderingBinariesTested) {
        return;
    }
    _renderingBinariesTested = true;
    _renderingBinariesLatexOk = CtMiscUtil::system_cmd(fmt::format("{} --version"
#ifndef _WIN32
                                                                   CONSOLE_SILENCE_OUTPUT
#endif /* !_WIN32 */
                                                                   , get_latex_bin_cmd()).c_str(), CONSOLE_BIN_PREFIX);
    _renderingBinariesDviPngOk = CtMiscUtil::system_cmd(fmt::format("{} --version"
#ifndef _WIN32
                                                                   CONSOLE_SILENCE_OUTPUT
#endif /* !_WIN32 */
                                                                   , get_dvipng_bin_cmd()).c_str(), CONSOLE_BIN_PREFIX);
}

/*static*/Glib::ustring CtImageLatex::getRenderingErrorMessage(const Glib::ustring* pLatexText)
{
    if (pLatexText and not isLatexTextSafe(*pLatexText)) {
        return Glib::ustring{"<b><span foreground=\"red\">"} +
               _("LaTeX rendering was blocked for security reasons") +
               Glib::ustring{"</span></b>\n"} +
               Glib::ustring{"* "} +
               _("The source contains file I/O commands that can access local files") +
               Glib::ustring{"\n* "} +
               _("Remove commands such as \\verbatiminput, \\openin, \\openout and unsafe \\input/\\include paths") +
               Glib::ustring{"\n"};
    }
    if (not _renderingBinariesLatexOk and not _renderingBinariesDviPngOk) {
        return Glib::ustring{"<b><span foreground=\"red\">"} + _("Could not access the executables 'latex' and 'dvipng'") + Glib::ustring{"</span></b>\n"} +
               Glib::ustring{"* "} + _("For example, on Ubuntu the packages to install are:") +
               Glib::ustring{"\n  <tt>$sudo apt install texlive-latex-base</tt>\n  <tt>$sudo apt install dvipng</tt>\n"} +
               Glib::ustring{"* "} + _("For example, on macOS the packages to install are:") +
               Glib::ustring{"\n  <tt>$brew install --cask basictex</tt>\n  <tt>$sudo tlmgr update --self</tt>\n  <tt>$sudo tlmgr install dvipng</tt>\n"};
    }
    if (not _renderingBinariesLatexOk) {
        return Glib::ustring{"<b><span foreground=\"red\">"} + _("Could not access the executable 'latex'") + Glib::ustring{"</span></b>\n"} +
               Glib::ustring{"* "} + _("For example, on Ubuntu the packages to install are:") +
               Glib::ustring{"\n  <tt>$sudo apt install texlive-latex-base</tt>\n"} +
               Glib::ustring{"* "} + _("For example, on macOS the packages to install are:") +
               Glib::ustring{"\n  <tt>$brew install --cask basictex</tt>\n  <tt>$sudo tlmgr update --self</tt>\n  <tt>$sudo tlmgr install dvipng</tt>\n"};
    }
    if (not _renderingBinariesDviPngOk) {
        return Glib::ustring{"<b><span foreground=\"red\">"} + _("Could not access the executable 'dvipng'") + Glib::ustring{"</span></b>\n"} +
               Glib::ustring{"* "} + _("For example, on Ubuntu the packages to install are:") +
               Glib::ustring{"\n  <tt>$sudo apt install dvipng</tt>\n"} +
               Glib::ustring{"* "} + _("For example, on macOS the packages to install are:") +
               Glib::ustring{"\n  <tt>$brew install --cask basictex</tt>\n  <tt>$sudo tlmgr update --self</tt>\n  <tt>$sudo tlmgr install dvipng</tt>\n"};
    }
    return "";
}

#if GTKMM_MAJOR_VERSION < 4
bool CtImageLatex::_on_button_press_event(GdkEventButton* event)
{
    _pCtMainWin->get_ct_actions()->curr_latex_anchor = this;
    _pCtMainWin->get_ct_actions()->object_set_selection(this);
    if (event->button == 3) {
        _pCtMainWin->get_ct_menu().get_popup_menu(CtMenu::POPUP_MENU_TYPE::Latex)->popup_at_pointer((GdkEvent*)event);
    }
    else if (event->type == GDK_2BUTTON_PRESS) {
        _pCtMainWin->get_ct_actions()->latex_edit();
    }
    return true; // do not propagate the event
}
#endif

/*static*/size_t CtImageEmbFile::get_next_unique_id()
{
    static size_t next_unique_id{1};
    return next_unique_id++;
}

/*static*/fs::path CtImageEmbFile::sanitize_filename(const fs::path& fileName)
{
    std::string raw = fileName.string();
    if (raw.empty()) {
        return fs::path{"embedded_file"};
    }
    // Truncate at null byte if any
    auto null_pos = raw.find('\0');
    if (null_pos != std::string::npos) {
        raw = raw.substr(0, null_pos);
    }
    // Normalize backslashes to slashes so traversal prevention works across all OSes
    for (char& c : raw) {
        if (c == '\\') {
            c = '/';
        }
    }
    // Strip trailing slashes
    while (raw.size() > 1 && raw.back() == '/') {
        raw.pop_back();
    }
    // Extract basename
    std::string base = Glib::path_get_basename(raw);
    // If separator or colon remained in basename, strip up to last separator or colon
    auto sep_pos = base.find_last_of("/\\:");
    if (sep_pos != std::string::npos) {
        base = base.substr(sep_pos + 1);
    }
    // Disallow special tokens like ., .., ~, empty, or bare separators
    if (base.empty() || base == "." || base == ".." || base == "~"
        || base == "/" || base == "\\") {
        return fs::path{"embedded_file"};
    }
    return fs::path{base};
}

/*static*/bool CtImageEmbFile::is_safe_multifile_file(const fs::path& filePath, const fs::path& rootDir)
{
    if (filePath.empty() or rootDir.empty()) {
        return false;
    }

    const fs::path normalizedRoot = fs::canonical(rootDir, false);
    const fs::path normalizedFile = fs::canonical(filePath, false);
    const std::string relativePath = fs::relative(normalizedFile, normalizedRoot).string();
    if (relativePath.empty() or relativePath == ".." or str::startswith(relativePath, "../") or str::startswith(relativePath, "..\\")) {
        return false;
    }

    fs::path currentPath{normalizedFile};
    while (currentPath != normalizedRoot) {
        if (Glib::file_test(currentPath.string(), Glib::FILE_TEST_IS_SYMLINK)) {
            return false;
        }
        const fs::path parentPath = currentPath.parent_path();
        if (parentPath == currentPath) {
            return false;
        }
        currentPath = parentPath;
    }
    return fs::is_regular_file(normalizedFile);
}

CtImageEmbFile::CtImageEmbFile(CtMainWin* pCtMainWin,
                               const fs::path& fileName,
                               const std::string& rawBlob,
                               const time_t timeSeconds,
                               const int charOffset,
                               const std::string& justification,
                               const size_t uniqueId,
                               const fs::path& pathLastMultiFile)
 : CtImage{pCtMainWin, _get_file_icon(pCtMainWin, sanitize_filename(fileName)), charOffset, justification}
 , _fileName{sanitize_filename(fileName)}
 , _rawBlob{rawBlob}
 , _timeSeconds{timeSeconds}
 , _uniqueId{uniqueId}
 , _pathLastMultiFile{pathLastMultiFile}
{
#if GTKMM_MAJOR_VERSION < 4
    signal_button_press_event().connect(sigc::mem_fun(*this, &CtImageEmbFile::_on_button_press_event), false);
#endif
    update_tooltip();
    update_label_widget();
}

void CtImageEmbFile::_checkNonEmptyRawBlob(const char* multifile_dir)
{
    if (not _rawBlob.empty()) {
        return;
    }
    // an embedded file can potentially be empty, but if that is the case, we will check if a constant file name exists
    if (multifile_dir and multifile_dir[0]) {
        // the current data format is multifile, let's check in the current multifile directory
        const fs::path multifileRoot{multifile_dir};
        const fs::path embfilePath = multifileRoot / _fileName;
        if (is_safe_multifile_file(embfilePath, multifileRoot)) {
            _rawBlob = Glib::file_get_contents(embfilePath.string());
            spdlog::debug("{} FROM multifile constant {}", __FUNCTION__, embfilePath.c_str());
        }
        else {
            spdlog::warn("!! {} refusing to read missing or unsafe {}", __FUNCTION__, embfilePath.c_str());
            // let's check in the cleanup folder .before
            const fs::path embfileBeforePath = multifileRoot / ".before" / _fileName;
            if (is_safe_multifile_file(embfileBeforePath, multifileRoot)) {
                _rawBlob = Glib::file_get_contents(embfileBeforePath.string());
                spdlog::debug("{} FROM multifile before constant {}", __FUNCTION__, embfileBeforePath.c_str());
            }
            else {
                spdlog::warn("!! {} refusing to read missing or unsafe {}", __FUNCTION__, embfileBeforePath.c_str());
            }
        }
    }
    if (not _rawBlob.empty()) {
        return;
    }
    // let's check also if the embedded file was copied/moved and the original file is still in the old directory
    const fs::path& multifileDocumentRoot = _pCtMainWin->get_ct_storage()->get_file_path();
    if (not _pathLastMultiFile.empty()
        and fs::is_directory(multifileDocumentRoot)
        and is_safe_multifile_file(_pathLastMultiFile, multifileDocumentRoot)) {
        _rawBlob = Glib::file_get_contents(_pathLastMultiFile.string());
        spdlog::debug("{} FROM multifile constant last {}", __FUNCTION__, _pathLastMultiFile.string());
    }
    else if (not _pathLastMultiFile.empty()) {
        spdlog::warn("?? {} missing multifile constant last {}", __FUNCTION__, _pathLastMultiFile.c_str());
    }
}

void CtImageEmbFile::to_xml(xmlpp::Element* p_node_parent,
                            const int offset_adjustment,
                            CtStorageCache*,
                            const std::string& multifile_dir)
{
    xmlpp::Element* p_image_node = p_node_parent->add_child("encoded_png");
    p_image_node->set_attribute("char_offset", std::to_string(_charOffset+offset_adjustment));
    p_image_node->set_attribute(CtConst::TAG_JUSTIFICATION, _justification);
    p_image_node->set_attribute("filename", _fileName.string());
    p_image_node->set_attribute("time", std::to_string(_timeSeconds));
    if (multifile_dir.empty()) {
        // target is not multifile
        _checkNonEmptyRawBlob(nullptr/*multifile_dir*/);
        const std::string encodedBlob = Glib::Base64::encode(_rawBlob);
        p_image_node->add_child_text(encodedBlob);
    }
    else {
        // target is multifile
        if (_pCtMainWin->get_ct_config()->embfileMFNameOnDisk) {
            // save as multifile constant name on disk.
            // If _rawBlob is non-empty, the in-memory content is newer and must overwrite the on-disk file.
            const fs::path embfilePath = fs::path{multifile_dir} / _fileName;
            if (not fs::exists(embfilePath) or not _rawBlob.empty()) {
                _checkNonEmptyRawBlob(multifile_dir.c_str());
                Glib::file_set_contents(embfilePath.string(), _rawBlob);
                if (fs::exists(embfilePath)) {
                    spdlog::debug("{} written multifile constant name {}, cleared _rawBlob", __FUNCTION__, embfilePath.c_str());
                    _pathLastMultiFile = embfilePath;
                    _rawBlob.clear();
                }
                else {
                    spdlog::warn("!! {} multifile constant name {} could not write", __FUNCTION__, embfilePath.c_str());
                }
            }
        }
        else {
            // save as multifile with sha256 as name
            _checkNonEmptyRawBlob(multifile_dir.c_str());
            const std::string sha256sum = CtStorageMultiFile::save_blob(_rawBlob, multifile_dir, _fileName.extension());
            p_image_node->set_attribute("sha256sum", sha256sum);
        }
    }
}

bool CtImageEmbFile::to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache*)
{
    bool retVal{true};
    sqlite3_stmt *p_stmt;
    if (sqlite3_prepare_v2(pDb, CtStorageSqlite::TABLE_IMAGE_INSERT, -1, &p_stmt, nullptr) != SQLITE_OK) {
        spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_PREPV2, sqlite3_errmsg(pDb));
        retVal = false;
    }
    else {
        const std::string file_name = _fileName.string();
        sqlite3_bind_int64(p_stmt, 1, node_id);
        sqlite3_bind_int64(p_stmt, 2, _charOffset+offset_adjustment);
        sqlite3_bind_text(p_stmt, 3, _justification.c_str(), _justification.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 4, "", -1, SQLITE_STATIC); // anchor
        _checkNonEmptyRawBlob(nullptr/*multifile_dir*/);
        sqlite3_bind_blob(p_stmt, 5, _rawBlob.c_str(), _rawBlob.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 6, file_name.c_str(), file_name.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 7, "", -1, SQLITE_STATIC); // link
        sqlite3_bind_int64(p_stmt, 8, _timeSeconds);
        if (sqlite3_step(p_stmt) != SQLITE_DONE) {
            spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_STEP, sqlite3_errmsg(pDb));
            retVal = false;
        }
        sqlite3_finalize(p_stmt);
    }
    return retVal;
}

std::shared_ptr<CtAnchoredWidgetState> CtImageEmbFile::get_state()
{
    return std::shared_ptr<CtAnchoredWidgetState>(new CtAnchoredWidgetState_EmbFile{this});
}

void CtImageEmbFile::update_label_widget()
{
    if (_pCtMainWin->get_ct_config()->embfileShowFileName) {
        _labelWidget.set_markup("<b><small>"+str::xml_escape(_fileName.string())+"</small></b>");
        _labelWidget.show();
        _frame.set_label_widget(_labelWidget);
    }
    else {
        _labelWidget.hide();
    }
}

void CtImageEmbFile::update_tooltip()
{
    const size_t embfileBytes{_rawBlob.size()};
    if (embfileBytes > 0u) {
        const double embfileKbytes{static_cast<double>(embfileBytes)/1024};
        const double embfileMbytes{embfileKbytes/1024};
        char humanReadableSize[16];
        if (embfileMbytes > 1) {
            snprintf(humanReadableSize, 16, "%.1f MB", embfileMbytes);
        }
        else {
            snprintf(humanReadableSize, 16, "%.1f KB", embfileKbytes);
        }
        const Glib::DateTime dateTime{Glib::DateTime::create_now_local(static_cast<gint64>(_timeSeconds))};
        const Glib::ustring strDateTime = dateTime.format(_pCtMainWin->get_ct_config()->timestampFormat);
        char buffTooltip[128];
        snprintf(buffTooltip, 128, "%s\n%s (%zu Bytes)\n%s", _fileName.c_str(), humanReadableSize, embfileBytes, strDateTime.c_str());
        set_tooltip_text(buffTooltip);
    }
    else {
        set_tooltip_text(_fileName.string());
    }
}

/*static*/Glib::RefPtr<Gdk::Pixbuf> CtImageEmbFile::_get_file_icon(CtMainWin* pCtMainWin, const fs::path& fileName)
{
    Glib::RefPtr<Gdk::Pixbuf> result;
#ifndef _WIN32
    g_autofree gchar* ctype = g_content_type_guess(fileName.c_str(), NULL, 0, NULL);
    if (ctype && !g_content_type_is_unknown(ctype)) {
        if (GIcon* icon = g_content_type_get_icon(ctype)) { // Glib::wrap will unref object
#if GTKMM_MAJOR_VERSION >= 4
            auto icon_paintable = pCtMainWin->get_icon_theme()->lookup_icon(Glib::wrap(icon), pCtMainWin->get_ct_config()->embfileIconSize);
            if (icon_paintable) {
                auto icon_file = icon_paintable->get_file();
                if (icon_file) {
                    result = Gdk::Pixbuf::create_from_file(icon_file->get_path(), pCtMainWin->get_ct_config()->embfileIconSize, pCtMainWin->get_ct_config()->embfileIconSize);
                }
            }
#else
            Gtk::IconInfo info = pCtMainWin->get_icon_theme()->lookup_icon(Glib::wrap(icon), pCtMainWin->get_ct_config()->embfileIconSize, Gtk::ICON_LOOKUP_USE_BUILTIN);
            result = info.load_icon();
#endif
        }
    }
#else
    (void)pCtMainWin; // unused on Windows GTK4 path
    (void)fileName; // silence warning
#endif // _WIN32
    if (!result)
        #if GTKMM_MAJOR_VERSION < 4
        result = pCtMainWin->get_icon_theme()->load_icon("ct_file_icon", pCtMainWin->get_ct_config()->embfileIconSize);
        #else
        try {
            result = Gdk::Pixbuf::create_from_resource(std::string{"/icons/"} + "ct_file_icon.svg",
                                                       pCtMainWin->get_ct_config()->embfileIconSize,
                                                       pCtMainWin->get_ct_config()->embfileIconSize,
                                                       false);
        }
        catch (...) {
            result.reset();
        }
        #endif
    return result;
}

// Catches mouse buttons clicks upon files images
#if GTKMM_MAJOR_VERSION < 4
bool CtImageEmbFile::_on_button_press_event(GdkEventButton* event)
{
    _pCtMainWin->get_ct_actions()->curr_file_anchor = this;
    _pCtMainWin->get_ct_actions()->object_set_selection(this);
    if (event->button == 3) {
        _pCtMainWin->get_ct_menu().get_popup_menu(CtMenu::POPUP_MENU_TYPE::EmbFile)->popup_at_pointer((GdkEvent*)event);
    }
    else if (event->type == GDK_2BUTTON_PRESS) {
        _pCtMainWin->get_ct_actions()->embfile_open();
    }
    return true; // do not propagate the event
}
#endif

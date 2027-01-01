/*
 * ct_image.cc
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
#include "ct_image.h"
#include "ct_actions.h"
#include "ct_storage_sqlite.h"
#include "ct_logging.h"
#include "ct_storage_control.h"
#include "ct_storage_multifile.h"
#include <regex>
#include <sstream>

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
    _rOrigPixbuf = _rPixbuf;
    _rZoomBasePixbuf = _rPixbuf;

    _init_image();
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
    _rOrigPixbuf = _rPixbuf;
    _rZoomBasePixbuf = _rPixbuf;

    _init_image();
}

CtImage::CtImage(CtMainWin* pCtMainWin,
                 Glib::RefPtr<Gdk::Pixbuf> pixBuf,
                 const int charOffset,
                 const std::string& justification)
 : CtAnchoredWidget{pCtMainWin, charOffset, justification}
{
    _rPixbuf = pixBuf;
    _rOrigPixbuf = _rPixbuf;
    _rZoomBasePixbuf = _rPixbuf;

    _init_image();
}

void CtImage::_init_image()
{
    _update_image();
#if GTKMM_MAJOR_VERSION >= 4
    _frame.set_child(_image);
#else
    _frame.add(_image);
    show_all();
    // The window can be on, or move to, a screen with another scale
    auto f_onWindowScale = [this](){
        if (_image.get_scale_factor() != _drawnWindowScale) _update_image();
    };
    _image.property_scale_factor().signal_changed().connect(f_onWindowScale);
    _image.signal_map().connect(f_onWindowScale);
#endif
}

/*static*/Glib::RefPtr<Gdk::Pixbuf> CtImage::get_pixbuf_for_screen(Glib::RefPtr<Gdk::Pixbuf> rFullPixbuf,
                                                                   const int width,
                                                                   const int height,
                                                                   const int windowScale)
{
    if (not rFullPixbuf or windowScale <= 1 or width <= 0 or height <= 0 or
        (rFullPixbuf->get_width() <= width and rFullPixbuf->get_height() <= height))
    {
        return Glib::RefPtr<Gdk::Pixbuf>{};
    }
    const int pixelsWidth = width * windowScale;
    const int pixelsHeight = height * windowScale;
    // At a scale of 133% a capture has 1.33 pixels for each unit, GTK draws 2, and the desktop resizes
    // the window to 1.33: INTERP_TILES is what loses the least in the two steps
    const bool isEnlarged = pixelsWidth > rFullPixbuf->get_width() or pixelsHeight > rFullPixbuf->get_height();
    return rFullPixbuf->scale_simple(pixelsWidth, pixelsHeight, isEnlarged ? Gdk::INTERP_TILES : Gdk::INTERP_BILINEAR);
}

Glib::RefPtr<Gdk::Pixbuf> CtImage::get_export_pixbuf_full() const
{
    Glib::RefPtr<Gdk::Pixbuf> rShown = get_export_pixbuf();
    if (not rShown or not _rOrigPixbuf or
        (_rOrigPixbuf->get_width() <= rShown->get_width() and _rOrigPixbuf->get_height() <= rShown->get_height()))
    {
        return rShown;
    }
    const int maxWidth = 2 * rShown->get_width();
    const int maxHeight = 2 * rShown->get_height();
    if (_rOrigPixbuf->get_width() <= maxWidth and _rOrigPixbuf->get_height() <= maxHeight) {
        return _rOrigPixbuf;
    }
    return _rOrigPixbuf->scale_simple(maxWidth, maxHeight, Gdk::INTERP_BILINEAR);
}

void CtImage::_update_image()
{
#if GTKMM_MAJOR_VERSION < 4
    _drawnWindowScale = _image.get_scale_factor();
    if (_rPixbuf) {
        Glib::RefPtr<Gdk::Pixbuf> rScreenPixbuf = get_pixbuf_for_screen(
            _rOrigPixbuf, _rPixbuf->get_width(), _rPixbuf->get_height(), _drawnWindowScale);
        if (rScreenPixbuf) {
            cairo_surface_t* pSurface = gdk_cairo_surface_create_from_pixbuf(rScreenPixbuf->gobj(), _drawnWindowScale, nullptr);
            gtk_image_set_from_surface(_image.gobj(), pSurface);
            cairo_surface_destroy(pSurface);
            return;
        }
    }
#endif
    _image.set(_rPixbuf);
}

void CtImage::save(const fs::path& file_name, const Glib::ustring& type)
{
    _rPixbuf->save(file_name.string(), type);
}

void CtImage::set_display_size(int w, int h)
{
    if (_rOrigPixbuf and (w != _rOrigPixbuf->get_width() or h != _rOrigPixbuf->get_height())) {
        // A picture with a damaged size is shown in its own size
        constexpr gint64 MAX_PIXELS{200000000};
        const Glib::RefPtr<Gdk::Pixbuf> rScaled = w < 1 or h < 1 or static_cast<gint64>(w) * h > MAX_PIXELS ?
            Glib::RefPtr<Gdk::Pixbuf>{} : _rOrigPixbuf->scale_simple(w, h, Gdk::INTERP_BILINEAR);
        if (not rScaled) return;
        _rZoomBasePixbuf = rScaled;
        _rPixbuf = _rZoomBasePixbuf;
        _update_image();
    }
}

void CtImage::apply_zoom(double scaleFactor)
{
    if (not _rZoomBasePixbuf) return;
    if (std::abs(scaleFactor - 1.0) < 0.001) {
        _rPixbuf = _rZoomBasePixbuf;
    }
    else {
        const int w = std::max(1, (int)(_rZoomBasePixbuf->get_width() * scaleFactor));
        const int h = std::max(1, (int)(_rZoomBasePixbuf->get_height() * scaleFactor));
        // Scale from original full-res pixbuf when available for better quality
        const auto& source = _rOrigPixbuf ? _rOrigPixbuf : _rZoomBasePixbuf;
        _rPixbuf = source->scale_simple(w, h, Gdk::INTERP_BILINEAR);
    }
    _update_image();
}

void CtImagePng::_setup_overlay()
{
#if GTKMM_MAJOR_VERSION < 4
    _frame.remove();
    _overlay.add(_image);
    _highlightArea.set_halign(Gtk::ALIGN_FILL);
    _highlightArea.set_valign(Gtk::ALIGN_FILL);
    _overlay.add_overlay(_highlightArea);
    _overlay.set_overlay_pass_through(_highlightArea, true);
    _highlightArea.signal_draw().connect(sigc::mem_fun(*this, &CtImagePng::_on_overlay_draw));
    _highlightArea.set_no_show_all(true);
    _highlightArea.hide();
    _frame.add(_overlay);
    _overlay.show_all();
    _highlightArea.hide();
#endif
}

CtImagePng::CtImagePng(CtMainWin* pCtMainWin,
                       const std::string& rawBlob,
                       const Glib::ustring& link,
                       const int charOffset,
                       const std::string& justification)
 : CtImage{pCtMainWin, rawBlob, "image/png", charOffset, justification}
 , _link{link}
 , _rawBlobCache{rawBlob}
{
#if GTKMM_MAJOR_VERSION < 4
    signal_button_press_event().connect(sigc::mem_fun(*this, &CtImagePng::_on_button_press_event), false);
#endif
    _setup_overlay();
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
    _setup_overlay();
    update_label_widget();
}

const std::string& CtImagePng::get_raw_blob()
{
    if (_rawBlobCache.empty()) {
        g_autofree gchar* pBuffer{NULL};
        gsize buffer_size;
        const auto& source = _rOrigPixbuf ? _rOrigPixbuf : _rPixbuf;
        source->save_to_buffer(pBuffer, buffer_size, "png");
        _rawBlobCache.assign(pBuffer, buffer_size);
    }
    return _rawBlobCache;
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
    if (_tsCreation != 0) p_image_node->set_attribute("ts_creation", std::to_string(_tsCreation));
    if (_tsLastSave != 0) p_image_node->set_attribute("ts_lastsave", std::to_string(_tsLastSave));
    if (not _ocrText.empty()) p_image_node->set_attribute("ocr_text", _ocrText);
    if (not _ocrBoxes.empty()) p_image_node->set_attribute("ocr_boxes", _ocrBoxes);
    if (_rZoomBasePixbuf and _rOrigPixbuf and
        (_rZoomBasePixbuf->get_width() != _rOrigPixbuf->get_width() or
         _rZoomBasePixbuf->get_height() != _rOrigPixbuf->get_height()))
    {
        p_image_node->set_attribute("display_width", std::to_string(_rZoomBasePixbuf->get_width()));
        p_image_node->set_attribute("display_height", std::to_string(_rZoomBasePixbuf->get_height()));
    }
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

CtWidgetDesc CtImagePng::to_widget_desc(int charOffset)
{
    CtWidgetDesc desc(CtAnchWidgType::ImagePng);
    desc.setProperty("char_offset", std::to_string(charOffset));
    desc.setProperty(CtConst::TAG_JUSTIFICATION, _justification);
    desc.setProperty("link", _link);
    desc.setProperty("ts_creation", std::to_string(_tsCreation));
    desc.setProperty("ts_lastsave", std::to_string(_tsLastSave));
    if (_rZoomBasePixbuf and _rOrigPixbuf and
        (_rZoomBasePixbuf->get_width() != _rOrigPixbuf->get_width() or
         _rZoomBasePixbuf->get_height() != _rOrigPixbuf->get_height()))
    {
        desc.setProperty("display_width", std::to_string(_rZoomBasePixbuf->get_width()));
        desc.setProperty("display_height", std::to_string(_rZoomBasePixbuf->get_height()));
    }
    if (not _ocrText.empty()) desc.setProperty("ocr_text", _ocrText);
    if (not _ocrBoxes.empty()) desc.setProperty("ocr_boxes", _ocrBoxes);
    desc.contentData = Glib::Base64::encode(get_raw_blob());
    desc.setProperty("_content", desc.contentData);
    return desc;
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
        if (_rZoomBasePixbuf and _rOrigPixbuf and
            (_rZoomBasePixbuf->get_width() != _rOrigPixbuf->get_width() or
             _rZoomBasePixbuf->get_height() != _rOrigPixbuf->get_height()))
        {
            sqlite3_bind_int64(p_stmt, 9, _rZoomBasePixbuf->get_width());
            sqlite3_bind_int64(p_stmt, 10, _rZoomBasePixbuf->get_height());
        }
        else {
            sqlite3_bind_int64(p_stmt, 9, 0);
            sqlite3_bind_int64(p_stmt, 10, 0);
        }
        sqlite3_bind_int64(p_stmt, 11, _tsCreation);
        sqlite3_bind_int64(p_stmt, 12, _tsLastSave);
        sqlite3_bind_text(p_stmt, 13, _ocrText.c_str(), _ocrText.bytes(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 14, _ocrBoxes.c_str(), _ocrBoxes.size(), SQLITE_STATIC);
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
    // Command pattern uses XML snapshots instead of widget state objects
    return nullptr;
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

bool CtImagePng::_on_overlay_draw(const Cairo::RefPtr<Cairo::Context>& cr)
{
    if (_highlightRects.empty() or _ocrImgW <= 0 or _ocrImgH <= 0) return false;
    const int dispW = _image.get_allocated_width();
    const int dispH = _image.get_allocated_height();
    const double scaleX = static_cast<double>(dispW) / _ocrImgW;
    const double scaleY = static_cast<double>(dispH) / _ocrImgH;
    for (const auto& pts : _highlightRects) {
        cr->move_to(pts[0] * scaleX, pts[1] * scaleY);
        cr->line_to(pts[2] * scaleX, pts[3] * scaleY);
        cr->line_to(pts[4] * scaleX, pts[5] * scaleY);
        cr->line_to(pts[6] * scaleX, pts[7] * scaleY);
        cr->close_path();
        cr->set_source_rgba(1.0, 0.8, 0.0, 0.35);
        cr->fill_preserve();
        cr->set_source_rgba(1.0, 0.0, 0.0, 0.8);
        cr->set_line_width(2.0);
        cr->stroke();
    }
    return false;
}
#endif

void CtImagePng::highlight_ocr_match(int matchStart, int matchEnd)
{
    _highlightRects.clear();
    if (_ocrBoxes.empty()) return;
    std::istringstream ss(_ocrBoxes);
    std::string token;
    std::getline(ss, token, ';');
    {
        auto commaPos = token.find(',');
        if (commaPos == std::string::npos) return;
        _ocrImgW = std::stoi(token.substr(0, commaPos));
        _ocrImgH = std::stoi(token.substr(commaPos + 1));
    }
    while (std::getline(ss, token, ';')) {
        std::istringstream ts(token);
        std::string val;
        std::vector<int> nums;
        while (std::getline(ts, val, ',')) {
            nums.push_back(std::stoi(val));
        }
        if (nums.size() != 10) continue;
        int lineStart = nums[0], lineEnd = nums[1];
        if (matchStart < lineEnd and matchEnd > lineStart) {
            _highlightRects.push_back({
                static_cast<double>(nums[2]), static_cast<double>(nums[3]),
                static_cast<double>(nums[4]), static_cast<double>(nums[5]),
                static_cast<double>(nums[6]), static_cast<double>(nums[7]),
                static_cast<double>(nums[8]), static_cast<double>(nums[9])
            });
        }
    }
    if (not _highlightRects.empty()) {
        _highlightArea.show();
        _highlightArea.queue_draw();
    }
}

int CtImagePng::get_highlight_display_y() const
{
    if (_highlightRects.empty() or _ocrImgH <= 0) return -1;
    const int dispH = _image.get_allocated_height();
    if (dispH <= 0) return -1;
    const double scaleY = static_cast<double>(dispH) / _ocrImgH;
    const auto& pts = _highlightRects.front();
    return static_cast<int>((pts[1] + pts[3] + pts[5] + pts[7]) / 4.0 * scaleY);
}

void CtImagePng::clear_ocr_highlight()
{
    _highlightRects.clear();
    _highlightArea.hide();
}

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
    if (_tsCreation != 0) p_image_node->set_attribute("ts_creation", std::to_string(_tsCreation));
    if (_tsLastSave != 0) p_image_node->set_attribute("ts_lastsave", std::to_string(_tsLastSave));
}

CtWidgetDesc CtImageAnchor::to_widget_desc(int charOffset)
{
    CtWidgetDesc desc(CtAnchWidgType::ImageAnchor);
    desc.setProperty("char_offset", std::to_string(charOffset));
    desc.setProperty(CtConst::TAG_JUSTIFICATION, _justification);
    desc.setProperty("anchor", _anchorName);
    desc.setProperty("ts_creation", std::to_string(_tsCreation));
    desc.setProperty("ts_lastsave", std::to_string(_tsLastSave));
    if (CtAnchorExpCollState::Collapsed == _expCollState) {
        desc.setProperty("state", "coll");
    }
    return desc;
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
        sqlite3_bind_int64(p_stmt, 9, 0); // display_width
        sqlite3_bind_int64(p_stmt, 10, 0); // display_height
        sqlite3_bind_int64(p_stmt, 11, _tsCreation);
        sqlite3_bind_int64(p_stmt, 12, _tsLastSave);
        sqlite3_bind_text(p_stmt, 13, "", -1, SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 14, "", -1, SQLITE_STATIC);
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
    // Command pattern uses XML snapshots instead of widget state objects
    return nullptr;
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
    if (_tsCreation != 0) p_image_node->set_attribute("ts_creation", std::to_string(_tsCreation));
    if (_tsLastSave != 0) p_image_node->set_attribute("ts_lastsave", std::to_string(_tsLastSave));
    p_image_node->add_child_text(_latexText);
}

CtWidgetDesc CtImageLatex::to_widget_desc(int charOffset)
{
    CtWidgetDesc desc(CtAnchWidgType::ImageLatex);
    desc.setProperty("char_offset", std::to_string(charOffset));
    desc.setProperty(CtConst::TAG_JUSTIFICATION, _justification);
    desc.setProperty("filename", CtImageLatex::LatexSpecialFilename);
    desc.setProperty("ts_creation", std::to_string(_tsCreation));
    desc.setProperty("ts_lastsave", std::to_string(_tsLastSave));
    desc.contentData = _latexText.raw();
    desc.setProperty("_content", desc.contentData);
    return desc;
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
        sqlite3_bind_int64(p_stmt, 9, 0); // display_width
        sqlite3_bind_int64(p_stmt, 10, 0); // display_height
        sqlite3_bind_int64(p_stmt, 11, _tsCreation);
        sqlite3_bind_int64(p_stmt, 12, _tsLastSave);
        sqlite3_bind_text(p_stmt, 13, "", -1, SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 14, "", -1, SQLITE_STATIC);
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
    // Command pattern uses XML snapshots instead of widget state objects
    return nullptr;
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

#ifdef _WIN32
// The full path when the program has its own copy: a relative one starts from the folder CherryTree was started in
static const char* get_win_bin_cmd(const char* exeName)
{
    const std::string binPath = CONSOLE_BIN_PREFIX[0] ? (fs::path{CONSOLE_BIN_PREFIX} / exeName).string() : exeName;
    return g_strdup_printf("\"%s\"", binPath.c_str());
}
#endif /* _WIN32 */

static const char* get_latex_bin_cmd()
{
    auto _get_latex_bin_cmd = []()->const char*{
#if defined(_WIN32)
        return get_win_bin_cmd("latex.exe");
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
        return get_win_bin_cmd("dvipng.exe");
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
        R"(\\(?:verbatiminput|VerbatimInput|lstinputlisting|CatchFileDef|openin|openout|closein|closeout|newread|newwrite|read|readline|write|immediate|csname|endcsname|expandafter|noexpand|lowercase|uppercase|catcode|makeatletter|makeatother|let|def|gdef|xdef|edef|meaning|scantokens|@@input|@@include)\b)"
    };

    // \input and \include accept both braced and unbraced filenames.
    static const std::regex re_input_blocked{
        R"(\\(?:input|include|InputIfFileExists)\b)"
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
    return true;
}

/*static*/std::string CtImageLatex::getErrorFromLog(const std::string& latexLog)
{
    std::string error;
    std::istringstream stream{latexLog};
    for (std::string line; std::getline(stream, line);) {
        line = str::trim(line);
        if (error.empty()) {
            if (str::startswith(line, "! ")) error = line.substr(2);
        }
        else if (str::startswith(line, "l.")) {
            return error + " (" + line + ")"; // the line of the source
        }
    }
    return error;
}

/*static*/Glib::RefPtr<Gdk::Pixbuf> CtImageLatex::_get_latex_image(CtMainWin* pCtMainWin, const Glib::ustring& latexText, const size_t uniqueId, const int zoom)
{
    CtImageLatex::ensureRenderingBinariesTested();
    if (not _renderingBinariesLatexOk or not _renderingBinariesDviPngOk) {
        // fallback
        #if GTKMM_MAJOR_VERSION < 4
        return pCtMainWin->get_icon_theme()->load_icon("ct_warning", 48);
        #else
        return Glib::RefPtr<Gdk::Pixbuf>{};
        #endif
    }
    if (not isLatexTextSafe(latexText)) {
        // blocked: dangerous file I/O commands detected
        return pCtMainWin->get_icon_theme()->load_icon("ct_warning", 48);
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
                                    ? fmt::sprintf(" --cnf-line=TEXFORMATS=\"%s\"", latexBinDir.string())
                                    : "";
    cmd = fmt::sprintf("%s --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p%s -output-directory=. %s"
                       , get_latex_bin_cmd(), texFormatsArg, tex_basename.c_str());
    success = CtMiscUtil::system_cmd(cmd.c_str(), tmp_dirpath.c_str());
#else /* !_WIN32 */
    const std::string latex_bin_cmd = get_latex_bin_cmd();
    if (latex_bin_cmd.find("&&") == std::string::npos) {
        g_autofree gchar* quoted_tmp_dir = g_shell_quote(tmp_dirpath.c_str());
        g_autofree gchar* quoted_tex_basename = g_shell_quote(tex_basename.c_str());
        cmd = fmt::sprintf("cd %s && %s --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. %s"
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
        cmd = fmt::sprintf("cd %s && %s --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. %s"
                   CONSOLE_SILENCE_OUTPUT
                   , quoted_tmp_dir, quoted_latex_exe, quoted_tex_basename);
        success = CtMiscUtil::system_cmd(cmd.c_str(), "");
    #elif defined(_SNAP_BUILD)
        const fs::path latex_exe{ "/snap/cherrytree/current/TinyTeX/bin/x86_64-linux/latex" };
        g_autofree gchar* quoted_tmp_dir = g_shell_quote(tmp_dirpath.c_str());
        g_autofree gchar* quoted_tex_basename = g_shell_quote(tex_basename.c_str());
        g_autofree gchar* quoted_latex_exe = g_shell_quote(latex_exe.c_str());
        cmd = fmt::sprintf("cd %s && %s --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. %s"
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
            cmd = fmt::sprintf("cd %s && %s --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=. %s"
                               CONSOLE_SILENCE_OUTPUT
                               , quoted_tmp_dir, quoted_latex_exe, quoted_tex_basename);
            success = CtMiscUtil::system_cmd(cmd.c_str(), "");
        }
        else {
            // Fallback for unexpected command formats.
            cmd = fmt::sprintf("%s --interaction=batchmode -no-shell-escape --cnf-line=openin_any=p --cnf-line=openout_any=p -output-directory=%s %s"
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
        g_autofree gchar* pLatexLog{nullptr};
        if (g_file_get_contents((tmp_filepath_noext + "log").c_str(), &pLatexLog, nullptr, nullptr)) {
            const std::string error = getErrorFromLog(pLatexLog);
            // the errors other than a missing file have a part of the formula, which can be in a protected area
            if (not error.empty()) {
                const size_t end = error.find("' not found");
                spdlog::error("!! LaTeX: {}", std::string::npos == end ? "error in a formula" : error.substr(0, end + 11));
                spdlog::debug("!! LaTeX: {}", error);
            }
        }
        // fallback
        #if GTKMM_MAJOR_VERSION < 4
        return pCtMainWin->get_icon_theme()->load_icon("ct_bug", 48);
        #else
        return Glib::RefPtr<Gdk::Pixbuf>{};
        #endif
    }
    const fs::path tmp_filepath_png = tmp_filepath_noext + "png";
    const int latexSizeDpi = zoom * pCtMainWin->get_ct_config()->latexSizeDpi;
#ifdef _WIN32
    const std::string quoted_dvi = "\"" + tmp_filepath_dvi.string() + "\"";
    const std::string quoted_png = "\"" + tmp_filepath_png.string() + "\"";
#else /* !_WIN32 */
    const std::string quoted_dvi = Glib::shell_quote(tmp_filepath_dvi.string());
    const std::string quoted_png = Glib::shell_quote(tmp_filepath_png.string());
#endif /* !_WIN32 */
    cmd = fmt::sprintf("%s -q -T tight -D %d %s -o %s"
#ifndef _WIN32
                       CONSOLE_SILENCE_OUTPUT
#endif /* !_WIN32 */
                       , get_dvipng_bin_cmd(), latexSizeDpi, quoted_dvi, quoted_png);
    success = CtMiscUtil::system_cmd(cmd.c_str(), CONSOLE_BIN_PREFIX);
    if (not success or not fs::is_regular_file(tmp_filepath_png)) {
        if (success) spdlog::debug("!! cmd '{}' ok but missing {}", cmd, tmp_filepath_png.c_str());
        _renderingBinariesDviPngOk = false;
        // fallback
        #if GTKMM_MAJOR_VERSION < 4
        return pCtMainWin->get_icon_theme()->load_icon("ct_warning", 48);
        #else
        return Glib::RefPtr<Gdk::Pixbuf>{};
        #endif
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
    #if GTKMM_MAJOR_VERSION < 4
    return pCtMainWin->get_icon_theme()->load_icon("ct_warning", 48);
    #else
    return Glib::RefPtr<Gdk::Pixbuf>{};
    #endif
}

/*static*/void CtImageLatex::ensureRenderingBinariesTested()
{
    if (_renderingBinariesTested) {
        return;
    }
    _renderingBinariesTested = true;
    _renderingBinariesLatexOk = CtMiscUtil::system_cmd(fmt::sprintf("%s --version"
#ifndef _WIN32
                                                                    CONSOLE_SILENCE_OUTPUT
#endif /* !_WIN32 */
                                                                    , get_latex_bin_cmd()).c_str(), CONSOLE_BIN_PREFIX);
    _renderingBinariesDviPngOk = CtMiscUtil::system_cmd(fmt::sprintf("%s --version"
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
    if (_tsCreation != 0) p_image_node->set_attribute("ts_creation", std::to_string(_tsCreation));
    if (_tsLastSave != 0) p_image_node->set_attribute("ts_lastsave", std::to_string(_tsLastSave));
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

CtWidgetDesc CtImageEmbFile::to_widget_desc(int charOffset)
{
    CtWidgetDesc desc(CtAnchWidgType::ImageEmbFile);
    desc.setProperty("char_offset", std::to_string(charOffset));
    desc.setProperty(CtConst::TAG_JUSTIFICATION, _justification);
    desc.setProperty("filename", _fileName.string());
    desc.setProperty("time", std::to_string(_timeSeconds));
    desc.setProperty("ts_creation", std::to_string(_tsCreation));
    desc.setProperty("ts_lastsave", std::to_string(_tsLastSave));
    _checkNonEmptyRawBlob(nullptr/*multifile_dir*/);
    desc.contentData = Glib::Base64::encode(_rawBlob);
    desc.setProperty("_content", desc.contentData);
    return desc;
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
        sqlite3_bind_int64(p_stmt, 9, 0); // display_width
        sqlite3_bind_int64(p_stmt, 10, 0); // display_height
        sqlite3_bind_int64(p_stmt, 11, _tsCreation);
        sqlite3_bind_int64(p_stmt, 12, _tsLastSave);
        sqlite3_bind_text(p_stmt, 13, "", -1, SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 14, "", -1, SQLITE_STATIC);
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
    // Command pattern uses XML snapshots instead of widget state objects
    return nullptr;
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

// CtHorizLine

/*static*/const std::string CtHorizLine::SpecialFilename{"__ct_horiz_line"};

CtHorizLine::CtHorizLine(CtMainWin* pCtMainWin,
                         const int charOffset,
                         const std::string& justification)
 : CtAnchoredWidget{pCtMainWin, charOffset, justification}
{
    _drawArea.set_size_request(100, 14);
    _drawArea.signal_draw().connect(sigc::mem_fun(*this, &CtHorizLine::_on_draw));
    _frame.add(_drawArea);
    show_all();
}

bool CtHorizLine::_on_draw(const Cairo::RefPtr<Cairo::Context>& cr)
{
    const int width = _drawArea.get_allocated_width();
    const int height = _drawArea.get_allocated_height();
    auto styleCtx = _drawArea.get_style_context();
    Gdk::RGBA fgColor = styleCtx->get_color(Gtk::STATE_FLAG_NORMAL);
    cr->set_source_rgba(fgColor.get_red(), fgColor.get_green(), fgColor.get_blue(), 1.0);
    cr->set_line_width(2.0);
    const double y = height / 2.0;
    cr->move_to(0, y);
    cr->line_to(width, y);
    cr->stroke();
    return true;
}

void CtHorizLine::apply_width_height(const int parentTextWidth)
{
    if (parentTextWidth > 0) {
        _drawArea.set_size_request(parentTextWidth, 14);
    }
}

void CtHorizLine::to_xml(xmlpp::Element* p_node_parent, const int offset_adjustment, CtStorageCache*, const std::string&)
{
    xmlpp::Element* p_node = p_node_parent->add_child("encoded_png");
    p_node->set_attribute("char_offset", std::to_string(_charOffset + offset_adjustment));
    p_node->set_attribute(CtConst::TAG_JUSTIFICATION, _justification);
    p_node->set_attribute("filename", SpecialFilename);
    if (_tsCreation != 0) p_node->set_attribute("ts_creation", std::to_string(_tsCreation));
    if (_tsLastSave != 0) p_node->set_attribute("ts_lastsave", std::to_string(_tsLastSave));
}

CtWidgetDesc CtHorizLine::to_widget_desc(int charOffset)
{
    CtWidgetDesc desc(CtAnchWidgType::HorizLine);
    desc.setProperty("char_offset", std::to_string(charOffset));
    desc.setProperty(CtConst::TAG_JUSTIFICATION, _justification);
    desc.setProperty("filename", SpecialFilename);
    desc.setProperty("ts_creation", std::to_string(_tsCreation));
    desc.setProperty("ts_lastsave", std::to_string(_tsLastSave));
    return desc;
}

bool CtHorizLine::to_sqlite(sqlite3* pDb, const gint64 node_id, const int offset_adjustment, CtStorageCache*)
{
    bool retVal{true};
    sqlite3_stmt* p_stmt;
    if (sqlite3_prepare_v2(pDb, CtStorageSqlite::TABLE_IMAGE_INSERT, -1, &p_stmt, nullptr) != SQLITE_OK) {
        spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_PREPV2, sqlite3_errmsg(pDb));
        retVal = false;
    }
    else {
        sqlite3_bind_int64(p_stmt, 1, node_id);
        sqlite3_bind_int64(p_stmt, 2, _charOffset + offset_adjustment);
        sqlite3_bind_text(p_stmt, 3, _justification.c_str(), _justification.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 4, "", -1, SQLITE_STATIC); // anchor
        sqlite3_bind_blob(p_stmt, 5, nullptr, 0, SQLITE_STATIC); // blob
        sqlite3_bind_text(p_stmt, 6, SpecialFilename.c_str(), SpecialFilename.size(), SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 7, "", -1, SQLITE_STATIC); // link
        sqlite3_bind_int64(p_stmt, 8, 0); // time
        sqlite3_bind_int64(p_stmt, 9, 0); // display_width
        sqlite3_bind_int64(p_stmt, 10, 0); // display_height
        sqlite3_bind_int64(p_stmt, 11, _tsCreation);
        sqlite3_bind_int64(p_stmt, 12, _tsLastSave);
        sqlite3_bind_text(p_stmt, 13, "", -1, SQLITE_STATIC);
        sqlite3_bind_text(p_stmt, 14, "", -1, SQLITE_STATIC);
        if (sqlite3_step(p_stmt) != SQLITE_DONE) {
            spdlog::error("{}: {}", CtStorageSqlite::ERR_SQLITE_STEP, sqlite3_errmsg(pDb));
            retVal = false;
        }
        sqlite3_finalize(p_stmt);
    }
    return retVal;
}

std::shared_ptr<CtAnchoredWidgetState> CtHorizLine::get_state()
{
    return nullptr;
}

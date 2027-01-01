/*
 * ct_config.cc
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

#include <memory>
#include <gtkmm.h>
#include "ct_config.h"
#include "ct_misc_utils.h"
#include "ct_logging.h"
#include "ct_filesystem.h"

const fs::path CtConfig::ConfigFilename{"config.cfg"};
const fs::path CtConfig::PrintPageSetupFilename{"print.cfg"};
const fs::path CtConfig::LangFilename{"lang"};
const fs::path CtConfig::LogFilename{"log"};
const fs::path CtConfig::ConfigLanguageSpecsDirname{"language-specs"};
const fs::path CtConfig::ConfigStylesDirname{"styles"};
const fs::path CtConfig::ConfigIconsDirname{"icons"};
const fs::path CtConfig::UserStyleTemplate{"user-style.xml"};

/* This is the core instance which is unique and lives with the app */
CtConfig::CtConfig()
 : _configFilepath{fs::get_cherrytree_config_filepath()}
 , _configFilepathTmp{_configFilepath.string() + ".tmp"}
{
    _initLoadFromFileOk = _load_from_file();
    _ensure_user_styles_exist();
}

/* This is a temporary instance (used for e.g. import) */
CtConfig::CtConfig(const std::string filepath)
 : _configFilepath{filepath}
{
    _initLoadFromFileOk = _load_from_file();
}

/*static*/CtConfig* CtConfig::_pCtConfig{nullptr};
/*static*/std::mutex CtConfig::_getInstanceMutex;

/*static*/CtConfig* CtConfig::GetCtConfig()
{
    std::lock_guard<std::mutex> lock(_getInstanceMutex);
    if (not _pCtConfig) {
        _pCtConfig = new CtConfig{};
        if (_pCtConfig->objectNoSelOnClick < 0) {
            const std::string currDesktop = Glib::getenv("XDG_CURRENT_DESKTOP");
            spdlog::debug("currDesktop -> {}", currDesktop);
            _pCtConfig->objectNoSelOnClick = currDesktop == "KDE";
        }
    }
    return _pCtConfig;
}

void CtConfig::move_from_tmp()
{
    if (not _configFilepathTmp.string().empty() and fs::exists(_configFilepathTmp)) {
        if (not fs::move_file(_configFilepathTmp, _configFilepath)) {
            spdlog::error("{} -> {}", _configFilepathTmp.string(), _configFilepath.string());
        }
    }
}

bool CtConfig::_load_from_file()
{
    move_from_tmp();
    if (fs::exists(_configFilepath)) {
#if GTKMM_MAJOR_VERSION >= 4
        _uKeyFile = Glib::KeyFile::create();
#else
        _uKeyFile = std::make_unique<Glib::KeyFile>();
#endif
        try {
            _uKeyFile->load_from_file(_configFilepath.string());
        }
        catch (Glib::Error& error) {
            spdlog::error("CtConfig {}: {}", _configFilepath.string(), std::string(error.what()));
            return false;
        }
        _populate_data_from_keyfile();
        // Increment use-day counter if today is a new calendar day
        {
            auto now = std::time(nullptr);
            char dateBuf[11];
            std::strftime(dateBuf, sizeof(dateBuf), "%Y-%m-%d", std::localtime(&now));
            std::string today(dateBuf);
            if (today != timelineLastOpenDate) {
                timelineUseDay++;
                timelineLastOpenDate = today;
            }
        }
        // Always start at 100% zoom: restore each font to its reset (default) size
        if (rtResetFontSize > 0)
            rtFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(rtFont), rtResetFontSize);
        if (msResetFontSize > 0)
            monospaceFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(monospaceFont), msResetFontSize);
        if (ptResetFontSize > 0)
            ptFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(ptFont), ptResetFontSize);
        if (codeResetFontSize > 0)
            codeFont = CtFontUtil::get_font_str(CtFontUtil::get_font_family(codeFont), codeResetFontSize);

    #if GTKMM_MAJOR_VERSION >= 4
        _uKeyFile.reset();
    #else
        _uKeyFile.reset(nullptr);
    #endif
        spdlog::debug("{} parsed", _configFilepath.string());
        return true;
    }
    spdlog::warn("{} missing", _configFilepath.string());
    return false;
}

bool CtConfig::write_to_file(const std::string filepath/*= ""*/)
{
#if GTKMM_MAJOR_VERSION >= 4
    _uKeyFile = Glib::KeyFile::create();
#else
    _uKeyFile = std::make_unique<Glib::KeyFile>();
#endif
    _populate_keyfile_from_data();
    const bool writeSucceeded = _uKeyFile->save_to_file(filepath.empty() ? _configFilepathTmp.string() : filepath);
#if GTKMM_MAJOR_VERSION >= 4
    _uKeyFile.reset();
#else
    _uKeyFile.reset(nullptr);
#endif
    return writeSucceeded;
}

bool CtConfig::_populate_bool_from_keyfile(const gchar* key, bool* pTarget)
{
    bool gotIt{false};
    if (_uKeyFile->has_group(_currentGroup) && _uKeyFile->has_key(_currentGroup, key)) {
        try {
            *pTarget = _uKeyFile->get_boolean(_currentGroup, key);
            gotIt = true;
        }
        catch (Glib::KeyFileError& kferror) {
            if (kferror.code() == Glib::KeyFileError::Code::INVALID_VALUE) {
                // booleans from python ConfigParser
                Glib::ustring bool_str = _uKeyFile->get_value(_currentGroup, key);
                *pTarget = (bool_str == "True");
                gotIt = true;
            }
            else {
                _unexpected_keyfile_error(key, kferror);
            }
        }
    }
    return gotIt;
}

bool CtConfig::_populate_double_from_keyfile(const gchar* key, double* pTarget)
{
    bool gotIt{false};
    if (_uKeyFile->has_group(_currentGroup) && _uKeyFile->has_key(_currentGroup, key)) {
        try {
            *pTarget = _uKeyFile->get_double(_currentGroup, key);
            gotIt = true;
        }
        catch (Glib::KeyFileError& kferror) {
            _unexpected_keyfile_error(key, kferror);
        }
    }
    return gotIt;
}

void CtConfig::_populate_map_from_current_group(std::map<std::string, std::string> *p_map)
{
    if (_uKeyFile->has_group(_currentGroup)) {
        for (std::string key : _uKeyFile->get_keys(_currentGroup)) {
            (*p_map)[key] = _uKeyFile->get_value(_currentGroup, key);
        }
    }
}

void CtConfig::_populate_current_group_from_map(const std::map<std::string, std::string>& map)
{
    for (const auto& pair : map) {
        _uKeyFile->set_value(_currentGroup, pair.first, pair.second);
    }
}

void CtConfig::_unexpected_keyfile_error(const gchar* key, const Glib::KeyFileError& kferror)
{
#if defined(FMT_VERSION) && FMT_VERSION >= 100000
    spdlog::error("!! {} error code {} ", key, fmt::underlying(kferror.code()));
#else // FMT_VERSION < 10.0.0
    spdlog::error("!! {} error code {} ", key, kferror.code());
#endif // FMT_VERSION < 10.0.0
}

std::optional<std::string> CtConfig::get_original_of_rescued(const fs::path& filepath) const
{
    for (const auto& [rescued, original] : rescuedDocs) {
        if (filepath.string() == rescued or fs::is_same_file(filepath, rescued)) return original;
    }
    return std::nullopt;
}

void CtConfig::_populate_keyfile_from_data()
{
    // [state]
    _currentGroup = "state";
    if (rememberRecentDocs or reloadDocLast) {
        guint i{0};
        for (const fs::path& filepath : recentDocsFilepaths) {
            snprintf(_tempKey, _maxTempKeySize, "doc_%d", i);
            _uKeyFile->set_string(_currentGroup, _tempKey, filepath.string());
            const CtRecentDocsRestore::iterator mapIt = recentDocsRestore.find(filepath.string());
            if (mapIt != recentDocsRestore.end()) {
                snprintf(_tempKey, _maxTempKeySize, "expcol_%d", i);
                _uKeyFile->set_string(_currentGroup, _tempKey, mapIt->second.exp_coll_str);
                snprintf(_tempKey, _maxTempKeySize, "nodep_%d", i);
                _uKeyFile->set_string(_currentGroup, _tempKey, mapIt->second.node_path);
                snprintf(_tempKey, _maxTempKeySize, "curs_%d", i);
                _uKeyFile->set_integer(_currentGroup, _tempKey, mapIt->second.cursor_pos);
                snprintf(_tempKey, _maxTempKeySize, "vscr_%d", i);
                _uKeyFile->set_integer(_currentGroup, _tempKey, mapIt->second.v_adj_val);
            }
            if (not rememberRecentDocs) break;
            ++i;
        }
    }
    {
        guint i{0};
        for (const auto& [rescued, original] : rescuedDocs) {
            const bool isUntold = rescuedUntold.count(rescued) > 0;
            if ((not isUntold and not rememberRecentDocs and not reloadDocLast) or not fs::exists(rescued)) continue;
            const std::string num = std::to_string(i++);
            _uKeyFile->set_string(_currentGroup, "rescued_" + num, rescued);
            _uKeyFile->set_string(_currentGroup, "rescued_of_" + num, original);
            _uKeyFile->set_boolean(_currentGroup, "rescued_untold_" + num, isUntold);
        }
    }
    _uKeyFile->set_boolean(_currentGroup, "store_latest_searches", storeLatestSearches);
    if (storeLatestSearches) {
        guint i{0};
        for (const Glib::ustring& pattern : latestSearches) {
            snprintf(_tempKey, _maxTempKeySize, "search_%d", i);
            _uKeyFile->set_string(_currentGroup, _tempKey, pattern);
            ++i;
        }
    }
    if (storeLatestSearches) {
        guint i{0};
        for (const Glib::ustring& pattern : latestReplaces) {
            snprintf(_tempKey, _maxTempKeySize, "replace_%d", i);
            _uKeyFile->set_string(_currentGroup, _tempKey, pattern);
            ++i;
        }
    }
    _uKeyFile->set_boolean(_currentGroup, "toolbar_visible", toolbarVisible);
    _uKeyFile->set_boolean(_currentGroup, "statusbar_visible", statusbarVisible);
    _uKeyFile->set_boolean(_currentGroup, "tree_lines_visible", treeLinesVisible);
    _uKeyFile->set_boolean(_currentGroup, "win_is_maximized", winIsMaximised);
    _uKeyFile->set_integer(_currentGroup, "win_position_x", winRect[0]);
    _uKeyFile->set_integer(_currentGroup, "win_position_y", winRect[1]);
    _uKeyFile->set_integer(_currentGroup, "win_size_w", winRect[2]);
    _uKeyFile->set_integer(_currentGroup, "win_size_h", winRect[3]);
    _uKeyFile->set_integer(_currentGroup, "hpaned_pos", hpanedPos);
    _uKeyFile->set_integer(_currentGroup, "vpaned_pos", vpanedPos);
    _uKeyFile->set_boolean(_currentGroup, "tree_visible", treeVisible);
    _uKeyFile->set_boolean(_currentGroup, "vte_visible", vteVisible);
    _uKeyFile->set_boolean(_currentGroup, "menubar_visible", menubarVisible);
    _uKeyFile->set_boolean(_currentGroup, "timeline_panel_visible", timelinePanelVisible);
    _uKeyFile->set_integer(_currentGroup, "hpaned_right_pos", hpanedRightPos);
    _uKeyFile->set_string(_currentGroup, "pick_dir_import", pickDirImport);
    _uKeyFile->set_string(_currentGroup, "pick_dir_export", pickDirExport);
    _uKeyFile->set_string(_currentGroup, "pick_dir_file", pickDirFile);
    _uKeyFile->set_string(_currentGroup, "pick_dir_img", pickDirImg);
    _uKeyFile->set_string(_currentGroup, "pick_dir_csv", pickDirCsv);
    _uKeyFile->set_string(_currentGroup, "pick_dir_cbox", pickDirCbox);
    _uKeyFile->set_string(_currentGroup, "link_type", linkType);
    _uKeyFile->set_boolean(_currentGroup, "menubar_in_titlebar", menubarInTitlebar);
    _uKeyFile->set_boolean(_currentGroup, "show_node_name_header", showNodeNameHeader);
    _uKeyFile->set_boolean(_currentGroup, "show_node_name_label", showNodeNameLabel);
    _uKeyFile->set_integer(_currentGroup, "nodes_on_node_name_header", nodesOnNodeNameHeader);
    _uKeyFile->set_boolean(_currentGroup, "nodes_on_node_name_header_auto_size", nodesOnNodeNameHeaderAutoSize);
    _uKeyFile->set_boolean(_currentGroup, "nodes_on_node_name_header_fifo", nodesOnNodeNameHeaderFIFO);
    _uKeyFile->set_boolean(_currentGroup, "node_name_header_full_width", nodeNameHeaderFullWidth);
    _uKeyFile->set_boolean(_currentGroup, "timeline_enabled", timelineEnabled);
    _uKeyFile->set_integer(_currentGroup, "timeline_max_use_days", timelineMaxUseDays);
    _uKeyFile->set_integer(_currentGroup, "timeline_replay_cycles", timelineReplayCycles);
    _uKeyFile->set_string(_currentGroup, "timeline_highlight_color", timelineHighlightColor);
    _uKeyFile->set_boolean(_currentGroup, "timeline_show_icons", timelineShowIcons);
    _uKeyFile->set_boolean(_currentGroup, "timeline_show_visits", timelineShowVisits);
    _uKeyFile->set_integer(_currentGroup, "timeline_use_day", timelineUseDay);
    _uKeyFile->set_string(_currentGroup, "timeline_last_open_date", timelineLastOpenDate);
    _uKeyFile->set_boolean(_currentGroup, "agent_access_enabled", agentAccessEnabled);
    _uKeyFile->set_boolean(_currentGroup, "agent_confirm_deletions", agentConfirmDeletions);
    _uKeyFile->set_integer(_currentGroup, "max_matches_in_page", maxMatchesInPage);
    _uKeyFile->set_integer(_currentGroup, "toolbar_icon_size", toolbarIconSize);
    _uKeyFile->set_integer(_currentGroup, "search_multi_words", multipleWordsSearchType);
    if (not currColour_fg.empty()) _uKeyFile->set_string(_currentGroup, "fg", currColour_fg);
    if (not currColour_bg.empty()) _uKeyFile->set_string(_currentGroup, "bg", currColour_bg);
    if (not currColour_nn.empty()) _uKeyFile->set_string(_currentGroup, "nn", currColour_nn);
    if (not coloursUserPalette.empty()) {
        std::string colours_user;
        bool firstIteration{true};
        for (const Gdk::RGBA& colour : coloursUserPalette) {
            if (not firstIteration) colours_user += ":";
            else firstIteration = false;
            colours_user += CtRgbUtil::rgb_to_string_24(colour);
        }
        _uKeyFile->set_string(_currentGroup, "colours_user", colours_user);
    }

    // [tree]
    _currentGroup = "tree";
    _uKeyFile->set_integer(_currentGroup, "rest_exp_coll", static_cast<int>(restoreExpColl));
    _uKeyFile->set_boolean(_currentGroup, "nodes_bookm_exp", nodesBookmExp);
    _uKeyFile->set_string(_currentGroup, "nodes_icons", nodesIcons);
    _uKeyFile->set_boolean(_currentGroup, "aux_icon_hide", auxIconHide);
    _uKeyFile->set_integer(_currentGroup, "default_icon_text", defaultIconText);
    _uKeyFile->set_integer(_currentGroup, "last_icon_sel", lastIconSel);
    _uKeyFile->set_boolean(_currentGroup, "tree_right_side", treeRightSide);
    _uKeyFile->set_boolean(_currentGroup, "cherry_wrap_ena", cherryWrapEnabled);
    _uKeyFile->set_integer(_currentGroup, "cherry_wrap_width", cherryWrapWidth);
    _uKeyFile->set_boolean(_currentGroup, "tree_click_focus_text", treeClickFocusText);
    _uKeyFile->set_boolean(_currentGroup, "tree_click_expand", treeClickExpand);

    // [editor]
    _currentGroup = "editor";
    _uKeyFile->set_string(_currentGroup, "syntax_highlighting", syntaxHighlighting);
    _uKeyFile->set_string(_currentGroup, "auto_syn_highl", autoSynHighl);
    _uKeyFile->set_string(_currentGroup, "rt_style_scheme", rtStyleScheme);
    _uKeyFile->set_string(_currentGroup, "pt_style_scheme", ptStyleScheme);
    _uKeyFile->set_string(_currentGroup, "ta_style_scheme", taStyleScheme);
    _uKeyFile->set_string(_currentGroup, "co_style_scheme", coStyleScheme);
    _uKeyFile->set_boolean(_currentGroup, "enable_spell_check", enableSpellCheck);
    _uKeyFile->set_string(_currentGroup, "spell_check_lang", spellCheckLang);
    _uKeyFile->set_boolean(_currentGroup, "show_line_numbers", showLineNumbers);
    _uKeyFile->set_boolean(_currentGroup, "scroll_beyond_last_line", scrollBeyondLastLine);
    _uKeyFile->set_boolean(_currentGroup, "spaces_instead_tabs", spacesInsteadTabs);
    _uKeyFile->set_integer(_currentGroup, "cursor_blink", cursorBlink);
    _uKeyFile->set_integer(_currentGroup, "overlay_scroll", overlayScroll);
    _uKeyFile->set_integer(_currentGroup, "scroll_slider_min", scrollSliderMin);
    _uKeyFile->set_integer(_currentGroup, "txt_margin_left", textMarginLeft);
    _uKeyFile->set_integer(_currentGroup, "txt_margin_right", textMarginRight);
    _uKeyFile->set_integer(_currentGroup, "tabs_width", tabsWidth);
    _uKeyFile->set_integer(_currentGroup, "anchor_size", anchorSize);
    _uKeyFile->set_integer(_currentGroup, "latex_size_dpi", latexSizeDpi);
    _uKeyFile->set_integer(_currentGroup, "embfile_icon_size", embfileIconSize);
    _uKeyFile->set_boolean(_currentGroup, "embfile_show_filename", embfileShowFileName);
    _uKeyFile->set_integer(_currentGroup, "object_click_no_sel", objectNoSelOnClick);
    _uKeyFile->set_boolean(_currentGroup, "embfile_mfname_ondisk", embfileMFNameOnDisk);
    _uKeyFile->set_integer(_currentGroup, "embfile_max_size", embfileMaxSize);
    _uKeyFile->set_boolean(_currentGroup, "image_size_unit_pixels", imageSizeUnitPixels);
    _uKeyFile->set_boolean(_currentGroup, "line_wrapping", lineWrapping);
    _uKeyFile->set_boolean(_currentGroup, "auto_smart_quotes", autoSmartQuotes);
    _uKeyFile->set_boolean(_currentGroup, "camelcase_autolink", camelCaseAutoLink);
    _uKeyFile->set_boolean(_currentGroup, "url_autolink", urlAutoLink);
    _uKeyFile->set_boolean(_currentGroup, "triple_click_paragraph", tripleClickParagraph);
    _uKeyFile->set_boolean(_currentGroup, "double_click_link", doubleClickLink);
    _uKeyFile->set_boolean(_currentGroup, "enable_symbol_autoreplace", enableSymbolAutoreplace);
#ifdef MD_AUTO_REPLACEMENT
    _uKeyFile->set_boolean(_currentGroup, "enable_md_formatting", enableMdFormatting);
#endif // MD_AUTO_REPLACEMENT
    _uKeyFile->set_integer(_currentGroup, "wrapping_indent", wrappingIndent);
    _uKeyFile->set_boolean(_currentGroup, "auto_indent", autoIndent);
    _uKeyFile->set_boolean(_currentGroup, "codexec_confirm", codeExecConfirm);
    _uKeyFile->set_boolean(_currentGroup, "codexec_vte", codeExecVte);
    _uKeyFile->set_boolean(_currentGroup, "rt_show_white_spaces", rtShowWhiteSpaces);
    _uKeyFile->set_boolean(_currentGroup, "pt_show_white_spaces", ptShowWhiteSpaces);
    _uKeyFile->set_boolean(_currentGroup, "rt_highl_curr_line", rtHighlCurrLine);
    _uKeyFile->set_boolean(_currentGroup, "pt_highl_curr_line", ptHighlCurrLine);
    _uKeyFile->set_boolean(_currentGroup, "rt_highl_match_bra", rtHighlMatchBra);
    _uKeyFile->set_boolean(_currentGroup, "pt_highl_match_bra", ptHighlMatchBra);
    _uKeyFile->set_integer(_currentGroup, "space_around_lines", spaceAroundLines);
    _uKeyFile->set_integer(_currentGroup, "relative_wrapped_space", relativeWrappedSpace);
    _uKeyFile->set_string(_currentGroup, "h_rule", hRule);
    _uKeyFile->set_string(_currentGroup, "vte_shell", vteShell);
    _uKeyFile->set_string(_currentGroup, "special_chars", specialChars.item());
    _uKeyFile->set_string(_currentGroup, "last_special_char", lastSpecialChar);
    _uKeyFile->set_string(_currentGroup, "selword_chars", selwordChars.item());
    _uKeyFile->set_string(_currentGroup, "chars_listbul", charsListbul.item());
    _uKeyFile->set_string(_currentGroup, "chars_toc", charsToc.item());
    _uKeyFile->set_string(_currentGroup, "chars_todo", charsTodo.item());
    _uKeyFile->set_string(_currentGroup, "chars_smart_dquote", chars_smart_dquote.item());
    _uKeyFile->set_string(_currentGroup, "chars_smart_squote", chars_smart_squote.item());
    _uKeyFile->set_string(_currentGroup, "latest_tag_prop", latestTagProp);
    _uKeyFile->set_string(_currentGroup, "latest_tag_val", latestTagVal);
    _uKeyFile->set_string(_currentGroup, "timestamp_format", timestampFormat);
    _uKeyFile->set_boolean(_currentGroup, "links_underline", linksUnderline);
    _uKeyFile->set_boolean(_currentGroup, "links_relative", linksRelative);
    _uKeyFile->set_boolean(_currentGroup, "weblink_custom_on", weblinkCustomOn);
    _uKeyFile->set_boolean(_currentGroup, "filelink_custom_on", filelinkCustomOn);
    _uKeyFile->set_boolean(_currentGroup, "folderlink_custom_on", folderlinkCustomOn);
    _uKeyFile->set_string(_currentGroup, "weblink_custom_act", weblinkCustomAct);
    _uKeyFile->set_string(_currentGroup, "filelink_custom_act", filelinkCustomAct);
    _uKeyFile->set_string(_currentGroup, "folderlink_custom_act", folderlinkCustomAct);

    // [codebox]
    _currentGroup = "codebox";
    _uKeyFile->set_double(_currentGroup, "codebox_width", codeboxWidth);
    _uKeyFile->set_double(_currentGroup, "codebox_height", codeboxHeight);
    _uKeyFile->set_boolean(_currentGroup, "codebox_width_pixels", codeboxWidthPixels);
    _uKeyFile->set_boolean(_currentGroup, "codebox_line_num", codeboxLineNum);
    _uKeyFile->set_boolean(_currentGroup, "codebox_match_bra", codeboxMatchBra);
    _uKeyFile->set_string(_currentGroup, "codebox_syn_highl", codeboxSynHighl);
    _uKeyFile->set_boolean(_currentGroup, "codebox_auto_resize_w", codeboxAutoResizeW);
    _uKeyFile->set_boolean(_currentGroup, "codebox_auto_resize_h", codeboxAutoResizeH);
    _uKeyFile->set_boolean(_currentGroup, "codebox_with_toolbar", codeboxWithToolbar);

    // [table]
    _currentGroup = "table";
    _uKeyFile->set_integer(_currentGroup, "table_rows", tableRows);
    _uKeyFile->set_integer(_currentGroup, "table_columns", tableColumns);
    _uKeyFile->set_integer(_currentGroup, "table_col_width", tableColWidthDefault);
    _uKeyFile->set_integer(_currentGroup, "table_row_height", tableRowHeightDefault);
    _uKeyFile->set_integer(_currentGroup, "table_cells_go_light", tableCellsGoLight);

    // [fonts]
    _currentGroup = "fonts";
    _uKeyFile->set_string(_currentGroup, "rt_font", rtFont);
    _uKeyFile->set_string(_currentGroup, "pt_font", ptFont);
    _uKeyFile->set_string(_currentGroup, "tree_font", treeFont);
    _uKeyFile->set_string(_currentGroup, "code_font", codeFont);
    _uKeyFile->set_string(_currentGroup, "vte_font", vteFont);
    if (rtResetFontSize > 0) _uKeyFile->set_integer(_currentGroup, "rt_reset_font_size", rtResetFontSize);
    if (msResetFontSize > 0) _uKeyFile->set_integer(_currentGroup, "ms_reset_font_size", msResetFontSize);
    if (ptResetFontSize > 0) _uKeyFile->set_integer(_currentGroup, "pt_reset_font_size", ptResetFontSize);
    if (codeResetFontSize > 0) _uKeyFile->set_integer(_currentGroup, "code_reset_font_size", codeResetFontSize);

    // [colors]
    _currentGroup = "colors";
    _uKeyFile->set_string(_currentGroup, "tt_def_fg", ttDefFg);
    _uKeyFile->set_string(_currentGroup, "tt_def_bg", ttDefBg);
    _uKeyFile->set_string(_currentGroup, "tt_sel_fg", ttSelFg);
    _uKeyFile->set_string(_currentGroup, "tt_sel_bg", ttSelBg);
    _uKeyFile->set_string(_currentGroup, "scalable_h1", scalableH1.serialise());
    _uKeyFile->set_string(_currentGroup, "scalable_h2", scalableH2.serialise());
    _uKeyFile->set_string(_currentGroup, "scalable_h3", scalableH3.serialise());
    _uKeyFile->set_string(_currentGroup, "scalable_h4", scalableH4.serialise());
    _uKeyFile->set_string(_currentGroup, "scalable_h5", scalableH5.serialise());
    _uKeyFile->set_string(_currentGroup, "scalable_h6", scalableH6.serialise());
    _uKeyFile->set_string(_currentGroup, "scalable_small", scalableSmall.serialise());
    _uKeyFile->set_string(_currentGroup, "monospace_fg", monospaceFg);
    _uKeyFile->set_string(_currentGroup, "monospace_bg", monospaceBg);
    _uKeyFile->set_boolean(_currentGroup, "ms_dedic_font", msDedicatedFont);
    _uKeyFile->set_string(_currentGroup, "monospace_font", monospaceFont);
    _uKeyFile->set_string(_currentGroup, "col_link_webs", colLinkWebs);
    _uKeyFile->set_string(_currentGroup, "col_link_node", colLinkNode);
    _uKeyFile->set_string(_currentGroup, "col_link_file", colLinkFile);
    _uKeyFile->set_string(_currentGroup, "col_link_fold", colLinkFold);
    for (unsigned n = 1; n <= CtConst::NUM_USER_STYLES; ++n) {
        const unsigned i = n-1;
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_text_fg", userStyleTextFg[i]);
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_text_bg", userStyleTextBg[i]);
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_sel_fg", userStyleSelectionFg[i]);
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_sel_bg", userStyleSelectionBg[i]);
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_cusor", userStyleCursor[i]);
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_curr_line_bg", userStyleCurrentLineBg[i]);
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_linenum_fg", userStyleLineNumbersFg[i]);
        _uKeyFile->set_string(_currentGroup, CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_linenum_bg", userStyleLineNumbersBg[i]);
    }

    // [misc]
    _currentGroup = "misc";
    _uKeyFile->set_string(_currentGroup, "toolbar_ui_list", toolbarUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_top_level_order", menubarTopLevelOrder);
    _uKeyFile->set_string(_currentGroup, "menubar_file_ui_list", menubarFileUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_edit_ui_list", menubarEditUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_insert_ui_list", menubarInsertUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_format_ui_list", menubarFormatUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_tools_ui_list", menubarToolsUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_tree_ui_list", menubarTreeUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_search_ui_list", menubarSearchUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_view_ui_list", menubarViewUiList);
    _uKeyFile->set_string(_currentGroup, "menubar_help_ui_list", menubarHelpUiList);
    _uKeyFile->set_string(_currentGroup, "popup_text_ui_list", popupTextUiList);
    _uKeyFile->set_string(_currentGroup, "popup_code_ui_list", popupCodeUiList);
    _uKeyFile->set_string(_currentGroup, "popup_image_ui_list", popupImageUiList);
    _uKeyFile->set_string(_currentGroup, "popup_latex_ui_list", popupLatexUiList);
    _uKeyFile->set_string(_currentGroup, "popup_anchor_ui_list", popupAnchorUiList);
    _uKeyFile->set_string(_currentGroup, "popup_embfile_ui_list", popupEmbfileUiList);
    _uKeyFile->set_string(_currentGroup, "popup_terminal_ui_list", popupTerminalUiList);
    _uKeyFile->set_string(_currentGroup, "popup_link_ui_list", popupLinkUiList);
    _uKeyFile->set_string(_currentGroup, "popup_codebox_ui_list", popupCodeboxUiList);
    _uKeyFile->set_string(_currentGroup, "popup_table_cell_ui_list", popupTableCellUiList);
    _uKeyFile->set_string(_currentGroup, "popup_node_ui_list", popupNodeUiList);
    _uKeyFile->set_boolean(_currentGroup, "systray", systrayOn);
    _uKeyFile->set_boolean(_currentGroup, "start_on_systray", startOnSystray);
    _uKeyFile->set_boolean(_currentGroup, "autosave_on", autosaveOn);
    _uKeyFile->set_integer(_currentGroup, "autosave_val", autosaveMinutes);
    _uKeyFile->set_integer(_currentGroup, "protected_area_lock_val", protectedAreaLockMinutes);
    _uKeyFile->set_boolean(_currentGroup, "bookm_top_menu", bookmarksInTopMenu);
    _uKeyFile->set_boolean(_currentGroup, "tree_tooltips", treeTooltips);
    _uKeyFile->set_boolean(_currentGroup, "menus_tooltips", menusTooltips);
    _uKeyFile->set_boolean(_currentGroup, "toolbar_tooltips", toolbarTooltips);
    _uKeyFile->set_boolean(_currentGroup, "check_version", checkVersion);
    _uKeyFile->set_boolean(_currentGroup, "word_cnt", wordCountOn);
    _uKeyFile->set_boolean(_currentGroup, "node_size", nodeSizeOn);
    _uKeyFile->set_boolean(_currentGroup, "subnodes", subnodesOn);
    _uKeyFile->set_boolean(_currentGroup, "reload_doc_last", reloadDocLast);
    _uKeyFile->set_boolean(_currentGroup, "recent_docs", rememberRecentDocs);
    _uKeyFile->set_boolean(_currentGroup, "show_start_dialog", showStartDialog);
    _uKeyFile->set_boolean(_currentGroup, "win_title_doc_dir", winTitleShowDocDir);
    _uKeyFile->set_boolean(_currentGroup, "nn_header_full_path", nodeNameHeaderShowFullPath);
    _uKeyFile->set_boolean(_currentGroup, "mod_time_sentinel", modTimeSentinel);
    _uKeyFile->set_boolean(_currentGroup, "backup_copy", backupCopy);
    _uKeyFile->set_integer(_currentGroup, "backup_num", backupNum);
    _uKeyFile->set_boolean(_currentGroup, "autosave_on_quit", autosaveOnQuit);
    _uKeyFile->set_boolean(_currentGroup, "enable_custom_backup_dir", customBackupDirOn);
    _uKeyFile->set_string(_currentGroup, "custom_backup_dir", customBackupDir);
    _uKeyFile->set_integer(_currentGroup, "limit_undoable_steps", limitUndoableSteps);

    // [proxy]
    _currentGroup = "proxy";
    _uKeyFile->set_string(_currentGroup, "proxy_urlcolonport", proxyUrlColonPort);
    _uKeyFile->set_string(_currentGroup, "proxy_username", proxyUsername);
    _uKeyFile->set_string(_currentGroup, "proxy_password", proxyPassword);

    // [keyboard]
    _currentGroup = "keyboard";
    _populate_current_group_from_map(customKbShortcuts);

    // [codexec_term]
    _currentGroup = "codexec_term";
    _uKeyFile->set_string(_currentGroup, "custom_codexec_term", customCodexecTerm);

    // [codexec_type]
    _currentGroup = "codexec_type";
    _populate_current_group_from_map(customCodexecType);

    // [codexec_ext]
    _currentGroup = "codexec_ext";
    _populate_current_group_from_map(customCodexecExt);
}

/*static*/void CtConfig::ensure_ui_list_has_group(std::string& rUiList,
                                                 const std::string& probeId,
                                                 const std::string& groupToInsert,
                                                 const std::string& afterAnchor)
{
    if (rUiList.empty()) return;                             // empty means use the default
    if (std::string::npos != rUiList.find(probeId)) return;  // already there
    const size_t anchorPos = rUiList.find(afterAnchor);
    if (std::string::npos != anchorPos) {
        rUiList.insert(anchorPos + afterAnchor.size(), groupToInsert);
    }
    else {
        if (',' != rUiList.back()) rUiList += ",";
        rUiList += groupToInsert;
    }
}

void CtConfig::_populate_data_from_keyfile()
{
    // [state]
    _currentGroup = "state";
    bool savedFromPyGtk{false};
    {
        std::string fileName, fileDir;
        if ( _populate_string_from_keyfile("file_name", &fileName) and
             _populate_string_from_keyfile("file_dir", &fileDir) )
        {
            if (not fileName.empty()) {
                const std::string filePath = Glib::build_filename(fileDir, fileName);
                recentDocsFilepaths.move_or_push_front(fs_canonicalize_filename(filePath));
                savedFromPyGtk = true;
            }
        }
    }
    for (int i = 0; i < recentDocsFilepaths.maxSize; ++i) {
        snprintf(_tempKey, _maxTempKeySize, "doc_%d", i);
        std::string filepath;
        if (not _populate_string_from_keyfile(_tempKey, &filepath)) {
            break;
        }
        filepath = fs_canonicalize_filename(filepath);
        recentDocsFilepaths.push_back(filepath);
        if (not savedFromPyGtk) {
            CtRecentDocRestore recentDocRestore;
            snprintf(_tempKey, _maxTempKeySize, "nodep_%d", i);
            if (_populate_string_from_keyfile(_tempKey, &recentDocRestore.node_path)) {
                snprintf(_tempKey, _maxTempKeySize, "expcol_%d", i);
                _populate_string_from_keyfile(_tempKey, &recentDocRestore.exp_coll_str);
                snprintf(_tempKey, _maxTempKeySize, "curs_%d", i);
                _populate_int_from_keyfile(_tempKey, &recentDocRestore.cursor_pos);
                snprintf(_tempKey, _maxTempKeySize, "vscr_%d", i);
                _populate_int_from_keyfile(_tempKey, &recentDocRestore.v_adj_val);
                recentDocsRestore[filepath] = recentDocRestore;
            }
        }
    }
    for (guint i = 0; ; ++i) {
        const std::string num = std::to_string(i);
        std::string rescued, original;
        if (not _uKeyFile->has_group(_currentGroup) or not _uKeyFile->has_key(_currentGroup, "rescued_" + num) or
            not _populate_string_from_keyfile(("rescued_" + num).c_str(), &rescued)) break;
        (void)_populate_string_from_keyfile(("rescued_of_" + num).c_str(), &original);
        bool isUntold{false};
        (void)_populate_bool_from_keyfile(("rescued_untold_" + num).c_str(), &isUntold);
        rescuedDocs[rescued] = original;
        if (isUntold) rescuedUntold.insert(rescued);
    }
    for (int i = 0; i < latestSearches.maxSize; ++i) {
        snprintf(_tempKey, _maxTempKeySize, "search_%d", i);
        Glib::ustring pattern;
        if (not _populate_string_from_keyfile(_tempKey, &pattern)) {
            break;
        }
        latestSearches.push_back(pattern);
    }
    for (int i = 0; i < latestReplaces.maxSize; ++i) {
        snprintf(_tempKey, _maxTempKeySize, "replace_%d", i);
        Glib::ustring pattern;
        if (not _populate_string_from_keyfile(_tempKey, &pattern)) {
            break;
        }
        latestReplaces.push_back(pattern);
    }
    _populate_bool_from_keyfile("store_latest_searches", &storeLatestSearches);
    _populate_bool_from_keyfile("toolbar_visible", &toolbarVisible);
    _populate_bool_from_keyfile("statusbar_visible", &statusbarVisible);
    _populate_bool_from_keyfile("tree_lines_visible", &treeLinesVisible);
    _populate_bool_from_keyfile("win_is_maximized", &winIsMaximised);
    _populate_int_from_keyfile("win_position_x", &winRect[0]);
    _populate_int_from_keyfile("win_position_y", &winRect[1]);
    _populate_int_from_keyfile("win_size_w", &winRect[2]);
    _populate_int_from_keyfile("win_size_h", &winRect[3]);
    _populate_int_from_keyfile("hpaned_pos", &hpanedPos);
    _populate_int_from_keyfile("vpaned_pos", &vpanedPos);
    _populate_bool_from_keyfile("tree_visible", &treeVisible);
    _populate_bool_from_keyfile("vte_visible", &vteVisible);
    _populate_bool_from_keyfile("menubar_visible", &menubarVisible);
    _populate_bool_from_keyfile("timeline_panel_visible", &timelinePanelVisible);
    _populate_int_from_keyfile("hpaned_right_pos", &hpanedRightPos);
    if (savedFromPyGtk) {
        CtRecentDocRestore recentDocRestore;
        if (_populate_string_from_keyfile("node_path", &recentDocRestore.node_path)) {
            recentDocRestore.node_path = str::replace(recentDocRestore.node_path, " ", ":");
            _populate_int_from_keyfile("cursor_position", &recentDocRestore.cursor_pos);
            recentDocsRestore[recentDocsFilepaths.front().string()] = recentDocRestore;
        }
    }
    _populate_string_from_keyfile("pick_dir_import", &pickDirImport);
    pickDirImport = fs_canonicalize_filename(pickDirImport);
    _populate_string_from_keyfile("pick_dir_export", &pickDirExport);
    pickDirExport = fs_canonicalize_filename(pickDirExport);
    _populate_string_from_keyfile("pick_dir_file", &pickDirFile);
    pickDirFile = fs_canonicalize_filename(pickDirFile);
    _populate_string_from_keyfile("pick_dir_img", &pickDirImg);
    pickDirImg = fs_canonicalize_filename(pickDirImg);
    _populate_string_from_keyfile("pick_dir_csv", &pickDirCsv);
    pickDirCsv = fs_canonicalize_filename(pickDirCsv);
    _populate_string_from_keyfile("pick_dir_cbox", &pickDirCbox);
    pickDirCbox = fs_canonicalize_filename(pickDirCbox);
    _populate_string_from_keyfile("link_type", &linkType);
    _populate_bool_from_keyfile("menubar_in_titlebar", &menubarInTitlebar);
    _populate_bool_from_keyfile("show_node_name_header", &showNodeNameHeader);
    _populate_bool_from_keyfile("show_node_name_label", &showNodeNameLabel);
    _populate_int_from_keyfile("nodes_on_node_name_header", &nodesOnNodeNameHeader);
    _populate_bool_from_keyfile("nodes_on_node_name_header_auto_size", &nodesOnNodeNameHeaderAutoSize);
    _populate_bool_from_keyfile("nodes_on_node_name_header_fifo", &nodesOnNodeNameHeaderFIFO);
    _populate_bool_from_keyfile("node_name_header_full_width", &nodeNameHeaderFullWidth);
    _populate_bool_from_keyfile("timeline_enabled", &timelineEnabled);
    _populate_int_from_keyfile("timeline_max_use_days", &timelineMaxUseDays);
    _populate_int_from_keyfile("timeline_replay_cycles", &timelineReplayCycles);
    _populate_string_from_keyfile("timeline_highlight_color", &timelineHighlightColor);
    _populate_bool_from_keyfile("timeline_show_icons", &timelineShowIcons);
    _populate_bool_from_keyfile("timeline_show_visits", &timelineShowVisits);
    _populate_int_from_keyfile("timeline_use_day", &timelineUseDay);
    _populate_string_from_keyfile("timeline_last_open_date", &timelineLastOpenDate);
    _populate_bool_from_keyfile("agent_access_enabled", &agentAccessEnabled);
    _populate_bool_from_keyfile("agent_confirm_deletions", &agentConfirmDeletions);
    _populate_int_from_keyfile("max_matches_in_page", &maxMatchesInPage);
    _populate_int_from_keyfile("toolbar_icon_size", &toolbarIconSize);
    _populate_int_from_keyfile("search_multi_words", &multipleWordsSearchType);
    _populate_string_from_keyfile("fg", &currColour_fg);
    _populate_string_from_keyfile("bg", &currColour_bg);
    _populate_string_from_keyfile("nn", &currColour_nn);
    std::string colours_user;
    _populate_string_from_keyfile("colours_user", &colours_user);
    for (const std::string& colour : str::split(colours_user, ":")) {
        if (not colour.empty()) {
            coloursUserPalette.push_back(Gdk::RGBA{colour});
        }
    }

    // [tree]
    _currentGroup = "tree";
    int rest_exp_coll;
    if (_populate_int_from_keyfile("rest_exp_coll", &rest_exp_coll)) {
        restoreExpColl = static_cast<CtRestoreExpColl>(rest_exp_coll);
    }
    if (savedFromPyGtk) {
        std::string exp_coll_str;
        if (_populate_string_from_keyfile("expanded_collapsed_string", &exp_coll_str)) {
            recentDocsRestore[recentDocsFilepaths.front().string()].exp_coll_str = exp_coll_str;
        }
        for (guint i = 1; i <= 3; ++i) {
            std::string docName;
            snprintf(_tempKey, _maxTempKeySize, "expcollnam%d", i);
            if (_populate_string_from_keyfile(_tempKey, &docName)) {
                for (const fs::path& filepath : recentDocsFilepaths) {
                    if (filepath.filename() == docName) {
                        CtRecentDocRestore recentDocRestore;
                        snprintf(_tempKey, _maxTempKeySize, "expcollstr%d", i);
                        _populate_string_from_keyfile(_tempKey, &recentDocRestore.exp_coll_str);
                        snprintf(_tempKey, _maxTempKeySize, "expcollsel%d", i);
                        if (_populate_string_from_keyfile(_tempKey, &recentDocRestore.node_path)) {
                            recentDocRestore.node_path = str::replace(recentDocRestore.node_path, " ", ":");
                            snprintf(_tempKey, _maxTempKeySize, "expcollcur%d", i);
                            _populate_int_from_keyfile(_tempKey, &recentDocRestore.cursor_pos);
                        }
                        recentDocsRestore[filepath.string()] = recentDocRestore;
                    }
                }
            }
            else {
                break;
            }
        }
    }
    _populate_bool_from_keyfile("nodes_bookm_exp", &nodesBookmExp);
    _populate_string_from_keyfile("nodes_icons", &nodesIcons);
    _populate_bool_from_keyfile("aux_icon_hide", &auxIconHide);
    _populate_int_from_keyfile("default_icon_text", &defaultIconText);
    _populate_int_from_keyfile("last_icon_sel", &lastIconSel);
    _populate_bool_from_keyfile("tree_right_side", &treeRightSide);
    _populate_bool_from_keyfile("cherry_wrap_ena", &cherryWrapEnabled);
    _populate_int_from_keyfile("cherry_wrap_width", &cherryWrapWidth);
    _populate_bool_from_keyfile("tree_click_focus_text", &treeClickFocusText);
    _populate_bool_from_keyfile("tree_click_expand", &treeClickExpand);

    // [editor]
    _currentGroup = "editor";
    _populate_string_from_keyfile("syntax_highlighting", &syntaxHighlighting);
    _populate_string_from_keyfile("auto_syn_highl", &autoSynHighl);
    _populate_string_from_keyfile("rt_style_scheme", &rtStyleScheme);
    _populate_string_from_keyfile("pt_style_scheme", &ptStyleScheme);
    _populate_string_from_keyfile("ta_style_scheme", &taStyleScheme);
    _populate_string_from_keyfile("co_style_scheme", &coStyleScheme);
    if (_populate_bool_from_keyfile("enable_spell_check", &enableSpellCheck))
    {
        _populate_string_from_keyfile("spell_check_lang", &spellCheckLang);
    }
    _populate_bool_from_keyfile("show_line_numbers", &showLineNumbers);
    _populate_bool_from_keyfile("scroll_beyond_last_line", &scrollBeyondLastLine);
    _populate_bool_from_keyfile("spaces_instead_tabs", &spacesInsteadTabs);
    _populate_int_from_keyfile("cursor_blink", &cursorBlink);
    _populate_int_from_keyfile("overlay_scroll", &overlayScroll);
    _populate_int_from_keyfile("scroll_slider_min", &scrollSliderMin);
    _populate_int_from_keyfile("txt_margin_left", &textMarginLeft);
    _populate_int_from_keyfile("txt_margin_right", &textMarginRight);
    _populate_int_from_keyfile("tabs_width", &tabsWidth);
    _populate_int_from_keyfile("anchor_size", &anchorSize);
    _populate_int_from_keyfile("latex_size_dpi", &latexSizeDpi);
    _populate_int_from_keyfile("embfile_icon_size", &embfileIconSize);
    _populate_bool_from_keyfile("embfile_show_filename", &embfileShowFileName);
    _populate_int_from_keyfile("object_click_no_sel", &objectNoSelOnClick);
    _populate_bool_from_keyfile("embfile_mfname_ondisk", &embfileMFNameOnDisk);
    _populate_int_from_keyfile("embfile_max_size", &embfileMaxSize);
    _populate_bool_from_keyfile("image_size_unit_pixels", &imageSizeUnitPixels);
    _populate_bool_from_keyfile("line_wrapping", &lineWrapping);
    _populate_bool_from_keyfile("auto_smart_quotes", &autoSmartQuotes);
    _populate_bool_from_keyfile("camelcase_autolink", &camelCaseAutoLink);
    _populate_bool_from_keyfile("url_autolink", &urlAutoLink);
    _populate_bool_from_keyfile("triple_click_paragraph", &tripleClickParagraph);
    _populate_bool_from_keyfile("double_click_link", &doubleClickLink);
    _populate_bool_from_keyfile("enable_symbol_autoreplace", &enableSymbolAutoreplace);
#ifdef MD_AUTO_REPLACEMENT
    _populate_bool_from_keyfile("enable_md_formatting", &enableMdFormatting);
#endif // MD_AUTO_REPLACEMENT
    _populate_int_from_keyfile("wrapping_indent", &wrappingIndent);
    _populate_bool_from_keyfile("auto_indent", &autoIndent);
    _populate_bool_from_keyfile("codexec_confirm", &codeExecConfirm);
    _populate_bool_from_keyfile("codexec_vte", &codeExecVte);
    _populate_bool_from_keyfile("rt_show_white_spaces", &rtShowWhiteSpaces);
    _populate_bool_from_keyfile("pt_show_white_spaces", &ptShowWhiteSpaces);
    _populate_bool_from_keyfile("rt_highl_curr_line", &rtHighlCurrLine);
    _populate_bool_from_keyfile("pt_highl_curr_line", &ptHighlCurrLine);
    _populate_bool_from_keyfile("rt_highl_match_bra", &rtHighlMatchBra);
    _populate_bool_from_keyfile("pt_highl_match_bra", &ptHighlMatchBra);
    _populate_int_from_keyfile("space_around_lines", &spaceAroundLines);
    _populate_int_from_keyfile("relative_wrapped_space", &relativeWrappedSpace);
    _populate_string_from_keyfile("h_rule", &hRule);
    _populate_string_from_keyfile("vte_shell", &vteShell);
    _populate_string_from_keyfile("special_chars", &specialChars);
    _populate_string_from_keyfile("last_special_char", &lastSpecialChar);
    _populate_string_from_keyfile("selword_chars", &selwordChars);
    _populate_string_from_keyfile("chars_listbul", &charsListbul);
    if (charsListbul.size() < CtConst::CHARS_LISTBUL_DEFAULT.size()) {
        charsListbul = CtConst::CHARS_LISTBUL_DEFAULT;
    }
    _populate_string_from_keyfile("chars_toc", &charsToc);
    if (charsToc.size() < CtConst::CHARS_TOC_DEFAULT.size()) {
        charsToc = CtConst::CHARS_TOC_DEFAULT;
    }
    _populate_string_from_keyfile("chars_todo", &charsTodo);
    if (charsTodo.size() != CtConst::CHARS_TODO_DEFAULT.size()) {
        charsTodo = CtConst::CHARS_TODO_DEFAULT;
    }
    _populate_string_from_keyfile("chars_smart_dquote", &chars_smart_dquote);
    if (chars_smart_dquote.size() != CtConst::CHARS_SMART_DQUOTE_DEFAULT.size()) {
        chars_smart_dquote = CtConst::CHARS_SMART_DQUOTE_DEFAULT;
    }
    _populate_string_from_keyfile("chars_smart_squote", &chars_smart_squote);
    if (chars_smart_squote.size() != CtConst::CHARS_SMART_SQUOTE_DEFAULT.size()) {
        chars_smart_squote = CtConst::CHARS_SMART_SQUOTE_DEFAULT;
    }
    _populate_string_from_keyfile("latest_tag_prop", &latestTagProp);
    _populate_string_from_keyfile("latest_tag_val", &latestTagVal);
    _populate_string_from_keyfile("timestamp_format", &timestampFormat);
    _populate_bool_from_keyfile("links_underline", &linksUnderline);
    _populate_bool_from_keyfile("links_relative", &linksRelative);
    _populate_bool_from_keyfile("weblink_custom_on", &weblinkCustomOn);
    _populate_bool_from_keyfile("filelink_custom_on", &filelinkCustomOn);
    _populate_bool_from_keyfile("folderlink_custom_on", &folderlinkCustomOn);
    _populate_string_from_keyfile("weblink_custom_act", &weblinkCustomAct);
    _populate_string_from_keyfile("filelink_custom_act", &filelinkCustomAct);
    _populate_string_from_keyfile("folderlink_custom_act", &folderlinkCustomAct);

    // [codebox]
    _currentGroup = "codebox";
    _populate_double_from_keyfile("codebox_width", &codeboxWidth);
    _populate_double_from_keyfile("codebox_height", &codeboxHeight);
    _populate_bool_from_keyfile("codebox_width_pixels", &codeboxWidthPixels);
    _populate_bool_from_keyfile("codebox_line_num", &codeboxLineNum);
    _populate_bool_from_keyfile("codebox_match_bra", &codeboxMatchBra);
    _populate_string_from_keyfile("codebox_syn_highl", &codeboxSynHighl);
    _populate_bool_from_keyfile("codebox_auto_resize_w", &codeboxAutoResizeW);
    _populate_bool_from_keyfile("codebox_auto_resize_h", &codeboxAutoResizeH);
    _populate_bool_from_keyfile("codebox_with_toolbar", &codeboxWithToolbar);

    // [table]
    _currentGroup = "table";
    _populate_int_from_keyfile("table_rows", &tableRows);
    _populate_int_from_keyfile("table_columns", &tableColumns);
    _populate_int_from_keyfile("table_col_width", &tableColWidthDefault);
    _populate_int_from_keyfile("table_row_height", &tableRowHeightDefault);
    _populate_int_from_keyfile("table_cells_go_light", &tableCellsGoLight);

    // [fonts]
    _currentGroup = "fonts";
    _populate_string_from_keyfile("rt_font", &rtFont);
    _populate_string_from_keyfile("pt_font", &ptFont);
    _populate_string_from_keyfile("tree_font", &treeFont);
    _populate_string_from_keyfile("code_font", &codeFont);
    _populate_string_from_keyfile("vte_font", &vteFont);
    _populate_int_from_keyfile("rt_reset_font_size", &rtResetFontSize);
    _populate_int_from_keyfile("ms_reset_font_size", &msResetFontSize);
    _populate_int_from_keyfile("pt_reset_font_size", &ptResetFontSize);
    _populate_int_from_keyfile("code_reset_font_size", &codeResetFontSize);

    // [colors]
    _currentGroup = "colors";
    _populate_string_from_keyfile("tt_def_fg", &ttDefFg);
    _populate_string_from_keyfile("tt_def_bg", &ttDefBg);
    _populate_string_from_keyfile("tt_sel_fg", &ttSelFg);
    _populate_string_from_keyfile("tt_sel_bg", &ttSelBg);
    std::string tmpScalable;
    _populate_string_from_keyfile("scalable_h1", &tmpScalable);
    scalableH1.deserialise(tmpScalable.c_str(), CtConst::SCALABLE_H1_DEFAULT);
    _populate_string_from_keyfile("scalable_h2", &tmpScalable);
    scalableH2.deserialise(tmpScalable.c_str(), CtConst::SCALABLE_H2_DEFAULT);
    _populate_string_from_keyfile("scalable_h3", &tmpScalable);
    scalableH3.deserialise(tmpScalable.c_str(), CtConst::SCALABLE_H3_DEFAULT);
    _populate_string_from_keyfile("scalable_h4", &tmpScalable);
    scalableH4.deserialise(tmpScalable.c_str(), CtConst::SCALABLE_H4_DEFAULT);
    _populate_string_from_keyfile("scalable_h5", &tmpScalable);
    scalableH5.deserialise(tmpScalable.c_str(), CtConst::SCALABLE_H5_DEFAULT);
    _populate_string_from_keyfile("scalable_h6", &tmpScalable);
    scalableH6.deserialise(tmpScalable.c_str(), CtConst::SCALABLE_H6_DEFAULT);
    _populate_string_from_keyfile("scalable_small", &tmpScalable);
    scalableSmall.deserialise(tmpScalable.c_str(), CtConst::SCALABLE_SMALL_DEFAULT);
    _populate_string_from_keyfile("monospace_fg", &monospaceFg);
    _populate_string_from_keyfile("monospace_bg", &monospaceBg);
    _populate_bool_from_keyfile("ms_dedic_font", &msDedicatedFont);
    _populate_string_from_keyfile("monospace_font", &monospaceFont);
    _populate_string_from_keyfile("col_link_webs", &colLinkWebs);
    _populate_string_from_keyfile("col_link_node", &colLinkNode);
    _populate_string_from_keyfile("col_link_file", &colLinkFile);
    _populate_string_from_keyfile("col_link_fold", &colLinkFold);
    for (unsigned n = 1; n <= CtConst::NUM_USER_STYLES; ++n) {
        const unsigned i = n-1;
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_text_fg", &userStyleTextFg[i]);
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_text_bg", &userStyleTextBg[i]);
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_sel_fg", &userStyleSelectionFg[i]);
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_sel_bg", &userStyleSelectionBg[i]);
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_cusor", &userStyleCursor[i]);
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_curr_line_bg", &userStyleCurrentLineBg[i]);
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_linenum_fg", &userStyleLineNumbersFg[i]);
        _populate_string_from_keyfile(CtConst::TAG_STYLE_PREFIX+std::to_string(n)+"_linenum_bg", &userStyleLineNumbersBg[i]);
    }

    // [misc]
    _currentGroup = "misc";
    _populate_string_from_keyfile("toolbar_ui_list", &toolbarUiList);
    if (toolbarUiList.find("act_undo") == std::string::npos) {
        // migrate saved toolbar: insert undo/redo after go_node_next,separator
        auto pos = toolbarUiList.find("go_node_next,separator,");
        if (pos != std::string::npos) {
            pos += std::string("go_node_next,separator,").size();
            toolbarUiList.insert(pos, "act_undo,act_redo,separator,");
        }
    }
    if (toolbarUiList.find("toggle_show_timeline_panel") == std::string::npos) {
        toolbarUiList += ",separator,toggle_show_timeline_panel";
    }
    _populate_string_from_keyfile("menubar_top_level_order", &menubarTopLevelOrder);
    _populate_string_from_keyfile("menubar_file_ui_list", &menubarFileUiList);
    _populate_string_from_keyfile("menubar_edit_ui_list", &menubarEditUiList);
    _populate_string_from_keyfile("menubar_insert_ui_list", &menubarInsertUiList);
    if (menubarInsertUiList.find("insert_emoji") == std::string::npos) {
        // migrate saved insert menu: add insert_emoji after insert_special_char
        const std::string after{"insert_special_char,"};
        const auto pos = menubarInsertUiList.find(after);
        if (pos != std::string::npos) {
            menubarInsertUiList.insert(pos + after.size(), "insert_emoji,");
        }
        else {
            if (not menubarInsertUiList.empty() and menubarInsertUiList.back() != ',') {
                menubarInsertUiList += ",";
            }
            menubarInsertUiList += "insert_emoji";
        }
    }
    _populate_string_from_keyfile("menubar_format_ui_list", &menubarFormatUiList);
    _populate_string_from_keyfile("menubar_tools_ui_list", &menubarToolsUiList);
    if (menubarToolsUiList.find("ocr_all_images") == std::string::npos) {
        if (not menubarToolsUiList.empty() and menubarToolsUiList.back() != ',') {
            menubarToolsUiList += ",";
        }
        menubarToolsUiList += "separator,ocr_all_images,reocr_all_images";
    }
    _populate_string_from_keyfile("menubar_tree_ui_list", &menubarTreeUiList);
    _populate_string_from_keyfile("menubar_search_ui_list", &menubarSearchUiList);
    _populate_string_from_keyfile("menubar_view_ui_list", &menubarViewUiList);
    _populate_string_from_keyfile("menubar_help_ui_list", &menubarHelpUiList);
    _populate_string_from_keyfile("popup_text_ui_list", &popupTextUiList);
    _populate_string_from_keyfile("popup_code_ui_list", &popupCodeUiList);
    _populate_string_from_keyfile("popup_image_ui_list", &popupImageUiList);
    _populate_string_from_keyfile("popup_latex_ui_list", &popupLatexUiList);
    _populate_string_from_keyfile("popup_anchor_ui_list", &popupAnchorUiList);
    _populate_string_from_keyfile("popup_embfile_ui_list", &popupEmbfileUiList);
    _populate_string_from_keyfile("popup_terminal_ui_list", &popupTerminalUiList);
    _populate_string_from_keyfile("popup_link_ui_list", &popupLinkUiList);
    _populate_string_from_keyfile("popup_codebox_ui_list", &popupCodeboxUiList);
    _populate_string_from_keyfile("popup_table_cell_ui_list", &popupTableCellUiList);
    _populate_string_from_keyfile("popup_node_ui_list", &popupNodeUiList);

    // make the password protection entries appear for configs written before them
    {
        const std::string protectGroup{"{TreeProtectSubMenu,tree_node_protect,tree_node_change_password,"
                                       "tree_node_unprotect,separator,tree_lock_protected,},separator,"};
        const std::string protectAnchor{"child_nodes_inherit_syntax,separator,"};
        ensure_ui_list_has_group(menubarTreeUiList, "tree_node_protect", protectGroup, protectAnchor);
        ensure_ui_list_has_group(popupNodeUiList, "tree_node_protect", protectGroup, protectAnchor);
    }
    // make the timeline entry appear for configs written before it: in GTK3 a shortcut
    // works through its menu item, so without it Shift+F9 does nothing
    if (std::string::npos == menubarToolsUiList.find("toggle_show_timeline_panel")) {
        ensure_ui_list_has_group(menubarViewUiList, "toggle_show_timeline_panel", "toggle_show_timeline_panel,", "toggle_show_vte,");
    }
    // the AI agent access toggle, for configs written before it
    ensure_ui_list_has_group(menubarToolsUiList, "toggle_agent_access", "toggle_agent_access,", "command_palette,");
    _populate_bool_from_keyfile("systray", &systrayOn);
    _populate_bool_from_keyfile("start_on_systray", &startOnSystray);
    if (savedFromPyGtk) {
        // if coming from pygtk2 version that supports appindicator which we currently do not, must re-enable
        systrayOn = false;
        startOnSystray = false;
    }
    _populate_bool_from_keyfile("autosave_on", &autosaveOn);
    _populate_int_from_keyfile("autosave_val", &autosaveMinutes);
    _populate_int_from_keyfile("protected_area_lock_val", &protectedAreaLockMinutes);
    _populate_bool_from_keyfile("bookm_top_menu", &bookmarksInTopMenu);
    _populate_bool_from_keyfile("tree_tooltips", &treeTooltips);
    _populate_bool_from_keyfile("menus_tooltips", &menusTooltips);
    _populate_bool_from_keyfile("toolbar_tooltips", &toolbarTooltips);
    _populate_bool_from_keyfile("check_version", &checkVersion);
    _populate_bool_from_keyfile("word_cnt", &wordCountOn);
    _populate_bool_from_keyfile("node_size", &nodeSizeOn);
    _populate_bool_from_keyfile("subnodes", &subnodesOn);
    _populate_bool_from_keyfile("reload_doc_last", &reloadDocLast);
    _populate_bool_from_keyfile("recent_docs", &rememberRecentDocs);
    _populate_bool_from_keyfile("show_start_dialog", &showStartDialog);
    _populate_bool_from_keyfile("win_title_doc_dir", &winTitleShowDocDir);
    _populate_bool_from_keyfile("nn_header_full_path", &nodeNameHeaderShowFullPath);
    _populate_bool_from_keyfile("mod_time_sentinel", &modTimeSentinel);
    _populate_bool_from_keyfile("backup_copy", &backupCopy);
    _populate_int_from_keyfile("backup_num", &backupNum);
    _populate_bool_from_keyfile("autosave_on_quit", &autosaveOnQuit);
    _populate_bool_from_keyfile("enable_custom_backup_dir", &customBackupDirOn);
    _populate_string_from_keyfile("custom_backup_dir", &customBackupDir);
    _populate_int_from_keyfile("limit_undoable_steps", &limitUndoableSteps);

    // [proxy]
    _currentGroup = "proxy";
    _populate_string_from_keyfile("proxy_urlcolonport", &proxyUrlColonPort);
    _populate_string_from_keyfile("proxy_username", &proxyUsername);
    _populate_string_from_keyfile("proxy_password", &proxyPassword);

    // [keyboard]
    _currentGroup = "keyboard";
    _populate_map_from_current_group(&customKbShortcuts);

    // [codexec_term]
    _currentGroup = "codexec_term";
    _populate_string_from_keyfile("custom_codexec_term", &customCodexecTerm);

    // [codexec_type]
    _currentGroup = "codexec_type";
    _populate_map_from_current_group(&customCodexecType);

    // [codexec_ext]
    _currentGroup = "codexec_ext";
    _populate_map_from_current_group(&customCodexecExt);
}

void CtConfig::_ensure_user_styles_exist()
{
    for (unsigned n = 1; n <= CtConst::NUM_USER_STYLES; ++n) {
        const fs::path userStyleFilepath = fs::get_cherrytree_config_user_style_filepath(n);
        if (not fs::is_regular_file(userStyleFilepath)) {
            update_user_style(n);
        }
    }
}

std::string CtConfig::get_user_style_id(const unsigned num)
{
    return std::string{"user-"} + std::to_string(num);
}

void CtConfig::update_user_style(const unsigned num)
{
    const fs::path userStyleTemplateFilepath = fs::get_cherrytree_datadir() / "data" / CtConfig::UserStyleTemplate;
    if (not fs::is_regular_file(userStyleTemplateFilepath)) {
        spdlog::warn("Unexp missing {}", userStyleTemplateFilepath.c_str());
        return;
    }
    const fs::path userStyleDirpath = fs::get_cherrytree_config_styles_dirpath();
    if (not fs::is_directory(userStyleDirpath)) {
        if (g_mkdir_with_parents(userStyleDirpath.c_str(), 0755) < 0) {
            spdlog::warn("Could not create config dir {}", userStyleDirpath.c_str());
            return;
        }
    }
    std::string userStyleText = Glib::file_get_contents(userStyleTemplateFilepath.string());
    const unsigned i = num-1;
    userStyleText = str::replace(userStyleText, "_userStyleId_", CtConfig::get_user_style_id(num));
    userStyleText = str::replace(userStyleText, "_userStyleTextFg_", userStyleTextFg[i]);
    userStyleText = str::replace(userStyleText, "_userStyleTextBg_", userStyleTextBg[i]);
    userStyleText = str::replace(userStyleText, "_userStyleSelectionFg_", userStyleSelectionFg[i]);
    userStyleText = str::replace(userStyleText, "_userStyleSelectionBg_", userStyleSelectionBg[i]);
    userStyleText = str::replace(userStyleText, "_userStyleCursor_", userStyleCursor[i]);
    userStyleText = str::replace(userStyleText, "_userStyleCurrentLineBg_", userStyleCurrentLineBg[i]);
    userStyleText = str::replace(userStyleText, "_userStyleLineNumbersFg_", userStyleLineNumbersFg[i]);
    userStyleText = str::replace(userStyleText, "_userStyleLineNumbersBg_", userStyleLineNumbersBg[i]);
    const fs::path userStyleFilepath = fs::get_cherrytree_config_user_style_filepath(num);
    Glib::file_set_contents(userStyleFilepath.string(), userStyleText);
}

Gdk::RGBA CtConfig::get_rt_bg_color() const
{
    return get_style_scheme_bg_color(rtStyleScheme);
}

Gdk::RGBA CtConfig::get_rt_fg_color() const
{
    return get_style_scheme_fg_color(rtStyleScheme);
}

Gdk::RGBA CtConfig::get_style_scheme_fg_color(const std::string& scheme_name) const
{
    if (g_str_has_prefix(scheme_name.c_str(), "user-")) {
        try {
            int num = std::stoi(scheme_name.substr(5));
            if (num >= 1 && num <= static_cast<int>(CtConst::NUM_USER_STYLES)) {
                Gdk::RGBA rgba;
                if (rgba.set(userStyleTextFg[num - 1])) {
                    return rgba;
                }
            }
        }
        catch (...) {}
    }

    GtkSourceStyleSchemeManager* pGtkSourceStyleSchemeManager = gtk_source_style_scheme_manager_get_default();
    if (pGtkSourceStyleSchemeManager) {
        GtkSourceStyleScheme* pScheme = gtk_source_style_scheme_manager_get_scheme(pGtkSourceStyleSchemeManager, scheme_name.c_str());
        if (pScheme) {
            GtkSourceStyle* pStyle = gtk_source_style_scheme_get_style(pScheme, "text");
            if (pStyle) {
                gchar* fg_str = nullptr;
                gboolean fg_set = FALSE;
                g_object_get(pStyle, "foreground", &fg_str, "foreground-set", &fg_set, NULL);
                if (fg_set && fg_str) {
                    Gdk::RGBA rgba;
                    bool ok = rgba.set(fg_str);
                    g_free(fg_str);
                    if (ok) {
                        return rgba;
                    }
                }
            }
        }
    }

    Gdk::RGBA default_fg;
    default_fg.set("#000000");
    return default_fg;
}

Gdk::RGBA CtConfig::get_style_scheme_bg_color(const std::string& scheme_name) const
{
    if (g_str_has_prefix(scheme_name.c_str(), "user-")) {
        try {
            int num = std::stoi(scheme_name.substr(5));
            if (num >= 1 && num <= static_cast<int>(CtConst::NUM_USER_STYLES)) {
                Gdk::RGBA rgba;
                if (rgba.set(userStyleTextBg[num - 1])) {
                    return rgba;
                }
            }
        }
        catch (...) {}
    }

    GtkSourceStyleSchemeManager* pGtkSourceStyleSchemeManager = gtk_source_style_scheme_manager_get_default();
    if (pGtkSourceStyleSchemeManager) {
        GtkSourceStyleScheme* pScheme = gtk_source_style_scheme_manager_get_scheme(pGtkSourceStyleSchemeManager, scheme_name.c_str());
        if (pScheme) {
            GtkSourceStyle* pStyle = gtk_source_style_scheme_get_style(pScheme, "text");
            if (pStyle) {
                gchar* bg_str = nullptr;
                gboolean bg_set = FALSE;
                g_object_get(pStyle, "background", &bg_str, "background-set", &bg_set, NULL);
                if (bg_set && bg_str) {
                    Gdk::RGBA rgba;
                    bool ok = rgba.set(bg_str);
                    g_free(bg_str);
                    if (ok) {
                        return rgba;
                    }
                }
            }
        }
    }

    Gdk::RGBA default_bg;
    default_bg.set("#ffffff");
    return default_bg;
}


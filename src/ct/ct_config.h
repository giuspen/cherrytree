/*
 * ct_config.h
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

#include <unordered_map>
#include <vector>
#include <glibmm.h>
#include <gdkmm/rgba.h>
#include "ct_const.h"
#include "ct_types.h"
#include "ct_filesystem.h"

class CtConfig
{
public:
    static CtConfig* GetCtConfig(); /* This is the core instance which is unique and lives with the app */
    CtConfig(const std::string filepath); /* This is a temporary instance (used for e.g. import) */

    static const fs::path ConfigFilename;
    static const fs::path PrintPageSetupFilename;
    static const fs::path LangFilename;
    static const fs::path LogFilename;
    static const fs::path ConfigLanguageSpecsDirname;
    static const fs::path ConfigStylesDirname;
    static const fs::path ConfigIconsDirname;
    static const fs::path UserStyleTemplate;

    bool getInitLoadFromFileOk() { return _initLoadFromFileOk; }
    bool write_to_file(const std::string filepath = "");

    // The saved menu layout wins over the defaults and there is no config
    // versioning, so a menu entry added by a new version stays invisible to
    // everyone who already has a config file. This splices a missing group in
    // after an anchor entry, leaving any customisation alone. Static so it can
    // be unit tested on its own.
    static void ensure_ui_list_has_group(std::string& rUiList,
                                         const std::string& probeId,
                                         const std::string& groupToInsert,
                                         const std::string& afterAnchor);
    void move_from_tmp();

    void update_user_style(const unsigned num);
    static std::string get_user_style_id(const unsigned num);

    Gdk::RGBA get_rt_bg_color() const;
    Gdk::RGBA get_rt_fg_color() const;
    Gdk::RGBA get_style_scheme_bg_color(const std::string& scheme_name) const;
    Gdk::RGBA get_style_scheme_fg_color(const std::string& scheme_name) const;

    // [state]
    CtRecentDocsRestore                         recentDocsRestore;
    std::map<std::string, std::string>          rescuedDocs; // a copy made at the end of a session -> its document, empty when it had no file
    std::set<std::string>                       rescuedUntold; // the copies that no message has named yet
    // The document of which this file is a copy made at the end of a session, empty when it had no file
    std::optional<std::string> get_original_of_rescued(const fs::path& filepath) const;
    bool                                        toolbarVisible{true};
    bool                                        statusbarVisible{true};
    bool                                        treeLinesVisible{false};
    bool                                        winIsMaximised{true};
    int                                         winRect[4]{10, 10, 963, 630};
    int                                         hpanedPos{349};
    int                                         vpanedPos{450};
    bool                                        treeVisible{true};
    bool                                        vteVisible{false};
    bool                                        menubarVisible{true};
    bool                                        timelinePanelVisible{false};
    int                                         hpanedRightPos{555};
    CtRecentDocsFilepaths                       recentDocsFilepaths;
    CtLatestSearches                            latestSearches;
    CtLatestSearches                            latestReplaces;
    bool                                        storeLatestSearches{true};
    std::string                                 pickDirImport;
    std::string                                 pickDirExport;
    std::string                                 pickDirFile;
    std::string                                 pickDirImg;
    std::string                                 pickDirCsv;
    std::string                                 pickDirCbox;
    std::string                                 linkType{CtConst::LINK_TYPE_WEBS};
#if defined(_WIN32) || defined(__APPLE__)
    // in windows when you click on the taskbar it doesn't minimise correctly with menubarInTitlebar
    // the mac os just doesn't look good with this
    bool                                        menubarInTitlebar{false};
#else
    bool                                        menubarInTitlebar{true};
#endif
    bool                                        showNodeNameHeader{false};
    bool                                        showNodeNameLabel{true};
    int                                         nodesOnNodeNameHeader{8};
    bool                                        nodesOnNodeNameHeaderAutoSize{true};
    bool                                        nodesOnNodeNameHeaderFIFO{true};
    bool                                        nodeNameHeaderFullWidth{true};
    bool                                        timelineEnabled{true};
    int                                         timelineMaxUseDays{30};
    int                                         timelineReplayCycles{3};
    std::string                                 timelineHighlightColor{"#f9f06b"};
    bool                                        timelineShowIcons{true};
    bool                                        timelineShowVisits{true};
    int                                         timelineUseDay{0};
    std::string                                 timelineLastOpenDate;
    bool                                        agentAccessEnabled{false};
    bool                                        agentConfirmDeletions{true};
    int                                         maxMatchesInPage{500};
    int                                         toolbarIconSize{4};
    int                                         multipleWordsSearchType{0}; // 0: exact match, 1: disregard order (AND), 2: match any (OR)
    Glib::ustring                               currColour_fg;
    Glib::ustring                               currColour_bg;
    Glib::ustring                               currColour_nn;
    CtColoursUserPalette                        coloursUserPalette;

    // [tree]
    CtRestoreExpColl                            restoreExpColl{CtRestoreExpColl::ALL_COLL};
    bool                                        nodesBookmExp{false};
    std::string                                 nodesIcons{CtConst::NODE_ICON_TYPE_CHERRY};
    bool                                        auxIconHide{false};
    int                                         defaultIconText{CtConst::NODE_ICON_BULLET_ID};
    int                                         lastIconSel{CtConst::NODE_ICON_SEL_DEFAULT};
    bool                                        treeRightSide{false};
    bool                                        cherryWrapEnabled{false};
    int                                         cherryWrapWidth{130};
    bool                                        treeClickFocusText{true};
    bool                                        treeClickExpand{false};

    // [editor]
    std::string                                 syntaxHighlighting{CtConst::RICH_TEXT_ID};
    std::string                                 autoSynHighl{CtConst::SYN_HIGHL_SHELL};
    std::string                                 rtStyleScheme{"user-1"};
    std::string                                 ptStyleScheme{"user-2"};
    std::string                                 taStyleScheme{"user-2"};
    std::string                                 coStyleScheme{"cobalt-darkened"};
    bool                                        enableSpellCheck{false};
    std::string                                 spellCheckLang{"en_GB"};
    bool                                        showLineNumbers{false};
    bool                                        scrollBeyondLastLine{true};
    bool                                        spacesInsteadTabs{false};
    int                                         cursorBlink{2}; /* 0=off, 1=on, 2=system theme */
    int                                         overlayScroll{2}; /* 0=off, 1=on, 2=system theme */
    int                                         scrollSliderMin{14}; /* 0=system theme, >0=pixels */
    int                                         textMarginLeft{7};
    int                                         textMarginRight{7};
    int                                         tabsWidth{4};
    int                                         anchorSize{20};
    int                                         latexSizeDpi{200};
    int                                         embfileIconSize{48};
    bool                                        embfileShowFileName{true};
#if defined(_WIN32) || defined(__APPLE__)
    int8_t                                      objectNoSelOnClick{0};
#else
    int8_t                                      objectNoSelOnClick{-1};
#endif
    bool                                        embfileMFNameOnDisk{false};
    int                                         embfileMaxSize{10};
    bool                                        imageSizeUnitPixels{false};
    bool                                        lineWrapping{false};
    bool                                        autoSmartQuotes{true};
    bool                                        urlAutoLink{true};
    bool                                        camelCaseAutoLink{true};
    bool                                        tripleClickParagraph{false};
    bool                                        doubleClickLink{false};
    bool                                        enableSymbolAutoreplace{true};
#ifdef MD_AUTO_REPLACEMENT
    bool                                        enableMdFormatting{false};
#endif // MD_AUTO_REPLACEMENT
    int                                         wrappingIndent{-14};
    bool                                        autoIndent{true};
    bool                                        codeExecConfirm{true};
    bool                                        codeExecVte{true};
    std::string                                 vteShell{CtConst::VTE_SHELL_DEFAULT};
    bool                                        rtShowWhiteSpaces{false};
    bool                                        ptShowWhiteSpaces{true};
    bool                                        rtHighlCurrLine{false};
    bool                                        ptHighlCurrLine{false};
    bool                                        rtHighlMatchBra{false};
    bool                                        ptHighlMatchBra{true};
    int                                         spaceAroundLines{0};
    int                                         relativeWrappedSpace{50};
    Glib::ustring                               hRule{CtConst::HORIZONTAL_RULE_DEFAULT};
    CtStringSplittable                          specialChars{CtConst::SPECIAL_CHARS_DEFAULT};
    Glib::ustring                               lastSpecialChar{};
    CtStringSplittable                          selwordChars{CtConst::SELWORD_CHARS_DEFAULT};
    CtStringSplittable                          charsListbul{CtConst::CHARS_LISTBUL_DEFAULT};
    CtStringSplittable                          charsToc{CtConst::CHARS_TOC_DEFAULT};
    CtStringSplittable                          charsTodo{CtConst::CHARS_TODO_DEFAULT};
    CtStringSplittable                          chars_smart_dquote{CtConst::CHARS_SMART_DQUOTE_DEFAULT};
    CtStringSplittable                          chars_smart_squote{CtConst::CHARS_SMART_SQUOTE_DEFAULT};
    std::string                                 latestTagProp;
    std::string                                 latestTagVal;
    Glib::ustring                               timestampFormat{CtConst::TIMESTAMP_FORMAT_DEFAULT};
    bool                                        linksUnderline{true};
    bool                                        linksRelative{false};
    bool                                        weblinkCustomOn{false};
    bool                                        filelinkCustomOn{false};
    bool                                        folderlinkCustomOn{false};
#if defined(_WIN32)
    std::string                                 weblinkCustomAct{"rundll32.exe url.dll,FileProtocolHandler %s"};
    std::string                                 filelinkCustomAct{"explorer %s"};
    std::string                                 folderlinkCustomAct{"explorer %s"};
#elif defined(__APPLE__)
    std::string                                 weblinkCustomAct{"open %s"};
    std::string                                 filelinkCustomAct{"open %s"};
    std::string                                 folderlinkCustomAct{"open %s"};
#else
    std::string                                 weblinkCustomAct{"firefox %s"};
    std::string                                 filelinkCustomAct{"xdg-open %s"};
    std::string                                 folderlinkCustomAct{"xdg-open %s"};
#endif
    // [codebox]
    double                                      codeboxWidth{700};
    double                                      codeboxHeight{400};
    bool                                        codeboxWidthPixels{true};
    bool                                        codeboxLineNum{false};
    bool                                        codeboxMatchBra{false};
    std::string                                 codeboxSynHighl{CtConst::PLAIN_TEXT_ID};
    bool                                        codeboxAutoResizeH{false};
    bool                                        codeboxAutoResizeW{false};
    // not saved: the fit choices of the CodeBox dialog, -1 follow the preferences, 0 fixed, 1 fit content
    int                                         codeboxDlgAutoResizeH{-1};
    int                                         codeboxDlgAutoResizeW{-1};
    bool                                        codeboxWithToolbar{false};

    // [table]
    int                                         tableRows{3};
    int                                         tableColumns{3};
    int                                         tableColWidthDefault{200};
    // 25 px is enough vertical room for a default rt font line; rich tables
    // pick this up in ct_actions_edit.cc as the row min-height. Light/heavy
    // tables ignore this value (the dialog spinbutton is disabled for them).
    int                                         tableRowHeightDefault{25};
    int                                         tableCellsGoLight{CtConst::ADVISED_TABLE_LIGHT_HEAVY};

    // [fonts]
    Glib::ustring                               rtFont{CtConst::FONT_RT_DEFAULT};
    int                                         rtResetFontSize{12};
    Glib::ustring                               ptFont{CtConst::FONT_PT_DEFAULT};
    int                                         ptResetFontSize{0};
    Glib::ustring                               treeFont{CtConst::FONT_TREE_DEFAULT};
    int                                         treeResetFontSize{0};
    Glib::ustring                               codeFont{CtConst::FONT_CODE_DEFAULT};
    int                                         codeResetFontSize{0};
    Glib::ustring                               vteFont{CtConst::FONT_VTE_DEFAULT};
    Glib::ustring                               fallbackFontFamily{"Sans"};
    bool                                        msDedicatedFont{false};
    Glib::ustring                               monospaceFont{CtConst::FONT_MS_DEFAULT};
    int                                         msResetFontSize{0};

    // [colors]
    std::string                                 ttDefFg{CtConst::TREE_TEXT_LIGHT_FG};
    std::string                                 ttDefBg{CtConst::TREE_TEXT_LIGHT_BG};
    std::string                                 ttSelFg{CtConst::TREE_TEXT_LIGHT_BG};
    std::string                                 ttSelBg{CtConst::TREE_TEXT_SEL_BG};
    std::string                                 monospaceFg{CtConst::DEFAULT_MONOSPACE_FG};
    std::string                                 monospaceBg;
    CtScalableTag                               scalableH1{CtConst::SCALABLE_H1_DEFAULT};
    CtScalableTag                               scalableH2{CtConst::SCALABLE_H2_DEFAULT};
    CtScalableTag                               scalableH3{CtConst::SCALABLE_H3_DEFAULT};
    CtScalableTag                               scalableH4{CtConst::SCALABLE_H4_DEFAULT};
    CtScalableTag                               scalableH5{CtConst::SCALABLE_H5_DEFAULT};
    CtScalableTag                               scalableH6{CtConst::SCALABLE_H6_DEFAULT};
    CtScalableTag                               scalableSmall{CtConst::SCALABLE_SMALL_DEFAULT};
    std::string                                 colLinkWebs{CtConst::COLOR_48_LINK_WEBS};
    std::string                                 colLinkNode{CtConst::COLOR_48_LINK_NODE};
    std::string                                 colLinkFile{CtConst::COLOR_48_LINK_FILE};
    std::string                                 colLinkFold{CtConst::COLOR_48_LINK_FOLD};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleTextFg{CtConst::USER_STYLE_TEXT_FG};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleTextBg{CtConst::USER_STYLE_TEXT_BG};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleSelectionFg{CtConst::USER_STYLE_SELECTION_FG};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleSelectionBg{CtConst::USER_STYLE_SELECTION_BG};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleCursor{CtConst::USER_STYLE_CURSOR};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleCurrentLineBg{CtConst::USER_STYLE_CURRENT_LINE_BG};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleLineNumbersFg{CtConst::USER_STYLE_LINE_NUMBERS_FG};
    std::array<std::string,CtConst::NUM_USER_STYLES> userStyleLineNumbersBg{CtConst::USER_STYLE_LINE_NUMBERS_BG};

    // [misc]
    std::string                                 toolbarUiList{CtConst::TOOLBAR_VEC_DEFAULT};
    std::string                                 menubarTopLevelOrder{CtConst::MENUBAR_TOP_LEVEL_DEFAULT};
    std::string                                 menubarFileUiList{CtConst::MENUBAR_FILE_DEFAULT};
    std::string                                 menubarEditUiList{CtConst::MENUBAR_EDIT_DEFAULT};
    std::string                                 menubarInsertUiList{CtConst::MENUBAR_INSERT_DEFAULT};
    std::string                                 menubarFormatUiList{CtConst::MENUBAR_FORMAT_DEFAULT};
    std::string                                 menubarToolsUiList{CtConst::MENUBAR_TOOLS_DEFAULT};
    std::string                                 menubarTreeUiList{CtConst::MENUBAR_TREE_DEFAULT};
    std::string                                 menubarSearchUiList{CtConst::MENUBAR_SEARCH_DEFAULT};
    std::string                                 menubarViewUiList{CtConst::MENUBAR_VIEW_DEFAULT};
    std::string                                 menubarHelpUiList{CtConst::MENUBAR_HELP_DEFAULT};
    std::string                                 popupTextUiList{CtConst::POPUP_TEXT_DEFAULT};
    std::string                                 popupCodeUiList{CtConst::POPUP_CODE_DEFAULT};
    std::string                                 popupImageUiList{CtConst::POPUP_IMAGE_DEFAULT};
    std::string                                 popupLatexUiList{CtConst::POPUP_LATEX_DEFAULT};
    std::string                                 popupAnchorUiList{CtConst::POPUP_ANCHOR_DEFAULT};
    std::string                                 popupEmbfileUiList{CtConst::POPUP_EMBFILE_DEFAULT};
    std::string                                 popupTerminalUiList{CtConst::POPUP_TERMINAL_DEFAULT};
    std::string                                 popupLinkUiList{CtConst::POPUP_LINK_DEFAULT};
    std::string                                 popupCodeboxUiList{CtConst::POPUP_CODEBOX_DEFAULT};
    std::string                                 popupTableCellUiList{CtConst::POPUP_TABLE_CELL_DEFAULT};
    std::string                                 popupNodeUiList{CtConst::POPUP_NODE_DEFAULT};
    bool                                        bookmarksInTopMenu{true};
    bool                                        treeTooltips{true};
    bool                                        menusTooltips{true};
    bool                                        toolbarTooltips{true};
    bool                                        systrayOn{false};
    bool                                        startOnSystray{false};
    bool                                        autosaveOn{true};
    int                                         autosaveMinutes{10};
    int                                         protectedAreaLockMinutes{5};
    bool                                        checkVersion{false};
    bool                                        wordCountOn{true};
    bool                                        nodeSizeOn{true};
    bool                                        subnodesOn{true};
    bool                                        reloadDocLast{true};
    bool                                        rememberRecentDocs{true};
    bool                                        showStartDialog{true};
    bool                                        winTitleShowDocDir{true};
    bool                                        nodeNameHeaderShowFullPath{false};
    bool                                        modTimeSentinel{false};
    bool                                        backupCopy{true};
    int                                         backupNum{3};
    bool                                        autosaveOnQuit{false};
    bool                                        customBackupDirOn{false};
    std::string                                 customBackupDir{""};
    int                                         limitUndoableSteps{10};

    // [proxy]
    std::string                                 proxyUrlColonPort;
    std::string                                 proxyUsername;
    std::string                                 proxyPassword;

    // [keyboard]
    std::map<std::string, std::string>          customKbShortcuts;

    // [codexec_term]
    std::string                                 customCodexecTerm;

    // [codexec_type]
    std::map<std::string, std::string>          customCodexecType;

    // [codexec_ext]
    std::map<std::string, std::string>          customCodexecExt;

    // helpers
    const std::array<CtScalableTag*,7>          scalablesTags{&scalableH1, &scalableH2, &scalableH3,
                                                              &scalableH4, &scalableH5, &scalableH6,
                                                              &scalableSmall};

protected:
    CtConfig(); /* This is the core instance which is unique and lives with the app */

    template<class String> bool _populate_string_from_keyfile(std::string key, String* pTarget) {
        bool gotIt{false};
        if (_uKeyFile->has_group(_currentGroup) && _uKeyFile->has_key(_currentGroup, key)) {
            try {
                *pTarget = _uKeyFile->get_string(_currentGroup, key);
                gotIt = true;
            }
            catch (Glib::KeyFileError& kferror) {
                _unexpected_keyfile_error(key.c_str(), kferror);
            }
        }
        return gotIt;
    }
    bool _populate_bool_from_keyfile(const gchar* key, bool* pTarget);

    template<typename IntType>
    bool _populate_int_from_keyfile(const gchar* key, IntType* pTarget) {
        bool gotIt{false};
        if (_uKeyFile->has_group(_currentGroup) && _uKeyFile->has_key(_currentGroup, key)) {
            try {
                *pTarget = static_cast<IntType>(_uKeyFile->get_integer(_currentGroup, key));
                gotIt = true;
            }
            catch (Glib::KeyFileError& kferror) {
                _unexpected_keyfile_error(key, kferror);
            }
        }
        return gotIt;
    }

    bool _populate_double_from_keyfile(const gchar* key, double* pTarget);
    void _populate_map_from_current_group(std::map<std::string, std::string>* pTarget);
    void _populate_current_group_from_map(const std::map<std::string, std::string>& map);
    void _populate_data_from_keyfile();
    void _populate_keyfile_from_data();
    void _unexpected_keyfile_error(const gchar* key, const Glib::KeyFileError& kferror);

    bool _load_from_file();
    void _ensure_user_styles_exist();

    static CtConfig* _pCtConfig;
    static std::mutex _getInstanceMutex;

    static const size_t _maxTempKeySize{20};

    gchar _tempKey[_maxTempKeySize];
#if GTKMM_MAJOR_VERSION >= 4
    Glib::RefPtr<Glib::KeyFile> _uKeyFile;
#else
    std::unique_ptr<Glib::KeyFile> _uKeyFile;
#endif
    std::string _currentGroup;
    bool _initLoadFromFileOk{false};

    const fs::path _configFilepath;
    const fs::path _configFilepathTmp;
};

/*
 * ct_app.cc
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

#include <glib/gstdio.h>
#ifndef _WIN32
#include <glib-unix.h>
#endif // not _WIN32
#include "ct_app.h"
#include "ct_agent_server.h"
#if GTKMM_MAJOR_VERSION >= 4 && defined(_WIN32)
#include <windows.h>
#include <gdk/win32/gdkwin32.h>
#endif
#include "ct_pref_dlg.h"
#include "ct_storage_control.h"
#include "config.h"
#include "ct_logging.h"
#include <iostream>
#include <stdexcept>

namespace {
void queue_focus_node(CtMainWin* pCtMainWin, const Glib::ustring& node_to_focus, const Glib::ustring& anchor_to_focus, gint64 node_id = 0)
{
    if (not pCtMainWin || (node_to_focus.empty() && node_id <= 0)) {
        return;
    }
    // Use idle_add to ensure the GUI has time to update before focusing.
    Glib::signal_idle().connect_once([pCtMainWin, node_to_focus, anchor_to_focus, node_id]() {
        CtTreeIter node = node_id > 0 ? pCtMainWin->get_tree_store().get_node_from_node_id(node_id)
                                      : pCtMainWin->get_tree_store().get_node_from_node_name(node_to_focus);
        if (node) {
            pCtMainWin->get_tree_view().set_cursor_safe(node);
            pCtMainWin->get_text_view().mm().grab_focus();
            if (not anchor_to_focus.empty()) {
                pCtMainWin->get_ct_actions()->current_node_scroll_to_anchor(anchor_to_focus);
            }
        }
        else if (node_id > 0) {
            spdlog::warn("{} No node with ID {} found.", __FUNCTION__, node_id);
        }
        else {
            spdlog::warn("{} No node named '{}' found.", __FUNCTION__, node_to_focus.c_str());
        }
    });
}

#if GTKMM_MAJOR_VERSION >= 4 && defined(_WIN32)
void present_main_window(Gtk::Window* pWindow)
{
    if (not pWindow) {
        return;
    }

    pWindow->set_visible(true);
    pWindow->present();

    auto retries = std::make_shared<int>(12);
    Glib::signal_timeout().connect([pWindow, retries]() {
        GdkSurface* pSurface = gtk_native_get_surface(GTK_NATIVE(pWindow->gobj()));
        if (not pSurface || not gdk_surface_get_mapped(pSurface)) {
            return --(*retries) > 0;
        }
        if (not gdk_win32_surface_is_win32(pSurface)) {
            return false;
        }

        HWND hwnd = gdk_win32_surface_get_handle(pSurface);
        if (not hwnd) {
            return --(*retries) > 0;
        }

        ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOWNORMAL);
        if (not SetForegroundWindow(hwnd)) {
            HWND fg_hwnd = GetForegroundWindow();
            DWORD fg_tid = fg_hwnd ? GetWindowThreadProcessId(fg_hwnd, nullptr) : 0;
            DWORD app_tid = GetCurrentThreadId();
            if (fg_tid && fg_tid != app_tid) {
                if (AttachThreadInput(fg_tid, app_tid, TRUE)) {
                    BringWindowToTop(hwnd);
                    SetForegroundWindow(hwnd);
                    AttachThreadInput(fg_tid, app_tid, FALSE);
                }
            }
        }
        SetActiveWindow(hwnd);
        return false;
    }, 50);
}
#else
void present_main_window(Gtk::Window* pWindow)
{
    if (pWindow) {
        pWindow->present();
    }
}
#endif
} // namespace

#if GTKMM_MAJOR_VERSION >= 4
CtApp::CtApp(const Glib::ustring application_id_postfix, Gio::Application::Flags flags)
 : Gtk::Application{Glib::ustring{"net.giuspen.cherrytree_docmodel"} + application_id_postfix, Gio::Application::Flags::HANDLES_OPEN | Gio::Application::Flags::HANDLES_COMMAND_LINE | flags}
#else
CtApp::CtApp(const Glib::ustring application_id_postfix, Gio::ApplicationFlags flags)
 : Gtk::Application{Glib::ustring{"net.giuspen.cherrytree_docmodel"} + application_id_postfix, Gio::APPLICATION_HANDLES_OPEN | Gio::APPLICATION_HANDLES_COMMAND_LINE | flags}
#endif
 , _pCtConfig{CtConfig::GetCtConfig()}
{
#if GTK_SOURCE_MAJOR_VERSION >= 4
    gtk_source_init();
#endif

    // action to call from second instance
    // user wanted to create a new window from command line
    add_action("new_window", [&]() {
        _new_window = true;
    });

    // action to call from second instance or command line to focus a node (#2813)
    auto focus_node_action = Gio::SimpleAction::create("focus_node", Glib::VariantType("as"));
    focus_node_action->signal_activate().connect([this](const Glib::VariantBase& parameter) {
        auto args = Glib::VariantBase::cast_dynamic<Glib::Variant<std::vector<Glib::ustring>>>(parameter).get();
        if (args.empty()) {
            return;
        }
        Glib::ustring node_to_focus = args.at(0);
        Glib::ustring anchor_to_focus = args.size() > 1 ? args.at(1) : Glib::ustring{};
        // Delay to let on_open/on_activate present the target window first
        Glib::signal_idle().connect_once([this, node_to_focus, anchor_to_focus]() {
            // Find the most recently presented window (last in list or active)
            CtMainWin* pTargetWin = nullptr;
            for (Gtk::Window* pWin : get_windows()) {
                if (pWin->get_visible()) {
                    if (CtMainWin* pCtMainWin = dynamic_cast<CtMainWin*>(pWin)) {
                        pTargetWin = pCtMainWin; // Keep updating to get the last one
                        if (pWin->is_active()) break; // Active window takes priority
                    }
                }
            }
            if (pTargetWin) {
                queue_focus_node(pTargetWin, node_to_focus, anchor_to_focus);
            }
        });
    });
    add_action(focus_node_action);

#if defined(__APPLE__) && GTKMM_MAJOR_VERSION < 4
    // GTK receives from macOS the documents to open and the request to quit only with this property
    property_register_session() = true;
    // "Quit" of the Dock and of the menu of the app: offer to save the changes first
    add_action("quit", [this]() {
        close_all_windows(false/*fromKillCallback*/);
    });
#endif /* __APPLE__ && GTKMM_MAJOR_VERSION < 4 */

    _add_main_option_entries();
    signal_handle_local_options().connect(sigc::mem_fun(*this, &CtApp::_on_handle_local_options), false);

    // This is normally called for us... but after the "handle_local_options" signal is emitted. If
    // we want to rely on actions for handling options, we need to call it here. This appears to
    // have no unwanted side-effect. It will also trigger the call to on_startup().
    register_application();

#if GTKMM_MAJOR_VERSION < 4
    // where the desktop has a session manager, it tells when the session ends
    g_object_set(G_OBJECT(gobj()), "register-session", TRUE, nullptr);
    if (g_signal_lookup("query-end", G_OBJECT_TYPE(gobj()))) {
        g_signal_connect(gobj(), "query-end", G_CALLBACK(+[](GtkApplication*, gpointer pData) { static_cast<CtApp*>(pData)->save_unsaved(); }), this);
    }
#endif
}

CtApp::~CtApp()
{
    CtAgentServer::instance().stop();
}

/*static*/Glib::RefPtr<CtApp> CtApp::create(const Glib::ustring application_id_postfix)
{
#if GTKMM_MAJOR_VERSION >= 4
    return Glib::make_refptr_for_instance<CtApp>(new CtApp{application_id_postfix});
#else
    return Glib::RefPtr<CtApp>(new CtApp{application_id_postfix});
#endif
}

static CtApp* _pCtApp{nullptr};
static void kill_callback_handler(int signum)
{
    spdlog::debug("{} {}", __FUNCTION__, signum);
    _pCtApp->close_all_windows(true/*fromKillCallback*/);
}

#ifndef _WIN32
// In the main loop: a signal can come in the middle of anything
static gboolean kill_callback_in_main_loop(gpointer)
{
    _pCtApp->close_all_windows(true/*fromKillCallback*/);
    return G_SOURCE_REMOVE;
}
#endif // not _WIN32

// small optimization: second instance doesn't need all UI initialization, so we call it on the real startup
void CtApp::_on_startup()
{
    if (_initDone) return;
    _initDone = true;

#if defined(_WIN32)
    (void)fs::alter_TEXMFROOT_env_var();
    (void)fs::alter_PATH_env_var();
#endif // _WIN32

    const fs::path config_dir = fs::get_cherrytree_configdir();
    if (not fs::exists(config_dir)) {
        if (g_mkdir_with_parents(config_dir.c_str(), 0755) < 0) {
            spdlog::warn("Could not create config dir {}", config_dir.c_str());
        }
    }

    const fs::path user_dir_icons = fs::get_cherrytree_config_icons_dirpath();
    if (not fs::exists(fs::get_cherrytree_config_filepath()) and not fs::exists(user_dir_icons)) {
        // first start: the light theme icons are the default
        fs::set_cherrytree_config_icons("Breeze_Light_icons");
    }
#if GTKMM_MAJOR_VERSION >= 4
    _rIcontheme = Gtk::IconTheme::get_for_display(Gdk::Display::get_default());
    _rIcontheme->add_search_path(user_dir_icons.string());
#else
    _rIcontheme = Gtk::IconTheme::get_default();
    _rIcontheme->append_search_path(user_dir_icons.string());
#endif
    _rIcontheme->add_resource_path("/icons/");
    //_print_gresource_icons();

    _uCtTmp.reset(new CtTmp{});
    //std::cout << _uCtTmp->get_root_dirpath() << std::endl;

    _rTextTagTable = Gtk::TextTagTable::create();

    GtkSourceLanguageManager* pGtkSourceLanguageManager = gtk_source_language_manager_get_default();
    const gchar * const * pLMSearchPath = gtk_source_language_manager_get_search_path(pGtkSourceLanguageManager);
    std::vector<gchar const *> langSearchPath;
    for (auto pPath = pLMSearchPath; *pPath; ++pPath) {
        langSearchPath.push_back(*pPath);
    }
    fs::path ctLanguageSpecsData = fs::get_cherrytree_datadir() / CtConfig::ConfigLanguageSpecsDirname;
    langSearchPath.push_back(ctLanguageSpecsData.c_str());
    fs::path ctLanguageSpecsConfig = fs::get_cherrytree_config_language_specs_dirpath();
    langSearchPath.push_back(ctLanguageSpecsConfig.c_str());
    langSearchPath.push_back(nullptr);
    /* At the moment this function can be called only before the language files are loaded for the first time.
       In practice to set a custom search path for a GtkSourceLanguageManager, you have to call this function right after creating it. */
    _pGtkSourceLanguageManager = gtk_source_language_manager_new();
    gtk_source_language_manager_set_search_path(_pGtkSourceLanguageManager, (gchar **)langSearchPath.data());

    GtkSourceStyleSchemeManager* pGtkSourceStyleSchemeManager = gtk_source_style_scheme_manager_get_default();
    fs::path ctStylesData = fs::get_cherrytree_datadir() / CtConfig::ConfigStylesDirname;
    gtk_source_style_scheme_manager_append_search_path(pGtkSourceStyleSchemeManager, ctStylesData.c_str());
    fs::path ctStylesConfig = fs::get_cherrytree_config_styles_dirpath();
    gtk_source_style_scheme_manager_append_search_path(pGtkSourceStyleSchemeManager, ctStylesConfig.c_str());

    _rCssProvider = Gtk::CssProvider::create();

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    _uCtStatusIcon.reset(new CtStatusIcon{*this, _pCtConfig});
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

    if (not _no_gui) {
        _pCtApp = this;
#ifdef _WIN32
        signal(SIGTERM, kill_callback_handler); // kill/killall
        signal(SIGINT, kill_callback_handler);  // Ctrl+C
#else
        g_unix_signal_add(SIGTERM, kill_callback_in_main_loop, nullptr); // kill/killall, the end of the session
        g_unix_signal_add(SIGINT, kill_callback_in_main_loop, nullptr);  // Ctrl+C
        g_unix_signal_add(SIGHUP, kill_callback_in_main_loop, nullptr);  // user’s terminal disconnected
        signal(SIGQUIT, kill_callback_handler); // Ctrl+Backslash
#endif // not _WIN32
        // SIGKILL cannot be handled or ignored, and is therefore always fatal

        if (_pCtConfig->agentAccessEnabled) {
            std::string error;
            if (not CtAgentServer::instance().start(error)) {
                spdlog::warn("AI agent access not available: {}", error);
            }
        }
    }
}

void CtApp::on_activate()
{
    _on_startup();

#if defined(__APPLE__) && GTKMM_MAJOR_VERSION < 4
    // The document that the user double-clicked arrives as an event just after the start.
    // Wait shortly for it, so that on_open() shows it in the first window.
    for (int i = 0; i < 20 and get_windows().empty(); ++i) {
        if (not g_main_context_iteration(nullptr, FALSE/*may_block*/)) {
            g_usleep(10000);
        }
    }
#endif /* __APPLE__ && GTKMM_MAJOR_VERSION < 4 */

    if (get_windows().size() == 0) {
        // start of main instance
        CtMainWin* pAppWindow = _create_window();
        if (_pCtConfig->reloadDocLast && not _pCtConfig->recentDocsFilepaths.empty()) {
            Glib::RefPtr<Gio::File> r_file = Gio::File::create_for_path(_pCtConfig->recentDocsFilepaths.front().string());
            if (r_file->query_exists()) {
                const std::string canonicalPath = fs::canonical(r_file->get_path()).string();
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
                if (not pAppWindow->start_on_systray_is_active())
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
                {
                    if (not pAppWindow->file_open(canonicalPath, ""/*node*/, ""/*anchor*/, _password)) {
                        spdlog::warn("{} Couldn't open file: {}", __FUNCTION__, canonicalPath);
                    }
                }
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
                else {
                    pAppWindow->start_on_systray_delayed_file_open_set(canonicalPath, ""/*node*/, ""/*anchor*/);
                }
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
            }
            else {
                const fs::path last_doc_path{_pCtConfig->recentDocsFilepaths.front()};
                spdlog::info("{} Last doc not found: {}", __FUNCTION__, last_doc_path.string());
                _pCtConfig->recentDocsFilepaths.move_or_push_back(last_doc_path);
                pAppWindow->menu_set_items_recent_documents();
            }
        }
        if (_pCtConfig->checkVersion) {
            pAppWindow->get_ct_actions()->check_for_newer_version();
        }
        _tell_of_rescued(pAppWindow, pAppWindow->get_ct_storage()->get_file_path().string());
        pAppWindow->maybe_show_start_dialog();
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
        if (not pAppWindow->start_on_systray_is_active())
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
        {
            present_main_window(pAppWindow);
        }
    }
    else {
        // start of the second instance
        if (_new_window) {
            CtMainWin* new_window = _create_window();
            present_main_window(new_window);
            new_window->maybe_show_start_dialog();
        }
        else {
            Gtk::Window* any_shown_win = nullptr;
            for (Gtk::Window* pWin : get_windows()) {
                if (pWin->get_visible()) {
                    any_shown_win = pWin;
                }
            }
            if (any_shown_win) {
                present_main_window(any_shown_win);
                // Handle node focusing if --node option was provided
                if (not _node_to_focus.empty()) {
                    CtMainWin* pCtMainWin = dynamic_cast<CtMainWin*>(any_shown_win);
                    if (pCtMainWin) {
                        queue_focus_node(pCtMainWin, _node_to_focus, _anchor_to_focus);
                    }
                }
            }
            else {
                // all windows are hidden, show them
                // also it fixes an issue with a missing systray
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
                systray_show_hide_windows();
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
            }
        }
    }
    _new_window = false; // reset for future calls
    _node_to_focus.clear(); // reset for future calls
    _anchor_to_focus.clear(); // reset for future calls
}

int CtApp::on_command_line(const Glib::RefPtr<Gio::ApplicationCommandLine>& command_line)
{
    const auto options = command_line->get_options_dict();
    const bool duplicate = options->contains("duplicate");
    const bool has_node_id = options->contains("node-id");
    if (duplicate and not has_node_id) {
        command_line->printerr("--duplicate requires --node-id\n");
        return 2;
    }
    if (options->contains("name") and not duplicate) {
        command_line->printerr("--name requires --duplicate\n");
        return 2;
    }
    if (has_node_id and options->contains("node")) {
        command_line->printerr("Use either --node or --node-id, not both\n");
        return 2;
    }
    if (has_node_id and (options->contains("export_to_html_dir") or
                         options->contains("export_to_txt_dir") or
                         options->contains("export_to_pdf_dir"))) {
        command_line->printerr("--node-id cannot be combined with export options\n");
        return 2;
    }

    gint64 source_id{0};
    if (has_node_id) {
        Glib::ustring id_text;
        options->lookup_value("node-id", id_text);
        try {
            const std::string input{id_text.c_str()};
            std::size_t end{0};
            const auto parsed = std::stoll(input, &end, 10);
            if (end != input.size() or parsed <= 0) throw std::invalid_argument("node id");
            source_id = parsed;
        }
        catch (const std::exception&) {
            command_line->printerr("--node-id requires a positive numeric node ID\n");
            return 2;
        }
    }

    if (duplicate) {
        Glib::ustring new_name;
        const bool rename = options->lookup_value("name", new_name);
        if (rename and new_name.empty()) {
            command_line->printerr("The new node name must not be empty\n");
            return 2;
        }
        if (rename and (new_name.find('\n') != Glib::ustring::npos or new_name.find('\r') != Glib::ustring::npos)) {
            command_line->printerr("The new node name must not contain newlines\n");
            return 2;
        }

        int argc = 0;
        char** argv = command_line->get_arguments(argc);
        Glib::RefPtr<Gio::File> file;
        if (argc == 2) file = command_line->create_file_for_arg(argv[1]);
        g_strfreev(argv);
        if (not file) {
            command_line->printerr("Specify exactly one CherryTree document\n");
            return 2;
        }

        // Support unencrypted documents (.ctb, .ctd, or multifile directory):
        // encrypted saves can finish asynchronously after save() returns.
        std::string path;
        try {
            path = fs::canonical(file->get_path()).string();
            const CtDocType doc_type = fs::is_directory(path) ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(path);
            const CtDocEncrypt doc_encrypt = fs::is_directory(path) ? CtDocEncrypt::False : fs::get_doc_encrypt_from_file_ext(path);
            if (CtDocEncrypt::True == doc_encrypt) {
                command_line->printerr("This CLI operation currently supports only unencrypted documents\n");
                return 2;
            }
            if (CtDocType::None == doc_type or (not fs::is_directory(path) and not fs::is_regular_file(path))) {
                command_line->printerr("Unsupported document format. Specify an unencrypted CherryTree document (.ctb, .ctd, or directory)\n");
                return 2;
            }
        }
        catch (const std::exception&) {
            command_line->printerr("Document not found or path is invalid\n");
            return 2;
        }

        _on_startup();
        CtMainWin* win = _get_window_by_path(path);
        const bool temporary_window = not win;
        if (temporary_window) {
            win = _create_window(true/*no_gui*/);
            if (not win->file_open(path, "", "", "")) {
                win->force_exit() = true;
                remove_window(*win);
                command_line->printerr("Could not open the CherryTree document\n");
                return 1;
            }
        }

        int status = 1;
        gint64 new_id = 0;
        Glib::ustring error;
        if (not win->get_timeline_panel()->stop_replay()) {
            error = "The timeline is showing past content; try again";
        }
        else if (win->get_file_save_needed()) {
            error = "Document contains unsaved changes; save it before using this command";
        }
        else {
            new_id = win->get_ct_actions()->node_duplicate_cli(source_id, rename ? &new_name : nullptr);
            if (new_id <= 0) {
                error = win->get_protected_areas().is_locked(source_id) ? "Source node is a locked protected area" : "Source node ID not found";
            }
            else if (not win->get_ct_storage()->save(false/*need_vacuum*/, error)) {
                // On save failure, an already-open GUI may still contain an unsaved copy.
                error += " (the open GUI may contain an unsaved duplicate)";
            }
            else {
                CtTreeIter duplicate_iter = win->get_tree_store().get_node_from_node_id(new_id);
                if (duplicate_iter) {
                    if (auto buf = duplicate_iter.get_node_text_buffer()) {
                        buf->set_modified(false);
                    }
                    for (CtAnchoredWidget* w : duplicate_iter.get_anchored_widgets_fast()) {
                        w->set_modified_false();
                    }
                }
                win->update_window_save_not_needed();
                // Command pattern handles state tracking automatically
                status = 0;
            }
        }

        if (temporary_window) {
            win->force_exit() = true;
            remove_window(*win);
        }
        if (status == 0) {
            command_line->print(Glib::ustring{std::to_string(new_id) + "\n"});
        }
        else {
            command_line->printerr(Glib::ustring{"CherryTree: "} + error + "\n");
        }
        return status;
    }

    // Preserve the usual activate/open behavior for ordinary CLI invocations.
    // Options are per-invocation, even when handled by an existing GUI process.
    _export_to_html_dir.clear();
    _export_to_txt_dir.clear();
    _export_to_pdf_dir.clear();
    _export_overwrite = false;
    _export_single_file = false;
    _password.clear();
    _node_to_focus.clear();
    _anchor_to_focus.clear();
    options->lookup_value("node", _node_to_focus);
    options->lookup_value("anchor", _anchor_to_focus);
    options->lookup_value("export_to_html_dir", _export_to_html_dir);
    options->lookup_value("export_to_txt_dir", _export_to_txt_dir);
    options->lookup_value("export_to_pdf_dir", _export_to_pdf_dir);
    options->lookup_value("export_overwrite", _export_overwrite);
    options->lookup_value("export_single_file", _export_single_file);
    options->lookup_value("password", _password);
    bool new_window{false};
    options->lookup_value("new_window", new_window);
    if (new_window) {
        _new_window = true;
    }

    int argc = 0;
    char** argv = command_line->get_arguments(argc);
    Gio::Application::type_vec_files files;
    for (int i = 1; i < argc; ++i) {
        // Resolve paths relative to the calling process, not the GUI process.
        files.push_back(command_line->create_file_for_arg(argv[i]));
    }
    g_strfreev(argv);

    if (has_node_id and files.size() > 1) {
        command_line->printerr("--node-id accepts at most one CherryTree document\n");
        return 2;
    }
    const Glib::ustring anchor_to_focus = _anchor_to_focus;

    if (files.empty()) {
        // Do not remove: Required for #2813 when no document path is supplied (e.g. cherrytree -n "Node").
        // On cold start with reloadDocLast, on_activate() creates the window but does not focus the node;
        // focus_node queues an idle callback that runs after the window is presented.
        if (not _node_to_focus.empty() or not _anchor_to_focus.empty()) {
            std::vector<Glib::ustring> args{_node_to_focus, _anchor_to_focus};
            activate_action("focus_node", Glib::Variant<std::vector<Glib::ustring>>::create(args));
        }
        on_activate();
    }
    else {
        on_open(files, "");
    }

    if (has_node_id) {
        CtMainWin* target = nullptr;
        if (not files.empty()) {
            try {
                target = _get_window_by_path(fs::canonical(files.front()->get_path()).string());
            }
            catch (const std::exception&) {
                // The normal document-open path may already have reported this error.
            }
        }
        else {
            // Same default as --node without a path: the active visible window.
            for (Gtk::Window* window : get_windows()) {
                if (window->get_visible()) {
                    if (auto win = dynamic_cast<CtMainWin*>(window)) {
                        target = win;
                        if (window->is_active()) break;
                    }
                }
            }
        }
        if (not target) {
            command_line->printerr("No CherryTree document is open for --node-id\n");
            return 1;
        }
        if (not target->get_tree_store().get_node_from_node_id(source_id)) {
            command_line->printerr("CherryTree: Source node ID not found\n");
            return 1;
        }
        queue_focus_node(target, "", anchor_to_focus, source_id);
    }
    return 0;
}

void CtApp::on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/)
{
    _on_startup();

    // do some export stuff from console and close app after
    if ( not _export_to_txt_dir.empty() or
         not _export_to_html_dir.empty() or
         not _export_to_pdf_dir.empty() )
    {
        const bool old_no_gui = _no_gui;
        _no_gui = true;
        spdlog::debug("export arguments are detected");
        for (const Glib::RefPtr<Gio::File>& r_file : files) {
            spdlog::debug("file to export: {}", r_file->get_path());
            CtMainWin* pWin = _create_window(true/*no_gui*/);
            const std::string canonicalPath = fs::canonical(r_file->get_path()).string();
            if (pWin->file_open(canonicalPath, ""/*node*/, ""/*anchor*/, _password)) {
                try {
                    if (not _export_to_txt_dir.empty()) {
                        pWin->get_ct_actions()->export_to_txt_auto(_export_to_txt_dir, _export_overwrite, _export_single_file);
                    }
                    if (not _export_to_html_dir.empty()) {
                        pWin->get_ct_actions()->export_to_html_auto(_export_to_html_dir, _export_overwrite, _export_single_file);
                    }
                    if (not _export_to_pdf_dir.empty()) {
                        pWin->get_ct_actions()->export_to_pdf_auto(_export_to_pdf_dir, _export_overwrite);
                    }
                }
                catch (std::exception& e) {
                    spdlog::error("caught exception: {}", e.what());
                }
            }
            pWin->force_exit() = true;
            remove_window(*pWin);
        }
        spdlog::debug("export is done, closing app");
        _no_gui = old_no_gui;
        // exit app
        return;
    }

    // ordinary app start with filepath argument
    for (const Glib::RefPtr<Gio::File>& r_file : files) {
        CtMainWin* pAppWindow = _get_window_by_path(r_file->get_path());
        bool should_present_window = true;
        if (nullptr == pAppWindow) {
            // there is not a window already running with that document
            pAppWindow = _create_window();
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
            should_present_window = not pAppWindow->start_on_systray_is_active();
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
            const std::string canonicalPath = fs::canonical(r_file->get_path()).string();
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
            if (not pAppWindow->start_on_systray_is_active())
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
            {
                if (not pAppWindow->file_open(canonicalPath, _node_to_focus, _anchor_to_focus, _password)) {
                    spdlog::warn("{} Couldn't open file: {}", __FUNCTION__, canonicalPath);
                }
            }
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
            else {
                pAppWindow->start_on_systray_delayed_file_open_set(canonicalPath, _node_to_focus, _anchor_to_focus);
            }
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
            if (get_windows().size() == 1) {
                // start of main instance
                if (_pCtConfig->checkVersion) {
                    pAppWindow->get_ct_actions()->check_for_newer_version();
                }
            }
        }
        else if (not _node_to_focus.empty()) {
            // Existing document: focus the requested node after presenting the window.
            queue_focus_node(pAppWindow, _node_to_focus, _anchor_to_focus);
        }
        // window can be hidden, so show it first
        if (should_present_window) {
            present_main_window(pAppWindow);
        }
    }
    _new_window = false; // reset for future calls
    _node_to_focus.clear(); // reset for future calls
    _anchor_to_focus.clear(); // reset for future calls
}

void CtApp::on_window_removed(Gtk::Window* window)
{
    // override this function, so hidden windows won't be deleted from the window list
    // but destroy window when that is needed
    if (CtMainWin* win = dynamic_cast<CtMainWin*>(window)) {
        if (win->force_exit()) {
            Gtk::Application::on_window_removed(window);
            delete window;
        }
    }
}

CtMainWin* CtApp::_create_window(const bool no_gui)
{
    CtMainWin* pCtMainWin = new CtMainWin{no_gui,
                                          _pCtConfig,
                                          _uCtTmp.get(),
                                          _rIcontheme.get(),
                                          _rTextTagTable,
                                          _rCssProvider,
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
                                          _uCtStatusIcon.get(),
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
                                          _pGtkSourceLanguageManager};
    add_window(*pCtMainWin);

    pCtMainWin->connect_app_new_instance([this]() {
        auto win = _create_window();
        win->present(); // explicitly show it because it can be hidden by start in systray
        win->maybe_show_start_dialog();
    });
    pCtMainWin->connect_app_apply_for_each_window([this](std::function<void(CtMainWin*)> callback) {
        for (Gtk::Window* pWin : get_windows()) {
            if (CtMainWin* pCtMainWin = dynamic_cast<CtMainWin*>(pWin)) {
                callback(pCtMainWin);
            }
        }
    });
    pCtMainWin->connect_app_quit_or_hide_window([&](CtMainWin* win) {
        _quit_or_hide_window(win, false/*fromDelete*/, false/*fromKillCallback*/);
    });
    pCtMainWin->connect_app_quit_window([&](CtMainWin* win) {
    win->force_exit() = true;
        _quit_or_hide_window(win, false/*fromDelete*/, false/*fromKillCallback*/);
    });
#if GTKMM_MAJOR_VERSION >= 4
    pCtMainWin->signal_close_request().connect([this, pCtMainWin]() {
        bool good = _quit_or_hide_window(pCtMainWin, true/*fromDelete*/, false/*fromKillCallback*/);
        return !good;
    }, false);
#else
    pCtMainWin->signal_delete_event().connect([this, pCtMainWin](GdkEventAny*) {
        bool good = _quit_or_hide_window(pCtMainWin, true/*fromDelete*/, false/*fromKillCallback*/);
        return !good;
    });
#endif
#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
    pCtMainWin->signal_app_show_hide_main_win.connect([&]() {
        systray_show_hide_windows();
    });
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */
    pCtMainWin->connect_app_tree_node_copy([this, pCtMainWin]() {
        _pWinToCopyFrom = pCtMainWin;
        _nodeIdToCopyFrom = pCtMainWin->curr_tree_iter().get_node_id();
    });
    pCtMainWin->connect_app_tree_node_paste([this, pCtMainWin]() {
        Gtk::Window* pWinToCopyFromValidated{nullptr};
        if (_pWinToCopyFrom) {
            for (Gtk::Window* pWin : get_windows()) {
                if (pWin == _pWinToCopyFrom) {
                    pWinToCopyFromValidated = _pWinToCopyFrom;
                    break;
                }
            }
        }
        pCtMainWin->tree_node_paste_from_other_window(dynamic_cast<CtMainWin*>(pWinToCopyFromValidated), _nodeIdToCopyFrom);
    });

    return pCtMainWin;
}

// At the start, after which the user gets one message: about the copy that is open as the last document, each time, and about
// the other copies of the last session, one time
void CtApp::_tell_of_rescued(CtMainWin* pWin, const std::string& opened/*= ""*/)
{
    // the start does not wait for the answer
    Glib::signal_idle().connect_once([this, pWin, opened]() {
        if (not vec::exists(get_windows(), static_cast<Gtk::Window*>(pWin))) return; // closed meanwhile
        Glib::ustring text;
        if (const auto original = opened.empty() ? std::nullopt : _pCtConfig->get_original_of_rescued(opened)) {
            if (original->empty()) {
                text = str::format(_("When you logged out or shut down the computer, this document had never been saved. CherryTree saved it in a file, which is open now:\n\n%s\n\nUse \"Save As\" to give it a name and a place."), str::xml_escape(opened));
            }
            else {
                text = str::format(_("When you logged out or shut down the computer, your last changes were not saved in the document. CherryTree saved them in a copy, which is open now:\n\n%s\n\nThe original file does not have these changes:\n\n%s\n\nUse \"Save As\" to give the copy a name and a place."),
                                   str::xml_escape(opened), str::xml_escape(*original));
            }
        }
        const std::set<std::string> untold = _pCtConfig->rescuedUntold;
        std::string others;
        for (const std::string& filepath : untold) {
            if (fs::exists(filepath) and not _get_window_by_path(filepath)) others += (others.empty() ? "" : "\n") + str::xml_escape(filepath);
        }
        if (not others.empty()) {
            if (not text.empty()) text += "\n\n";
            text += str::format(_("CherryTree saved changes in these files when you logged out or shut down the computer. They are not open now:\n\n%s\n\nOpen them to see the changes. This message names them only once."), others);
        }
        if (not text.empty()) CtDialogs::info_dialog(text, *pWin);
        for (const std::string& filepath : untold) _pCtConfig->rescuedUntold.erase(filepath);
    });
}

// The system ends the session. A question could stay without an answer until the system kills the program
void CtApp::save_unsaved()
{
    for (Gtk::Window* pWin : get_windows()) {
        auto pCtMainWin = dynamic_cast<CtMainWin*>(pWin);
        if (not pCtMainWin) continue;
        pCtMainWin->file_save_without_questions();
        if (not pCtMainWin->rescued_as().empty()) _pCtConfig->recentDocsFilepaths.move_or_push_front(pCtMainWin->rescued_as());
        pCtMainWin->config_update_data_from_curr_status();
    }
    _pCtConfig->write_to_file();
    _pCtConfig->move_from_tmp();
}

CtMainWin* CtApp::_get_window_by_path(const std::string& filepath)
{
    for (Gtk::Window* pWin : get_windows()) {
        CtMainWin* pCtMainWin = dynamic_cast<CtMainWin*>(pWin);
        if (not pCtMainWin) continue;
        const fs::path document = pCtMainWin->get_ct_storage()->get_file_path();
        if (filepath == document.string() or fs::is_same_file(filepath, document)) {
            return pCtMainWin;
        }
    }
    return nullptr;
}

bool CtApp::_quit_or_hide_window(CtMainWin* pCtMainWin, const bool from_delete, const bool fromKillCallback)
{
    std::lock_guard<std::mutex> lock(_quitOrHideWinMutex);

    if (not _no_gui) {
        pCtMainWin->config_update_data_from_curr_status();
        _pCtConfig->write_to_file();
    }

    if (not fromKillCallback) {
        _pCtConfig->move_from_tmp();
        if (_pCtConfig->systrayOn and not pCtMainWin->force_exit()) {
            pCtMainWin->save_position();
            pCtMainWin->set_visible(false);
            return false; // stop deleting window
        }
        // trying to save changes, show window if possible/needed
        if (not pCtMainWin->file_save_ask_user()) {
            pCtMainWin->force_exit() = false;
            return false;  // stop deleting window
        }
    }
    else {
        pCtMainWin->file_save_without_questions();
        // the next start opens the copy
        if (not pCtMainWin->rescued_as().empty()) _pCtConfig->recentDocsFilepaths.move_or_push_front(pCtMainWin->rescued_as());
        _pCtConfig->write_to_file();
        _pCtConfig->move_from_tmp();
    }

    pCtMainWin->force_exit() = true; // this is for on_window_removed
    if (not from_delete) {           // signal from remove, no need to remove again
        remove_window(*pCtMainWin);  // object will be destroyed in on_window_removed
    }
    return true; // keep deleting window
}

#if GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED)
void CtApp::systray_show_hide_windows()
{
    _uCtStatusIcon->ensure_menu_hidden();
    while (gtk_events_pending()) gtk_main_iteration();
    bool to_show{true};
    for (Gtk::Window* pWin : get_windows()) {
        // if any window is visible, we will hide
#ifdef _WIN32
        if (pWin->get_visible() and not static_cast<bool>(pWin->get_window()->get_state() & Gdk::WindowState::WINDOW_STATE_ICONIFIED)) {
#if 0
            Glib::RefPtr<Gdk::Window> pGdkWin = pWin->get_window();
            Gdk::WindowState gdkWinState = pGdkWin->get_state();
            spdlog::debug("WINDOW_STATE_WITHDRAWN {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_WITHDRAWN));
            spdlog::debug("WINDOW_STATE_ICONIFIED {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_ICONIFIED));
            spdlog::debug("WINDOW_STATE_MAXIMIZED {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_MAXIMIZED));
            spdlog::debug("WINDOW_STATE_STICKY {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_STICKY));
            spdlog::debug("WINDOW_STATE_FULLSCREEN {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_FULLSCREEN));
            spdlog::debug("WINDOW_STATE_ABOVE {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_ABOVE));
            spdlog::debug("WINDOW_STATE_BELOW {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_BELOW));
            spdlog::debug("WINDOW_STATE_FOCUSED {}", static_cast<bool>(gdkWinState & Gdk::WindowState::WINDOW_STATE_FOCUSED));
#endif /*0*/
#else
        if (pWin->has_toplevel_focus()) {
#endif
            to_show = false;
            break;
        }
    }
    if (not to_show) {
        // check if any window should not be hidden
        for (Gtk::Window* pWin : get_windows()) {
            if (not dynamic_cast<CtMainWin*>(pWin)->get_systray_can_hide()) {
                to_show = true;
                break;
            }
        }
    }
    for (Gtk::Window* pWin : get_windows()) {
        CtMainWin* win = dynamic_cast<CtMainWin*>(pWin);
        if (to_show) {
            win->present();
            win->restore_position();
            win->set_visible(true);
            (void)win->start_on_systray_delayed_file_open_kick();
        }
        else {
            win->save_position();
            win->set_visible(false);
        }
    }
}
#endif /* GTKMM_MAJOR_VERSION < 4 && !defined(GTKMM_DISABLE_DEPRECATED) */

void CtApp::close_all_windows(const bool fromKillCallback)
{
    static CtMainWin* pProcessingWin{nullptr};
    if (pProcessingWin) {
        spdlog::debug("{} pProcessingWin", __FUNCTION__);
        pProcessingWin->present();
        return;
    }
    // before the windows go, so that the socket does not outlive the app
    CtAgentServer::instance().stop();
    bool quitCancelled{false};
    for (Gtk::Window* pWin : get_windows()) {
        if (CtMainWin* win = dynamic_cast<CtMainWin*>(pWin)) {
            win->force_exit() = true;
            pProcessingWin = win;
            if (not _quit_or_hide_window(win, false/*fromDelete*/, fromKillCallback)) {
                quitCancelled = true;
                break;
            }
        }
    }
    pProcessingWin = nullptr;
    if (quitCancelled and _pCtConfig->agentAccessEnabled) {
        std::string error;
        (void)CtAgentServer::instance().start(error);
    }
}

void CtApp::_add_main_option_entries()
{
#if GTKMM_MAJOR_VERSION >= 4
#define CT_OPTION_TYPE_BOOL     Gio::Application::OptionType::BOOL
#define CT_OPTION_TYPE_STRING   Gio::Application::OptionType::STRING
#define CT_OPTION_TYPE_FILENAME Gio::Application::OptionType::FILENAME
#else
#define CT_OPTION_TYPE_BOOL     Gio::Application::OPTION_TYPE_BOOL
#define CT_OPTION_TYPE_STRING   Gio::Application::OPTION_TYPE_STRING
#define CT_OPTION_TYPE_FILENAME Gio::Application::OPTION_TYPE_FILENAME
#endif
    add_main_option_entry(CT_OPTION_TYPE_BOOL,     "version",            'V', _("Print CherryTree version"));
    add_main_option_entry(CT_OPTION_TYPE_STRING,   "node-id",            'i', _("Numeric node ID to select"));
    add_main_option_entry(CT_OPTION_TYPE_BOOL,     "duplicate",          0,   _("Duplicate the selected node"));
    add_main_option_entry(CT_OPTION_TYPE_STRING,   "name",               0,   _("Name of duplicated node (optional)"));
    add_main_option_entry(CT_OPTION_TYPE_STRING,   "node",               'n', _("Node name to select"));
    add_main_option_entry(CT_OPTION_TYPE_STRING,   "anchor",             'a', _("Anchor name to scroll to in node"));
    add_main_option_entry(CT_OPTION_TYPE_FILENAME, "export_to_html_dir", 'x', _("Export to HTML at specified directory path"));
    add_main_option_entry(CT_OPTION_TYPE_FILENAME, "export_to_txt_dir",  't', _("Export to Text at specified directory path"));
    add_main_option_entry(CT_OPTION_TYPE_FILENAME, "export_to_pdf_dir",  'p', _("Export to PDF at specified directory path"));
    add_main_option_entry(CT_OPTION_TYPE_BOOL,     "export_overwrite",   'w', _("Overwrite if export path already exists"));
    add_main_option_entry(CT_OPTION_TYPE_BOOL,     "export_single_file", 's', _("Export to a single file (for HTML or TXT)"));
    add_main_option_entry(CT_OPTION_TYPE_STRING,   "password",           'P', _("Password to open document"));
    add_main_option_entry(CT_OPTION_TYPE_BOOL,     "new_window",         'N', _("Create a new window"));
    add_main_option_entry(CT_OPTION_TYPE_BOOL,     "secondary_session",  'S', _("Run in secondary session, independent from main session"));
#undef CT_OPTION_TYPE_BOOL
#undef CT_OPTION_TYPE_STRING
#undef CT_OPTION_TYPE_FILENAME
}

void CtApp::_print_gresource_icons()
{
#if GTKMM_MAJOR_VERSION >= 4
    for (const std::string& str_icon : Gio::Resource::enumerate_children_global("/icons/", Gio::Resource::LookupFlags::NONE))
    {
        spdlog::debug(str_icon);
    }
#else
    for (const std::string& str_icon : Gio::Resource::enumerate_children_global("/icons/", Gio::ResourceLookupFlags::RESOURCE_LOOKUP_FLAGS_NONE))
    {
        spdlog::debug(str_icon);
    }
#endif
}

int CtApp::_on_handle_local_options(const Glib::RefPtr<Glib::VariantDict>& rOptions)
{
    if (!rOptions) {
        spdlog::error("CtApp::on_handle_local_options: options is null!");
        return -1; // Keep going
    }

    if (rOptions->contains("version")) {
        std::cout << "CherryTree " << CtConst::CT_VERSION << std::endl;
        return 0; // to exit app
    }

    // Remaining options are handled in the primary instance by on_command_line().
    return -1; // Keep going
}

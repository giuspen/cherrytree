/*
 * ct_main.cc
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

#include "ct_app.h"
#include "ct_agent_server.h"
#include "ct_misc_utils.h"
#include "config.h"
#include "ct_logging.h"
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/sinks/rotating_file_sink.h>
#if defined(_WIN32)
#include <locale>
#include <codecvt>
#elif defined(__APPLE__)
#include <climits>
#include <cstdlib>
#include <mach-o/dyld.h>
#endif /* __APPLE__ */

void glib_log_handler(const gchar*/*log_domain*/, GLogLevelFlags log_level, const gchar* message, gpointer user_data)
{
    if (not message or not user_data) {
        return;
    }
    auto pGtkLogger = static_cast<spdlog::logger*>(user_data);
    switch (log_level) {
        case G_LOG_LEVEL_ERROR:    pGtkLogger->error(message);    break;
        case G_LOG_LEVEL_CRITICAL: pGtkLogger->critical(message); break;
        case G_LOG_LEVEL_WARNING:  pGtkLogger->warn(message);     break;
        case G_LOG_LEVEL_MESSAGE:  pGtkLogger->info(message);     break;
        case G_LOG_LEVEL_INFO:     pGtkLogger->info(message);     break;
        case G_LOG_LEVEL_DEBUG:
            // disable due to excessive output
            //pGtkLogger->debug(msg);
            break;
        default:                   pGtkLogger->info(message);
    }
}

int main(int argc, char *argv[])
{
    // relay between an AI agent harness and the running app: stdout carries the MCP
    // protocol, so this must run before any GTK start-up or logging to the console
    if (argc > 1 and 0 == strcmp("--mcp-stdio", argv[1])) {
        return CtAgentServer::run_stdio_relay(argc, argv);
    }

#if GTKMM_MAJOR_VERSION >= 4
    // On some X11/EGL stacks (notably when DRI3 is unavailable), opening GTK4 popovers/menus
    // can corrupt EGL dispatch teardown at process exit. If the user did not choose a renderer,
    // force cairo to avoid GPU/EGL code paths.
    if (Glib::getenv("GSK_RENDERER").empty()) {
        (void)Glib::setenv("GSK_RENDERER", "cairo", true/*overwrite*/);
    }
#endif

#if !defined(_WIN32) && !defined(__APPLE__)
    try {
        std::locale::global(std::locale("")); // Set the global C++ locale to the user-specified locale
    }
    catch (std::exception& e) {
        g_warning("%s\n", e.what());
    }
#endif /* !_WIN32 && !__APPLE__ */

    {
        const char* pExePath = argv[0];
#if defined(_WIN32)
        wchar_t path_buff[1024];
        std::wstring wtf = std::wstring(path_buff, GetModuleFileNameW(NULL, path_buff, 1023));
        std::wstring_convert<std::codecvt_utf8<wchar_t>, wchar_t> converter;
        std::string converted_str = converter.to_bytes(wtf);
        pExePath = converted_str.c_str();
#elif defined(__APPLE__)
        // argv[0] can be a name without its folder, or a link to the program in the app
        char path_buff[PATH_MAX];
        char path_real[PATH_MAX];
        uint32_t path_size = sizeof(path_buff);
        if (0 == _NSGetExecutablePath(path_buff, &path_size) and realpath(path_buff, path_real)) {
            pExePath = path_real;
        }
#endif /* __APPLE__ */
        //g_message("exe_path = %s", pExePath);
        fs::register_exe_path_detect_if_portable(pExePath);
    }

#ifdef HAVE_NLS
    const std::string ct_lang = CtMiscUtil::get_ct_language();
    if (ct_lang != CtConst::LANG_DEFAULT) {
        const std::string ct_lang_utf8 = ct_lang + ".UTF-8";
        if ( fs::alter_locale_env_var("LANGUAGE", ct_lang + ":en") and
             fs::alter_locale_env_var("LANG", ct_lang_utf8) and
             fs::alter_locale_env_var("LC_ALL", ct_lang_utf8) ) {
            g_message("Language overwrite = %s (localedir = %s)", ct_lang.c_str(), fs::get_cherrytree_localedir().c_str());
        }
        else {
            g_critical("Couldn't set language %s", ct_lang.c_str());
        }
    }
    bindtextdomain(GETTEXT_PACKAGE, fs::get_cherrytree_localedir().c_str());
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);
#endif /* HAVE_NLS */

    // Keep stdout machine-readable for CLI node duplication.
    bool cli_node_duplicate{false};
    for (int i = 1; i < argc; ++i) {
        if (0 == strcmp("--duplicate", argv[i])) {
            cli_node_duplicate = true;
            break;
        }
    }
    // output logs into console and a log file
    std::vector<spdlog::sink_ptr> sinks;
    if (cli_node_duplicate) sinks.push_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
    else sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());

    std::optional<fs::path> optLogdir = fs::get_cherrytree_logdir();
    if (optLogdir.has_value()) {
        try {
            // Create a file rotating logger with 5mb size max and 3 rotated files
            auto max_size = 1048576 * 5;
            auto max_files = 3;
            fs::path log_path = optLogdir.value() / "cherrytree.log";
            sinks.push_back(std::make_shared<spdlog::sinks::rotating_file_sink_mt>(log_path.c_str(), max_size, max_files));
        }
        catch (const spdlog::spdlog_ex &ex) {
            spdlog::debug("Log init failed: {}", ex.what());
        }
    }

    spdlog::drop(""); // remove the default logger (if you want, you can use its name)
    // these two loggers are the same, they just add "[che]" and "[gtk]" in their output
    auto cherrytree_logger = std::make_shared<spdlog::logger>("che", begin(sinks), end(sinks));
    auto gtk_logger = std::make_shared<spdlog::logger>("gtk", begin(sinks), end(sinks));

    spdlog::set_default_logger(cherrytree_logger);         // make our logger as a default logger
    spdlog::register_logger(gtk_logger);                   // register it, so we can access it in another place
    spdlog::flush_on(spdlog::level::debug);                // flush when "info" or higher message is logged on all loggers
#ifdef CT_DEBUG_BUILD
    spdlog::set_level(spdlog::level::debug);               // Debug build: full verbosity
#else
    // The details can have text of the document: they are not for the log of the system. In the log file
    // they are only there when the user has asked for the file, to report a problem
    sinks.front()->set_level(spdlog::level::warn);
    spdlog::set_level(sinks.size() > 1u ? spdlog::level::debug : spdlog::level::warn);
#endif

    g_log_set_default_handler(glib_log_handler, gtk_logger.get()); // Redirect Gtk log messages to spdlog

    bool is_secondary_session{false};
    for (int i = 1; i < argc; ++i) {
        if (0 == strcmp("-S", argv[i]) or
            0 == strcmp("--secondary_session", argv[i]))
        {
            is_secondary_session = true;
            break;
        }
    }

    Glib::RefPtr<CtApp> r_app = CtApp::create(is_secondary_session ? "_2" : "");
    return r_app->run(argc, argv);
}

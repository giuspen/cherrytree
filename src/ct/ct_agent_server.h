/*
 * ct_agent_server.h
 *
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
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

#include <glib.h>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class CtMainWin;

// Lets an AI agent (Claude Code or any other MCP client) work on the open document.
//
// While access is allowed, the app listens on a Unix socket that only the current
// user can open. The agent harness starts "cherrytree --mcp-stdio", which relays
// MCP JSON-RPC messages (one per line) between its stdin/stdout and that socket.
// Requests are served on the GTK main loop. Every change goes through the command
// system, so it can be undone and shows in the timeline like an edit by the user.
//
// An agent stays with the document that it used first, whatever window the user goes to: it knows
// the nodes only by their numbers, and another document has the same numbers.
class CtAgentServer
{
public:
    static CtAgentServer& instance();

    // Starts listening; returns false and sets rError when the socket cannot be opened
    bool start(std::string& rError);
    void stop();
    bool is_running() const { return _listenFd >= 0; }

    // Socket path for the application id postfix ("" for the main session, "_2" for -S)
    static std::string socket_path(const std::string& appIdPostfix);
    // The command an MCP client runs to reach the main session, and its program alone
    static std::string relay_command();
    static std::string relay_exe_path();
    // The command that registers the server in an agent, e.g. "claude"
    static std::string add_command(const std::string& agentProgram);

    struct Agent;
    // Handles one JSON-RPC message, returns the reply (empty for a notification). Without an agent it is
    // the one of this object
    std::string handle_message(const std::string& message, const std::shared_ptr<Agent>& agent = nullptr);

    // Runs one tool on a window. argsJson is a JSON object, the result a JSON document;
    // rIsError is set when the tool refused, the result is then {"error": "..."}
    static std::string call_tool(CtMainWin* pCtMainWin,
                                 const std::string& toolName,
                                 const std::string& argsJson,
                                 bool& rIsError);

    // Body of "cherrytree --mcp-stdio [-S]": pipes stdin/stdout to the socket, returns the exit code
    static int run_stdio_relay(int argc, char* argv[]);

    // Tests: answers the confirmation dialog instead of the user (0 deny, 1 allow,
    // 2 allow deletions for 10 minutes), and replaces the monotonic clock (microseconds)
    using ConfirmHook = std::function<int(const std::string& summary, const std::vector<std::string>& details)>;
    static void set_confirm_hook(ConfirmHook hook);
    static void set_clock_hook(std::function<gint64()> hook);
    // Tests: the window where the user is
    static void set_window_hook(std::function<CtMainWin*()> hook);
    // Forgets the deletions allowance, the count of removed text and the backups made:
    // done when access is denied, and by tests
    static void reset_session();

private:
    CtAgentServer();
    ~CtAgentServer();

    struct Client {
        int         fd{-1};
        guint       sourceId{0};
        std::string inBuf;
        std::shared_ptr<Agent> agent;
    };

    static gboolean _on_listen_ready(gint fd, GIOCondition condition, gpointer user_data);
    static gboolean _on_client_ready(gint fd, GIOCondition condition, gpointer user_data);
    // false when the client went away and must be dropped
    bool _read_client(Client& client);
    bool _handle_input(Client& client, const char* pData, size_t size);

    int                   _listenFd{-1};
    guint                 _listenSourceId{0};
    std::string           _socketPath;
    std::map<int, Client> _clients;
    const std::shared_ptr<Agent> _ownAgent;
};

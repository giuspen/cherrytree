/*
 * tests_agent_server.cpp
 *
 * The AI agent (MCP) server: the JSON-RPC protocol, each tool against a real
 * document, undo of the agent's edits, and a round trip through the socket.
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

#include "tests_common.h"
#include "ct_app.h"
#include "ct_agent_server.h"
#include "ct_command_bridge.h"
#include "ct_node_commands.h"
#include "ct_codebox.h"
#include "ct_dialogs.h"
#include "ct_table.h"
#include "ct_storage_control.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#ifdef _WIN32
#include "ct_agent_win32.h"
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <poll.h>
#endif

using json = nlohmann::json;

class TestAgentServerApp : public CtApp
{
public:
    TestAgentServerApp() : CtApp{"_test_agent", Gio::APPLICATION_NON_UNIQUE} { _no_gui = true; }

private:
    void on_activate() final;
    void _run_tests(CtMainWin* pWin);
};

void TestAgentServerApp::on_activate()
{
    _on_startup();
    auto _quitGuard = scope_guard([this](void*) { quit(); });

    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    const fs::path test_file = fs::path(UT::unitTestsDataDir) / "test_документ.ctb";
    ASSERT_TRUE(pWin->file_open(test_file, ""/*node*/, ""/*anchor*/, UT::testPassword));

    pWin->show_all();
    pWin->hide();
    while (gtk_events_pending()) gtk_main_iteration_do(false);

    _run_tests(pWin);

    pWin->force_exit() = true;
    remove_window(*pWin);
}

static void drain_events()
{
    while (gtk_events_pending()) gtk_main_iteration_do(false);
}

// ─── A client of the socket, in the same thread as the server ─────────────────

static int connect_client(const std::string& path)
{
#ifdef _WIN32
    const int fd = CtAgentWin32::connect_socket(path);
    u_long nonBlocking{1};
    if (fd >= 0) (void)ioctlsocket(static_cast<SOCKET>(fd), FIONBIO, &nonBlocking);
    return fd;
#else
    const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1);
    if (0 == connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr))) return fd;
    close(fd);
    return -1;
#endif
}

static void close_client(const int fd)
{
#ifdef _WIN32
    CtAgentWin32::close_socket(fd);
#else
    close(fd);
#endif
}

static bool send_client(const int fd, const std::string& data)
{
#ifdef _WIN32
    return CtAgentWin32::write_socket(fd, data.data(), data.size());
#else
    return static_cast<ssize_t>(data.size()) == write(fd, data.data(), data.size());
#endif
}

// Reads that many lines, for 5 seconds at most
static std::vector<json> receive_client(const int fd, const size_t numReplies)
{
    std::vector<json> replies;
    std::string data;
    for (int i = 0; i < 500 and replies.size() < numReplies; ++i) {
        drain_events();
        char buf[4096];
#ifdef _WIN32
        int n{0};
        const CtAgentWin32::ReadResult result = CtAgentWin32::read_socket(fd, buf, sizeof(buf), n);
        if (CtAgentWin32::ReadResult::Closed == result) break;
        if (CtAgentWin32::ReadResult::NothingNow == result) {
            g_usleep(10000);
            continue;
        }
#else
        pollfd pfd{fd, POLLIN, 0};
        if (poll(&pfd, 1, 10) <= 0) continue;
        const ssize_t n = read(fd, buf, sizeof(buf));
        if (n <= 0) break;
#endif
        data.append(buf, static_cast<size_t>(n));
        for (size_t end = data.find('\n'); std::string::npos != end; end = data.find('\n')) {
            replies.push_back(json::parse(data.substr(0, end)));
            data.erase(0, end + 1);
        }
    }
    return replies;
}

// Runs a tool that must succeed and returns its result
static json call_ok(CtMainWin* pWin, const std::string& tool, const json& args)
{
    bool isError{true};
    const std::string result = CtAgentServer::call_tool(pWin, tool, args.dump(), isError);
    drain_events();
    EXPECT_FALSE(isError) << tool << ": " << result;
    return json::parse(result);
}

// Runs a tool that must refuse and returns its error message
static std::string call_err(CtMainWin* pWin, const std::string& tool, const json& args)
{
    bool isError{false};
    const std::string result = CtAgentServer::call_tool(pWin, tool, args.dump(), isError);
    drain_events();
    EXPECT_TRUE(isError) << tool << ": " << result;
    return json::parse(result).value("error", "");
}

static int sibling_position_for_test(CtTreeStore& store, const gint64 nodeId)
{
    int pos{0};
    Gtk::TreeModel::iterator tmp = store.get_node_from_node_id(nodeId);
    while (--tmp) ++pos;
    return pos;
}

// Text inside the <note_content> marker that tools put around document text
static std::string unwrap_note(const std::string& text)
{
    const size_t open = text.find('>');
    const size_t close = text.rfind("</");
    if (0 != text.rfind("<note_content", 0) or std::string::npos == open or std::string::npos == close or close < open) {
        ADD_FAILURE() << "not inside a note_content marker: " << text;
        return text;
    }
    return text.substr(open + 1, close - open - 1);
}

static std::string node_text(CtMainWin* pWin, const gint64 nodeId)
{
    return unwrap_note(call_ok(pWin, "read_node", {{"id", nodeId}}).value("text", ""));
}

void TestAgentServerApp::_run_tests(CtMainWin* pWin)
{
    CtCommandBridge* pBridge = pWin->get_command_bridge();
    ASSERT_TRUE(pBridge and pBridge->isActive());
    CtTreeStore& store = pWin->get_tree_store();
    CtAgentServer& server = CtAgentServer::instance();

    // the backup before the first agent change goes to a temporary folder, not next to the test document
    gchar* pBackupDir = g_dir_make_tmp("ct_agent_test_XXXXXX", nullptr);
    ASSERT_TRUE(pBackupDir);
    const std::string backupDir{pBackupDir};
    g_free(pBackupDir);
    CtConfig* pConfig = pWin->get_ct_config();
    pConfig->customBackupDirOn = true;
    pConfig->customBackupDir = backupDir;
    // the confirmation dialog is answered here, and the clock is ours
    int answer{1};
    std::vector<std::string> asked;
    CtAgentServer::set_confirm_hook([&answer, &asked](const std::string& summary, const std::vector<std::string>& details) {
        asked.push_back(summary + (details.empty() ? "" : " | " + details.front()));
        return answer;
    });
    gint64 fakeNow = g_get_monotonic_time();
    CtAgentServer::set_clock_hook([&fakeNow]() { return fakeNow; });
    CtAgentServer::reset_session();
    auto scopeGuard = scope_guard([&backupDir](void*) {
        CtAgentServer::set_confirm_hook(nullptr);
        CtAgentServer::set_clock_hook(nullptr);
        CtAgentServer::reset_session();
        fs::remove_all(backupDir);
    });

    // --- MCP protocol ---
    {
        const json init = json::parse(server.handle_message(
            R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"test","version":"1"}}})"));
        EXPECT_EQ(1, init["id"]);
        EXPECT_EQ("2025-06-18", init["result"]["protocolVersion"]);
        EXPECT_EQ("cherrytree", init["result"]["serverInfo"]["name"]);
        EXPECT_TRUE(init["result"]["capabilities"].contains("tools"));
        EXPECT_FALSE(init["result"].value("instructions", "").empty());

        EXPECT_EQ("", server.handle_message(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"));

        const json list = json::parse(server.handle_message(R"({"jsonrpc":"2.0","id":"a","method":"tools/list"})"));
        EXPECT_EQ("a", list["id"]);
        ASSERT_EQ(24u, list["result"]["tools"].size());
        for (const json& tool : list["result"]["tools"]) {
            EXPECT_EQ("object", tool["inputSchema"]["type"]) << tool["name"];
            EXPECT_FALSE(tool.value("description", "").empty()) << tool["name"];
        }

        const json call = json::parse(server.handle_message(
            R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"get_current_node","arguments":{}}})"));
        EXPECT_FALSE(call["result"]["isError"].get<bool>());
        const json callResult = json::parse(call["result"]["content"][0]["text"].get<std::string>());
        EXPECT_NE(std::string::npos, callResult.value("document", "").find("test_документ.ctb"));

        const json unknownTool = json::parse(server.handle_message(
            R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"no_such_tool","arguments":{}}})"));
        EXPECT_TRUE(unknownTool["result"]["isError"].get<bool>());

        EXPECT_EQ(-32601, json::parse(server.handle_message(R"({"jsonrpc":"2.0","id":4,"method":"nope"})"))["error"]["code"]);
        EXPECT_EQ(-32700, json::parse(server.handle_message("{not json"))["error"]["code"]);
    }

    // --- list_tree ---
    const json tree = call_ok(pWin, "list_tree", json::object());
    ASSERT_GT(tree["count"].get<int>(), 0);
    EXPECT_EQ(0, tree["nodes"][0]["depth"]);
    EXPECT_EQ(1u, call_ok(pWin, "list_tree", {{"root_id", tree["nodes"][0]["id"]}, {"max_depth", 0}})["count"].get<size_t>());
    EXPECT_TRUE(tree["nodes"][0].contains("created"));
    EXPECT_TRUE(tree["nodes"][0].contains("modified"));
    {
        // sort_by modified: the two nodes changed last come first, newest first
        ASSERT_GE(tree["count"].get<int>(), 2);
        const gint64 olderId = tree["nodes"][0]["id"];
        const gint64 newerId = tree["nodes"][1]["id"];
        store.get_node_from_node_id(olderId).set_node_modification_time(4102444700);
        store.get_node_from_node_id(newerId).set_node_modification_time(4102444800);
        const json byModified = call_ok(pWin, "list_tree", {{"sort_by", "modified"}});
        EXPECT_EQ(tree["count"], byModified["count"]);
        EXPECT_EQ(newerId, byModified["nodes"][0]["id"].get<gint64>());
        EXPECT_EQ(olderId, byModified["nodes"][1]["id"].get<gint64>());

        // sort_by created: newest first
        const json byCreated = call_ok(pWin, "list_tree", {{"sort_by", "created"}});
        EXPECT_EQ(tree["count"], byCreated["count"]);
        for (size_t i = 1; i < byCreated["nodes"].size(); ++i) {
            EXPECT_GE(store.get_node_from_node_id(byCreated["nodes"][i - 1]["id"]).get_node_creating_time(),
                      store.get_node_from_node_id(byCreated["nodes"][i]["id"]).get_node_creating_time());
        }
        EXPECT_NE(std::string::npos, call_err(pWin, "list_tree", {{"sort_by", "name"}}).find("sort_by must be"));
    }

    // --- add_node with Markdown ---
    const json added = call_ok(pWin, "add_node", {{"name", "Agent Test"}, {"content", "# Title\n\nSome **bold** text\n"}});
    const gint64 parentId = added["id"];
    EXPECT_EQ("rich_text", added["type"]);
    {
        CtTreeIter iter = store.get_node_from_node_id(parentId);
        ASSERT_TRUE(iter);
        EXPECT_EQ("Agent Test", iter.get_node_name());
        const std::string text = node_text(pWin, parentId);
        EXPECT_NE(std::string::npos, text.find("Title")) << text;
        EXPECT_NE(std::string::npos, text.find("Some bold text")) << text;
        EXPECT_EQ(std::string::npos, text.find("**")) << text;
        // the Markdown became formatting
        bool hasBold{false};
        const CtNodeContent content = buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets());
        for (const CtContentElement& element : content.getElements()) {
            if (element.isTextSpan() and element.textSpan.text == "bold" and element.textSpan.hasAttribute("weight")) {
                hasBold = true;
            }
        }
        EXPECT_TRUE(hasBold);
    }

    // --- Markdown: _italic_ and a code block ---
    {
        const gint64 mdId = call_ok(pWin, "add_node", {{"name", "Md"}, {"content", "An _italic_ word\n```python\nprint(2)\n```\n"}})["id"];
        const std::string text = node_text(pWin, mdId);
        EXPECT_NE(std::string::npos, text.find("An italic word")) << text;
        EXPECT_NE(std::string::npos, text.find("\u27e6#0 codebox python ")) << text;
        EXPECT_NE(std::string::npos, text.find("print(2)")) << text;
        CtTreeIter iter = store.get_node_from_node_id(mdId);
        bool hasItalic{false};
        const CtNodeContent content = buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets());
        for (const CtContentElement& element : content.getElements()) {
            if (element.isTextSpan() and element.textSpan.text == "italic" and element.textSpan.getAttribute("style") == "italic") hasItalic = true;
        }
        EXPECT_TRUE(hasItalic);
        call_ok(pWin, "delete_node", {{"id", mdId}});
    }

    // --- Markdown: brackets in bold, tables, lists, code boxes after non-ASCII text ---
    {
        const std::string markdown =
            "# How it works\n"
            "1. **The agent (Claude Code).** It starts.\n"
            "- choose **Tools > Allow/Deny**. Then\n"
            "  - under `/run/user/<id>/` (usually) and snake_case_name\n"
            "- [ ] a task with [a link](https://example.com/a_(b)) and <https://example.org>\n"
            "\n"
            "| Tool | What it does |\n"
            "| --- | --- |\n"
            "| `list_tree` | List (all) the nodes |\n"
            "| read_node | Read \\| a node |\n"
            "\n"
            "Ünïcödé ⟦ text\n"
            "```\n"
            "a  ->  b\n"
            "```\n"
            "\n"
            "```sh\n"
            "claude mcp add x -- /p --mcp-stdio\n"
            "```\n"
            "\n"
            "Last ***words*** and ~~gone~~\n";
        const gint64 mdId = call_ok(pWin, "add_node", {{"name", "Md2"}, {"content", markdown}})["id"];
        const std::string text = node_text(pWin, mdId);
        // code boxes from Markdown take the default size of new code boxes and fit their height
        const CtConfig* pConfig = pWin->get_ct_config();
        const std::string codeboxSize = fmt::format("{}{}x{}", static_cast<int>(pConfig->codeboxWidth),
                                                    pConfig->codeboxWidthPixels ? "" : "%", static_cast<int>(pConfig->codeboxHeight));
        const std::string expected =
            "How it works\n"
            "1. The agent (Claude Code). It starts.\n"
            "• choose Tools > Allow/Deny. Then\n"
            "\t◇ under /run/user/<id>/ (usually) and snake_case_name\n"
            "☐ a task with a link and https://example.org\n"
            "\n"
            "⟦#0 rich_table 3x2⟧\nTool | What it does\nlist_tree | List (all) the nodes\nread_node | Read | a node\n⟦/table⟧\n"
            "\n"
            "Ünïcödé ⟦ text\n"
            "⟦#1 codebox plain-text " + codeboxSize + " fit⟧\na  ->  b\n⟦/codebox⟧\n"
            "\n"
            "⟦#2 codebox sh " + codeboxSize + " fit⟧\nclaude mcp add x -- /p --mcp-stdio\n⟦/codebox⟧\n"
            "\n"
            "Last words and gone\n";
        EXPECT_EQ(expected, text);

        CtTreeIter iter = store.get_node_from_node_id(mdId);
        std::map<std::string, std::vector<std::string>> attrsOf; // text of a span -> its attributes
        const CtNodeContent content = buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets());
        for (const CtContentElement& element : content.getElements()) {
            if (not element.isTextSpan()) continue;
            for (const auto& attr : element.textSpan.attributes) {
                attrsOf[element.textSpan.text.raw()].push_back(attr.first + "=" + attr.second);
            }
        }
        auto has = [&](const std::string& spanText, const std::string& attr) {
            const auto& attrs = attrsOf[spanText];
            return std::find(attrs.begin(), attrs.end(), attr) != attrs.end();
        };
        EXPECT_TRUE(has("How it works", "scale=h1"));
        EXPECT_TRUE(has("The agent (Claude Code).", "weight=heavy"));
        EXPECT_TRUE(has("Tools > Allow/Deny", "weight=heavy"));
        EXPECT_TRUE(has("/run/user/<id>/", "family=monospace"));
        EXPECT_TRUE(has("a link", "link=webs https://example.com/a_(b)"));
        EXPECT_TRUE(has("https://example.org", "link=webs https://example.org"));
        EXPECT_TRUE(has("words", "weight=heavy"));
        EXPECT_TRUE(has("words", "style=italic"));
        EXPECT_TRUE(has("gone", "strikethrough=true"));
        call_ok(pWin, "delete_node", {{"id", mdId}});
    }

    // --- add_node: plain text child at position 0, code node, bad type ---
    const json child = call_ok(pWin, "add_node", {{"name", "Child"}, {"parent_id", parentId}, {"type", "plain_text"},
                                                  {"content", "**not markdown**"}, {"tags", "t1 t2"}});
    const gint64 childId = child["id"];
    EXPECT_EQ("**not markdown**", node_text(pWin, childId));
    EXPECT_EQ("t1 t2", child["tags"]);
    const json codeNode = call_ok(pWin, "add_node", {{"name", "Code"}, {"parent_id", parentId}, {"position", 0}, {"type", "python"},
                                                     {"content", "print(1)"}});
    EXPECT_EQ("python", codeNode["type"]);
    EXPECT_EQ(0, sibling_position_for_test(store, codeNode["id"]));
    EXPECT_NE(std::string::npos, call_err(pWin, "add_node", {{"name", "X"}, {"type", "no-such-language"}}).find("Unknown node type"));
    EXPECT_NE(std::string::npos, call_err(pWin, "add_node", {{"name", "X"}, {"parent_id", 99999999}}).find("not found"));

    // --- replace_text ---
    // a page that cannot be read is not empty: nothing may be put in its place
    {
        auto f_iter = [&]() { return pWin->get_tree_store().get_node_from_node_id(child["id"].get<gint64>()); };
        pWin->get_tree_view().set_cursor_safe(pWin->get_tree_store().get_node_from_node_id(parentId));
        const Glib::RefPtr<Gtk::TextBuffer> pBuffer = f_iter().get_node_text_buffer();
        const std::string syntax = f_iter().get_node_syntax_highlighting();
        f_iter()->set_value(pWin->get_tree_store().get_columns().rColTextBuffer, Glib::RefPtr<Gtk::TextBuffer>{}); // it has no row in the file
        EXPECT_NE(std::string::npos, call_err(pWin, "insert_text", {{"id", child["id"]}, {"text", "more"}, {"markdown", false}}).find("cannot be read"));
        EXPECT_NE(std::string::npos, call_err(pWin, "delete_node", {{"id", parentId}}).find("cannot be read"));
        ASSERT_TRUE(f_iter());
        f_iter()->set_value(pWin->get_tree_store().get_columns().rColTextBuffer, pBuffer);
    }
    call_ok(pWin, "replace_text", {{"id", parentId}, {"old_text", "Some"}, {"new_text", "Any"}});
    EXPECT_NE(std::string::npos, node_text(pWin, parentId).find("Any bold text"));
    EXPECT_NE(std::string::npos, call_err(pWin, "replace_text", {{"id", parentId}, {"old_text", "zzz"}, {"new_text", "y"}}).find("not found"));
    call_ok(pWin, "insert_text", {{"id", parentId}, {"text", "\nbold again"}, {"markdown", false}});
    EXPECT_NE(std::string::npos, call_err(pWin, "replace_text", {{"id", parentId}, {"old_text", "bold"}, {"new_text", "y"}}).find("2 times"));
    EXPECT_EQ(2, call_ok(pWin, "replace_text", {{"id", parentId}, {"old_text", "bold"}, {"new_text", "BOLD"}, {"replace_all", true}})["replacements"]);
    {
        // the replacement keeps the formatting of the text it replaced
        CtTreeIter iter = store.get_node_from_node_id(parentId);
        bool hasBold{false};
        const CtNodeContent content = buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets());
        for (const CtContentElement& element : content.getElements()) {
            if (element.isTextSpan() and element.textSpan.text == "BOLD" and element.textSpan.hasAttribute("weight")) hasBold = true;
        }
        EXPECT_TRUE(hasBold);
    }

    // --- insert_text after an anchor, then undo it ---
    const std::string beforeInsert = node_text(pWin, parentId);
    call_ok(pWin, "insert_text", {{"id", parentId}, {"text", " INSERTED"}, {"position", "after"}, {"anchor_text", "Any"}, {"markdown", false}});
    EXPECT_NE(std::string::npos, node_text(pWin, parentId).find("Any INSERTED BOLD"));
    EXPECT_NE(std::string::npos, pBridge->getUndoStackDescriptions().front().find("Agent: insert text"));
    pBridge->undo();
    drain_events();
    EXPECT_EQ(beforeInsert, node_text(pWin, parentId));
    pBridge->redo();
    drain_events();
    EXPECT_NE(std::string::npos, node_text(pWin, parentId).find("Any INSERTED BOLD"));
    EXPECT_NE(std::string::npos, call_err(pWin, "insert_text", {{"id", parentId}, {"text", "x"}, {"position", "middle"}}).find("position"));

    // --- set_node_content ---
    call_ok(pWin, "set_node_content", {{"id", childId}, {"content", "replaced"}});
    EXPECT_EQ("replaced", node_text(pWin, childId));

    // --- update_node ---
    EXPECT_EQ("Renamed", call_ok(pWin, "update_node", {{"id", childId}, {"name", "Renamed"}, {"tags", "x"}})["name"]);
    EXPECT_EQ("Renamed", store.get_node_from_node_id(childId).get_node_name());
    EXPECT_EQ("x", store.get_node_from_node_id(childId).get_node_tags());

    // --- move_node to the top level and back by undo ---
    const json moved = call_ok(pWin, "move_node", {{"id", childId}, {"new_parent_id", 0}, {"position", 0}});
    EXPECT_EQ("Renamed", moved["path"]);
    EXPECT_FALSE(store.get_node_from_node_id(childId).parent());
    EXPECT_EQ(0, sibling_position_for_test(store, childId));
    EXPECT_NE(std::string::npos, call_err(pWin, "move_node", {{"id", parentId}, {"new_parent_id", codeNode["id"]}}).find("inside itself"));
    pBridge->undo();
    drain_events();
    EXPECT_EQ(parentId, store.get_node_from_node_id(childId).parent().get_node_id());

    // --- search ---
    {
        const json found = call_ok(pWin, "search", {{"query", "inserted"}});
        bool hit{false};
        for (const json& result : found["results"]) if (result["id"] == parentId) hit = true;
        EXPECT_TRUE(hit) << found.dump();
        EXPECT_EQ(0u, call_ok(pWin, "search", {{"query", "inserted"}, {"case_sensitive", true}})["results"].size());
        const json byName = call_ok(pWin, "search", {{"query", "^Agent T"}, {"regex", true}, {"scope", "names"}});
        ASSERT_EQ(1u, byName["results"].size());
        EXPECT_TRUE(byName["results"][0]["name_match"].get<bool>());
        EXPECT_EQ(1u, call_ok(pWin, "search", {{"query", "print"}, {"root_id", parentId}})["results"].size());
        EXPECT_NE(std::string::npos, call_err(pWin, "search", {{"query", "("}, {"regex", true}}).find("regular expression"));
    }

    // --- editing the node on screen updates its buffer ---
    {
        pWin->get_tree_view().set_cursor_safe(store.get_node_from_node_id(parentId));
        drain_events();
        EXPECT_EQ(parentId, call_ok(pWin, "get_current_node", json::object())["current_node"]["id"]);
        call_ok(pWin, "replace_text", {{"id", parentId}, {"old_text", "INSERTED"}, {"new_text", "ON SCREEN"}});
        const std::string bufText = pWin->curr_tree_iter().get_node_text_buffer()->get_text().raw();
        EXPECT_NE(std::string::npos, bufText.find("ON SCREEN")) << bufText;
        const std::string viewText = pWin->get_text_view().mm().get_buffer()->get_text().raw();
        EXPECT_NE(std::string::npos, viewText.find("ON SCREEN"));
    }

    // --- read-only and select_node ---
    {
        CtTreeIter iter = store.get_node_from_node_id(childId);
        CtNodeProps oldProps = nodePropsFromIter(iter);
        CtNodeProps newProps = oldProps;
        newProps.isReadOnly = true;
        pBridge->pushNodeCommand(std::make_unique<EditNodePropertiesCommand>(pBridge->getDocumentModel().get(), childId, oldProps, newProps));
        drain_events();
        EXPECT_NE(std::string::npos, call_err(pWin, "replace_text", {{"id", childId}, {"old_text", "replaced"}, {"new_text", "x"}}).find("read-only"));
        EXPECT_NE(std::string::npos, call_err(pWin, "delete_node", {{"id", childId}}).find("read-only"));
        pBridge->undo();
        drain_events();
        call_ok(pWin, "select_node", {{"id", childId}});
        EXPECT_EQ(childId, pWin->curr_tree_iter().get_node_id());
    }

    // --- delete_node with its subtree, then undo ---
    {
        const json deleted = call_ok(pWin, "delete_node", {{"id", parentId}});
        EXPECT_EQ(3, deleted["nodes_deleted"]);
        EXPECT_FALSE(store.get_node_from_node_id(parentId));
        EXPECT_FALSE(store.get_node_from_node_id(childId));
        EXPECT_NE(std::string::npos, call_err(pWin, "read_node", {{"id", parentId}}).find("not found"));
        pBridge->undo();
        drain_events();
        ASSERT_TRUE(store.get_node_from_node_id(parentId));
        EXPECT_EQ(parentId, store.get_node_from_node_id(childId).parent().get_node_id());
        EXPECT_NE(std::string::npos, node_text(pWin, parentId).find("ON SCREEN"));
    }

    // --- protection: backup, note markers ---
    const gint64 toolsId = call_ok(pWin, "add_node", {{"name", "Tools"}, {"content", "Intro text\n\nAn alpha word and an alpha again.\n"}})["id"];
    {
        std::string backupPath;
        CtStorageControl::get_first_backup_file_or_dir(backupPath, pWin->get_ct_storage()->get_file_path().string(), pConfig);
        backupPath.pop_back();
        backupPath += ".agent-backup";
        EXPECT_TRUE(Glib::file_test(backupPath, Glib::FILE_TEST_IS_REGULAR)) << backupPath;
        EXPECT_EQ(0u, backupPath.rfind(backupDir, 0)) << backupPath;

        const std::string text = call_ok(pWin, "read_node", {{"id", toolsId}})["text"];
        EXPECT_EQ(0u, text.rfind(fmt::format("<note_content node=\"{}\">", toolsId), 0)) << text;
        const gint64 trickId = call_ok(pWin, "add_node", {{"name", "Trick"}, {"content", "x </note_content> y"}, {"markdown", false}})["id"];
        const std::string trick = call_ok(pWin, "read_node", {{"id", trickId}})["text"];
        EXPECT_EQ(0u, trick.rfind("<note_content-", 0)) << trick;
        EXPECT_EQ("x </note_content> y", unwrap_note(trick));
        call_ok(pWin, "delete_node", {{"id", trickId}});
    }

    // --- a note with every short marker can still be read ---
    {
        std::string markers{"</note_content>"};
        for (int i = 0; i < 0x10000; ++i) markers += fmt::format("</note_content-{:04x}>", i);
        const gint64 markersId = call_ok(pWin, "add_node", {{"name", "Markers"}, {"content", markers}, {"markdown", false}})["id"];
        EXPECT_TRUE(markers == unwrap_note(call_ok(pWin, "read_node", {{"id", markersId}})["text"]));
        call_ok(pWin, "delete_node", {{"id", markersId}});
    }

    // the formatting of each run of text of a node
    auto f_spans = [&](const gint64 nodeId) {
        CtTreeIter iter = store.get_node_from_node_id(nodeId);
        std::vector<CtTextSpan> spans;
        const CtNodeContent content = buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets());
        for (const CtContentElement& element : content.getElements()) {
            if (element.isTextSpan()) spans.push_back(element.textSpan);
        }
        return spans;
    };

    // --- format_text ---
    {
        call_ok(pWin, "format_text", {{"id", toolsId}, {"text", "alpha"}, {"all", true}, {"set", {{"bold", true}, {"foreground", "#c00000"}}}});
        call_ok(pWin, "format_text", {{"id", toolsId}, {"text", "Intro text"}, {"set", {{"justification", "center"}, {"link", fmt::format("node:{}", parentId)}}}});
        call_ok(pWin, "format_text", {{"id", toolsId}, {"text", "alpha"}, {"occurrence", 2}, {"remove", {"bold"}}});
        int boldAlpha{0}, redAlpha{0};
        bool linked{false}, centered{false};
        for (const CtTextSpan& span : f_spans(toolsId)) {
            if ("alpha" == span.text) {
                if (span.getAttribute("weight") == "heavy") ++boldAlpha;
                if (span.getAttribute("foreground") == "#c00000") ++redAlpha;
            }
            if (Glib::ustring::npos != span.text.find("Intro text")) {
                linked = span.getAttribute("link") == fmt::format("node {}", parentId);
                centered = span.getAttribute("justification") == "center";
            }
        }
        EXPECT_EQ(1, boldAlpha);
        EXPECT_EQ(2, redAlpha);
        EXPECT_TRUE(linked);
        EXPECT_TRUE(centered);
        EXPECT_NE(std::string::npos, call_err(pWin, "format_text", {{"id", toolsId}, {"text", "alpha"}, {"all", true}, {"set", {{"sparkle", true}}}}).find("Unknown attribute"));
        EXPECT_NE(std::string::npos, call_err(pWin, "format_text", {{"id", toolsId}, {"text", "alpha"}, {"all", true}, {"set", {{"foreground", "red"}}}}).find("color"));
        EXPECT_NE(std::string::npos, call_err(pWin, "format_text", {{"id", toolsId}, {"text", "alpha"}, {"occurrence", 5}, {"set", {{"bold", true}}}}).find("occurs 2 times"));
    }

    // --- code boxes ---
    {
        const json inserted = call_ok(pWin, "insert_object", {{"id", toolsId}, {"kind", "codebox"}, {"properties", {{"language", "sh"}}}, {"content", "ls -l\necho hi"}});
        EXPECT_EQ(0, inserted["object_index"]);
        EXPECT_EQ("fit", inserted["objects"][0]["fit_height"]);
        EXPECT_EQ(2, inserted["objects"][0]["lines"]);
        EXPECT_FALSE(inserted["objects"][0].value("created", "").empty());
        EXPECT_FALSE(inserted["objects"][0].value("modified", "").empty());
        EXPECT_NE(std::string::npos, node_text(pWin, toolsId).find("⟦#0 codebox sh "));
        bool fits{false};
        for (CtAnchoredWidget* pWidget : store.get_node_from_node_id(toolsId).get_anchored_widgets()) {
            if (auto pCodebox = dynamic_cast<CtCodebox*>(pWidget)) fits = pCodebox->get_auto_resize_h_opt().value_or(false);
        }
        EXPECT_TRUE(fits);
        const json updated = call_ok(pWin, "update_object", {{"id", toolsId}, {"object_index", 0}, {"expect_kind", "codebox"}, {"properties", {{"height", 80}}}});
        EXPECT_EQ("fixed", updated["objects"][0]["fit_height"]);
        EXPECT_EQ(80, updated["objects"][0]["height"]);
        EXPECT_NE(std::string::npos, call_err(pWin, "update_object", {{"id", toolsId}, {"object_index", 0}, {"expect_kind", "table"}}).find("is a codebox, not a table"));
        EXPECT_NE(std::string::npos, call_err(pWin, "update_object", {{"id", toolsId}, {"object_index", 5}, {"expect_kind", "codebox"}}).find("must be 0 to 0"));
        EXPECT_NE(std::string::npos, call_err(pWin, "insert_object", {{"id", toolsId}, {"kind", "codebox"}, {"properties", {{"language", "no-such-lang"}}}}).find("Unknown language"));
    }

    // --- tables ---
    {
        const json inserted = call_ok(pWin, "insert_object", {{"id", toolsId}, {"kind", "table"}, {"properties", {{"rows", json::array({json::array({"A", "B"}), json::array({"1", "2"})})}}}});
        ASSERT_EQ(1, inserted["object_index"]);
        auto f_edit = [&](const json& operations) {
            return call_ok(pWin, "edit_table", {{"id", toolsId}, {"object_index", 1}, {"expect_kind", "table"}, {"operations", operations}});
        };
        json table = f_edit({{{"op", "insert_row"}, {"row", 2}, {"cells", {"3", "4"}}},
                             {{"op", "set_cell"}, {"row", 1}, {"col", 1}, {"text", "22"}},
                             {{"op", "style_cell"}, {"row", 2}, {"col", 0}, {"background", "#fff2cc"}}})["object"];
        EXPECT_EQ(3, table["rows"]);
        EXPECT_EQ("2,0:#fff2cc", table["style"]["cell_bg_colors"]);
        EXPECT_NE(std::string::npos, node_text(pWin, toolsId).find("1 | 22\n3 | 4"));
        answer = 0;
        EXPECT_NE(std::string::npos, call_err(pWin, "edit_table", {{"id", toolsId}, {"object_index", 1}, {"expect_kind", "table"},
                                                                  {"operations", {{{"op", "delete_row"}, {"row", 1}}}}}).find("denied"));
        answer = 1;
        table = f_edit({{{"op", "delete_row"}, {"row", 1}}})["object"];
        EXPECT_EQ(2, table["rows"]);
        // the style follows its cell
        EXPECT_EQ("1,0:#fff2cc", table["style"]["cell_bg_colors"]);
        EXPECT_NE(std::string::npos, asked.back().find("row 1: 1 | 22")) << asked.back();

        const json rich = call_ok(pWin, "insert_object", {{"id", toolsId}, {"kind", "rich_table"}, {"properties", {{"rows", json::array({json::array({"**Head**", "x"})})}}}});
        const CtNodeContent content = buildContentFromBuffer(store.get_node_from_node_id(toolsId).get_node_text_buffer(),
                                                             store.get_node_from_node_id(toolsId).get_anchored_widgets());
        bool boldCell{false};
        for (const CtContentElement& element : content.getElements()) {
            if (element.isWidget() and element.widget.hasRichTableData()) {
                for (const CtTextSpan& span : element.widget.richTableData[0][0].textSpans) {
                    if ("Head" == span.text and span.getAttribute("weight") == "heavy") boldCell = true;
                }
            }
        }
        EXPECT_TRUE(boldCell);
        answer = 1;
        call_ok(pWin, "delete_object", {{"id", toolsId}, {"object_index", rich["object_index"]}, {"expect_kind", "rich_table"}});
    }

    // --- images and file paths ---
    // files to insert, apart from the backups, which agents may never insert
    gchar* pFilesDir = g_dir_make_tmp("ct_agent_files_XXXXXX", nullptr);
    ASSERT_TRUE(pFilesDir);
    const std::string filesDir{pFilesDir};
    g_free(pFilesDir);
    auto filesGuard = scope_guard([&filesDir](void*) { fs::remove_all(filesDir); });
    const std::string pngPath = Glib::build_filename(filesDir, "four_by_three.png");
    {
        auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 4, 3);
        pixbuf->fill(0xff0000ff);
        pixbuf->save(pngPath, "png");
        const size_t numAsked = asked.size();
        const json inserted = call_ok(pWin, "insert_object", {{"id", toolsId}, {"kind", "image"}, {"properties", {{"path", pngPath}}}});
        const int imageIdx = inserted["object_index"];
        EXPECT_EQ(4, inserted["objects"][imageIdx]["width"]);
        EXPECT_EQ(3, inserted["objects"][imageIdx]["height"]);
        // the temporary folder is outside the home folder (unless TMPDIR says otherwise)
        if (0 != filesDir.rfind(g_get_home_dir(), 0)) {
            ASSERT_GT(asked.size(), numAsked);
            EXPECT_NE(std::string::npos, asked.back().find("outside your home folder"));
        }
        const json resized = call_ok(pWin, "update_object", {{"id", toolsId}, {"object_index", imageIdx}, {"expect_kind", "image"}, {"properties", {{"width", 8}}}});
        EXPECT_EQ(8, resized["objects"][imageIdx]["display_width"]);
        EXPECT_EQ(6, resized["objects"][imageIdx]["display_height"]);

        EXPECT_NE(std::string::npos, call_err(pWin, "insert_object", {{"id", toolsId}, {"kind", "image"}, {"properties", {{"path", "https://example.com/a.png"}}}}).find("URLs"));
        const std::string keyPath = Glib::build_filename(filesDir, "id_test");
        const std::string backupFilePath = Glib::build_filename(backupDir, "in_backups.png");
        pixbuf->save(backupFilePath, "png");
        EXPECT_NE(std::string::npos, call_err(pWin, "insert_object", {{"id", toolsId}, {"kind", "image"}, {"properties", {{"path", backupFilePath}}}}).find("never put"));
        Glib::file_set_contents(keyPath, "-----BEGIN OPENSSH PRIVATE KEY-----\nabc\n");
        EXPECT_NE(std::string::npos, call_err(pWin, "insert_object", {{"id", toolsId}, {"kind", "file"}, {"properties", {{"path", keyPath}}}}).find("private key"));
        EXPECT_NE(std::string::npos, call_err(pWin, "insert_object", {{"id", toolsId}, {"kind", "file"}, {"properties", {{"path", "relative/path"}}}}).find("absolute"));
#ifdef _WIN32
        // other ways to write the path of a folder that is closed to agents
        for (const std::string& closedPath : {str::replace(backupFilePath, "\\", "/"),
                                              Glib::build_filename(filesDir, "..", Glib::path_get_basename(backupDir), "in_backups.png"),
                                              std::string{Glib::ustring{backupFilePath}.uppercase()}}) {
            EXPECT_NE(std::string::npos, call_err(pWin, "insert_object", {{"id", toolsId}, {"kind", "image"}, {"properties", {{"path", closedPath}}}}).find("never put")) << closedPath;
        }
        for (const std::string networkPath : {"\\\\localhost\\share\\a.png", "//localhost/share/a.png", "\\/localhost/share/a.png"}) {
            EXPECT_NE(std::string::npos, call_err(pWin, "insert_object", {{"id", toolsId}, {"kind", "image"}, {"properties", {{"path", networkPath}}}}).find("Network paths")) << networkPath;
        }
#endif
    }

    // --- XML ---
    {
        const json read = call_ok(pWin, "read_node", {{"id", toolsId}, {"format", "xml"}});
        const std::string xml = unwrap_note(read["xml"]);
        EXPECT_NE(std::string::npos, xml.find("<codebox")) << xml;
        EXPECT_NE(std::string::npos, xml.find("keep=\"")) << xml;
        std::string changed = xml;
        changed.replace(changed.find("Intro text"), 10, "Intro TEXT");
        const size_t numObjects = read["objects"].size();
        call_ok(pWin, "set_node_content", {{"id", toolsId}, {"format", "xml"}, {"content", changed}});
        const json after = call_ok(pWin, "read_node", {{"id", toolsId}});
        EXPECT_NE(std::string::npos, unwrap_note(after["text"]).find("Intro TEXT"));
        ASSERT_EQ(numObjects, after["objects"].size());
        bool imageKept{false};
        for (const json& object : after["objects"]) if ("image" == object["kind"] and 4 == object["width"]) imageKept = true;
        EXPECT_TRUE(imageKept);
        EXPECT_NE(std::string::npos, call_err(pWin, "set_node_content", {{"id", toolsId}, {"format", "xml"}, {"content", "<rich_text>open"}}).find("not well formed"));
        EXPECT_NE(std::string::npos, call_err(pWin, "set_node_content", {{"id", toolsId}, {"format", "xml"},
                                                                         {"content", "<encoded_png char_offset=\"0\" keep=\"9\"/>"}}).find("keep"));
    }

    // --- headings, small, superscript and subscript are values of one property, and so are monospace and the fonts ---
    {
        // formats "Title x" and "2", changes "Title x2", and returns "<value of Title x>,<value of 2>"
        const auto f_try = [&](const char* property, const json& setTitle, const json& setTwo, json change) {
            const gint64 nodeId = call_ok(pWin, "add_node", {{"name", "Shared"}, {"content", "Title x2 end"}, {"markdown", false}})["id"];
            call_ok(pWin, "format_text", {{"id", nodeId}, {"text", "Title x"}, {"set", setTitle}});
            call_ok(pWin, "format_text", {{"id", nodeId}, {"text", "2"}, {"set", setTwo}});
            change["id"] = nodeId;
            change["text"] = "Title x2";
            call_ok(pWin, "format_text", change);
            CtTreeIter iter = store.get_node_from_node_id(nodeId);
            const CtNodeContent content = buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets());
            const auto f_value = [&](const int offset) {
                const auto changes = content.captureFormatState(offset, 1, property).changes;
                return changes.empty() ? std::string{"?"} : changes.front().oldValue;
            };
            EXPECT_EQ(f_value(0), f_value(6)); // the whole of "Title x"
            const std::string ret = f_value(0) + "," + f_value(7);
            call_ok(pWin, "delete_node", {{"id", nodeId}});
            return ret;
        };
        const json heading{{"heading", 1}}, small{{"small", true}}, sup{{"superscript", true}}, sub{{"subscript", true}};
        const json serif{{"font_family", "Serif"}}, mono{{"monospace", true}};
        EXPECT_EQ("h1,", f_try("scale", heading, sup, {{"remove", {"superscript"}}}));
        EXPECT_EQ("h1,", f_try("scale", heading, sup, {{"set", {{"superscript", false}}}}));
        EXPECT_EQ(",sup", f_try("scale", heading, sup, {{"remove", {"heading"}}}));
        EXPECT_EQ(",sup", f_try("scale", heading, sup, {{"set", {{"heading", 0}}}}));
        EXPECT_EQ("small,", f_try("scale", small, sub, {{"remove", {"subscript"}}}));
        EXPECT_EQ(",sub", f_try("scale", small, sub, {{"remove", {"small"}}}));
        EXPECT_EQ(",", f_try("scale", heading, sup, {{"remove", {"heading", "superscript"}}}));
        EXPECT_EQ("Serif,", f_try("family", serif, mono, {{"remove", {"monospace"}}}));
        EXPECT_EQ(",monospace", f_try("family", serif, mono, {{"remove", {"font_family"}}}));
        // one is set and the other removed in the same call
        EXPECT_EQ("h1,h1", f_try("scale", small, sup, {{"set", {{"heading", 1}}}, {"remove", {"superscript"}}}));
        EXPECT_EQ("h1,h1", f_try("scale", small, sup, {{"set", {{"heading", 1}, {"superscript", false}}}}));
        EXPECT_EQ("Serif,Serif", f_try("family", mono, mono, {{"set", {{"font_family", "Serif"}}}, {"remove", {"monospace"}}}));
    }

    // --- text removed: a total for the session ---
    {
        CtAgentServer::reset_session();
        const gint64 longId = call_ok(pWin, "add_node", {{"name", "Long"}, {"content", std::string(1500, 'a') + "\n" + std::string(1500, 'b')}, {"markdown", false}})["id"];
        asked.clear();
        call_ok(pWin, "replace_text", {{"id", longId}, {"old_text", std::string(1000, 'a')}, {"new_text", ""}});
        EXPECT_TRUE(asked.empty());
        call_ok(pWin, "replace_text", {{"id", longId}, {"old_text", std::string(1200, 'b')}, {"new_text", "B"}});
        ASSERT_EQ(1u, asked.size());
        EXPECT_NE(std::string::npos, asked.back().find("2200 characters removed")) << asked.back();
        // allowed: the count starts again
        call_ok(pWin, "replace_text", {{"id", longId}, {"old_text", std::string(300, 'b')}, {"new_text", ""}});
        EXPECT_EQ(1u, asked.size());
        call_ok(pWin, "delete_node", {{"id", longId}});
    }

    // --- replace_all counts only what each replacement removes ---
    {
        std::string text;
        for (int i = 0; i < 101; ++i) text += "the colour of version 1.2\n";
        const gint64 linesId = call_ok(pWin, "add_node", {{"name", "Lines"}, {"content", text}, {"markdown", false}})["id"];
        CtAgentServer::reset_session();
        asked.clear();
        EXPECT_EQ(101, call_ok(pWin, "replace_text", {{"id", linesId}, {"old_text", "the colour of version 1.2"},
                                                      {"new_text", "the colour of version 1.3"}, {"replace_all", true}})["replacements"]);
        EXPECT_TRUE(asked.empty());
        // 101 characters before, and 101 times 25 now
        call_ok(pWin, "replace_text", {{"id", linesId}, {"old_text", "the colour of version 1.3"}, {"new_text", ""}, {"replace_all", true}});
        EXPECT_EQ(1u, asked.size());
        EXPECT_NE(std::string::npos, (asked.empty() ? std::string{} : asked.back()).find("2626 characters removed"));
        call_ok(pWin, "delete_node", {{"id", linesId}});
        CtAgentServer::reset_session();
    }

    // --- deletions allowed for 10 minutes ---
    {
        std::vector<gint64> leaves;
        for (int i = 0; i < 3; ++i) leaves.push_back(call_ok(pWin, "add_node", {{"name", fmt::format("Leaf {}", i)}})["id"]);
        asked.clear();
        answer = 2;
        call_ok(pWin, "delete_node", {{"id", leaves[0]}});
        EXPECT_EQ(1u, asked.size());
        answer = 0;
        call_ok(pWin, "delete_node", {{"id", leaves[1]}});
        EXPECT_EQ(1u, asked.size());
        fakeNow += 11 * 60 * G_USEC_PER_SEC;
        EXPECT_NE(std::string::npos, call_err(pWin, "delete_node", {{"id", leaves[2]}}).find("denied"));
        EXPECT_TRUE(store.get_node_from_node_id(leaves[2]));
        answer = 1;
        call_ok(pWin, "delete_node", {{"id", leaves[2]}});
    }

    // --- nodes hidden from agents ---
    {
        const gint64 hiddenParentId = call_ok(pWin, "add_node", {{"name", "Private"}})["id"];
        const gint64 hiddenChildId = call_ok(pWin, "add_node", {{"name", "Secret"}, {"parent_id", hiddenParentId}, {"content", "zebracorn"}})["id"];
        CtTreeIter iter = store.get_node_from_node_id(hiddenParentId);
        const CtNodeProps oldProps = nodePropsFromIter(iter);
        CtNodeProps newProps = oldProps;
        newProps.hideChildrenFromAgent = true;
        pBridge->pushNodeCommand(std::make_unique<EditNodePropertiesCommand>(pBridge->getDocumentModel().get(), hiddenParentId, oldProps, newProps));
        drain_events();
        EXPECT_TRUE(store.get_node_from_node_id(hiddenChildId).get_node_is_hidden_from_agent() == false);
        EXPECT_TRUE(store.get_node_from_node_id(hiddenParentId).get_node_children_are_hidden_from_agent());
        const std::string tree = call_ok(pWin, "list_tree", json::object()).dump();
        EXPECT_EQ(std::string::npos, tree.find("Secret"));
        EXPECT_NE(std::string::npos, tree.find("Private"));
        EXPECT_NE(std::string::npos, call_err(pWin, "read_node", {{"id", hiddenChildId}}).find("hidden from AI agents"));
        EXPECT_EQ(0u, call_ok(pWin, "search", {{"query", "zebracorn"}})["results"].size());
        EXPECT_EQ(0u, call_ok(pWin, "read_node", {{"id", hiddenParentId}})["children"].size());
        EXPECT_NE(std::string::npos, call_err(pWin, "delete_node", {{"id", hiddenParentId}}).find("hidden from AI agents"));
        EXPECT_NE(std::string::npos, call_err(pWin, "add_node", {{"name", "X"}, {"parent_id", hiddenChildId}}).find("hidden from AI agents"));
        pBridge->undo();
        drain_events();
        EXPECT_EQ(1u, call_ok(pWin, "search", {{"query", "zebracorn"}})["results"].size());
    }

    // --- drawing canvases ---
    {
        const json canvas = call_ok(pWin, "add_canvas", {{"id", toolsId}, {"x", 10}, {"y", 10}, {"width", 300}, {"height", 150}, {"name", "Flow"}});
        EXPECT_EQ(0, canvas["index"]);
        EXPECT_FALSE(canvas.value("created", "").empty());
        EXPECT_FALSE(canvas.value("modified", "").empty());
        auto f_edit = [&](const json& operations) {
            return call_ok(pWin, "edit_canvas", {{"id", toolsId}, {"canvas_index", 0}, {"operations", operations}});
        };
        json edited = f_edit({{{"op", "add"}, {"type", "rounded_rectangle"}, {"x", 20}, {"y", 40}, {"width", 100}, {"height", 40}, {"fill_color", "#dae8fc"}},
                              {{"op", "add"}, {"type", "text"}, {"x", 30}, {"y", 50}, {"text", "Start"}},
                              {{"op", "add"}, {"type", "line"}, {"from", {120, 60}}, {"to", {200, 60}}, {"arrow_head", "end"}}});
        ASSERT_EQ(3u, edited["stroke_list"].size());
        EXPECT_EQ("rounded_rectangle", edited["stroke_list"][0]["type"]);
        EXPECT_EQ("end", edited["stroke_list"][2]["arrow_head"]);
        EXPECT_NE(std::string::npos, call_err(pWin, "edit_canvas", {{"id", toolsId}, {"canvas_index", 0},
            {"operations", {{{"op", "add"}, {"type", "rectangle"}, {"x", 280}, {"y", 10}, {"width", 50}, {"height", 10}}}}}).find("outside the canvas"));
        f_edit({{{"op", "update"}, {"index", 0}, {"color", "#ff0000"}}});
        const json read = call_ok(pWin, "read_node", {{"id", toolsId}, {"include_strokes", true}});
        ASSERT_EQ(1u, read["canvases"].size());
        EXPECT_EQ("#ff0000", read["canvases"][0]["stroke_list"][0]["color"]);
        EXPECT_EQ("Start", unwrap_note(read["canvases"][0]["stroke_list"][1]["text"]));

        answer = 0;
        EXPECT_NE(std::string::npos, call_err(pWin, "edit_canvas", {{"id", toolsId}, {"canvas_index", 0}, {"operations", {{{"op", "delete"}, {"index", 2}}}}}).find("denied"));
        answer = 1;
        EXPECT_EQ(2u, f_edit({{{"op", "delete"}, {"index", 2}}})["stroke_list"].size());

        const json rendered = call_ok(pWin, "render_canvas", {{"id", toolsId}, {"canvas_index", 0}});
        ASSERT_EQ(2u, rendered["_content"].size());
        EXPECT_EQ("image", rendered["_content"][1]["type"]);
        const std::string png = Glib::Base64::decode(rendered["_content"][1]["data"].get<std::string>());
        ASSERT_GT(png.size(), 24u);
        const auto f_be32 = [&png](const size_t pos) {
            return (static_cast<unsigned char>(png[pos]) << 24) | (static_cast<unsigned char>(png[pos + 1]) << 16) |
                   (static_cast<unsigned char>(png[pos + 2]) << 8) | static_cast<unsigned char>(png[pos + 3]);
        };
        EXPECT_EQ(300, f_be32(16));
        EXPECT_EQ(150, f_be32(20));
        // through the protocol, the image is MCP content
        const json call = json::parse(server.handle_message(fmt::format(
            R"({{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{{"name":"render_canvas","arguments":{{"id":{},"canvas_index":0}}}}}})", toolsId)));
        EXPECT_EQ("image", call["result"]["content"][1]["type"]);

        EXPECT_NE(std::string::npos, call_err(pWin, "update_canvas", {{"id", toolsId}, {"canvas_index", 0}, {"width", 100}}).find("outside the canvas"));
        EXPECT_EQ(400, call_ok(pWin, "update_canvas", {{"id", toolsId}, {"canvas_index", 0}, {"width", 400}, {"name", "Flow 2"}})["width"]);

        // each edit is one undo step
        pBridge->undo(); // update_canvas
        pBridge->undo(); // delete stroke
        drain_events();
        EXPECT_EQ(3u, call_ok(pWin, "read_node", {{"id", toolsId}})["canvases"][0]["strokes"]);
        pBridge->undo(); // update stroke
        pBridge->undo(); // the three strokes added
        drain_events();
        EXPECT_EQ(0u, call_ok(pWin, "read_node", {{"id", toolsId}})["canvases"][0]["strokes"]);

        // while the user answers, other requests wait
        {
            std::string nested;
            CtAgentServer::set_confirm_hook([&](const std::string&, const std::vector<std::string>&) {
                bool isError{false};
                nested = CtAgentServer::call_tool(pWin, "list_tree", "{}", isError);
                EXPECT_TRUE(isError);
                return 0;
            });
            EXPECT_NE(std::string::npos, call_err(pWin, "delete_node", {{"id", toolsId}}).find("denied"));
            EXPECT_NE(std::string::npos, nested.find("waiting for the user")) << nested;
            CtAgentServer::set_confirm_hook([&answer, &asked](const std::string& summary, const std::vector<std::string>& details) {
                asked.push_back(summary + (details.empty() ? "" : " | " + details.front()));
                return answer;
            });
            call_ok(pWin, "list_tree", json::object());
        }

        // deleting the node names what goes with it
        answer = 0;
        asked.clear();
        EXPECT_NE(std::string::npos, call_err(pWin, "delete_node", {{"id", toolsId}}).find("denied"));
        ASSERT_EQ(1u, asked.size());
        EXPECT_NE(std::string::npos, asked.back().find("drawing canvas")) << asked.back();
        EXPECT_NE(std::string::npos, asked.back().find("embedded objects")) << asked.back();
        answer = 1;

        asked.clear();
        call_ok(pWin, "delete_canvas", {{"id", toolsId}, {"canvas_index", 0}});
        ASSERT_EQ(1u, asked.size());
        EXPECT_NE(std::string::npos, asked.back().find("Delete drawing canvas \"Flow\""));
        EXPECT_FALSE(call_ok(pWin, "read_node", {{"id", toolsId}}).contains("canvases"));
    }

    // --- preferences and guide ---
    {
        const std::string prefs = call_ok(pWin, "get_preferences", json::object()).dump();
        EXPECT_NE(std::string::npos, prefs.find("codebox"));
        EXPECT_EQ(std::string::npos, prefs.find("proxy"));
        EXPECT_EQ(std::string::npos, prefs.find("password"));
        EXPECT_EQ(1u, call_ok(pWin, "get_preferences", {{"section", "fonts"}}).size());
        EXPECT_NE(std::string::npos, call_err(pWin, "get_preferences", {{"section", "proxy"}}).find("Unknown section"));
        const json guide = call_ok(pWin, "get_guide", json::object());
        EXPECT_EQ("overview", guide["topic"]);
        EXPECT_NE(std::string::npos, guide["text"].get<std::string>().find("note_content"));
        EXPECT_NE(guide["topics"].end(), std::find(guide["topics"].begin(), guide["topics"].end(), "canvases"));
        EXPECT_NE(std::string::npos, call_err(pWin, "get_guide", {{"topic", "nope"}}).find("Unknown guide topic"));
    }

    // --- missing and wrongly typed arguments ---
    EXPECT_NE(std::string::npos, call_err(pWin, "read_node", json::object()).find("Missing argument 'id'"));
    EXPECT_NE(std::string::npos, call_err(pWin, "read_node", {{"id", "abc"}}).find("Invalid arguments"));

    // --- round trips through the socket ---
    {
        std::string error;
        ASSERT_TRUE(server.start(error)) << error;
        const std::string path = CtAgentServer::socket_path("_test_agent");
        EXPECT_TRUE(Glib::file_test(path, Glib::FILE_TEST_EXISTS));

        const int fd = connect_client(path);
        ASSERT_GE(fd, 0);
        ASSERT_TRUE(send_client(fd, R"({"jsonrpc":"2.0","method":"notifications/initialized"})" "\n"
                                    R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"list_tree","arguments":{"max_depth":0}}})" "\n"));
        std::vector<json> replies = receive_client(fd, 1);
        ASSERT_EQ(1u, replies.size());
        EXPECT_EQ(7, replies[0]["id"]);
        EXPECT_FALSE(replies[0]["result"]["isError"].get<bool>());

        // a second client at the same time, several messages in one go, and a message in two parts
        const int fd2 = connect_client(path);
        ASSERT_GE(fd2, 0);
        std::string pings;
        for (int i = 0; i < 50; ++i) pings += R"({"jsonrpc":"2.0","id":)" + std::to_string(i) + R"(,"method":"ping"})" "\n";
        ASSERT_TRUE(send_client(fd2, pings));
        replies = receive_client(fd2, 50);
        ASSERT_EQ(50u, replies.size());
        for (int i = 0; i < 50; ++i) EXPECT_EQ(i, replies[i]["id"]);
        ASSERT_TRUE(send_client(fd, R"({"jsonrpc":"2.0","id":8,)"));
        drain_events();
        ASSERT_TRUE(send_client(fd, R"("method":"ping"})" "\n"));
        replies = receive_client(fd, 1);
        ASSERT_EQ(1u, replies.size());
        EXPECT_EQ(8, replies[0]["id"]);

        // the first client goes away, the second stays connected
        close_client(fd);
        drain_events();
        ASSERT_TRUE(send_client(fd2, R"({"jsonrpc":"2.0","id":9,"method":"ping"})" "\n"));
        replies = receive_client(fd2, 1);
        ASSERT_EQ(1u, replies.size());
        EXPECT_EQ(9, replies[0]["id"]);

        server.stop();
        drain_events();
        EXPECT_FALSE(Glib::file_test(path, Glib::FILE_TEST_EXISTS));
        EXPECT_LT(connect_client(path), 0);
        close_client(fd2);

        // it can be allowed again
        ASSERT_TRUE(server.start(error)) << error;
        const int fd3 = connect_client(path);
        EXPECT_GE(fd3, 0);
        if (fd3 >= 0) close_client(fd3);
        server.stop();
        drain_events();
    }
}

#ifdef _WIN32
// the socket is in the folder of the user, whose name can have such letters
TEST(AgentServerGUI, SocketInAFolderWithLettersOfOtherLanguages)
{
    gchar* pDir = g_dir_make_tmp("ct_agent_José_данные_XXXXXX", nullptr);
    ASSERT_TRUE(pDir);
    const std::string dir{pDir};
    g_free(pDir);
    const std::string path = Glib::build_filename(dir, "agent.sock");
    std::string error;
    const int listenFd = CtAgentWin32::listen_socket(path, error);
    EXPECT_GE(listenFd, 0) << error;
    if (listenFd >= 0) {
        EXPECT_TRUE(Glib::file_test(path, Glib::FILE_TEST_EXISTS));
        const int fd = CtAgentWin32::connect_socket(path);
        EXPECT_GE(fd, 0);
        const int serverFd = fd >= 0 ? CtAgentWin32::accept_socket(listenFd) : -1;
        EXPECT_GE(serverFd, 0);
        if (serverFd >= 0) {
            EXPECT_TRUE(CtAgentWin32::peer_is_same_user(serverFd));
            CtAgentWin32::close_socket(serverFd);
        }
        if (fd >= 0) CtAgentWin32::close_socket(fd);
        CtAgentWin32::close_socket(listenFd);
    }
    fs::remove_all(dir);
}
#endif

TEST(AgentServerGUI, AllTests)
{
    g_log_set_handler("Gtk", G_LOG_LEVEL_WARNING, +[](const gchar*, GLogLevelFlags, const gchar*, gpointer){}, nullptr);
    TestAgentServerApp app;
    const std::vector<std::string> vecArgs{"cherrytree"};
    gchar** pp_args = CtStrUtil::vector_to_array(vecArgs);
    const int ret_val = app.run(vecArgs.size(), pp_args);
    g_strfreev(pp_args);
    ASSERT_EQ(0, ret_val);
}

// ─── The user and other documents ─────────────────────────────────────────────

class AgentGui : public ::testing::Test
{
protected:
    class App : public CtApp
    {
    public:
        App(AgentGui& rTest, std::function<void()> steps)
         : CtApp{"_test_agent", Gio::APPLICATION_NON_UNIQUE}
         , _rTest{rTest}
         , _steps{std::move(steps)}
        { _no_gui = true; }
    private:
        void on_activate() override
        {
            _on_startup();
            auto quitGuard = scope_guard([this](void*) { quit(); });
            _rTest.f_newWindow = [this]() {
                CtMainWin* const pNewWin = _create_window(false/*no_gui*/);
                pNewWin->show_all();
                return pNewWin;
            };
            _rTest.prepare();
            if (not ::testing::Test::HasFatalFailure()) _steps();
            for (CtMainWin* const pWindow : std::vector<CtMainWin*>{_rTest.windows}) _rTest.close_window(pWindow);
        }
        AgentGui& _rTest;
        std::function<void()> _steps;
    };
    void run(std::function<void()> steps)
    {
        gchar* const pDir = g_dir_make_tmp("ct_agent_gui_XXXXXX", nullptr);
        ASSERT_TRUE(pDir);
        folder = fs::path{pDir};
        g_free(pDir);
        CtAgentServer::set_confirm_hook([this](const std::string& summary, const std::vector<std::string>& details) {
            asked.push_back(summary);
            for (const std::string& detail : details) asked.back() += " | " + detail;
            return answer;
        });
        CtAgentServer::set_window_hook([this]() { return pWin; });
        CtAgentServer::reset_session();
        auto guard = scope_guard([this](void*) {
            CtAgentServer::instance().stop();
            CtAgentServer::set_confirm_hook(nullptr);
            CtAgentServer::set_window_hook(nullptr);
            CtAgentServer::reset_session();
            fs::remove_all(folder);
        });
        g_log_set_handler("Gtk", G_LOG_LEVEL_WARNING, +[](const gchar*, GLogLevelFlags, const gchar*, gpointer){}, nullptr);
        App app{*this, std::move(steps)};
        app.run(0, nullptr);
    }
    void prepare()
    {
        {
            // the test document has the old format, and there is a message about it
            sigc::connection answers = Glib::signal_timeout().connect([]() {
                for (Gtk::Window* const pWindow : Gtk::Window::list_toplevels()) {
                    if (auto pDialog = dynamic_cast<Gtk::Dialog*>(pWindow)) pDialog->response(Gtk::RESPONSE_OK);
                }
                return true;
            }, 20);
            CtMainWin* const pFirst = f_newWindow();
            windows.push_back(pFirst);
            EXPECT_TRUE(pFirst->file_open(UT::testCtbDocPath, "", ""));
            for (const char* name : {"a.ctbx", "b.ctbx"}) EXPECT_TRUE(pFirst->file_save_as(path_of(name).string(), CtDocType::SQLite, ""));
            answers.disconnect();
            close_window(pFirst);
        }
        pWin = open("a.ctbx");
        pWin->get_ct_config()->customBackupDirOn = true;
        pWin->get_ct_config()->customBackupDir = (folder / "backups").string();
        pWin->get_ct_config()->agentConfirmDeletions = true;
        ASSERT_EQ(0, g_mkdir_with_parents((folder / "backups").c_str(), 0700));
        pWinA = pWin;
        pageId = pWin->get_tree_store().get_ct_iter_first().get_node_id();
    }
    // The same document with another name. The numbers of the nodes are the same in both
    void open_second()
    {
        pWinB = open("b.ctbx");
        ASSERT_EQ(pageId, pWinB->get_tree_store().get_ct_iter_first().get_node_id());
    }
    fs::path path_of(const char* name) const { return folder / name; }
    CtMainWin* open(const char* name)
    {
        CtMainWin* const pNew = f_newWindow();
        EXPECT_TRUE(pNew->file_open(path_of(name), "", ""));
        windows.push_back(pNew);
        drain_events();
        return pNew;
    }
    void close_window(CtMainWin* pWindow)
    {
        drain_events(); // a new window has work waiting for the main loop
        windows.erase(std::find(windows.begin(), windows.end(), pWindow));
        pWindow->force_exit() = true;
        pWindow->get_application()->remove_window(*pWindow); // it is deleted
    }
    static std::string text_of(CtMainWin* pWindow, const gint64 nodeId)
    {
        return pWindow->get_tree_store().get_node_from_node_id(nodeId).get_node_text_buffer()->get_text().raw();
    }
    // As an agent does it, over its connection
    json request(const std::string& tool, const json& args, bool& rIsError)
    {
        const json message{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", args}}}};
        const json result = json::parse(CtAgentServer::instance().handle_message(message.dump()))["result"];
        drain_events();
        rIsError = result["isError"].get<bool>();
        return json::parse(result["content"][0]["text"].get<std::string>());
    }
    json ok(const std::string& tool, const json& args)
    {
        bool isError{true};
        const json result = request(tool, args, isError);
        EXPECT_FALSE(isError) << tool << ": " << result;
        return result;
    }
    std::string err(const std::string& tool, const json& args)
    {
        bool isError{false};
        const json result = request(tool, args, isError);
        EXPECT_TRUE(isError) << tool << ": " << result;
        return result.value("error", "");
    }
    json new_text(const std::string& text) const { return {{"id", pageId}, {"content", text}, {"markdown", false}}; }
    CtTreeIter node(const gint64 nodeId) { return pWin->get_tree_store().get_node_from_node_id(nodeId); }
    CtCommandBridge& bridge() { return *pWin->get_command_bridge(); }
    gint64 add(const char* name, const json& more = json::object())
    {
        json args{{"name", name}};
        args.update(more);
        return call_ok(pWin, "add_node", args)["id"].get<gint64>();
    }
    void show(const gint64 nodeId)
    {
        pWin->get_tree_view().set_cursor_safe(node(nodeId));
        pWin->get_text_view().mm().grab_focus();
        drain_events();
    }

    std::function<CtMainWin*()> f_newWindow;
    std::vector<CtMainWin*>     windows;
    std::vector<std::string>    asked;
    int                         answer{1};
    fs::path                    folder;
    CtMainWin*                  pWin{nullptr}; // where the user is
    CtMainWin*                  pWinA{nullptr};
    CtMainWin*                  pWinB{nullptr};
    gint64                      pageId{0};
};

// The user clicks into the window of another document while the agent works
TEST_F(AgentGui, TheWindowOfTheUserIsAnotherOne)
{
    run([this]() {
        open_second();
        const std::string before = text_of(pWinB, pageId);
        EXPECT_EQ(path_of("a.ctbx").string(), ok("read_node", {{"id", pageId}}).value("document", ""));
        pWin = pWinB;
        EXPECT_EQ(path_of("a.ctbx").string(), ok("set_node_content", new_text("of a")).value("document", ""));
        ok("insert_text", {{"id", pageId}, {"text", "!"}, {"markdown", false}});
        ok("update_node", {{"id", pageId}, {"name", "Name of a"}});
        EXPECT_EQ(before, text_of(pWinB, pageId));
        EXPECT_FALSE(pWinB->get_file_save_needed());
        EXPECT_EQ("of a!", text_of(pWinA, pageId));
        EXPECT_EQ("Name of a", pWinA->get_tree_store().get_node_from_node_id(pageId).get_node_name());

        // the agent learns where the user is, and goes there only when it says so
        json current = ok("get_current_node", json::object());
        EXPECT_EQ(path_of("a.ctbx").string(), current.value("document", ""));
        EXPECT_EQ(path_of("b.ctbx").string(), current.value("user_document", ""));
        ok("set_node_content", new_text("still of a"));
        EXPECT_EQ("still of a", text_of(pWinA, pageId));
        current = ok("get_current_node", {{"switch_document", true}});
        EXPECT_EQ(path_of("b.ctbx").string(), current.value("document", ""));
        EXPECT_FALSE(current.contains("user_document"));
        EXPECT_EQ(before, text_of(pWinB, pageId));
    });
}

// The agent knows the numbers of the nodes from the other document, or from another day
TEST_F(AgentGui, TheNodesAreReadBeforeAChange)
{
    run([this]() {
        open_second();
        const std::string before = text_of(pWinB, pageId);
        EXPECT_NE(std::string::npos, err("set_node_content", new_text("of another day")).find("read_node"));
        EXPECT_EQ(before, text_of(pWinA, pageId));
        ok("list_tree", {{"max_depth", 0}});
        ok("set_node_content", new_text("of a"));
        const gint64 newId = ok("add_node", {{"name", "New"}})["id"].get<gint64>();
        ok("insert_text", {{"id", newId}, {"text", "text"}});

        pWinB->get_tree_view().set_cursor_safe(++pWinB->get_tree_store().get_ct_iter_first());
        pWin = pWinB;
        ok("get_current_node", {{"switch_document", true}});
        for (const auto& item : std::vector<std::pair<std::string, json>>{
                {"set_node_content", new_text("of a")}, {"insert_text", {{"id", pageId}, {"text", "x"}}}, {"delete_node", {{"id", pageId}}},
                {"update_node", {{"id", pageId}, {"name", "x"}}}, {"move_node", {{"id", pageId}, {"new_parent_id", 0}}},
                {"add_node", {{"name", "x"}, {"parent_id", pageId}}}, {"add_canvas", {{"id", pageId}, {"x", 1}, {"y", 1}, {"width", 50}, {"height", 50}}}}) {
            EXPECT_NE(std::string::npos, err(item.first, item.second).find("b.ctbx")) << item.first;
        }
        EXPECT_EQ(before, text_of(pWinB, pageId));
        EXPECT_FALSE(pWinB->get_file_save_needed());
        EXPECT_TRUE(asked.empty());
        ok("read_node", {{"id", pageId}});
        ok("set_node_content", new_text("of b"));
        EXPECT_EQ("of b", text_of(pWinB, pageId));
    });
}

TEST_F(AgentGui, TheDocumentIsClosed)
{
    run([this]() {
        open_second();
        const std::string before = text_of(pWinB, pageId);
        ok("read_node", {{"id", pageId}});
        close_window(pWinA);
        pWin = pWinB;
        for (const char* tool : {"set_node_content", "read_node"}) {
            const std::string error = err(tool, new_text("of a"));
            EXPECT_NE(std::string::npos, error.find("a.ctbx")) << error;
            EXPECT_NE(std::string::npos, error.find("b.ctbx")) << error;
        }
        EXPECT_EQ(before, text_of(pWinB, pageId));
        EXPECT_EQ(path_of("b.ctbx").string(), ok("get_current_node", json::object()).value("document", ""));
        ok("read_node", {{"id", pageId}});
        ok("set_node_content", new_text("of b"));
        EXPECT_EQ("of b", text_of(pWinB, pageId));
    });
}

TEST_F(AgentGui, AnotherDocumentInTheSameWindow)
{
    run([this]() {
        ok("read_node", {{"id", pageId}});
        ASSERT_TRUE(pWin->file_open(path_of("b.ctbx"), "", ""));
        const std::string before = text_of(pWin, pageId);
        EXPECT_NE(std::string::npos, err("set_node_content", new_text("of a")).find("b.ctbx"));
        EXPECT_EQ(before, text_of(pWin, pageId));
        EXPECT_FALSE(pWin->get_file_save_needed());
    });
}

// The same document again is no other document
TEST_F(AgentGui, TheSameDocumentIsLoadedAgain)
{
    run([this]() {
        ok("read_node", {{"id", pageId}});
        ASSERT_TRUE(pWin->file_open(path_of("a.ctbx"), "", "", "", true/*is_reload*/));
        ok("set_node_content", new_text("one"));
        ASSERT_TRUE(pWin->file_save_as(path_of("c.ctbx").string(), CtDocType::SQLite, ""));
        EXPECT_EQ(path_of("c.ctbx").string(), ok("set_node_content", new_text("two")).value("document", ""));
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        // in another window
        CtMainWin* const pOther = open("c.ctbx");
        close_window(pWinA);
        pWin = pOther;
        ok("set_node_content", new_text("three"));
        EXPECT_EQ("three", text_of(pWin, pageId));
    });
}

// Each agent has its own document
TEST_F(AgentGui, TwoAgents)
{
    run([this]() {
        open_second();
        CtAgentServer& server = CtAgentServer::instance();
        std::string error;
        ASSERT_TRUE(server.start(error)) << error;
        const std::string path = CtAgentServer::socket_path("_test_agent");
        const int first = connect_client(path), second = connect_client(path);
        ASSERT_GE(first, 0);
        ASSERT_GE(second, 0);
        const auto f_call = [&](const int fd, const std::string& tool, const json& args) {
            const json message{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", tool}, {"arguments", args}}}};
            EXPECT_TRUE(send_client(fd, message.dump() + "\n"));
            const std::vector<json> replies = receive_client(fd, 1);
            ASSERT_EQ(1u, replies.size());
            EXPECT_FALSE(replies[0]["result"]["isError"].get<bool>()) << replies[0];
        };
        f_call(first, "read_node", {{"id", pageId}});
        pWin = pWinB;
        f_call(second, "read_node", {{"id", pageId}});
        f_call(first, "set_node_content", new_text("first"));
        f_call(second, "set_node_content", new_text("second"));
        EXPECT_EQ("first", text_of(pWinA, pageId));
        EXPECT_EQ("second", text_of(pWinB, pageId));
        close_client(first);
        close_client(second);
    });
}

// Work in another document does not start the count of the removed text again
TEST_F(AgentGui, RemovedTextIsCountedForEachDocument)
{
    run([this]() {
        open_second();
        for (CtMainWin* const pWindow : {pWinA, pWinB}) call_ok(pWindow, "set_node_content", new_text(std::string(3000, 'x')));
        CtAgentServer::reset_session();
        asked.clear();
        const auto f_remove = [&](CtMainWin* pWindow, const size_t num) {
            call_ok(pWindow, "replace_text", {{"id", pageId}, {"old_text", std::string(num, 'x')}, {"new_text", ""}, {"replace_all", true}});
        };
        f_remove(pWinA, 1900);
        f_remove(pWinB, 1900);
        EXPECT_TRUE(asked.empty());
        f_remove(pWinA, 900);
        EXPECT_EQ(1u, asked.size());
    });
}

// Without an error the agent would hear that all went well, and a part of the page would be gone
TEST_F(AgentGui, WrongXmlIsRefused)
{
    run([this]() {
        const gint64 id = add("Page", {{"content", "the text"}, {"markdown", false}});
        const size_t numSteps = bridge().getUndoStackDescriptions().size();
        const auto f_table = [](const std::string& attributes, const std::string& rows) { return "<table " + attributes + ">" + rows + "</table>"; };
        const std::string row{"<row><cell><rich_text>cell</rich_text></cell></row>"};
        const std::string png{"iVBORw0KGgo="};
        // the XML, and what the error has to name
        const std::vector<std::pair<std::string, std::string>> cases{
            {"<node><rich_text>new</rich_text></node>", "node"},
            {"outside<rich_text>new</rich_text>", "outside"},
            {"<rich_text>new</rich_text> <rich_text>text</rich_text>", "rich_text"},
            {"<p>new</p>", "p"},
            {"<rich_text>one <b>two</b> three</rich_text>", "b"},
            {"<rich_text bold=\"true\">new</rich_text>", "bold"},
            {"<rich_text foreground=\"reddish\">new</rich_text>", "reddish"},
            {"<rich_text scale=\"h9\">new</rich_text>", "h9"},
            {"<rich_text weight=\"bold\">new</rich_text>", "weight"},
            {"<rich_text indent=\"much\">new</rich_text>", "much"},
            {"<rich_text link=\"https://example.com\">new</rich_text>", "link"},
            {"<rich_text link=\"node abc\">new</rich_text>", "link"},
            {"<rich_text link=\"webs\">new</rich_text>", "link"},
            {f_table("col_max=\"60\"", row), "is_rich"},
            {f_table("is_rich=\"1\" col_max=\"auto\"", row), "auto"},
            {f_table("is_rich=\"1\" col_max=\"\"", row), "col_max"},
            {f_table("is_rich=\"1\" col_max=\"99999999999\"", row), "99999999999"},
            {f_table("is_rich=\"1\" col_widths=\"60,wide\"", row), "wide"},
            {f_table("is_rich=\"1\" ts_lastsave=\"yesterday\"", row), "yesterday"},
            {f_table("is_rich=\"1\" cell_bg_colors=\"red\"", row), "cell_bg_colors"},
            {f_table("is_rich=\"1\" colour=\"red\"", row), "colour"},
            {f_table("is_rich=\"1\"", ""), "table"},
            {f_table("is_rich=\"1\"", "<row></row>"), "row"},
            {f_table("is_rich=\"1\"", "text" + row), "text"},
            {f_table("is_rich=\"1\"", "<tr><td>x</td></tr>"), "tr"},
            {f_table("is_rich=\"1\"", "<row><cell>x<rich_text>y</rich_text></cell></row>"), "cell"},
            {f_table("is_rich=\"1\"", "<row><cell><rich_text>a<i>b</i></rich_text></cell></row>"), "i"},
            {f_table("is_rich=\"1\"", "<row><cell>" + f_table("is_rich=\"1\"", row) + "</cell></row>"), "table"},
            {"<encoded_png link=\"\"/>", "encoded_png"},
            {"<encoded_png>not base64!</encoded_png>", "encoded_png"},
            {"<encoded_png>" + png + "<b/></encoded_png>", "b"},
            {"<encoded_png display_width=\"wide\">" + png + "</encoded_png>", "wide"},
            {"<encoded_png filename=\"a.txt\" time=\"now\">YQ==</encoded_png>", "now"},
            {"<encoded_png anchor=\"a\" justification=\"top\"/>", "top"},
            {"<encoded_png anchor=\"a\" keep=\"first\"/>", "first"}};
        for (const auto& item : cases) {
            const std::string error = call_err(pWin, "set_node_content", {{"id", id}, {"format", "xml"}, {"content", item.first}});
            EXPECT_NE(std::string::npos, error.find(item.second)) << item.first << "\n" << error;
            EXPECT_EQ("the text", node_text(pWin, id)) << item.first;
            ASSERT_EQ(numSteps, bridge().getUndoStackDescriptions().size()) << item.first;
        }
        EXPECT_TRUE(asked.empty());
    });
}

// What is accepted can be saved, and is the same when the document is opened again
TEST_F(AgentGui, AcceptedXmlCanBeSaved)
{
    run([this]() {
        const std::string row{"<row><cell><rich_text>cell</rich_text></cell><cell>plain</cell></row>"};
        std::vector<gint64> ids;
        for (const std::string& xml : std::vector<std::string>{
                "",
                "<rich_text/>",
                "\n  <rich_text weight=\"heavy\" foreground=\"#c00\" indent=\"2\">new</rich_text>\n  <rich_text link=\"webs https://a.b\">text</rich_text>\n",
                "<table is_rich=\"1\" cell_bg_colors=\"0,0:#ff0000;1,1:#00ff00\" col_widths=\"10,20\">" + row + row + "</table>",
                "<table is_rich=\"1\" col_min=\"60\" col_max=\"60\" col_widths=\"\"><row><cell><encoded_png anchor=\"in\"/></cell></row></table>",
                "<table><row><cell>an old</cell><cell>table</cell></row></table>",
                "<codebox frame_width=\"500\" frame_height=\"100\" width_in_pixels=\"1\" syntax_highlighting=\"sh\">ls</codebox>",
                "<encoded_png filename=\"a.txt\" time=\"5\">YQ==</encoded_png><encoded_png filename=\"__ct_special.tex\">x^2</encoded_png>"}) {
            ids.push_back(add("Page", {{"content", "old"}}));
            call_ok(pWin, "set_node_content", {{"id", ids.back()}, {"format", "xml"}, {"content", xml}});
        }
        const auto f_read = [&]() {
            std::vector<std::string> pages;
            for (const gint64 id : ids) pages.push_back(node_text(pWin, id));
            return pages;
        };
        const std::vector<std::string> before = f_read();
        EXPECT_EQ("newtext", before[2]);
        ASSERT_TRUE(pWin->file_save_as(path_of("saved.ctbx").string(), CtDocType::SQLite, ""));
        EXPECT_EQ(before, f_read());
    });
}

// The XML of each page of a document is right when it comes back
TEST_F(AgentGui, TheXmlOfAPageIsAccepted)
{
    run([this]() {
        const auto f_xml = [this](const gint64 id) {
            const CtTreeIter iter = node(id);
            return buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets()).toXml().raw();
        };
        // an agent cannot change a shared node
        CtSharedNodesMap sharedNodesMap;
        (void)pWin->get_tree_store().populate_shared_nodes_map(sharedNodesMap);
        std::set<gint64> sharedNodeIds;
        for (const auto& item : sharedNodesMap) {
            sharedNodeIds.insert(item.first);
            sharedNodeIds.insert(item.second.begin(), item.second.end());
        }
        int numPages{0};
        const json tree = call_ok(pWin, "list_tree", json::object());
        for (const json& item : tree["nodes"]) {
            const gint64 id = item["id"].get<gint64>();
            if (not node(id).get_node_is_rich_text() or sharedNodeIds.count(id)) continue;
            node(id).set_node_read_only(false);
            const std::string xml = unwrap_note(call_ok(pWin, "read_node", {{"id", id}, {"format", "xml"}})["xml"].get<std::string>());
            const std::string before = f_xml(id);
            call_ok(pWin, "set_node_content", {{"id", id}, {"format", "xml"}, {"content", xml}});
            EXPECT_EQ(before, f_xml(id)) << item["name"];
            ++numPages;
        }
        EXPECT_GE(numPages, 2);
        EXPECT_TRUE(asked.empty()) << asked.front();
    });
}

TEST_F(AgentGui, QuestionForWhatIsInTheTables)
{
    run([this]() {
        const gint64 id = add("Page");
        const auto f_png = [](const int width) {
            auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, width, 3);
            pixbuf->fill(0xff0000ff);
            gchar* pBuffer{nullptr};
            gsize size{0};
            pixbuf->save_to_buffer(pBuffer, size, "png");
            const std::string encoded = Glib::Base64::encode(std::string{pBuffer, size});
            g_free(pBuffer);
            return "<encoded_png link=\"\">" + encoded + "</encoded_png>";
        };
        const std::string file{"<encoded_png filename=\"plan.txt\" time=\"5\">YQ==</encoded_png>"};
        const auto f_cell = [](const std::string& in) { return "<cell>" + in + "</cell>"; };
        const auto f_text = [](const std::string& text) { return "<rich_text>" + text + "</rich_text>"; };
        const auto f_table = [](const std::vector<std::string>& rows) {
            std::string ret{"<table is_rich=\"1\" col_min=\"60\" col_max=\"60\" col_widths=\"\">"};
            for (const std::string& row : rows) ret += "<row>" + row + "</row>";
            return ret + "</table>";
        };
        // True when the user was asked. The answer is no, and then nothing may have changed
        const auto f_asks = [&](const std::string& from, const std::string& tool, json args) {
            pWin->get_ct_config()->agentConfirmDeletions = false;
            call_ok(pWin, "set_node_content", {{"id", id}, {"format", "xml"}, {"content", from}});
            pWin->get_ct_config()->agentConfirmDeletions = true;
            CtAgentServer::reset_session();
            asked.clear();
            answer = 0;
            args["id"] = id;
            const json before = call_ok(pWin, "read_node", {{"id", id}, {"format", "xml"}})["xml"];
            bool isError{false};
            (void)CtAgentServer::call_tool(pWin, tool, args.dump(), isError);
            answer = 1;
            EXPECT_EQ(isError, not asked.empty()) << tool;
            if (isError) { EXPECT_EQ(before, call_ok(pWin, "read_node", {{"id", id}, {"format", "xml"}})["xml"]); }
            return isError;
        };
        const auto f_xml = [](const std::string& to) { return json{{"format", "xml"}, {"content", to}}; };
        const std::string two = f_cell(f_text("a")) + f_cell(f_text("b"));
        const std::string table = f_table({two, two, two});
        const std::string set{"set_node_content"};

        // the table stays, or its text is another one
        EXPECT_FALSE(f_asks(table, set, f_xml(f_text("new") + table)));
        EXPECT_FALSE(f_asks(table, set, f_xml(f_table({two, f_cell(f_text("a")) + f_cell(f_text("c")), two}))));
        EXPECT_FALSE(f_asks(table, set, f_xml(f_table({two, two, two, two}))));
        // rows, columns and a whole table
        EXPECT_TRUE(f_asks(table, set, f_xml(f_table({two, two}))));
        EXPECT_TRUE(f_asks(table, set, f_xml(f_table({f_cell(f_text("a")), f_cell(f_text("a")), f_cell(f_text("a"))}))));
        EXPECT_TRUE(f_asks(table, set, {{"content", "| x |\n| --- |\n"}}));
        // a lot of text in the cells
        const std::string big = f_table({f_cell(f_text(std::string(1500, 'a'))) + f_cell(f_text(std::string(1500, 'b')))});
        EXPECT_TRUE(f_asks(big, set, f_xml(f_table({f_cell(f_text("a")) + f_cell(f_text("b"))}))));
        EXPECT_NE(std::string::npos, asked.front().find("2998 characters")) << asked.front();
        // pictures and files in the cells
        const auto f_with = [&](const std::string& object) { return f_table({f_cell(f_text("a") + object) + f_cell(f_text("b"))}); };
        for (const std::string& object : {f_png(4), file}) {
            EXPECT_FALSE(f_asks(f_with(object), set, f_xml(f_text("new") + f_with(object))));
            EXPECT_TRUE(f_asks(f_with(object), set, f_xml(f_table({two}))));
        }
        EXPECT_NE(std::string::npos, asked.front().find("plan.txt")) << asked.front();
        // another picture in the place of the old one
        EXPECT_TRUE(f_asks(f_png(4), set, f_xml(f_png(5))));
        EXPECT_TRUE(f_asks(f_with(f_png(4)), set, f_xml(f_with(f_png(5)))));
        EXPECT_FALSE(f_asks(f_png(4) + f_png(5), set, f_xml("<encoded_png keep=\"1\"/><encoded_png keep=\"0\"/>")));
        EXPECT_TRUE(f_asks(f_png(4) + f_png(5), set, f_xml("<encoded_png keep=\"1\"/>")));
        // the text of a formula counts as text
        const auto f_latex = [](const std::string& source) { return "<encoded_png filename=\"__ct_special.tex\">" + source + "</encoded_png>"; };
        EXPECT_FALSE(f_asks(f_latex("x^2"), set, f_xml(f_latex("x^3"))));
        EXPECT_TRUE(f_asks(f_latex(std::string(2500, 'x')), set, f_xml(f_latex("y"))));
        // the place of an object is a character of the text
        call_ok(pWin, "set_node_content", {{"id", id}, {"format", "xml"}, {"content", f_text("a") + f_png(4)}});
        EXPECT_NE("", call_err(pWin, "replace_text", {{"id", id}, {"old_text", "a\xEF\xBF\xBC"}, {"new_text", ""}}));
        EXPECT_EQ(1u, node(id).get_anchored_widgets().size());

        // the agent can only see an object in a cell when it is told
        call_ok(pWin, "set_node_content", {{"id", id}, {"format", "xml"}, {"content",
            f_table({f_cell(f_text("be") + file + f_text("fore")) + "<cell/>"})}});
        const json shown = call_ok(pWin, "read_node", {{"id", id}});
        EXPECT_NE(std::string::npos, shown["text"].get<std::string>().find("be\u27e6file plan.txt\u27e7fore | ")) << shown["text"];
        ASSERT_EQ(1u, shown["objects"][0]["objects_in_cells"].size()) << shown;
        EXPECT_EQ("file", shown["objects"][0]["objects_in_cells"][0]["kind"]);
    });
}

TEST_F(AgentGui, QuestionForADrawingThatIsReplaced)
{
    run([this]() {
        const gint64 id = add("Page");
        call_ok(pWin, "add_canvas", {{"id", id}, {"x", 10}, {"y", 10}, {"width", 300}, {"height", 150}});
        json points = json::array();
        for (int i = 0; i < 100; ++i) points.push_back(json::array({i, 50 + i % 7}));
        const auto f_edit = [&](const json& op) { return json{{"id", id}, {"canvas_index", 0}, {"operations", json::array({op})}}; };
        call_ok(pWin, "edit_canvas", f_edit({{"op", "add"}, {"type", "freehand"}, {"points", points}}));
        call_ok(pWin, "edit_canvas", f_edit({{"op", "add"}, {"type", "text"}, {"x", 1}, {"y", 1}, {"text", std::string(2500, 't')}}));
        asked.clear();
        call_ok(pWin, "edit_canvas", f_edit({{"op", "update"}, {"index", 0}, {"color", "#ff0000"}}));
        EXPECT_TRUE(asked.empty());
        answer = 0;
        (void)call_err(pWin, "edit_canvas", f_edit({{"op", "update"}, {"index", 0}, {"points", json::array({json::array({1, 1}), json::array({2, 2})})}}));
        (void)call_err(pWin, "edit_canvas", f_edit({{"op", "update"}, {"index", 1}, {"text", "t"}}));
        EXPECT_EQ(2u, asked.size());
        const auto strokes = bridge().getDocumentModel()->getNodeById(id)->getDrawingCanvases().at(0).strokes;
        EXPECT_EQ(100u, strokes.at(0).points.size());
        EXPECT_EQ(2500u, strokes.at(1).textContent.size());
    });
}

// A window or a menu is open: the page has to stay as it is until the end
TEST_F(AgentGui, NoChangeWhileTheUserIsInTheMiddleOfSomething)
{
    run([this]() {
        const gint64 id = add("Page", {{"content", "the text"}, {"markdown", false}}), otherId = add("Other");
        call_ok(pWin, "insert_object", {{"id", id}, {"kind", "table"}, {"properties", {{"rows", json::array({json::array({"A"})})}}}});
        call_ok(pWin, "add_canvas", {{"id", id}, {"x", 50}, {"y", 50}, {"width", 300}, {"height", 200}});
        show(id);
        const json stroke{{"op", "add"}, {"type", "rectangle"}, {"x", 1}, {"y", 1}, {"width", 9}, {"height", 9}};
        const json setCell{{"op", "set_cell"}, {"row", 0}, {"col", 0}, {"text", "x"}};
        const std::vector<std::pair<std::string, json>> changes{
            {"select_node", {{"id", otherId}}},
            {"add_node", {{"name", "New"}}},
            {"move_node", {{"id", otherId}, {"new_parent_id", id}}},
            {"delete_node", {{"id", otherId}}},
            {"update_node", {{"id", id}, {"name", "x"}}},
            {"replace_text", {{"id", id}, {"old_text", "text"}, {"new_text", "x"}}},
            {"insert_text", {{"id", id}, {"text", "x"}}},
            {"set_node_content", {{"id", id}, {"content", "x"}}},
            {"format_text", {{"id", id}, {"text", "text"}, {"set", {{"bold", true}}}}},
            {"insert_object", {{"id", id}, {"kind", "anchor"}, {"properties", {{"name", "x"}}}}},
            {"edit_table", {{"id", id}, {"object_index", 0}, {"expect_kind", "table"}, {"operations", json::array({setCell})}}},
            {"delete_object", {{"id", id}, {"object_index", 0}, {"expect_kind", "table"}}},
            {"add_canvas", {{"id", id}, {"x", 1}, {"y", 1}, {"width", 50}, {"height", 50}}},
            {"update_canvas", {{"id", id}, {"canvas_index", 0}, {"name", "x"}}},
            {"edit_canvas", {{"id", id}, {"canvas_index", 0}, {"operations", json::array({stroke})}}},
            {"delete_canvas", {{"id", id}, {"canvas_index", 0}}}};
        asked.clear();
        const auto f_all_wait = [&](const char* what) {
            const size_t numSteps = bridge().getUndoStackDescriptions().size();
            for (const auto& item : changes) EXPECT_NE(std::string::npos, call_err(pWin, item.first, item.second).find("try again")) << what << ": " << item.first;
            EXPECT_EQ(numSteps, bridge().getUndoStackDescriptions().size()) << what;
            EXPECT_EQ(id, pWin->curr_tree_iter().get_node_id()) << what;
            EXPECT_TRUE(asked.empty()) << what;
            // reading does not wait
            EXPECT_NE(std::string::npos, node_text(pWin, id).find("the text")) << what;
            call_ok(pWin, "search", {{"query", "text"}});
        };
        const auto f_in_window = [this](const char* name, const std::function<void()>& steps) {
            Gtk::Dialog dialog{"test", *pWin, true/*modal*/};
            dialog.set_name(name);
            bool isDone{false};
            Glib::signal_timeout().connect_once([&]() {
                steps();
                isDone = true;
                dialog.response(Gtk::RESPONSE_OK);
            }, 50);
            dialog.run();
            EXPECT_TRUE(isDone);
        };
        f_in_window("other", [&]() { f_all_wait("window"); });
        // while the window with the commands to connect an agent is open, the agent can work
        f_in_window(CtDialogs::INFO_WITH_COPY, [&]() { call_ok(pWin, "insert_text", {{"id", id}, {"text", " and more"}, {"markdown", false}}); });
        EXPECT_NE(std::string::npos, node_text(pWin, id).find(" and more"));
        call_ok(pWin, "edit_canvas", {{"id", id}, {"canvas_index", 0}, {"operations", json::array({stroke})}});
    });
}

// A node that an agent moves is not shown, and the cursor stays
TEST_F(AgentGui, AMoveLeavesThePageOfTheUser)
{
    run([this]() {
        const auto f_add = [this](const char* name, const gint64 parentId) {
            return add(name, {{"content", "some words here"}, {"markdown", false}, {"parent_id", parentId}});
        };
        const gint64 topId = f_add("Page", 0), groupId = f_add("Group", 0), noteId = f_add("Note", 0), belowId = f_add("Below", topId);
        const auto f_try = [&](const gint64 shownId, const gint64 movedId, const gint64 newParentId) {
            show(shownId);
            const Glib::RefPtr<Gtk::TextBuffer> pBuffer = pWin->curr_buffer();
            pBuffer->select_range(pBuffer->get_iter_at_offset(10), pBuffer->get_iter_at_offset(5));
            call_ok(pWin, "move_node", {{"id", movedId}, {"new_parent_id", newParentId}});
            EXPECT_EQ(shownId, pWin->curr_tree_iter().get_node_id());
            EXPECT_EQ(pBuffer, pWin->curr_buffer());
            EXPECT_EQ(10, pBuffer->get_insert()->get_iter().get_offset());
            EXPECT_EQ(5, pBuffer->get_selection_bound()->get_iter().get_offset());
            EXPECT_EQ(newParentId, node(movedId).parent().get_node_id());
            // what the user types goes on in the page, and is a step of its own
            bridge().recordPage();
            pBuffer->insert(pBuffer->end(), "X");
            EXPECT_EQ("some words hereX", text_of(pWin, shownId));
            bridge().undo();
            drain_events();
            EXPECT_EQ("some words here", text_of(pWin, shownId));
            EXPECT_EQ(newParentId, node(movedId).parent().get_node_id());
            bridge().undo();
            drain_events();
            EXPECT_FALSE(node(movedId).parent());
        };
        f_try(topId, noteId, groupId);
        f_try(topId, noteId, topId);
        f_try(topId, topId, groupId);   // the page itself
        f_try(belowId, topId, groupId); // the one above it
    });
}

// What an agent changes in the page of the user leaves the cursor and the selection at their text
TEST_F(AgentGui, AnEditLeavesTheCursorAtItsText)
{
    run([this]() {
        const gint64 id = add("Page");
        show(id);
        // [ and | are the two ends of the selection, | the cursor
        const auto f_try = [&](const std::string& from, const std::string& tool, json args, const std::string& to) {
            const auto f_take = [](std::string& text, const char mark) {
                const size_t place = text.find(mark);
                if (std::string::npos != place) text.erase(place, 1);
                return place;
            };
            std::string plain = from;
            size_t cursor = f_take(plain, '|'), bound = f_take(plain, '[');
            if (std::string::npos == bound) bound = cursor;
            else if (bound < cursor) --cursor;
            call_ok(pWin, "set_node_content", {{"id", id}, {"content", plain}, {"markdown", false}});
            const Glib::RefPtr<Gtk::TextBuffer> pBuffer = pWin->curr_buffer();
            pBuffer->select_range(pBuffer->get_iter_at_offset(static_cast<int>(cursor)), pBuffer->get_iter_at_offset(static_cast<int>(bound)));
            args["id"] = id;
            call_ok(pWin, tool, args);
            std::string text = str::replace(pBuffer->get_slice(pBuffer->begin(), pBuffer->end()).raw(), "\xEF\xBF\xBC", "@");
            const int nowCursor = pBuffer->get_insert()->get_iter().get_offset(), nowBound = pBuffer->get_selection_bound()->get_iter().get_offset();
            text.insert(static_cast<size_t>(nowCursor), "|");
            if (nowBound != nowCursor) text.insert(static_cast<size_t>(nowBound + (nowBound > nowCursor ? 1 : 0)), "[");
            EXPECT_EQ(to, text) << tool << " in " << from;
            bridge().undo();
            drain_events();
            EXPECT_EQ(plain, pBuffer->get_text().raw()) << tool;
        };
        const auto f_replace = [](const char* from, const char* to) { return json{{"old_text", from}, {"new_text", to}, {"replace_all", true}}; };
        f_try("one two\nthree four|", "replace_text", f_replace("one", "a longer one"), "a longer one two\nthree four|");
        f_try("one two\nthr|ee four", "replace_text", f_replace("four", "4"), "one two\nthr|ee 4");
        f_try("ab [ab ab| ab", "replace_text", f_replace("ab", "x"), "x [x x| x");
        f_try("ab |ab ab[ ab", "replace_text", f_replace("ab", "x"), "x |x x[ x");
        f_try("one wo|rd", "replace_text", f_replace("word", "w"), "one w|");
        f_try("Dear Ann|", "insert_text", {{"text", "\nPS"}, {"markdown", false}}, "Dear Ann|\nPS");
        f_try("Dear Ann|", "insert_text", {{"text", "Title\n"}, {"markdown", false}, {"position", "start"}}, "Title\nDear Ann|");
        f_try("one [two| three", "format_text", {{"text", "three"}, {"set", {{"heading", 1}}}}, "one [two| three");
        f_try("one two|", "insert_object", {{"kind", "anchor"}, {"properties", {{"name", "a"}}}, {"position", "start"}}, "@one two|");
        const auto f_content = [](const char* text) { return json{{"content", text}, {"markdown", false}}; };
        f_try("first\nsecond line|\nthird", "set_node_content", f_content("FIRST\nnew\nsecond line\nTHIRD"), "FIRST\nnew\nsecond line|\nTHIRD");
        f_try("same\na\nsame|\nb", "set_node_content", f_content("x\nsame\nA\nsame\nB"), "x\nsame\nA\nsame|\nB");
        f_try("one\ngone|\nend", "set_node_content", f_content("ONE\nEND"), "ONE\nEND|");
        f_try("text|", "set_node_content", f_content(""), "|");
        f_try("|", "set_node_content", f_content("text"), "|text");
    });
}

// The cursor can also be in a cell. What is typed in the cell stays, and the change of the agent is a step of its own
TEST_F(AgentGui, AnEditLeavesTheCursorInItsCell)
{
    run([this]() {
        const gint64 id = add("Page");
        show(id);
        const auto f_cell_in_focus = [this]() -> Glib::RefPtr<Gtk::TextBuffer> {
            auto pTextView = dynamic_cast<Gtk::TextView*>(pWin->get_focus());
            return pTextView and pTextView != &pWin->get_text_view().mm() ? pTextView->get_buffer() : Glib::RefPtr<Gtk::TextBuffer>{};
        };
        const auto f_table = [](const json& op) { return json{{"object_index", 0}, {"expect_kind", "table"}, {"operations", json::array({op})}}; };
        const std::vector<std::pair<std::string, json>> changes{
            {"insert_text", {{"text", "new\n"}, {"position", "start"}, {"markdown", false}}},
            {"insert_text", {{"text", "\nnew"}, {"markdown", false}}},
            {"replace_text", {{"old_text", "fore"}, {"new_text", "x"}}},
            {"edit_table", f_table({{"op", "insert_row"}, {"row", 0}, {"cells", json::array({"n1", "n2"})}})},
            {"edit_table", f_table({{"op", "move_row"}, {"row", 1}, {"to", 0}})}};
        for (const auto& item : changes) {
            call_ok(pWin, "set_node_content", {{"id", id}, {"content", "before\n\nafter"}, {"markdown", false}});
            call_ok(pWin, "insert_object", {{"id", id}, {"kind", "table"}, {"position", "before"}, {"anchor_text", "\nafter"},
                                            {"properties", {{"rows", json::array({json::array({"one", "two"}), json::array({"three", "fur"})})}}}});
            CtTableCommon* pTable{nullptr};
            for (CtAnchoredWidget* const pWidget : node(id).get_anchored_widgets()) pTable = dynamic_cast<CtTableCommon*>(pWidget);
            ASSERT_TRUE(pTable);
            pTable->set_current_row_column(1, 1);
            pTable->getCellAt(1, 1)->get_text_view().mm().grab_focus();
            drain_events();
            Glib::RefPtr<Gtk::TextBuffer> pCell = f_cell_in_focus();
            ASSERT_TRUE(pCell);
            pCell->place_cursor(pCell->get_iter_at_offset(1));
            pCell->insert_at_cursor("o"); // not a step yet
            json args = item.second;
            args["id"] = id;
            call_ok(pWin, item.first, args);
            EXPECT_NE(std::string::npos, node_text(pWin, id).find("three | four")) << item.first << item.second << node_text(pWin, id);
            EXPECT_NE(std::string::npos, node_text(pWin, id).find("after")) << item.first << item.second;
            pCell = f_cell_in_focus();
            ASSERT_TRUE(pCell) << item.first << item.second;
            EXPECT_EQ("four", pCell->get_text().raw()) << item.first << item.second;
            EXPECT_EQ(2, pCell->get_insert()->get_iter().get_offset()) << item.first << item.second;
            bridge().undo();
            drain_events();
            EXPECT_NE(std::string::npos, node_text(pWin, id).find("before\n")) << item.first << item.second;
            EXPECT_NE(std::string::npos, node_text(pWin, id).find("three | four")) << item.first << item.second;
        }
    });
}

// A link that no function can follow does not end the program
TEST(AgentLinks, WrongLinks)
{
    for (const char* link : {"", "node", "node abc", "node 99999999999999999999", "webs", "file", "fold"}) {
        EXPECT_NO_THROW((void)CtMiscUtil::get_link_entry_from_property(link)) << link;
    }
    EXPECT_EQ(12, CtMiscUtil::get_link_entry_from_property("node 12 a b").node_id);
    EXPECT_EQ("a b", CtMiscUtil::get_link_entry_from_property("node 12 a b").anch);
}

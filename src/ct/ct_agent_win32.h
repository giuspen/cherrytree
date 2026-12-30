/*
 * ct_agent_win32.h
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

#ifdef _WIN32

#include <glib.h>
#include <string>

// The parts of the AI agent server that Windows does in its own way: the private
// socket (Windows has Unix sockets since version 1803 of Windows 10) and file paths.
// Sockets are kept in an int, with -1 for none, as on the other systems.
namespace CtAgentWin32 {

// Listens on the socket file, replacing one left behind by a crash; returns -1 and sets rError on failure
int listen_socket(const std::string& path, std::string& rError);
int connect_socket(const std::string& path);
int accept_socket(int listenFd);
void close_socket(int fd);
bool peer_is_same_user(int fd);

// Calls the callback from the main loop when something arrives. Windows says so once for all
// that has arrived, so the callback must read until there is nothing left.
guint watch_socket(int fd, gboolean (*callback)(gint fd, GIOCondition condition, gpointer user_data), gpointer user_data);

enum class ReadResult { Data, NothingNow, Closed };
ReadResult read_socket(int fd, char* pBuf, int bufSize, int& rNumRead);
bool write_socket(int fd, const char* pData, size_t size);

// Pipes stdin/stdout to the socket until the app closes it, returns the exit code
int relay_stdio(int fd);

std::string exe_path();
// The path with links, "..", short names and letter case resolved; empty when there is no such file
std::string real_path(const std::string& path);

} // namespace CtAgentWin32

#endif // _WIN32

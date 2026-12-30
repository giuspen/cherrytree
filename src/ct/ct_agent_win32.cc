/*
 * ct_agent_win32.cc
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

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
// before windows.h, which would bring the old version of the sockets
#include <winsock2.h>
#include <afunix.h>
#include <windows.h>

#include "ct_agent_win32.h"
#include <glib/gstdio.h>
#include <algorithm>
#include <climits>
#include <cstring>
#include <thread>
#include <vector>

namespace {

struct HandleCloser {
    HANDLE handle{nullptr};
    ~HandleCloser() { if (handle and INVALID_HANDLE_VALUE != handle) CloseHandle(handle); }
};

std::string error_text(const int errorCode)
{
    gchar* pText = g_win32_error_message(errorCode);
    std::string text{pText ? pText : ""};
    g_free(pText);
    return text;
}

std::string to_utf8(const std::wstring& wide)
{
    gchar* pText = g_utf16_to_utf8(reinterpret_cast<const gunichar2*>(wide.data()), static_cast<glong>(wide.size()), nullptr, nullptr, nullptr);
    std::string text{pText ? pText : ""};
    g_free(pText);
    return text;
}

SOCKET to_socket(const int fd) { return static_cast<SOCKET>(fd); }

// a socket that is not inherited by the processes CherryTree starts
SOCKET new_socket()
{
    static const bool ready = []() {
        WSADATA data;
        return 0 == WSAStartup(MAKEWORD(2, 2), &data);
    }();
    if (not ready) return INVALID_SOCKET;
    return WSASocketW(AF_UNIX, SOCK_STREAM, 0, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
}

bool socket_address(const std::string& path, sockaddr_un& rAddr)
{
    rAddr = sockaddr_un{};
    if (path.size() >= sizeof(rAddr.sun_path)) return false;
    rAddr.sun_family = AF_UNIX;
    std::copy(path.begin(), path.end(), rAddr.sun_path);
    return true;
}

// the TOKEN_USER of a process, empty when it cannot be read
std::vector<char> process_user(HANDLE process)
{
    HandleCloser token;
    if (not OpenProcessToken(process, TOKEN_QUERY, &token.handle)) return {};
    DWORD size{0};
    (void)GetTokenInformation(token.handle, TokenUser, nullptr, 0, &size);
    std::vector<char> user(size);
    if (user.empty() or not GetTokenInformation(token.handle, TokenUser, user.data(), size, &size)) return {};
    return user;
}

// ─── Main loop source of a socket ─────────────────────────────────────────────

struct SocketSource {
    GSource  source;
    GPollFD  pollFd;
    SOCKET   socket;
    WSAEVENT event;
};

gboolean socket_source_prepare(GSource*, gint* pTimeout)
{
    *pTimeout = -1;
    return FALSE;
}

gboolean socket_source_check(GSource* pSource)
{
    return 0 != (reinterpret_cast<SocketSource*>(pSource)->pollFd.revents & G_IO_IN);
}

gboolean socket_source_dispatch(GSource* pSource, GSourceFunc callback, gpointer user_data)
{
    auto pSelf = reinterpret_cast<SocketSource*>(pSource);
    // resets the event; what arrives from now on sets it again
    WSANETWORKEVENTS events;
    (void)WSAEnumNetworkEvents(pSelf->socket, pSelf->event, &events);
    using SocketCallback = gboolean (*)(gint, GIOCondition, gpointer);
    auto socketCallback = reinterpret_cast<SocketCallback>(reinterpret_cast<void (*)()>(callback));
    return socketCallback ? socketCallback(static_cast<gint>(pSelf->socket), G_IO_IN, user_data) : G_SOURCE_REMOVE;
}

void socket_source_finalize(GSource* pSource)
{
    (void)WSACloseEvent(reinterpret_cast<SocketSource*>(pSource)->event);
}

GSourceFuncs g_socketSourceFuncs{socket_source_prepare, socket_source_check, socket_source_dispatch,
                                 socket_source_finalize, nullptr, nullptr};

} // namespace

int CtAgentWin32::listen_socket(const std::string& path, std::string& rError)
{
    sockaddr_un addr;
    if (not socket_address(path, addr)) {
        rError = "The socket path is too long: " + path;
        return -1;
    }
    (void)g_unlink(path.c_str());
    const SOCKET sock = new_socket();
    if (INVALID_SOCKET == sock) {
        rError = "Cannot create the socket: " + error_text(WSAGetLastError());
        return -1;
    }
    // the file gets the access rights of its folder, which is private to the user
    if (0 != bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) or 0 != listen(sock, 4)) {
        rError = "Cannot listen on " + path + ": " + error_text(WSAGetLastError());
        closesocket(sock);
        (void)g_unlink(path.c_str());
        return -1;
    }
    return static_cast<int>(sock);
}

int CtAgentWin32::connect_socket(const std::string& path)
{
    sockaddr_un addr;
    if (not socket_address(path, addr)) return -1;
    const SOCKET sock = new_socket();
    if (INVALID_SOCKET == sock) return -1;
    if (0 != connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr))) {
        closesocket(sock);
        return -1;
    }
    return static_cast<int>(sock);
}

int CtAgentWin32::accept_socket(const int listenFd)
{
    const SOCKET sock = accept(to_socket(listenFd), nullptr, nullptr);
    if (INVALID_SOCKET == sock) return -1;
    (void)SetHandleInformation(reinterpret_cast<HANDLE>(sock), HANDLE_FLAG_INHERIT, 0);
    return static_cast<int>(sock);
}

void CtAgentWin32::close_socket(const int fd)
{
    (void)closesocket(to_socket(fd));
}

bool CtAgentWin32::peer_is_same_user(const int fd)
{
    ULONG peerPid{0};
    DWORD size{0};
    if (0 != WSAIoctl(to_socket(fd), SIO_AF_UNIX_GETPEERPID, nullptr, 0, &peerPid, sizeof(peerPid), &size, nullptr, nullptr)) {
        return false;
    }
    HandleCloser peer;
    peer.handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, peerPid);
    if (not peer.handle) return false;
    const std::vector<char> peerUser = process_user(peer.handle);
    const std::vector<char> ownUser = process_user(GetCurrentProcess());
    if (peerUser.empty() or ownUser.empty()) return false;
    return EqualSid(reinterpret_cast<const TOKEN_USER*>(peerUser.data())->User.Sid,
                    reinterpret_cast<const TOKEN_USER*>(ownUser.data())->User.Sid);
}

guint CtAgentWin32::watch_socket(const int fd, gboolean (*callback)(gint, GIOCondition, gpointer), gpointer user_data)
{
    WSAEVENT event = WSACreateEvent();
    if (WSA_INVALID_EVENT == event) return 0;
    // this also makes the socket return at once when there is nothing to read
    if (0 != WSAEventSelect(to_socket(fd), event, FD_ACCEPT | FD_READ | FD_CLOSE)) {
        (void)WSACloseEvent(event);
        return 0;
    }
    GSource* pSource = g_source_new(&g_socketSourceFuncs, sizeof(SocketSource));
    auto pSelf = reinterpret_cast<SocketSource*>(pSource);
    pSelf->socket = to_socket(fd);
    pSelf->event = event;
    pSelf->pollFd.fd = reinterpret_cast<gintptr>(event);
    pSelf->pollFd.events = G_IO_IN;
    g_source_add_poll(pSource, &pSelf->pollFd);
    g_source_set_callback(pSource, reinterpret_cast<GSourceFunc>(reinterpret_cast<void (*)()>(callback)), user_data, nullptr);
    const guint sourceId = g_source_attach(pSource, nullptr);
    g_source_unref(pSource);
    return sourceId;
}

CtAgentWin32::ReadResult CtAgentWin32::read_socket(const int fd, char* pBuf, const int bufSize, int& rNumRead)
{
    rNumRead = recv(to_socket(fd), pBuf, bufSize, 0);
    if (rNumRead > 0) return ReadResult::Data;
    return rNumRead < 0 and WSAEWOULDBLOCK == WSAGetLastError() ? ReadResult::NothingNow : ReadResult::Closed;
}

bool CtAgentWin32::write_socket(const int fd, const char* pData, size_t size)
{
    while (size > 0) {
        const int n = send(to_socket(fd), pData, static_cast<int>(std::min<size_t>(size, INT_MAX)), 0);
        if (n < 0) {
            if (WSAEWOULDBLOCK != WSAGetLastError()) return false;
            // wait until the other side has read some
            fd_set writable;
            FD_ZERO(&writable);
            writable.fd_array[writable.fd_count++] = to_socket(fd);
            if (select(0, nullptr, &writable, nullptr, nullptr) < 0) return false;
            continue;
        }
        pData += n;
        size -= static_cast<size_t>(n);
    }
    return true;
}

int CtAgentWin32::relay_stdio(const int fd)
{
    const HANDLE hStdin = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE hStdout = GetStdHandle(STD_OUTPUT_HANDLE);
    // Windows cannot wait for a pipe and a socket together, so a thread reads stdin
    std::thread{[fd, hStdin]() {
        std::vector<char> buf(65536);
        DWORD n{0};
        const bool isPipe = FILE_TYPE_PIPE == GetFileType(hStdin);
        while (ReadFile(hStdin, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) {
            if (0 == n and not isPipe) break; // the end of a file; in a pipe it is an empty write
            if (not write_socket(fd, buf.data(), n)) break;
        }
        // the client is done: let the app finish replying, then it closes the socket
        (void)shutdown(to_socket(fd), SD_SEND);
    }}.detach();

    std::vector<char> buf(65536);
    int numRead{0};
    bool isOpen{true};
    while (isOpen and ReadResult::Data == read_socket(fd, buf.data(), static_cast<int>(buf.size()), numRead)) {
        for (int written = 0; isOpen and written < numRead; ) {
            DWORD n{0};
            isOpen = WriteFile(hStdout, buf.data() + written, static_cast<DWORD>(numRead - written), &n, nullptr);
            written += static_cast<int>(n);
        }
    }
    // the socket stays open for the thread, which may still wait for stdin: the exit ends both
    return 0;
}

std::string CtAgentWin32::exe_path()
{
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return to_utf8(path);
}

std::string CtAgentWin32::real_path(const std::string& path)
{
    gunichar2* pWide = g_utf8_to_utf16(path.c_str(), -1, nullptr, nullptr, nullptr);
    if (not pWide) return "";
    HandleCloser file;
    file.handle = CreateFileW(reinterpret_cast<const wchar_t*>(pWide), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS/*a folder too*/, nullptr);
    g_free(pWide);
    if (INVALID_HANDLE_VALUE == file.handle) return "";
    std::wstring real(32768, L'\0');
    const DWORD size = GetFinalPathNameByHandleW(file.handle, real.data(), static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (0 == size or size >= real.size()) return "";
    real.resize(size);
    const std::wstring uncPrefix{L"\\\\?\\UNC\\"}, prefix{L"\\\\?\\"};
    if (0 == real.compare(0, uncPrefix.size(), uncPrefix)) real = L"\\\\" + real.substr(uncPrefix.size());
    else if (0 == real.compare(0, prefix.size(), prefix)) real = real.substr(prefix.size());
    return to_utf8(real);
}

#endif // _WIN32

/**
 * @file webdav.cc
 * @brief Authenticated single-directory HTTP and WebDAV service for trusted tunnels.
 */

#include "kernel/text.h"
#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/signal.h"
#include "user/include/stdio.h"
#include "user/include/sys/socket.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/time.h"
#include "user/program-io.h"

namespace {

using XOS::MiniOS::Detail::MatchesText;
using namespace XOS::MiniOS::User;

constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr char kAllow[] =
    "Allow: OPTIONS, PROPFIND, GET, HEAD"
#if MINIOS_MODULE_webdav_write
    ", PUT, DELETE"
#if MINIOS_MODULE_webdav_locks
    ", LOCK, UNLOCK"
#endif
#endif
    "\r\n";
constexpr unsigned kLimit = 65536;
char               g_header[4097]{};
char               g_expected[41]{};

/**
 * @brief Creates one random session password and the corresponding Basic credential.
 * @return True when the operator received the login details on the local console.
 */
bool Credentials() noexcept {
    char          plain[31] = "mini:";
    unsigned char bytes[25];
    if (getentropy(bytes, sizeof(bytes))) {
        return false;
    }
    for (unsigned i = 0; i < sizeof(bytes); ++i) {
        plain[5 + i] = kAlphabet[bytes[i] & 63];
    }
    for (unsigned i = 0; i < 10; ++i) {
        unsigned value = (plain[3 * i] << 16) | (plain[3 * i + 1] << 8) | plain[3 * i + 2];
        for (unsigned j = 0; j < 4; ++j) {
            g_expected[4 * i + j] = kAlphabet[(value >> (18 - 6 * j)) & 63];
        }
    }
    return Print(1, "WebDAV mini ") && Print(1, plain + 5) && Print(1, "\n");
}

/**
 * @brief Checks a fixed-length credential without disclosing the first differing byte.
 * @param text Authorization value without leading whitespace.
 * @return True for this process's password.
 */
bool Authorized(const char* text) noexcept {
    for (char c : "Basic ") {
        if (c && *text++ != c) {
            return false;
        }
    }
    unsigned diff = 0;
    for (unsigned i = 0; i < 40; ++i) {
        if (!text[i]) {
            return false;
        }
        diff |= text[i] ^ g_expected[i];
    }
    return !diff && !text[40];
}

/**
 * @brief Restricts path components to a single unescaped, non-hidden basename.
 * @param name Terminated name relative to the pinned working directory.
 * @return True for safe URL, HTML and XML characters within the native name limit.
 */
bool Safe(const char* name) noexcept {
    if (!*name || *name == '.') {
        return false;
    }
    for (unsigned i = 0; name[i]; ++i) {
        const char c = name[i];
        if (i >= 31 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                         (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Begins a response, always closing after one request.
 * @param fd Connected socket.
 * @param status HTTP status code and reason.
 * @return True if the prefix was written.
 */
bool Begin(int fd, const char* status) noexcept {
    return Print(fd, "HTTP/1.1 ") && Print(fd, status) &&
           Print(
               fd,
               "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: "
               "nosniff\r\n");
}

/**
 * @brief Emits an empty response with optional extra headers.
 * @param fd Connected socket.
 * @param status Status and reason.
 * @param headers Complete header lines with trailing CRLF.
 */
void Reply(int fd, const char* status, const char* headers = "") noexcept {
    if (Begin(fd, status) && Print(fd, headers)) {
        static_cast<void>(Print(fd, "Content-Length: 0\r\n\r\n"));
    }
}

/**
 * @brief Reports one resource in a multistatus document.
 * @param fd Connected socket.
 * @param name Validated basename, empty for the collection.
 * @param size File length in bytes.
 * @return True on successful transfer.
 */
bool Properties(int fd, const char* name, off_t size) noexcept {
    return Print(fd, "<D:response><D:href>/") && Print(fd, name) &&
           Print(fd, "</D:href><D:propstat><D:prop><D:resourcetype>") &&
           Print(fd, *name ? "" : "<D:collection/>") &&
           Print(fd, "</D:resourcetype><D:getcontentlength>") && PrintCount(fd, size) &&
           Print(
               fd,
               "</D:getcontentlength></D:prop><D:status>HTTP/1.1 200 OK</D:status>"
               "</D:propstat></D:response>");
}

/**
 * @brief Lists regular files as browser links or WebDAV properties.
 * @param fd Connected socket.
 * @param name Empty for the root, otherwise a verified regular file.
 * @param size File length or zero.
 * @param dav Selects XML output.
 * @param children Includes children of the collection.
 */
void List(int fd, const char* name, off_t size, bool dav, bool children) noexcept {
    DIR* dir = children && !*name ? opendir(".") : nullptr;
    if (children && !*name && !dir) {
        return Reply(fd, "500 Directory unavailable");
    }
    bool ok =
        dav ? Begin(fd, "207 Multi-Status") &&
                  Print(
                      fd,
                      "Content-Type: application/xml; charset=utf-8\r\n\r\n<D:multistatus "
                      "xmlns:D=\"DAV:\">") &&
                  Properties(fd, name, size)
            : Begin(fd, "200 OK") && Print(
                                         fd,
                                         "Content-Type: text/html; charset=utf-8\r\n\r\n"
                                         "<!doctype html><title>MiniOS</title><h1>/share</h1><ul>");
    while (ok && dir) {
        const auto* item = readdir(dir);
        if (!item) {
            break;
        }
        const auto* leaf = item->d_name;
        struct stat info{};
        if (!Safe(leaf) || lstat(leaf, &info) || !S_ISREG(info.st_mode) || info.st_nlink != 1) {
            continue;
        }
        ok = dav ? Properties(fd, leaf, info.st_size)
                 : Print(fd, "<li><a href=\"/") && Print(fd, leaf) && Print(fd, "\">") &&
                       Print(fd, leaf) && Print(fd, "</a></li>");
    }
    if (dir) {
        closedir(dir);
    }
    if (ok) {
        static_cast<void>(Print(fd, dav ? "</D:multistatus>" : "</ul>"));
    }
}

#if MINIOS_MODULE_webdav_locks
char   g_locked[32]{};
char   g_token[49] = "opaquelocktoken:";
time_t g_expires   = 0;

/**
 * @brief Checks a positive state token in a single DAV condition or Lock-Token field.
 * @param value Value of the request header.
 * @return True if the active token is presented in angle brackets.
 */
bool HasToken(const char* value) noexcept {
    if (!value || !*g_locked) {
        return false;
    }
    if (*value == '(') {
        ++value;
    }
    if (*value++ != '<') {
        return false;
    }
    for (unsigned i = 0; g_token[i]; ++i) {
        if (*value++ != g_token[i]) {
            return false;
        }
    }
    return MatchesText(value, ">") || MatchesText(value, ">)");
}

/**
 * @brief Grants or refreshes a single exclusive write lease for a regular file.
 * @param fd Connected socket.
 * @param path Validated basename.
 * @param exists True for a previously existing resource.
 * @param refresh True when the client presented the current token.
 * @param now Current monotonic time in seconds.
 */
void Lock(int fd, const char* path, bool exists, bool refresh, time_t now) noexcept {
    if (*g_locked && !refresh) {
        return Reply(fd, "423 Locked");
    }
    if (!refresh) {
        unsigned char bytes[16];
        if (getentropy(bytes, sizeof(bytes))) {
            return Reply(fd, "503 Service Unavailable");
        }
        constexpr char kHex[] = "0123456789abcdef";
        for (unsigned i = 0; i < 16; ++i) {
            g_token[16 + 2 * i] = kHex[bytes[i] >> 4];
            g_token[17 + 2 * i] = kHex[bytes[i] & 15];
        }
        if (!exists) {
            const int file = open(path, O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW, 0600);
            if (file < 0 || close(file)) {
                return Reply(fd, "507 Insufficient Storage");
            }
        }
        for (unsigned i = 0; (g_locked[i] = path[i]); ++i) {
        }
    }
    g_expires = now + 300;
    if (Begin(fd, exists ? "200 OK" : "201 Created") && Print(fd, "Lock-Token: <") &&
        Print(fd, g_token) &&
        Print(
            fd,
            ">\r\nContent-Type: application/xml; charset=utf-8\r\n\r\n"
            "<D:prop xmlns:D=\"DAV:\"><D:lockdiscovery><D:activelock>"
            "<D:locktype><D:write/></D:locktype><D:lockscope><D:exclusive/></D:lockscope>"
            "<D:depth>0</D:depth><D:timeout>Second-300</D:timeout><D:locktoken><D:href>") &&
        Print(fd, g_token)) {
        static_cast<void>(
            Print(fd, "</D:href></D:locktoken></D:activelock></D:lockdiscovery></D:prop>"));
    }
}
#endif

#if MINIOS_MODULE_webdav_write
/**
 * @brief Flushes directory changes before acknowledging an upload or deletion.
 * @return True when the volume accepted the changes.
 */
bool SaveDirectory() noexcept {
    const int dir = open(".", O_RDONLY | O_DIRECTORY);
    if (dir < 0) {
        return false;
    }
    const bool saved = fsync(dir) == 0;
    return close(dir) == 0 && saved;
}

/**
 * @brief Publishes a complete upload only after the staging file was synchronized.
 * @param fd Connected socket.
 * @param name Validated destination.
 * @param body Prefix already buffered with the request header.
 * @param have Length of the buffered prefix.
 * @param length Declared upload size.
 * @param exists Whether a regular file was found at the destination.
 */
void Upload(
    int         fd,
    const char* name,
    const char* body,
    unsigned    have,
    unsigned    length,
    bool        exists) noexcept {
    constexpr char kStage[] = ".webdav-part";
    const int      file     = open(kStage, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (file < 0) {
        return Reply(fd, "507 Insufficient Storage");
    }
    bool ok = WriteAll(file, body, have);
    char chunk[1024];
    while (ok && have < length) {
        const auto left = length - have;
        const auto n    = read(fd, chunk, left < sizeof(chunk) ? left : sizeof(chunk));
        ok              = n > 0 && WriteAll(file, chunk, n);
        if (ok) {
            have += n;
        }
    }
    ok = ok && !fsync(file);
    if (close(file) || !ok || rename(kStage, name)) {
        unlink(kStage);
        return Reply(fd, "507 Insufficient Storage");
    }
    Reply(fd, SaveDirectory() ? (exists ? "204 No Content" : "201 Created") : "500 Sync Failed");
}
#endif

/**
 * @brief Streams an existing single-link regular file.
 * @param fd Connected socket.
 * @param name Validated basename.
 * @param head Suppresses the response body.
 */
void Download(int fd, const char* name, bool head) noexcept {
    const int   file = open(name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    struct stat info{};
    if (file < 0 || fstat(file, &info) || !S_ISREG(info.st_mode) || info.st_nlink != 1) {
        if (file >= 0) {
            close(file);
        }
        return Reply(fd, "404 Not Found");
    }
    bool ok = Begin(fd, "200 OK") &&
              Print(fd, "Content-Type: application/octet-stream\r\nContent-Length: ") &&
              PrintCount(fd, info.st_size) && Print(fd, "\r\n\r\n");
    char chunk[1024];
    while (ok && !head && info.st_size > 0) {
        const auto n = read(file, chunk, info.st_size < 1024 ? info.st_size : 1024);
        if (n <= 0) {
            break;
        }
        info.st_size -= n;
        ok = WriteAll(fd, chunk, n);
    }
    close(file);
}

/**
 * @brief Splits a terminated string in place.
 * @param cursor Updated to the suffix or null if the delimiter was absent.
 * @param delimiter Character separating tokens.
 * @return Original prefix.
 */
char* Take(char*& cursor, char delimiter) noexcept {
    char* start = cursor;
    while (*cursor && *cursor != delimiter) {
        ++cursor;
    }
    if (*cursor) {
        *cursor++ = 0;
    } else {
        cursor = nullptr;
    }
    return start;
}

/**
 * @brief Processes a bounded HTTP request with an optional fixed-length body.
 * @param fd Connected socket.
 */
void Serve(int fd) noexcept {
    unsigned have = 0;
    unsigned end  = 0;
    while (!end && have < sizeof(g_header) - 1) {
        const auto n = read(fd, g_header + have, sizeof(g_header) - 1 - have);
        if (n <= 0) {
            return;
        }
        for (unsigned i = have; i < have + n; ++i) {
            if (!g_header[i]) {
                return Reply(fd, "400 Bad Request");
            }
            if (i >= 3 && g_header[i - 3] == '\r' && g_header[i - 2] == '\n' &&
                g_header[i - 1] == '\r' && g_header[i] == '\n') {
                end = i + 1;
                break;
            }
        }
        have += n;
    }
    if (!end) {
        return Reply(fd, "431 Headers Too Large");
    }
    g_header[end - 2] = 0;
    char* cursor      = g_header;
    char* method      = Take(cursor, ' ');
    char* path        = cursor ? Take(cursor, ' ') : nullptr;
    char* version     = cursor ? Take(cursor, '\r') : nullptr;
    if (!cursor || *cursor++ != '\n' ||
        (!MatchesText(version, "HTTP/1.1") && !MatchesText(version, "HTTP/1.0"))) {
        return Reply(fd, "400 Bad Request");
    }
#if MINIOS_MODULE_webdav_locks
    const char* condition = nullptr;
    const char* token     = nullptr;
#endif
    bool     auth     = false;
    bool     children = true;
    bool     sized    = false;
    unsigned length   = 0;
    while (*cursor) {
        char* line = Take(cursor, '\r');
        if (!cursor || *cursor++ != '\n') {
            return Reply(fd, "400 Bad Request");
        }
        char* key = Take(line, ':');
        if (!line) {
            return Reply(fd, "400 Bad Request");
        }
        while (*line == ' ' || *line == '\t') {
            ++line;
        }
        for (auto* c = key; *c; ++c) {
            if (*c >= 'A' && *c <= 'Z') {
                *c += 32;
            }
        }
        if (MatchesText(key, "authorization")) {
            auth = Authorized(line);
#if MINIOS_MODULE_webdav_locks
        } else if (MatchesText(key, "if")) {
            condition = line;
        } else if (MatchesText(key, "lock-token")) {
            token = line;
#endif
        } else if (MatchesText(key, "depth")) {
            children = !MatchesText(line, "0");
        } else if (MatchesText(key, "content-length")) {
            if (sized || !*line) {
                return Reply(fd, "400 Bad Request");
            }
            sized = true;
            for (; *line; ++line) {
                if (*line < '0' || *line > '9' || (length = length * 10 + *line - '0') > kLimit) {
                    return Reply(fd, "413 Content Too Large");
                }
            }
        } else if (MatchesText(key, "transfer-encoding") || MatchesText(key, "expect")) {
            return Reply(fd, "417 Expectation Failed");
        }
    }
    if (!auth) {
        return Reply(fd, "401 Unauthorized", "WWW-Authenticate: Basic realm=\"MiniOS\"\r\n");
    }
    if (MatchesText(method, "OPTIONS")) {
        if (Begin(fd, "200 OK") && Print(fd, kAllow)) {
#if MINIOS_MODULE_webdav_locks
            static_cast<void>(Print(fd, "DAV: 1, 2\r\nContent-Length: 0\r\n\r\n"));
#else
            static_cast<void>(Print(fd, "DAV: 1\r\nContent-Length: 0\r\n\r\n"));
#endif
        }
        return;
    }
    if (*path++ != '/' || (*path && !Safe(path))) {
        return Reply(fd, "403 Forbidden");
    }
    struct stat info{};
    const bool  exists = *path && !lstat(path, &info);
    if (exists && (!S_ISREG(info.st_mode) || info.st_nlink != 1)) {
        return Reply(fd, "403 Forbidden");
    }
    if (MatchesText(method, "PROPFIND") || MatchesText(method, "LOCK")) {
        /*
         * Drain any bounded XML request without parsing it.
         */
        char chunk[512];
        if (have - end > length) {
            return Reply(fd, "400 Bad Request");
        }
        while (have - end < length) {
            const unsigned left  = length - (have - end);
            const auto     count = read(fd, chunk, left < sizeof(chunk) ? left : sizeof(chunk));
            if (count <= 0) {
                return;
            }
            have += count;
        }
    }
#if MINIOS_MODULE_webdav_locks
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now)) {
        return Reply(fd, "503 Service Unavailable");
    }
    if (now.tv_sec >= g_expires) {
        g_locked[0] = 0;
    }
    const bool held = *path && MatchesText(g_locked, path);
    if (*path && MatchesText(method, "UNLOCK")) {
        if (!held || !HasToken(token)) {
            return Reply(fd, "409 Conflict");
        }
        g_locked[0] = 0;
        return Reply(fd, "204 No Content");
    }
    if (condition && (!held || !HasToken(condition))) {
        return Reply(fd, "412 Precondition Failed");
    }
    if (*path && MatchesText(method, "LOCK")) {
        return Lock(fd, path, exists, held && HasToken(condition), now.tv_sec);
    }
    if (held && !HasToken(condition) &&
        (MatchesText(method, "PUT") || MatchesText(method, "DELETE"))) {
        return Reply(fd, "423 Locked");
    }
#endif
#if MINIOS_MODULE_webdav_write
    if (*path && MatchesText(method, "PUT")) {
        if (!sized || have - end > length) {
            return Reply(fd, "400 Bad Request");
        }
        return Upload(fd, path, g_header + end, have - end, length, exists);
    }
    if (*path && MatchesText(method, "DELETE")) {
        if (unlink(path)) {
            return Reply(fd, "404 Not Found");
        }
        return Reply(fd, SaveDirectory() ? "204 No Content" : "500 Sync Failed");
    }
#endif
    const bool head = MatchesText(method, "HEAD");
    if (!head && !MatchesText(method, "PROPFIND") && !MatchesText(method, "GET")) {
        return Reply(fd, "405 Method Not Allowed", kAllow);
    }
    if (*path && !exists) {
        return Reply(fd, "404 Not Found");
    }
    if (MatchesText(method, "PROPFIND")) {
        return List(fd, path, info.st_size, true, children);
    }
    if (*path) {
        return Download(fd, path, head);
    }
    if (head) {
        return Reply(fd, "200 OK", "Content-Type: text/html; charset=utf-8\r\n");
    }
    List(fd, path, 0, false, true);
}

}  // namespace

/**
 * @brief Pins the share directory before binding and serves one connection at a time.
 * @param argc Argument count, unused.
 * @param argv Argument vector, unused.
 * @param envp Environment, unused.
 * @return Failure when storage, entropy or the listener is unavailable.
 */
int UserMain(int, char**, char**) noexcept {
    if (mkdir("/share", 0700) && errno != EEXIST) {
        return 1;
    }
    const int dir = open("/share", O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (dir < 0 || fchdir(dir) || close(dir) || signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        return 2;
    }
    const int         server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const sockaddr_in address{AF_INET, htons(8080), {}, {}};
    if (server < 0 || bind(server, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) ||
        listen(server, 4) || !Credentials()) {
        return 3;
    }
    const timeval timeout{5, 0};
    for (;;) {
        const int fd = accept(server, nullptr, nullptr);
        if (fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 4;
        }
        if (!setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) &&
            !setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout))) {
            Serve(fd);
        }
        shutdown(fd, SHUT_WR);
        close(fd);
    }
}

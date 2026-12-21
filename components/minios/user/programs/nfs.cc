/**
 * @file nfs.cc
 * @brief Optional NFSv3 and MOUNTv3 service on a single explicit TCP endpoint.
 */

#include "user/nfs/handle.h"
#include "user/nfs/reader.h"
#include "user/nfs/writer.h"

#include "user/include/dirent.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/netinet/in.h"
#include "user/include/poll.h"
#include "user/include/signal.h"
#include "user/include/stdio.h"
#include "user/include/sys/stat.h"
#include "user/include/sys/time.h"
#include "user/program-io.h"

namespace {

using namespace XOS::MiniOS::User::Nfs;
using namespace XOS::MiniOS::Detail;

/*
 * One outstanding RPC per connection. The filesystem's inode count bounds
 * pinned descriptors. Remote writes are an independent, default-off option.
 */
constexpr unsigned kPayload     = 4096;
constexpr unsigned kStale       = 70;
constexpr unsigned kUnsupported = 10004;
constexpr unsigned kBadCookie   = 10003;
constexpr unsigned kTooSmall    = 10005;
constexpr unsigned kBadHandle   = 10001;
constexpr unsigned kNameTooLong = 63;

constinit Handle   g_nodes[kInodeCount]{};
constinit unsigned g_change = 1;
constinit uint64_t g_verifier{};
alignas(64) constinit uint8_t g_request[kPayload + 1024]{};
alignas(64) constinit uint8_t g_reply[kPayload + 1024]{};
alignas(64) constinit uint8_t g_data[kPayload]{};

/**
 * @brief Converts local failures to NFSv3 wire status values.
 */
unsigned Status(int error) noexcept {
    switch (error) {
    case ENAMETOOLONG: return kNameTooLong;
    case ENOTEMPTY:    return 66;
    case ELOOP:        return EACCES;
    case EPERM:
    case ENOENT:
    case EIO:
    case EACCES:
    case EEXIST:
    case EXDEV:
    case ENOTDIR:
    case EISDIR:
    case EINVAL:
    case EFBIG:
    case ENOSPC:
    case EROFS:        return error;
    default:           return EIO;
    }
}

/**
 * @brief Serializes attributes of an already checked regular file or directory.
 */
void Attributes(Writer& out, const struct stat& info) noexcept {
    out.Word(S_ISDIR(info.st_mode) ? 2 : 1);
    out.Word(info.st_mode & 0777);
    out.Word(info.st_nlink);
    out.Word(info.st_uid);
    out.Word(info.st_gid);
    out.Wide(info.st_size);
    out.Wide(info.st_blocks * 512);
    out.Wide(0);
    out.Wide(info.st_dev);
    out.Wide(info.st_ino);
    const timespec stamps[] = {info.st_atim, info.st_mtim, info.st_ctim};
    for (const auto& stamp : stamps) {
        out.Word(stamp.tv_sec);
        out.Word(stamp.tv_nsec);
    }
}

/**
 * @brief Sends optional post-operation attributes without exposing stale data.
 */
void Post(Writer& out, const Handle* handle) noexcept {
    struct stat info{};
    const bool  valid = handle && !fstat(handle->Fd(), &info);
    out.Word(valid);
    if (valid) {
        Attributes(out, info);
    }
}

/**
 * @brief Omits the optional pre-operation snapshot and reports the current attributes.
 */
void Change(Writer& out, const Handle* handle) noexcept {
    out.Word(0);
    Post(out, handle);
}

/**
 * @brief Rejects names with traversal, embedded terminators or separators.
 * @return Zero or a protocol error.
 */
unsigned Component(Reader& in, char (&name)[kNameBytes]) noexcept {
    const auto  size = in.Word();
    const auto* text = in.Bytes(size, 255);
    if (!text || !size || memchr(text, '/', size) || memchr(text, 0, size)) {
        return EACCES;
    }
    if (size >= sizeof(name)) {
        return kNameTooLong;
    }
    memcpy(name, text, size);
    name[size] = 0;
    return !strcmp(name, "..") || !strcmp(name, ".") ? EACCES : 0;
}

/**
 * @brief Associates an opened inode with a stable random handle for this server lifetime.
 * @param fd Descriptor consumed on both success and failure.
 * @param parent Pinned parent, null only at server startup.
 * @param name Validated local component.
 * @return Registered slot, or null on error.
 */
Handle* Pin(int fd, Handle* parent, const char* name) noexcept {
    if (fd < 0) {
        return nullptr;
    }
    struct stat info{};
    if (fstat(fd, &info) || !info.st_ino || info.st_ino > kInodeCount ||
        (!S_ISDIR(info.st_mode) && !S_ISREG(info.st_mode))) {
        close(fd);
        errno = EACCES;
        return nullptr;
    }
    auto& node = g_nodes[info.st_ino - 1];
    if (!node.descriptor_) {
        if (getentropy(node.token_, sizeof(node.token_))) {
            close(fd);
            return nullptr;
        }
        node.descriptor_ = fd + 1;
    } else {
        close(fd);
    }
    node.parent_ = parent;
    memcpy(node.name_, name, strlen(name) + 1);
    return &node;
}

/**
 * @brief Looks up only children of the pinned directory and never follows links.
 */
Handle* Child(Handle& parent, const char* name) noexcept {
    struct stat info{};
    if (fstatat(parent.Fd(), name, &info, AT_SYMLINK_NOFOLLOW)) {
        return nullptr;
    }
    int flags = O_RDONLY;
    if (S_ISDIR(info.st_mode)) {
        flags |= O_DIRECTORY;
    } else if (!S_ISREG(info.st_mode)) {
        errno = EACCES;
        return nullptr;
    }
#if MINIOS_MODULE_nfs_write
    else {
        flags = O_RDWR;
    }
#endif
    return Pin(openat(parent.Fd(), name, flags | O_NOFOLLOW), &parent, name);
}

/**
 * @brief Verifies the opaque token and each live link back to the export root.
 * @return Wire status, with the result left null for invalid handles.
 */
unsigned Resolve(Reader& in, Handle*& result) noexcept {
    const auto  size  = in.Word();
    const auto* bytes = in.Bytes(size, 64);
    if (size != 16 || !bytes) {
        return kBadHandle;
    }
    for (auto& node : g_nodes) {
        if (!node.descriptor_ || memcmp(node.token_, bytes, size)) {
            continue;
        }
        unsigned depth = 0;
        for (auto* child = &node; child->parent_; child = child->parent_) {
            struct stat info{};
            if (++depth >= kInodeCount ||
                fstatat(child->parent_->Fd(), child->name_, &info, AT_SYMLINK_NOFOLLOW) ||
                info.st_ino != static_cast<ino_t>(child - g_nodes + 1)) {
                return kStale;
            }
        }
        result = &node;
        return 0;
    }
    return kStale;
}

/**
 * @brief Serializes one variable-length protocol handle.
 */
void Token(Writer& out, const Handle& node) noexcept {
    out.Word(sizeof(node.token_));
    out.Bytes(node.token_, sizeof(node.token_));
}

/**
 * @brief Emits a bounded, cookie-resumable directory page, including optional metadata.
 */
void List(Reader& in, Writer& out, Handle* node, unsigned error, bool plus) noexcept {
    const auto cookie   = in.Wide();
    const auto verifier = in.Wide();
    const auto budget   = in.Word();
    const auto maximum  = plus ? in.Word() : budget;
    if (!error && cookie && (verifier != g_change || cookie > kInodeCount)) {
        error = kBadCookie;
    }
    if (!error && (budget < 64 || maximum < 160)) {
        error = kTooSmall;
    }
    DIR* directory = nullptr;
    if (!error) {
        const int fd = openat(node->Fd(), ".", O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        if (fd < 0 || !(directory = fdopendir(fd))) {
            error = Status(errno);
            if (fd >= 0) {
                close(fd);
            }
        }
    }
    if (error) {
        out.Word(error);
        Post(out, node);
        return;
    }
    const auto start = out.Size();
    out.Word(0);
    Post(out, node);
    out.Wide(g_change);
    unsigned used  = 0;
    unsigned index = 0;
    bool     eof   = true;
    while (auto* entry = readdir(directory)) {
        const auto* name = entry->d_name;
        if ((entry->d_type != DT_DIR && entry->d_type != DT_REG) || !strcmp(name, ".") ||
            !strcmp(name, "..") || ++index <= cookie) {
            continue;
        }
        const unsigned length = 24 + ((strlen(name) + 3) & ~3u);
        const unsigned needed = length + (plus ? 8 : 0) + 8;
        if (used + length > budget || out.Size() - start + needed > maximum ||
            out.Size() + needed > sizeof(g_reply) - 4) {
            eof = false;
            break;
        }
        used += length;
        out.Word(1);
        out.Wide(entry->d_ino);
        out.Text(name);
        out.Wide(index);
        if (plus) {
            out.Word(0);
            out.Word(0);
        }
    }
    closedir(directory);
    out.Word(0);
    out.Word(eof);
}

/**
 * @brief Handles READ using explicit offsets, never sharing an implicit file cursor.
 */
void ReadFile(Reader& in, Writer& out, Handle* node, unsigned error) noexcept {
    const auto  offset  = in.Wide();
    const auto  request = in.Word();
    struct stat info{};
    ssize_t     count = 0;
    if (!error) {
        if (offset > INT64_MAX || !in.Complete()) {
            error = EINVAL;
        } else if (fstat(node->Fd(), &info)) {
            error = Status(errno);
        } else if (!S_ISREG(info.st_mode)) {
            error = EISDIR;
        } else {
            count = pread(node->Fd(), g_data, request < kPayload ? request : kPayload, offset);
            if (count < 0) {
                error = Status(errno);
            }
        }
    }
    out.Word(error);
    Post(out, node);
    if (!error) {
        out.Word(count);
        out.Word(offset + count >= static_cast<uint64_t>(info.st_size));
        out.Word(count);
        out.Bytes(g_data, count);
    }
}

#if MINIOS_MODULE_nfs_write
/**
 * @brief Reads an sattr3 record without treating absent fields as zero-valued changes.
 * @return Zero on success, or an error for unsupported ownership and time changes.
 */
unsigned Changes(Reader& in, uint64_t& size, bool creating) noexcept {
    unsigned result = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const auto present = in.Word();
        if (present > 1) {
            return EINVAL;
        }
        if (present) {
            in.Word();
            if (!creating || i) {
                result = kUnsupported;
            }
        }
    }
    const unsigned resize = in.Word();
    if (resize > 1) {
        return EINVAL;
    }
    if (resize) {
        size = in.Wide();
        if (size > kStorageBytes) {
            return EFBIG;
        }
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto time = in.Word();
        if (time == 2) {
            in.Wide();
        }
        if (time) {
            result = kUnsupported;
        }
    }
    return result;
}

/**
 * @brief Commits an offset write or flush before reporting stable storage.
 * @param done Actual number of bytes written on success.
 */
unsigned Store(Reader& in, Handle& node, unsigned procedure, unsigned& done) noexcept {
    const auto offset = in.Wide();
    const auto count  = in.Word();
    if (procedure == 7) {
        const auto  stable = in.Word();
        const auto  size   = in.Word();
        const auto* data   = in.Bytes(size, kPayload);
        if (!data || !in.Complete() || count != size || stable > 2) {
            return EINVAL;
        }
        if (offset > kStorageBytes || count > kStorageBytes - offset) {
            return EFBIG;
        }
        const auto written = pwrite(node.Fd(), data, count, offset);
        if (written < 0) {
            return Status(errno);
        }
        done = written;
    }
    if (!in.Complete()) {
        return EINVAL;
    }
    return fsync(node.Fd()) ? Status(errno) : 0;
}

/**
 * @brief Applies supported directory mutations only after decoding the entire record.
 * @param parent Validated containing directory.
 * @param child Returned handle for CREATE and MKDIR.
 * @param target Second directory for RENAME.
 * @return NFS status including synchronization failure.
 */
unsigned
Modify(Reader& in, Handle& parent, unsigned procedure, Handle*& child, Handle*& target) noexcept {
    char name[kNameBytes]{};
    if (auto error = Component(in, name)) {
        return error;
    }
    if (procedure == 8 || procedure == 9) {
        const unsigned how = procedure == 8 ? in.Word() : 1;
        if (how > 1) {
            return kUnsupported;
        }
        uint64_t size = UINT64_MAX;
        if (auto error = Changes(in, size, true)) {
            return error;
        }
        if (!in.Complete() || (procedure == 9 && size != UINT64_MAX)) {
            return EINVAL;
        }
        if (procedure == 9) {
            if (mkdirat(parent.Fd(), name, 0755)) {
                return Status(errno);
            }
            child = Child(parent, name);
        } else {
            const int flags = O_CREAT | O_RDWR | O_NOFOLLOW | (how ? O_EXCL : 0);
            child           = Pin(openat(parent.Fd(), name, flags, 0644u), &parent, name);
        }
        if (!child || (size != UINT64_MAX && ftruncate(child->Fd(), size))) {
            return Status(errno);
        }
    } else {
        char destination[kNameBytes]{};
        if (procedure == 14) {
            if (const auto error = Resolve(in, target)) {
                return error;
            }
            if (const auto error = Component(in, destination)) {
                return error;
            }
        }
        if (!in.Complete()) {
            return EINVAL;
        }
        Handle* original = Child(parent, name);
        if (!original) {
            return Status(errno);
        }
        if (procedure == 14) {
            Handle* replaced = Child(*target, destination);
            if (!replaced && errno != ENOENT) {
                return Status(errno);
            }
            if (renameat(parent.Fd(), name, target->Fd(), destination)) {
                return Status(errno);
            }
            if (replaced && replaced != original) {
                close(replaced->Fd());
                *replaced = {};
            }
            original->parent_ = target;
            memcpy(original->name_, destination, strlen(destination) + 1);
        } else {
            /*
             * The VFS refuses removal of an open directory. Release our own
             * pin first and restore the token if the directory is still busy.
             */
            if (procedure == 13) {
                struct stat info{};
                if (fstat(original->Fd(), &info) || !S_ISDIR(info.st_mode)) {
                    return ENOTDIR;
                }
                close(original->Fd());
                if (unlinkat(parent.Fd(), name, AT_REMOVEDIR)) {
                    const int cause = errno;
                    original->descriptor_ =
                        openat(parent.Fd(), name, O_DIRECTORY | O_RDONLY | O_NOFOLLOW) + 1;
                    return Status(cause);
                }
            } else {
                if (unlinkat(parent.Fd(), name, 0)) {
                    return Status(errno);
                }
                close(original->Fd());
            }
            *original = {};
        }
    }
    ++g_change;
    return fsync(parent.Fd()) || (target && fsync(target->Fd())) ? Status(errno) : 0;
}
#endif

/**
 * @brief Encodes weak-cache-consistency replies for both writable and read-only builds.
 */
void Mutation(Reader& in, Writer& out, Handle* node, unsigned error, unsigned procedure) noexcept {
    Handle*  child  = nullptr;
    Handle*  target = nullptr;
    unsigned done   = 0;
#if MINIOS_MODULE_nfs_write
    if (!error) {
        if (procedure == 7 || procedure == 21) {
            error = Store(in, *node, procedure, done);
        } else if (procedure == 2) {
            uint64_t size = UINT64_MAX;
            error         = Changes(in, size, false);
            if (!error && (in.Word() || !in.Complete())) {
                error = kUnsupported;
            }
            if (!error && size != UINT64_MAX && ftruncate(node->Fd(), size)) {
                error = Status(errno);
            }
        } else {
            error = Modify(in, *node, procedure, child, target);
        }
    }
#else
    static_cast<void>(in);
    error = error ? error : EROFS;
#endif
    out.Word(error);
    if (!error && child) {
        out.Word(1);
        Token(out, *child);
        Post(out, child);
    }
    Change(out, node);
    if (procedure == 14) {
        Change(out, target);
    }
    if (!error && (procedure == 7 || procedure == 21)) {
        if (procedure == 7) {
            out.Word(done);
            out.Word(2);
        }
        out.Wide(g_verifier);
    }
}

/**
 * @brief Dispatches version-three file procedures, with optional attributes on failures.
 */
void FileCall(Reader& in, Writer& out, unsigned procedure) noexcept {
    Handle*  node  = nullptr;
    unsigned error = Resolve(in, node);
    switch (procedure) {
    case 1: {
        struct stat info{};
        if (!error && fstat(node->Fd(), &info)) {
            error = Status(errno);
        }
        out.Word(error);
        if (!error) {
            Attributes(out, info);
        }
        break;
    }
    case 3: {
        char    name[kNameBytes]{};
        Handle* child = nullptr;
        if (!error) {
            error = Component(in, name);
        }
        if (!error && !(child = Child(*node, name))) {
            error = Status(errno);
        }
        out.Word(error);
        if (child) {
            Token(out, *child);
            Post(out, child);
        }
        Post(out, node);
        break;
    }
    case 4: {
        const auto  requested = in.Word();
        struct stat info{};
        if (!error && fstat(node->Fd(), &info)) {
            error = Status(errno);
        }
        out.Word(error);
        Post(out, node);
        if (!error) {
            unsigned allowed = S_ISDIR(info.st_mode) ? 3 : 1;
#if MINIOS_MODULE_nfs_write
            allowed |= S_ISDIR(info.st_mode) ? 28 : 12;
#endif
            out.Word(requested & allowed);
        }
        break;
    }
    case 6:  ReadFile(in, out, node, error); break;
    case 16:
    case 17: List(in, out, node, error, procedure == 17); break;
    case 18:
    case 19:
    case 20:
        out.Word(error);
        Post(out, node);
        if (error) {
            break;
        }
        if (procedure == 19) {
            for (unsigned i = 0; i < 2; ++i) {
                out.Word(kPayload);
                out.Word(kPayload);
                out.Word(1);
            }
            out.Word(kPayload);
            out.Wide(kStorageBytes);
            out.Word(1);
            out.Word(0);
            out.Word(8);
        } else if (procedure == 20) {
            out.Word(1);
            out.Word(kNameBytes - 1);
            out.Word(1);
            out.Word(1);
            out.Word(0);
            out.Word(1);
        } else {
            /*
             * The export shares the arena. Do not promise any reserved free space.
             */
            out.Wide(kStorageBytes);
            out.Wide(0);
            out.Wide(0);
            out.Wide(kInodeCount);
            out.Wide(0);
            out.Wide(0);
            out.Word(0);
        }
        break;
    case 5:
        out.Word(error ? error : EINVAL);
        Post(out, node);
        break;
    case 10:
    case 11:
        out.Word(error ? error : kUnsupported);
        Change(out, node);
        break;
    case 15:
        out.Word(error ? error : kUnsupported);
        Post(out, node);
        Change(out, nullptr);
        break;
    default: Mutation(in, out, node, error, procedure); break;
    }
}

/**
 * @brief Restricts MOUNT requests to a single export and advertises available flavors.
 */
void Mount(Reader& in, Writer& out, const Handle& root, unsigned procedure) noexcept {
    if (procedure == 1 || procedure == 3) {
        const unsigned size = in.Word();
        const auto*    name = in.Bytes(size, 1024);
        if (procedure == 3) {
            return;
        }
        if (size != 6 || !name || memcmp(name, "/share", 6)) {
            out.Word(EACCES);
            return;
        }
        out.Word(0);
        Token(out, root);
        out.Word(2);
        out.Word(1);
        out.Word(0);
    } else if (procedure == 5) {
        out.Word(1);
        out.Text("/share");
        out.Word(0);
        out.Word(0);
    } else if (procedure == 2) {
        out.Word(0);
    }
}

/**
 * @brief Parses one RPC envelope and constructs its accepted or rejected result.
 * @return Record length excluding the TCP fragment header, or zero to drop the connection.
 */
unsigned Dispatch(unsigned length, const Handle& root) noexcept {
    Reader in(g_request, length);
    Writer out(g_reply + 4, sizeof(g_reply) - 4);
    out.Word(in.Word());
    out.Word(1);
    if (in.Word() != 0 || in.Failed()) {
        return 0;
    }
    if (in.Word() != 2) {
        out.Word(1);
        out.Word(0);
        out.Word(2);
        out.Word(2);
        return out.Size();
    }
    const auto program   = in.Word();
    const auto version   = in.Word();
    const auto procedure = in.Word();
    const auto flavor    = in.Word();
    in.Bytes(in.Word(), 400);
    in.Word();
    in.Bytes(in.Word(), 400);
    if (flavor > 1) {
        out.Word(1);
        out.Word(1);
        out.Word(1);
        return out.Size();
    }
    out.Word(0);
    out.Word(0);
    out.Word(0);
    if (in.Failed()) {
        out.Word(4);
    } else if (program != 100003 && program != 100005) {
        out.Word(1);
    } else if (version != 3) {
        out.Word(2);
        out.Word(3);
        out.Word(3);
    } else if (procedure > (program == 100003 ? 21u : 5u)) {
        out.Word(3);
    } else {
        out.Word(0);
        if (procedure && program == 100003) {
            FileCall(in, out, procedure);
        } else if (procedure) {
            Mount(in, out, root, procedure);
        }
        if (in.Failed()) {
            Writer failure(g_reply + 4 + 20, 4);
            failure.Word(4);
            return 24;
        }
    }
    return out.Size();
}

/**
 * @brief Consumes an exact byte range across arbitrary TCP packet boundaries.
 */
bool Receive(int fd, uint8_t* data, unsigned length) noexcept {
    while (length) {
        const auto n = recv(fd, data, length, 0);
        if (n <= 0) {
            return false;
        }
        data += n;
        length -= n;
    }
    return true;
}

/**
 * @brief Reassembles bounded RPC fragments and writes one final response fragment.
 */
bool Serve(int fd, const Handle& root) noexcept {
    unsigned total = 0;
    for (unsigned fragment = 0; fragment < 32; ++fragment) {
        uint8_t header[4];
        if (!Receive(fd, header, 4)) {
            return false;
        }
        Reader         marker(header, 4);
        const uint32_t word   = marker.Word();
        const unsigned length = word & 0x7fffffff;
        if (length > sizeof(g_request) - total || !Receive(fd, g_request + total, length)) {
            return false;
        }
        total += length;
        if (word >> 31) {
            const unsigned reply = Dispatch(total, root);
            if (!reply) {
                return false;
            }
            Writer prefix(g_reply, 4);
            prefix.Word(0x80000000 | reply);
            return XOS::MiniOS::User::WriteAll(
                fd, reinterpret_cast<const char*>(g_reply), reply + 4);
        }
    }
    return false;
}

}  // namespace

/**
 * @brief Pins the export and multiplexes mount and file connections on TCP port 2049.
 * @return A startup or listener failure code. The service runs until stopped.
 */
int UserMain(int, char**, char**) noexcept {
    if ((mkdir("/share", 0700) && errno != EEXIST) || getentropy(&g_verifier, sizeof(g_verifier)) ||
        signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        return 1;
    }
    auto*             root = Pin(open("/share", O_RDONLY | O_DIRECTORY | O_NOFOLLOW), nullptr, "");
    const int         server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    const sockaddr_in address{AF_INET, htons(2049), {}, {}};
    if (!root || server < 0 ||
        bind(server, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) ||
        listen(server, 8)) {
        return 2;
    }
    pollfd peers[9]{};
    for (auto& peer : peers) {
        peer.fd     = -1;
        peer.events = POLLIN;
    }
    peers[0].fd = server;
    if (!XOS::MiniOS::User::Print(1, "NFS /share ready\n")) {
        return 3;
    }
    for (;;) {
        if (poll(peers, 9, -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            return 4;
        }
        for (unsigned i = 1; i < 9; ++i) {
            auto& peer = peers[i];
            if (peer.revents && (!(peer.revents & POLLIN) || !Serve(peer.fd, *root))) {
                close(peer.fd);
                peer.fd = -1;
            }
        }
        if (peers[0].revents & POLLIN) {
            int fd = accept(server, nullptr, nullptr);
            if (fd < 0) {
                continue;
            }
            const timeval timeout{3, 0};
            if (!setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) &&
                !setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout))) {
                for (unsigned i = 1; i < 9; ++i) {
                    if (peers[i].fd < 0) {
                        peers[i].fd = fd;
                        fd          = -1;
                        break;
                    }
                }
            }
            if (fd >= 0) {
                close(fd);
            }
        }
    }
}

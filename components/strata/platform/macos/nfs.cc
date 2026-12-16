/**
 * @file nfs.cc
 * @brief RFC 1813 file operations for a private, single-user macOS mount.
 */

#include "nfs.h"

#include "../../fs/profile.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace XOS::Strata::Platform {

namespace {

/**
 * @brief MOUNT and NFS protocol program numbers and the NFSv3 stale handle error.
 */
constexpr unsigned kMount = 100005, kNfs = 100003, kStale = 70;

/**
 * @brief Convert host errno values whose Darwin and NFS assignments differ.
 * @param error Positive host error.
 * @return NFSv3 status code.
 */
int Status(int error) {
    switch (error) {
    case ENOTSUP:
    case ENOSYS:       return 10004;
    case ESTALE:       return kStale;
    case ENAMETOOLONG: return 63;
    case ENOTEMPTY:    return 66;
    case EDQUOT:       return 69;
    case ENOMEM:       return 10006;
    case EBUSY:        return 10008;
    default:           return error > 0 && error <= 31 ? error : EIO;
    }
}

/**
 * @brief Distinguish a macOS metadata sidecar from an ordinary user file named "._…".
 * @details The macOS client also copies extended attributes through a direct sidecar
 * lookup. Enumerating the same record as a regular file causes duplicate destinations
 * on recursive copies. Keep direct lookup and orphaned records available.
 * @param volume Active mount tree.
 * @param parent Absolute parent directory.
 * @param name Candidate directory entry.
 * @return True only for a paired macOS AppleDouble v2 record.
 */
bool IsFinderMetadata(MountTree& volume, const std::string& parent, const std::string& name) {
    if (name.size() <= 2 || !name.starts_with("._") || (parent == "/" && volume.Multiple())) {
        return false;
    }
    const auto prefix = parent == "/" ? parent : parent + "/";
    Version    info;
    if (volume.Stat(prefix + name.substr(2), info) < 0 || volume.Stat(prefix + name, info) < 0 ||
        !S_ISREG(info.mode_) || info.size_ < 26) {
        return false;
    }
    const auto fd = volume.Open(prefix + name, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    constexpr std::array<unsigned char, 24> kAppleDouble = {0,   5,   22,  7,   0,   2,   0,   0,
                                                            'M', 'a', 'c', ' ', 'O', 'S', ' ', 'X',
                                                            ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
    std::array<unsigned char, kAppleDouble.size()> header{};
    const auto count = volume.Pread(fd, header.data(), header.size(), 0);
    return volume.Close(fd) == 0 && count == static_cast<std::int64_t>(header.size()) &&
           header == kAppleDouble;
}

/**
 * @brief Encode attributes in the fixed 84-byte fattr3 layout.
 * @param wire Output cursor.
 * @param id Stable handle and file identifier.
 * @param info Current version.
 */
void Attributes(Xdr& wire, std::uint64_t id, const Version& info) {
    const bool directory = S_ISDIR(info.mode_);
    wire.Put(directory ? 2 : 1);
    wire.Put(info.mode_ & 07777);
    wire.Put(directory ? 2 : 1);
    wire.Put(geteuid());
    wire.Put(getegid());
    wire.PutWide(info.size_);
    wire.PutWide(info.size_);
    wire.PutWide(0);
    wire.PutWide(1);
    wire.PutWide(id);

    /*
     * The volume currently exposes a single modification timestamp.
     */
    for (int i = 0; i < 3; ++i) {
        wire.Put(info.time_ / 1000000);
        wire.Put((info.time_ % 1000000) * 1000);
    }
}

/**
 * @brief Append an opaque eight-byte file handle.
 * @param wire Output cursor.
 * @param id Stable mount-local identifier.
 */
void Handle(Xdr& wire, std::uint64_t id) {
    wire.Put(8);
    wire.PutWide(id);
}

/**
 * @brief Parse only handles minted by this mount.
 * @param wire Input cursor.
 * @return Nonzero handle or zero after a decoding failure.
 */
std::uint64_t Handle(Xdr& wire) {
    if (wire.Word() != 8) {
        wire.valid_ = false;
        return 0;
    }
    return wire.Wide();
}

/**
 * @brief Decode a single component, excluding traversal, separators and embedded NUL.
 * @param wire Input cursor.
 * @param parent Canonical parent path.
 * @param lookup Allow dot components for a non-mutating lookup only.
 * @return Canonical name or empty on invalid input.
 */
std::string Child(Xdr& wire, const std::string& parent, bool lookup = false) {
    auto name = wire.Opaque();
    if (lookup && name == ".") {
        return parent;
    }
    if (lookup && name == "..") {
        return parent.substr(0, std::max<std::size_t>(1, parent.rfind('/')));
    }
    if (name.empty() || name.size() > 255 || name == "." || name == ".." ||
        name.find('/') != name.npos || name.find('\0') != name.npos) {
        return {};
    }
    std::string result = parent;
    if (result != "/") {
        result += '/';
    }
    result += name;
    return result;
}

/**
 * @brief Decode representable creation or setattr fields before applying any changes.
 * @param wire Input cursor.
 * @param mode Receives mode bits when requested.
 * @param size Receives length or minus one for no change.
 * @return Zero on success or an NFS error.
 */
int Changes(Xdr& wire, int& mode, std::int64_t& size) {
    if (wire.Word()) {
        mode = wire.Word() & 0777;
    }
    if (wire.Word() && wire.Word() != geteuid()) {
        return EPERM;
    }
    if (wire.Word() && wire.Word() != getegid()) {
        return EPERM;
    }
    if (wire.Word()) {
        auto length = wire.Wide();
        if (length > INT64_MAX) {
            return EFBIG;
        }
        size = static_cast<std::int64_t>(length);
    }
    for (int i = 0; i < 2; ++i) {
        auto time = wire.Word();
        if (time > 1) {
            return 10004;
        }
    }
    return 0;
}

/**
 * @brief Emit the optional empty fields required by an unsuccessful NFS operation.
 * @param wire Output cursor immediately after the status word.
 * @param op Procedure number.
 */
void Failure(Xdr& wire, unsigned op) {
    if (op != 1) {
        wire.Put(0);
    }
    if (op == 2 || op == 7 || (op >= 8 && op <= 14) || op == 21) {
        wire.Put(0);
    }
    if (op == 14) {
        wire.PutWide(0);
    }
}

}

/**
 * @brief Initialize a new handle namespace and write verifier.
 * @param volume Attached backend, valid until all requests finish.
 */
Nfs::Nfs(MountTree& volume) : volume_(volume) {
    /*
     * UNSTABLE writes may share a recoverable log group until COMMIT. The
     * existing Fsync path still covers DATA_SYNC, FILE_SYNC and COMMIT.
     * Namespace operations must separately obey RFC 1813 section 4.7.
     */
    volume_.EnableGroupedWal();
    arc4random_buf(&verifier_, sizeof(verifier_));
    paths_.emplace(1, "/");
    directories_.emplace("/", 1);
}

/**
 * @brief Assign stable handles within this mount, preserving regular file identities.
 * @param path Canonical absolute name.
 * @param info Current live attributes.
 * @return Opaque handle, with one reserved for the root.
 */
std::uint64_t Nfs::Remember(const std::string& path, const Version& info) {
    auto id = static_cast<std::uint64_t>(info.identity_);
    if (S_ISDIR(info.mode_)) {
        auto [entry, inserted] = directories_.try_emplace(path, next_);
        if (inserted) {
            ++next_;
        }
        id = entry->second;
    }
    paths_[id] = path;
    return id;
}

/**
 * @brief Verify handle type, existence and current identity.
 * @param id Mount-local identifier.
 * @param path Receives the live name.
 * @param info Receives its attributes.
 * @return Zero or a positive NFS status.
 */
int Nfs::Resolve(std::uint64_t id, std::string& path, Version& info) {
    auto entry = paths_.find(id);
    if (entry == paths_.end()) {
        return kStale;
    }
    path = entry->second;
    if (volume_.Stat(path, info) < 0) {
        return errno == ENOENT ? kStale : Status(errno);
    }
    if (S_ISDIR(info.mode_)) {
        return directories_.contains(path) && directories_.find(path)->second == id ? 0 : kStale;
    }
    return static_cast<std::uint64_t>(info.identity_) == id ? 0 : kStale;
}

/**
 * @brief Encode a paged directory result with optional attributes and handles.
 * @param wire Request cursor and output builder.
 * @param reply Output storage for enforcing the negotiated reply limit.
 * @param path Directory name.
 * @param info Current directory attributes.
 * @param plus Include post-operation attributes and handles.
 * @return Zero or a positive NFS status.
 */
int Nfs::List(
    Xdr&               wire,
    std::string&       reply,
    const std::string& path,
    const Version&     info,
    bool               plus) {
    auto cookie   = wire.Wide();
    auto verifier = wire.Wide();
    auto count    = wire.Word();
    auto capacity = std::min(plus ? wire.Word() : count, kTransfer);
    if (!wire.Done() || !S_ISDIR(info.mode_)) {
        return ENOTDIR;
    }
    if (cookie && verifier != static_cast<std::uint64_t>(info.version_)) {
        return 10003;
    }
    if (listing_ != path || listed_ != info.version_ || (!cookie && volume_.Multiple())) {
        if (volume_.Readdir(path, names_) < 0) {
            listed_ = 0;
            return Status(errno);
        }
        std::erase_if(
            names_, [&](const std::string& name) { return IsFinderMetadata(volume_, path, name); });
        listed_  = info.version_;
        listing_ = path;
    }
    if (cookie > names_.size()) {
        return 10003;
    }

    /*
     * A continuation cookie indexes an immutable revision of this listing.
     * Reserve the list terminator, EOF flag and aligned per-entry overhead.
     */
    wire.Put(0);
    wire.PutWide(info.version_);
    std::size_t index = cookie;
    for (; index < names_.size(); ++index) {
        const auto& name  = names_[index];
        const auto  bytes = 24 + ((name.size() + 3) & ~std::size_t(3));
        if (count < bytes || reply.size() + bytes + (plus ? 104 : 0) + 8 > capacity + 24) {
            if (index == cookie) {
                return 10005;
            }
            break;
        }
        auto    child = path == "/" ? path + name : path + "/" + name;
        Version item;
        if (volume_.Stat(child, item) < 0) {
            return Status(errno);
        }
        auto id = Remember(child, item);
        wire.Put(1);
        wire.PutWide(id);
        wire.PutBytes(name);
        wire.PutWide(index + 1);
        if (plus) {
            wire.Put(1);
            Attributes(wire, id, item);
            wire.Put(1);
            Handle(wire, id);
        }
        count -= bytes;
    }
    wire.Put(0);
    wire.Put(index == names_.size());
    return 0;
}

/**
 * @brief Dispatch one bounded RPC record without stream framing.
 * @param input Complete request record.
 * @param reply Output storage that may retain capacity between requests.
 * @return True for a complete reply, false to drop a malformed connection.
 */
bool Nfs::Dispatch(std::string_view input, std::string& reply) {
    reply.clear();
    Xdr  wire(input, reply);
    auto xid = wire.Word();
    if (wire.Word() != 0 || wire.Word() != 2) {
        return false;
    }
    auto program    = wire.Word();
    auto version    = wire.Word();
    auto op         = wire.Word();
    auto auth       = wire.Word();
    auto credential = wire.Opaque();
    wire.Word();
    wire.Opaque();
    if (!wire.valid_ || credential.size() > 400) {
        return false;
    }

    /*
     * The local kernel may act for several users. Accept only this mount's owner
     * and system requests, in addition to checking the Unix socket peer.
     */
    if (op && program == kNfs) {
        Xdr user(credential, reply);
        user.Word();
        user.Opaque();
        auto uid = user.Word();
        if (auth != 1 || !user.valid_ || (uid != 0 && uid != geteuid())) {
            return false;
        }
    }
    wire.Put(xid);
    wire.Put(1);
    wire.Put(0);
    wire.PutWide(0);
    if (program != kMount && program != kNfs) {
        wire.Put(1);
        return true;
    }
    if (version != 3) {
        wire.Put(2);
        wire.Put(3);
        wire.Put(3);
        return true;
    }
    if ((program == kMount && op > 5) ||
        (program == kNfs && (op == 5 || op == 10 || op == 11 || op == 15 || op > 21))) {
        wire.Put(3);
        return true;
    }
    wire.Put(0);
    if (!op) {
        return wire.Done();
    }
    if (program == kMount) {
        if (op == 1) {
            if (wire.Opaque() != "/" || !wire.Done()) {
                wire.Put(EACCES);
                return true;
            }
            wire.Put(0);
            Handle(wire, 1);
            wire.Put(1);
            wire.Put(1);
        } else if (op == 2 || op == 5) {
            wire.Put(0);
        }
        return true;
    }

    /*
     * Reserve the success status. Replace any partial result with the correct
     * failure union when a backend operation fails.
     */
    auto prefix = reply.size();
    wire.Put(0);
#ifndef STRATA_NO_PERF
    /*
     * The NFS program and bounded procedure number have already been validated.
     */
    auto*      metrics = NfsMetrics::current_;
    auto*      profile = Detail::current_profile;
    const auto before  = metrics && profile ? profile->syncs_ : 0;
    const auto elapsed = metrics && profile ? profile->sync_ : 0;
#endif
    int status = Request(wire, reply, op);
#ifndef STRATA_NO_PERF
    if (metrics) {
        ++metrics->calls_[op];
        metrics->failures_[op] += status != 0 || !wire.valid_;
        if (profile) {
            metrics->syncs_[op] += profile->syncs_ - before;
            metrics->sync_ns_[op] += profile->sync_ - elapsed;
        }
    }
#endif
    if (!wire.valid_) {
        return false;
    }
    if (status) {
        reply.resize(prefix);
        wire.Put(status);
        Failure(wire, op);
    }
    return true;
}

/**
 * @brief Dispatch the NFS portion after the RPC header.
 * @param wire Request cursor and output builder.
 * @param reply Output storage for direct read buffers.
 * @param op NFS procedure number.
 * @return Zero or a positive NFS status.
 */
int Nfs::Request(Xdr& wire, std::string& reply, std::uint32_t op) {
    /*
     * Every non-null operation starts with the target or parent handle.
     */
    auto        id = Handle(wire);
    Version     info;
    std::string path;
    if (auto status = Resolve(id, path, info)) {
        return status;
    }
    switch (op) {
    case 1: Attributes(wire, id, info); break;
    case 2: {
        /*
         * Validate the optional guard before changing size or mode atomically.
         */
        int          mode   = -1;
        std::int64_t length = -1;
        if (auto status = Changes(wire, mode, length)) {
            return status;
        }
        if (wire.Word()) {
            auto seconds = wire.Word();
            auto nanos   = wire.Word();
            if (seconds != info.time_ / 1000000 || nanos != (info.time_ % 1000000) * 1000) {
                return 10002;
            }
        }
        if (!wire.Done()) {
            return EINVAL;
        }
        /*
         * macOS frequently repeats mode and size after creating a file. The
         * verified lookup is the linearization point for a true no-op. Never
         * bypass the read-only workspace root or skip a real size change.
         */
        if (S_ISREG(info.mode_) && (mode < 0 || mode == (info.mode_ & 0777)) &&
            (length < 0 || length == info.size_)) {
            wire.PutWide(0);
            break;
        }
        if (volume_.Batch(path, [&](Volume& volume, const std::string& local) {
                if (length >= 0 && volume.Truncate(local, length) < 0) {
                    return -1;
                }
                return mode < 0 ? 0 : volume.Chmod(local, mode);
            }) < 0) {
            return Status(errno);
        }
        wire.PutWide(0);
        break;
    }
    case 3:
    case 8:
    case 9:
    case 12:
    case 13:
    case 14: {
        /*
         * Resolve directory-relative operations only after validating both parents.
         */
        if (!S_ISDIR(info.mode_)) {
            return ENOTDIR;
        }
        auto name = Child(wire, path, op == 3);
        if (name.empty()) {
            return EINVAL;
        }
        if (op == 12 || op == 13 || op == 14) {
            std::string target;
            if (op == 14) {
                std::string parent;
                Version     directory;
                if (auto status = Resolve(Handle(wire), parent, directory)) {
                    return status;
                }
                if (!S_ISDIR(directory.mode_)) {
                    return ENOTDIR;
                }
                target = Child(wire, parent);
                if (target.empty()) {
                    return EINVAL;
                }
            }
            if (!wire.Done()) {
                return EINVAL;
            }
            Version    previous;
            const bool exists = volume_.Stat(op == 14 ? target : name, previous) == 0;
            int        result = op == 14   ? volume_.Rename(name, target)
                                : op == 13 ? volume_.Rmdir(name)
                                           : volume_.Unlink(name);
            if (result < 0) {
                return Status(errno);
            }
            /*
             * A successful close does not seal a WAL group. Acknowledge a
             * namespace mutation only after its owning workspace is durable.
             */
            if (volume_.FlushChanges(name) < 0) {
                return Status(errno);
            }
            if (exists && target != name) {
                const auto& removed = op == 14 ? target : name;
                if (auto it = directories_.find(removed); it != directories_.end()) {
                    paths_.erase(it->second);
                    directories_.erase(it);
                } else {
                    paths_.erase(previous.identity_);
                }
            }
            if (op == 14) {
                /*
                 * Handles already issued below a directory survive its rename.
                 */
                auto prefix = name + "/";
                for (auto& [handle, old] : paths_) {
                    if (old == name || old.starts_with(prefix)) {
                        auto moved = target + old.substr(name.size());
                        if (directories_.erase(old)) {
                            directories_[moved] = handle;
                        }
                        old = std::move(moved);
                    }
                }
                wire.PutWide(0);
            }
            wire.PutWide(0);
            break;
        }
        if (op != 3) {
            const auto how = op == 8 ? wire.Word() : 1U;
            if (how > 1) {
                return 10004;
            }
            int          mode   = op == 9 ? 0755 : 0644;
            std::int64_t length = -1;
            if (auto status = Changes(wire, mode, length)) {
                return status;
            }
            if (!wire.Done()) {
                return EINVAL;
            }
            if (op == 9) {
                if (volume_.Mkdir(name, mode) < 0 || volume_.FlushChanges(name) < 0) {
                    return Status(errno);
                }
            } else if (volume_.Batch(name, [&](Volume& volume, const std::string& local) {
                           int fd = volume.Open(local, O_CREAT | O_RDWR | (how ? O_EXCL : 0), mode);
                           if (fd < 0) {
                               return -1;
                           }
                           if (length >= 0 && volume.Ftruncate(fd, length) < 0) {
                               return -1;
                           }
                           return volume.Close(fd);
                       }) < 0) {
                return Status(errno);
            }
            wire.Put(1);
        }
        Version item;
        if (volume_.Stat(name, item) < 0) {
            return Status(errno);
        }
        auto handle = Remember(name, item);
        Handle(wire, handle);
        wire.Put(1);
        Attributes(wire, handle, item);
        wire.Put(0);
        if (op != 3) {
            wire.Put(0);
        }
        break;
    }
    case 4: {
        /*
         * Expose only permissions of the user owning this private mount.
         */
        const auto requested = wire.Word();
        unsigned   granted   = 0;
        if (info.mode_ & 0400) {
            granted |= 1;
        }
        if (info.mode_ & 0200) {
            granted |= S_ISDIR(info.mode_) ? 28 : 12;
        }
        if (info.mode_ & 0100) {
            granted |= S_ISDIR(info.mode_) ? 2 : 32;
        }
        wire.Put(0);
        wire.Put(requested & granted);
        break;
    }
    case 6:
    case 7:
    case 21: {
        /*
         * READ fills the RPC buffer directly. WRITE borrows its input until Pwrite
         * returns. Never advertise a stable write from an unsynchronized workspace.
         */
        auto offset = wire.Wide();
        auto count  = wire.Word();
        auto stable = op == 7 ? wire.Word() : 0U;
        auto bytes  = op == 7 ? wire.Opaque() : std::string_view{};
        if (!wire.Done() || offset > INT64_MAX || stable > 2 ||
            (op == 7 && (bytes.size() != count || count > kTransfer))) {
            return EINVAL;
        }
        if (S_ISDIR(info.mode_)) {
            return EISDIR;
        }
#ifndef STRATA_NO_PERF
        if (op == 7 && NfsMetrics::current_) {
            ++NfsMetrics::current_->writes_[stable];
        }
#endif
        int fd = volume_.Open(path, op == 7 ? O_WRONLY : O_RDONLY);
        if (fd < 0) {
            return Status(errno);
        }
        int error = 0;
        if (op == 6) {
            count       = std::min(count, kTransfer);
            auto header = reply.size();
            reply.resize(header + 16 + count);
            auto read = volume_.Pread(fd, reply.data() + header + 16, count, offset);
            if (read < 0) {
                error = errno;
            } else {
                auto          size     = static_cast<std::uint32_t>(read);
                std::uint32_t fields[] = {
                    0,
                    htonl(size),
                    htonl(offset + size >= static_cast<std::uint64_t>(info.size_)),
                    htonl(size)};
                std::memcpy(reply.data() + header, fields, sizeof(fields));
                reply.resize(header + 16 + size);
                reply.append((4 - size % 4) % 4, '\0');
            }
        } else {
            if (op == 7 && volume_.Pwrite(fd, bytes.data(), count, offset) != count) {
                error = errno ? errno : EIO;
            }
            if (!error && (op == 21 || stable) && volume_.Fsync(fd) < 0) {
                error = errno;
            }
            wire.PutWide(0);
            if (op == 7) {
                wire.Put(count);
                wire.Put(stable ? 2 : 0);
            }
            wire.PutWide(verifier_);
        }
        if (volume_.Close(fd) < 0 && !error) {
            error = errno;
        }
        if (error) {
            return Status(error);
        }
        break;
    }
    case 16:
    case 17: return List(wire, reply, path, info, op == 17);
    case 18: {
        std::int64_t bytes = 0, files = 0;
        Options      settings;
        if (volume_.Settings(settings) < 0 || volume_.Capacity(bytes, files) < 0) {
            return Status(errno);
        }
        wire.Put(0);
        wire.PutWide(settings.max_volume_size_);
        wire.PutWide(bytes);
        wire.PutWide(bytes);
        wire.PutWide(settings.max_files_);
        wire.PutWide(files);
        wire.PutWide(files);
        wire.Put(1);
        break;
    }
    case 19: {
        Options settings;
        if (volume_.Settings(settings) < 0) {
            return Status(errno);
        }
        wire.Put(0);
        for (int i = 0; i < 2; ++i) {
            wire.Put(kTransfer);
            wire.Put(kTransfer);
            wire.Put(4096);
        }
        wire.Put(32768);
        wire.PutWide(settings.max_file_size_);
        wire.Put(0);
        wire.Put(1000);
        wire.Put(8);
        break;
    }
    case 20:
        wire.Put(0);
        wire.Put(1);
        wire.Put(255);
        wire.Put(1);
        wire.Put(1);
        wire.Put(0);
        wire.Put(1);
        break;
    default: return 10004;
    }
    return wire.Done() ? 0 : EINVAL;
}

}

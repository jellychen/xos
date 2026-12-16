/**
 * @file service.cc
 * @brief Serve native FSKit operations without reopening the physical volume.
 */

#include "service.h"

#include "channel.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <utility>

namespace XOS::Strata::Platform::Native {
namespace {

/**
 * @brief Reject path traversal and separators in a single name.
 * @param name Untrusted raw filename bytes.
 * @return True for a direct child component.
 */
bool Valid(std::string_view name) noexcept {
    return !name.empty() && name.size() <= 255 && name != "." && name != ".." &&
           name.find_first_of("/\\") == name.npos && name.find('\0') == name.npos;
}

/**
 * @brief Join one validated component without interpreting host paths.
 * @param parent Live directory record.
 * @param name Direct child name.
 * @return Absolute mount path.
 */
std::string Child(const Item& parent, std::string_view name) {
    std::string path = parent.path_;
    if (path != "/") {
        path.push_back('/');
    }
    return path.append(name);
}

/**
 * @brief Reserve Apple identifiers zero through two.
 * @param info Mounted node metadata.
 * @return Item identifier for a non-root entry.
 */
std::uint64_t Identity(const Version& info) noexcept {
    return static_cast<std::uint64_t>(info.identity_) + 3;
}

/**
 * @brief Copy only fixed-size attributes across the process boundary.
 * @param reply Destination frame.
 * @param info Engine attributes.
 * @param id Stable node identifier.
 * @param parent Current parent identifier.
 */
void Attributes(Message& reply, const Version& info, std::uint64_t id, std::uint64_t parent) {
    reply.item_   = id;
    reply.parent_ = parent;
    reply.mode_   = info.mode_;
    reply.time_   = info.time_;
    reply.size_   = info.size_;
}

}

/**
 * @brief Close private descriptors if the peer disappeared before reclaim.
 */
Service::~Service() {
    if (!items_.empty()) {
        const int saved = errno;
        (void)Finish();
        errno = saved;
    }
}

/**
 * @brief Preserve the first delayed write failure through final synchronization.
 * @return Zero or a positive errno.
 */
int Service::Finish() {
    int error = 0;
    for (const auto& [id, item] : items_) {
        if (item.fd_ >= 0 && tree_.Close(item.fd_) < 0 && !error) {
            error = errno;
        }
    }
    items_.clear();
    if (tree_.Flush() < 0 && !error) {
        error = errno;
    }
    return error;
}

/**
 * @brief Dispatch only complete requests. A lost reply never causes a retry.
 * @param socket Connected stream.
 * @return Zero or a transport error.
 */
int Service::Step(int socket) {
    Message message;
    if (const int error = Header(socket, message)) {
        return error;
    }
    if (message.error_ || (message.op_ != Operation::WRITE && message.length_ > 511)) {
        return EPROTO;
    }
    input_.resize(message.length_);
    if (const int error = Receive(socket, input_.data(), input_.size())) {
        return error;
    }
    output_.clear();
    message.error_ = Dispatch(message);
    return Send(socket, message, message.error_ ? std::string_view{} : std::string_view(output_));
}

/**
 * @brief Prevent path reuse from redirecting a live item to another object.
 * @param id Expected item identifier.
 * @param item Borrowed node.
 * @param info Output attributes.
 * @param byName Verify a namespace entry instead of the open file description.
 * @return Zero or a positive errno.
 */
int Service::Describe(std::uint64_t id, const Item& item, Version& info, bool byName) {
    if (item.fd_ >= 0 && !byName) {
        if (tree_.Fstat(item.fd_, info) < 0) {
            return errno;
        }
    } else if (item.path_.empty()) {
        return ESTALE;
    } else if (tree_.Stat(item.path_, info) < 0) {
        return errno == ENOENT ? ESTALE : errno;
    }
    return id == Message::root_ || id == Identity(info) ? 0 : ESTALE;
}

/**
 * @brief Bind transfers to the object selected by lookup, never a recycled name.
 * @param id Expected item identity.
 * @param item Live node.
 * @return Zero or a positive errno.
 */
int Service::Open(std::uint64_t id, Item& item) {
    if (item.fd_ >= 0) {
        return 0;
    }
    if (item.path_.empty()) {
        return ESTALE;
    }
    item.fd_ = tree_.Open(item.path_, O_RDWR);
    if (item.fd_ < 0) {
        return errno;
    }
    Version info;
    if (const int error = Describe(id, item, info)) {
        (void)tree_.Close(std::exchange(item.fd_, -1));
        return error;
    }
    return 0;
}

/**
 * @brief Batch directory attributes and encode resume cookies in each record.
 * @param request Header carrying the starting offset and listing verifier.
 * @param directory Verified directory reference.
 * @return Zero or a positive errno.
 */
int Service::List(Message& request, const Item& directory) {
    if (request.offset_ < 0) {
        return EINVAL;
    }
    if (listing_ != request.item_ || !request.offset_) {
        listing_ = 0;
        names_.clear();
        if (tree_.Readdir(directory.path_, names_) < 0) {
            return errno;
        }
        /*
         * A resumed scan after a different directory has used the cache must
         * validate the same ordered name set before trusting its cookie.
         */
        verifier_ = 14695981039346656037ULL;
        for (const auto& name : names_) {
            for (unsigned char byte : name) {
                verifier_ = (verifier_ ^ byte) * 1099511628211ULL;
            }
            verifier_ *= 1099511628211ULL;
        }
        verifier_ |= 1;
        listing_ = request.item_;
    }
    if ((request.offset_ && request.expected_ != verifier_) ||
        static_cast<std::uint64_t>(request.offset_) > names_.size()) {
        return ESTALE;
    }
    request.expected_ = verifier_;
    request.parent_   = directory.parent_;
    for (std::size_t i = request.offset_; i < names_.size(); ++i) {
        const auto& name = names_[i];
        if (!Valid(name)) {
            return EIO;
        }
        if (output_.size() + sizeof(Message) + name.size() > Message::limit_) {
            break;
        }
        Version info;
        if (tree_.Stat(Child(directory, name), info) < 0) {
            if (errno == ENOENT) {
                continue;
            }
            return errno;
        }
        Message entry;
        Attributes(entry, info, Identity(info), request.item_);
        entry.length_ = static_cast<std::uint32_t>(name.size());
        entry.offset_ = static_cast<std::int64_t>(i + 1);
        output_.append(reinterpret_cast<const char*>(&entry), sizeof(entry)).append(name);
    }
    return 0;
}

/**
 * @brief Execute operations against the same mount tree as the application.
 * @param request Request header reused for the reply after validation.
 * @return Zero or a positive POSIX error.
 */
int Service::Dispatch(Message& request) {
    const auto op = request.op_;
    const auto id = request.item_;
    if (!input_.empty() && op != Operation::LOOKUP && op != Operation::CREATE &&
        op != Operation::REMOVE && op != Operation::RENAME && op != Operation::WRITE) {
        return EINVAL;
    }
    if (op == Operation::ROOT) {
        if (id != Message::root_) {
            return EINVAL;
        }
        if (items_.empty()) {
            tree_.EnableGroupedWal();
        }
        items_.try_emplace(id, Item{"/"});
    } else if (!items_.contains(Message::root_)) {
        return EPROTO;
    }
    if (op == Operation::SYNC) {
        return tree_.Flush() < 0 ? errno : 0;
    }
    if (op == Operation::SPACE) {
        Options settings;
        if (tree_.Settings(settings) < 0 || tree_.Capacity(request.size_, request.offset_) < 0) {
            return errno;
        }
        request.other_    = settings.max_volume_size_;
        request.expected_ = settings.max_files_;
        return 0;
    }
    const auto position = items_.find(id);
    if (position == items_.end()) {
        return ESTALE;
    }
    auto& item = position->second;
    if (op == Operation::CLOSE || op == Operation::RECLAIM) {
        int error = 0;
        if (item.fd_ >= 0 && tree_.Close(std::exchange(item.fd_, -1)) < 0) {
            error = errno;
        }
        if (op == Operation::RECLAIM && id != Message::root_) {
            items_.erase(position);
        }
        return error;
    }
    if (op == Operation::READ || op == Operation::WRITE || op == Operation::OPEN) {
        const auto length =
            op == Operation::READ ? request.size_ : static_cast<std::int64_t>(input_.size());
        if (request.offset_ < 0 || length < 0 || length > Message::limit_ ||
            request.offset_ > INT64_MAX - length) {
            return EINVAL;
        }
        if (const int error = Open(id, item)) {
            return error;
        }
        if (op == Operation::OPEN) {
            return 0;
        }
        if (op == Operation::READ) {
            output_.resize(length);
            const auto count =
                tree_.Pread(item.fd_, output_.data(), output_.size(), request.offset_);
            if (count < 0) {
                return errno;
            }
            output_.resize(count);
            request.size_ = count;
        } else {
            request.size_ = tree_.Pwrite(item.fd_, input_.data(), input_.size(), request.offset_);
            if (request.size_ < 0) {
                return errno;
            }
        }
        return 0;
    }

    Version info;
    if (const int error =
            Describe(id, item, info, op != Operation::STAT && op != Operation::CHANGE)) {
        return error;
    }
    if (op == Operation::ROOT || op == Operation::STAT) {
        Attributes(request, info, id, item.parent_);
        return 0;
    }
    if (op == Operation::CHANGE) {
        if (request.size_ < -1 || request.mode_ < -1 || request.mode_ > 0777) {
            return EINVAL;
        }
        const bool resize = request.size_ >= 0 && request.size_ != info.size_;
        const bool chmod  = request.mode_ >= 0 && request.mode_ != (info.mode_ & 0777);
        if (resize && S_ISDIR(info.mode_)) {
            return EISDIR;
        }
        if (chmod) {
            if (const int error = Describe(id, item, info, true)) {
                return error;
            }
            if (tree_.Batch(item.path_, [&](Volume& volume, const std::string& path) {
                    if (resize && volume.Truncate(path, request.size_) < 0) {
                        return -1;
                    }
                    return volume.Chmod(path, request.mode_);
                }) < 0) {
                return errno;
            }
        } else if (
            resize && (item.fd_ >= 0 ? tree_.Ftruncate(item.fd_, request.size_)
                                     : tree_.Truncate(item.path_, request.size_)) < 0) {
            return errno;
        }
        if (const int error = Describe(id, item, info)) {
            return error;
        }
        Attributes(request, info, id, item.parent_);
        return 0;
    }
    if (op == Operation::LIST || op == Operation::LOOKUP || op == Operation::CREATE) {
        if (!S_ISDIR(info.mode_)) {
            return ENOTDIR;
        }
        if (op == Operation::LIST) {
            return List(request, item);
        }
        if (!Valid(input_)) {
            return EINVAL;
        }
        const auto path = Child(item, input_);
        int        fd   = -1;
        if (op == Operation::CREATE) {
            if (request.mode_ < 0 || request.mode_ > 0777 || request.flags_ > 1) {
                return EINVAL;
            }
            if (request.flags_) {
                if (tree_.Mkdir(path, request.mode_) < 0) {
                    return errno;
                }
            } else {
                fd = tree_.Open(path, O_CREAT | O_EXCL | O_RDWR, request.mode_);
                if (fd < 0) {
                    return errno;
                }
            }
            listing_ = 0;
        }
        if ((fd >= 0 ? tree_.Fstat(fd, info) : tree_.Stat(path, info)) < 0) {
            const int error = errno;
            if (fd >= 0) {
                (void)tree_.Close(fd);
            }
            return error;
        }
        const auto child = Identity(info);
        auto&      node  = items_[child];
        node.path_       = path;
        node.parent_     = id;
        if (fd >= 0) {
            node.fd_ = fd;
        }
        Attributes(request, info, child, id);
        return 0;
    }
    if (op != Operation::REMOVE && op != Operation::RENAME) {
        return ENOTSUP;
    }
    const auto source = items_.find(request.parent_);
    const auto names  = std::string_view(input_);
    const auto split  = names.find('\0');
    const auto from   = names.substr(0, split);
    if (id == Message::root_ || source == items_.end() || !Valid(from) ||
        item.parent_ != request.parent_ || Child(source->second, from) != item.path_) {
        return ESTALE;
    }
    if (op == Operation::REMOVE) {
        if (split != names.npos) {
            return EINVAL;
        }
        if ((S_ISDIR(info.mode_) ? tree_.Rmdir(item.path_) : tree_.Unlink(item.path_)) < 0) {
            return errno;
        }
        item.path_.clear();
        listing_ = 0;
        return 0;
    }

    const auto destination = items_.find(request.other_);
    if (destination == items_.end() || split == names.npos || !Valid(names.substr(split + 1))) {
        return EINVAL;
    }
    Version target;
    if (const int error = Describe(request.other_, destination->second, target, true)) {
        return error;
    }
    if (!S_ISDIR(target.mode_)) {
        return ENOTDIR;
    }
    const auto path = Child(destination->second, names.substr(split + 1));
    if (path == item.path_) {
        return 0;
    }
    if (tree_.Stat(path, target) == 0) {
        if (!request.expected_ || request.expected_ != Identity(target)) {
            return EEXIST;
        }
    } else if (errno != ENOENT || request.expected_) {
        return errno == ENOENT ? ESTALE : errno;
    }
    if (tree_.Rename(item.path_, path) < 0) {
        return errno;
    }
    if (auto replaced = items_.find(request.expected_); replaced != items_.end()) {
        replaced->second.path_.clear();
    }
    if (S_ISDIR(info.mode_)) {
        const auto prefix = item.path_ + "/";
        for (auto& [key, node] : items_) {
            if (node.path_.starts_with(prefix)) {
                node.path_.replace(0, item.path_.size(), path);
            }
        }
    }
    item.path_   = path;
    item.parent_ = request.other_;
    listing_     = 0;
    return 0;
}

}

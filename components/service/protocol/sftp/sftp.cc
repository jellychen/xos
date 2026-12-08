/**
 * @file sftp.cc
 * @brief Serves read-only SFTP v3 file attributes and contents.
 */

#include "sftp.h"
#include "../ssh/wire.h"

#include <algorithm>
#include <set>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Normalize a virtual path without consulting the host filesystem.
 * @param path Borrowed client path.
 * @return Absolute normalized path, or empty for an invalid path.
 */
std::string Normalize(std::string_view path) {
    if (path.find('\0') != path.npos || path.size() > 4096) {
        return {};
    }
    std::string result;
    while (!path.empty()) {
        const auto slash = path.find('/');
        const auto name  = path.substr(0, slash);
        if (name == "..") {
            const auto last = result.rfind('/');
            if (last != result.npos) {
                result.resize(last);
            }
        } else if (!name.empty() && name != ".") {
            result.push_back('/');
            result.append(name);
        }
        if (slash == path.npos) {
            break;
        }
        path.remove_prefix(slash + 1);
    }
    return result.empty() ? "/" : result;
}

/**
 * @brief Build an SFTP status reply.
 * @param id Client request identifier.
 * @param status SFTP v3 code.
 * @param message Short diagnostic.
 * @return Owned response payload.
 */
std::string Status(std::uint32_t id, std::uint32_t status, std::string_view message) {
    std::string reply(1, char{101});
    PutSsh32(reply, id);
    PutSsh32(reply, status);
    PutSshString(reply, message);
    PutSshString(reply, {});
    return reply;
}

/**
 * @brief Serialize read-only POSIX-style attributes.
 * @param output Reply data.
 * @param directory Select directory or file.
 * @param size File size in bytes.
 */
void Attributes(std::string& output, bool directory, std::uint64_t size = 0) {
    PutSsh32(output, directory ? 4 : 5);
    if (!directory) {
        PutSsh32(output, static_cast<std::uint32_t>(size >> 32U));
        PutSsh32(output, static_cast<std::uint32_t>(size));
    }
    PutSsh32(output, directory ? 0040555 : 0100444);
}

}  // namespace

/**
 * @brief Consume complete SFTP v3 requests with bounded packet and output sizes.
 * @param input Buffered channel data.
 * @param output Serialized replies.
 * @return True on success or partial input.
 */
bool SftpSession::Process(std::string& input, std::string& output) {
    std::size_t offset = 0;
    while (true) {
        auto          bytes = std::string_view(input).substr(offset);
        std::uint32_t size  = 0;
        if (!ReadSsh32(bytes, size)) {
            break;
        }
        if (size == 0 || size > 65536 || output.size() > 1024 * 1024) {
            return false;
        }
        if (bytes.size() < size) {
            break;
        }
        auto reply = Dispatch(bytes.substr(0, size));
        if (reply.empty()) {
            return false;
        }
        PutSshString(output, reply);
        offset += 4 + size;
    }
    input.erase(0, offset);
    return true;
}

/**
 * @brief Apply one SFTP request against the virtual file map.
 * @param request Complete SFTP packet payload.
 * @return Response bytes or empty for a fatal session framing error.
 */
std::string SftpSession::Dispatch(std::string_view request) {
    const auto command = static_cast<unsigned char>(request.front());
    request.remove_prefix(1);
    std::uint32_t id = 0;
    if (!ReadSsh32(request, id)) {
        return {};
    }
    if (!ready_) {
        if (command != 1 || id < 3) {
            return {};
        }
        ready_ = true;
        std::string version(1, '\x02');
        PutSsh32(version, 3);
        return version;
    }
    std::string_view field;
    if (!ReadSshString(request, field)) {
        return Status(id, 5, "Invalid request");
    }
    const auto directory = [&](const std::string& path) {
        const auto prefix = path == "/" ? path : path + "/";
        return path == "/" || std::ranges::any_of(files_, [&](const auto& file) {
                   return file.first.starts_with(prefix);
               });
    };
    if (command == 4 || command == 5 || command == 8 || command == 12) {
        const auto state = handles_.find(std::string(field));
        if (state == handles_.end()) {
            return Status(id, 4, "Invalid handle");
        }
        const auto& saved = state->second;
        const bool  isDir = saved.front() != 'F';
        const auto  path  = saved.substr(1);
        if (command == 4) {
            handles_.erase(state);
            return Status(id, 0, "Closed");
        }
        if (command == 5 && !isDir) {
            std::uint32_t high = 0;
            std::uint32_t low  = 0;
            std::uint32_t size = 0;
            if (!ReadSsh32(request, high) || !ReadSsh32(request, low) ||
                !ReadSsh32(request, size) || size == 0) {
                return Status(id, 5, "Invalid read");
            }
            const auto  offset = (std::uint64_t{high} << 32U) | low;
            const auto& data   = files_.at(path);
            if (offset >= data.size()) {
                return Status(id, 1, "End of file");
            }
            std::string reply(1, char{103});
            PutSsh32(reply, id);
            PutSshString(
                reply,
                std::string_view(data).substr(
                    static_cast<std::size_t>(offset), std::min(size, 24000U)));
            return reply;
        }
        if (command == 8) {
            std::string reply(1, char{105});
            PutSsh32(reply, id);
            Attributes(reply, isDir, isDir ? 0 : files_.at(path).size());
            return reply;
        }
        if (command == 12 && isDir) {
            if (saved.front() == 'R') {
                return Status(id, 1, "End of directory");
            }
            const auto            prefix = path == "/" ? path : path + "/";
            std::set<std::string> names;
            for (const auto& [name, bytes] : files_) {
                if (name.starts_with(prefix)) {
                    const std::string_view suffix(
                        name.data() + prefix.size(), name.size() - prefix.size());
                    names.emplace(suffix.substr(0, suffix.find('/')));
                    if (names.size() > 256) {
                        return Status(id, 4, "Directory exceeds snapshot limit");
                    }
                }
            }
            state->second.front() = 'R';
            if (names.empty()) {
                return Status(id, 1, "End of directory");
            }
            std::string reply(1, char{104});
            PutSsh32(reply, id);
            PutSsh32(reply, static_cast<std::uint32_t>(names.size()));
            for (const auto& name : names) {
                const auto found = files_.find(prefix + name);
                PutSshString(reply, name);
                PutSshString(reply, name);
                Attributes(
                    reply, found == files_.end(), found == files_.end() ? 0 : found->second.size());
            }
            return reply;
        }
        return Status(id, 4, "Incompatible handle");
    }

    const auto path = Normalize(field);
    if (path.empty()) {
        return Status(id, 5, "Invalid path");
    }
    if (command == 16) {
        std::string reply(1, char{104});
        PutSsh32(reply, id);
        PutSsh32(reply, 1);
        PutSshString(reply, path);
        PutSshString(reply, path);
        PutSsh32(reply, 0);
        return reply;
    }
    if (command == 3 || command == 7 || command == 11 || command == 17) {
        const auto file  = files_.find(path);
        const bool isDir = file == files_.end() && directory(path);
        if (file == files_.end() && !isDir) {
            return Status(id, 2, "No such file");
        }
        if (command == 7 || command == 17) {
            std::string reply(1, char{105});
            PutSsh32(reply, id);
            Attributes(reply, isDir, isDir ? 0 : file->second.size());
            return reply;
        }
        unsigned flags = 0;
        if ((command == 3 && (!ReadSsh32(request, flags) || flags != 1 || isDir)) ||
            (command == 11 && !isDir) || handles_.size() >= 64) {
            return Status(id, 3, "Read-only filesystem or too many handles");
        }
        std::string handle;
        PutSsh32(handle, ++next_handle_);
        handles_.emplace(handle, (isDir ? "D" : "F") + path);
        std::string reply(1, char{102});
        PutSsh32(reply, id);
        PutSshString(reply, handle);
        return reply;
    }
    return Status(id, 8, "Operation unsupported");
}

}  // namespace XOS::Service::Detail

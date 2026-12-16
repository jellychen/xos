/**
 * @file mount.cc
 * @brief macOS local NFSv3 transport over a private Unix-domain stream socket.
 */

#include "nfs.h"
#include "../session.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace XOS::Strata::Platform {

namespace {

/**
 * @brief Read exactly one fragment within the socket timeout.
 * @param fd Accepted local stream.
 * @param output Destination with at least length writable bytes.
 * @param length Bytes remaining in the fragment.
 * @return False at end of stream or on any unrecoverable read error.
 */
bool Receive(int fd, char* output, std::size_t length) {
    while (length) {
        auto n = recv(fd, output, length, 0);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        output += n;
        length -= n;
    }
    return true;
}

/**
 * @brief Process one record, bounding input fragments and reusing I/O storage.
 * @param fd Local client socket.
 * @param service Current procedure dispatcher.
 * @param request Borrowed reassembly buffer.
 * @param reply Borrowed reply buffer.
 * @return False when the connection must be closed.
 */
bool Exchange(int fd, Nfs& service, std::string& request, std::string& reply) {
    request.clear();
    for (unsigned part = 0;; ++part) {
        std::uint32_t header = 0;
        if (part >= 256 || !Receive(fd, reinterpret_cast<char*>(&header), 4)) {
            return false;
        }
        header    = ntohl(header);
        auto size = header & 0x7fffffffU;
        auto pos  = request.size();
        if (size > Nfs::kTransfer + 8192 - pos) {
            return false;
        }
        request.resize(pos + size);
        if (!Receive(fd, request.data() + pos, size)) {
            return false;
        }
        if (header & 0x80000000U) {
            break;
        }
    }
    if (!service.Dispatch(request, reply)) {
        return false;
    }

    /*
     * Send framing and payload together without copying a full read reply.
     */
    auto  size    = htonl(0x80000000U | static_cast<std::uint32_t>(reply.size()));
    iovec parts[] = {
        {       &size,            4},
        {reply.data(), reply.size()}
    };
    for (int index = 0; index < 2;) {
        auto n = writev(fd, parts + index, 2 - index);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        auto sent = static_cast<std::size_t>(n);
        while (index < 2 && sent >= parts[index].iov_len) {
            sent -= parts[index++].iov_len;
        }
        if (sent && index < 2) {
            parts[index].iov_base = static_cast<char*>(parts[index].iov_base) + sent;
            parts[index].iov_len -= sent;
        }
    }
    return true;
}

/**
 * @brief Spawn the system mount helper directly, without network listeners or a shell.
 * @param socket Local filesystem socket for both NFS and MOUNT.
 * @param target Validated absolute mount point.
 * @param hidden Hide the backing volume when the caller publishes a separate folder.
 * @param pid Receives child identifier on success.
 * @return Zero or a POSIX error code.
 */
int Start(const std::string& socket, const std::string& target, bool hidden, pid_t& pid) {
    std::string options =
        "vers=3,proto=ticotsord,locallocks,noquota,nosuid,nodev,rdirplus,"
        "rsize=262144,wsize=262144,retrycnt=1,port=" +
        socket + ",mountport=" + socket;
    if (hidden) {
        options += ",nobrowse";
    }
    char  program[] = "/sbin/mount_nfs";
    char  option[]  = "-o";
    char  source[]  = ":/";
    char* args[]    = {
        program, option, options.data(), source, const_cast<char*>(target.c_str()), nullptr};
    char*             environment[] = {nullptr};
    posix_spawnattr_t attributes;
    int               error = posix_spawnattr_init(&attributes);
    if (!error) {
        error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_CLOEXEC_DEFAULT);
        if (!error) {
            error = posix_spawn(&pid, program, nullptr, &attributes, args, environment);
        }
        posix_spawnattr_destroy(&attributes);
    }
    return error;
}

/**
 * @brief Check the kernel mount table without issuing requests to our own server.
 * @param target Canonical absolute mount directory.
 * @return True for a registered local NFS mount at this directory.
 */
bool Mounted(const std::string& target) {
    struct statfs* list  = nullptr;
    auto           count = getmntinfo_r_np(&list, MNT_NOWAIT);
    bool           found = false;
    for (int i = 0; i < count; ++i) {
        if (target == list[i].f_mntonname && std::strcmp(list[i].f_fstypename, "nfs") == 0) {
            found = true;
            break;
        }
    }
    std::free(list);
    return found;
}

/**
 * @brief Serve the kernel while mount_nfs is starting and until the volume is detached.
 * @param session Driver registration protecting the mount point.
 * @param service Borrowed local server.
 * @param listener Bound private Unix socket.
 * @param target Canonical mount directory.
 * @param pid Child mount helper.
 * @return Zero after detach, otherwise a positive errno.
 */
int Serve(Session& session, Nfs& service, int listener, const std::string& target, pid_t pid) {
    /*
     * One foreground loop serializes the kernel client and its auxiliary MOUNT
     * connections. No per-request thread or allocation is needed for framing.
     */
    std::array<pollfd, 9> sockets{};
    for (auto& item : sockets) {
        item = {-1, POLLIN, 0};
    }
    sockets[0].fd = listener;
    std::string request, reply;
    using Clock  = std::chrono::steady_clock;
    auto started = Clock::now();
    auto checked = started;
    bool mounted = false;
    int  error   = 0;
    for (;;) {
        if (!mounted) {
            int  status = 0;
            auto result = waitpid(pid, &status, WNOHANG);
            if (result == pid) {
                if (!WIFEXITED(status) || WEXITSTATUS(status) || !Mounted(target)) {
                    error = EACCES;
                    break;
                }
                std::lock_guard lock(session.mutex_);
                session.Publish(&service, MountBackend::NFS_V3);
                mounted = true;
            } else if (result < 0 && errno != EINTR) {
                error = errno;
                break;
            } else if (Clock::now() - started > std::chrono::seconds(30)) {
                kill(pid, SIGTERM);
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
                }
                error = ETIMEDOUT;
                break;
            }
        }
        if (mounted && Clock::now() - checked > std::chrono::milliseconds(500)) {
            checked = Clock::now();
            if (!Mounted(target)) {
                break;
            }
        }
        int ready = poll(sockets.data(), sockets.size(), mounted ? 250 : 10);
        if (ready < 0 && errno != EINTR) {
            error = errno;
            break;
        }
        if (ready <= 0) {
            continue;
        }
        if (sockets[0].revents & POLLIN) {
            int   client = accept(listener, nullptr, nullptr);
            uid_t uid    = 0;
            gid_t gid    = 0;
            if (client >= 0 && getpeereid(client, &uid, &gid) == 0 && (uid == geteuid() || !uid)) {
                /*
                 * Reject unrelated peers and prevent stalled or closed clients from
                 * blocking the process indefinitely or raising SIGPIPE.
                 */
                timeval timeout{3, 0};
                int     yes = 1;
                for (std::size_t i = 1; i < sockets.size(); ++i) {
                    if (sockets[i].fd < 0 && fcntl(client, F_SETFD, FD_CLOEXEC) == 0 &&
                        setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes)) == 0 &&
                        setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ==
                            0 &&
                        setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) ==
                            0) {
                        sockets[i] = {client, POLLIN, 0};
                        client     = -1;
                        break;
                    }
                }
            }
            if (client >= 0) {
                close(client);
            }
        }
        for (std::size_t i = 1; i < sockets.size(); ++i) {
            auto& item = sockets[i];
            if (item.fd >= 0 && item.revents && !Exchange(item.fd, service, request, reply)) {
                close(item.fd);
                item.fd = -1;
            }
        }
    }
    for (std::size_t i = 1; i < sockets.size(); ++i) {
        if (sockets[i].fd >= 0) {
            close(sockets[i].fd);
        }
    }
    return error;
}

}

/**
 * @brief Serve NFSv3 over a private Unix-domain endpoint until unmount.
 * @param session Registration held by the calling volume.
 * @param volume Attached filesystem kept alive for the mount.
 * @param target Absolute host path of an empty directory.
 * @return Zero after unmount or minus one with errno set.
 */
int MountNfs(Session& session, MountTree& volume, const std::string& target) {
    std::unique_lock lock(session.mutex_);
    if (session.driver_ || !session.target_.empty()) {
        errno = EBUSY;
        return -1;
    }

    /*
     * The 0700 directory is unique per attempt. There is no TCP or UDP listener,
     * exported backing path, rpcbind registration or persistent helper daemon.
     */
    char directory[] = "/private/tmp/strata-mount-XXXXXXXX";
    if (!mkdtemp(directory)) {
        return -1;
    }
    std::string path = std::string(directory) + "/rpc";
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    address.sun_len    = sizeof(address);
    strlcpy(address.sun_path, path.c_str(), sizeof(address.sun_path));
    int listener = socket(AF_UNIX, SOCK_STREAM, 0);
    int error    = 0;
    if (listener < 0 || fcntl(listener, F_SETFD, FD_CLOEXEC) < 0 ||
        bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0 ||
        listen(listener, 8) < 0) {
        error = errno;
    } else {
        Nfs   service(volume);
        pid_t pid = 0;
        error     = Start(path, target, session.hidden_, pid);
        if (!error) {
            session.target_ = target;
            lock.unlock();
            error = Serve(session, service, listener, target, pid);
            lock.lock();
            session.target_.clear();
            session.driver_ = nullptr;
        }
    }
    if (listener >= 0) {
        close(listener);
    }
    unlink(path.c_str());
    rmdir(directory);
    if (error) {
        errno = error;
        return -1;
    }
    return 0;
}

}

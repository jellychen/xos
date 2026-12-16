/**
 * @file fskit.mm
 * @brief Discover the containing application's native module and serve its mount.
 */

#include "fskit.h"

#include "../session.h"
#include "native/channel.h"
#include "native/endpoint.h"
#include "native/service.h"

#import <Foundation/Foundation.h>

#if __has_include(<FSKit/FSKit.h>)
#import <FSKit/FSKit.h>
#endif

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace XOS::Strata::Platform {
namespace {

/**
 * @brief Start Apple's FSKit mount client without invoking a shell.
 * @param source Generic URL containing only a fresh session UUID.
 * @param target Canonical empty host directory.
 * @param hidden Hide the backing mount from Finder.
 * @param pid Receives the short-lived system helper identifier.
 * @return Zero or a positive POSIX error.
 */
int Start(std::string& source, const std::string& target, bool hidden, pid_t& pid) {
    char  program[] = "/sbin/mount";
    char  native[] = "-F", type[] = "-t", name[] = "strata", flag[] = "-o";
    char  options[]        = "nosuid,nodev";
    char  privateOptions[] = "nosuid,nodev,nobrowse";
    char* args[]           = {
        program,
        native,
        type,
        name,
        flag,
        hidden ? privateOptions : options,
        source.data(),
        const_cast<char*>(target.c_str()),
        nullptr};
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
 * @brief Observe the kernel mount table without issuing I/O to the server itself.
 * @param target Canonical host folder.
 * @param id Receives the current device identity when present.
 * @return True when the exact target is a mount point.
 */
bool Mounted(const std::string& target, fsid_t& id) {
    struct statfs* list  = nullptr;
    const int      count = getmntinfo_r_np(&list, MNT_NOWAIT);
    bool           found = false;
    for (int i = 0; i < count; ++i) {
        if (target == list[i].f_mntonname) {
            id    = list[i].f_fsid;
            found = true;
            break;
        }
    }
    std::free(list);
    return found;
}

/**
 * @brief Pump callbacks while mount is still waiting for extension activation.
 * @param session Registration to publish after successful activation.
 * @param service Single connection borrowing the mounted tree.
 * @param listener Group-local endpoint.
 * @param target Canonical mount point.
 * @param child Mount helper owned and reaped here.
 * @return Zero after ejection or a positive POSIX error.
 */
int Serve(
    Session&           session,
    Native::Service&   service,
    int                listener,
    const std::string& target,
    pid_t              child) {
    using Clock          = std::chrono::steady_clock;
    const auto deadline  = Clock::now() + std::chrono::seconds(30);
    auto       nextCheck = Clock::now();
    fsid_t     mounted{};
    int        client = -1, error = 0;
    bool       published = false, connected = false;
    for (;;) {
        if (!published) {
            int        status = 0;
            const auto result = waitpid(child, &status, WNOHANG);
            if (result == child) {
                child = -1;
                if (!WIFEXITED(status) || WEXITSTATUS(status) || !connected ||
                    !Mounted(target, mounted)) {
                    /*
                     * Only an unavailable module may yield to NFS. Do not hide a
                     * permission error or switch after accepting a single callback.
                     */
                    error =
                        !connected && !Mounted(target, mounted) && !FsKitEnabled() ? ENODEV : EIO;
                    break;
                }
                std::lock_guard lock(session.mutex_);
                session.Publish(&service, MountBackend::FSKIT);
                published = true;
            } else if (result < 0 && errno != EINTR) {
                error = errno;
                child = -1;
                break;
            } else if (Clock::now() >= deadline) {
                error = ETIMEDOUT;
                break;
            }
        }

        if (published && Clock::now() >= nextCheck) {
            fsid_t current{};
            if (!Mounted(target, current) || std::memcmp(&current, &mounted, sizeof(current))) {
                break;
            }
            nextCheck = Clock::now() + std::chrono::milliseconds(250);
        }
        pollfd    socket{client < 0 ? listener : client, POLLIN, 0};
        const int ready = poll(&socket, 1, published ? 200 : 10);
        if (ready < 0 && errno != EINTR) {
            error = errno;
            break;
        }
        if (ready <= 0) {
            continue;
        }
        if (client < 0) {
            client = accept(listener, nullptr, nullptr);
            if (client < 0 && errno == EINTR) {
                continue;
            }
            error = client < 0 ? errno : Native::Configure(client);
            if (error) {
                break;
            }
            continue;
        }
        if (service.Step(client)) {
            fsid_t current{};
            error = published && !Mounted(target, current) ? 0 : EIO;
            break;
        }
        connected = true;
    }
    if (child > 0) {
        kill(child, SIGTERM);
        while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
        }
    }
    if (client >= 0) {
        close(client);
    }
    const int delayed = service.Finish();
    return delayed ? EIO : error;
}

}

/**
 * @brief Require generic URL support and the exact enabled app extension.
 * @return False for command-line clients, missing modules and pre-Tahoe systems.
 */
bool FsKitEnabled() noexcept {
#if __has_include(<FSKit/FSKit.h>)
    if (@available(macOS 26.0, *)) {
        @autoreleasepool {
            NSString* expected =
                [NSBundle.mainBundle objectForInfoDictionaryKey:@"StrataModuleIdentifier"];
            if (![expected isKindOfClass:NSString.class] || !expected.length) {
                return false;
            }
            NSBundle* framework =
                [NSBundle bundleWithPath:@"/System/Library/Frameworks/FSKit.framework"];
            if (![framework load] || !NSClassFromString(@"FSGenericURLResource")) {
                return false;
            }
            Class     type   = NSClassFromString(@"FSClient");
            FSClient* client = [type sharedInstance];
            if (!client) {
                return false;
            }
            /*
             * Keep discovery off the UI thread. ARC retains both values if a
             * reply arrives after the deadline and this attempt has fallen back.
             */
            dispatch_semaphore_t done      = dispatch_semaphore_create(0);
            __block BOOL         available = NO;
            [client fetchInstalledExtensionsWithCompletionHandler:^(
                        NSArray<FSModuleIdentity*>* modules, NSError* error) {
              if (!error) {
                  for (FSModuleIdentity* item in modules) {
                      if (item.enabled && [item.bundleIdentifier isEqualToString:expected]) {
                          available = YES;
                          break;
                      }
                  }
              }
              dispatch_semaphore_signal(done);
            }];
            return dispatch_semaphore_wait(
                       done, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC)) == 0 &&
                   available;
        }
    }
#endif
    return false;
}

/**
 * @brief Bind an exclusive app-group socket and run the system FSKit client.
 * @param session Registration kept alive until the foreground service returns.
 * @param volume Existing mount tree, never reopened in the extension.
 * @param target Validated canonical host path.
 * @return Zero after clean shutdown or minus one with errno set.
 */
int MountFsKit(Session& session, MountTree& volume, const std::string& target) {
    @autoreleasepool {
        std::unique_lock lock(session.mutex_);
        fsid_t           previous{};
        if (session.driver_ || !session.target_.empty() || Mounted(target, previous)) {
            errno = EBUSY;
            return -1;
        }
        NSUUID*     token = NSUUID.UUID;
        sockaddr_un address{};
        if (const int error = Native::Address(token, address)) {
            errno = error;
            return -1;
        }
        const int listener = socket(AF_UNIX, SOCK_STREAM, 0);
        if (listener < 0) {
            return -1;
        }
        if (fcntl(listener, F_SETFD, FD_CLOEXEC) < 0 ||
            bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
            const int error = errno;
            close(listener);
            errno = error;
            return -1;
        }

        int error = 0;
        if (chmod(address.sun_path, 0600) < 0 || listen(listener, 1) < 0) {
            error = errno;
        } else {
            std::string source = "strata://";
            source += token.UUIDString.UTF8String;
            pid_t pid = 0;
            error     = Start(source, target, session.hidden_, pid);
            if (!error) {
                Native::Service service(volume);
                session.target_ = target;
                lock.unlock();
                error = Serve(session, service, listener, target, pid);
                lock.lock();
                session.driver_ = nullptr;
                session.target_.clear();
            }
        }
        close(listener);
        unlink(address.sun_path);
        if (error) {
            errno = error;
            return -1;
        }
        return 0;
    }
}

}

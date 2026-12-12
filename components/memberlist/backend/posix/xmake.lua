local backend = path.directory(os.scriptdir())

target("memberlist")
    on_config(function (target)
        local platform = target:values("memberlist.platform")
        local links = {}
        if platform == "haiku" then
            links = {"network"}
        elseif platform == "solaris" then
            links = {"pthread", "socket", "nsl"}
        elseif platform == "aix" then
            links = {"pthread", "ifaddrs"}
        elseif table.contains({"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "cygwin"}, platform) then
            links = {"pthread"}
        end

        -- Check the target SDK without executing a cross-compiled program. A broken
        -- TCP connection must never terminate the process with SIGPIPE.
        local sockets = target:check_cxxsnippets([[
            #include <sys/socket.h>
            #include <netinet/in.h>
            #include <arpa/inet.h>
            #include <netdb.h>
            #include <fcntl.h>
            #include <poll.h>
            #include <unistd.h>
            #if !defined(MSG_NOSIGNAL) && !defined(SO_NOSIGPIPE)
            #error No per-socket SIGPIPE protection
            #endif
            #if !defined(O_CLOEXEC) || !defined(IPV6_V6ONLY)
            #error Missing descriptor or IPv6 socket options
            #endif
            int main() {
                pollfd fd{socket(AF_INET6, SOCK_STREAM, 0), POLLIN, 0};
                addrinfo* addresses = nullptr;
                int result = getaddrinfo("localhost", nullptr, nullptr, &addresses);
                if (addresses) freeaddrinfo(addresses);
                result += fcntl(fd.fd, F_SETFL, O_NONBLOCK);
                result += poll(&fd, 1, 0);
                return result + close(fd.fd);
            }
        ]], {configs = {syslinks = links}})
        if not sockets then
            target:add("files", path.join(backend, "portable/*.cc"))
            return
        end
        target:add("defines", "XOS_MEMBERLIST_NATIVE")
        target:add("files", path.join(backend, "posix/*.cc"), path.join(backend, "socket-transport.cc"))
        if #links > 0 then
            target:add("syslinks", links, {public = true})
        end
    end)
target_end()

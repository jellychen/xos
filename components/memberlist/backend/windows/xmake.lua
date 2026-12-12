local backend = path.directory(os.scriptdir())

target("memberlist")
    on_config(function (target)
        local links = {"ws2_32", "bcrypt"}
        local sockets = target:check_cxxsnippets([[
            #include <winsock2.h>
            #include <ws2tcpip.h>
            #include <windows.h>
            #include <bcrypt.h>
            int main() {
                WSAPOLLFD fd{};
                unsigned char byte{};
                return WSAPoll(&fd, 1, 0) +
                    BCryptGenRandom(nullptr, &byte, 1, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
            }
        ]], {configs = {syslinks = links}})
        if not sockets then
            target:add("files", path.join(backend, "portable/*.cc"))
            return
        end
        target:add("defines", "XOS_MEMBERLIST_NATIVE", "WIN32_LEAN_AND_MEAN", "NOMINMAX")
        target:add("files", path.join(backend, "windows/*.cc"), path.join(backend, "socket-transport.cc"))
        target:add("syslinks", links, {public = true})
    end)
target_end()

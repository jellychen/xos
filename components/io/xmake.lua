if os.projectdir() == os.scriptdir() then
    set_project("io")
end

option("io_backend")
    set_default("detect")
    set_values("detect", "generic")
    set_showmenu(true)
    set_description("Select automatic I/O detection or a build without native descriptors")
option_end()

local platform = get_config("plat") or os.host()
if is_plat("cross", "wasm", "bsd") then
    platform = get_config("target_os") or platform
end
if is_plat("wasm", "cross") and table.contains(table.wrap(get_config("toolchain")), "wasi") then
    platform = "wasi"
end
platform = platform:lower():gsub("[%s_%-]", "")
local function targets(...)
    return table.contains({...}, platform)
end

local apple = targets("macos", "macosx", "ios", "iphoneos", "ipados", "watchos", "tvos",
    "appletvos", "visionos", "applexros", "xros", "iphonesimulator", "watchsimulator",
    "appletvsimulator", "xrsimulator")
local android = targets("android", "wearos")
local harmony = targets("ohos", "harmony", "harmonyos", "openharmony", "harmonyos/openharmony")
local bsd = targets("bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "dragonflybsd")
local solaris = targets("solaris", "sunos")
local wasm = targets("wasm", "emscripten", "wasi")
local posix = apple or android or harmony or bsd or solaris or
    targets("linux", "aix", "haiku", "cygwin", "msys")
local generic = get_config("io_backend") == "generic" or
    not (posix or wasm or targets("windows", "mingw"))
XOS_IO_WASI = platform == "wasi"

-- Check declarations and linkage against the target SDK without running target code.
if posix and not generic then
    option("xos_io_posix_files")
        set_showmenu(false)
        set_languages("cxx20")
        if platform == "aix" then
            add_defines("_LARGE_FILES", "_THREAD_SAFE")
            add_syslinks("pthreads")
        elseif apple then
            add_syslinks("System")
        elseif android or harmony then
            add_syslinks("c")
        elseif platform == "haiku" then
            add_syslinks("root")
        else
            add_syslinks("pthread")
        end
        if platform == "linux" or android or harmony or solaris then
            add_defines("_FILE_OFFSET_BITS=64")
        end
        if solaris then
            add_defines("_POSIX_PTHREAD_SEMANTICS")
        end
        add_cxxsnippets("descriptors", [[
            #include <fcntl.h>
            #include <pthread.h>
            #include <signal.h>
            #include <sys/stat.h>
            #include <unistd.h>
            int main(int argc, char** argv) {
                if (argc < 2) {
                    return 0;
                }
                sigset_t mask{};
                int signal = 0;
                int result = sigemptyset(&mask);
                result += sigaddset(&mask, SIGPIPE);
                result += pthread_sigmask(SIG_BLOCK, &mask, nullptr);
                result += sigpending(&mask);
                result += sigismember(&mask, SIGPIPE);
                result += sigwait(&mask, &signal);
                struct stat info{};
                int fd = open(argv[1], O_RDONLY);
                result += fstat(fd, &info) + fcntl(fd, F_GETFD);
                result += fcntl(fd, F_SETFD, FD_CLOEXEC) + isatty(fd);
                result += lseek(fd, 0, SEEK_CUR) < 0;
                result += ftruncate(fd, 0);
                char byte{};
                result += read(fd, &byte, 1) < 0;
                result += write(fd, &byte, 1) < 0;
                return result + close(fd);
            }
        ]])
    option_end()
end

target("io")
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(*.h)", {prefixdir = "components/io"})
    add_headerfiles("../../common/types/(result.h)", {prefixdir = "common/types"})
    add_files("*.cc")
    if generic or (posix and not has_config("xos_io_posix_files")) then
        add_defines("NXR_IO_GENERIC", {public = true})
    elseif posix then
        add_options("xos_io_posix_files")
        add_defines("NXR_IO_PROBED_POSIX", {public = true})
        if platform == "aix" then
            add_syslinks("pthreads", {interface = true})
        elseif targets("linux", "cygwin", "msys") or bsd or solaris then
            add_syslinks("pthread", {interface = true})
        end
    end
    if XOS_IO_WASI then
        add_cxxflags("-fno-exceptions")
    elseif is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()

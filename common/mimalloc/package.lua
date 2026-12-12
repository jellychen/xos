package("xos_mimalloc_upstream")
    set_homepage("https://github.com/microsoft/mimalloc")
    set_description("Microsoft mimalloc built for the target platform")
    set_license("MIT")
    set_urls("https://github.com/microsoft/mimalloc/archive/refs/tags/v$(version).tar.gz")
    add_versions("3.7.2", "17dc88504eeb6afd06608fb3ee9ded73e1b482a8a606fbccf195a0fd3200b7eb")
    add_deps("cmake")
    add_configs("override", {description = "Export the standard allocation symbols", default = false,
                             type = "boolean"})
    add_configs("target_system", {description = "Target operating system and runtime family",
                                  default = "Generic", type = "string"})
    add_configs("sdk_variant", {description = "SDK and deployment target used in the package cache",
                                default = "", type = "string"})

    on_load(function (package)
        if package:is_plat("windows") and package:config("shared") then
            package:add("links", "mimalloc.dll")
            package:add("defines", "MI_SHARED_LIB=1")
        else
            package:add("links", "mimalloc")
        end

        local system = package:config("target_system")
        if system == "Windows" and not package:config("shared") then
            package:add("syslinks", "psapi", "shell32", "user32", "advapi32", "bcrypt")
        elseif system == "Linux" then
            package:add("syslinks", "pthread", "rt", "dl")
        elseif system:endswith("BSD") or system == "DragonFly" or system == "AIX" then
            package:add("syslinks", "pthread")
        elseif system == "SunOS" then
            package:add("syslinks", "pthread", "rt")
        elseif system == "Android" then
            package:add("syslinks", "atomic")
        end
    end)

    on_install(function (package)
        local shared = package:config("shared")
        local override = package:config("override")
        local system = package:config("target_system")
        local configs = {
            "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_INSTALL_LIBDIR=lib",
            "-DCMAKE_INSTALL_INCLUDEDIR=include",
            "-DMI_OVERRIDE=" .. (override and "ON" or "OFF"),
            "-DMI_OVERRIDE_CXX=ON",
            "-DMI_OSX_INTERPOSE=ON",
            "-DMI_OSX_ZONE=ON",
            "-DMI_WIN_REDIRECT=" .. (shared and package:is_plat("windows") and "ON" or "OFF"),
            "-DMI_BUILD_SHARED=" .. (shared and "ON" or "OFF"),
            "-DMI_BUILD_STATIC=" .. (shared and "OFF" or "ON"),
            "-DMI_BUILD_OBJECT=OFF",
            "-DMI_BUILD_TESTS=OFF",
            -- Basic statistics remain available without a stack unwinder or libexecinfo.
            "-DMI_PROFILE=OFF",
            "-DMI_INSTALL_TOPLEVEL=ON",
            "-DMI_NO_LIB_SUFFIX=ON",
            "-DMI_OPT_ARCH=OFF"
        }
        if package:is_plat("iphoneos", "watchos", "appletvos", "applexros") then
            -- Use the selected device or simulator SDK, including arm64 simulators.
            local xcode = package:toolchain("xcode")
            table.insert(configs, "-DCMAKE_SYSTEM_NAME=" .. system)
            table.insert(configs, "-DCMAKE_OSX_SYSROOT=" .. xcode:config("xcode_sysroot"))
            table.insert(configs, "-DCMAKE_OSX_DEPLOYMENT_TARGET=" .. xcode:config("target_minver"))
            table.insert(configs, "-DCMAKE_OSX_ARCHITECTURES=" .. package:arch())
        elseif system == "WASI" then
            table.insert(configs, "-DCMAKE_SYSTEM_NAME=WASI")
        elseif system == "OHOS" then
            -- The HDK supplies a Linux-targeting compiler and an OpenHarmony musl sysroot.
            table.insert(configs, "-DCMAKE_SYSTEM_NAME=Linux")
            table.insert(configs, "-DMI_LIBC_MUSL=ON")
        elseif package:is_plat("cross") or
               (package:is_cross() and package:is_plat("bsd", "cygwin", "msys", "haiku", "solaris")) then
            -- CMake platform modules are case sensitive. An unnamed BSD has no BSD.cmake.
            table.insert(configs, "-DCMAKE_SYSTEM_NAME=" .. (system == "BSD" and "Generic" or system))
        end

        if system == "Linux" then
            local musl = package:check_csnippets({libc = [[
                #include <features.h>
                #if defined(__GLIBC__) || defined(__UCLIBC__) || defined(__BIONIC__)
                #error The target headers are not musl
                #endif
            ]]})
            if musl then
                table.insert(configs, "-DMI_LIBC_MUSL=ON")
            end
        elseif system == "AIX" and package:is_arch64() then
            -- AIX 64-bit variable mmap addresses are in 0x0700000000000000..0x07ffffffffffffff.
            table.insert(configs, "-DMI_EXTRA_CPPDEFS=MI_DEFAULT_VIRTUAL_ADDRESS_BITS=59")
        elseif system == "Generic" then
            assert(package:check_csnippets({runtime = [[
                #include <sys/mman.h>
                #include <pthread.h>
                #include <unistd.h>
                #if !defined(MAP_ANONYMOUS) && !defined(MAP_ANON)
                #error No anonymous memory mappings
                #endif
            ]]}), "Generic mimalloc requires a hosted SDK with anonymous mmap and pthreads")
        end
        import("package.tools.cmake").install(package, configs)
    end)

    on_test(function (package)
        assert(package:has_cfuncs("mi_version", {includes = "mimalloc.h"}))
    end)
package_end()

package("xos_link_probe_cares")
    set_homepage("https://c-ares.org/")
    set_description("Asynchronous DNS for Link Probe")
    set_license("MIT")
    set_urls("https://github.com/c-ares/c-ares/archive/refs/tags/v$(version).tar.gz")
    add_versions("1.34.9", "453bab9eb8c2bd4343b527dd97dbd77e1fab6608781dda2dbbfde7e480882c97")
    add_deps("cmake")
    add_defines("CARES_STATICLIB")

    if is_plat("windows", "mingw") then
        add_syslinks("ws2_32", "advapi32", "iphlpapi")
    elseif is_plat("macosx", "iphoneos", "appletvos", "watchos", "applexros", "xros") then
        add_syslinks("resolv")
    elseif is_plat("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
        add_syslinks("pthread")
    end

    on_install(function (package)
        local configs = {
            "-DCARES_STATIC=ON", "-DCARES_SHARED=OFF", "-DCARES_THREADS=ON",
            "-DCARES_BUILD_TOOLS=OFF", "-DCARES_BUILD_TESTS=OFF",
        }
        if package:is_plat("appletvos", "watchos", "applexros", "xros") then
            local systems = {appletvos = "tvOS", watchos = "watchOS", applexros = "visionOS",
                             xros = "visionOS"}
            local xcode = package:toolchain("xcode")
            table.insert(configs, "-DCMAKE_SYSTEM_NAME=" .. systems[package:plat()])
            table.insert(configs, "-DCMAKE_OSX_SYSROOT=" .. xcode:config("xcode_sysroot"))
            table.insert(configs, "-DCMAKE_OSX_DEPLOYMENT_TARGET=" .. xcode:config("target_minver"))
        end
        import("package.tools.cmake").install(package, configs)
    end)

    on_test(function (package)
        assert(package:has_cfuncs("ares_threadsafety", {includes = "ares.h"}))
    end)
package_end()

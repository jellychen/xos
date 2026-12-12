local function cmake_configs(package, configs)
    if package:is_plat("appletvos", "applexros") then
        -- xmake's generic cross configuration selects the iOS CMake platform for these SDKs.
        local xcode = package:toolchain("xcode")
        local system = package:is_plat("appletvos") and "tvOS" or "visionOS"
        table.insert(configs, "-DCMAKE_SYSTEM_NAME=" .. system)
        table.insert(configs, "-DCMAKE_OSX_SYSROOT=" .. xcode:config("xcode_sysroot"))
        table.insert(configs, "-DCMAKE_OSX_DEPLOYMENT_TARGET=" .. xcode:config("target_minver"))
    end
    table.insert(configs, "-DBUILD_SHARED_LIBS=OFF")
    return configs
end

package("xos_store_snappy")
    set_homepage("https://github.com/google/snappy")
    set_description("Snappy compression for the Store LevelDB package")
    set_license("BSD-3-Clause")
    set_urls("https://github.com/google/snappy/archive/refs/tags/$(version).tar.gz")
    add_versions("1.2.2", "90f74bc1fbf78a6c56b3c4a082a05103b3a56bb17bca1a27e052ea11723292dc")
    add_deps("cmake")
    add_links("snappy")

    on_install(function (package)
        io.replace("CMakeLists.txt", "-Werror", "", {plain = true})
        import("package.tools.cmake").install(package,
            cmake_configs(package, {"-DSNAPPY_BUILD_TESTS=OFF", "-DSNAPPY_BUILD_BENCHMARKS=OFF"}))
    end)
package_end()

package("xos_store_leveldb")
    set_homepage("https://github.com/google/leveldb")
    set_description("LevelDB with consistent Snappy support and Unicode paths on Windows")
    set_license("BSD-3-Clause")
    set_urls("https://github.com/google/leveldb/archive/refs/tags/$(version).tar.gz")
    add_versions("1.23", "9a37f8a6174f09bd622bc723b55881dc541cd50747cbd08831c2a82d620f6d76")
    -- Link the selected Snappy package and keep RTTI for EnvWrapper and UBSan.
    add_patches("1.23", path.join(os.scriptdir(), "leveldb-build.patch"),
        "c3902ce83e185bfabff0c546490a4df8eed857ed2d9a752e8399e9c454b6525a")
    if is_plat("windows", "mingw") then
        add_patches("1.23", path.join(os.scriptdir(), "leveldb-windows.patch"),
            "15d92fb821dc9b4dda9503fa3d9e489f069a8b845f9fce8e524c17e386e4309a")
    end
    add_deps("cmake", "xos_store_snappy")
    add_links("leveldb")
    if is_plat("linux", "bsd") then
        add_syslinks("pthread")
    end

    on_install(function (package)
        local snappy = package:dep("xos_store_snappy")
        import("package.tools.cmake").install(package, cmake_configs(package, {
            "-DLEVELDB_BUILD_TESTS=OFF", "-DLEVELDB_BUILD_BENCHMARKS=OFF",
            "-DHAVE_CRC32C=OFF", "-DHAVE_TCMALLOC=OFF",
            "-DSnappy_DIR=" .. path.join(snappy:installdir(), "lib", "cmake", "Snappy"),
        }))
    end)
package_end()

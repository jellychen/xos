includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))

target("env-tests")
    set_kind("binary")
    add_deps("env")
    add_files("env-tests.cc")
    if platform.system == "generic" then
        add_defines("XOS_ENV_TEST_READ_ONLY")
    end
    add_tests("process")
target_end()

target("env-failure-tests")
    set_kind("binary")
    add_files("failure-tests.cc", "../../components/env/env.cc")
    add_tests("status")
target_end()

target("env-read-only-tests")
    set_kind("binary")
    add_includedirs("../..")
    add_defines("XOS_ENV_TEST_READ_ONLY")
    add_files("env-tests.cc", "../../components/env/env.cc",
        "../../components/env/platform/portable/environment.cc")
    add_tests("unsupported")
target_end()

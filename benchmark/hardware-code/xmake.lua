includes("../../common/platform.lua")
local system = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain")).system
target("hardware-code-tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_deps("hardware-code")
    if has_config("hardware_code_only") and XOS_CRYPTO_NATIVE and
        CRYPTO_ALGORITHMS.hash and CRYPTO_ALGORITHMS.signature then
        add_deps("seal")
        add_defines("XOS_TEST_SEAL=1")
    end
    add_files("hardware-code-tests.cc")
    if system ~= "windows" and system ~= "cygwin" then
        add_files("../../components/hardware-code/platform/windows/firmware.cc")
    end
    add_tests("hardware-code")
target_end()

if has_config("hardware_code_only") and XOS_CRYPTO_NATIVE and
    CRYPTO_ALGORITHMS.hash and CRYPTO_ALGORITHMS.signature then
    target("hardware-activation-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("seal")
        add_files("activation-tests.cc", "../../components/hardware-code/enrollment.cc",
            "../../components/hardware-code/portable-digest.cc")
        add_tests("activation")
    target_end()
end

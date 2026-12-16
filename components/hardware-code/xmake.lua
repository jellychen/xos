if os.projectdir() == os.scriptdir() then
    set_project("hardware-code")
end

includes("../../common/platform.lua")
local target_os = (get_config("target_os") or ""):lower()
local abi = xos_common_platform(get_config("plat") or os.host(), target_os,
    get_config("toolchain"))
local platform = abi.system
if platform == "harmony" then
    platform = "harmonyos"
elseif platform == "ios" and target_os == "ipados" then
    platform = "ipados"
elseif platform == "android" and target_os == "wearos" then
    platform = "wearos"
end

if platform == "linux" then
    option("hardware_code_tpm2")
        set_showmenu(true)
        set_description("Enable Linux H2 when TPM2-TSS development libraries are available")
        add_cxxincludes("tss2/tss2_esys.h", "tss2/tss2_tctildr.h")
        add_links("tss2-esys", "tss2-tctildr")
    option_end()
end

target("hardware-code")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("..", {public = true})
    add_headerfiles("hardware-code.h", {prefixdir = "hardware-code"})
    add_files("hardware-code.cc", "identity.cc", "enrollment.cc")
    add_headerfiles("activation.h", {prefixdir = "hardware-code"})
    if abi.apple then
        add_files("platform/macos/device-key.mm")
        add_mxxflags("-fobjc-arc")
        add_frameworks("Security", "Foundation")
    elseif platform == "windows" or platform == "cygwin" then
        add_files("platform/windows/device-key.cc")
        add_syslinks("ncrypt", "bcrypt")
    elseif platform == "linux" and has_config("hardware_code_tpm2") then
        add_files("platform/linux/device-key.cc")
        add_syslinks("tss2-esys", "tss2-tctildr")
        add_defines("XOS_HARDWARE_CODE_LINUX_TPM")
    elseif platform == "android" or platform == "wearos" then
        add_files("platform/android/device-key.cc")
    else
        add_files("platform/portable/device-key.cc")
        add_defines("XOS_HARDWARE_CODE_NO_PROOF")
    end
    if abi.apple then
        add_files("platform/macos/digest.mm")
    elseif XOS_CRYPTO_NATIVE and CRYPTO_ALGORITHMS.hash then
        set_exceptions("cxx")
        add_deps("crypto")
        add_files("digest.cc")
    else
        add_files("portable-digest.cc")
    end
target_end()

includes("platform/" .. platform .. "/xmake.lua")

local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("asm")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
    option_end()
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))

option("asm_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Disable executable memory for restricted environments")
option_end()

option("asm_verify_passes")
    set_default(false)
    set_showmenu(true)
    set_description("Enable intermediate ASM program checks in the randomized benchmark")
option_end()

target("asm")
    set_kind("static")
    if has_config("asm_verify_passes") then
        add_defines("XOS_ASM_VERIFY_PASSES", {public = true})
    end
    add_files("asm.cc", "compile.cc", "compiler.cc", "operation.cc", "translation.cc", "platform.cc", "system-support.cc")
    add_files("opt/*.cc")
    add_includedirs("..", {public = true})
    local system = (get_config("target_os") or ""):lower():gsub("[%s_/%-]", "")
    local variants = {
        wearos = "WEAR_OS", ipados = "IPADOS", openharmony = "OPENHARMONY",
        harmonyos = "HARMONYOS", ohos = "OPENHARMONY", bsd = "BSD"
    }
    if has_config("asm_stub") or platform.system == "generic" then
        add_defines("XOS_ASM_STUB", {public = true})
    elseif variants[system] then
        add_defines("XOS_ASM_" .. variants[system])
    elseif platform.system == "harmony" then
        add_defines("XOS_ASM_HARMONYOS")
    elseif platform.system == "bsd" then
        add_defines("XOS_ASM_BSD")
    end
target_end()

if standalone then
    includes("../../benchmark/asm/xmake.lua")
end

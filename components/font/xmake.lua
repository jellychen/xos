local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("font")
    add_rules("mode.debug", "mode.release")
end

-- The registry's 1.x package predates constrained triangulation.
package("xos_font_clipper2")
    set_homepage("https://github.com/AngusJohnson/Clipper2")
    set_description("Clipper2 polygon union and constrained triangulation for font outlines")
    set_license("BSL-1.0")
    add_urls("https://github.com/AngusJohnson/Clipper2/archive/refs/tags/Clipper2_$(version).tar.gz")
    add_versions("2.0.1", "2a3693aceab4aed3e39b743e038d87701acc53cf05ed7b2013aab3e0aec5287e")
    add_links("clipper2")
    on_install(function (package)
        os.cd("CPP/Clipper2Lib")
        io.writefile("xmake.lua", [[
            add_rules("mode.debug", "mode.release")
            target("clipper2")
                set_kind("static")
                set_languages("cxx17")
                set_exceptions("cxx")
                add_includedirs("include")
                add_headerfiles("include/(clipper2/*.h)")
                add_files("src/*.cpp")
            target_end()
        ]])
        import("package.tools.xmake").install(package)
    end)
package_end()

local stb = get_config("stb_root") or ""
if stb == "" then
    add_requires("stb 2026.03.18")
end
add_requires("xos_font_clipper2 2.0.1")

target("font")
    set_kind("static")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(font.h)", "(pipeline.h)", "(outline.h)", "(point.h)", "(mesh.h)", "(extrusion.h)",
        {prefixdir = "components/font"})
    add_files("*.cc")
    before_build(function (target)
        -- A standalone build writes dependency files directly into this directory.
        os.mkdir(target:dependir())
    end)
    add_packages("xos_font_clipper2")
    if stb == "" then
        add_packages("stb")
    else
        add_sysincludedirs(path.join(stb, "include"))
    end
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/font/xmake.lua")) then
    includes("../../benchmark/font/xmake.lua")
end

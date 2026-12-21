if os.projectdir() == os.scriptdir() then
    set_project("flexbox-layouter")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
end

target("flexbox-layouter")
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    set_languages("cxx20")
    add_includedirs(".", {public = true})
    add_files("yoga/*.cpp", "yoga/**/*.cpp")
    add_headerfiles("(yoga/*.h)", "(yoga/**.h)")
    add_installfiles("yoga/(LICENSE)", {prefixdir = "share/flexbox-layouter/licenses/yoga"})
target_end()

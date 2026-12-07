if os.projectdir() == os.scriptdir() then
    set_project("video_support")
    add_rules("mode.debug", "mode.release")
end

target("video_support")
    set_kind("static")
    set_default(false)
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/video"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
target_end()

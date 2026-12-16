if os.projectdir() == os.scriptdir() then
    set_project("tscc")
end

set_languages("cxx20")

target("tscc")
    set_kind("static")
    set_exceptions("cxx")
    add_includedirs("compiler", {public = true})
    add_files("compiler/**.cc")
    add_headerfiles("compiler/**.h")
target_end()

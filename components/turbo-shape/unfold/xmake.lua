if os.projectdir() == os.scriptdir() then
    set_project("ts-uv-unfold")
    add_rules("mode.debug", "mode.release")
    add_requires("eigen 3.4.0")
    option("turbo_shape_threads")
        set_default(true)
        set_showmenu(true)
        set_description("Allow parallel evaluation in the standalone UV solver")
    option_end()
end

target("ts-uv-unfold")
    set_kind("static")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_packages("eigen")
    if not has_config("turbo_shape_threads") then
        add_defines("TS_SERIAL=1", "EIGEN_DONT_PARALLELIZE=1", {public = true})
    end
    add_includedirs("..", {public = true})
    add_files("*.cc")
target_end()

if os.projectdir() == os.scriptdir() then
    set_project("turbo-shape")
    add_rules("mode.debug", "mode.release")
end

option("turbo_shape_threads")
    set_default(true)
    set_showmenu(true)
    set_description("Run geometry tasks in oneTBB arenas")
option_end()

add_requires("glm 1.0.3", {configs = {header_only = true}})
add_requires("eigen 3.4.0")
add_requires("boost 1.86.0", {configs = {header_only = true, filesystem = false}})
if has_config("turbo_shape_threads") then
    add_requires("tbb 2022.1.0")
end

target("turbo-shape")
    set_kind("static")
    set_languages("cxx20")
    add_packages("glm", "eigen", "boost", {public = true})
    if has_config("turbo_shape_threads") then
        add_packages("tbb", {public = true})
    end
target_end()

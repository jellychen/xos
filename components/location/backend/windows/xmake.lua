target("location")
    add_defines("XOS_LOCATION_WINDOWS", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_files("*.cc")
    add_syslinks("ole32", {public = true})
    if not is_plat("mingw") and get_config("target_os") ~= "mingw" then
        add_syslinks("runtimeobject", {public = true})
    end
target_end()

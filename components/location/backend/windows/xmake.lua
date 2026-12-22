target("location")
    add_defines("XOS_LOCATION_WINDOWS", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_files("*.cc")
    add_syslinks("ole32", {public = true})
    add_cxxflags("/utf-8", {tools = "cl"})
    on_load(function (target)
        -- Older SDK projections include experimental/coroutine even in C++20 builds.
        if target:check_cxxsnippets([[
            #include <winrt/Windows.Foundation.h>
            #include <winrt/Windows.Devices.Geolocation.h>
            int main() {
                winrt::Windows::Devices::Geolocation::Geolocator locator{nullptr};
                auto time = winrt::clock::to_sys(winrt::Windows::Foundation::DateTime{});
                (void)time;
                return locator ? 1 : 0;
            }
        ]], {configs = {languages = "cxx20", syslinks = {"runtimeobject", "ole32"}}}) then
            target:add("defines", "XOS_LOCATION_WINRT")
            target:add("syslinks", "runtimeobject", {public = true})
        end
    end)
target_end()

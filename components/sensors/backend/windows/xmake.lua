target("sensors")
    on_config(function (target)
        local root = path.join(target:scriptdir(), "backend")
        if target:has_tool("cxx", "cl", "clang_cl") and target:check_cxxsnippets([[
            #include <roapi.h>
            #include <winrt/Windows.Devices.Sensors.h>
            #include <winrt/Windows.Foundation.h>
            int main() {
                using namespace winrt::Windows::Devices::Sensors;
                auto device = Accelerometer::GetDefault(AccelerometerReadingType::Gravity);
                return device ? 0 : 1;
            }
        ]], {configs = {syslinks = {"windowsapp", "runtimeobject"}}}) then
            target:add("files", path.join(root, "windows/backend.cc"))
            target:add("defines", "XOS_SENSORS_NATIVE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
            target:add("syslinks", "windowsapp", "runtimeobject", {public = true})
        else
            target:add("files", path.join(root, "portable/backend.cc"))
        end
    end)
target_end()

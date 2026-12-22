target("sensors")
    on_config(function (target)
        local root = path.join(target:scriptdir(), "backend")
        local probe = [[
            #include <roapi.h>
            #include <winrt/Windows.Devices.Sensors.h>
            #include <winrt/Windows.Foundation.h>
            int main() {
                using namespace winrt::Windows::Devices::Sensors;
                auto device = Accelerometer::GetDefault(AccelerometerReadingType::Gravity);
                return device ? 0 : 1;
            }
        ]]
        local function supports_sensors(flags)
            return target:check_cxxsnippets(probe, {configs = {
                languages = "cxx20", cxxflags = flags, syslinks = {"windowsapp", "runtimeobject"}
            }})
        end
        local flags = {}
        local native = target:has_tool("cxx", "cl", "clang_cl") and supports_sensors(flags)
        if not native and target:has_tool("cxx", "cl") then
            -- Older Windows SDKs use <experimental/coroutine> in the WinRT projection.
            flags = {"/await"}
            native = supports_sensors(flags)
        end
        if native then
            target:add("files", path.join(root, "windows/backend.cc"), {cxxflags = flags})
            target:add("defines", "XOS_SENSORS_NATIVE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
            target:add("syslinks", "windowsapp", "runtimeobject", {public = true})
        else
            target:add("files", path.join(root, "portable/backend.cc"))
        end
    end)
target_end()

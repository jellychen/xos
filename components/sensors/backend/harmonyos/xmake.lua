target("sensors")
    on_config(function (target)
        local root = path.join(target:scriptdir(), "backend")
        if target:check_cxxsnippets([[
            #include <sensors/oh_sensor.h>
            int main() {
                uint32_t count = 0;
                return OH_Sensor_GetInfos(nullptr, &count);
            }
        ]], {configs = {syslinks = {"ohsensor"}}}) then
            target:add("defines", "XOS_SENSORS_NATIVE")
            target:add("files", path.join(root, "harmonyos/backend.cc"),
                path.join(root, "sample-queue.cc"))
            target:add("syslinks", "ohsensor", {public = true})
        else
            target:add("files", path.join(root, "portable/backend.cc"))
        end
    end)
target_end()

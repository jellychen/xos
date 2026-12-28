/**
 * @file app.cc
 * @brief Bootstrap Sr3D using the platform preference order and a shared application loop.
 */

#include "components/act/aio/windows.h"
#include "components/res/assets.h"
#include "platform/platform.h"

#include <iostream>

namespace XOS::Sr3d::Detail {
/**
 * @brief Try each supported window device until it presents a real Nerion frame.
 * @return Zero on normal termination and one on startup failure.
 */
int Launch() {
    if (!SetLanguage(GetSystemLanguage())) {
        return 1;
    }

    /*
     * An explicit API disables the component's ANGLE-first default on Windows.
     * Each failed attempt releases its context before the next application is created.
     */
    const auto devices = GraphicsBackends();
    for (auto device : devices) {
        auto app = UI::Application::Create();
        if (!app) {
            return 1;
        }
        auto options = MakeOptions(*app);
        if (device != UI::Win32GpuBackend::NONE) {
            options.win32_gpu_ = device;
        }
        AioWindows session;
        if (session.Run(*app, options)) {
            return 0;
        }
    }
    std::cerr << "No shared GPU device could present the workspace.\n";
    return 1;
}

}

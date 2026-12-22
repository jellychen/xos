/**
 * @file main.cc
 * @brief Runs an application script on the desktop UI thread.
 */

#include "../../../../components/ui/scripter/session.h"
#include "../../../../components/ui/backend/application.h"
#include "../../../../components/ui/view/base/element.h"

#include <iostream>

/**
 * @brief Run the desktop entry point.
 * @param argc Argument count including the executable.
 * @param argv Process arguments borrowed for the duration of main.
 * @return Zero on success, one on a script or host error.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 2) {
            throw std::invalid_argument("Usage: ui_js file.js");
        }

        /*
         * Keep the desktop application alive until the script session has closed its window.
         */
        auto app = XOS::UI::Application::Create();
        if (!app) {
            throw std::runtime_error("Unable to initialize desktop application");
        }

        /*
         * Construct the engine before the session so native callbacks are released first.
         */
        XOS::Interpreter::Interpreter js;
        XOS::UI::Scripter::Session    ui(js, app.get());
        ui.SetResourceDirectory(std::filesystem::absolute(argv[1]).parent_path());
        js.RunFile(argv[1]);
        if (ui.Root() && ui.Root()->GetElementHost()) {
            app->Run();
        }
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}

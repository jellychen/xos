/**
 * @file app.cc
 * @brief Starts one native PocketFolder desktop session.
 */

#include "interaction/main/desktop.h"
#include "biz/license/issuer.h"
#include "biz/settings/files.h"
#include <iostream>

/**
 * @brief Admit one process, load resources and start the native UI event loop.
 * @param argc Number of command-line arguments.
 * @param argv Optional leading profile directory, storage paths and trusted XCOM modules.
 * @return Zero for a normal close or a request forwarded to the running instance.
 */
#ifdef _WIN32
int PocketFolderMain(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
    using namespace XOS;
    using namespace XOS::PocketFolder;
    namespace Shell = XOS::PocketFolder::Platform;
    Shell::Runtime runtime;
    const auto     admission = runtime.Acquire();
    if (admission == Shell::Admission::NOTIFIED) {
        return 0;
    }
    if (admission != Shell::Admission::PRIMARY) {
        return 1;
    }

    // Keep the user-wide instance lock even when previewing a separate first run.
    auto profile = Shell::Profile();
    int  first   = 1;
    if (argc > 1 && std::string_view(argv[1]) == "--profile") {
        if (argc < 3 || !(profile = HostPath(argv[2])).is_absolute()) {
            std::cerr << "PocketFolder requires an absolute directory after --profile.\n";
            return 1;
        }
        first = 3;
    }

    Preferences preferences(profile);
    auto        language = preferences.LanguagePolicy();
    if (language != "zh" && language != "en") {
        language = Shell::Language();
    }
    if (!SetLanguage(language)) {
        std::cerr << "PocketFolder could not load its language files.\n";
        return 1;
    }

    Plugins plugins;
    License license(preferences, kIssuer);
    auto    app = UI::Application::Create();
    if (!app) {
        return 1;
    }
    Desktop desktop(*app, runtime, plugins, license, preferences);
    desktop.Restore();
    for (int index = first; index < argc; ++index) {
        const std::string_view arg = argv[index];
        if (arg == "--plugin") {
            std::string diagnostic;
            if (++index >= argc || !plugins.Load(HostPath(argv[index]), diagnostic)) {
                std::cerr << diagnostic << '\n';
                return 1;
            }
        } else if (!arg.starts_with("-")) {
            std::error_code error;
            const auto      path = std::filesystem::absolute(HostPath(arg), error);
            const auto result    = error ? Status::INVALID_ARGUMENT : desktop.AddDisk(path, false);
            if (result != Status::SUCCESS) {
                desktop.message_ = Explain(result);
            }
        }
    }
    if (!desktop.Start()) {
        return 1;
    }
    Shell::Raise(*desktop.window_);
    app->Run();
    return 0;
}

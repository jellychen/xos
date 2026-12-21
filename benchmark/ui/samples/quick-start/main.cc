#include "profile.h"

#include <cstdio>

int main(int argc, char** argv) {
    namespace UI = XOS::UI::Builder;
    UI::Window window("个人名片", 400, 376);
    bool xml = false, check = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view arg(argv[index]);
        if (arg == "--xml") xml = true;
        else if (arg == "--check") check = true;
        else if (arg == "--cpu") window.Renderer(UI::CPU);
        else {
            std::fprintf(stderr, "Usage: ui_quick_start [--xml] [--cpu] [--check]\n");
            return 1;
        }
    }
    if (xml) window.File(Profile::File(argv[0]));
    else window.Content(Profile::Content());
    window.Action("preview", Profile::Preview);
    if (check) {
        std::string error;
        if (window.Build(error)) return 0;
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    return window.Show();
}

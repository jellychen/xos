/**
 * @file script.cc
 * @brief Runs one trusted Python modeling file in the embedded interpreter.
 */

#include <scripter/scripter.h>

#include <iostream>

/**
 * @brief Registers the enabled kernel components before executing a script.
 * @param argc Program name and one script path.
 * @param argv Native arguments, with the source file at index one.
 * @return Zero on success, one on failure or two for invalid usage.
 */
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Expected one Python script path\n";
        return 2;
    }
    try {
        XOS::Python::Interpreter vm;
        XOS::TS::Scripter::Bind(vm);
        vm.RunFile(argv[1]);
        vm.Import("sys").Get("stdout").CallMethod<void>("flush");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}

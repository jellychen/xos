/**
 * @file replacement.cc
 * @brief Exports a distinct function for the Mach-O replacement regression.
 */

/**
 * @brief Identify the replacement library through its own export.
 * @return Test value unique to the replacement.
 */
extern "C" int DllReplacement() {
    return 97;
}

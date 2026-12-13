/**
 * @file profiles.cc
 * @brief Checks the compiled entry list without a graphics driver.
 */

#include "components/gl-context/context.h"

#include <string_view>

namespace {

using namespace XOS::GL;

/**
 * @brief Symbols that separate query, feedback and fixed-function capabilities.
 */
bool query, indexed, feedback, legacy, images, viewport, sampler, separate, patch, indexedEquation;

/**
 * @brief Supplies a non-null address for constructor tests only.
 */
void Placeholder() {
}

/**
 * @brief Records the entry points requested by the library.
 * @param name Core symbol name.
 * @return A sentinel that must never be called.
 */
Proc Resolve(const char* name) {
    const std::string_view symbol(name);
    query |= symbol == "glGetQueryiv";
    indexed |= symbol == "glGetQueryIndexediv";
    feedback |= symbol == "glBindTransformFeedback";
    legacy |= symbol == "glMatrixMode";
    images |= symbol == "glBindImageTexture";
    viewport |= symbol == "glViewportIndexedfv";
    sampler |= symbol == "glBindSampler";
    separate |= symbol == "glBindVertexBuffer";
    patch |= symbol == "glPatchParameteri";
    indexedEquation |= symbol == "glBlendEquationi";
    return Placeholder;
}

/**
 * @brief Models a loader without query support.
 * @param name Requested symbol.
 * @return Null for glGetQueryiv only.
 */
Proc MissingQuery(const char* name) {
    return std::string_view(name) == "glGetQueryiv" ? nullptr : Placeholder;
}
}

/**
 * @brief Checks the compiled library against the build system's requested version.
 * @return Zero when lookup boundaries and empty snapshot handling match.
 */
int main() {
    constexpr int  kDesktop  = XOS_GL;
    constexpr int  kEmbedded = XOS_GLES;
    constexpr bool kQuery    = kDesktop >= 15 || kEmbedded >= 30;

    Context state(Resolve);
    Context incomplete(MissingQuery);
    Context empty(nullptr);
    if (!state.IsSupported() || state.Restore() || empty.Save() || empty.Restore() ||
        incomplete.IsSupported() == kQuery) {
        return 1;
    }
    return separate != (kDesktop >= 43 || kEmbedded >= 31) ||
           patch != (kDesktop >= 40 || kEmbedded >= 32) || indexedEquation != (kEmbedded >= 32) ||
           query != kQuery || indexed != (kDesktop >= 40) ||
           feedback != (kDesktop >= 40 || kEmbedded >= 30) ||
           legacy != ((kDesktop > 0 && kDesktop <= 30) || kEmbedded == 11) ||
           images != (kDesktop >= 42 || kEmbedded >= 31) || viewport != (kDesktop >= 41) ||
           sampler != (kDesktop >= 33 || kEmbedded >= 30);
}

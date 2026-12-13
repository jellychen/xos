/**
 * @file dispatch.h
 * @brief Typed per-context core entry points.
 */

#ifndef XOS_GL_CONTEXT_DISPATCH_H
#define XOS_GL_CONTEXT_DISPATCH_H

#include "context.h"
#include <xos-gl-profile.h>
#if defined(_WIN32)
#define XOS_GL_CALL __stdcall
#else
#define XOS_GL_CALL
#endif
namespace XOS::GL::Detail {
/**
 * @brief Resolves core functions for the compiled API.
 */
struct Dispatch {
    /**
     * @brief Compares all captured members without inspecting padding.
     * @param other Reference value from the same native context.
     * @return True when the members match.
     */
    bool operator==(const Dispatch& other) const noexcept = default;

    /*
     * Each profile supplies a single list so declarations and lookups cannot diverge.
     */
#define XOS_GL_ENTRY(result, name, parameters) result(XOS_GL_CALL* name##_) parameters {};
#include <xos-gl-entries.inc>
#undef XOS_GL_ENTRY

    /**
     * @brief Resolves only the symbols present in the selected profile.
     * @param resolve Current context symbol lookup.
     * @return False when a required entry is absent.
     */
    bool Initialize(Resolver resolve) {
#define XOS_GL_ENTRY(result, name, parameters)                          \
    name##_ = reinterpret_cast<decltype(name##_)>(resolve("gl" #name)); \
    if (!name##_) {                                                     \
        return false;                                                   \
    }
#include <xos-gl-entries.inc>
#undef XOS_GL_ENTRY
        return true;
    }
};
}

#undef XOS_GL_CALL

#endif

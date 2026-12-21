/**
 * @file api.cc
 * @brief Loads compatible dynamic EGL and GLES driver entry points.
 */

#include "api.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <stdexcept>

namespace XOS::Nerion::Detail {
#if !defined(NXR_RENDER_GLES_EAGL)
namespace {

/**
 * @brief Select the driver-specific EGL loader name.
 * @param directory Directory kind or location to inspect.
 * @return Native EGL shared library path selected for runtime loading.
 */
std::filesystem::path EglLibrary(const std::filesystem::path& directory) {
#if defined(_WIN32)
    return directory / "libEGL.dll";
#elif defined(__APPLE__)
    return directory / "libEGL.dylib";
#else
    return directory / "libEGL.so";
#endif
}

/**
 * @brief Select the GLES dispatch library paired with the EGL loader.
 * @param directory Directory kind or location to inspect.
 * @return Native GLES shared library path selected for runtime loading.
 */
std::filesystem::path GlesLibrary(const std::filesystem::path& directory) {
#if defined(_WIN32)
    return directory / "libGLESv2.dll";
#elif defined(__APPLE__)
    return directory / "libGLESv2.dylib";
#elif defined(__ANDROID__) || defined(NXR_RENDER_PLATFORM_OHOS)
    return directory / (directory.empty() ? "libGLESv3.so" : "libGLESv2.so");
#else
    return directory / "libGLESv2.so";
#endif
}

}  // namespace
#endif

/**
 * @brief Load a library with local symbols and preserve the platform failure diagnostics.
 * @param file File being loaded, parsed or written.
 */
DynamicLibrary::DynamicLibrary(const std::filesystem::path& file) {
#if defined(_WIN32)
    /*
     * An explicit driver directory must also supply dependent DLLs from that same distribution.
     */
    if (file.has_parent_path()) {
        const auto path = std::filesystem::absolute(file);
        handle_         = LoadLibraryExW(
            path.c_str(),
            nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    } else {
        handle_ = LoadLibraryW(file.c_str());
    }
#else
    handle_ = dlopen(file.c_str(), RTLD_LOCAL | RTLD_NOW);
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
    /*
     * A production desktop can have only the SONAME from the runtime package. Keep
     * explicit ANGLE directories paired and never replace them with system libraries.
     */
    if (!handle_ && !file.has_parent_path()) {
        if (file == "libEGL.so") {
            handle_ = dlopen("libEGL.so.1", RTLD_LOCAL | RTLD_NOW);
        } else if (file == "libGLESv2.so") {
            handle_ = dlopen("libGLESv2.so.2", RTLD_LOCAL | RTLD_NOW);
        }
    }
#endif
#endif
    if (!handle_) {
#if defined(_WIN32)
        const auto code = GetLastError();
        throw std::runtime_error(
            "Could not load graphics library " + file.string() + " (Win32 error " +
            std::to_string(code) + ")");
#else
        const char* reason = dlerror();
        throw std::runtime_error(
            "Could not load graphics library " + file.string() + ": " +
            (reason ? reason : "unknown error"));
#endif
    }
}

/**
 * @brief Balance the successful dynamic loader reference.
 */
DynamicLibrary::~DynamicLibrary() {
#if defined(_WIN32)
    FreeLibrary(static_cast<HMODULE>(handle_));
#else
    dlclose(handle_);
#endif
}

/**
 * @brief Find an export in this library without searching other providers.
 * @param name Name of the object looked up by the operation.
 * @return The resolved graphics procedure address or null if unavailable.
 */
void* DynamicLibrary::Symbol(const char* name) const noexcept {
#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle_), name));
#else
    return dlsym(handle_, name);
#endif
}

/**
 * @brief Resolve EGL entry points used to create and bind the physical context.
 * @param binding Shader resource binding to configure.
 * @param directory Directory kind or location to inspect.
 */
GlesApi::GlesApi(GlesBinding binding, const std::filesystem::path& directory) {
#if defined(NXR_RENDER_GLES_EAGL)
    if (binding == GlesBinding::DYNAMIC || !directory.empty()) {
        throw std::invalid_argument("Native iOS GLES uses the linked OpenGLES framework");
    }
    /*
     * Scope optional Ganesh and extension symbols to Apple's provider. Other frameworks
     * in the host process can export the same GL function names.
     */
    Dl_info provider{};
    if (!dladdr(reinterpret_cast<const void*>(&::glGetString), &provider) || !provider.dli_fname) {
        throw std::runtime_error("Could not locate the linked Apple OpenGLES framework");
    }
    gles_ = std::make_unique<DynamicLibrary>(provider.dli_fname);
#else
#if defined(NXR_RENDER_GLES_LINKED)
    if (binding == GlesBinding::LINKED ||
        (binding == GlesBinding::AUTOMATIC && directory.empty())) {
        if (!directory.empty()) {
            throw std::invalid_argument("Linked GLES cannot take a runtime library directory");
        }
#if defined(NXR_RENDER_GLES_LINKED_ANGLE)
        angle_platform_ = true;
#else
        angle_platform_ = false;
#endif
#define NXR_RENDER_LINK_EGL(function, member) member = &::function;
        NXR_RENDER_EGL_FUNCTIONS(NXR_RENDER_LINK_EGL)
#undef NXR_RENDER_LINK_EGL
        return;
    }
#else
    if (binding == GlesBinding::LINKED) {
        throw std::invalid_argument("This build has no linked EGL/GLES provider");
    }
#endif
    angle_platform_ = angle_platform_ || !directory.empty();
    egl_            = std::make_unique<DynamicLibrary>(EglLibrary(directory));
    gles_           = std::make_unique<DynamicLibrary>(GlesLibrary(directory));
#define NXR_RENDER_LOAD_EGL(function, member)                             \
    member = reinterpret_cast<decltype(member)>(egl_->Symbol(#function)); \
    if (!member)                                                          \
        throw std::runtime_error("Missing EGL entry point " #function);
    NXR_RENDER_EGL_FUNCTIONS(NXR_RENDER_LOAD_EGL)
#undef NXR_RENDER_LOAD_EGL
#endif
}

/**
 * @brief Use direct exports first and query extensions through the active driver when necessary.
 */
void GlesApi::LoadGles() {
#if defined(NXR_RENDER_GLES_EAGL)
#define NXR_RENDER_LINK_APPLE(function, member) member = &::function;
    NXR_RENDER_GL_FUNCTIONS(NXR_RENDER_LINK_APPLE)
#undef NXR_RENDER_LINK_APPLE
#else
#if defined(NXR_RENDER_GLES_LINKED)
    if (!gles_) {
#define NXR_RENDER_LINK_GL(function, member) member = &::function;
        NXR_RENDER_GL_FUNCTIONS(NXR_RENDER_LINK_GL)
#undef NXR_RENDER_LINK_GL
        return;
    }
#endif
#define NXR_RENDER_LOAD_GL(function, member)                                           \
    member = reinterpret_cast<decltype(member)>(gles_->Symbol(#function));             \
    if (!member)                                                                       \
        member = reinterpret_cast<decltype(member)>(egl_get_proc_address_(#function)); \
    if (!member)                                                                       \
        throw std::runtime_error("Missing GLES entry point " #function);
    NXR_RENDER_GL_FUNCTIONS(NXR_RENDER_LOAD_GL)
#undef NXR_RENDER_LOAD_GL
#endif
}

/**
 * @brief Keep extension resolution on the provider that owns the active GL objects.
 */
void* GlesApi::Resolve(const char* name) const noexcept {
    if (gles_) {
        if (auto* symbol = gles_->Symbol(name)) {
            return symbol;
        }
    }
#if defined(NXR_RENDER_GLES_EAGL)
    return nullptr;
#else
    return reinterpret_cast<void*>(egl_get_proc_address_(name));
#endif
}

}  // namespace XOS::Nerion::Detail

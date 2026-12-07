/**
 * @file fixture.cc
 * @brief Defines the function, data, and factory exports used by the loader regression test.
 */

#include "fixture-api.h"

#include <new>

#ifdef _WIN32
#define DLL_TEST_EXPORT
#else
#define DLL_TEST_EXPORT __attribute__((visibility("default")))
#endif

namespace {

#ifdef __linux__

/**
 * @brief Borrowed host counter written by the ELF finalizer.
 */
int* unloaded = nullptr;

/**
 * @brief Record that the ELF loader ran the fixture's finalizer.
 */
__attribute__((destructor)) void MarkUnload() {
    if (unloaded) {
        ++*unloaded;
    }
}

#else

/**
 * @brief Global marker written when the fixture's last loader reference is released.
 */
struct UnloadMarker {
    /**
     * @brief Signal unload after any fixture objects have been destroyed.
     */
    ~UnloadMarker() {
        if (value_) {
            ++*value_;
        }
    }

    /**
     * @brief Borrowed counter in the host, or null if unload is not being observed.
     */
    int* value_ = nullptr;
};

/**
 * @brief Static fixture lifetime observer.
 */
UnloadMarker marker;

#endif

/**
 * @brief Borrowed host counter incremented after the plugin object is destroyed.
 */
int* destroyed = nullptr;

/**
 * @brief Concrete implementation of the interface shared with the host.
 */
class Object final : public FixtureObject {
public:

    /**
     * @brief Supply a value from code living inside the dynamically loaded image.
     * @return Value expected by the host.
     */
    int GetValue() const override {
        return 73;
    }
};

}  // namespace

extern "C" {

/**
 * @brief Exported data value used to verify classification.
 */
DLL_TEST_EXPORT int DllValue = 23;

/**
 * @brief Add values through a typed function pointer resolved at runtime.
 * @param left First operand.
 * @param right Second operand.
 * @return Sum of the operands.
 */
DLL_TEST_EXPORT int DllAdd(int left, int right) {
    return left + right;
}

/**
 * @brief Allocate an object inside the fixture.
 * @return Owned object to be released by DllDestroy.
 */
DLL_TEST_EXPORT FixtureObject* DllCreate() {
    return new (std::nothrow) Object;
}

/**
 * @brief Destroy a fixture object in the allocating module and update the host counter.
 * @param object Owned fixture object.
 */
DLL_TEST_EXPORT void DllDestroy(FixtureObject* object) {
    delete object;
    if (destroyed) {
        ++*destroyed;
    }
}

/**
 * @brief Record host counters for the object and image lifetimes.
 * @param object Counter for object destruction.
 * @param image Counter for native unload.
 */
DLL_TEST_EXPORT void DllObserve(int* object, int* image) {
    destroyed = object;
#ifdef __linux__
    unloaded = image;
#else
    marker.value_ = image;
#endif
}

#ifdef _WIN32
/**
 * @brief Entry listed only by ordinal in the fixture definition file.
 * @return Test value for ordinal lookup.
 */
int DllOrdinalOnly() {
    return 17;
}
#endif

#if defined(__linux__) && defined(__GLIBC__)
/**
 * @brief Define the older implementation of DllVersion.
 * @return First version's identifier.
 */
DLL_TEST_EXPORT int DllVersion1() {
    return 1;
}

/**
 * @brief Define the default implementation of DllVersion.
 * @return Second version's identifier.
 */
DLL_TEST_EXPORT int DllVersion2() {
    return 2;
}

__asm__(".symver DllVersion1,DllVersion@DLL_1");
__asm__(".symver DllVersion2,DllVersion@@DLL_2");
#endif

}  // extern "C"

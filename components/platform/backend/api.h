/**
 * @file api.h
 * @brief Marks the portable API exported by the Android shared backend.
 */

#ifndef NXR_PLATFORM_BACKEND_API_H
#define NXR_PLATFORM_BACKEND_API_H

// Android deploys the backend as a shared library. The other targets use static archives.
#if defined(__ANDROID__)
#define NXR_PLATFORM_API __attribute__((visibility("default")))
#else
#define NXR_PLATFORM_API
#endif

#endif  // NXR_PLATFORM_BACKEND_API_H

/**
 * @file pp-visibility.h
 * @brief Platform-dependent visibility for the standalone library and test hooks.
 */

#ifndef GLSL_PP_VISIBILITY_H
#define GLSL_PP_VISIBILITY_H

#ifdef GLSL_IS_SHARED_LIBRARY
#ifdef _WIN32
#ifdef GLSL_EXPORTING
/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define GLSL_EXPORT __declspec(dllexport)
#else
/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define GLSL_EXPORT __declspec(dllimport)
#endif
#elif __GNUC__ >= 4
/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define GLSL_EXPORT __attribute__((visibility("default")))
#endif
#endif

#ifndef GLSL_EXPORT
/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define GLSL_EXPORT
#endif

#ifdef GLSL_TEST_BUILD
/**
 * @brief Exports internal allocator hooks only for test builds.
 */
#define GLSL_EXPORT_FOR_TESTS GLSL_EXPORT
#else
/**
 * @brief Exports internal allocator hooks only for test builds.
 */
#define GLSL_EXPORT_FOR_TESTS
#endif

#endif

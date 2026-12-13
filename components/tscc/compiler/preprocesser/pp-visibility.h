/**
 * @file pp-visibility.h
 * @brief Platform-dependent visibility for the standalone library and test hooks.
 */

#ifndef TSCC_PP_VISIBILITY_H
#define TSCC_PP_VISIBILITY_H

#ifdef TSCC_IS_SHARED_LIBRARY
#ifdef _WIN32
#ifdef TSCC_EXPORTING

/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define TSCC_EXPORT __declspec(dllexport)
#else

/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define TSCC_EXPORT __declspec(dllimport)
#endif
#elif __GNUC__ >= 4

/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define TSCC_EXPORT __attribute__((visibility("default")))
#endif
#endif

#ifndef TSCC_EXPORT

/**
 * @brief Platform shared-library symbol import or export annotation; empty for static builds.
 */
#define TSCC_EXPORT
#endif

#ifdef TSCC_TEST_BUILD

/**
 * @brief Exports internal allocator hooks only for test builds.
 */
#define TSCC_EXPORT_FOR_TESTS TSCC_EXPORT
#else

/**
 * @brief Exports internal allocator hooks only for test builds.
 */
#define TSCC_EXPORT_FOR_TESTS
#endif

#endif

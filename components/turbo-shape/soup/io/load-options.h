/**
 * @file load-options.h
 * @brief Geometry and allocation limits for model loading.
 */

#ifndef TS_SOUP_IO_LOAD_OPTIONS_H
#define TS_SOUP_IO_LOAD_OPTIONS_H

#include <cstddef>

namespace XOS::TS {

/**
 * @brief Bounds the work needed to decode a model and discretize analytic curves.
 */
struct SoupLoadOptions {
    /**
     * @brief Maximum curve sagitta in STEP source units.
     */
    double chord_tolerance_ = 0.05;

    /**
     * @brief Upper bound on the angular step in radians.
     */
    double angular_tolerance_ = 0.17453292519943295;

    /**
     * @brief Per-curve subdivision limit. Exceeding it rejects the file.
     */
    size_t max_segments_ = 65536;

    /**
     * @brief Limits input bytes and the inflated model part in a compressed document.
     */
    size_t max_bytes_ = 1024ull * 1024 * 1024;

    /**
     * @brief Maximum number of vertices and of corner indices in the flattened mesh.
     */
    size_t max_elements_ = 100000000;
};

}

#endif

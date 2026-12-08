/**
 * @file frame-timer.h
 * @brief Optional nonblocking frame timing using the context's EXT_disjoint_timer_query support.
 */

#ifndef NXR_ADAPTER_GLES_FRAME_TIMER_H
#define NXR_ADAPTER_GLES_FRAME_TIMER_H

#include "api.h"
#include "../../gpu-frame-times.h"

#include <GLES2/gl2ext.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Retains a ring of elapsed-time queries on one current GLES context.
 */
class GlesFrameTimer final {
public:

    /**
     * @brief Enable queries only when the active context supports the extension and its functions.
     */
    [[nodiscard]] bool Initialize(const GlesApi& api) {
        const auto* names = reinterpret_cast<const char*>(api.gl_get_string_(GL_EXTENSIONS));
        if (!names) {
            return false;
        }
        const auto extensions = std::string{" "} + names + ' ';
        if (extensions.find(" GL_EXT_disjoint_timer_query ") == std::string::npos) {
            return false;
        }
        const auto resolve  = api.egl_get_proc_address_;
        const auto generate = reinterpret_cast<PFNGLGENQUERIESEXTPROC>(resolve("glGenQueriesEXT"));
        const auto query    = reinterpret_cast<PFNGLGETQUERYIVEXTPROC>(resolve("glGetQueryivEXT"));
        remove_ = reinterpret_cast<PFNGLDELETEQUERIESEXTPROC>(resolve("glDeleteQueriesEXT"));
        begin_  = reinterpret_cast<PFNGLBEGINQUERYEXTPROC>(resolve("glBeginQueryEXT"));
        end_    = reinterpret_cast<PFNGLENDQUERYEXTPROC>(resolve("glEndQueryEXT"));
        available_ =
            reinterpret_cast<PFNGLGETQUERYOBJECTUIVEXTPROC>(resolve("glGetQueryObjectuivEXT"));
        result_ =
            reinterpret_cast<PFNGLGETQUERYOBJECTUI64VEXTPROC>(resolve("glGetQueryObjectui64vEXT"));
        if (!generate || !query || !remove_ || !begin_ || !end_ || !available_ || !result_) {
            return false;
        }
        GLint bits = 0;
        query(GL_TIME_ELAPSED_EXT, GL_QUERY_COUNTER_BITS_EXT, &bits);
        if (bits <= 0) {
            return false;
        }
        generate(static_cast<GLsizei>(queries_.size()), queries_.data());
        return queries_.front() != 0;
    }

    /**
     * @brief Begin a timer if a query slot is available. Never wait for the GPU here.
     */
    [[nodiscard]] bool Begin(const GlesApi& api) {
        if (pending_ == queries_.size()) {
            Collect(api);
        }
        if (pending_ == queries_.size()) {
            return false;
        }
        begin_(GL_TIME_ELAPSED_EXT, queries_[(first_ + pending_) % queries_.size()]);
        return true;
    }

    /**
     * @brief End a begun timer and publish it only when frame encoding succeeded.
     */
    void End(bool succeeded) {
        end_(GL_TIME_ELAPSED_EXT);
        pending_ += succeeded;
    }

    /**
     * @brief Drain ready samples in order and discard timings invalidated by a clock
     * discontinuity.
     */
    [[nodiscard]] std::vector<float> Take(const GlesApi& api) {
        Collect(api);
        return completed_.Take();
    }

    /**
     * @brief Report a single completed operation without attributing an older query to it.
     * @param api Entry points for the owning current context.
     * @return Duration in milliseconds when the latest query is the only pending sample and is ready.
     */
    [[nodiscard]] std::optional<float> TakeSingle(const GlesApi& api) {
        const bool single = pending_ == 1;
        const auto samples = Take(api);
        if (single && pending_ == 0 && samples.size() == 1) {
            return samples.front();
        }
        return std::nullopt;
    }

    /**
     * @brief Delete names before the owning EGL context is released.
     */
    void Release() {
        remove_(static_cast<GLsizei>(queries_.size()), queries_.data());
    }

private:

    /**
     * @brief Poll finished queries without allocating or waiting on the submission path.
     */
    void Collect(const GlesApi& api) {
        if (pending_ == 0) {
            return;
        }
        std::array<GLuint64, 8> durations{};
        std::size_t             count = 0;
        while (pending_ != 0) {
            GLuint ready = GL_FALSE;
            available_(queries_[first_], GL_QUERY_RESULT_AVAILABLE_EXT, &ready);
            if (!ready) {
                break;
            }
            result_(queries_[first_], GL_QUERY_RESULT_EXT, &durations[count++]);
            first_ = (first_ + 1) % queries_.size();
            --pending_;
        }
        GLint disjoint = GL_FALSE;
        api.gl_get_integerv_(GL_GPU_DISJOINT_EXT, &disjoint);
        if (disjoint) {
            pending_ = 0;
            return;
        }
        for (std::size_t index = 0; index < count; ++index) {
            if (durations[index] > 0) {
                completed_.Record(static_cast<float>(durations[index]) / 1'000'000);
            }
        }
    }

    /**
     * @brief Query names scoped to the GLES context that populated the ring.
     */
    std::array<GLuint, 8> queries_{};

    /**
     * @brief Holds recent, validated timing results between application drains.
     */
    GpuFrameTimes completed_;

    /**
     * @brief Index of the oldest pending query.
     */
    std::size_t first_{};

    /**
     * @brief Number of submitted queries whose results have yet to be drained.
     */
    std::size_t pending_{};

    /**
     * @brief Extension entry point for deleting query names.
     */
    PFNGLDELETEQUERIESEXTPROC remove_{};

    /**
     * @brief Extension entry point for starting elapsed-time queries.
     */
    PFNGLBEGINQUERYEXTPROC begin_{};

    /**
     * @brief Extension entry point for ending elapsed-time queries.
     */
    PFNGLENDQUERYEXTPROC end_{};

    /**
     * @brief Extension entry point for checking availability without stalling.
     */
    PFNGLGETQUERYOBJECTUIVEXTPROC available_{};

    /**
     * @brief Extension entry point for retrieving a ready nanosecond duration.
     */
    PFNGLGETQUERYOBJECTUI64VEXTPROC result_{};
};

}  // namespace XOS::Nerion::Detail
#endif

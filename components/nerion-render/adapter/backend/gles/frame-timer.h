/**
 * @file frame-timer.h
 * @brief Optional nonblocking frame timing using the context's EXT_disjoint_timer_query support.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_FRAME_TIMER_H
#define NXR_RENDER_ADAPTER_GLES_FRAME_TIMER_H

#include "api.h"
#include "../../gpu-frame-times.h"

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
        const auto resolve = [&](const char* name) { return api.Resolve(name); };
        const auto generate =
            reinterpret_cast<decltype(&::glGenQueries)>(resolve("glGenQueriesEXT"));
        const auto query = reinterpret_cast<decltype(&::glGetQueryiv)>(resolve("glGetQueryivEXT"));
        remove_ = reinterpret_cast<decltype(&::glDeleteQueries)>(resolve("glDeleteQueriesEXT"));
        begin_  = reinterpret_cast<decltype(&::glBeginQuery)>(resolve("glBeginQueryEXT"));
        end_    = reinterpret_cast<decltype(&::glEndQuery)>(resolve("glEndQueryEXT"));
        available_ =
            reinterpret_cast<decltype(&::glGetQueryObjectuiv)>(resolve("glGetQueryObjectuivEXT"));
        result_ = reinterpret_cast<QueryResult64>(resolve("glGetQueryObjectui64vEXT"));
        if (!generate || !query || !remove_ || !begin_ || !end_ || !available_ || !result_) {
            return false;
        }
        GLint bits = 0;
        query(elapsed_target_, counter_bits_, &bits);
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
        begin_(elapsed_target_, queries_[(first_ + pending_) % queries_.size()]);
        return true;
    }

    /**
     * @brief End a begun timer and publish it only when frame encoding succeeded.
     */
    void End(bool succeeded) {
        end_(elapsed_target_);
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
     * @return Duration in milliseconds when the latest query is the only pending sample and is
     * ready.
     */
    [[nodiscard]] std::optional<float> TakeSingle(const GlesApi& api) {
        const bool single  = pending_ == 1;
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
     * @brief EXT_disjoint_timer_query tokens may be missing from the platform's ES3 headers.
     *        Only use them after checking the extension string and its complete dispatch table.
     */
    static constexpr GLenum elapsed_target_  = 0x88BF;
    static constexpr GLenum counter_bits_    = 0x8864;
    static constexpr GLenum disjoint_status_ = 0x8FBB;

    /**
     * @brief Function ABI of glGetQueryObjectui64vEXT for elapsed GPU nanoseconds.
     */
    using QueryResult64 = void(GL_APIENTRY*)(GLuint, GLenum, GLuint64*);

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
            available_(queries_[first_], GL_QUERY_RESULT_AVAILABLE, &ready);
            if (!ready) {
                break;
            }
            result_(queries_[first_], GL_QUERY_RESULT, &durations[count++]);
            first_ = (first_ + 1) % queries_.size();
            --pending_;
        }
        GLint disjoint = GL_FALSE;
        api.gl_get_integerv_(disjoint_status_, &disjoint);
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
    decltype(&::glDeleteQueries) remove_{};

    /**
     * @brief Extension entry point for starting elapsed-time queries.
     */
    decltype(&::glBeginQuery) begin_{};

    /**
     * @brief Extension entry point for ending elapsed-time queries.
     */
    decltype(&::glEndQuery) end_{};

    /**
     * @brief Extension entry point for checking availability without stalling.
     */
    decltype(&::glGetQueryObjectuiv) available_{};

    /**
     * @brief Extension entry point for retrieving a ready nanosecond duration.
     */
    QueryResult64 result_{};
};

}  // namespace XOS::Nerion::Detail
#endif

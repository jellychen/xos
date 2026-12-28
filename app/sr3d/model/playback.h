/** @file playback.h
 *  @brief Reversible viewport sampling, independent of render and document history.
 */
#ifndef APP_SR3D_MODEL_PLAYBACK_H
#define APP_SR3D_MODEL_PLAYBACK_H
#include "app/sr3d/model/simulation.h"
#include "motion.h"
#include "drop-curve.h"
#include <glm/vec3.hpp>
#include <vector>

namespace XOS::Nerion {
class Object3D;
class PhysicsWorld;
}

namespace XOS::Sr3d::Detail {

/** @brief Cache only animated participants. Authored poses survive scrubbing and project saves. */
class Playback {
public:

    explicit Playback(
        int                       fps,
        Simulation                simulation = {},
        int                       trial      = -1,
        std::shared_ptr<Playback> paused     = {})
        : fps_(
              trial >= 0               ? 120
              : fps == 30 || fps == 60 ? fps
                                       : 24),
          simulation_(simulation),
          trial_(trial),
          paused_(std::move(paused)) {
    }

    ~Playback();
    void Add(
        int                                      index,
        const std::shared_ptr<Nerion::Object3D>& root,
        const Motion&                            motion,
        bool                                     sphere,
        glm::vec3                                center,
        glm::vec3                                size,
        const std::optional<MotionPose>&         launch = {});
    void Seek(int frame, float subframe = 0, float trialWeight = 1);
    /** Fill an uncached seek in bounded slices. Do not publish intermediate poses. */
    float Prepare(int frame, float subframe = 0);
    /** Grow an isolated take without publishing a pose to the viewport. */
    void                            BakeThrough(int index, int end, MotionKeys& capture);
    void                            CopyDrop(DropCurve& curve, int through) const;
    [[nodiscard]] static MotionPose Read(const Nerion::Object3D& root);
    [[nodiscard]] MotionPose        Authored(int index, const Nerion::Object3D& root) const;

    [[nodiscard]] int Rate() const {
        return fps_;
    }

    [[nodiscard]] int Trial() const {
        return trial_;
    }

    /** @brief A drop borrows the paused scene at its current pose and keeps its cached samples. */
    [[nodiscard]] std::shared_ptr<Playback> Resume() {
        return std::move(paused_);
    }

private:

    void Advance(int upper);

    struct Track {
        std::shared_ptr<Nerion::Object3D> root_;
        Motion                            motion_;
        MotionPose                        original_, displayed_;
        glm::vec3                         center_;
        std::shared_ptr<Nerion::Object3D> proxy_;
        std::vector<MotionPose>           cache_;

        const MotionPose& At(size_t i) const {
            return i < cache_.size() ? cache_[i] : cache_.back();
        }
    };

    int                                   fps_;
    Simulation                            simulation_;
    int                                   trial_;
    int                                   simulated_ = 0;
    bool                                  dynamics_  = false;
    std::shared_ptr<Playback>             paused_;
    std::map<int, Track>                  tracks_;
    std::shared_ptr<Nerion::PhysicsWorld> world_;
};
}
#endif

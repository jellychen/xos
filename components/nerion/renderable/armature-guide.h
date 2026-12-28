/**
 * @file armature-guide.h
 * @brief Camera-facing skeletal controls recorded into the normal guide pass.
 */
#ifndef NXR_RENDERABLE_ARMATURE_GUIDE_H
#define NXR_RENDERABLE_ARMATURE_GUIDE_H
#include "bone-control.h"
#include "motion-guide.h"
#include "editor-guide.h"

namespace XOS::Nerion {
class ArmatureGuide final : public EditorGuide {
public:

    std::shared_ptr<const MotionGuide>             motion_;
    std::optional<glm::vec3>                       seed_;
    std::optional<float>                           blend_;
    std::vector<BoneControl>                       bones_;
    glm::mat4                                      world_{1};
    int                                            active_ = -1;
    int                                            axis_   = 0;
    BoneControl::Hit                               hover_;
    BoneControl::Tool                              tool_       = BoneControl::Tool::ROTATE;
    BoneControl::Part                              joint_      = BoneControl::SHAFT;
    int                                            constraint_ = -1;
    bool                                           local_      = false;
    bool                                           stick_      = false;
    bool                                           axes_       = false;
    bool                                           pose_       = false;
    bool                                           painting_   = false;
    std::optional<glm::vec2>                       cursor_;
    std::optional<std::pair<glm::vec2, glm::vec2>> box_;
    float                                          radius_ = 0;
    void Record(const Detail::GuideFrame& frame, float opacity) const override;
};
}
#endif

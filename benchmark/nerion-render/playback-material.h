/**
 * @file playback-material.h
 * @brief Shared runtime graph for browser and native forward tests.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_PLAYBACK_MATERIAL_H
#define NXR_BENCHMARK_NERION_RENDER_PLAYBACK_MATERIAL_H

#include "../../components/nerion-render/shader/shader-graph.h"

namespace XOS::Nerion::Test {

/**
 * @brief Own a live node pool and the links needed to edit it after a draw.
 */
struct PlaybackMaterial {
    /**
     * @brief Retain all leaves and the nested mixtures in one graph.
     */
    ShaderGraph  graph_;
    ShaderNodeId red_   = graph_.DiffuseNode({0.9f, 0.1f, 0.04f});
    ShaderNodeId blue_  = graph_.GlossyNode({0.08f, 0.13f, 0.6f}, 0.63f);
    ShaderNodeId green_ = graph_.PrincipledNode({0.06f, 0.7f, 0.11f}, 0.5f, 0.35f);

    /**
     * @brief Live camera-ray gain, first mixer and published surface root.
     */
    ShaderLink   gain_ = graph_.Multiply(graph_.LightPath(), 0.1f);
    ShaderNodeId mix_  = graph_.MixShader(red_, blue_, gain_);
    ShaderNodeId root_ = graph_.MixShader(mix_, green_, 0.3f);

    /**
     * @brief Connect a world-space gradient to the existing gain after the first draw.
     * @throws std::exception For an invalid graph edit.
     */
    void ConnectSpatial() {
        const auto x        = graph_.SplitXyz(graph_.Geometry().position_)[0];
        const auto gradient = graph_.Sum(1.f, graph_.Multiply(0.25f, x));
        graph_.Connect(graph_.Multiply(gain_, gradient), mix_, "factor");
    }
};

}  // namespace XOS::Nerion::Test

#endif

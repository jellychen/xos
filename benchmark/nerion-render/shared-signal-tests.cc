/**
 * @file shared-signal-tests.cc
 * @brief Validate shared fragment and transport evaluation at selected shading points.
 */

#include "shared-signal-tests.h"
#include "image-programs.h"
#include "../../components/nerion-render/scene/image-sampler.h"
#include "../../components/nerion-render/svm/closure-set.h"
#include "../../components/nerion-render/svm/compiler.h"
#include "../../components/nerion-render/svm/shared-signals.h"
#include "../../components/nerion-render/svm/scalar-math.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <future>
#include <iostream>
#include <latch>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief Exercise the register limit, distinct literals and unsafe dependencies.
 * @throws std::runtime_error If a partial schedule escapes or two different roots alias.
 */
void CheckSignalLimits() {
    using namespace Detail;
    /*
     * Every branch uses the same live input. The final multiply may
     * replace that input, allowing all sixteen outputs to stay resident.
     */
    const auto populate = [](ClosureSet& set, unsigned count, unsigned depth) {
        for (unsigned i = 0; i < count; ++i) {
            SvmCompiler compiler;
            auto        value = compiler.Emit(SvmOp::LIGHT_PATH, float(LightPathState::kRayLength));
            for (unsigned j = 0; j < depth; ++j) {
                value = compiler.Emit(SvmOp::MULTIPLY, value, (float(i) + 1.f) / 32.f);
            }
            auto& leaf     = set.leaves_.emplace_back();
            leaf.material_ = MeshMaterial{MeshStandardMaterial{}};
            leaf.program_  = compiler.Finish(compiler.Terminal({value, value, value}));
            leaf.PrepareForward();
        }
    };
    ClosureSet exact, overflow, tooLong;
    populate(exact, ShaderProgram::kLanes, 1);
    populate(overflow, ShaderProgram::kLanes + 1, 1);
    populate(tooLong, 2, ShaderProgram::kLimit / 2);
    const auto* full = exact.FragmentSignals();
    if (!full || full->code_.size() != ShaderProgram::kLanes + 1 || overflow.FragmentSignals() ||
        tooLong.FragmentSignals() || !exact.PathSignals() ||
        exact.PathSignals()->code_ != full->code_ || overflow.PathSignals() ||
        tooLong.PathSignals()) {
        throw std::runtime_error("Shared register or instruction limit violated");
    }
    std::set<int> used;
    for (const auto& output : full->outputs_) {
        if (output.weight_ < 0 || unsigned(output.weight_) >= ShaderProgram::kLanes ||
            !used.insert(output.weight_).second) {
            throw std::runtime_error("Different literals shared a weight register");
        }
    }
    for (const auto& leaf : overflow.leaves_) {
        if (!leaf.forward_program_ || leaf.ForwardRows().size() != 2) {
            throw std::runtime_error("Register overflow destroyed a fallback program");
        }
    }

    /*
     * Camera specialization may discard a lobe whose original
     * weight is nonzero for indirect rays. Keeping this program
     * separate lets a masked forward leaf skip all of its reads.
     */
    ClosureSet invisible;
    populate(invisible, 3, 1);
    auto& hidden                                = invisible.leaves_.back();
    auto  camera                                = std::make_shared<ViewResponse>();
    camera->terms_[ViewResponse::BASE][0].w     = ViewResponse::kProgram;
    camera->programs_[ViewResponse::BASE]       = hidden.program_;
    hidden.material_.Standard()->view_response_ = camera;
    hidden.program_.reset();
    hidden.weight_ = 0.f;
    hidden.PrepareForward();
    if (invisible.FragmentSignals() || invisible.PathSignals()) {
        throw std::runtime_error("Hoisted a disabled camera branch");
    }

    /*
     * Camera-independent object placeholders cannot be folded before
     * binding. An incidence expression needs the actual leaf normal.
     */
    for (bool object : {false, true}) {
        ClosureSet set;
        populate(set, 2, 1);
        auto&       surface = *set.leaves_[0].material_.Standard();
        SvmCompiler compiler;
        const auto  input    = object ? compiler.Emit(SvmOp::OBJECT_INPUT, float(ObjectField::RED))
                                      : compiler.Emit(SvmOp::INCIDENCE, 1.5f);
        auto        response = std::make_shared<ViewResponse>();
        response->terms_[ViewResponse::BASE][0].w = ViewResponse::kProgram;
        response->programs_[ViewResponse::BASE] =
            compiler.Finish(compiler.Terminal({input, input, input}));
        surface.view_response_ = response;
        if (!object) {
            surface.normal_map_ = SignalImage(false, false);
        }
        set.leaves_[0].PrepareForward();
        if (set.FragmentSignals() || set.PathSignals()) {
            throw std::runtime_error("Shared program ignored a leaf-specific dependency");
        }
    }
}

/**
 * @brief Reuse a schedule across coincident, changing and independent object inputs.
 * @throws std::runtime_error If an input aliases another field, literal or previous draw.
 */
void CheckSignalBindings() {
    using namespace Detail;

    /*
     * Use one repeated RGB terminal and two weight programs. A field
     * can be a literal in the return instruction or an arithmetic input.
     * Named properties follow the fixed scalar table.
     */
    ClosureSet  source;
    SvmCompiler compiler;
    const auto  red    = compiler.Emit(SvmOp::OBJECT_INPUT, float(ObjectField::RED));
    const auto  green  = compiler.Emit(SvmOp::OBJECT_INPUT, float(ObjectField::GREEN));
    const auto  blue   = compiler.Emit(SvmOp::OBJECT_INPUT, float(ObjectField::ATTRIBUTE), 2.f);
    const auto  weight = compiler.Emit(SvmOp::MULTIPLY, red, 0.5f);
    const auto  signal = compiler.Finish(compiler.Terminal({red, green, blue}));
    const auto  scale  = compiler.Finish(compiler.Terminal({weight, weight, weight}));
    for (unsigned i = 0; i < 3; ++i) {
        auto& leaf                                = source.leaves_.emplace_back();
        leaf.material_                            = MeshMaterial{MeshStandardMaterial{}};
        auto response                             = std::make_shared<ViewResponse>();
        response->terms_[ViewResponse::BASE][0].w = ViewResponse::kProgram;
        response->programs_[ViewResponse::BASE]   = signal;
        leaf.material_.Standard()->view_response_ = std::move(response);
        leaf.program_                             = scale;
        leaf.PrepareForward();
    }
    std::vector<glm::vec4> rows{glm::vec4{17.f}};
    if (source.AppendFragmentSignals(rows) || rows.size() != 1) {
        throw std::runtime_error("Published an unbound placement program");
    }
    const SharedSignals* previous = nullptr;
    ClosureSet           first;
    for (unsigned i = 0; i < 120; ++i) {
        /*
         * First all inputs coincide, then each changes independently.
         * Retain that first draw to detect writes into shared storage.
         */
        ObjectValues                        values{};
        std::array<float, kAttributeStride> attributes{};
        const glm::vec3 tint{float(i) / 128.f, float(i % 17) / 32.f, float(i % 29) / 32.f};
        values[ObjectOffset(ObjectField::RED)]   = tint.r;
        values[ObjectOffset(ObjectField::GREEN)] = tint.g;
        attributes[2]                            = tint.b;
        ClosureSet next;
        auto&      draw = i == 0 ? first : next;
        draw.BindFragmentSignals(source, values, attributes);
        draw.BindPathSignals(source, values, attributes);
        rows.resize(1);
        const auto* plan = draw.AppendFragmentSignals(rows);
        if (!plan || (previous && plan != previous) || rows.size() != 5 ||
            rows.front() != glm::vec4{17.f} || plan->outputs_.size() != 3) {
            throw std::runtime_error("Rebuilt or corrupted a placement template");
        }
        previous          = plan;
        const auto* bound = draw.PathSignals();
        if (!bound || !std::ranges::equal(bound->code_, std::span{rows}.subspan(1))) {
            throw std::runtime_error("Path binding changed the live object inputs");
        }

        /*
         * Check actual destination registers after upload, independent
         * of the compiler's patch list and its register numbering.
         */
        std::array<std::optional<float>, ShaderProgram::kLanes> lanes{};
        for (const auto row : std::span{rows}.subspan(1)) {
            const auto flags = unsigned(row.x);
            if ((flags & ((1u << kSvmDestinationShift) - 1)) != unsigned(SvmOp::MULTIPLY)) {
                throw std::runtime_error("Unexpected object binding instruction");
            }
            lanes.at(flags >> kSvmDestinationShift) = row.y * row.z;
        }
        for (const auto& output : plan->outputs_) {
            const auto channels = output.channels_[ViewResponse::BASE];
            if (lanes.at(output.weight_).value() != tint.r * 0.5f ||
                lanes.at(channels.x).value() != tint.r || lanes.at(channels.y).value() != tint.g ||
                lanes.at(channels.z).value() != tint.b) {
                throw std::runtime_error("Object, named attribute or weight binding drifted");
            }
        }
    }
    rows.clear();
    if (first.AppendFragmentSignals(rows) != previous || source.FragmentSignals() ||
        source.PathSignals() || !first.PathSignals() || first.PathSignals()->code_ != rows ||
        std::ranges::any_of(rows, [](glm::vec4 row) { return row.y != 0.f; })) {
        throw std::runtime_error("A placement overwrote an earlier snapshot");
    }
}

/**
 * @brief Execute the shared image graph once and compare every live root with its own program.
 * @param set Original closure order and filtered image views.
 * @param plan Schedule referenced by the forward shaders.
 * @param point Unperturbed fragment with a primary UV.
 * @throws std::exception If any read, write, output binding or evaluated value is invalid.
 */
void CheckPoint(
    const Detail::ClosureSet&    set,
    const Detail::SharedSignals& plan,
    const Detail::ShadingPoint&  point) {
    using namespace Detail;

    /*
     * An empty lane is an error even if its default value would match the
     * reference. Resolve all three sources before allowing an aliased write.
     */
    std::array<std::optional<float>, ShaderProgram::kLanes> lanes{};
    unsigned                                                reads     = 0;
    bool                                                    saturated = false;
    for (auto row : plan.code_) {
        const unsigned flags = unsigned(row.x);
        const auto     op    = SvmOp(flags & kSvmOpMask);
        const auto     dst   = flags >> kSvmDestinationShift;
        for (unsigned i = 0; i < 3; ++i) {
            if (flags & (kSvmFirst << i)) {
                row[i + 1] = lanes.at(unsigned(row[i + 1])).value();
            }
        }
        if ((flags & kSvmOpMask) == SharedSignals::kImageRgba) {
            if (flags & (kSvmFirst | kSvmSaturate)) {
                throw std::runtime_error(
                    "RGBA fetch must preserve an immediate view and raw channels");
            }
            const auto& view  = set.masks_.at(unsigned(row.y));
            const auto  texel = SampleMaterialTexture(*view, {row.z, row.w});
            for (unsigned i = 0; i < 4; ++i) {
                lanes.at(dst + i) = texel[i];
            }
            ++reads;
            continue;
        }
        if (ReadsImageView(flags) || op == SvmOp::RGB) {
            throw std::runtime_error("Unmerged image channel or premature RGB return");
        }
        float value = op == SvmOp::GEOMETRY     ? point.Read(unsigned(row.y), true, unsigned(row.z))
                      : op == SvmOp::LIGHT_PATH ? LightPathState{}.Read(unsigned(row.y), 1.f)
                                                : EvaluateScalarMath(op, row.y, row.z, row.w);
        if (flags & kSvmSaturate) {
            value     = std::clamp(value, 0.f, 1.f);
            saturated = true;
        }
        lanes.at(dst) = value;
    }
    if (reads != 2 || !saturated) {
        throw std::runtime_error("Expected two RGBA fetches and clamped arithmetic");
    }

    /*
     * Inspect final lanes after both lobes have executed. A premature reuse
     * can overwrite a valid earlier result without reading an empty register.
     */
    const auto reference = [&](const ShaderProgram& program) {
        return program.Evaluate(1.f, point.normal_.z, true, {}, {}, {}, point, set.masks_);
    };
    for (unsigned i = 0; i < set.leaves_.size(); ++i) {
        const auto& leaf   = set.leaves_[i];
        const auto& output = plan.outputs_.at(i);
        if (!leaf.forward_program_ ||
            lanes.at(output.weight_).value() != reference(*leaf.forward_program_).x) {
            throw std::runtime_error("Shared branch weight changed");
        }
        /*
         * The forward compiler drops roughness from a pure diffuse lobe.
         * Both the glossy coat and principled substrate retain a live width.
         */
        const auto& surface = *leaf.material_.Standard();
        const auto& camera =
            leaf.forward_response_ ? leaf.forward_response_ : surface.view_response_;
        if (!camera || !camera->programs_[ViewResponse::BASE] ||
            (surface.microfacet_ != MicrofacetModel::DIFFUSE &&
             !camera->programs_[ViewResponse::ROUGHNESS])) {
            throw std::runtime_error("Missing color or width program");
        }
        std::array<glm::vec4, 3 * ViewResponse::COUNT> rows;
        output.Pack(*camera, rows);
        for (unsigned j = 0; j < ViewResponse::COUNT; ++j) {
            const auto& source = camera->programs_[j];
            const auto& term   = camera->terms_[j];
            const auto  header = rows[3 * j];
            if (rows[3 * j + 1] != term[1] || rows[3 * j + 2] != term[2] ||
                (!source && header != term[0])) {
                throw std::runtime_error("Packing changed a channel endpoint or inline response");
            }
            if (source) {
                const glm::uvec3 ids{header};
                const glm::vec3  result{
                    lanes.at(ids.x).value(), lanes.at(ids.y).value(), lanes.at(ids.z).value()};
                if (header.w != SignalOutputs::kShared || result != reference(*source)) {
                    throw std::runtime_error("Shared channel changed in slot " + std::to_string(j));
                }
            }
        }
    }
}

/**
 * @brief Compare retained transport lanes to the original programs for one incoming ray.
 * @param set Material in transport order before fragment specialization.
 * @param plan Linked program and output lanes in the same order.
 * @param point Surface sample with UV and normal.
 * @param path Ray flags and accepted event counters.
 * @param placement Optional object values for the independent reference programs.
 * @throws std::exception If a live root changes value or reads a missing lane.
 */
void CheckPathPoint(
    const Detail::ClosureSet&     set,
    const Detail::SharedSignals&  plan,
    Detail::ShadingPoint          point,
    const Detail::LightPathState& path,
    const Detail::ObjectValues*   placement = nullptr) {
    using namespace Detail;
    point.path_sampling_ = true;
    ShaderProgram::Registers lanes{};
    ShaderProgram::Execute(
        plan.code_, lanes, 2.f, point.normal_.z, true, path, {}, {}, point, set.masks_);
    const auto reference = [&](const ShaderProgram& source) {
        if (placement && source.ObjectFields()) {
            return source.BindObject(*placement, {})
                ->Evaluate(2.f, point.normal_.z, true, path, {}, {}, point, set.masks_);
        }
        return source.Evaluate(2.f, point.normal_.z, true, path, {}, {}, point, set.masks_);
    };
    for (unsigned i = 0; i < set.leaves_.size(); ++i) {
        const auto& leaf   = set.leaves_[i];
        const auto& output = plan.outputs_.at(i);
        if (bool(leaf.program_) != (output.weight_ >= 0) ||
            (leaf.program_ && lanes.at(output.weight_) != reference(*leaf.program_).x)) {
            throw std::runtime_error("Shared path weight changed");
        }
        const auto& response = leaf.material_.Standard()->view_response_;
        if (!response) {
            continue;
        }
        for (unsigned j = 0; j < ViewResponse::COUNT; ++j) {
            if (const auto& source = response->programs_[j]) {
                const auto      ids = output.channels_[j];
                const glm::vec3 rgb{lanes.at(ids.x), lanes.at(ids.y), lanes.at(ids.z)};
                if (rgb != reference(*source)) {
                    throw std::runtime_error("Shared path slot changed " + std::to_string(j));
                }
            }
        }
    }
}

/**
 * @brief Verify packed, fragmented and exhausted lane layouts with changing UV bindings.
 * @param retained Number of results pinned before the final two-channel lookup.
 * @param fragmented Use red and alpha pairs to leave two holes in every group of four.
 * @throws std::exception If a live output changes or a layout violates the register budget.
 */
void CheckImageLanes(unsigned retained, bool fragmented) {
    using namespace Detail;
    ClosureSet  source;
    SvmCompiler compiler;
    source.masks_.push_back(SignalImage(false, true));
    const auto color = [&](SvmValue first, SvmValue second) {
        auto response                             = std::make_shared<ViewResponse>();
        response->terms_[ViewResponse::BASE][0].w = ViewResponse::kProgram;
        response->programs_[ViewResponse::BASE] =
            compiler.Finish(compiler.Terminal({first, second, first}));
        auto& leaf                                = source.leaves_.emplace_back();
        leaf.material_                            = MeshMaterial{MeshStandardMaterial{}};
        leaf.material_.Standard()->view_response_ = std::move(response);
        leaf.PrepareForward();
    };

    /*
     * The dense prefix shares a ray length. The fragmented prefix keeps
     * the two outer channels of each fetch live until the end of the hit.
     */
    if (fragmented) {
        for (unsigned i = 0; i < retained / 2; ++i) {
            const float u     = (float(i) + 0.5f) / 4.f;
            const auto  red   = compiler.Emit(SvmOp::IMAGE_RED, 0.f, u, 0.25f);
            const auto  alpha = compiler.Emit(SvmOp::IMAGE_ALPHA, 0.f, u, 0.25f);
            color(red, alpha);
        }
    } else {
        const auto distance = compiler.Emit(SvmOp::LIGHT_PATH, float(LightPathState::kRayLength));
        for (unsigned i = 0; i < retained; ++i) {
            const auto weight = compiler.Emit(SvmOp::MULTIPLY, distance, float(i + 1) / 32.f);
            auto&      leaf   = source.leaves_.emplace_back();
            leaf.material_    = MeshMaterial{MeshStandardMaterial{}};
            leaf.program_     = compiler.Finish(compiler.Terminal({weight, weight, weight}));
            leaf.PrepareForward();
        }
    }

    /*
     * U dies at the image read. With fourteen pinned values it must
     * survive the first scalar read and can be overwritten by the second.
     * V must be patched twice and the gain must move past the extra row.
     */
    const auto u    = compiler.Emit(SvmOp::GEOMETRY, 25.f);
    const auto v    = compiler.Emit(SvmOp::OBJECT_INPUT, float(ObjectField::RED));
    const auto gain = compiler.Emit(SvmOp::OBJECT_INPUT, float(ObjectField::GREEN));
    const auto red  = compiler.Emit(SvmOp::IMAGE_RED, 0.f, u, v);
    const auto blue = compiler.Emit(SvmOp::IMAGE_BLUE, 0.f, u, v);
    color(red, compiler.Emit(SvmOp::MULTIPLY, blue, gain));
    const auto& program =
        source.leaves_.back().material_.Standard()->view_response_->programs_[ViewResponse::BASE];
    for (const float offset : {0.125f, 0.875f}) {
        ObjectValues values{};
        values[ObjectOffset(ObjectField::RED)]   = offset;
        values[ObjectOffset(ObjectField::GREEN)] = 1.f - offset;
        ClosureSet draw;
        draw.BindFragmentSignals(source, values, {});
        draw.BindPathSignals(source, values, {});
        std::vector<glm::vec4> rows;
        const auto*            fragment = draw.AppendFragmentSignals(rows);
        const auto*            path     = draw.PathSignals();
        if (retained + 2 > ShaderProgram::kLanes) {
            if (fragment || path || !rows.empty()) {
                throw std::runtime_error("Published a partial image schedule");
            }
        } else {
            const bool split = fragmented || retained + 4 > ShaderProgram::kLanes;
            const auto count = [&](SvmOp op) {
                return std::ranges::count_if(rows, [op](glm::vec4 row) {
                    return (unsigned(row.x) & kSvmOpMask) == unsigned(op);
                });
            };
            const unsigned packed = fragmented ? retained / 2 : unsigned(!split);
            if (!fragment || !path || path->code_ != rows || count(SvmOp::IMAGE_RGBA) != packed ||
                count(SvmOp::IMAGE_RED) != int(split) || count(SvmOp::IMAGE_BLUE) != int(split) ||
                fragment->object_inputs_.size() != (split ? 3u : 2u)) {
                throw std::runtime_error("Unexpected channel split or misplaced image input");
            }
        }

        /*
         * Compare both sides of the texture with the independent evaluator.
         * The over-budget case must still sample both original channels.
         */
        for (const float x : {0.375f, 0.875f}) {
            ShadingPoint point;
            point.uv_            = {x, 0.5f};
            point.path_sampling_ = true;
            const auto rgba      = SampleMaterialTexture(*source.masks_.front(), {x, offset}, true);
            const auto result    = program->BindObject(values, {})
                                    ->Evaluate(2.f, 1.f, true, {}, {}, {}, point, source.masks_);
            if (result != glm::vec3{rgba.r, rgba.b * (1.f - offset), rgba.r}) {
                throw std::runtime_error("Independent texture path lost its original UV or gain");
            }
            if (path) {
                CheckPathPoint(source, *path, point, {}, &values);
            }
        }
    }
}

/**
 * @brief Check that scattering channels preserves the strict code-size improvement and limit.
 * @throws std::exception If expansion admits an equal-size or oversized program.
 */
void CheckImageExpansionLimit() {
    using namespace Detail;
    constexpr unsigned kDepth = ShaderProgram::kLimit - ShaderProgram::kLanes;
    for (const auto depth : {0u, kDepth, kDepth + 1}) {
        ClosureSet set;
        set.masks_.push_back(SignalImage(true, false));
        const auto weight = [&](SvmCompiler& compiler, SvmValue value) {
            auto& leaf     = set.leaves_.emplace_back();
            leaf.material_ = MeshMaterial{MeshStandardMaterial{}};
            leaf.program_  = compiler.Finish(compiler.Terminal({value, value, value}));
            leaf.PrepareForward();
        };

        /*
         * Fourteen distinct weights leave room for two scalar reads.
         * Only the long cases repeat a read, making the linked program
         * strictly shorter even after splitting the image instruction.
         */
        SvmCompiler compiler;
        for (unsigned i = 0; i < ShaderProgram::kLanes - 2; ++i) {
            auto value = compiler.Emit(SvmOp::INCIDENCE, 1.1f + float(i) / 32.f);
            if (i == 0) {
                for (unsigned j = 0; j < depth; ++j) {
                    value = compiler.Emit(SvmOp::MULTIPLY, value, 1.001f);
                }
            }
            weight(compiler, value);
        }
        const auto red = compiler.Emit(SvmOp::IMAGE_RED, 0.f, 0.25f, 0.75f);
        weight(compiler, red);
        weight(compiler, compiler.Emit(SvmOp::IMAGE_GREEN, 0.f, 0.25f, 0.75f));
        if (depth) {
            weight(compiler, red);
        }
        const auto* path     = set.PathSignals();
        const auto* fragment = set.FragmentSignals();
        if (depth == kDepth) {
            if (!path || !fragment || path->code_.size() != ShaderProgram::kLimit ||
                path->code_ != fragment->code_) {
                throw std::runtime_error("Rejected a split at the exact instruction limit");
            }
            CheckPathPoint(set, *path, {}, {});
        } else if (path || fragment) {
            throw std::runtime_error("Image expansion exceeded the instruction budget");
        }
    }
}

}

/**
 * @brief Race two readers on freshly published graphs and check their retained results.
 * @param report Optional destination for the verified static counts.
 * @throws std::ios_base::failure On report I/O errors.
 * @throws std::runtime_error On a publication race, unmerged graph or incorrect output.
 */
void CheckSharedSignals(const std::filesystem::path& report) {
    CheckSignalLimits();
    CheckSignalBindings();
    for (unsigned retained = 12; retained <= 15; ++retained) {
        CheckImageLanes(retained, false);
    }
    CheckImageLanes(8, true);
    CheckImageExpansionLimit();
    /*
     * Keep each snapshot alive after discarding its authoring graph.
     * Respect the same filtered material selection as the raster adapters.
     */
    constexpr unsigned                                            kSeeds = 64;
    std::array<std::shared_ptr<const Detail::ClosureSet>, kSeeds> sets, paths;
    for (unsigned seed = 0; seed < sets.size(); ++seed) {
        const auto  material = ImageLitProgram(seed);
        const auto* raster   = material.ForwardGraph();
        const auto* surface  = (raster ? *raster : material).Standard();
        if (!surface || !surface->closures_) {
            throw std::runtime_error("Missing forward closures for seed " + std::to_string(seed));
        }
        sets[seed]  = surface->closures_;
        paths[seed] = material.Standard()->closures_;
    }
    std::latch ready{2};
    const auto acquire = [&] {
        std::array<const Detail::SharedSignals*, 2 * kSeeds> plans{};
        ready.arrive_and_wait();
        for (unsigned i = 0; i < sets.size(); ++i) {
            plans[i]          = sets[i]->FragmentSignals();
            plans[kSeeds + i] = paths[i]->PathSignals();
        }
        return plans;
    };
    auto       worker = std::async(std::launch::async, acquire);
    const auto plans  = acquire();
    if (worker.get() != plans) {
        throw std::runtime_error("Concurrent readers observed different schedules");
    }
    constexpr Detail::ShadingPoint kFront{
        .normal_ = {0, 0, 1},
          .uv_ = {0.125f, 0.625f}
    };
    constexpr Detail::ShadingPoint kTilt{
        .normal_ = {0.8f, 0, 0.6f},
          .uv_ = {0.75f, 0.1875f}
    };
    std::size_t before = 0, after = 0, samples = 0, sharedSamples = 0;
    std::size_t pathBefore = 0, pathAfter = 0, pathReads = 0, pathSharedReads = 0;
    const auto  countImages = [](std::span<const glm::vec4> code) {
        return std::ranges::count_if(
            code, [](glm::vec4 row) { return Detail::ReadsImageView(unsigned(row.x)); });
    };
    const auto count = [&](std::span<const glm::vec4> code) {
        before += code.size();
        samples += countImages(code);
    };
    for (unsigned seed = 0; seed < sets.size(); ++seed) {
        const auto& set  = *sets[seed];
        const auto* plan = plans[seed];
        try {
            if (!plan || set.FragmentSignals() != plan || set.leaves_.size() != 2 ||
                plan->outputs_.size() != set.leaves_.size() ||
                plan->code_.size() > Detail::ShaderProgram::kLimit ||
                set.masks_.size() != (seed & 2u ? 2u : 1u)) {
                throw std::runtime_error("Missing or invalid shared image program");
            }
            CheckPoint(set, *plan, kFront);
            CheckPoint(set, *plan, kTilt);
            after += plan->code_.size();
            sharedSamples += countImages(plan->code_);
            const auto& path   = *paths[seed];
            const auto* linked = plans[kSeeds + seed];
            if (!linked || linked != path.PathSignals() ||
                linked->outputs_.size() != path.leaves_.size() || countImages(linked->code_) != 2) {
                throw std::runtime_error("Invalid shared path program");
            }
            using Ray = Detail::LightPathState;
            for (const auto& ray : {
                     Ray{},
                     Ray{Ray::kReflection | Ray::kGlossy, 0, 1},
                     Ray{Ray::kTransmission | Ray::kSingular, 1, 0, 1}
            }) {
                CheckPathPoint(path, *linked, kFront, ray);
                CheckPathPoint(path, *linked, kTilt, ray);
            }
            pathAfter += linked->code_.size();
            pathSharedReads += countImages(linked->code_);
            const auto countPath = [&](const auto& program) {
                if (program) {
                    pathBefore += program->Rows().size();
                    pathReads += countImages(program->Rows());
                }
            };
            for (const auto& leaf : path.leaves_) {
                countPath(leaf.program_);
                if (const auto& response = leaf.material_.Standard()->view_response_) {
                    for (const auto& program : response->programs_) {
                        countPath(program);
                    }
                }
            }
            for (const auto& leaf : set.leaves_) {
                count(leaf.ForwardRows());
                const auto& camera = leaf.forward_response_
                                         ? leaf.forward_response_
                                         : leaf.material_.Standard()->view_response_;
                for (const auto& program : camera->programs_) {
                    if (program) {
                        count(program->Rows());
                    }
                }
            }
        } catch (const std::exception& error) {
            throw std::runtime_error(
                "Shared image seed " + std::to_string(seed) + " " + error.what());
        }
    }
    std::cout << "Shared signals " << kSeeds << " graphs, rows " << before << " -> " << after
              << ", image instructions " << samples << " -> " << sharedSamples << '\n';
    std::cout << "Path signals " << kSeeds << " graphs, rows " << pathBefore << " -> " << pathAfter
              << ", image instructions " << pathReads << " -> " << pathSharedReads << '\n';
    if (!report.empty()) {
        std::ofstream output;
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output.open(report);
        output << "{\"graphs\":" << kSeeds << ",\"rows\":" << before << ",\"sharedRows\":" << after
               << ",\"reads\":" << samples << ",\"sharedReads\":" << sharedSamples
               << ",\"pathRows\":" << pathBefore << ",\"pathSharedRows\":" << pathAfter
               << ",\"pathReads\":" << pathReads << ",\"pathSharedReads\":" << pathSharedReads
               << "}\n";
        output.close();
    }
}
}

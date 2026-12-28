/**
 * @file trace-cache-tests.cc
 * @brief Exercise document-local GPU tracing caches across edits, cancellation and teardown.
 */

#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/light/directional.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/scene/texture.h"
#include "components/nerion/tracer/trace-cache.h"
#include "components/nerion/tracer/tracer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace XOS::Nerion;
using namespace std::chrono_literals;
using Job = std::pair<TraceStopSource, std::future<TraceResult>>;

/**
 * @brief Fail a regression with an actionable diagnostic.
 * @param condition Required property.
 * @param reason Description of the failed check.
 */
void Require(bool condition, std::string_view reason) {
    if (!condition) {
        throw std::runtime_error(std::string{reason});
    }
}

/**
 * @brief Freeze a scene and deliver a terminal result after the detached worker exits.
 * @param scene Document state at submission.
 * @param camera Current view.
 * @param options Fixed sampling and device settings.
 * @param callbacks Optional preview synchronization, owned by the worker.
 * @return Cancellation handle and terminal future. No callback borrows caller storage.
 */
Job Submit(
    const Scene&        scene,
    const Camera&       camera,
    const TraceOptions& options,
    TraceCallbacks      callbacks = {}) {
    auto done           = std::make_shared<std::promise<TraceResult>>();
    auto result         = done->get_future();
    callbacks.complete_ = [done](TraceResult frame) {
        done->set_value_at_thread_exit(std::move(frame));
    };
    return {Tracer::RenderAsync(scene, camera, options, callbacks), std::move(result)};
}

/**
 * @brief Join the terminal notification with a bound on deadlocked submissions.
 * @param job Submitted trace with exclusive access to its result.
 * @return Terminal result, including cancellation and failure.
 */
TraceResult Finish(Job job) {
    if (job.second.wait_for(15s) != std::future_status::ready) {
        job.first.request_stop();
        throw std::runtime_error("GPU trace stalled while sharing a cache");
    }
    return job.second.get();
}

/**
 * @brief Require a complete raw GPU frame.
 * @param scene Document under test.
 * @param camera Current camera.
 * @param options Sampling, backend and optional document cache.
 * @return Linear pixels and execution metadata.
 */
TraceResult Render(const Scene& scene, const Camera& camera, const TraceOptions& options) {
    auto frame = Finish(Submit(scene, camera, options));
    if (!frame || !frame.gpu_integration_ || frame.denoised_) {
        throw std::runtime_error("Expected raw GPU integration. " + frame.error_);
    }
    Require(
        frame.image_.size_ == options.size_ &&
            frame.linear_pixels_.size() ==
                std::size_t(options.size_.width_) * options.size_.height_,
        "Incomplete GPU image");
    return frame;
}

/**
 * @brief Check all four linear channels before display conversion.
 * @param a Reference frame.
 * @param b Frame rendered after reuse or an edit.
 * @return Largest absolute difference scaled by the local channel magnitude.
 */
float Difference(const TraceResult& a, const TraceResult& b) {
    Require(
        a.backend_ == b.backend_ && a.linear_pixels_.size() == b.linear_pixels_.size(),
        "Cache changed the GPU backend or extent");
    float      peak    = 0;
    const auto compare = [&](float x, float y) {
        Require(std::isfinite(x) && std::isfinite(y), "Nonfinite linear sample");
        peak = std::max(peak, std::abs(x - y) / (1 + std::max(std::abs(x), std::abs(y))));
    };
    for (std::size_t i = 0; i < a.linear_pixels_.size(); ++i) {
        const auto& x = a.linear_pixels_[i];
        const auto& y = b.linear_pixels_[i];
        compare(x.r_, y.r_);
        compare(x.g_, y.g_);
        compare(x.b_, y.b_);
        compare(x.a_, y.a_);
    }
    return peak;
}

/**
 * @brief Compare a cached submission against fresh GPU integration of the same snapshot.
 * @param scene Edited scene.
 * @param camera Current view.
 * @param options Settings with the document cache.
 * @param stage Edit being checked.
 * @return Uncached reference for the next comparison.
 */
TraceResult
CheckFrame(const Scene& scene, const Camera& camera, TraceOptions options, std::string_view stage) {
    const auto cached = Render(scene, camera, options);
    options.cache_.reset();
    auto       reference = Render(scene, camera, options);
    const auto error     = Difference(reference, cached);
    if (error > 2e-4f) {
        std::cerr << stage << " relative error " << error << " in " << cached.linear_pixels_.size()
                  << " pixels" << std::endl;
    }
    Require(error <= 2e-4f, stage);
    return reference;
}

/**
 * @brief Hold a preview while a different snapshot finishes through the same cache handle.
 * @param scene Live scene, safe to edit once the first capture returns.
 * @param camera Current view.
 * @param prop Small mesh moved while the previous snapshot is still active.
 * @param options Device and shared document cache.
 * @param reference Expected frame for the paused worker.
 * @param cancel Cancel the owner after the overlapping job completes.
 * @return Reference frame for the edited scene.
 */
TraceResult CheckOverlap(
    const Scene&        scene,
    const Camera&       camera,
    Mesh&               prop,
    const TraceOptions& options,
    const TraceResult&  reference,
    bool                cancel) {
    auto               ready   = std::make_shared<std::promise<void>>();
    auto               preview = ready->get_future();
    std::promise<void> release;
    TraceCallbacks     callbacks;
    callbacks.progress_ = [ready   = std::move(ready),
                           proceed = release.get_future().share()](const TraceProgress&) {
        ready->set_value();
        proceed.wait_for(20s);
    };
    auto paused                   = options;
    paused.progress_interval_spp_ = 1;
    std::weak_ptr<void> previous  = options.cache_->metal_;
    auto                owner     = Submit(scene, camera, paused, std::move(callbacks));
    Require(
        preview.wait_for(15s) == std::future_status::ready,
        "Missing first sample before cancellation");
    preview.get();
    {
        std::unique_lock lock{options.cache_->mutex_, std::try_to_lock};
        Require(!lock.owns_lock(), "First job did not acquire the document cache");
    }

    /*
     * The second job must bypass the busy cache. It has to finish while the
     * first worker still holds its lease, and see the edited geometry.
     */
    prop.position_.x_ = prop.position_.x_ > .7f ? .45f : .82f;
    auto other        = CheckFrame(scene, camera, options, "Concurrent snapshot mismatch");
    Require(Difference(reference, other) > 1e-3f, "Concurrent edit was invisible");
    if (cancel) {
        Require(owner.first.request_stop(), "First cancellation request was lost");
    }
    release.set_value();
    const auto first = Finish(std::move(owner));
    if (!cancel) {
        Require(
            first && first.gpu_integration_ && Difference(reference, first) <= 2e-4f,
            "Concurrent edit contaminated the paused snapshot");
        return other;
    }
    Require(
        first.cancelled_ && first.error_code_ == TraceError::NONE && first.linear_pixels_.empty() &&
            first.image_.pixels_.empty(),
        "Cancelled owner returned a partial frame");
    if (options.retain_geometry_on_cancel_) {
        Require((!previous.expired() && previous.lock() == options.cache_->metal_) ||
                    !options.cache_->nodes_.empty(),
                "Interactive cancellation discarded completed acceleration data");
    } else {
        Require(
            previous.expired() && !options.cache_->metal_ && options.cache_->metal_bytes_ == 0 &&
                options.cache_->dirty_.empty() && options.cache_->nodes_.empty(),
            "Cancelled owner retained unpublished acceleration buffers");
    }
    Require(
        Difference(other, Render(scene, camera, options)) <= 2e-4f,
        "Restart after cancellation reused stale geometry");
    return other;
}

/**
 * @brief Verify that fast feedback with a long cadence neither repeats nor discards a sample.
 * @param scene Source scene with lighting and textures.
 * @param camera Current view.
 * @param options GPU and document lease.
 */
void CheckPreview(const Scene& scene, const Camera& camera, TraceOptions options) {
    options.samples_per_pixel_     = 12;
    options.progress_interval_spp_ = 4;
    const auto uninterrupted       = Render(scene, camera, options);
    options.preview_first_sample_  = true;
    auto           steps           = std::make_shared<std::vector<unsigned>>();
    TraceCallbacks callbacks;
    auto           filters = std::make_shared<std::vector<unsigned>>();
    callbacks.denoising_   = [filters](unsigned samples) { filters->push_back(samples); };
    callbacks.progress_    = [steps](const TraceProgress& progress) {
        if (!progress.image_.pixels_.empty()) {
            steps->push_back(progress.completed_samples_);
        }
    };
    const auto progressive = Finish(Submit(scene, camera, options, callbacks));
    Require(filters->empty(), "Raw preview requested a filter notification");
    Require(*steps == std::vector<unsigned>{1, 4, 8}, "Incorrect first-sample preview schedule");
    Require(
        progressive && Difference(progressive, uninterrupted) <= 2e-4f,
        "First preview changed the final accumulation");

    // A single-sample job skips intermediate previews, but still enters the filter stage.
    steps->clear();
    options.samples_per_pixel_ = 1;
    options.denoise_           = true;
    const auto filtered        = Finish(Submit(scene, camera, options, std::move(callbacks)));
    Require(
        filtered && steps->empty() && *filters == std::vector<unsigned>{1},
        "Filter notification did not match the completed sample count");
}

/**
 * @brief Exercise reuse and refit with the smaller mesh below the rebuild threshold.
 * @param options Document cache and fixed GPU settings.
 * @param camera Borrowed camera for the document.
 */
void CheckDocument(const TraceOptions& options, OrthographicCamera& camera) {
    std::weak_ptr<const Geometry>   geometry;
    std::weak_ptr<const Texture>    texture;
    std::weak_ptr<DirectionalLight> light;
    std::weak_ptr<Mesh>             mesh;
    {
        Scene      scene;
        const auto lamp = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3);
        lamp->position_.Set(-1, 2, 3);
        light = lamp;
        MeshStandardMaterial material;
        material.roughness_ = .68f;
        material.map_       = std::make_shared<Texture>(Image{
                  {1, 1},
                  {217, 100, 39, 255}
        });
        texture             = material.map_;
        const auto base     = scene.CreateChild<Mesh>(Geometry::Sphere(.73f, 32, 16), material);
        base->position_.x_  = -.55f;
        geometry            = base->GetGeometry();
        mesh                = base;
        const auto prop     = scene.CreateChild<Mesh>(Geometry::Sphere(.31f, 10, 6), material);
        prop->position_.Set(.82f, -.3f, 0);

        auto reference = CheckFrame(scene, camera, options, "Initial cache population mismatch");
        CheckPreview(scene, camera, options);
        std::weak_ptr<void> native = options.cache_->metal_;
        if (reference.backend_ == TraceBackend::METAL_RAY_TRACING) {
            Require(
                !native.expired() && options.cache_->metal_bytes_ > 0,
                "Native cache was never populated");
        }
        Require(
            Difference(reference, Render(scene, camera, options)) <= 2e-4f,
            "Unchanged snapshot mismatch");

        /*
         * Require each edit to affect the reference, so a missing or off-screen
         * object cannot make a stale cache appear correct.
         */
        const auto changed = [&](std::string_view stage) {
            auto next = CheckFrame(scene, camera, options, stage);
            Require(Difference(reference, next) > 1e-3f, "Scene edit was invisible");
            reference = std::move(next);
        };
        lamp->intensity_ = 1.7f;
        changed("New lighting was ignored");
        prop->GetMaterial().color_ = {.09f, .8f, .23f, 1};
        changed("New material was ignored");
        prop->GetMaterial().map_ = std::make_shared<Texture>(Image{
            {1, 1},
            {40, 245, 206, 255}
        });
        changed("Replacement texture was ignored");
        camera.position_.x_ = .09f;
        changed("New view was ignored");
        prop->position_.y_ = .32f;
        changed("Moved mesh refit mismatch");
        Require(!options.cache_->dirty_.empty(), "Local motion rebuilt all geometry");
        std::weak_ptr<const Geometry> original = prop->GetGeometry();
        prop->SetGeometry(Geometry::Sphere(.2f, 10, 6));
        Require(original.expired(), "Cache retained replaced geometry");
        changed("Replacement mesh refit mismatch");
        Require(!options.cache_->dirty_.empty(), "Local replacement rebuilt all geometry");
        if (reference.backend_ == TraceBackend::METAL_RAY_TRACING) {
            Require(!native.expired(), "Small edits discarded the native acceleration structure");
        }
        /*
         * Keep the source object and element counts fixed. Each published revision must
         * invalidate the previous packet, including undo back to the original positions.
         */
        const auto editable = prop->GetGeometry();
        auto       vertices = editable->EditVertices();
        const auto tip      = std::ranges::max_element(
                             vertices,
                             {},
                             [](const auto& vertex) {
                                 return vertex.position_.z_ + .1f * vertex.position_.x_;
                             }) -
                         vertices.begin();
        const auto originalPoint = vertices[tip].position_;
        vertices[tip].position_.x_ -= .46f;
        editable->MarkNeedsUpdate();
        changed("Published vertex edit was ignored");
        editable->EditVertices()[tip].position_ = originalPoint;
        editable->MarkNeedsUpdate();
        changed("Undo of vertex edit was ignored");
        const auto                 source = editable->Indices();
        std::vector<std::uint32_t> indices(source.begin(), source.end());
        const auto                 restored = indices;
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            std::swap(indices[i], indices[i + 1]);
        }
        editable->SetIndices(indices);
        changed("Published index change was ignored");
        editable->SetIndices(restored);
        changed("Restored index stream was ignored");
        prop->visible_ = false;
        changed("Hidden object was retained");
        prop->visible_ = true;
        changed("Restored object was not rendered");
        auto added = scene.CreateChild<Mesh>(Geometry::Sphere(.24f, 12, 6), material);
        added->position_.Set(.62f, -.42f, 0);
        changed("Insertion did not invalidate the previous layout");
        added->Remove();
        added.reset();
        changed("Removal kept an obsolete draw");
        prop->SetGeometry(Geometry::Sphere(.26f, 17, 9));
        prop->position_.x_         = .58f;
        lamp->intensity_           = 2.2f;
        camera.position_.y_        = -.14f;
        prop->GetMaterial().color_ = {.97f, .4f, .02f, 1};
        changed("Simultaneous topology, pose, material, light and camera edits diverged");
        for (int i = 0; i < 18; ++i) {
            prop->position_.y_ += i % 2 ? -.23f : .23f;
            changed("Refit series crossed the rebuild threshold with stale data");
            Require(
                options.cache_->dirty_.empty() == (i == 16),
                "Refit budget did not reset after the periodic rebuild");
        }
        reference = CheckOverlap(scene, camera, *prop, options, reference, false);
        reference = CheckOverlap(scene, camera, *prop, options, reference, true);
        auto interactive = options;
        interactive.retain_geometry_on_cancel_ = true;
        CheckOverlap(scene, camera, *prop, interactive, reference, true);
    }
    Require(
        geometry.expired() && texture.expired() && light.expired() && mesh.expired(),
        "Idle cache retained source resources");
}

/**
 * @brief Alternate scenes through a single handle and drop its last owning reference.
 * @param backend GPU selection for the entire iteration.
 */
void CheckLifetime(TraceBackend backend) {
    TraceOptions options;
    options.size_                    = {48, 32};
    options.samples_per_pixel_       = 2;
    options.max_bounces_             = 1;
    options.require_gpu_integration_ = true;
    options.backend_                 = backend;
    options.cache_                   = Tracer::CreateCache();
    Require(bool(options.cache_), "Path tracing cache is unavailable");
    std::weak_ptr<TraceCache> cache = options.cache_;
    OrthographicCamera        camera{-1.5f, 1.5f, 1, -1};
    camera.position_.z_ = 5;
    CheckDocument(options, camera);
    std::weak_ptr<void> prior = options.cache_->metal_;
    Scene               replacement;
    replacement.CreateChild<Mesh>(Geometry::Plane(1, 1), MeshBasicMaterial{});
    const auto frame = CheckFrame(replacement, camera, options, "Different scene reused old mesh");
    Require(prior.expired(), "Previous scene's native acceleration was retained");
    std::weak_ptr<void> last    = options.cache_->metal_;
    auto                pending = Submit(replacement, camera, options);
    options.cache_.reset();
    const auto final = Finish(std::move(pending));
    Require(
        final && final.gpu_integration_ && Difference(frame, final) <= 2e-4f,
        "Dropping the document handle corrupted an in-flight result");
    Require(cache.expired() && last.expired(), "Finished job retained the document cache");
}

/**
 * @brief Replay reproducible mixtures of edits, including identical frames and shared geometry.
 * @param backend GPU adapter being compared to a full rebuild.
 */
void CheckMixedEdits(TraceBackend backend) {
    TraceOptions options;
    options.size_                    = {48, 32};
    options.samples_per_pixel_       = 2;
    options.max_bounces_             = 1;
    options.backend_                 = backend;
    options.require_gpu_integration_ = true;
    options.cache_                   = Tracer::CreateCache();
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1};
    camera.position_.z_ = 5;
    Scene      scene;
    const auto lamp = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3);
    lamp->position_.Set(-1, 2, 3);
    MeshStandardMaterial material;
    material.map_       = std::make_shared<Texture>(Image{
              {2, 1},
              {24, 160, 142, 255, 255, 50, 14, 255}
    });
    const auto shared   = Geometry::Sphere(.27f, 12, 6);
    const auto left     = scene.CreateChild<Mesh>(shared, material);
    const auto right    = scene.CreateChild<Mesh>(shared, material);
    left->position_.x_  = -.94f;
    right->position_.x_ = .94f;
    scene.CreateChild<Mesh>(Geometry::Sphere(.49f, 32, 16), material);
    std::minstd_rand random{1827};
    for (unsigned frame = 0; frame < 48; ++frame) {
        const auto bits = frame % 8 ? random() : 0u;
        if (bits & 1u) {
            auto staged = shared->EditVertices();
            for (auto& v : staged) {
                v.uv_.x_       = 1 - v.uv_.x_;
                v.normal_.x_   = -v.normal_.x_;
                v.position_.x_ = v.position_.x_ * (frame % 2 ? 1.043f : .96f);
            }
            shared->MarkNeedsUpdate();
        }
        if (bits & 2u) {
            lamp->intensity_ = .7f + float(random() % 40) * .1f;
        }
        if (bits & 4u) {
            right->visible_ = !right->visible_;
        }
        if (bits & 8u) {
            left->scale_.x_     = -left->scale_.x_;
            right->position_.y_ = float(int(random() % 100) - 50) * .01f;
        }
        if (bits & 16u) {
            camera.position_.y_ = float(int(random() % 30) - 15) * .02f;
        }
        if (bits & 32u) {
            left->GetMaterial().color_.g_ = float(random() % 100) * .01f;
        }
        if (bits & 64u) {
            options.size_.width_ = options.size_.width_ == 48 ? 64 : 48;
        }
        CheckFrame(scene, camera, options, "Mixed scene edit " + std::to_string(frame));
    }
}

/**
 * @brief Exercise the retention cap using reported native bytes without allocating a large mesh.
 */
void CheckOversizedEntry() {
    const auto cache = Tracer::CreateCache();
    Require(bool(cache), "Missing cache for the retention limit check");
    Detail::TraceScene             scene;
    std::vector<Detail::TraceNode> nodes(1);
    cache->metal_              = std::make_shared<int>(0);
    cache->metal_bytes_        = (256u << 20) + 1;
    std::weak_ptr<void> native = cache->metal_;
    cache->Store(scene, nodes);
    Require(
        native.expired() && cache->metal_bytes_ == 0 && cache->nodes_.empty(),
        "Oversized cache entry was retained");
}

/**
 * @brief Simulate three open documents and reuse freed budget after closing the first window.
 */
void CheckDocumentBudget() {
    const auto reserve = [] {
        auto                           cache = Tracer::CreateCache();
        Detail::TraceScene             scene;
        std::vector<Detail::TraceNode> nodes;
        cache->metal_       = std::make_shared<int>(0);
        cache->metal_bytes_ = 96u << 20;
        cache->Store(scene, nodes);
        return cache;
    };
    auto       first  = reserve();
    auto       second = reserve();
    const auto third  = reserve();
    Require(
        first->metal_ && second->metal_ && !third->metal_,
        "Aggregate cache memory exceeded the process limit");
    first.reset();
    Require(bool(reserve()->metal_), "A closed document did not return its budget");
}

}  // namespace

/**
 * @brief Run one short lifecycle by default or repeat under a leak checker.
 * @param argc Argument count.
 * @param argv Optional positive iteration count followed by auto, compute or ray.
 * @return Zero when every cycle completed and released its resources.
 */
int main(int argc, char** argv) {
    try {
        const auto             runs   = argc > 1 ? std::stoi(argv[1]) : 1;
        const std::string_view device = argc > 2 ? argv[2] : "auto";
        Require(runs > 0 && argc <= 3, "Expected a positive iteration count and optional backend");
        Require(device == "auto" || device == "compute" || device == "ray", "Unknown GPU backend");
        const auto backend = device == "compute" ? TraceBackend::METAL_COMPUTE
                             : device == "ray"   ? TraceBackend::METAL_RAY_TRACING
                                                 : TraceBackend::AUTO;
        CheckOversizedEntry();
        CheckDocumentBudget();
        CheckMixedEdits(backend);
        for (int run = 0; run < runs; ++run) {
            CheckLifetime(backend);
        }
        std::cout << "Passed " << runs << " GPU cache cycles on " << device << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}

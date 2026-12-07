/**
 * @file load-buffers.cc
 * @brief Resolves glTF meshopt metadata, loads used buffers and installs decoded views.
 */

#include "load-buffers.h"
#include "decode.h"
#include "../../../../common/json/codec.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Find the unprocessed KHR extension when reading with cgltf 1.15.
 * @param view Authored buffer view whose unknown extensions cgltf preserved.
 * @return Raw extension JSON or null when the extension is absent.
 */
const char* KhrMeshoptJson(const cgltf_buffer_view& view) {
    for (const auto& extension : std::span{view.extensions, view.extensions_count}) {
        if (std::string_view{extension.name} == "KHR_meshopt_compression") {
            return extension.data;
        }
    }
    return nullptr;
}

/**
 * @brief Read a nonnegative integer from the KHR extension.
 * @param object Parsed extension object.
 * @param key Required schema property or property with a default.
 * @param defaultValue Integer to use only when the key is absent.
 * @return Validated integer in native buffer address units.
 */
std::size_t ReadSize(
    const XOS::Common::Value&       object,
    std::string_view           key,
    std::optional<std::size_t> defaultValue = std::nullopt) {
    const auto* value = object.Find(key);
    if (!value && defaultValue) {
        return *defaultValue;
    }
    if (value) {
        if (const auto* number = value->GetScalar<std::int64_t>();
            number && *number >= 0 &&
            std::uint64_t(*number) <= std::numeric_limits<std::size_t>::max()) {
            return static_cast<std::size_t>(*number);
        }
        if (const auto* number = value->GetScalar<double>();
            number && *number >= 0 && std::trunc(*number) == *number &&
            *number < std::ldexp(1.0, std::numeric_limits<std::size_t>::digits)) {
            return static_cast<std::size_t>(*number);
        }
    }
    throw std::runtime_error("Invalid meshopt " + std::string{key});
}

/**
 * @brief Map KHR JSON strings to the codec's mode and filter.
 * @param file Parsed glTF file containing the compressed sources.
 * @param view Destination view retaining its original fallback binding.
 * @param json Unprocessed KHR extension body from cgltf 1.15.
 * @return Resolved compression job with original byte ranges.
 */
MeshoptView ParseKhrView(const cgltf_data& file, cgltf_buffer_view& view, const char* json) {
    const auto parsed = XOS::Common::ParseJson(json);
    if (!parsed || !parsed.GetValue().GetObject()) {
        throw std::runtime_error("Invalid KHR_meshopt_compression object");
    }
    const auto& object = parsed.GetValue();
    const auto  source = ReadSize(object, "buffer");
    if (source >= file.buffers_count) {
        throw std::runtime_error("Meshopt source buffer index is outside the file");
    }
    const auto* mode = object.FindScalar<std::string>("mode");
    if (!mode) {
        throw std::runtime_error("Missing meshopt compression mode");
    }
    using Mode = std::pair<std::string_view, cgltf_meshopt_compression_mode>;
    const Mode modes[]{
        {"ATTRIBUTES", cgltf_meshopt_compression_mode_attributes},
        { "TRIANGLES",  cgltf_meshopt_compression_mode_triangles},
        {   "INDICES",    cgltf_meshopt_compression_mode_indices}
    };
    const auto selected = std::ranges::find(modes, std::string_view{*mode}, &Mode::first);
    if (selected == std::end(modes)) {
        throw std::runtime_error("Unsupported meshopt compression mode");
    }

    using Filter = MeshoptView::Filter;
    auto filter  = Filter::NONE;
    if (const auto* property = object.Find("filter")) {
        const auto*                               name = property->GetScalar<std::string>();
        const std::pair<std::string_view, Filter> filters[]{
            {       "NONE",        Filter::NONE},
            { "OCTAHEDRAL",  Filter::OCTAHEDRAL},
            { "QUATERNION",  Filter::QUATERNION},
            {"EXPONENTIAL", Filter::EXPONENTIAL},
            {      "COLOR",       Filter::COLOR}
        };
        const auto match =
            name ? std::ranges::find_if(
                       filters, [&](const auto& entry) { return entry.first == *name; })
                 : std::end(filters);
        if (match == std::end(filters)) {
            throw std::runtime_error("Unsupported meshopt compression filter");
        }
        filter = match->second;
    }
    return {
        &view,
        file.buffers + source,
        ReadSize(object, "byteOffset", 0),
        ReadSize(object, "byteLength"),
        ReadSize(object, "count"),
        ReadSize(object, "byteStride"),
        selected->second,
        filter,
        true};
}

/**
 * @brief Detect the KHR flag introduced after cgltf 1.15.
 * @param native cgltf's typed meshopt metadata.
 * @return True when the installed cgltf decoded a KHR extension directly.
 */
template <class Compression>
bool HasKhrFlag(const Compression& native) noexcept {
    if constexpr (requires { native.is_khr; }) {
        return native.is_khr != 0;
    }
    return false;
}

/**
 * @brief Resolve either cgltf's native meshopt metadata or its saved KHR JSON.
 * @param file Parsed asset owning source buffers.
 * @param view Buffer view to inspect.
 * @return A decode job, or no value for a conventional buffer view.
 */
std::optional<MeshoptView> FindJob(const cgltf_data& file, cgltf_buffer_view& view) {
    const auto* json = KhrMeshoptJson(view);
    if (!view.has_meshopt_compression) {
        return json ? std::optional{ParseKhrView(file, view, json)} : std::nullopt;
    }
    if (json) {
        throw std::runtime_error("A glTF buffer view cannot mix EXT and KHR meshopt");
    }
    const auto& native = view.meshopt_compression;
    const bool  khr    = HasKhrFlag(native);
    using Filter       = MeshoptView::Filter;
    Filter filter;
    switch (native.filter) {
    case cgltf_meshopt_compression_filter_none:        filter = Filter::NONE; break;
    case cgltf_meshopt_compression_filter_octahedral:  filter = Filter::OCTAHEDRAL; break;
    case cgltf_meshopt_compression_filter_quaternion:  filter = Filter::QUATERNION; break;
    case cgltf_meshopt_compression_filter_exponential: filter = Filter::EXPONENTIAL; break;
    default:
        // Newer cgltf appends COLOR after EXPONENTIAL. Older headers cannot name that value.
        if (!khr || native.filter != cgltf_meshopt_compression_filter_exponential + 1) {
            throw std::runtime_error("Unsupported meshopt compression filter");
        }
        filter = Filter::COLOR;
        break;
    }
    return MeshoptView{
        &view,
        native.buffer,
        native.offset,
        native.size,
        native.count,
        native.stride,
        native.mode,
        filter,
        khr};
}

/**
 * @brief Check codec preconditions and both byte ranges without overflowing size_t.
 * @param job Meshopt metadata resolved from the source asset.
 */
void ValidateJob(const MeshoptView& job) {
    using Filter     = MeshoptView::Filter;
    const auto& view = *job.view_;
    if (!job.source_ || !view.buffer || !job.source_length_ ||
        job.source_offset_ > job.source_->size ||
        job.source_length_ > job.source_->size - job.source_offset_ ||
        view.offset > view.buffer->size || view.size > view.buffer->size - view.offset) {
        throw std::runtime_error("Meshopt buffer range is outside the file");
    }
    if (!job.count_ || !job.stride_ || view.size % job.stride_ ||
        view.size / job.stride_ != job.count_ || (view.stride && view.stride != job.stride_)) {
        throw std::runtime_error("Invalid meshopt decoded size");
    }
    if (job.mode_ == cgltf_meshopt_compression_mode_attributes) {
        if (job.stride_ % 4 || job.stride_ > 256 ||
            ((job.filter_ == Filter::OCTAHEDRAL || job.filter_ == Filter::COLOR) &&
             job.stride_ != 4 && job.stride_ != 8) ||
            (job.filter_ == Filter::QUATERNION && job.stride_ != 8)) {
            throw std::runtime_error("Invalid meshopt attribute layout");
        }
    } else if (
        (job.mode_ != cgltf_meshopt_compression_mode_triangles &&
         job.mode_ != cgltf_meshopt_compression_mode_indices) ||
        (job.stride_ != 2 && job.stride_ != 4) || job.filter_ != Filter::NONE ||
        (job.mode_ == cgltf_meshopt_compression_mode_triangles && job.count_ % 3)) {
        throw std::runtime_error("Invalid meshopt index layout");
    }
}

/**
 * @brief Validate a packed or interleaved stream using bounded arithmetic before cgltf validation.
 * @param view Buffer view that bounds the stream.
 * @param offset First element relative to the view.
 * @param count Number of elements.
 * @param stride Distance between consecutive elements.
 * @param width Byte size of one element.
 */
void ValidateStream(
    const cgltf_buffer_view& view,
    std::size_t              offset,
    std::size_t              count,
    std::size_t              stride,
    std::size_t              width) {
    if (!count || !width || stride < width || offset > view.size || width > view.size - offset ||
        count - 1 > (view.size - offset - width) / stride) {
        throw std::runtime_error("glTF accessor exceeds its meshopt asset buffer view");
    }
}

/**
 * @brief Validate raw and compressed accessor ranges before cgltf follows their pointers.
 * @param file Asset with parsed accessors and backing views.
 */
void ValidateAccessorRanges(const cgltf_data& file) {
    for (const auto& view : std::span{file.buffer_views, file.buffer_views_count}) {
        if (!view.buffer || view.offset > view.buffer->size ||
            view.size > view.buffer->size - view.offset) {
            throw std::runtime_error("glTF buffer view exceeds its source buffer");
        }
    }
    for (const auto& accessor : std::span{file.accessors, file.accessors_count}) {
        const auto width = cgltf_calc_size(accessor.type, accessor.component_type);
        if (accessor.buffer_view) {
            ValidateStream(
                *accessor.buffer_view, accessor.offset, accessor.count, accessor.stride, width);
        }
        if (accessor.is_sparse) {
            const auto& sparse    = accessor.sparse;
            const auto  indexSize = cgltf_component_size(sparse.indices_component_type);
            ValidateStream(
                *sparse.indices_buffer_view,
                sparse.indices_byte_offset,
                sparse.count,
                indexSize,
                indexSize);
            ValidateStream(
                *sparse.values_buffer_view, sparse.values_byte_offset, sparse.count, width, width);
            if (sparse.count > accessor.count) {
                throw std::runtime_error("Invalid glTF sparse accessor count");
            }
        }
    }
}

/**
 * @brief Load compressed sources and any uncompressed views without opening fallback-only URIs.
 * @param file Parsed asset whose original URI strings remain owned by cgltf.
 * @param jobs Sorted compression jobs, in buffer view declaration order.
 * @param options cgltf buffer loader options.
 * @param path UTF-8 model path used to resolve buffer references.
 * @return The cgltf buffer loading status.
 */
cgltf_result LoadRequiredBuffers(
    cgltf_data&                  file,
    std::span<const MeshoptView> jobs,
    const cgltf_options&         options,
    const char*                  path) {
    std::vector<bool> needed(file.buffers_count);
    auto              next = jobs.begin();
    // A buffer can contain both compressed streams and conventional views. Only skip it if
    // every reference is an optional uncompressed fallback.
    for (const auto& view : std::span{file.buffer_views, file.buffer_views_count}) {
        const auto* buffer = view.buffer;
        if (next != jobs.end() && next->view_ == &view) {
            buffer = next->source_;
            ++next;
        }
        needed[cgltf_buffer_index(&file, buffer)] = true;
    }
    std::vector<std::pair<cgltf_buffer*, char*>> skipped;
    skipped.reserve(file.buffers_count);
    for (std::size_t index = 0; index < file.buffers_count; ++index) {
        auto& buffer = file.buffers[index];
        if (!needed[index] && buffer.uri) {
            skipped.emplace_back(&buffer, std::exchange(buffer.uri, nullptr));
        }
    }
    const auto status = cgltf_load_buffers(&options, &file, path);
    for (const auto& [buffer, uri] : skipped) {
        buffer->uri = uri;
    }
    return status;
}

/**
 * @brief Validate decoded data even when the original index buffer was a URI-less placeholder.
 * @param file Parsed model with all needed buffers decoded.
 * @param jobs Views whose decoded bytes are owned by cgltf through view.data.
 * @return Validation status for the buffer views the importer will actually use.
 */
cgltf_result ValidateDecodedViews(cgltf_data& file, std::span<const MeshoptView> jobs) {
    // cgltf 1.15 validates index bounds against view.buffer, bypassing its view.data override.
    // Point that validator at the materialized streams, then restore the original metadata.
    std::vector<cgltf_buffer>                          decoded(jobs.size());
    std::vector<std::pair<cgltf_buffer*, std::size_t>> originals;
    originals.reserve(jobs.size());
    for (std::size_t index = 0; index < jobs.size(); ++index) {
        auto& view          = *jobs[index].view_;
        decoded[index].data = view.data;
        decoded[index].size = view.size;
        originals.emplace_back(
            std::exchange(view.buffer, &decoded[index]), std::exchange(view.offset, 0));
    }
    const auto status = cgltf_validate(&file);
    for (std::size_t index = 0; index < jobs.size(); ++index) {
        auto& view  = *jobs[index].view_;
        view.buffer = originals[index].first;
        view.offset = originals[index].second;
    }
    return status;
}

/**
 * @brief Report a buffer loader or validator error with its cgltf status number.
 * @param status Result of the requested operation.
 * @param stage Name of the operation for diagnostics.
 */
void CheckStatus(cgltf_result status, std::string_view stage) {
    if (status != cgltf_result_success) {
        throw std::runtime_error(
            std::string{stage} + " failed (cgltf " + std::to_string(status) + ")");
    }
}

}  // namespace

/**
 * @brief Materialize glTF buffers before the scene importer reads any accessors.
 * @param file Parsed cgltf asset owning both compressed and decoded buffers.
 * @param options Options delegated to the base cgltf buffer loader.
 * @param path UTF-8 model path for finding relative payloads.
 */
void LoadMeshoptBuffers(cgltf_data& file, const cgltf_options& options, const char* path) {
    // Limit the aggregate expansion before any decoded allocation.
    constexpr std::size_t    kMaxDecodedBytes = 512 * 1024 * 1024;
    std::size_t              decodedBytes     = 0;
    std::vector<MeshoptView> jobs;
    for (auto& view : std::span{file.buffer_views, file.buffer_views_count}) {
        if (const auto job = FindJob(file, view)) {
            ValidateJob(*job);
            if (view.size > kMaxDecodedBytes - decodedBytes) {
                throw std::runtime_error(
                    "Meshopt decoded buffers exceed the asset allocation limit");
            }
            decodedBytes += view.size;
            jobs.push_back(*job);
        }
    }
    if (jobs.empty()) {
        // Preserve the ordinary glTF path without extra allocations or accessor walks.
        CheckStatus(cgltf_load_buffers(&options, &file, path), "glTF buffer loading");
        CheckStatus(cgltf_validate(&file), "glTF validation");
        return;
    }
    ValidateAccessorRanges(file);
    CheckStatus(LoadRequiredBuffers(file, jobs, options, path), "glTF compressed buffer loading");
    for (const auto& job : jobs) {
        DecodeMeshoptView(file, job);
    }
    CheckStatus(ValidateDecodedViews(file, jobs), "glTF decoded buffer validation");
}

}  // namespace XOS::Nerion::Detail

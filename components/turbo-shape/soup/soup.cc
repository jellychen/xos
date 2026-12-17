/**
 * @file soup.cc
 * @brief Soup for polygon soup.
 */

#include "soup.h"

#include "face-batches.h"
#include "vertex-ranges.h"
#include "base/parallel/parallel.h"
#include "base/parameters-scoped.h"

#include <atomic>
#include <cmath>
#include <limits>

namespace XOS::TS {

/**
 * @brief Initializes the soup from the supplied parameters.
 * @param countVertices Count vertices.
 * @param countVerticesNormal Number of vertex normals, zero if absent.
 * @param countVerticesColor Number of vertex colors, zero if absent.
 * @param countVerticesUv Count vertices UV.
 * @param countFacesNormal Count faces normal.
 * @param countFacesIndices Count faces indices.
 * @param countFacesVerticesStart Count faces vertices start.
 * @param countFacesVerticesCount Count faces vertices count.
 * @param countFacesVerticesUv Count faces vertices UV.
 * @param countLooseEdges Count loose edges.
 */
Soup::Soup(
    size_t countVertices,
    size_t countVerticesNormal,
    size_t countVerticesColor,
    size_t countVerticesUv,
    size_t countFacesNormal,
    size_t countFacesIndices,
    size_t countFacesVerticesStart,
    size_t countFacesVerticesCount,
    size_t countFacesVerticesUv,
    size_t countLooseEdges)
    : vertices_(countVertices),
      vertices_normal_(countVerticesNormal),
      vertices_color_(countVerticesColor),
      vertices_uv_(countVerticesUv),
      faces_normal_(countFacesNormal),
      faces_indices_(countFacesIndices),
      faces_vertices_start_(countFacesVerticesStart),
      faces_vertices_count_(countFacesVerticesCount),
      faces_vertices_uv_(countFacesVerticesUv) {
    ResizeLooseEdges(countLooseEdges);
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
Soup& Soup::operator=(const Soup& other) {
    if (this == &other) {
        return *this;
    }

    vertices_             = other.vertices_;
    vertices_normal_      = other.vertices_normal_;
    vertices_color_       = other.vertices_color_;
    vertices_uv_          = other.vertices_uv_;
    faces_normal_         = other.faces_normal_;
    faces_indices_        = other.faces_indices_;
    faces_vertices_start_ = other.faces_vertices_start_;
    faces_vertices_count_ = other.faces_vertices_count_;
    faces_vertices_uv_    = other.faces_vertices_uv_;
    loose_edges_indices_  = other.loose_edges_indices_;
    manifold_             = other.manifold_;

    return *this;
}

/**
 * @brief Replaces the current state by moving from the source instance.
 * @param other Source instance whose state is moved.
 * @return Reference to the updated instance.
 */
Soup& Soup::operator=(Soup&& other) {
    if (this == &other) {
        return *this;
    }

    vertices_             = std::move(other.vertices_);
    vertices_normal_      = std::move(other.vertices_normal_);
    vertices_color_       = std::move(other.vertices_color_);
    vertices_uv_          = std::move(other.vertices_uv_);
    faces_normal_         = std::move(other.faces_normal_);
    faces_indices_        = std::move(other.faces_indices_);
    faces_vertices_start_ = std::move(other.faces_vertices_start_);
    faces_vertices_count_ = std::move(other.faces_vertices_count_);
    faces_vertices_uv_    = std::move(other.faces_vertices_uv_);
    loose_edges_indices_  = std::move(other.loose_edges_indices_);
    manifold_             = other.manifold_;
    other.manifold_       = true;

    return *this;
}

/**
 * @brief Resizes the loose edges.
 * @param count Number of entries to process.
 * @throws std::length_error Soup loose edge allocation size overflows.
 */
void Soup::ResizeLooseEdges(size_t count) {
    if (count > std::numeric_limits<size_t>::max() / (2U * sizeof(uint32_t))) {
        throw std::length_error("Soup loose edge allocation size overflows");
    }
    loose_edges_indices_.Resize(count * 2U);
}

/**
 * @brief Marks the nonmanifold.
 * @param non Flag controlling non.
 * @return True if the requested operation succeeds.
 */
bool Soup::MarkNonmanifold(bool non) {
    manifold_ = !non;
    return true;
}

/**
 * @brief Checks whether the incident elements form a single connected fan.
 * @return True if the incident elements form one connected fan.
 */
bool Soup::IsManifold() const {
    return IsManifoldSurface();
}

/**
 * @brief Retrieves the position of a vertex in model coordinates.
 * @param index Zero-based element index.
 * @return Position in model coordinates.
 * @throws std::out_of_range Index out of range - soup 01.
 */
const glm::vec3& Soup::GetPosition(uint32_t index) const {
    if (vertices_.Count() <= index) {
        throw std::out_of_range("index out of range - soup 01");
    }

    return vertices_.At(index);
}

/**
 * @brief Updates a vertex position in model coordinates.
 * @param index Zero-based element index.
 * @param positon Positon.
 * @throws std::out_of_range Index out of range - soup 02.
 */
void Soup::SetPosition(uint32_t index, const glm::vec3& positon) {
    if (vertices_.Count() <= index) {
        throw std::out_of_range("index out of range - soup 02");
    }
    vertices_.At(index) = positon;
    vertices_normal_.Clear();
    faces_normal_.Clear();
}

/**
 * @brief Updates the vertices.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetVertices(void* buffer, size_t bufferSize, bool copy) {
    vertices_.SetBuffer(buffer, bufferSize, copy);
    vertices_normal_.Clear();
    faces_normal_.Clear();
}

/**
 * @brief Updates the vertices normal.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetVerticesNormal(void* buffer, size_t bufferSize, bool copy) {
    vertices_normal_.SetBuffer(buffer, bufferSize, copy);
}

/**
 * @brief Updates the vertices color.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetVerticesColor(void* buffer, size_t bufferSize, bool copy) {
    vertices_color_.SetBuffer(buffer, bufferSize, copy);
}

/**
 * @brief Updates the vertices UV.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetVerticesUV(void* buffer, size_t bufferSize, bool copy) {
    vertices_uv_.SetBuffer(buffer, bufferSize, copy);
}

/**
 * @brief Updates the faces normal.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetFacesNormal(void* buffer, size_t bufferSize, bool copy) {
    faces_normal_.SetBuffer(buffer, bufferSize, copy);
}

/**
 * @brief Updates the faces indices.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetFacesIndices(void* buffer, size_t bufferSize, bool copy) {
    faces_indices_.SetBuffer(buffer, bufferSize, copy);
    vertices_normal_.Clear();
    faces_normal_.Clear();
}

/**
 * @brief Updates the faces vertices start.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetFacesVerticesStart(void* buffer, size_t bufferSize, bool copy) {
    faces_vertices_start_.SetBuffer(buffer, bufferSize, copy);
    vertices_normal_.Clear();
    faces_normal_.Clear();
}

/**
 * @brief Updates the faces vertices count.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetFacesVerticesCount(void* buffer, size_t bufferSize, bool copy) {
    faces_vertices_count_.SetBuffer(buffer, bufferSize, copy);
    vertices_normal_.Clear();
    faces_normal_.Clear();
}

/**
 * @brief Updates the faces vertices UV.
 * @param buffer Start of the data buffer.
 * @param bufferSize Length of the buffer in bytes.
 * @param copy Whether the input is copied into owned storage.
 */
void Soup::SetFacesVerticesUV(void* buffer, size_t bufferSize, bool copy) {
    faces_vertices_uv_.SetBuffer(buffer, bufferSize, copy);
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void Soup::Transform(const glm::mat4& matrix) {
    const auto   points      = vertices_.View();
    const auto   transform   = matrix;
    const double determinant = glm::determinant(glm::dmat4(transform));
    if (points.empty() || !std::isfinite(determinant) || determinant == 0.0) {
        return;
    }

    /*
     * Bound the affine products before overwriting the borrowed vertex storage.
     * Coordinates near float overflow and projective divides take the staged path.
     */
    constexpr size_t kBlock = 4096;
    const size_t     blocks = (points.size() + kBlock - 1) / kBlock;
    const bool affine = transform[0][3] == 0 && transform[1][3] == 0 && transform[2][3] == 0 &&
                        transform[3][3] == 1;
    std::atomic<bool> stage(!affine);
    if (affine) {
        double factor = 1.0;
        for (int row = 0; row < 3; ++row) {
            double bound = 0.0;
            for (int column = 0; column < 4; ++column) {
                bound += std::abs(double(transform[column][row]));
            }
            factor = std::max(factor, bound);
        }
        const float limit = static_cast<float>(std::numeric_limits<float>::max() / (2 * factor));
        Base::ParallelFor(blocks, 1, [&](size_t block) {
            const auto start = block * kBlock, end = std::min(start + kBlock, points.size());
            bool       safe = true;
            for (size_t i = start; i < end; ++i) {
                const auto p = glm::abs(points[i]);
                safe &= (p.x <= limit) & (p.y <= limit) & (p.z <= limit);
            }
            if (!safe) {
                stage.store(true, std::memory_order_relaxed);
            }
        });
    }
    if (!stage.load(std::memory_order_relaxed)) {
        Base::ParallelFor(points.size(), kBlock, [&](size_t i) {
            points[i] = glm::vec3(transform * glm::vec4(points[i], 1.0f));
        });
    } else {
        /*
         * A point at infinity or a sign change through the projection plane
         * invalidates the entire request, including its existing normal caches.
         */
        auto        transformed = std::make_unique_for_overwrite<glm::vec3[]>(points.size());
        const float initial     = (transform * glm::vec4(points.front(), 1.0f)).w;
        for (size_t i = 0; i < points.size(); ++i) {
            const auto projected = transform * glm::vec4(points[i], 1.0f);
            if (projected.w == 0 || !std::isfinite(projected.w) ||
                std::signbit(initial) != std::signbit(projected.w)) {
                return;
            }
            const auto p = glm::vec3(projected) / projected.w;
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                return;
            }
            transformed[i] = p;
        }
        std::copy_n(transformed.get(), points.size(), points.data());
    }

    vertices_normal_.Clear();
    faces_normal_.Clear();
}

/**
 * @brief Transforms the with parameters.
 */
void Soup::TransformWithParameters() {
    auto parameters = ParametersScoped::Default();
    assert(parameters);
    Transform(parameters->arr_mat4_[0]);
}

/**
 * @brief Checks whether the soup contains no elements.
 * @return True when the active range is empty.
 */
bool Soup::Empty() const {
    return vertices_.Empty() || faces_indices_.Empty() || faces_vertices_count_.Empty();
}

/**
 * @brief Discards the current contents.
 */
void Soup::Clear() {
    vertices_.Clear();
    vertices_normal_.Clear();
    vertices_color_.Clear();
    vertices_uv_.Clear();
    faces_normal_.Clear();
    faces_indices_.Clear();
    faces_vertices_start_.Clear();
    faces_vertices_count_.Clear();
    faces_vertices_uv_.Clear();
    loose_edges_indices_.Clear();
    manifold_ = true;
}

/**
 * @brief Validates the soup invariants.
 * @param error Error.
 * @return True if the requested invariants hold.
 */
bool Soup::Check(int* error) const {
    int errorCode = 0;
    error         = error ? error : &errorCode;
    *error        = 0;

    size_t verticesCount = vertices_.Count();

    /*
     * VerticesNormal.
     */
    if (!vertices_normal_.Empty() && vertices_normal_.Count() != verticesCount) {
        *error = __LINE__;
        return false;
    }

    /*
     * Vertices_color / vertices_uv.
     */
    if (!vertices_color_.Empty() && vertices_color_.Count() != verticesCount) {
        *error = __LINE__;
        return false;
    }

    if (!vertices_uv_.Empty() && vertices_uv_.Count() != verticesCount) {
        *error = __LINE__;
        return false;
    }

    if (loose_edges_indices_.Count() % 2U != 0U) {
        *error = __LINE__;
        return false;
    }

    for (size_t index = 0U; index < loose_edges_indices_.Count(); index += 2U) {
        if (loose_edges_indices_[index] >= verticesCount ||
            loose_edges_indices_[index + 1U] >= verticesCount ||
            loose_edges_indices_[index] == loose_edges_indices_[index + 1U]) {
            *error = __LINE__;
            return false;
        }
    }

    const size_t facesCount = faces_vertices_count_.Count();
    if (!faces_normal_.Empty() && faces_normal_.Count() != facesCount) {
        *error = __LINE__;
        return false;
    }

    if (!faces_vertices_start_.Empty() && faces_vertices_start_.Count() != facesCount) {
        *error = __LINE__;
        return false;
    }

    /*
     * Faces_indices.
     */
    size_t facesIndicesCount = faces_indices_.Count();
    if (facesIndicesCount > 0) {
        for (size_t i = 0; i < facesIndicesCount; ++i) {
            if (faces_indices_[i] >= verticesCount) {
                *error = __LINE__;
                return false;
            }
        }
    }

    if (faces_vertices_start_.Empty()) {
        size_t sum = 0;
        for (size_t i = 0; i < facesCount; ++i) {
            const size_t count = faces_vertices_count_[i];
            if (sum > facesIndicesCount || count > facesIndicesCount - sum) {
                *error = __LINE__;
                return false;
            }
            sum += count;
        }
        if (sum != facesIndicesCount) {
            *error = __LINE__;
            return false;
        }
    } else {
        size_t previousEnd = 0;
        for (size_t i = 0; i < facesCount; ++i) {
            const size_t start = faces_vertices_start_[i];
            const size_t count = faces_vertices_count_[i];
            if (start < previousEnd || start > facesIndicesCount ||
                count > facesIndicesCount - start) {
                *error = __LINE__;
                return false;
            }
            previousEnd = start + count;
        }
    }

    /*
     * Faces_vertices_uv.
     */
    size_t facesVerticesUvCount = faces_vertices_uv_.Count();
    if (facesVerticesUvCount > 0 && facesIndicesCount != facesVerticesUvCount) {
        *error = __LINE__;
        return false;
    }

    return true;
}

/**
 * @brief Counts the stored vertices.
 * @return Number of active vertices.
 */
size_t Soup::VerticesCount() const {
    return vertices_.Count();
}

/**
 * @brief Counts the stored polygons.
 * @return Number of active polygons.
 */
size_t Soup::FacesCount() const {
    return faces_vertices_count_.Count();
}

/**
 * @brief Performs the compensate step for polygon soup.
 * @param facesNormal Flag controlling faces normal.
 * @param verticesNormal Flag controlling vertices normal.
 */
void Soup::Compensate(bool facesNormal, bool verticesNormal) {
    CalcFacesVerticesStartIfNeed();

    if (facesNormal) {
        CalcFacesNormalIfNeed();
    }

    if (verticesNormal) {
        CalcVerticesNormalIfNeed();
    }
}

/**
 * @brief Tests whether the soup is all faces triangle.
 * @return True when the soup is all faces triangle.
 */
bool Soup::IsAllFacesTriangle() const {
    for (auto i = 0; i < faces_vertices_count_.Count(); ++i) {
        if (3 != faces_vertices_count_[i]) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Checks for vertices UV.
 * @return True if vertices UV is available.
 */
bool Soup::HasVerticesUV() const {
    return !vertices_uv_.Empty();
}

/**
 * @brief Checks for faces vertices UV.
 * @return True if faces vertices UV is available.
 */
bool Soup::HasFacesVerticesUV() const {
    return !faces_vertices_uv_.Empty();
}

/**
 * @brief Checks for UV.
 * @return True if UV is available.
 */
bool Soup::HasUV() const {
    return HasVerticesUV() || HasFacesVerticesUV();
}

/**
 * @brief Checks for vertices normal.
 * @return True if vertices normal is available.
 */
bool Soup::HasVerticesNormal() const {
    return !vertices_normal_.Empty();
}

/**
 * @brief Checks for faces normal.
 * @return True if faces normal is available.
 */
bool Soup::HasFacesNormal() const {
    return !faces_normal_.Empty();
}

/**
 * @brief Calculates the faces vertices start if need.
 */
void Soup::CalcFacesVerticesStartIfNeed() {
    if (!faces_vertices_start_.Empty()) {
        return;
    }
    CalcFacesVerticesStart();
}

/**
 * @brief Calculates the faces vertices start.
 */
void Soup::CalcFacesVerticesStart() {
    if (faces_vertices_count_.Empty()) {
        return;
    }

    size_t count = faces_vertices_count_.Count();
    faces_vertices_start_.Resize(count);
    faces_vertices_start_[0] = 0;

    uint32_t offset = 0;
    for (size_t i = 1; i < count; ++i) {
        offset += faces_vertices_count_[i - 1];
        faces_vertices_start_[i] = offset;
    }
}

/**
 * @brief Calculates the vertices normal if need.
 */
void Soup::CalcVerticesNormalIfNeed() {
    if (!vertices_normal_.Empty()) {
        return;
    }
    CalcVerticesNormal();
}

/**
 * @brief Calculates the vertices normal.
 */
void Soup::CalcVerticesNormal() {
    CalcFacesNormalIfNeed();
    const auto          count   = vertices_.Count();
    const auto          sizes   = faces_vertices_count_.View();
    const auto          starts  = faces_vertices_start_.View();
    const auto          indices = faces_indices_.View();
    const auto          faces   = faces_normal_.View();
    Detail::FaceBatches layout;
    if (!count || faces.size() != sizes.size() || !layout.Build(sizes, starts, indices.size())) {
        vertices_normal_.Clear();
        return;
    }

    /*
     * Each owner processes its own vertices in the same face order as the
     * original scatter, with no cross-thread floating-point reductions.
     */
    vertices_normal_.Resize(count);
    const auto normals = vertices_normal_.View();
    std::fill(normals.begin(), normals.end(), glm::vec3(0));
    if (layout.Stride() == 3 || layout.Stride() == 4) {
        Detail::VertexRanges ranges;
        if (!ranges.Build(indices, count)) {
            vertices_normal_.Clear();
            return;
        }
        if (layout.Stride() == 3) {
            ranges.Visit<false>(
                indices, [&](size_t i, uint32_t vertex) { normals[vertex] += faces[i / 3]; });
        } else {
            ranges.Visit<false>(
                indices, [&](size_t i, uint32_t vertex) { normals[vertex] += faces[i / 4]; });
        }
    } else {
        size_t offset = 0;
        for (size_t i = 0; i < sizes.size(); ++i) {
            const auto loop = indices.subspan(starts.empty() ? offset : starts[i], sizes[i]);
            for (const auto vertex : loop) {
                if (vertex >= count) {
                    vertices_normal_.Clear();
                    return;
                }
                normals[vertex] += faces[i];
            }
            offset += sizes[i];
        }
    }
    Base::ParallelFor(count, 2048, [&](size_t i) {
        auto&      n      = normals[i];
        const auto length = glm::length(n);
        n = Base::IsZero(length) || !std::isfinite(length) ? glm::vec3(0) : n / length;
    });
}

/**
 * @brief Calculates the faces normal if need.
 */
void Soup::CalcFacesNormalIfNeed() {
    if (!faces_normal_.Empty()) {
        return;
    }
    CalcFacesNormal();
}

/**
 * @brief Calculates the faces normal.
 */
void Soup::CalcFacesNormal() {
    const auto          points  = vertices_.View();
    const auto          sizes   = faces_vertices_count_.View();
    const auto          starts  = faces_vertices_start_.View();
    const auto          indices = faces_indices_.View();
    Detail::FaceBatches layout;
    if (points.empty() || !layout.Build(sizes, starts, indices.size())) {
        faces_normal_.Clear();
        return;
    }
    faces_normal_.Resize(sizes.size());
    const auto        normals = faces_normal_.View();
    std::atomic<bool> invalid(false);

    /*
     * Evaluate adjacent crosses in input order. Closing the loop separately
     * avoids the per-corner remainder and leaves each slot with one writer.
     */
    Base::ParallelFor(layout.Count(), 2, [&](size_t batch) {
        constexpr auto kWidth = Detail::FaceBatches::width_;
        const auto     begin = batch * kWidth, end = std::min(begin + kWidth, sizes.size());
        size_t         offset = layout.Offset(batch);
        for (size_t face = begin; face < end; ++face) {
            const auto loop  = indices.subspan(starts.empty() ? offset : starts[face], sizes[face]);
            const auto first = loop.front();
            if (first >= points.size()) {
                invalid.store(true, std::memory_order_relaxed);
                return;
            }
            auto      previous = points[first];
            glm::vec3 normal(0);
            for (size_t j = 1; j < loop.size(); ++j) {
                if (loop[j] >= points.size()) {
                    invalid.store(true, std::memory_order_relaxed);
                    return;
                }
                const auto current = points[loop[j]];
                normal += glm::cross(previous, current);
                previous = current;
            }
            normal += glm::cross(previous, points[first]);
            const float length = glm::length(normal);
            if (!std::isfinite(length)) {
                invalid.store(true, std::memory_order_relaxed);
                return;
            }
            normals[face] = Base::IsZero(length) ? glm::vec3(0) : normal / length;
            offset += loop.size();
        }
    });
    if (invalid.load(std::memory_order_relaxed)) {
        faces_normal_.Clear();
    }
}

/**
 * @brief Appends copies of the stored elements in their logical order.
 * @param target Target of the operation.
 * @return True if the requested operation succeeds.
 */
bool Soup::CloneTo(Soup* target) const {
    if (nullptr == target || target == this) {
        return false;
    }

    target->Clear();

    target->vertices_             = vertices_;
    target->vertices_normal_      = vertices_normal_;
    target->vertices_color_       = vertices_color_;
    target->vertices_uv_          = vertices_uv_;
    target->faces_normal_         = faces_normal_;
    target->faces_indices_        = faces_indices_;
    target->faces_vertices_start_ = faces_vertices_start_;
    target->faces_vertices_count_ = faces_vertices_count_;
    target->faces_vertices_uv_    = faces_vertices_uv_;
    target->loose_edges_indices_  = loose_edges_indices_;
    target->manifold_             = manifold_;

    return true;
}

/**
 * @brief Saves the file.
 * @param file Path of the file to process.
 * @return True on success, false if the input or operation is invalid.
 */
bool Soup::SaveFile(const std::filesystem::path& file) const {
    return SoupIO::SaveFile(this, file);
}

/**
 * @brief Retrieves the duplicate of the soup.
 * @return Shared ownership of the resulting soup.
 */
std::shared_ptr<Soup> Soup::Duplicate() const {
    if (vertices_.Empty()) {
        return {};
    }

    auto soup = std::make_shared<Soup>();
    if (!CloneTo(soup.get())) {
        return {};
    }

    return soup;
}

/**
 * @brief Copies the current polygon buffers into an independent snapshot.
 * @return Shared ownership of the new snapshot.
 */
std::shared_ptr<Soup> Soup::MakeSnapshot() const {
    return Duplicate();
}

/**
 * @brief Performs the bug checker step for polygon soup.
 */
void Soup::BugChecker() {
    printf("BugChecker %p %p\n", static_cast<void*>(this), vertices_.BytesAddr());
}

}

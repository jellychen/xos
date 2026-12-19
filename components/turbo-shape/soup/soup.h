/**
 * @file soup.h
 * @brief Soup for polygon soup.
 */

#ifndef TS_SOUP_SOUP_H
#define TS_SOUP_SOUP_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/containers/unique-id.h"
#include "base/containers/noncopyable.h"
#include "base/containers/scope-mem.h"
#include "base/containers/raw-buffer.h"
#include "span/x-item.h"
#include "span/x-item-container.h"
#include "io/io.h"

namespace XOS::TS {

class SoupCreator;
class SoupFaceIterator;
class SoupUnfold;
class SoupTriangulator;
class SoupTriangulatorZigzag;

class SoupSubdivision;
class SoupSubdivisionSimpleCoplanar;

class SoupUV;

class SoupOP;
class SoupNormalOffsetContext;
class SoupPercentOffsetContext;
class SoupSphericizeContext;
class SoupTaperContext;
class SoupContortContext;

class SoupIO;

class SoupEdgeContainer;

/**
 * @brief Stores independently indexed polygons, loose edges and optional vertex and corner
 * attributes.
 */
class Soup {
    friend class SoupCreator;
    friend class SoupFaceIterator;
    friend class SoupUnfold;
    friend class SoupUnfoldInstant;
    friend class SoupTriangulator;
    friend class SoupTriangulatorZigzag;
    friend class SoupSubdivision;
    friend class SoupSubdivisionSimpleCoplanar;
    friend class SoupUV;
    friend class SoupOP;
    friend class SoupNormalOffsetContext;
    friend class SoupPercentOffsetContext;
    friend class SoupSphericizeContext;
    friend class SoupTaperContext;
    friend class SoupContortContext;
    friend class SoupIO;
    friend class SoupEdgeContainer;
    friend class SoupRepairman;
    friend class SoupUVVertex2D;
    friend class SoupUVVertex3D;
    friend class SoupUVWireframe2D;
    friend class SoupUVWireframe3D;

public:

    /**
     * @brief Initializes the soup with its default state.
     */
    Soup() = default;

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
    Soup(
        size_t countVertices,
        size_t countVerticesNormal,
        size_t countVerticesColor,
        size_t countVerticesUv,
        size_t countFacesNormal,
        size_t countFacesIndices,
        size_t countFacesVerticesStart,
        size_t countFacesVerticesCount,
        size_t countFacesVerticesUv,
        size_t countLooseEdges = 0);

    /**
     * @brief Constructs the soup from an existing instance.
     * @param other Instance to copy or compare.
     */
    Soup(const Soup& other) {
        operator=(other);
    }

    /**
     * @brief Transfers the soup state from another instance.
     * @param other Instance whose contents can be moved.
     */
    Soup(Soup&& other) {
        operator=(std::move(other));
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Soup& operator=(const Soup& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    Soup& operator=(Soup&& other);

    /**
     * @brief Retrieves the UID.
     * @return Computed uint64 t.
     */
    [[nodiscard]] uint64_t GetUID() const noexcept {
        return uid_;
    }

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Soup* GetPtr() {
        return this;
    }

    /**
     * @brief Marks the nonmanifold.
     * @param non Flag controlling non.
     * @return True if the requested operation succeeds.
     */
    bool MarkNonmanifold(bool non = true);

    /**
     * @brief Checks whether the incident elements form a single connected fan.
     * @return True if the incident elements form one connected fan.
     */
    bool IsManifold() const;

    /**
     * @brief Verifies packed corner ranges, face geometry and one directed fan per vertex.
     * @param requireClosed Set true for a solid with no boundary edges.
     * @return False for damaged, empty, inconsistently oriented or nonmanifold input.
     */
    [[nodiscard]] bool IsManifoldSurface(bool requireClosed = false) const;

private:

    /**
     * @brief Validates a proposed position array against the current polygon topology.
     * @param positions Candidate positions in vertex order.
     * @param requireClosed Require complete closed vertex fans.
     * @return True for a finite, locally manifold surface.
     */
    [[nodiscard]] bool CheckSurface(
        const Span::XContainer<Span::Vec3F32>& positions,
        bool                                   requireClosed) const;

    /**
     * @brief Publishes a validated deformation without replacing externally owned buffers.
     * @param positions Candidate positions in vertex order.
     * @return False when the proposed positions or existing fans are invalid.
     */
    [[nodiscard]] bool TryCommitPositions(const Span::XContainer<Span::Vec3F32>& positions);

    /**
     * @brief UID.
     */
    const uint64_t uid_ = XOS::TS::Base::UniqueID::Next();

    /**
     * @brief Three coordinates per position.
     */
    Span::XContainer<Span::Vec3F32> vertices_;

    /**
     * @brief Pointer to the vertices normal.
     */
    Span::XContainer<Span::Vec3F32>

        /*
         * Optional XYZ triple per vertex.
         */
        vertices_normal_;

    /**
     * @brief Pointer to the vertices color.
     */
    Span::XContainer<Span::Vec3F32>

        /*
         * Optional XYZ triple per vertex.
         */
        vertices_color_;

    /**
     * @brief Optional UV pair per vertex.
     */
    Span::XContainer<Span::Vec2F32> vertices_uv_;

    /**
     * @brief Normals in polygon order.
     */
    Span::XContainer<Span::Vec3F32> faces_normal_;

    /**
     * @brief Vertex indices grouped by face.
     */
    Span::XContainer<uint32_t> faces_indices_;

    /**
     * @brief Pointer to the faces vertices start.
     */
    Span::XContainer<uint32_t>

        /*
         * Optional starting offset per polygon. Absent for packed storage.
         */
        faces_vertices_start_;

    /**
     * @brief Number of corners in each polygon.
     */
    Span::XContainer<uint32_t> faces_vertices_count_;

    /**
     * @brief One entry for each face corner.
     */
    Span::XContainer<Span::Vec2F32> faces_vertices_uv_;

    /**
     * @brief Flag controlling manifold.
     */
    bool manifold_ = true;

    /**
     * @brief Loose edges indices.
     */
    Span::XContainer<uint32_t> loose_edges_indices_;

public:

    /**
     * @brief Retrieves the position of a vertex in model coordinates.
     * @param index Zero-based element index.
     * @return Position in model coordinates.
     */
    const glm::vec3& GetPosition(uint32_t index) const;

    /**
     * @brief Updates a vertex position in model coordinates.
     * @param index Zero-based element index.
     * @param positon Positon.
     */
    void SetPosition(uint32_t index, const glm::vec3& positon);

    /**
     * @brief Provides the vertices in storage or incident order.
     * @return Borrowed vertices reference, valid while the underlying storage is unchanged.
     */
    const Span::XContainer<Span::Vec3F32>& Vertices() const {
        return vertices_;
    }

    /**
     * @brief Provides the vertices in storage or incident order.
     * @return Borrowed vertices reference, valid while the underlying storage is unchanged.
     */
    Span::XContainer<Span::Vec3F32>& Vertices() {
        return vertices_;
    }

    /**
     * @brief Retrieves the vertices normal of the soup.
     * @return Borrowed vertices normal reference, valid while the underlying storage is unchanged.
     */
    const Span::XContainer<Span::Vec3F32>& VerticesNormal() const {
        return vertices_normal_;
    }

    /**
     * @brief Retrieves the vertices normal of the soup.
     * @return Borrowed vertices normal reference, valid while the underlying storage is unchanged.
     */
    Span::XContainer<Span::Vec3F32>& VerticesNormal() {
        return vertices_normal_;
    }

    /**
     * @brief Retrieves the vertices color of the soup.
     * @return Borrowed vertices color reference, valid while the underlying storage is unchanged.
     */
    const Span::XContainer<Span::Vec3F32>& VerticesColor() const {
        return vertices_color_;
    }

    /**
     * @brief Retrieves the vertices color of the soup.
     * @return Borrowed vertices color reference, valid while the underlying storage is unchanged.
     */
    Span::XContainer<Span::Vec3F32>& VerticesColor() {
        return vertices_color_;
    }

    /**
     * @brief Retrieves the vertices UV of the soup.
     * @return Borrowed vertices UV reference, valid while the underlying storage is unchanged.
     */
    const Span::XContainer<Span::Vec2F32>& VerticesUv() const {
        return vertices_uv_;
    }

    /**
     * @brief Retrieves the vertices UV of the soup.
     * @return Borrowed vertices UV reference, valid while the underlying storage is unchanged.
     */
    Span::XContainer<Span::Vec2F32>& VerticesUv() {
        return vertices_uv_;
    }

    /**
     * @brief Retrieves the faces normal of the soup.
     * @return Borrowed faces normal reference, valid while the underlying storage is unchanged.
     */
    const Span::XContainer<Span::Vec3F32>& FacesNormal() const {
        return faces_normal_;
    }

    /**
     * @brief Retrieves the faces normal of the soup.
     * @return Borrowed faces normal reference, valid while the underlying storage is unchanged.
     */
    Span::XContainer<Span::Vec3F32>& FacesNormal() {
        return faces_normal_;
    }

    /**
     * @brief Retrieves the faces indices of the soup.
     * @return Borrowed faces indices reference, valid while the underlying storage is unchanged.
     */
    const Span::XContainer<uint32_t>& FacesIndices() const {
        return faces_indices_;
    }

    /**
     * @brief Retrieves the faces indices of the soup.
     * @return Borrowed faces indices reference, valid while the underlying storage is unchanged.
     */
    Span::XContainer<uint32_t>& FacesIndices() {
        return faces_indices_;
    }

    /**
     * @brief Retrieves the faces vertices start of the soup.
     * @return Borrowed faces vertices start reference, valid while the underlying storage is
     *     unchanged.
     */
    const Span::XContainer<uint32_t>& FacesVerticesStart() const {
        return faces_vertices_start_;
    }

    /**
     * @brief Retrieves the faces vertices start of the soup.
     * @return Borrowed faces vertices start reference, valid while the underlying storage is
     *     unchanged.
     */
    Span::XContainer<uint32_t>& FacesVerticesStart() {
        return faces_vertices_start_;
    }

    /**
     * @brief Reports the number of faces vertices.
     * @return Borrowed faces vertices count reference, valid while the underlying storage is
     *     unchanged.
     */
    const Span::XContainer<uint32_t>& FacesVerticesCount() const {
        return faces_vertices_count_;
    }

    /**
     * @brief Reports the number of faces vertices.
     * @return Borrowed faces vertices count reference, valid while the underlying storage is
     *     unchanged.
     */
    Span::XContainer<uint32_t>& FacesVerticesCount() {
        return faces_vertices_count_;
    }

    /**
     * @brief Retrieves the faces vertices UV of the soup.
     * @return Borrowed faces vertices UV reference, valid while the underlying storage is
     *     unchanged.
     */
    const Span::XContainer<Span::Vec2F32>& FacesVerticesUv() const {
        return faces_vertices_uv_;
    }

    /**
     * @brief Retrieves the faces vertices UV of the soup.
     * @return Borrowed faces vertices UV reference, valid while the underlying storage is
     *     unchanged.
     */
    Span::XContainer<Span::Vec2F32>& FacesVerticesUv() {
        return faces_vertices_uv_;
    }

    /**
     * @brief Retrieves the loose edges indices of the soup.
     * @return Borrowed loose edges indices reference, valid while the underlying storage is
     *     unchanged.
     */
    [[nodiscard]] const Span::XContainer<uint32_t>& LooseEdgesIndices() const {
        return loose_edges_indices_;
    }

    /**
     * @brief Retrieves the loose edges indices of the soup.
     * @return Borrowed loose edges indices reference, valid while the underlying storage is
     *     unchanged.
     */
    [[nodiscard]] Span::XContainer<uint32_t>& LooseEdgesIndices() {
        return loose_edges_indices_;
    }

    /**
     * @brief Resizes the loose edges.
     * @param count Number of entries to process.
     */
    void ResizeLooseEdges(size_t count);

    /**
     * @brief Updates the vertices.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetVertices(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the vertices raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetVerticesRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetVertices(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the vertices normal.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetVerticesNormal(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the vertices normal raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetVerticesNormalRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetVerticesNormal(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the vertices color.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetVerticesColor(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the vertices color raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetVerticesColorRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetVerticesColor(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the vertices UV.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetVerticesUV(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the vertices UV raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetVerticesUVRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetVerticesUV(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the faces normal.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetFacesNormal(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the faces normal raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetFacesNormalRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetFacesNormal(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the faces indices.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetFacesIndices(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the faces indices raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetFacesIndicesRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetFacesIndices(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the faces vertices start.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetFacesVerticesStart(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the faces vertices start raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetFacesVerticesStartRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetFacesVerticesStart(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the faces vertices count.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetFacesVerticesCount(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the faces vertices count raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetFacesVerticesCountRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetFacesVerticesCount(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Updates the faces vertices UV.
     * @param buffer Start of the data buffer.
     * @param bufferSize Length of the buffer in bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    void SetFacesVerticesUV(void* buffer, size_t bufferSize, bool copy = false);

    /**
     * @brief Updates the faces vertices UV raw buffer.
     * @param buffer Start of the data buffer.
     */
    void SetFacesVerticesUVRawBuffer(XOS::TS::Base::RawBuffer* buffer) {
        if (buffer) {
            SetFacesVerticesUV(buffer->Buffer(), buffer->Size(), true);
        }
    }

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

    /**
     * @brief Transforms the with parameters.
     */
    void TransformWithParameters();

    /**
     * @brief Checks whether the soup contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Validates the soup invariants.
     * @param errorCode Error code or null when omitted.
     * @return True if the requested invariants hold.
     */
    bool Check(int* errorCode = nullptr) const;

    /**
     * @brief Counts the stored vertices.
     * @return Number of active vertices.
     */
    size_t VerticesCount() const;

    /**
     * @brief Counts the stored polygons.
     * @return Number of active polygons.
     */
    size_t FacesCount() const;

    /**
     * @brief Performs the compensate step for polygon soup.
     * @param facesNormal Flag controlling faces normal.
     * @param verticesNormal Flag controlling vertices normal.
     */
    void Compensate(bool facesNormal = false, bool verticesNormal = false);

    /**
     * @brief Tests whether the soup is all faces triangle.
     * @return True when the soup is all faces triangle.
     */
    bool IsAllFacesTriangle() const;

    /**
     * @brief Checks for vertices UV.
     * @return True if vertices UV is available.
     */
    bool HasVerticesUV() const;

    /**
     * @brief Checks for faces vertices UV.
     * @return True if faces vertices UV is available.
     */
    bool HasFacesVerticesUV() const;

    /**
     * @brief Checks for UV.
     * @return True if UV is available.
     */
    bool HasUV() const;

    /**
     * @brief Checks for vertices normal.
     * @return True if vertices normal is available.
     */
    bool HasVerticesNormal() const;

    /**
     * @brief Checks for faces normal.
     * @return True if faces normal is available.
     */
    bool HasFacesNormal() const;

    /**
     * @brief Calculates the faces vertices start if need.
     */
    void CalcFacesVerticesStartIfNeed();

    /**
     * @brief Calculates the faces vertices start.
     */
    void CalcFacesVerticesStart();

    /**
     * @brief Calculates the vertices normal if need.
     */
    void CalcVerticesNormalIfNeed();

    /**
     * @brief Calculates the vertices normal.
     */
    void CalcVerticesNormal();

    /**
     * @brief Calculates the faces normal if need.
     */
    void CalcFacesNormalIfNeed();

    /**
     * @brief Calculates the faces normal.
     */
    void CalcFacesNormal();

    /**
     * @brief Appends copies of the stored elements in their logical order.
     * @param target Target of the operation.
     * @return True if the requested operation succeeds.
     */
    bool CloneTo(Soup* target) const;

    /**
     * @brief Saves the file.
     * @param file Path of the file to process.
     * @return True on success, false if the input or operation is invalid.
     */
    bool SaveFile(const std::filesystem::path& file) const;

    /**
     * @brief Retrieves the duplicate of the soup.
     * @return Shared ownership of the resulting soup.
     */
    std::shared_ptr<Soup> Duplicate() const;

    /**
     * @brief Copies the current polygon buffers into an independent snapshot.
     * @return Shared ownership of the new snapshot.
     */
    std::shared_ptr<Soup> MakeSnapshot() const;

    /**
     * @brief Performs the bug checker step for polygon soup.
     */
    void BugChecker();
};

}

#endif

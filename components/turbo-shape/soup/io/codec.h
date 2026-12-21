/**
 * @file codec.h
 * @brief Shared checked parsing, geometry storage and per-format operations.
 */

#ifndef TS_SOUP_IO_CODEC_H
#define TS_SOUP_IO_CODEC_H

#include "io.h"
#include "base/io/mesh/codec.h"
#include "soup/soup.h"
#include "soup/tess/triangulator.h"

namespace XOS::TS::Detail::Model {

/**
 * @brief Supplies STEP precision controls and converts shared mesh storage to Soup.
 */
struct SoupGeometry : Geometry {
    /**
     * @brief Borrowed controls for one decode.
     */
    const SoupLoadOptions& options_;

    /**
     * @brief Applies the caller's limits to the common mesh reader.
     * @param options Read settings that outlive this candidate.
     */
    explicit SoupGeometry(const SoupLoadOptions& options)
        : Geometry(options.max_bytes_, options.max_elements_), options_(options) {
    }

    /**
     * @brief Copies all validated channels into an independent soup.
     * @return A new mesh with no borrowed pointers.
     */
    [[nodiscard]] std::shared_ptr<Soup> Finish();
};

/**
 * @brief Traverses actual face ranges, including nonpacked soups with optional starts.
 * @param soup Validated input.
 * @param visit Called with the first corner and degree of each polygon.
 */
inline void Faces(const Soup& soup, const auto& visit) {
    const auto starts = soup.FacesVerticesStart().View();
    size_t     offset = 0;
    for (size_t i = 0; i < soup.FacesCount(); ++i) {
        const auto count = soup.FacesVerticesCount()[i];
        Check(count >= 3, "Expected a polygon");
        visit(starts.empty() ? offset : starts[i], count);
        offset += count;
    }
}

/**
 * @brief Decodes static indexed polygons.
 * @param bytes Borrowed document.
 * @param format Indexed geometry syntax.
 * @param mesh Unpublished destination.
 */
void LoadIndexed(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Writes an indexed polygon document with no implicit triangulation.
 * @param soup Structurally validated source.
 * @param format Requested syntax.
 * @param bytes Private destination.
 */
void SaveIndexed(const Soup& soup, SoupFormat format, std::string& bytes);

/**
 * @brief Decodes Ply geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadPly(Text bytes, SoupFormat format, Geometry& mesh);

/**
 * @brief Encodes Ply geometry.
 * @param soup Structurally validated source.
 * @param format Requested encoding.
 * @param triangles Complete triangle stream for triangle-only formats.
 * @param bytes Private output.
 */
void SavePly(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes);

/**
 * @brief Decodes Step geometry from a bounded buffer.
 * @param bytes Input borrowed for this call.
 * @param format Selected encoding.
 * @param mesh Unpublished output.
 */
void LoadStep(Text bytes, SoupFormat format, SoupGeometry& mesh);

}

#endif

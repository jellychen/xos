/**
 * @file io-format-obj.cc
 * @brief Io format obj for halfedge mesh.
 */

#include "io-format-obj.h"

namespace XOS::TS::Surface {

/**
 * @brief Performs the obj reader step for halfedge connectivity.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param file Path of the file to process.
 * @throws IOException Failed to open file:.
 */
void ObjReader(Mesh& mesh, const std::filesystem::path& file) {
    std::array<char, 200> s;
    float                 x, y, z;
    std::vector<Vertex>   vertices;

    /*
     * Individual texture coordinates.
     */
    std::vector<TexCoord> allTexCoords;

    /*
     * Texture coordinates sorted for halfedges.
     */
    std::vector<int>           halfedgeTexIdx;
    HalfedgeProperty<TexCoord> texCoords    = mesh.EnsureHalfedgeProperty<TexCoord>("h:tex");
    bool                       withTexCoord = false;

    /*
     * Open file (in ASCII mode).
     */
    FILE* in = fopen(file.string().c_str(), "r");
    if (!in) {
        throw IOException("Failed to open file: " + file.string());
    }

    /*
     * Clear line once.
     */
    memset(s.data(), 0, 200);

    /*
     * Parse line by line (currently only supports vertex positions & faces.
     */
    while (in && !feof(in) && fgets(s.data(), 200, in)) {
        /*
         * Comment.
         */
        if (s[0] == '#' || isspace(s[0])) {
            continue;
        }

        /*
         * Vertex.
         */
        else if (strncmp(s.data(), "v ", 2) == 0) {
            if (sscanf(s.data(), "v %f %f %f", &x, &y, &z)) {
                mesh.AddVertex(Point(x, y, z));
            }
        }

        /*
         * Normal.
         */
        else if (strncmp(s.data(), "vn ", 3) == 0) {
            if (sscanf(s.data(), "vn %f %f %f", &x, &y, &z)) {
                /*
                 * Problematic as it can be either a vertex property when interpolated or a
                 * halfedge property for hard edges.
                 */
            }
        }

        /*
         * Texture coordinate.
         */
        else if (strncmp(s.data(), "vt ", 3) == 0) {
            if (sscanf(s.data(), "vt %f %f", &x, &y)) {
                allTexCoords.emplace_back(x, y);
            }
        }

        /*
         * Face.
         */
        else if (strncmp(s.data(), "f ", 2) == 0) {
            int   component(0);
            bool  endOfVertex(false);
            char *p0, *p1(s.data() + 1);

            vertices.clear();
            halfedgeTexIdx.clear();

            /*
             * Skip white-spaces.
             */
            while (*p1 == ' ') {
                ++p1;
            }

            while (p1) {
                p0 = p1;

                /*
                 * Overwrite next separator.
                 */

                /*
                 * Skip '/', '\n', ' ', '\0', '\r' <-- don't forget Windows.
                 */
                while (*p1 != '/' && *p1 != '\r' && *p1 != '\n' && *p1 != ' ' && *p1 != '\0') {
                    ++p1;
                }

                /*
                 * Detect end of vertex.
                 */
                if (*p1 != '/') {
                    endOfVertex = true;
                }

                /*
                 * Replace separator by '\0'.
                 */
                if (*p1 != '\0') {
                    *p1 = '\0';

                    /*
                     * Point to next token.
                     */
                    p1++;
                }

                /*
                 * Detect end of line and break.
                 */
                if (*p1 == '\0' || *p1 == '\n') {
                    p1 = nullptr;
                }

                /*
                 * Read next vertex component.
                 */
                if (*p0 != '\0') {
                    switch (component) {
                    case 0: {
                        int idx = atoi(p0);
                        if (idx < 0) {
                            idx = mesh.VerticesCount() + idx + 1;
                        }
                        vertices.emplace_back(idx - 1);
                        break;
                    }

                    case 1: {
                        int idx = atoi(p0) - 1;
                        halfedgeTexIdx.push_back(idx);
                        withTexCoord = true;
                        break;
                    }

                    case 2: break;
                    }
                }

                ++component;

                if (endOfVertex) {
                    component   = 0;
                    endOfVertex = false;
                }
            }

            Face f = mesh.AddFace(vertices);

            /*
             * Add texture coordinates.
             */
            if (withTexCoord && f.IsValid()) {
                auto     hFit = mesh.Halfedges(f);
                auto     hEnd = hFit;
                unsigned vIdx = 0;
                do {
                    texCoords.Set(*hFit, allTexCoords.at(halfedgeTexIdx.at(vIdx)));
                    ++vIdx;
                    ++hFit;
                } while (hFit != hEnd);
            }
        }

        /*
         * Clear line.
         */
        memset(s.data(), 0, 200);
    }

    if (!withTexCoord) {
        mesh.RemoveHalfedgeProperty(texCoords);
    }

    fclose(in);
}

/**
 * @brief Performs the obj writer step for halfedge connectivity.
 * @param mesh Read-only surface mesh.
 * @param file Path of the file to process.
 * @param flags Flags selecting the requested behavior.
 * @throws IOException Failed to open file:.
 */
void ObjWriter(const Mesh& mesh, const std::filesystem::path& file, const IOFlags& flags) {
    FILE* out = fopen(file.string().c_str(), "w");
    if (!out) {
        throw IOException("Failed to open file: " + file.string());
    }

    /*
     * Comment.
     */
    fprintf(out, "# OBJ export from Turbo Shape\n");

    /*
     * Write vertices.
     */
    auto points = mesh.GetVertexProperty<Point>("v:point");
    for (auto v : mesh.Vertices()) {
        const Point& p = points[v];
        fprintf(out, "v %.10f %.10f %.10f\n", p[0], p[1], p[2]);
    }

    /*
     * Write normals.
     */
    auto normals = mesh.GetVertexProperty<Normal>("v:normal");
    if (normals && flags.use_vertex_normals_) {
        for (auto v : mesh.Vertices()) {
            const Normal& n = normals[v];
            fprintf(out, "vn %.10f %.10f %.10f\n", n[0], n[1], n[2]);
        }
    }

    /*
     * Write texture coordinates.
     */
    auto texCoords = mesh.GetHalfedgeProperty<TexCoord>("h:tex");
    if (texCoords && flags.use_halfedge_texcoords_) {
        for (auto h : mesh.Halfedges()) {
            const TexCoord& pt = texCoords[h];
            fprintf(out, "vt %.10f %.10f\n", pt[0], pt[1]);
        }
    }

    /*
     * Write faces.
     */
    for (auto f : mesh.Faces()) {
        fprintf(out, "f");

        auto h = mesh.Halfedges(f);
        for (auto v : mesh.Vertices(f)) {
            auto idx = v.Index() + 1;
            fprintf(out, " %d//%d", idx, idx);
        }
        fprintf(out, "\n");
    }

    fclose(out);
}

}

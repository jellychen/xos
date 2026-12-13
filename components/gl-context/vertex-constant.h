/**
 * @file vertex-constant.h
 * @brief Type-correct readback of context-wide generic attribute values.
 */

#ifndef XOS_GL_CONTEXT_VERTEX_CONSTANT_H
#define XOS_GL_CONTEXT_VERTEX_CONSTANT_H

#include "dispatch.h"

#if XOS_GL >= 30 || XOS_GLES >= 30
#include <array>
#include <variant>

namespace XOS::GL::Detail {

/**
 * @brief The original setter determines the only valid getter for a current value.
 */
struct VertexConstant {
    /**
     * @brief Inactive locations carry no scalar payload.
     */
    std::variant<
        std::monostate,
        std::array<GLfloat, 4>,
        std::array<GLint, 4>,
        std::array<GLuint, 4>
#if XOS_GL >= 41
        ,
        std::array<GLdouble, 4>
#endif
        >
        value_;

    /**
     * @brief Checks availability before issuing any typed getter.
     * @param type Requested scalar kind.
     * @return True if the selected API can read and set the value.
     */
    static bool Supports(AttributeType type) noexcept {
        switch (type) {
        case AttributeType::SKIP:
        case AttributeType::FLOAT:
        case AttributeType::INT:
        case AttributeType::UNSIGNED_INT: return true;
        case AttributeType::DOUBLE:       return XOS_GL >= 41;
        }
        return false;
    }

    /**
     * @brief Saves one explicitly typed constant.
     * @param gl Current driver dispatch.
     * @param location Generic attribute index.
     * @param type Original setter kind validated by Supports.
     */
    void Capture(const Dispatch& gl, GLuint location, AttributeType type) {
        switch (type) {
        case AttributeType::SKIP: value_.emplace<0>(); break;
        case AttributeType::FLOAT:
            gl.GetVertexAttribfv_(location, GL_CURRENT_VERTEX_ATTRIB, value_.emplace<1>().data());
            break;
        case AttributeType::INT:
            gl.GetVertexAttribIiv_(location, GL_CURRENT_VERTEX_ATTRIB, value_.emplace<2>().data());
            break;
        case AttributeType::UNSIGNED_INT:
            gl.GetVertexAttribIuiv_(location, GL_CURRENT_VERTEX_ATTRIB, value_.emplace<3>().data());
            break;
        case AttributeType::DOUBLE:
#if XOS_GL >= 41
            gl.GetVertexAttribLdv_(location, GL_CURRENT_VERTEX_ATTRIB, value_.emplace<4>().data());
#endif
            break;
        }
    }

    /**
     * @brief Replays a constant with the matching scalar entry point.
     * @param gl Current driver dispatch.
     * @param location Generic attribute index.
     */
    void Apply(const Dispatch& gl, GLuint location) const noexcept {
        switch (value_.index()) {
        case 1: gl.VertexAttrib4fv_(location, std::get<1>(value_).data()); break;
        case 2: gl.VertexAttribI4iv_(location, std::get<2>(value_).data()); break;
        case 3: gl.VertexAttribI4uiv_(location, std::get<3>(value_).data()); break;
#if XOS_GL >= 41
        case 4: gl.VertexAttribL4dv_(location, std::get<4>(value_).data()); break;
#endif
        default: break;
        }
    }

    /**
     * @brief Compares type and value, including skipped locations.
     * @param other Readback of the same location.
     * @return True when both representations match.
     */
    bool operator==(const VertexConstant& other) const noexcept = default;
};
}
#endif
#endif

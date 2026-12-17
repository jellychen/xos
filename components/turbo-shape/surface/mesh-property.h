/**
 * @file mesh-property.h
 * @brief Typed access to paged attributes by vertex, halfedge, face and edge handles.
 */

#ifndef TS_SURFACE_MESH_PROPERTY_H
#define TS_SURFACE_MESH_PROPERTY_H

#include "vertex.h"
#include "edge.h"
#include "face.h"
#include "halfedge.h"
#include "properties.h"

namespace XOS::TS::Surface {

/**
 * @brief Uses typed mesh handles to read property slots and request writable pages.
 */
template <class Element, class T>
class ElementProperty : public Property<T> {
public:

    /**
     * @brief Initializes the element property with its default state.
     */
    ElementProperty() = default;

    /**
     * @brief Initializes the element property from the supplied parameters.
     * @param property Property.
     */
    explicit ElementProperty(Property<T> property) : Property<T>(property) {
    }

    /**
     * @brief Stores the supplied element property value.
     * @param key Handle identifying the property slot.
     * @param value Value to store or compare.
     */
    void Set(Element key, const T& value) {
        Property<T>::Set(key.Index(), value);
    }

    /**
     * @brief Accesses a property slot and detaches shared storage before a requested write.
     * @param key Handle identifying the property slot.
     * @param forWrite Whether to detach shared storage before returning mutable access.
     * @return Reference to the requested property slot.
     */
    T& operator()(Element key, bool forWrite = true) {
        return Property<T>::operator()(key.Index(), forWrite);
    }

    /**
     * @brief Replaces an existing entry without changing its slot.
     * @param key Handle identifying the property slot.
     * @param value Value to store or compare.
     */
    void Overwrite(Element key, const T& value) {
        Property<T>::Overwrite(key.Index(), value);
    }

    /**
     * @brief Reads the property at the given mesh element without detaching shared storage.
     * @param key Handle identifying the property slot.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    [[nodiscard]] const T& operator[](Element key) const {
        return Property<T>::operator[](key.Index());
    }
};

template <class T>
using VertexProperty = ElementProperty<Vertex, T>;

template <class T>
using HalfedgeProperty = ElementProperty<Halfedge, T>;

template <class T>
using FaceProperty = ElementProperty<Face, T>;

template <class T>
using EdgeProperty = ElementProperty<Edge, T>;

}

#endif

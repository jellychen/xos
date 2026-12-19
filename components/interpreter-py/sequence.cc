/**
 * @file sequence.cc
 * @brief Implements single-allocation sequence construction and direct dictionary iteration.
 */

#include "sequence.h"

#include <Python.h>

#include <stdexcept>

namespace XOS::Python::Detail {

/**
 * @brief Allocate all slots in one operation.
 * @param size Element count.
 * @param tuple Select immutable output when true.
 * @return Unpublished sequence.
 * @throws Error On allocation failure.
 */
Owned NewSequence(std::size_t size, bool tuple) {
    return Check(tuple ? PyTuple_New(size) : PyList_New(size));
}

/**
 * @brief Populate an empty slot without incrementing its element's reference count.
 * @param sequence New list or tuple.
 * @param index Valid slot.
 * @param value Element consumed exactly once.
 */
void Fill(Handle sequence, std::size_t index, Owned value) noexcept {
    if (PyTuple_Check(sequence)) {
        PyTuple_SET_ITEM(sequence, index, value.Take());
    } else {
        PyList_SET_ITEM(sequence, index, value.Take());
    }
}

/**
 * @brief Accept built-in sequences without invoking arbitrary iterators.
 * @param sequence Borrowed argument.
 * @return Number of elements.
 * @throws std::invalid_argument For a non-sequence.
 */
std::size_t Count(Handle sequence) {
    if (PyList_Check(sequence)) {
        return PyList_GET_SIZE(sequence);
    }
    if (PyTuple_Check(sequence)) {
        return PyTuple_GET_SIZE(sequence);
    }
    throw std::invalid_argument("expected list or tuple");
}

/**
 * @brief Check mutable list bounds and directly index immutable tuples.
 * @param sequence Validated input sequence.
 * @param index Index smaller than the original count.
 * @return Borrowed element.
 * @throws Error If the list has shrunk.
 */
Handle Element(Handle sequence, std::size_t index) {
    if (PyTuple_Check(sequence)) {
        return PyTuple_GET_ITEM(sequence, index);
    }

    /*
     * A nested conversion can run Python and change the original list.
     */
    Handle item = PyList_GetItem(sequence, index);
    if (!item) {
        Raise();
    }
    return item;
}

/**
 * @brief Allocate a dictionary with no entries.
 * @return Owned dictionary.
 * @throws Error On allocation failure.
 */
Owned Dictionary() {
    return Check(PyDict_New());
}

/**
 * @brief Assign through the Python mapping protocol.
 * @param mapping Destination container.
 * @param key Borrowed key.
 * @param value Borrowed value.
 * @throws Error If assignment fails.
 */
void SetItem(Handle mapping, Handle key, Handle value) {
    if (PyObject_SetItem(mapping, key, value) < 0) {
        Raise();
    }
}

/**
 * @brief Advance over dictionary storage without allocating an iterator object.
 * @param mapping Input dictionary.
 * @param position Cursor updated by Python.
 * @param key Borrowed key on success.
 * @param value Borrowed value on success.
 * @return True when another entry is available.
 * @throws std::invalid_argument For an incompatible input.
 */
bool Next(Handle mapping, std::ptrdiff_t& position, Handle& key, Handle& value) {
    if (!PyDict_Check(mapping)) {
        throw std::invalid_argument("expected dict");
    }

    /*
     * Keep the platform's exact signed size type at the VM boundary.
     */
    Py_ssize_t cursor = position;
    const bool found  = PyDict_Next(mapping, &cursor, &key, &value) != 0;
    position          = cursor;
    return found;
}

}

/**
 * @file sequence.h
 * @brief Supplies direct list, tuple and dictionary operations to typed conversions.
 */

#ifndef COMPONENTS_INTERPRETER_PY_SEQUENCE_H
#define COMPONENTS_INTERPRETER_PY_SEQUENCE_H

#include "handle.h"

#include <cstddef>

namespace XOS::Python::Detail {

/**
 * @brief Allocate an unpublished sequence with empty slots.
 * @param size Number of slots to initialize.
 * @param tuple True for tuples, false for lists.
 * @return Owned sequence that must be filled before publication.
 * @throws Error On allocation failure.
 */
[[nodiscard]] Owned NewSequence(std::size_t size, bool tuple);

/**
 * @brief Transfer one reference into a fresh sequence slot.
 * @param sequence Unpublished list or tuple.
 * @param index Valid uninitialized slot.
 * @param value Element transferred to the sequence.
 */
void Fill(Handle sequence, std::size_t index, Owned value) noexcept;

/**
 * @brief Validate the input sequence before indexed conversion.
 * @param sequence Borrowed input.
 * @return Element count of a list or tuple.
 * @throws std::invalid_argument For other object types.
 */
[[nodiscard]] std::size_t Count(Handle sequence);

/**
 * @brief Retrieve one sequence element.
 * @param sequence List or tuple validated by Count.
 * @param index Zero-based element index.
 * @return Borrowed reference valid until the next mutation.
 * @throws Error If the element disappeared during conversion.
 */
[[nodiscard]] Handle Element(Handle sequence, std::size_t index);

/**
 * @brief Allocate an empty dictionary.
 * @return Owned dictionary.
 * @throws Error On allocation failure.
 */
[[nodiscard]] Owned Dictionary();

/**
 * @brief Set a mapping entry, retaining its inputs on success.
 * @param mapping Borrowed mapping.
 * @param key Borrowed hashable key.
 * @param value Borrowed value.
 * @throws Error If the mapping rejects the assignment.
 */
void SetItem(Handle mapping, Handle key, Handle value);

/**
 * @brief Iterate dictionary entries directly without creating a list of pairs.
 * @param mapping Borrowed dictionary.
 * @param position Opaque cursor initialized to zero.
 * @param key Receives the borrowed key on success.
 * @param value Receives the borrowed value on success.
 * @return False at the end of the dictionary.
 * @throws std::invalid_argument For a non-dictionary.
 */
[[nodiscard]] bool Next(Handle mapping, std::ptrdiff_t& position, Handle& key, Handle& value);

}

#endif

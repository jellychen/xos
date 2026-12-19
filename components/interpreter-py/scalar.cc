/**
 * @file scalar.cc
 * @brief Implements checked scalar conversions under the caller's Python lock.
 */

#include "scalar.h"

#include <Python.h>

#include <stdexcept>

namespace XOS::Python::Detail {
namespace {

/**
 * @brief Exclude Boolean subclasses of int before integer conversion.
 * @param value Borrowed argument.
 * @throws std::invalid_argument For non-integer inputs.
 */
void RequireInteger(Handle value) {
    if (!PyLong_Check(value) || PyBool_Check(value)) [[unlikely]] {
        throw std::invalid_argument("expected int");
    }
}

}

/**
 * @brief Compare the singleton by identity.
 * @param value Borrowed object.
 * @return True for None.
 */
bool IsNone(Handle value) noexcept {
    return value == Py_None;
}

/**
 * @brief Avoid calling arbitrary truth-test methods.
 * @param value Borrowed object.
 * @return Native truth value.
 * @throws std::invalid_argument For inputs other than True and False.
 */
bool ReadBool(Handle value) {
    if (!PyBool_Check(value)) {
        throw std::invalid_argument("expected bool");
    }
    return value == Py_True;
}

/**
 * @brief Preserve a valid minus one while checking the overflow sentinel.
 * @param value Borrowed integer.
 * @return Signed 64-bit value.
 * @throws std::exception For type or range errors.
 */
#if defined(__clang__)
[[clang::always_inline]]
#endif
std::int64_t ReadSigned(Handle value) {
    RequireInteger(value);

    /*
     * Use the native word path on LP64 platforms.
     */
    const auto result = sizeof(long) == 8 ? PyLong_AsLong(value) : PyLong_AsLongLong(value);
    if (result == -1 && PyErr_Occurred()) [[unlikely]] {
        Raise();
    }
    return result;
}

/**
 * @brief Preserve all unsigned bits and reject negative inputs.
 * @param value Borrowed integer.
 * @return Unsigned 64-bit value.
 * @throws std::exception For type or range errors.
 */
#if defined(__clang__)
[[clang::always_inline]]
#endif
std::uint64_t ReadUnsigned(Handle value) {
    RequireInteger(value);

    /*
     * The largest unsigned value is both valid data and the error sentinel.
     */
    const auto result = PyLong_AsUnsignedLongLong(value);
    if (result == UINT64_MAX && PyErr_Occurred()) [[unlikely]] {
        Raise();
    }
    return result;
}

/**
 * @brief Read a float directly or convert a checked integer.
 * @param value Borrowed number.
 * @return Double precision value.
 * @throws std::exception For type or range errors.
 */
double ReadNumber(Handle value) {
    if (PyFloat_Check(value)) {
        return PyFloat_AS_DOUBLE(value);
    }
    RequireInteger(value);

    /*
     * Python integers may exceed the exponent range of a double.
     */
    const double result = PyLong_AsDouble(value);
    if (result == -1.0 && PyErr_Occurred()) {
        Raise();
    }
    return result;
}

/**
 * @brief Keep the encoded bytes alive until the native invocation finishes.
 * @param value Borrowed string.
 * @return Borrowed Unicode cache or an owned legacy encoding.
 * @throws std::exception For type or encoding errors.
 */
Text ReadText(Handle value) {
    if (!PyUnicode_Check(value)) {
        throw std::invalid_argument("expected str");
    }
#if PY_VERSION_HEX >= 0x03030000
    /*
     * An explicit byte count preserves embedded nulls in the cached string.
     */
    Py_ssize_t  size = 0;
    const char* data = PyUnicode_AsUTF8AndSize(value, &size);
    if (!data) {
        Raise();
    }
    return {
        {data, static_cast<std::size_t>(size)},
        {}
    };
#else
    /*
     * Older runtimes return a separate bytes object for every encoding.
     */
    auto bytes = Check(PyUnicode_AsUTF8String(value));
    return {
        {PyBytes_AS_STRING(bytes.Get()), static_cast<std::size_t>(PyBytes_GET_SIZE(bytes.Get()))},
        std::move(bytes)
    };
#endif
}

/**
 * @brief View immutable bytes without exporting resizable storage.
 * @param value Borrowed input.
 * @return Span pinned by the input.
 * @throws std::invalid_argument For non-bytes inputs.
 */
std::span<const std::byte> ReadBytes(Handle value) {
    if (!PyBytes_Check(value)) {
        throw std::invalid_argument("expected bytes");
    }
    return {
        reinterpret_cast<const std::byte*>(PyBytes_AS_STRING(value)),
        static_cast<std::size_t>(PyBytes_GET_SIZE(value))};
}

/**
 * @brief Give the caller an owned null reference.
 * @return Strong reference to None.
 */
Owned None() noexcept {
    return Retain(Py_None);
}

/**
 * @brief Select one of the two Boolean singletons.
 * @param value Host Boolean.
 * @return Owned Boolean reference.
 */
Owned WriteBool(bool value) noexcept {
    return Retain(value ? Py_True : Py_False);
}

/**
 * @brief Construct an integer with the signed host width.
 * @param value Signed input.
 * @return New reference or null with the original Python allocation error.
 */
Handle WriteSigned(std::int64_t value) noexcept {
    if constexpr (sizeof(long) == 8) {
        return PyLong_FromLong(static_cast<long>(value));
    }
    return PyLong_FromLongLong(value);
}

/**
 * @brief Preserve the full unsigned range.
 * @param value Unsigned input.
 * @return New reference or null with the original Python allocation error.
 */
Handle WriteUnsigned(std::uint64_t value) noexcept {
    return PyLong_FromUnsignedLongLong(value);
}

/**
 * @brief Construct a Python float.
 * @param value Native number.
 * @return New reference or null with the original Python allocation error.
 */
Handle WriteNumber(double value) noexcept {
    return PyFloat_FromDouble(value);
}

/**
 * @brief Decode exactly the specified number of bytes.
 * @param value UTF-8 text, possibly empty.
 * @return Owned Unicode reference.
 * @throws Error For invalid input or allocation failure.
 */
Owned WriteText(std::string_view value) {
    return Check(PyUnicode_DecodeUTF8(value.empty() ? "" : value.data(), value.size(), nullptr));
}

/**
 * @brief Copy binary input without treating it as text.
 * @param value Borrowed host bytes.
 * @return Owned binary reference.
 * @throws Error On allocation failure.
 */
Owned WriteBytes(std::span<const std::byte> value) {
    return Check(
        PyBytes_FromStringAndSize(reinterpret_cast<const char*>(value.data()), value.size()));
}

}

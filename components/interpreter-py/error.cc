/**
 * @file error.cc
 * @brief Translates Python exceptions without printing them or terminating the host.
 */

#include "error.h"

#include <Python.h>

namespace XOS::Python {
namespace {

/**
 * @brief Format a traceback without recursively translating errors from user formatting hooks.
 * @param value Normalized exception borrowed under the lock.
 * @return UTF-8 traceback or the original exception type when formatting fails.
 */
std::string Format(Detail::Handle value) {
    /*
     * Formatting is confined to the error path. A broken import or __str__ must never
     * replace the exception being transported through C++.
     */
    Detail::Owned module(PyImport_ImportModule("traceback"));
    Detail::Owned format(
        module ? PyObject_GetAttrString(module.Get(), "format_exception") : nullptr);
    Detail::Owned trace(PyException_GetTraceback(value));
    Detail::Owned lines(
        format ? PyObject_CallFunctionObjArgs(
                     format.Get(),
                     reinterpret_cast<Detail::Handle>(Py_TYPE(value)),
                     value,
                     trace ? trace.Get() : Py_None,
                     nullptr)
               : nullptr);
    Detail::Owned separator(lines ? PyUnicode_FromString("") : nullptr);
    Detail::Owned message(separator ? PyUnicode_Join(separator.Get(), lines.Get()) : nullptr);
    Detail::Owned bytes(
        message ? PyUnicode_AsEncodedString(message.Get(), "utf-8", "replace") : nullptr);
    if (!bytes) {
        PyErr_Clear();
        return Py_TYPE(value)->tp_name;
    }
    return {
        PyBytes_AS_STRING(bytes.Get()), static_cast<std::size_t>(PyBytes_GET_SIZE(bytes.Get()))};
}

}

/**
 * @brief Retain a normalized exception for C++ inspection or Python rethrow.
 * @param value Exception reference transferred into the diagnostic.
 * @param diagnostic Formatted traceback.
 */
Error::Error(Detail::Owned value, const std::string& diagnostic)
    : std::runtime_error(diagnostic),
      value_(std::move(value)),
      type_(Py_TYPE(Detail::Borrow(value_))->tp_name) {
}

/**
 * @brief Reinstate the original exception instead of reducing it to message text.
 */
void Error::Restore() const noexcept {
    PyErr_SetObject(reinterpret_cast<PyObject*>(Py_TYPE(value_.handle_)), value_.handle_);
}

/**
 * @brief Fetch and clear the pending exception before importing the traceback formatter.
 * @throws Error With the normalized Python exception.
 * @throws std::runtime_error If a backend operation failed without setting an exception.
 */
void Detail::Raise() {
#if PY_VERSION_HEX >= 0x030C0000
    /*
     * Recent versions already attach the traceback to the normalized exception.
     */
    Owned value(PyErr_GetRaisedException());
#else
    /*
     * Earlier runtimes expose three separate owned references, possibly unnormalized.
     */
    Handle type      = nullptr;
    Handle instance  = nullptr;
    Handle traceback = nullptr;
    PyErr_Fetch(&type, &instance, &traceback);
    PyErr_NormalizeException(&type, &instance, &traceback);
    Owned value(instance);
    if (value && traceback) {
        PyException_SetTraceback(value.Get(), traceback);
    }
    Py_XDECREF(type);
    Py_XDECREF(traceback);
#endif
    if (!value) {
        throw std::runtime_error("Python call failed without an exception");
    }

    /*
     * Format before moving the only owning reference into the exception.
     */
    const auto diagnostic = Format(value.Get());
    throw Error(std::move(value), diagnostic);
}

}

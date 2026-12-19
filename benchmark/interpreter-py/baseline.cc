/**
 * @file baseline.cc
 * @brief Handwritten CPython control with the same argument validation and ownership rules.
 */

#include "baseline.h"

#include <Python.h>

#include <limits>
#include <stdexcept>

namespace XOS::Python::Benchmark {
namespace {

/**
 * @brief Match the binding's strict signed integer conversion.
 * @param input Borrowed operand.
 * @param output Receives an exact 32-bit integer on success.
 * @return False with a Python exception on invalid input.
 */
bool ReadInt(PyObject* input, int& output) {
    if (!PyLong_Check(input) || PyBool_Check(input)) {
        PyErr_SetString(PyExc_TypeError, "expected int");
        return false;
    }

    /*
     * Check both the VM overflow sentinel and the destination width.
     */
    const auto value = sizeof(long) == 8 ? PyLong_AsLong(input) : PyLong_AsLongLong(input);
    if (value == -1 && PyErr_Occurred()) {
        return false;
    }
    if (value < std::numeric_limits<int>::min() || value > std::numeric_limits<int>::max()) {
        PyErr_SetString(PyExc_OverflowError, "integer out of range");
        return false;
    }
    output = static_cast<int>(value);
    return true;
}

/**
 * @brief Perform the same checked addition directly at the CPython entry point.
 * @param self Unused bound receiver.
 * @param args Borrowed positional inputs.
 * @param count Number of arguments supplied by the VM.
 * @return New Python integer or null with an exception.
 */
PyObject* RawAdd(PyObject* self, PyObject* const* args, Py_ssize_t count) {
    static_cast<void>(self);
    if (count != 2) {
        return PyErr_Format(PyExc_TypeError, "expected two arguments");
    }

    /*
     * The operands are converted once, exactly as in the C++ binding.
     */
    int left  = 0;
    int right = 0;
    if (!ReadInt(args[0], left) || !ReadInt(args[1], right)) {
        return nullptr;
    }
    if constexpr (sizeof(long) == 8) {
        return PyLong_FromLong(static_cast<long>(Add(left, right)));
    }
    return PyLong_FromLongLong(Add(left, right));
}

/**
 * @brief Call one cached Python target with fresh integer references.
 * @param target Borrowed Python callable.
 * @param index Iteration index selecting a small integer.
 * @return Converted result or minus one on a benchmark failure.
 */
int Invoke(PyObject* target, int index) {
    /*
     * Include the scratch slot and reference management used by the binding.
     */
    PyObject* args[] = {nullptr, PyLong_FromLong(index & 127), PyLong_FromLong(2)};
    PyObject* result =
        args[1] && args[2]
            ? PyObject_Vectorcall(target, args + 1, 2 | PY_VECTORCALL_ARGUMENTS_OFFSET, nullptr)
            : nullptr;
    int        value   = 0;
    const bool success = result && ReadInt(result, value);
    Py_XDECREF(result);
    Py_XDECREF(args[2]);
    Py_XDECREF(args[1]);
    return success ? value : -1;
}

}

/**
 * @brief Expose the C API control to the same Python loop as the generated binding.
 * @throws std::runtime_error If the main module or callable cannot be created.
 */
void InstallBaseline() {
    /*
     * The built-in function borrows its method definition for the process lifetime.
     */
    static PyMethodDef definition = {
        "raw_add",
        reinterpret_cast<PyCFunction>(reinterpret_cast<void (*)()>(RawAdd)),
        METH_FASTCALL,
        nullptr};
    PyObject* module   = PyImport_AddModule("__main__");
    PyObject* function = PyCFunction_NewEx(&definition, nullptr, nullptr);
    if (!module || !function || PyObject_SetAttrString(module, "raw_add", function) < 0) {
        Py_XDECREF(function);
        throw std::runtime_error("cannot install handwritten baseline");
    }
    Py_DECREF(function);
}

/**
 * @brief Measure raw vectorcall with the same lock frequency as the corresponding host loop.
 * @param batch True for a single attachment across the sample.
 * @return Accumulated results checked outside the timed loop.
 * @throws std::runtime_error On any failed call.
 */
std::int64_t RunBaseline(bool batch) {
    /*
     * Resolve once per sample. The main module keeps the target alive across lock releases.
     */
    auto      state  = PyGILState_Ensure();
    PyObject* module = PyImport_AddModule("__main__");
    PyObject* target = module ? PyObject_GetAttrString(module, "python_add") : nullptr;
    if (!target) {
        PyGILState_Release(state);
        throw std::runtime_error("cannot resolve Python baseline");
    }
    if (!batch) {
        PyGILState_Release(state);
    }

    /*
     * Both loops use the same changing operand and checksum.
     */
    std::int64_t sum = 0;
    for (int index = 0; index < kIterations; ++index) {
        if (!batch) {
            state = PyGILState_Ensure();
        }
        const int value = Invoke(target, index);
        if (!batch) {
            PyGILState_Release(state);
        }
        if (value < 0) {
            sum = -1;
            break;
        }
        sum += value;
    }
    if (!batch) {
        state = PyGILState_Ensure();
    }
    Py_DECREF(target);
    PyGILState_Release(state);
    if (sum < 0) {
        throw std::runtime_error("handwritten vectorcall failed");
    }
    return sum;
}

}

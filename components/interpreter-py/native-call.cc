/**
 * @file native-call.cc
 * @brief Installs signature-specific callback addresses into Python's method table.
 */

#include "native-call.h"

#include "error.h"

#include <Python.h>

namespace XOS::Python::Detail {
namespace {

/**
 * @brief Stable metadata retained by the built-in function, including after a global rebind.
 */
struct Callback final {
    /**
     * @brief Storage backing the borrowed method name.
     */
    std::string name_;

    /**
     * @brief Concrete closure, empty for a compile-time binding.
     */
    std::shared_ptr<void> target_;

    /**
     * @brief CPython borrows this definition for the entire life of the function.
     */
    PyMethodDef definition_{};

#if PY_VERSION_HEX < 0x03070000
    /**
     * @brief Legacy runtimes pass a tuple to a shared compatibility adapter.
     */
    Entry entry_ = nullptr;
#endif
};

/**
 * @brief Recover private metadata from a built-in function's fixed receiver.
 * @param self Private capsule retained by the built-in function.
 * @return Metadata borrowed until the function is released.
 */
Callback* GetCallback(Handle self) noexcept {
#if PY_VERSION_HEX >= 0x03010000
    return static_cast<Callback*>(PyCapsule_GetPointer(self, nullptr));
#else
    return static_cast<Callback*>(PyCObject_AsVoidPtr(self));
#endif
}

#if PY_VERSION_HEX < 0x03070000
/**
 * @brief Forward tuple storage on runtimes predating positional fast calls.
 * @param self Private metadata owner.
 * @param args Positional argument tuple.
 * @return New result or null with a pending exception.
 */
Handle LegacyCall(Handle self, Handle args) noexcept {
    return GetCallback(self)->entry_(
        self, reinterpret_cast<PyTupleObject*>(args)->ob_item, PyTuple_GET_SIZE(args));
}
#endif

}

/**
 * @brief Make the specialized entry point the VM's direct call target where supported.
 * @param name UTF-8 name copied into stable storage.
 * @param entry Compiled positional adapter or null for a dynamic call.
 * @param dynamic Keyword-aware adapter or null for fixed positional calls.
 * @param target Optional captured state transferred into the private owner.
 * @return Owned built-in function.
 * @throws std::exception On invalid input or allocation failure.
 */
Owned Function(
    std::string_view      name,
    Entry                 entry,
    DynamicEntry          dynamic,
    std::shared_ptr<void> target) {
    if (name.empty() || name.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("invalid native function name");
    }

    /*
     * Keep the method table and its character storage at fixed addresses. The capsule
     * owns both even when the original context has already released its globals.
     */
    auto callback                 = std::make_unique<Callback>();
    callback->name_               = name;
    callback->target_             = std::move(target);
    callback->definition_.ml_name = callback->name_.c_str();
    if (dynamic) {
        callback->definition_.ml_flags = METH_VARARGS | METH_KEYWORDS;
        callback->definition_.ml_meth =
            reinterpret_cast<PyCFunction>(reinterpret_cast<void (*)()>(dynamic));
    } else {
#if PY_VERSION_HEX >= 0x03070000
        static_assert(std::same_as<Py_ssize_t, std::ptrdiff_t>);
        callback->definition_.ml_flags = METH_FASTCALL;
        callback->definition_.ml_meth =
            reinterpret_cast<PyCFunction>(reinterpret_cast<void (*)()>(entry));
#else
        callback->entry_               = entry;
        callback->definition_.ml_flags = METH_VARARGS;
        callback->definition_.ml_meth  = LegacyCall;
#endif
    }

#if PY_VERSION_HEX >= 0x03010000
    auto owner = Check(
        PyCapsule_New(callback.get(), nullptr, [](Handle self) { delete GetCallback(self); }));
#else
    auto owner = Check(PyCObject_FromVoidPtr(
        callback.get(), [](void* data) { delete static_cast<Callback*>(data); }));
#endif
    auto* definition = &callback.release()->definition_;
    return Check(PyCFunction_NewEx(definition, owner.Get(), nullptr));
}

/**
 * @brief Fetch the concrete callable without copying its shared owner.
 * @param self Fixed built-in function receiver.
 * @return Borrowed storage, valid until the call returns.
 */
void* Target(Handle self) noexcept {
    return GetCallback(self)->target_.get();
}

/**
 * @brief Reject the call before the generated adapter indexes the argument array.
 * @param expected Required positional count.
 * @param actual Supplied positional count.
 * @return Null with a Python TypeError pending.
 */
Handle WrongArity(std::size_t expected, std::ptrdiff_t actual) noexcept {
    return PyErr_Format(
        PyExc_TypeError,
        "expected %zd positional arguments, got %zd",
        static_cast<Py_ssize_t>(expected),
        static_cast<Py_ssize_t>(actual));
}

/**
 * @brief Keep C++ unwinding inside the binding and preserve nested Python errors.
 * @return Null with a Python exception pending.
 */
Handle TranslateException() noexcept {
    try {
        throw;
    } catch (const Error& error) {
        error.Restore();
    } catch (const std::bad_alloc&) {
        PyErr_NoMemory();
    } catch (const std::invalid_argument& error) {
        PyErr_SetString(PyExc_TypeError, error.what());
    } catch (const std::overflow_error& error) {
        PyErr_SetString(PyExc_OverflowError, error.what());
    } catch (const std::out_of_range& error) {
        PyErr_SetString(PyExc_IndexError, error.what());
    } catch (const std::exception& error) {
        PyErr_SetString(PyExc_RuntimeError, error.what());
    } catch (...) {
        PyErr_SetString(PyExc_RuntimeError, "unknown C++ exception");
    }
    return nullptr;
}

}

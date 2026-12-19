/**
 * @file object.cc
 * @brief Implements reference ownership, Python protocols and stack-based calls.
 */

#include "object.h"

#include <Python.h>

namespace XOS::Python {

#if PY_VERSION_HEX < 0x03090000
namespace {

/**
 * @brief Build the tuple required by runtimes without public vectorcall support.
 * @param callable Borrowed call target.
 * @param args Borrowed positional inputs.
 * @param count Number of inputs.
 * @return Owned result.
 * @throws Error On allocation or call failure.
 */
Detail::Owned LegacyCall(Detail::Handle callable, Detail::Handle* args, std::size_t count) {
    /*
     * The tuple steals a separate reference to each borrowed argument.
     */
    auto tuple = Detail::NewSequence(count, true);
    for (std::size_t index = 0; index < count; ++index) {
        Detail::Fill(tuple.Get(), index, Detail::Retain(args[index]));
    }
    return Detail::Check(PyObject_CallObject(callable, tuple.Get()));
}

}
#endif

/**
 * @brief Retain the same Python object under the lock.
 * @param other Live reference to duplicate.
 * @throws std::logic_error If the handle has already been moved.
 */
Object::Object(const Object& other) {
    const Lock lock;
    handle_ = Detail::Retain(Detail::Borrow(other)).Take();
}

/**
 * @brief Acquire the replacement before releasing the old object.
 * @param other Live reference to retain.
 * @return This handle.
 * @throws std::logic_error For an empty source.
 */
Object& Object::operator=(const Object& other) {
    return *this = Object(other);
}

/**
 * @brief Release the old value after installing the new one for reentrant finalizers.
 * @param other Handle to transfer.
 * @return This handle.
 */
Object& Object::operator=(Object&& other) noexcept {
    if (this != &other) {
        /*
         * The temporary drops the old reference at scope exit.
         */
        Object previous(std::move(*this));
        handle_ = std::exchange(other.handle_, nullptr);
    }
    return *this;
}

/**
 * @brief Release a live reference under the Python lock.
 */
Object::~Object() {
    if (handle_) {
        const Lock lock;
        Py_DECREF(handle_);
    }
}

/**
 * @brief Query the Python callable protocol.
 * @return True for a valid call target.
 */
bool Object::IsCallable() const {
    const Lock lock;
    return PyCallable_Check(Detail::Borrow(*this)) != 0;
}

/**
 * @brief Build a Python weak reference without extending the target's lifetime.
 * @return Callable weak reference that returns None after expiration.
 * @throws Error If weak references are unsupported for this object.
 */
Object Object::Weak() const {
    const Lock lock;
    return Object(Detail::Check(PyWeakref_NewRef(Detail::Borrow(*this), nullptr)));
}

/**
 * @brief Resolve an attribute by its full Unicode name.
 * @param name Borrowed UTF-8 name.
 * @return New reference to the attribute.
 * @throws Error On lookup failure.
 */
Detail::Owned Object::Attribute(std::string_view name) const {
    return Detail::Check(PyObject_GetAttr(Detail::Borrow(*this), Detail::WriteText(name).Get()));
}

/**
 * @brief Assign while keeping the input alive through descriptor execution.
 * @param name Borrowed UTF-8 name.
 * @param value Temporary reference released after assignment.
 * @throws Error If the descriptor or object rejects the value.
 */
void Object::Assign(std::string_view name, Detail::Owned value) const {
    if (PyObject_SetAttr(Detail::Borrow(*this), Detail::WriteText(name).Get(), value.Get()) < 0) {
        Detail::Raise();
    }
}

/**
 * @brief Read an indexed or keyed element.
 * @param key Borrowed Python key.
 * @return New element reference.
 * @throws Error On lookup failure.
 */
Detail::Owned Object::Lookup(Detail::Handle key) const {
    return Detail::Check(PyObject_GetItem(Detail::Borrow(*this), key));
}

/**
 * @brief Convert all scalar arguments and the result on the library side of the ABI.
 * @param lock Existing lock, or null to acquire one for this call.
 * @param args Numeric arguments passed directly in the native calling convention.
 * @return Checked numeric result.
 * @throws std::exception On conversion or Python failure.
 */
template <class T, class... Args>
#if defined(__clang__)
[[clang::always_inline]]
#endif
T Object::CallNumbers(const Lock* lock, Args... args) const {
    if (lock) {
        return CallValues<T>(args...);
    }
    const Lock guard;
    return CallValues<T>(args...);
}

/**
 * @brief Perform checked conversion of a short numeric argument list inside the library.
 * @param args Borrowed VM operands with the count verified by Dispatch.
 * @return Native operands in argument order.
 * @throws std::exception If any operand fails its type or range check.
 */
template <class T, std::size_t N>
#if defined(__clang__)
[[clang::always_inline]]
#endif
std::array<T, N> Detail::ReadNumbers(Detail::Handle const* args) {
    return [args]<std::size_t... I>(std::index_sequence<I...>) {
        return std::array<T, N>{Read<T>(args[I])...};
    }(std::make_index_sequence<N>{});
}

/*
 * Emit only the signatures selected by NumericCall. Mixed signatures and longer
 * argument lists continue to use the same conversion template in the host.
 */
#define XOS_PYTHON_INSTANTIATE_CALLS(T)                                              \
    template T                Object::CallNumbers<T>(const Lock*) const;             \
    template T                Object::CallNumbers<T>(const Lock*, T) const;          \
    template T                Object::CallNumbers<T>(const Lock*, T, T) const;       \
    template T                Object::CallNumbers<T>(const Lock*, T, T, T) const;    \
    template T                Object::CallNumbers<T>(const Lock*, T, T, T, T) const; \
    template std::array<T, 2> Detail::ReadNumbers<T, 2>(Detail::Handle const*);      \
    template std::array<T, 3> Detail::ReadNumbers<T, 3>(Detail::Handle const*);      \
    template std::array<T, 4> Detail::ReadNumbers<T, 4>(Detail::Handle const*)

XOS_PYTHON_INSTANTIATE_CALLS(int);
XOS_PYTHON_INSTANTIATE_CALLS(unsigned);
XOS_PYTHON_INSTANTIATE_CALLS(std::int64_t);
XOS_PYTHON_INSTANTIATE_CALLS(std::uint64_t);
XOS_PYTHON_INSTANTIATE_CALLS(float);
XOS_PYTHON_INSTANTIATE_CALLS(double);

#undef XOS_PYTHON_INSTANTIATE_CALLS

/**
 * @brief Forward the stack array to the VM without building an argument tuple.
 * @param args Stack beginning with a scratch slot followed by borrowed arguments.
 * @param count Positional argument count.
 * @return Owned call result.
 * @throws Error On Python failure.
 */
Detail::Owned Object::Invoke(Detail::Handle* args, std::size_t count) const {
#if PY_VERSION_HEX >= 0x03090000
    return Detail::Check(PyObject_Vectorcall(
        Detail::Borrow(*this), args + 1, count | PY_VECTORCALL_ARGUMENTS_OFFSET, nullptr));
#else
    return LegacyCall(Detail::Borrow(*this), args + 1, count);
#endif
}

/**
 * @brief Validate the containers before invoking Python's keyword call protocol.
 * @param positional Borrowed tuple.
 * @param keywords Borrowed dictionary.
 * @return New Python reference.
 * @throws std::exception On invalid containers or a Python failure.
 */
Detail::Owned Object::InvokeWith(Detail::Handle positional, Detail::Handle keywords) const {
    if (!PyTuple_Check(positional) || !PyDict_Check(keywords)) {
        throw std::invalid_argument("CallWith expects a tuple and a dictionary");
    }
    return Detail::Check(PyObject_Call(Detail::Borrow(*this), positional, keywords));
}

/**
 * @brief Keep the receiver in the first slot to avoid a bound-method allocation.
 * @param name Borrowed UTF-8 name.
 * @param args Positional array starting with the receiver.
 * @param count Argument count including the receiver.
 * @return Owned method result.
 * @throws Error On Python failure.
 */
Detail::Owned Object::InvokeMethod(std::string_view name, Detail::Handle* args, std::size_t count)
    const {
#if PY_VERSION_HEX >= 0x03090000
    return Detail::Check(PyObject_VectorcallMethod(
        Detail::WriteText(name).Get(), args, count | PY_VECTORCALL_ARGUMENTS_OFFSET, nullptr));
#else
    return LegacyCall(Attribute(name).Get(), args + 1, count - 1);
#endif
}

}

/**
 * @file native-instance.cc
 * @brief Stores a checked shared owner directly in each Python native instance.
 */

#include "native-instance.h"

#include "scalar.h"
#include "sequence.h"

#include <Python.h>

#include <stdexcept>
#include <unordered_map>

namespace XOS::Python::Detail {
namespace {

/**
 * @brief Fixed layout inherited by all exported classes. Only Wrap initializes the owner.
 */
struct InstanceStorage final {
    /**
     * @brief Python object prefix required by the allocator.
     */
    PyObject_HEAD

        /**
         * @brief Exact C++ type of the instance, independent of mutable Python attributes.
         */
        const std::type_info* tag_;

    /**
     * @brief Optional host reference visitor. Null for a leaf object or cleared cycle.
     */
    Trace trace_;

    /**
     * @brief Shared owner constructed in place after Python allocation.
     */
    std::shared_ptr<void> owner_;
};

/**
 * @brief Index traced wrappers without adding strong references on either side.
 * @return Identity table accessed only while holding the main interpreter lock.
 */
auto& TracedInstances() {
    /*
     * One wrapper per traced instance gives each native reference exactly one GC edge.
     * Leaf receivers never enter the table.
     */
    static std::unordered_map<void*, Handle> instances;
    return instances;
}

/**
 * @brief Report outgoing Python references only when Python owns the last native share.
 * @param value Live Python wrapper.
 * @param visit Visitor supplied by the collector.
 * @param context Opaque collector state forwarded to each visit.
 * @return Zero to continue, otherwise the visitor's early termination code.
 */
int Traverse(Handle value, visitproc visit, void* context) noexcept {
    /*
     * An external shared_ptr roots the native object independently. Its Python references
     * must then count as external roots and must not be subtracted by cycle detection.
     */
    auto* storage = reinterpret_cast<InstanceStorage*>(value);
    if (storage->trace_ && storage->owner_.use_count() == 1) {
        return storage->trace_(storage->owner_.get(), visit, context);
    }
    return 0;
}

/**
 * @brief Sever a native edge in an unreachable cycle before running any C++ destructor.
 * @param value Wrapper being cleared or deallocated under the Python lock.
 * @return Zero after removing the identity entry and dropping the native share.
 */
int Clear(Handle value) noexcept {
    auto* storage = reinterpret_cast<InstanceStorage*>(value);
    if (storage->trace_) {
        TracedInstances().erase(storage->owner_.get());
        storage->trace_ = nullptr;
    }
    storage->tag_ = nullptr;
    storage->owner_.reset();
    return 0;
}

/**
 * @brief Prevent Python code from creating instances without a C++ owner.
 * @param type Requested native type.
 * @param args Unused positional arguments.
 * @param keywords Unused keyword arguments.
 * @return Null with a pending TypeError.
 */
Handle RejectConstruction(PyTypeObject* type, Handle args, Handle keywords) noexcept {
    static_cast<void>(type);
    static_cast<void>(args);
    static_cast<void>(keywords);
    PyErr_SetString(PyExc_TypeError, "a native constructor is required");
    return nullptr;
}

/**
 * @brief Destroy the in-place shared owner before returning storage to the Python allocator.
 * @param value Instance whose last Python reference was dropped.
 */
void Destroy(Handle value) noexcept {
    PyObject_GC_UnTrack(value);
    Clear(value);
    std::destroy_at(&reinterpret_cast<InstanceStorage*>(value)->owner_);
    Py_TYPE(value)->tp_free(value);
}

/**
 * @brief Prepare a single non-instantiable base under the interpreter lock.
 * @return Process-lifetime base type defining the native storage layout.
 * @throws Error If Python cannot initialize the type.
 */
PyTypeObject* Base() {
    /*
     * The static base works on runtimes predating heap type specifications. All exported
     * classes are ordinary heap subclasses whose dictionaries are managed by Python.
     */
    static PyTypeObject base = {.ob_base = PyVarObject_HEAD_INIT(nullptr, 0)};
    if (!(base.tp_flags & Py_TPFLAGS_READY)) {
        base.tp_name      = "xos.Native";
        base.tp_basicsize = sizeof(InstanceStorage);
        base.tp_flags     = Py_TPFLAGS_DEFAULT | Py_TPFLAGS_BASETYPE | Py_TPFLAGS_HAVE_GC;
        base.tp_traverse  = Traverse;
        base.tp_clear     = Clear;
        base.tp_new       = RejectConstruction;
        base.tp_dealloc   = Destroy;
        if (PyType_Ready(&base) < 0) {
            Raise();
        }
    }
    return &base;
}

}

/**
 * @brief Create a Python class without evaluating generated source code.
 * @param name UTF-8 class name.
 * @param constructor Native allocator receiving the class first, or null for host-only types.
 * @return Owned type object.
 * @throws Error If allocation or class construction fails.
 */
Owned NewClass(std::string_view name, Handle constructor) {
    /*
     * A static __new__ receives the requested subtype. A single weak-reference slot
     * avoids a per-instance dictionary and leaves the native prefix unchanged.
     */
    auto bases = NewSequence(1, true);
    Fill(bases.Get(), 0, Retain(reinterpret_cast<Handle>(Base())));
    auto members = Dictionary();
    if (constructor) {
        SetItem(
            members.Get(),
            WriteText("__new__").Get(),
            Check(PyStaticMethod_New(constructor)).Get());
    }
    auto slots = NewSequence(1, true);
    Fill(slots.Get(), 0, WriteText("__weakref__"));
    SetItem(members.Get(), WriteText("__slots__").Get(), slots.Get());
    SetItem(members.Get(), WriteText("__module__").Get(), WriteText("__main__").Get());
    return Check(PyObject_CallFunctionObjArgs(
        reinterpret_cast<Handle>(&PyType_Type),
        WriteText(name).Get(),
        bases.Get(),
        members.Get(),
        nullptr));
}

/**
 * @brief Allocate storage only after the native constructor has completed.
 * @param type Python type supplied by the constructor or a bound class.
 * @param tag Exact managed C++ type.
 * @param owner Shared ownership transferred into the Python instance.
 * @param trace Reference enumerator, null for a native leaf.
 * @return Owned wrapper.
 * @throws std::exception If an explicit __new__ call supplies an unrelated type or allocation
 * fails.
 */
Owned Wrap(Handle type, const std::type_info& tag, std::shared_ptr<void> owner, Trace trace) {
    /*
     * Explicit __new__ calls can supply arbitrary objects. Check the layout before
     * writing the native prefix and never construct a receiver around a null pointer.
     */
    auto* cls = reinterpret_cast<PyTypeObject*>(type);
    if (!owner || !PyType_Check(type) || !PyType_IsSubtype(cls, Base())) {
        throw std::invalid_argument("invalid native receiver or class");
    }
    if (trace) {
        /*
         * Never let two GC participants subtract the very same native edge.
         */
        auto&      instances = TracedInstances();
        const auto found     = instances.find(owner.get());
        if (found != instances.end()) {
            /*
             * Weak-reference callbacks can reenter Wrap before subtype teardown reaches
             * Destroy. Never revive a wrapper whose deallocation has already begun.
             */
            if (Py_REFCNT(found->second) == 0) {
                throw std::invalid_argument("native wrapper is being released");
            }
            const auto& current = Instance(found->second, tag);
            if (Py_TYPE(found->second) != cls || current.owner_before(owner) ||
                owner.owner_before(current)) {
                throw std::invalid_argument(
                    "native instance already has a different owner or class");
            }
            return Retain(found->second);
        }
    }

    /*
     * Moving a shared pointer into the freshly allocated slot cannot throw.
     */
    auto  value   = Check(cls->tp_alloc(cls, 0));
    auto* storage = reinterpret_cast<InstanceStorage*>(value.Get());
    std::construct_at(&storage->owner_, std::move(owner));
    storage->tag_   = &tag;
    storage->trace_ = nullptr;
    if (trace) {
        /*
         * Allocation can run a finalizer that wraps the same owner. A losing wrapper
         * must neither visit the edge twice nor remove the winner during teardown.
         */
        if (!TracedInstances().emplace(storage->owner_.get(), value.Get()).second) {
            throw std::invalid_argument("native instance was wrapped during allocation");
        }
        storage->trace_ = trace;
    }
    return value;
}

/**
 * @brief Check the storage layout before reading the native type tag.
 * @param value Python object passed as a receiver.
 * @param tag Required native type.
 * @return Borrowed shared owner pinned by the receiver.
 * @throws std::invalid_argument For a foreign object or a different bound type.
 */
const std::shared_ptr<void>& Instance(Handle value, const std::type_info& tag) {
    if (PyObject_TypeCheck(value, Base())) {
        /*
         * Type information belongs to the immutable native prefix and cannot be
         * replaced by assigning Python attributes or calling an unbound method.
         */
        auto* storage = reinterpret_cast<InstanceStorage*>(value);
        if (storage->tag_ && *storage->tag_ == tag) {
            return storage->owner_;
        }
    }
    throw std::invalid_argument("incompatible native receiver");
}

/**
 * @brief Use Python's instance method descriptor to supply the receiver.
 * @param function Typed native callback.
 * @return Owned descriptor.
 * @throws Error On allocation failure.
 */
Owned Method(Handle function) {
    return Check(PyInstanceMethod_New(function));
}

/**
 * @brief Keep a bound receiver in a Python method so the collector can follow it.
 * @param function Native target receiving the bound object first.
 * @param receiver Object retained by the new method.
 * @return Owned bound method.
 * @throws Error On allocation failure.
 */
Owned WithReceiver(Handle function, Handle receiver) {
    return Check(PyMethod_New(function, receiver));
}

/**
 * @brief Use Python's own property protocol for live data members.
 * @param getter Native reader.
 * @param setter Native writer or null for a read-only field.
 * @return Owned descriptor.
 * @throws Error On allocation failure.
 */
Owned Property(Handle getter, Handle setter) {
    return Check(PyObject_CallFunctionObjArgs(
        reinterpret_cast<Handle>(&PyProperty_Type), getter, setter ? setter : Py_None, nullptr));
}

}

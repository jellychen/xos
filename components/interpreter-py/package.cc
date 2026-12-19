/**
 * @file package.cc
 * @brief Registers native package hierarchies with the main interpreter's import cache.
 */

#include "interpreter.h"

#include <Python.h>

#include <algorithm>

namespace XOS::Python {
namespace {

/**
 * @brief Create an in-memory package with an empty search path and a qualified name.
 * @param name Full dotted import name, already validated as UTF-8 identifiers.
 * @return New package not yet published to sys.modules.
 * @throws Error If the import machinery or attribute initialization fails.
 */
Detail::Owned NewPackage(const std::string& name) {
    /*
     * The package path also serves as the search locations of its import specification.
     * Submodules are supplied by the host instead of a filesystem finder.
     */
    auto module     = Detail::Check(PyModule_New(name.c_str()));
    auto path       = Detail::NewSequence(0, false);
    auto qualified  = Detail::WriteText(name);
    auto attributes = PyModule_GetDict(module.Get());
    Detail::SetItem(attributes, Detail::WriteText("__package__").Get(), qualified.Get());
    Detail::SetItem(attributes, Detail::WriteText("__path__").Get(), path.Get());
#if PY_VERSION_HEX >= 0x03040000
    auto machinery = Detail::Check(PyImport_ImportModule("importlib.machinery"));
    auto factory   = Detail::Check(PyObject_GetAttrString(machinery.Get(), "ModuleSpec"));
    auto spec      = Detail::Check(
        PyObject_CallFunctionObjArgs(factory.Get(), qualified.Get(), Py_None, nullptr));
    if (PyObject_SetAttrString(spec.Get(), "submodule_search_locations", path.Get()) < 0) {
        Detail::Raise();
    }
    Detail::SetItem(attributes, Detail::WriteText("__spec__").Get(), spec.Get());
#endif
    return module;
}

/**
 * @brief Remove only a dictionary entry that still references the expected module.
 * @param dict Borrowed module or attribute dictionary.
 * @param name Null-terminated dictionary key.
 * @param module Original package object.
 */
void RemoveEntry(Detail::Handle dict, const char* name, Detail::Handle module) noexcept {
    if (PyDict_GetItemString(dict, name) == module && PyDict_DelItemString(dict, name) < 0) {
        PyErr_Clear();
    }
}

}

/**
 * @brief Unpublish only this context's own entries, leaving retained modules usable.
 */
Interpreter::~Interpreter() {
    if (packages_.empty()) {
        return;
    }

    /*
     * Children leave the import cache first. Explicit replacements installed by Python
     * or another context are independent and must survive destruction of this context.
     */
    const Lock lock;
    auto       modules = PyImport_GetModuleDict();
    for (auto it = packages_.rbegin(); it != packages_.rend(); ++it) {
        RemoveEntry(modules, it->first.c_str(), Detail::Borrow(it->second));
    }
    packages_.clear();
}

/**
 * @brief Publish each new package in both the import cache and its parent's namespace.
 * @param name Nonempty dotted Python identifiers.
 * @return Retained module at the end of the path.
 * @throws std::exception On invalid names, name conflicts or registration failures.
 */
Object Interpreter::Package(std::string_view name) {
    const Lock lock;

    /*
     * Validate the whole path before publishing a prefix. A trailing dot or two adjacent
     * dots produce an empty component and are rejected by the identifier check.
     */
    std::vector<std::string> prefixes;
    std::size_t              start = 0;
    while (true) {
        const auto end  = name.find('.', start);
        const auto part = name.substr(start, end - start);
        if (!PyUnicode_IsIdentifier(Detail::WriteText(part).Get())) {
            throw std::invalid_argument("invalid Python package identifier");
        }
        prefixes.emplace_back(name.substr(0, end));
        if (end == name.npos) {
            break;
        }
        start = end + 1;
    }

    /*
     * Prepare missing descendants privately. A collision cannot leave partial packages
     * in sys.modules. Existing prefixes must still be owned by this exact context.
     */
    auto                                        modules = PyImport_GetModuleDict();
    Detail::Handle                              parent  = nullptr;
    std::vector<std::pair<std::string, Object>> pending;
    for (const auto& prefix : prefixes) {
        const auto owned = std::ranges::find_if(
            packages_, [&](const auto& entry) { return entry.first == prefix; });
        auto current = PyDict_GetItemString(modules, prefix.c_str());
        if (owned != packages_.end()) {
            if (current != Detail::Borrow(owned->second)) {
                throw std::invalid_argument("Python package registration changed: " + prefix);
            }
            parent = current;
            continue;
        }
        if (current) {
            throw std::invalid_argument("Python module already registered: " + prefix);
        }

        /*
         * Only the first new descendant can conflict with an existing parent attribute.
         */
        if (pending.empty() && parent) {
            const char* child = prefix.c_str() + prefix.rfind('.') + 1;
            if (PyDict_GetItemString(PyModule_GetDict(parent), child)) {
                throw std::invalid_argument("Python package attribute already exists: " + prefix);
            }
        }
        pending.emplace_back(prefix, Object(NewPackage(prefix)));
    }
    if (pending.empty()) {
        return Object(Detail::Retain(parent));
    }

    /*
     * Reserve before publication so moving a registered entry into the lifetime table
     * cannot allocate. Roll back new entries if a later dictionary insertion fails.
     */
    const auto previous = packages_.size();
    packages_.reserve(previous + pending.size());
    auto ancestor = parent;
    try {
        for (auto& entry : pending) {
            const auto& key   = entry.first;
            auto        child = Detail::Borrow(entry.second);
            if (PyDict_GetItemString(modules, key.c_str())) {
                throw std::invalid_argument("Python module already registered: " + key);
            }
            Detail::SetItem(modules, Detail::WriteText(key).Get(), child);
            packages_.push_back(std::move(entry));
            if (parent) {
                const auto& full = packages_.back().first;
                const auto  part = std::string_view(full).substr(full.rfind('.') + 1);
                Detail::SetItem(PyModule_GetDict(parent), Detail::WriteText(part).Get(), child);
            }
            parent = child;
        }
    } catch (...) {
        while (packages_.size() > previous) {
            const auto& [key, module] = packages_.back();
            if (ancestor && packages_.size() == previous + 1) {
                RemoveEntry(
                    PyModule_GetDict(ancestor),
                    key.c_str() + key.rfind('.') + 1,
                    Detail::Borrow(module));
            }
            RemoveEntry(modules, key.c_str(), Detail::Borrow(module));
            packages_.pop_back();
        }
        throw;
    }
    return Object(Detail::Retain(parent));
}

}

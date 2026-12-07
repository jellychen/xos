/**
 * @file registered-class.h
 * @brief Retains the instance template used to wrap native class results.
 */

#ifndef COMPONENTS_INTERPRETER_REGISTERED_CLASS_H
#define COMPONENTS_INTERPRETER_REGISTERED_CLASS_H

#include <v8.h>

#include <vector>

namespace XOS::Interpreter::Detail {

/**
 * @brief First published JavaScript binding for a native C++ type.
 */
struct RegisteredClass {
    /**
     * @brief Receiver identity used by the existing native prototype methods.
     */
    const void* class_id_ = nullptr;

    /**
     * @brief Instance template creating receivers without invoking the native constructor.
     */
    v8::Global<v8::ObjectTemplate> instance_;

    /**
     * @brief All template identities accepted when reading this C++ type from JavaScript.
     */
    std::vector<v8::Global<v8::FunctionTemplate>> templates_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_REGISTERED_CLASS_H

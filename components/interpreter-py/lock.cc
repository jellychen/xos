/**
 * @file lock.cc
 * @brief Initializes one shared runtime and restores each caller's previous lock state.
 */

#include "lock.h"

#include <Python.h>

#include <stdexcept>
#include <string>

namespace XOS::Python {
namespace {

/**
 * @brief True while this thread already has an enclosing library lock.
 */
thread_local bool attached = false;

/**
 * @brief Start Python once without changing host signal handlers or taking over an existing VM.
 * @return True after initialization, including when the host already owns the VM.
 * @throws std::runtime_error If the selected Python installation cannot initialize.
 */
bool Initialize() {
    if (Py_IsInitialized()) {
        return true;
    }

#if PY_VERSION_HEX >= 0x03080000
    /*
     * The embedding binary need not live beside the Python standard library. Use the
     * executable selected by the build so the path resolver can locate its installation.
     */
    PyConfig config;
    PyConfig_InitPythonConfig(&config);
    config.install_signal_handlers = 0;
    config.parse_argv              = 0;
    PyStatus status = PyConfig_SetBytesString(&config, &config.program_name, XOS_PYTHON_EXECUTABLE);
    if (!PyStatus_Exception(status)) {
        status = Py_InitializeFromConfig(&config);
    }
    PyConfig_Clear(&config);
    if (PyStatus_Exception(status)) {
        throw std::runtime_error(status.err_msg ? status.err_msg : "Python initialization failed");
    }
#else
    Py_InitializeEx(0);
#if PY_VERSION_HEX < 0x03070000
    PyEval_InitThreads();
#endif
#endif

    /*
     * Leave the process runtime alive for other contexts and retained objects. Release
     * the initial thread state before entering the ordinary per-operation lock path.
     */
    PyEval_SaveThread();
    return true;
}

}

/**
 * @brief Attach only at the outermost entry on each host thread.
 * @throws std::runtime_error If Python cannot start.
 */
Lock::Lock() {
    if (!attached) {
        /*
         * Function-local initialization serializes competing first calls.
         */
        static const bool kReady = Initialize();
        static_cast<void>(kReady);
        state_   = PyGILState_Ensure();
        attached = true;
    }
}

/**
 * @brief Leave Python with the same thread attachment and lock state as on entry.
 */
Lock::~Lock() {
    if (state_ >= 0) {
        attached = false;
        PyGILState_Release(static_cast<PyGILState_STATE>(state_));
    }
}

}

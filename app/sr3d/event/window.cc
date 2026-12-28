/**
 * @file window.cc
 * @brief Share one active delivery path across UI modules on each thread.
 */

#include "window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief New threads start outside any dispatch until an explicit continuation runs.
 */
thread_local WindowEvents::Path WindowEvents::current_;

}

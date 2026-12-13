/**
 * @file futex.h
 * @brief Word wait and wake operations shared by the native and compatibility ABIs.
 */

#ifndef MINIOS_ABI_FUTEX_H
#define MINIOS_ABI_FUTEX_H

namespace XOS::MiniOS::Abi {

/*
 * Foreground waits carry the cancellation point in the operation word
 * because the third and final argument already holds the expected value.
 */
constexpr unsigned kForegroundCancellable = 512;

/*
 * Match the compatibility private futex operation numbers at the syscall boundary.
 */
constexpr unsigned kFutexPrivate        = 128;
constexpr unsigned kFutexRealtime       = 256;
constexpr unsigned kFutexWait           = 0;
constexpr unsigned kFutexWake           = 1;
constexpr unsigned kFutexRequeue        = 3;
constexpr unsigned kFutexCompareRequeue = 4;
constexpr unsigned kFutexWaitBitset     = 9;
constexpr unsigned kFutexWakeBitset     = 10;

}  // namespace XOS::MiniOS::Abi

#endif

/**
 * @file main.cc
 * @brief Runs regression groups compiled from their owning Common modules.
 */

#include "../../../common/diagnostics/check.h"
#include "run-tests.h"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace XOS::Common::Tests {

/**
 * @brief Run the container adapter regressions.
 */
void TestContainers();
/**
 * @brief Run the CRC32C adapter regressions.
 */
void TestCrc();
/**
 * @brief Run the synchronization adapter regressions.
 */
void TestSynchronization();

/**
 * @brief Run the Numerics regression group.
 */
void TestNumerics();
/**
 * @brief Check native entropy and unbiased numeric sample ranges.
 */
void TestSecureRandom();
/**
 * @brief Check UUID generation, wire layout and text conversion.
 */
void TestUuid();
/**
 * @brief Verify UUID representations and all RFC generator families.
 */
void TestUuidVersions();
/**
 * @brief Verify reproducible and system-backed random number operations.
 */
void TestRandom();
/**
 * @brief Run the Memory regression group.
 */
void TestMemory();
/**
 * @brief Run weak pointer lifetime and sequence binding regressions.
 */
void TestWeakPtr();
/**
 * @brief Run native handle and mapping regressions.
 * @param executable Name used to start this test.
 */
void TestSharedMemory(char* executable);
/**
 * @brief Verify the descriptor received by the shared-memory subprocess test.
 * @param argument Serialized local descriptor.
 * @return Zero on success.
 */
int VerifySharedMemoryChild(std::string_view argument);
/**
 * @brief Run the Strings regression group.
 */
void TestStrings();
/**
 * @brief Run the Base64 regression group.
 */
void TestBase64();
/**
 * @brief Run the Histogram regression group.
 */
void TestHistogram();
/**
 * @brief Run the Result regression group.
 */
void TestResult();
/**
 * @brief Run the Functional regression group.
 */
void TestFunctional();
/**
 * @brief Run shared callback ownership and invocation regressions.
 */
void TestRepeatingCallback();
/**
 * @brief Run weakly bound task and reply regressions.
 */
void TestBindWeak();
/**
 * @brief Run revocable callback and generation regressions.
 */
void TestCancelableCallback();
/**
 * @brief Run concurrent callback aggregation regressions.
 */
void TestBarrierCallback();
/**
 * @brief Invoke the rejected arrival of an already-completed empty barrier.
 * @param closure Use the argument-free barrier when true.
 */
void RunEmptyBarrierFailure(bool closure);
/**
 * @brief Run the Observers regression group.
 */
void TestObservers();
/**
 * @brief Run the CommandLine regression group.
 */
void TestCommandLine();
/**
 * @brief Run child lifetime and operation-result regressions.
 * @param argvZero Program name used to start this test binary.
 */
void TestProcesses(const char* argvZero);
/**
 * @brief Run the child fixture for process lifecycle tests.
 * @param argc Number of arguments.
 * @param argv Argument vector including argv zero.
 * @return Exit code for the selected child mode.
 */
int RunProcessTestChild(int argc, char** argv);
/**
 * @brief Run the Features regression group.
 */
void TestFeatures();
/**
 * @brief Run the Json regression group.
 */
void TestJson();
/**
 * @brief Verify Common's integration with the bundled formatting library.
 */
void TestFormat();
/**
 * @brief Run the Files regression group.
 */
void TestFiles();
/**
 * @brief Verify lexical and filesystem path operations.
 */
void TestPath();
/**
 * @brief Verify high-level file and directory operations.
 */
void TestShutil();
/**
 * @brief Verify temporary file creation, cleanup and spool rollover.
 */
void TestTempFile();
/**
 * @brief Verify file and directory comparison semantics.
 */
void TestFileCmp();
/**
 * @brief Check regular-file ownership and native I/O.
 */
void TestFile();
/**
 * @brief Check short transfers and partial write failures.
 * @param executable Name used to start this test.
 */
void TestFileTransfer(const char* executable);
#ifndef _WIN32
/**
 * @brief Run the file-size limit fixture in a child process.
 * @param directory Scratch directory supplied by the parent.
 * @return Zero on success.
 */
int RunFileTransferLimitChild(const char* directory);
#endif
/**
 * @brief Check file mapping protection, region bounds and writeback.
 */
void TestMappedFile();
/**
 * @brief Check PE image mapping bounds and platform capability.
 * @param executable Name used to start the regression harness.
 */
void TestCodeImageMapping(const char* executable);
/**
 * @brief Check native file locks and their lifetime across subprocesses.
 * @param executable Name used to start this test.
 */
void TestFileLock(const char* executable);
/**
 * @brief Attempt a file lock in a separate process.
 * @param mode Shared or exclusive lock selection.
 * @param path Filename supplied by the test launcher.
 * @return Zero for acquisition or the fixture code for lock contention.
 */
int RunFileLockChild(std::string_view mode, const char* path);
/**
 * @brief Check streamed native directory enumeration.
 */
void TestFileEnumerator();
/**
 * @brief Run the Deadline regression group.
 */
void TestDeadline();
/**
 * @brief Run one-shot and periodic timer regressions.
 */
void TestTimers();
/**
 * @brief Run the heap and timing-wheel scheduler tests shared with the standalone timer target.
 */
void TestTimerSchedulers();
/**
 * @brief Run the Date regression group.
 */
void TestDate();
/**
 * @brief Run the Events regression group.
 */
void TestEvents();
/**
 * @brief Run multi-event ordering, delivery and timeout regressions.
 */
void TestWaitableEventMany();
/**
 * @brief Run asynchronous event delivery and cancellation regressions.
 */
void TestWaitableEventWatcher();
/**
 * @brief Check stop callback reference semantics before and after a stop request.
 */
void TestStopCallbacks();
/**
 * @brief Run the Queue regression group.
 */
void TestQueue();
/**
 * @brief Run the parallel algorithm regression group.
 */
void TestParallel();
/**
 * @brief Run the Runner regression group.
 */
void TestRunner();
/**
 * @brief Run pooled sequence scheduling and shutdown regressions.
 */
void TestSequencedTaskRunner();
/**
 * @brief Run task priority, blocking isolation, and group shutdown regressions.
 */
void TestTaskSchedulingPolicies();
/**
 * @brief Run scoped blocking compensation and worker lifetime regressions.
 */
void TestScopedBlockingCall();
/**
 * @brief Run per-task shutdown policy and cancellation regressions.
 */
void TestTaskShutdown();
/**
 * @brief Run deterministic task environment and virtual clock regressions.
 */
void TestTaskEnvironment();
/**
 * @brief Run worker-to-owner reply delivery and lifecycle regressions.
 */
void TestPostTaskAndReply();
/**
 * @brief Run cross-sequence callback routing and cleanup regressions.
 */
void TestBindPostTask();
/**
 * @brief Run owner-thread task dispatch regressions.
 */
void TestRunLoop();
/**
 * @brief Run the dedicated task thread, timer and shutdown regressions.
 */
void TestTaskThread();
/**
 * @brief Run the unified native loop and timer regression group.
 */
void TestEventLooper();
/**
 * @brief Run task deadline, cancellation and lifecycle regressions.
 */
void TestTaskTickets();
#ifdef COMMON_HAS_POSIX_IO_RUN_LOOP
/**
 * @brief Run native descriptor and task dispatch regressions.
 */
void TestPosixIoRunLoop();
#endif
#ifdef __APPLE__
/**
 * @brief Run native Apple event loop regressions.
 */
void TestAppleRunLoop();
#endif
#ifdef COMMON_HAS_WINDOWS_RUN_LOOP
/**
 * @brief Run Windows native message loop regressions.
 */
void TestWindowsRunLoop();
#endif
#ifdef COMMON_HAS_WINDOWS_IO_RUN_LOOP
/**
 * @brief Run Windows I/O completion port regressions.
 */
void TestWindowsIoRunLoop();
/**
 * @brief Run Windows job completion notification regressions.
 */
void TestWindowsJobNotifications();
#endif
/**
 * @brief Run the Diagnostics regression group.
 */
void TestDiagnostics();
#ifdef COMMON_TEST_MAC_NATIVE_FAILURES
/**
 * @brief Verify error translation and resource rollback under injected native failures.
 */
void TestMacNativeFailures();
#endif
/**
 * @brief Run tracing capture and export regressions.
 */
void TestTraceRecorder();
/**
 * @brief Run native Perfetto export regressions.
 */
void TestPerfettoTrace();

/**
 * @brief Find the child executable in the host filesystem's native path encoding.
 * @param argvZero Program name supplied by the process harness.
 * @return Path identifying the executable to launch again.
 */
std::filesystem::path ExecutablePath(const char* argvZero) {
#ifdef _WIN32
    static_cast<void>(argvZero);
    std::wstring buffer(32768, L'\0');
    const auto   count =
        GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    CHECK(count != 0 && count < buffer.size());
    buffer.resize(count);
    return std::filesystem::path(std::move(buffer));
#else
    return std::filesystem::path(argvZero);
#endif
}

namespace {

/**
 * @brief Pairs a Common module name with its regression entry point.
 */
struct ModuleRegression {
    /**
     * @brief Module name accepted by the test executable.
     */
    std::string_view name_;

    /**
     * @brief Test body. Subprocess tests borrow the executable path for the duration of this call.
     */
    void (*run_)(char*);
};

/**
 * @brief Run a group whose fixtures do not need the current executable path.
 * @tparam Tests Test functions in their execution order.
 */
template <void (*... Tests)()>
void RunRegressionGroup(char*) {
    (Tests(), ...);
}

/**
 * @brief Verify file operations, including regression fixtures that launch a child process.
 * @param executable Name used to start this test.
 */
void TestFilesModule(char* executable) {
    TestFiles();
    TestFile();
    TestFileTransfer(executable);
    TestMappedFile();
    TestCodeImageMapping(executable);
    TestFileLock(executable);
    TestFileEnumerator();
}

/**
 * @brief Verify memory ownership and mappings, including cross-process shared memory.
 * @param executable Name used to start this test.
 */
void TestMemoryModule(char* executable) {
    TestMemory();
    TestWeakPtr();
    TestSharedMemory(executable);
}

/**
 * @brief Verify command-line handling and child process behavior.
 * @param executable Name used to start this test.
 */
void TestProcessModule(char* executable) {
    TestCommandLine();
    TestProcesses(executable);
}

/**
 * @brief Verify portable scheduling and the native event loops available on this platform.
 */
void TestThreadModule() {
    TestEvents();
    TestWaitableEventMany();
    TestWaitableEventWatcher();
    TestStopCallbacks();
    TestQueue();
    TestRunner();
    TestSequencedTaskRunner();
    TestTaskSchedulingPolicies();
    TestScopedBlockingCall();
    TestTaskShutdown();
    TestTaskEnvironment();
    TestPostTaskAndReply();
    TestBindPostTask();
    TestRunLoop();
    TestTaskThread();
    TestEventLooper();
    TestTaskTickets();
#ifdef COMMON_HAS_POSIX_IO_RUN_LOOP
    TestPosixIoRunLoop();
#endif
#ifdef __APPLE__
    TestAppleRunLoop();
#endif
#ifdef COMMON_HAS_WINDOWS_RUN_LOOP
    TestWindowsRunLoop();
#endif
#ifdef COMMON_HAS_WINDOWS_IO_RUN_LOOP
    TestWindowsIoRunLoop();
    TestWindowsJobNotifications();
#endif
}

/**
 * @brief Ordered suite shared by full execution and single-module selection.
 */
constexpr ModuleRegression kRegressions[]{
    {"container", RunRegressionGroup<TestContainers>},
    {"crc", RunRegressionGroup<TestCrc>},
    {"diagnostics", RunRegressionGroup<TestDiagnostics, TestTraceRecorder, TestPerfettoTrace>},
    {"feature", RunRegressionGroup<TestFeatures>},
    {"files", TestFilesModule},
    {"filecmp", RunRegressionGroup<TestFileCmp>},
    {"shutil", RunRegressionGroup<TestShutil>},
    {"tempfile", RunRegressionGroup<TestTempFile>},
    {"format", RunRegressionGroup<TestFormat>},
    {"functional",
     RunRegressionGroup<
         TestFunctional, TestRepeatingCallback,
     TestBindWeak, TestCancelableCallback,
     TestBarrierCallback>},
    {"json", RunRegressionGroup<TestJson>},
    {"memory", TestMemoryModule},
    {"metrics", RunRegressionGroup<TestHistogram>},
    {"numerics", RunRegressionGroup<TestNumerics, TestSecureRandom>},
    {"observer", RunRegressionGroup<TestObservers>},
    {"path", RunRegressionGroup<TestPath>},
    {"process", TestProcessModule},
    {"random", RunRegressionGroup<TestRandom>},
    {"strings", RunRegressionGroup<TestStrings, TestBase64>},
    {"synchronization", RunRegressionGroup<TestSynchronization>},
    {"thread", RunRegressionGroup<TestThreadModule>},
    {"threading", RunRegressionGroup<TestParallel>},
    {"time", RunRegressionGroup<TestDeadline, TestTimers, TestDate>},
    {"timer", RunRegressionGroup<TestTimerSchedulers>},
    {"types", RunRegressionGroup<TestResult>},
    {"uuid", RunRegressionGroup<TestUuid, TestUuidVersions>},
#ifdef COMMON_TEST_MAC_NATIVE_FAILURES
    {"native-failures", RunRegressionGroup<TestMacNativeFailures>},
#endif
};

}  // namespace

/**
 * @brief Run all regression groups with the executable path supplied by the host.
 * @param executable Writable, null-terminated path for tests that launch this executable.
 */
void RunCommonTests(char* executable) {
    for (const auto& module : kRegressions) {
        module.run_(executable);
    }
}

#ifndef COMMON_TEST_UIKIT_APP
/**
 * @brief Print one runnable module per line for shell and CI selection.
 */
void ListCommonModules() {
    for (const auto& module : kRegressions) {
        std::puts(module.name_.data());
    }
}

/**
 * @brief Run a single module in the current process.
 * @param name Exact module test selector.
 * @param executable Writable executable path for subprocess fixtures.
 * @return True when the named module exists and returned normally.
 */
bool RunCommonModule(std::string_view name, char* executable) {
    const auto* module = std::find_if(
        std::begin(kRegressions), std::end(kRegressions), [name](const ModuleRegression& entry) {
            return entry.name_ == name;
        });
    if (module == std::end(kRegressions)) {
        return false;
    }
    module->run_(executable);
    return true;
}
#endif

}  // namespace XOS::Common::Tests

#ifndef COMMON_TEST_UIKIT_APP
/**
 * @brief Run the Common regression suite or handle an internal test subprocess mode.
 * @param argc Number of command-line arguments.
 * @param argv Null-terminated argument strings.
 * @return Zero after a successful run or the selected subprocess status.
 */
int main(int argc, char** argv) {
#ifdef COMMON_HAS_WINDOWS_IO_RUN_LOOP
    if (argc == 2 && std::string_view(argv[1]) == "--common-job-notification-child") {
        return 0;
    }
#endif
    if (argc >= 3 && std::string_view(argv[1]) == "--process-test-child") {
        return XOS::Common::Tests::RunProcessTestChild(argc, argv);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--fail-check") {
        CHECK(false);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--fail-empty-barrier") {
        XOS::Common::Tests::RunEmptyBarrierFailure(false);
        return 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--fail-empty-barrier-closure") {
        XOS::Common::Tests::RunEmptyBarrierFailure(true);
        return 1;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--verify-shared-memory") {
        return XOS::Common::Tests::VerifySharedMemoryChild(argv[2]);
    }
    if (argc == 4 && std::string_view(argv[1]) == "--file-lock-test-child") {
        return XOS::Common::Tests::RunFileLockChild(argv[2], argv[3]);
    }
#ifndef _WIN32
    if (argc == 3 && std::string_view(argv[1]) == "--file-transfer-limit-child") {
        return XOS::Common::Tests::RunFileTransferLimitChild(argv[2]);
    }
#endif
    if (argc == 2 && std::string_view(argv[1]) == "--list-modules") {
        XOS::Common::Tests::ListCommonModules();
        return 0;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--module") {
        if (XOS::Common::Tests::RunCommonModule(argv[2], argv[0])) {
            return 0;
        }
        std::fprintf(stderr, "Unknown Common module: %s\n", argv[2]);
        return 2;
    }
    if (argc != 1) {
        std::fputs("Usage: common_tests [--list-modules | --module NAME]\n", stderr);
        return 2;
    }
    XOS::Common::Tests::RunCommonTests(argv[0]);
    return 0;
}
#endif

/**
 * @file program.h
 * @brief Startup identifiers for the embedded user program catalog.
 */

#ifndef MINIOS_ABI_PROGRAM_H
#define MINIOS_ABI_PROGRAM_H

namespace XOS::MiniOS::Abi {

/**
 * @brief Stable startup selectors stored by version-one system images.
 */
enum class Program : unsigned {
    /**
     * @brief Process, thread, memory, file and socket self-test.
     */
    CHECK = 0,

    /**
     * @brief Exit-status and address isolation test program.
     */
    CHILD = 1,

    /**
     * @brief User fault isolation test program.
     */
    FAULT = 2,

    /**
     * @brief Waits for and echoes a datagram.
     */
    UDP_ECHO = 3,

    /**
     * @brief Creates and commits generation one of the example file.
     */
    DISK_SAVE = 4,

    /**
     * @brief Creates and commits generation two of the example file.
     */
    DISK_UPDATE = 5,

    /**
     * @brief Reports the contents of the mounted example file.
     */
    DISK_READ = 6,

    /**
     * @brief Accepts and echoes a forwarded TCP stream.
     */
    TCP_ECHO = 7,

    /**
     * @brief Makes an active TCP connection to the host service.
     */
    TCP_CONNECT = 8,

    /**
     * @brief The ELF program owns its entry point.
     */
    EXTERNAL = 9,
};

}  // namespace XOS::MiniOS::Abi

#endif

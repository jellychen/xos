/**
 * @file program.h
 * @brief Startup identifiers for the embedded user program catalog.
 */

#ifndef MINIOS_ABI_PROGRAM_H
#define MINIOS_ABI_PROGRAM_H

namespace XOS::MiniOS::Abi {

/**
 * @brief Entry selected by the kernel independently of the user-provided argv.
 */
enum class Program : unsigned {
    /**
     * @brief Process, thread, memory, file and socket self-test.
     */
    CHECK,
    /**
     * @brief Exit-status and address isolation test program.
     */
    CHILD,
    /**
     * @brief User fault isolation test program.
     */
    FAULT,
    /**
     * @brief Waits for and echoes a datagram.
     */
    UDP_ECHO,
    /**
     * @brief Creates and commits generation one of the example file.
     */
    DISK_SAVE,
    /**
     * @brief Creates and commits generation two of the example file.
     */
    DISK_UPDATE,
    /**
     * @brief Reports the contents of the mounted example file.
     */
    DISK_READ,
    /**
     * @brief Accepts and echoes a forwarded TCP stream.
     */
    TCP_ECHO,
    /**
     * @brief Makes an active TCP connection to the host service.
     */
    TCP_CONNECT,
    /**
     * @brief The ELF program owns its entry point.
     */
    EXTERNAL,
};

}  // namespace XOS::MiniOS::Abi

#endif

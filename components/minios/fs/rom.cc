/**
 * @file rom.cc
 * @brief Boot image index for independent static ELF programs and diagnostics.
 */

#include "fs/rom.h"

#include "kernel/text.h"

#include <stdint.h>

#define MINIOS_ROM_DECLARE(name)                        \
    extern "C" const unsigned char MiniOSImage##name[]; \
    extern "C" const unsigned char MiniOSImage##name##End[];

MINIOS_ROM_DECLARE(Check)
MINIOS_ROM_DECLARE(Sh)
MINIOS_ROM_DECLARE(Echo)
MINIOS_ROM_DECLARE(Cat)
MINIOS_ROM_DECLARE(Wc)
MINIOS_ROM_DECLARE(Ls)
MINIOS_ROM_DECLARE(Env)
MINIOS_ROM_DECLARE(Pwd)
MINIOS_ROM_DECLARE(Mkdir)
MINIOS_ROM_DECLARE(Mv)
#undef MINIOS_ROM_DECLARE

namespace XOS::MiniOS::Detail {
namespace {

using Abi::Program;

// Diagnostic aliases share one executable. Each utility has its own linked ELF.
constexpr RomFile kFiles[] = {
    {         "sh",    MiniOSImageSh,    MiniOSImageShEnd,    Program::EXTERNAL},
    {       "echo",  MiniOSImageEcho,  MiniOSImageEchoEnd,    Program::EXTERNAL},
    {        "cat",   MiniOSImageCat,   MiniOSImageCatEnd,    Program::EXTERNAL},
    {         "wc",    MiniOSImageWc,    MiniOSImageWcEnd,    Program::EXTERNAL},
    {         "ls",    MiniOSImageLs,    MiniOSImageLsEnd,    Program::EXTERNAL},
    {        "env",   MiniOSImageEnv,   MiniOSImageEnvEnd,    Program::EXTERNAL},
    {        "pwd",   MiniOSImagePwd,   MiniOSImagePwdEnd,    Program::EXTERNAL},
    {      "mkdir", MiniOSImageMkdir, MiniOSImageMkdirEnd,    Program::EXTERNAL},
    {         "mv",    MiniOSImageMv,    MiniOSImageMvEnd,    Program::EXTERNAL},
    {      "check", MiniOSImageCheck, MiniOSImageCheckEnd,       Program::CHECK},
    {      "child", MiniOSImageCheck, MiniOSImageCheckEnd,       Program::CHILD},
    {      "fault", MiniOSImageCheck, MiniOSImageCheckEnd,       Program::FAULT},
    {   "udp-echo", MiniOSImageCheck, MiniOSImageCheckEnd,    Program::UDP_ECHO},
    {   "tcp-echo", MiniOSImageCheck, MiniOSImageCheckEnd,    Program::TCP_ECHO},
    {"tcp-connect", MiniOSImageCheck, MiniOSImageCheckEnd, Program::TCP_CONNECT},
    {  "disk-save", MiniOSImageCheck, MiniOSImageCheckEnd,   Program::DISK_SAVE},
    {"disk-update", MiniOSImageCheck, MiniOSImageCheckEnd, Program::DISK_UPDATE},
    {  "disk-read", MiniOSImageCheck, MiniOSImageCheckEnd,   Program::DISK_READ},
};

}  // namespace

/**
 * @brief Computes the byte distance between the image boundaries.
 * @return Logical file size.
 */
size_t RomFile::Size() const noexcept {
    return reinterpret_cast<uintptr_t>(end_) - reinterpret_cast<uintptr_t>(bytes_);
}

/**
 * @brief Resolves an index in the boot image directory.
 * @param index File index.
 * @return Stable mounted file or null at end.
 */
const RomFile* GetRomFile(unsigned index) noexcept {
    return index < sizeof(kFiles) / sizeof(kFiles[0]) ? &kFiles[index] : nullptr;
}

/**
 * @brief Looks up a basename in the immutable system mount.
 * @param name Borrowed basename.
 * @return Directory index or -1.
 */
int FindRomFile(const char* name) noexcept {
    for (unsigned index = 0; const RomFile* file = GetRomFile(index); ++index) {
        if (MatchesText(file->name_, name)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

}  // namespace XOS::MiniOS::Detail

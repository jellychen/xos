-- Shared by Xmake and Make. Each enabled switch gates its entire group.
-- Boot, scheduling, memory, the serial console and the base VFS are always built.
MINIOS_MODULES = {
    -- Storage and mounts
    storage = {
        enabled    = true,
        filesystem = true,  -- Persistent storage, also required by the formats group
        snapshot   = true,  -- Alternating snapshots on VirtIO block storage
        minivol    = true,  -- File-backed native volumes
        symlinks   = true,  -- Symbolic link creation and lookup
        tmpfs      = true,  -- Independent of persistent storage
    },

    -- Disk formats
    formats = {
        enabled = true,
        ext2    = true,
        ext4    = true,
        fat12   = true,
        fat16   = true,
        fat32   = true,
        exfat   = true,
    },

    -- Network stack and DNS
    networking = {
        enabled = true,
        network = true,  -- Internet protocols, Ethernet and DNS client
        host    = true,  -- DNS lookup command requires network
    },

    -- Remote filesystem
    remote = {
        enabled      = true,
        nfs          = false, -- NFSv3 on TCP requires network and entropy
        nfs_write    = false, -- Allow changes in the export only with nfs
        webdav       = false, -- Requires network and entropy
        webdav_write = false, -- PUT and DELETE require webdav
        webdav_locks = true,  -- Exclusive leases require webdav_write
    },

    -- Display, input and hardware entropy
    devices = {
        enabled = true,
        driver_modules = false, -- AArch64 trusted boot-volume driver loader
        usb_storage = false, -- PC UHCI mass storage requires a disk format
        desktop = true,  -- Framebuffer and VirtIO input
        entropy = true,  -- VirtIO entropy device
    },

    -- Interprocess communication, event notification and I/O
    io = {
        enabled         = true,
        select          = true,  -- select and pselect
        epoll           = true,
        kqueue          = true,
        io_uring        = true,
        splice          = true,  -- splice and tee
        file_locks      = true,  -- Advisory byte-range locks
        pty             = true,  -- Pseudoterminal devices and desktop sessions
        local_sockets   = true,  -- AF_UNIX pairs and pathname listeners
        mqueue          = true,  -- Named priority message queues
        named_semaphore = true,  -- sem_open, sem_close and sem_unlink
        named_memory    = true,  -- shm_open and shm_unlink, independent of anonymous mappings
    },

    -- Diagnostics and profiling
    debug = {
        enabled     = true,
        diagnostics = true, -- Bootable system checks
        profile     = true, -- Kernel latency sampling
    },

    -- Program loading and interpreters
    runtime = {
        enabled     = true,
        stdio       = true,  -- Native descriptor-backed streams
        fnmatch     = true,  -- Filename pattern matching
        glob        = true,  -- Path expansion requires fnmatch
        loader      = true,  -- Dynamic loader executable
        python      = false, -- Package PYTHON_ELF on arm64
        micropython = false, -- Package MICROPYTHON_ELF on arm64
    },

    -- Shell, bundled utilities and foreground sample
    commands = {
        enabled   = true,
        shell     = true,
        hello     = true,  -- Sample on foreground ports
        utilities = true,  -- Parent of the following commands
        echo      = true,
        cat       = true,
        wc        = true,
        ls        = true,
        env       = true,
        pwd       = true,
        mkdir     = true,
        mv        = true,
        box       = true,
        cp        = true,
        rm        = true,
        rmdir     = true,
        head      = true,
        tail      = true,
        tee       = true,
        printf    = true,  -- Formatted command output requires stdio
    },
}

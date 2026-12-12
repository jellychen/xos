-- Link the POSIX shared-memory provider only when Wayland is selected.
includes("../bsd/profile.lua")
XOS_PICASSO_PROFILE.shm_rt = true

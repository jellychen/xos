-- shm_open on older Linux systems requires librt.
XOS_PICASSO_PROFILE = {x11 = true, wayland = true, shm_rt = true, pthread = true}
